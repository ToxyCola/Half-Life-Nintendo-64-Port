// HL64 - Half-Life for the Nintendo 64: main loop, input, view, and level loading.
#include <libdragon.h>
#include <string.h>
#include <stdlib.h>
#include <math.h>
#include <ctype.h>
#include "bsp.h"
#include "game.h"
#include "render.h"
#include "studio.h"
#include "npc.h"
#include "font.h"
#include "hud.h"
#include "menu.h"
#include "weapons.h"
#include "nav.h"
#include "h2h.h"
#ifdef TESTCFG
#include "testcfg.h"
#endif

// IN_* button bits from Valve's common/in_buttons.h
#define IN_ATTACK   (1 << 0)
#define IN_JUMP     (1 << 1)
#define IN_DUCK     (1 << 2)
#define IN_FORWARD  (1 << 3)
#define IN_BACK     (1 << 4)
#define IN_USE      (1 << 5)
#define IN_MOVELEFT (1 << 9)
#define IN_MOVERIGHT (1 << 10)
#define IN_RUN      (1 << 12)

void pm_get_origin(float *o);
void pm_set_origin(const float *o);
void pm_get_velocity(float *v);
void pm_set_velocity(const float *v);
void pm_get_view_ofs(float *v);
void pm_get_punch(float *v);
int  pm_get_groundent(void);
void pm_reset_player(const float *origin);
void pm_clear_basevelocity(void);
void pm_set_ontrain(bool on);

// ------------------------------------------------------------------ state
int trace_frames;
#ifdef H2HTHENSP
bool test_then_sp;
#endif
static uint32_t prof_lights, prof_gtb, prof_npc, prof_ents, prof_pm, prof_play, prof_rend;
static PCTX player_input_t input;
static PCTX float view_angles[3];
static PCTX bool noclip;
static bool in_game;
static float game_clock;
static float fps_value;
static PCTX int prev_buttons;
static PCTX float turn_held;

static char maplist[160][16];
static int num_maps;

static char pending_map[32];
static char pending_landmark[48];
static bool pending_change;
static bool end_requested;

// maps whose chapter title has been shown this game (CWorld::Spawn shows it on arrival)
static char visited[160][16];
static int num_visited;
static float title_delay;
static char title_name[48];

// trigger_camera
static int cam_ent = -1;
static bool cam_freeze, cam_snap;
static float cam_angles[3];

static PCTX float last_eye[3], last_ang[3];

// view shake (UTIL_ScreenShake / V_ApplyShake)
static PCTX float shake_amp, shake_freq, shake_end, shake_dur;
void game_shake(float amplitude, float frequency, float duration)
{
    if (amplitude > 16) amplitude = 16;
    if (game_clock + duration > shake_end || amplitude > shake_amp) {
        shake_amp = amplitude;
        shake_freq = frequency;
        shake_dur = duration;
        shake_end = game_clock + duration;
    }
}
float game_view_yaw(void) { return view_angles[1]; }
float game_view_pitch(void) { return view_angles[0]; }

// where the player arrived in this map (a death restarts from here)
static char cur_map[32];
static float arrive_origin[3], arrive_angles[3];
static PCTX bool weapon_fire, weapon_fire2, weapon_reload;
static PCTX int weapon_select;

void game_add_view_yaw(float dyaw) { view_angles[1] = fmodf(view_angles[1] + dyaw + 360.0f, 360.0f); }

void game_set_view_angles(const float *a)
{
    view_angles[0] = a[0];
    view_angles[1] = a[1];
    view_angles[2] = 0;
}

void hud_message(const char *msg) { hud_show_message(msg); }

void game_set_camera(int ent, float wait, bool freeze)
{
    (void)wait;
    cam_ent = ent;
    cam_freeze = ent >= 0 && freeze;
    cam_snap = true;
}

void game_end_section(void) { end_requested = true; }
static float restart_at;    // player_loadsaved: when to start the map again
void game_request_restart(float delay) { restart_at = game_clock + (delay > 0 ? delay : 0.1f); }
static bool autosave_pending;
void game_request_autosave(void) { autosave_pending = true; }

void game_request_changelevel(const char *map, const char *landmark)
{
    if (!map || !map[0] || pending_change) return;
    strncpy(pending_map, map, sizeof(pending_map) - 1);
    pending_map[sizeof(pending_map) - 1] = 0;
    strncpy(pending_landmark, landmark ? landmark : "", sizeof(pending_landmark) - 1);
    pending_change = true;
}

// Debug menu (menu.c)
bool dbg_god, dbg_noclip, dbg_give_all, dbg_thirdperson;
static bool dbg_noclip_prev;
int game_num_maps(void);
const char *game_map_name(int i);
static int num_campaign_maps;   // maplist[]: the game's maps, then the builder's custom maps
static char start_map[16] = "c0a0", train_map[16] = "t0a0", mod_name[48], expansion[16];
static bool pc_menu;   // a mod's ROM: the PC version's main menu
static void read_map_names(const char *path)
{
    FILE *f = fopen(path, "r");
    if (!f) return;
    char line[64];
    while (fgets(line, sizeof(line), f) && num_maps < 160) {
        char *p = line;
        while (*p && *p != '\n' && *p != '\r' && *p != ' ') p++;
        *p = 0;
        if (line[0]) { strncpy(maplist[num_maps], line, 15); num_maps++; }
    }
    fclose(f);
}
static void load_maplist(void)
{
    num_maps = 0;
    read_map_names("rom:/maps/maplist.txt");
    num_campaign_maps = num_maps;
    read_map_names("rom:/maps/custom.txt");
    FILE *f = fopen("rom:/maps/game.txt", "r");   // the new game and training maps (a mod's own)
    if (f) {
        char line[80];
        train_map[0] = 0;
        while (fgets(line, sizeof(line), f)) {
            line[strcspn(line, "\r\n")] = 0;
            if (!strncmp(line, "start ", 6)) snprintf(start_map, sizeof start_map, "%s", line + 6);
            else if (!strncmp(line, "train ", 6)) snprintf(train_map, sizeof train_map, "%s", line + 6);
            else if (!strncmp(line, "mod ", 4)) snprintf(mod_name, sizeof mod_name, "%s", line + 4);
            else if (!strcmp(line, "menu pc")) pc_menu = true;
            else if (!strncmp(line, "expansion ", 10)) snprintf(expansion, sizeof expansion, "%s", line + 10);
        }
        fclose(f);
    }
}
const char *game_start_map(void) { return start_map; }
const char *game_train_map(void) { return train_map; }
const char *game_mod_name(void) { return mod_name; }
const char *game_expansion(void) { return expansion; }   // "bshift", "gearbox" or ""
bool game_pc_menu(void) { return pc_menu; }
int game_num_custom_maps(void) { return num_maps - num_campaign_maps; }
const char *game_custom_map(int i) { return i >= 0 && i < num_maps - num_campaign_maps ? maplist[num_campaign_maps + i] : ""; }

int game_num_maps(void) { return num_maps; }
const char *game_map_name(int i) { return i >= 0 && i < num_maps ? maplist[i] : ""; }
static bool map_in_rom(const char *name)
{
    for (int i = 0; i < num_maps; i++)
        if (!strcasecmp(maplist[i], name)) return true;
    return false;
}

static void setup_sky(void)
{
    const char *sn = ent_value(&entities[0], "skyname");
    char skyname[32];
    strncpy(skyname, sn ? sn : "desert", sizeof(skyname) - 1);
    skyname[sizeof(skyname) - 1] = 0;
    for (char *c = skyname; *c; c++) *c = tolower((unsigned char)*c);
    render_load_sky(skyname);
    sky_color = (color_t){0x48, 0x50, 0x60, 0xff};
    int le = ents_find_class("light_environment", 0);
    if (le >= 0) {
        const char *v = ent_value(&entities[le], "_light");
        int r = 128, g = 128, b = 128;
        if (v) sscanf(v, "%d %d %d", &r, &g, &b);
        float m = fmaxf(r, fmaxf(g, b));
        if (m < 1) m = 1;
        sky_color = (color_t){(uint8_t)(r / m * 150), (uint8_t)(g / m * 160), (uint8_t)(b / m * 190), 0xff};
    }
}

static bool flag_key(const char *key)
{
    const char *v = ent_value(&entities[0], key);
    return v && atoi(v) != 0;
}

// spawn: fresh start at info_player_start, or via landmark transition
void npcs_mark_base(void);
static void autosave(void);
// Debug map loader: enter a map where the previous one leads into it (maps/arrive.txt from
// tools/build_assets.py), with the transition's changetarget (c1a2: the elevator ride)
typedef struct { char landmark[48], target[48]; float ofs[3], delay; } arrive_t;
static arrive_t *debug_arrive;
static bool find_arrive(const char *map, arrive_t *a)
{
    FILE *f = fopen("rom:/maps/arrive.txt", "r");
    if (!f) return false;
    char line[160], m[32];
    bool ok = false;
    while (!ok && fgets(line, sizeof(line), f)) {
        if (sscanf(line, "%31s %47s %f %f %f %47s %f", m, a->landmark, &a->ofs[0], &a->ofs[1], &a->ofs[2], a->target, &a->delay) == 7 && !strcasecmp(m, map)) ok = true;
    }
    fclose(f);
    if (ok && !strcmp(a->target, "-")) a->target[0] = 0;
    return ok;
}

// ---- maps remember what was done in them (the PC keeps every visited level's state in the save):
// leaving through a level change stores the map's doors, lifts, breakables, triggers and characters;
// coming back (or restarting it after a death) puts them back
int ents_snapshot(uint8_t *b, int max, int base);
void ents_apply_snapshot(const uint8_t *b, int len, int base);
void ents_mark_base_state(void);
int npcs_base_ents(void);
int npcs_snapshot(uint8_t *b, int max);
void npcs_apply_snapshot(const uint8_t *b, int len);
#define MAPMEM_N 10
static struct { char map[16]; uint8_t *blob; int ne, nn; uint32_t age; } mapmem[MAPMEM_N];
static uint32_t mapmem_clock;
static void mapmem_clear(void)
{
    for (int i = 0; i < MAPMEM_N; i++) { free(mapmem[i].blob); mapmem[i].blob = NULL; mapmem[i].map[0] = 0; }
}
static void mapmem_store(const char *map)
{
    enum { MAX = 12288 };
    uint8_t *tmp = malloc(MAX);
    if (!tmp) return;
    int ne = ents_snapshot(tmp, MAX - 2048, npcs_base_ents());
    int nn = npcs_snapshot(tmp + ne, MAX - ne);
    int slot = -1;
    for (int i = 0; i < MAPMEM_N; i++) if (!strcasecmp(mapmem[i].map, map)) slot = i;
    if (slot < 0) for (int i = 0; i < MAPMEM_N; i++) if (!mapmem[i].map[0]) { slot = i; break; }
    if (slot < 0) { slot = 0; for (int i = 1; i < MAPMEM_N; i++) if (mapmem[i].age < mapmem[slot].age) slot = i; }
    free(mapmem[slot].blob);
    mapmem[slot].blob = malloc(ne + nn);
    if (mapmem[slot].blob) {
        memcpy(mapmem[slot].blob, tmp, ne + nn);
        strncpy(mapmem[slot].map, map, 15); mapmem[slot].map[15] = 0;
        mapmem[slot].ne = ne; mapmem[slot].nn = nn; mapmem[slot].age = ++mapmem_clock;
        debugf("mapmem: %s stored (%d + %d bytes)\n", map, ne, nn);
    } else mapmem[slot].map[0] = 0;
    free(tmp);
}
// the stored maps' blobs were allocated while the last map filled the heap, somewhere in the
// middle of it: once that map is freed, move them out of the way (a fresh copy goes to the lowest
// free spot) so the next map's big buffer finds one unbroken block (going back from c2a1b to c2a1a
// ran out of memory over a 1 KB blob)
static void mapmem_compact(void)
{
    for (int i = 0; i < MAPMEM_N; i++) {
        if (!mapmem[i].blob) continue;
        int n = mapmem[i].ne + mapmem[i].nn;
        uint8_t *b = malloc(n > 0 ? n : 1);
        if (!b) continue;
        memcpy(b, mapmem[i].blob, n);
        free(mapmem[i].blob);
        mapmem[i].blob = b;
    }
}
static void mapmem_apply(const char *map)
{
    for (int i = 0; i < MAPMEM_N; i++) {
        if (!mapmem[i].blob || strcasecmp(mapmem[i].map, map)) continue;
        ents_apply_snapshot(mapmem[i].blob, mapmem[i].ne, npcs_base_ents());
        npcs_apply_snapshot(mapmem[i].blob + mapmem[i].ne, mapmem[i].nn);
        mapmem[i].age = ++mapmem_clock;
        debugf("mapmem: %s restored\n", map);
        return;
    }
}

static bool load_map(const char *name, const char *landmark, const float *old_landmark)
{
    restart_at = 0;
    float porigin[3], pvel[3];
    pm_get_origin(porigin);
    pm_get_velocity(pvel);
    extern bool pm_ducking(void);
    bool pduck = pm_ducking();
    snd_stop_all();
    menu_draw_loading(0.1f);
    rspq_wait(); // the RSP/RDP may still be reading the previous map's vertices and textures
    { extern void menu_release_title(void); menu_release_title(); }
    render_free_map(); // free the old map's render data first so the big map buffer fits
    studio_free_all();
    { extern void fxspr_free_all(void); fxspr_free_all(); }
    nav_load(NULL);
    num_npcs = 0;
    bsp_free();
    mapmem_compact();
#if defined(MAPCYCLE) || defined(CHAINTEST)
    { heap_stats_t hs; sys_get_heap_stats(&hs); int lo = 0, hi = 8 << 20; while (hi - lo > 4096) { int mid = (lo + hi) / 2; void *volatile p = malloc(mid); if (p) { free(p); lo = mid; } else hi = mid; }
      debugf("heap after free: %d KB used, largest block %d KB\n", hs.used / 1024, lo / 1024); }
#ifdef HEAPDBG
    { extern void heapdbg_dump(void); heapdbg_dump();
      // where are the free regions? take the biggest blocks one after another
      void *held[6]; int nh = 0;
      for (; nh < 6; nh++) { int lo2 = 0, hi2 = 8 << 20; while (hi2 - lo2 > 4096) { int mid = (lo2 + hi2) / 2; void *volatile q = malloc(mid); if (q) { free(q); lo2 = mid; } else hi2 = mid; }
          if (lo2 < 65536) break;
          held[nh] = malloc(lo2); debugf("FREEBLOCK %p %d KB\n", held[nh], lo2 / 1024); }
      if (nh >= 2) { uint8_t *g = (uint8_t *)held[0] + 0; (void)g;
          // print the bytes between the two biggest blocks
          uint8_t *lo_end = (uint8_t *)held[0], *hi_start = (uint8_t *)held[1];
          if (hi_start < lo_end) { uint8_t *t = lo_end; lo_end = hi_start; hi_start = t; }
          (void)hi_start;
          debugf("GAP dump after first block:\n");
          uint32_t *w = (uint32_t *)((((uintptr_t)held[0] + 3356 * 1024) & ~7) );
          for (int r = 0; r < 24; r++) debugf("%p: %08lx %08lx %08lx %08lx\n", w + r * 4, w[r*4], w[r*4+1], w[r*4+2], w[r*4+3]);
      }
      while (nh > 0) free(held[--nh]); }
#endif
#endif
    if (!bsp_load(name)) {
        hud_message("Failed to load map");
        return false;
    }
    menu_draw_loading(0.5f);
    nav_load(name);
    // while the map's characters load, keep free what the renderer still has to allocate for it
    // (render_new_map: strips about 7 bytes a triangle, the face lists and bounds 28 bytes a face)
    // so a big map's models don't take it all and leave the renderer short
    studio_reserve = world.numtris * 7 + world.numfaces * 28 + world.numleafs * 3 + 64 * 1024;
    ents_spawn_all();
    npcs_spawn_all();
    npcs_mark_base();
    ents_mark_base_state();
    mapmem_apply(name);
    { extern void lights_map_start(void); lights_map_start(); }
    float origin[3] = {0, 0, 0};
    bool placed = false;
    if (landmark && landmark[0] && old_landmark) {
        for (int i = ents_find_class("info_landmark", 0); i >= 0; i = ents_find_class("info_landmark", i + 1)) {
            if (!strcasecmp(entities[i].targetname, landmark)) {
                float lm[3];
                memcpy(lm, entities[i].origin, 12);
                for (int k = 0; k < 3; k++) origin[k] = porigin[k] - old_landmark[k] + lm[k];
                ents_restore_globals(lm);
                npcs_restore_transition(lm);
                placed = true;
                break;
            }
        }
    }
    npc_scripts_init();
    menu_draw_loading(0.8f);
    studio_reserve = 48 * 1024;   // in play: a margin for everything else
    render_new_map();
    setup_sky();
    cam_ent = -1;
    if (!placed && debug_arrive) {
        for (int i = ents_find_class("info_landmark", 0); i >= 0; i = ents_find_class("info_landmark", i + 1)) {
            if (strcasecmp(entities[i].targetname, debug_arrive->landmark)) continue;
            // the low gravity a Xen map is entered with comes from a trigger_gravity in an earlier
            // map (c4a1c-c4a1f have none of their own): arrive with it, as the campaign would
            for (int k = 0; k < 3; k++) origin[k] = entities[i].origin[k] + debug_arrive->ofs[k];
            float raw[3] = {origin[0], origin[1], origin[2]};
            if (!strncasecmp(name, "c4a", 3)) { extern void pm_set_gravity(float g); pm_set_gravity(0.6f); }
            hud_reset();
            ents_player_teleported();
            int s = ents_find_class("info_player_start", 0);
            view_angles[0] = view_angles[2] = 0;
            view_angles[1] = s >= 0 ? entities[s].angles[1] : 0;
            extern bool pm_find_free_position_hull(float *origin, int usehull);
            extern void pm_set_ducked(void);
            extern bool pm_position_free(const float *pos);
            extern void pm_build_physents(void);
            pm_reset_player(origin);
            pm_build_physents();
            {   // the trigger can be up near the ceiling (a button-fired elevator): stand on the floor below
                static const float hmn[3] = {-16, -16, -36}, hmx[3] = {16, 16, 36};
                float down[3] = {origin[0], origin[1], origin[2] - 256};
                gtrace_t tr;
                game_trace(origin, down, hmn, hmx, TR_IGNORE_PLAYER | TR_IGNORE_MONSTERS, -1, &tr);
                if (!tr.startsolid) memcpy(origin, tr.endpos, 12);
            }
            float duck[3] = {origin[0], origin[1], origin[2] - 18};
            bool stand = pm_position_free(origin);
            if (!stand) { pm_set_ducked(); stand = !pm_position_free(duck); }   // a crawlspace (t0a0a)
            if (!stand) { memcpy(origin, duck, 12); pm_reset_player(origin); pm_set_ducked(); }
            else { pm_find_free_position(origin); pm_reset_player(origin); }
            {   // somewhere to stand? The previous map's trigger can be over a drop or in a stretch
                // the new map doesn't have (the tram line): then the map's own player start is better
                static const float dmn[3] = {-16, -16, -18}, dmx[3] = {16, 16, 18};
                float o2[3] = {origin[0], origin[1], origin[2] - (stand ? 18 : 0)};
                float d2[3] = {o2[0], o2[1], o2[2] - 96};
                gtrace_t tr;
                game_trace(o2, d2, dmn, dmx, TR_IGNORE_PLAYER | TR_IGNORE_MONSTERS, -1, &tr);
                float mv = fabsf(origin[0] - raw[0]) + fabsf(origin[1] - raw[1]);
                bool ok = bsp_leaf_for_point(origin) > 0 && (tr.startsolid || tr.fraction < 1) && mv < 160;
                // or over a pit with a trigger_hurt at the bottom (c2a3: the drop beside its start)
                for (int h = ents_find_class("trigger_hurt", 0); ok && h >= 0; h = ents_find_class("trigger_hurt", h + 1)) {
                    entity_t *he = &entities[h];
                    if (he->model <= 0 || he->removed || he->targetname[0]) continue;
                    bmodel_t *hb = &world.bmodels[he->model];
                    bool in = true;
                    for (int k = 0; k < 3; k++) {
                        float lo = origin[k] + (k == 2 ? -36 - 128 : -16), hi = origin[k] + (k == 2 ? 36 : 16);
                        if (hi < he->origin[k] + hb->mins[k] || lo > he->origin[k] + hb->maxs[k]) in = false;
                    }
                    if (in) ok = false;
                }
                if (!ok && ents_find_class("info_player_start", 0) >= 0) {
                    debugf("debug load %s: arrival %.0f %.0f %.0f unusable (moved %.0f, floor %d), using info_player_start\n", name, raw[0], raw[1], raw[2], mv, tr.fraction < 1);
                    break;   // placed stays false
                }
            }
            if (debug_arrive->target[0]) { extern void ents_fire_delayed(const char *n, float d); ents_fire_delayed(debug_arrive->target, debug_arrive->delay); }
            placed = true;
            break;
        }
    }
    if (!placed) {
        if (!strncasecmp(name, "c4a", 3)) { extern void pm_set_gravity(float g); pm_set_gravity(0.6f); }   // Xen (see above)
        hud_reset();
        ents_player_teleported();
        int s = ents_find_class("info_player_start", 0);
        if (s < 0) s = ents_find_class("info_player_deathmatch", 0);
        if (s >= 0) {
            memcpy(origin, entities[s].origin, 12);
            origin[2] += 1;
            pm_find_free_position(origin);
            view_angles[0] = 0;
            view_angles[1] = entities[s].angles[1];
            view_angles[2] = 0;
        }
        pm_reset_player(origin);
    } else {
        // the landmark offset can land outside the new map's geometry (the player kept walking
        // after the transition was triggered): move to the nearest free spot
        // keep crouching through a transition in a crawlspace (t0a0 -> t0a0a): standing up there
        // used to put the player somewhere else, often back into the return trigger
        extern bool pm_position_free(const float *pos);
        extern bool pm_find_free_position_hull(float *origin, int usehull);
        extern void pm_set_ducked(void);
        float st[3] = {origin[0], origin[1], origin[2]};
        bool stand_ok = false;
        if (!pduck) pm_find_free_position(origin);
        else {
            // ducked origin is the duck hull's centre: standing needs 18 units more above it
            extern void pm_build_physents(void);
            pm_reset_player(st);
            pm_build_physents();
            st[2] += 18;
            stand_ok = pm_position_free(st);
            if (stand_ok) memcpy(origin, st, 12);
            else pm_find_free_position_hull(origin, 1);
        }
        pm_reset_player(origin);
        if (pduck && !stand_ok) pm_set_ducked();
        pm_set_velocity(pvel);
        if (ents_player_driving()) pm_set_ontrain(true);
    }
    // world.cpp CWorld::Spawn / CBasePlayer: start dark, game title, chapter title
    if (flag_key("startdark")) hud_set_dark();
    if (flag_key("gametitle")) hud_show_game_title();
    const char *ct = ent_value(&entities[0], "chaptertitle");
    bool seen = false;
    for (int i = 0; i < num_visited; i++) if (!strcasecmp(visited[i], name)) seen = true;
    if (!seen && num_visited < 160) strncpy(visited[num_visited++], name, 15);
    if (ct && !seen) {
        strncpy(title_name, ct, sizeof(title_name) - 1);
        title_delay = 0.3f;
    }
    strncpy(cur_map, name, sizeof(cur_map) - 1);
    pm_get_origin(arrive_origin);
    memcpy(arrive_angles, view_angles, 12);
    player_map_start();
    weapons_map_start();
    game_trace_begin_frame();
    debugf("map %s start %.0f %.0f %.0f\n", name, origin[0], origin[1], origin[2]);
    { heap_stats_t hs; sys_get_heap_stats(&hs); int lo = 0, hi = 8 << 20; while (hi - lo > 4096) { int mid = (lo + hi) / 2; void *volatile p = malloc(mid); if (p) { free(p); lo = mid; } else hi = mid; }
      debugf("heap after load: %d KB used of %d KB, largest free block %d KB\n", hs.used / 1024, hs.total / 1024, lo / 1024);
#ifdef HEAPDBG
      { extern void heapdbg_dump(void); debugf("HEAPDUMP %s\n", name); heapdbg_dump(); }
#endif
    }
    return true;
}

// ---- saves (SRAM): slot 0 = autosave, slots 1..2 = manual saves (the older one is replaced) ----
typedef struct { uint32_t magic, serial; char map[32]; float o[3], a[3]; int skill; player_t pl; } save_t;
#define SAVE_MAGIC 0x484C3637   // bumped: global states and gravity in the slot
// SRAM 32KB: 3 slots of 10KB, each the player plus a snapshot of the level (entities, characters)
#define SAVE_SLOT_BYTES 10240
#define NUM_SAVE_SLOTS 3
#define SAVE_HDR 336
#define SAVE_GLOBALS 1024
_Static_assert(sizeof(save_t) <= SAVE_HDR, "save header too big");
static union { save_t s; uint8_t raw[SAVE_SLOT_BYTES]; } save_buf __attribute__((aligned(16)));
int ents_snapshot(uint8_t *b, int max, int base);
void ents_apply_snapshot(const uint8_t *b, int len, int base);
void npcs_mark_base(void);
int npcs_base_ents(void);
int npcs_snapshot(uint8_t *b, int max);
void npcs_apply_snapshot(const uint8_t *b, int len);
static bool sram_ok(void) { static int ok = -1; if (ok < 0) { sram_init(); ok = sram_detect() > 0; } return ok; }
// slots NUM_SAVE_SLOTS.. are on a Controller Pak in port 1, one note each (40 pages of 256 bytes)
#define PAK_SLOTS 3
#define ALL_SLOTS (NUM_SAVE_SLOTS + PAK_SLOTS)
static struct { bool valid; uint32_t serial; char map[32]; } save_dir[ALL_SLOTS];
static bool pak_mounted;
// is there a Controller Pak to use? (mounted on demand, unmounted when it is taken out)
bool game_pak_ready(void)
{
    bool there = joypad_get_accessory_type(JOYPAD_PORT_1) == JOYPAD_ACCESSORY_TYPE_CONTROLLER_PAK;
    if (!there) { if (pak_mounted) { cpakfs_unmount(JOYPAD_PORT_1); pak_mounted = false; } return false; }
    if (!pak_mounted) pak_mounted = cpakfs_mount(JOYPAD_PORT_1, "cpak1:/") >= 0;
    return pak_mounted;
}
static void pak_slot_name(int slot, char *out, int n) { snprintf(out, n, "cpak1:/NHLE.01-HL64 SAVE.%d", slot - NUM_SAVE_SLOTS + 1); }
// read / write a whole slot (or its first len bytes) wherever it lives
static bool slot_read(int slot, void *buf, int len)
{
    if (slot < NUM_SAVE_SLOTS) { sram_read(buf, slot * SAVE_SLOT_BYTES, len); return true; }
    if (!game_pak_ready()) return false;
    char nm[48]; pak_slot_name(slot, nm, sizeof(nm));
    FILE *f = fopen(nm, "rb");
    if (!f) return false;
    bool ok = fread(buf, 1, len, f) == (size_t)len;
    fclose(f);
    return ok;
}
static bool slot_write(int slot, const void *buf, int len)
{
    if (slot < NUM_SAVE_SLOTS) { sram_write((void *)buf, slot * SAVE_SLOT_BYTES, len); return true; }
    if (!game_pak_ready()) return false;
    char nm[48]; pak_slot_name(slot, nm, sizeof(nm));
    FILE *f = fopen(nm, "wb");
    if (!f) return false;
    bool ok = fwrite(buf, 1, len, f) == (size_t)len;
    fclose(f);
    return ok;
}

// read every slot header (at launch and after each write)
void game_saves_scan(void)
{
    bool ok = sram_ok();
    bool pak = game_pak_ready();
    for (int k = 0; k < ALL_SLOTS; k++) {
        save_dir[k].valid = false;
        if (k < NUM_SAVE_SLOTS ? !ok : !pak) continue;
        struct { uint32_t magic, serial; char map[32]; } h __attribute__((aligned(16)));
        if (!slot_read(k, &h, sizeof(h))) continue;
        if (h.magic != SAVE_MAGIC) continue;
        save_dir[k].valid = true;
        save_dir[k].serial = h.serial;
        memcpy(save_dir[k].map, h.map, 32);
        save_dir[k].map[31] = 0;
    }
}
// for the load menu: newest first. returns count; slots[i], labels[i]
int game_saves_list(int *slots, char (*labels)[48])
{
    int n = 0;
    for (int k = 0; k < NUM_SAVE_SLOTS; k++) if (save_dir[k].valid) slots[n++] = k;   // (the Controller Pak's: game_pak_saves_list)
    for (int a = 0; a < n; a++) for (int b = a + 1; b < n; b++)
        if (save_dir[slots[b]].serial > save_dir[slots[a]].serial) { int t = slots[a]; slots[a] = slots[b]; slots[b] = t; }
    for (int a = 0; a < n; a++)
        snprintf(labels[a], 48, "%s - %s", slots[a] == 0 ? "Autosave" : "Saved game", save_dir[slots[a]].map);
    return n;
}
// the Controller Pak's saves for the load menu: count; slots[i] (NUM_SAVE_SLOTS..)
int game_pak_saves_list(int *slots)
{
    int n = 0;
    for (int k = NUM_SAVE_SLOTS; k < ALL_SLOTS; k++) if (save_dir[k].valid) slots[n++] = k;
    return n;
}
bool game_save_exists(void)
{
    for (int k = 0; k < NUM_SAVE_SLOTS; k++) if (save_dir[k].valid) return true;
    return false;
}
static bool write_slot(int slot, const float *o, const float *a)
{
    if (slot < NUM_SAVE_SLOTS && !sram_ok()) { hud_message("No save memory"); return false; }
    if (slot >= NUM_SAVE_SLOTS && !game_pak_ready()) { hud_message("No Controller Pak"); return false; }
    uint32_t serial = 0;
    for (int k = 0; k < ALL_SLOTS; k++) if (save_dir[k].valid && save_dir[k].serial > serial) serial = save_dir[k].serial;
    memset(&save_buf, 0, sizeof(save_buf));
    save_buf.s.magic = SAVE_MAGIC;
    save_buf.s.serial = serial + 1;
    strncpy(save_buf.s.map, cur_map, 31);
    memcpy(save_buf.s.o, o, 12);
    memcpy(save_buf.s.a, a, 12);
    save_buf.s.skill = settings.skill;
    save_buf.s.pl = player;
    // level snapshot: [u16 ent bytes][ents][u16 npc bytes][npcs]
    int base = npcs_base_ents(), pos = SAVE_HDR;
    int ne = ents_snapshot(save_buf.raw + pos + 2, SAVE_SLOT_BYTES - pos - 2 - 2400 - SAVE_GLOBALS, base);
    save_buf.raw[pos] = ne & 255; save_buf.raw[pos + 1] = ne >> 8; pos += 2 + ne;
    int nn = npcs_snapshot(save_buf.raw + pos + 2, SAVE_SLOT_BYTES - pos - 2 - SAVE_GLOBALS);
    save_buf.raw[pos] = nn & 255; save_buf.raw[pos + 1] = nn >> 8;
    pos += 2 + nn;
    {   // the other maps visited (what was done in them), newest first, as many as fit
        int cpos = pos++, c = 0;
        int lim = SAVE_SLOT_BYTES - SAVE_GLOBALS;
        bool used[MAPMEM_N] = {0};
        for (;;) {
            int best = -1;
            for (int i = 0; i < MAPMEM_N; i++)
                if (!used[i] && mapmem[i].blob && strcasecmp(mapmem[i].map, cur_map) && (best < 0 || mapmem[i].age > mapmem[best].age)) best = i;
            if (best < 0) break;
            used[best] = true;
            int need = 16 + 4 + mapmem[best].ne + mapmem[best].nn;
            if (pos + need > lim) continue;
            memcpy(save_buf.raw + pos, mapmem[best].map, 16);
            uint16_t ne2 = mapmem[best].ne, nn2 = mapmem[best].nn;
            memcpy(save_buf.raw + pos + 16, &ne2, 2); memcpy(save_buf.raw + pos + 18, &nn2, 2);
            memcpy(save_buf.raw + pos + 20, mapmem[best].blob, ne2 + nn2);
            pos += need; c++;
        }
        save_buf.raw[cpos] = c;
    }
    {   // the last SAVE_GLOBALS bytes: player gravity (Xen) and the global states (env_global)
        extern int ents_globals_save(uint8_t *b, int max);
        extern float pm_get_gravity(void);
        uint8_t *g = save_buf.raw + SAVE_SLOT_BYTES - SAVE_GLOBALS;
        float grav = pm_get_gravity();
        memcpy(g, &grav, 4);
        ents_globals_save(g + 4, SAVE_GLOBALS - 4);
    }
    bool ok = slot_write(slot, save_buf.raw, SAVE_SLOT_BYTES);
    if (!ok) hud_message("The Controller Pak is full");
    game_saves_scan();
    return ok;
}
// trigger_autosave (the PC's autosave points in the maps): where the player is now
static void autosave(void) { float o[3]; pm_get_origin(o); write_slot(0, o, view_angles); }
// pause menu "Save game": an empty manual slot, else the oldest one
void game_save_manual(void)
{
    if (!in_game) return;
    int best = 1;
    for (int k = 1; k < NUM_SAVE_SLOTS; k++) {
        if (!save_dir[k].valid) { best = k; break; }
        if (save_dir[k].serial < save_dir[best].serial) best = k;
    }
    float o[3];
    pm_get_origin(o);
    if (write_slot(best, o, view_angles)) hud_message("Game saved");
}

// slots 1..NUM_SAVE_SLOTS-1 on the cartridge, NUM_SAVE_SLOTS.. on the Controller Pak
void game_save_to_slot(int slot)
{
    if (!in_game) return;
    if (slot < 1 || slot >= ALL_SLOTS) slot = 1;
    float o[3];
    pm_get_origin(o);
    if (write_slot(slot, o, view_angles)) hud_message(slot >= NUM_SAVE_SLOTS ? "Game saved to the Controller Pak" : "Game saved");
}

bool game_save_slot_info(int slot, char *map_out, int map_len)
{
    if (slot < 0 || slot >= ALL_SLOTS || !save_dir[slot].valid) return false;
    if (map_out && map_len > 0) {
        strncpy(map_out, save_dir[slot].map, map_len - 1);
        map_out[map_len - 1] = 0;
    }
    return true;
}
static bool load_save(int slot)
{
    if (slot < 0) {   // newest
        uint32_t s = 0;
        for (int k = 0; k < ALL_SLOTS; k++) if (save_dir[k].valid && save_dir[k].serial >= s) { s = save_dir[k].serial; slot = k; }
    }
    if (slot < 0 || slot >= ALL_SLOTS || !save_dir[slot].valid) return false;
    if (!slot_read(slot, save_buf.raw, SAVE_SLOT_BYTES)) return false;
    save_t sv = save_buf.s;
    mapmem_clear();
    num_visited = 0; noclip = false; end_requested = false;
    player_new_game();
    snd_music_stop();
    settings.skill = sv.skill;
    {
        extern void ents_globals_load(const uint8_t *b, int len);
        extern void pm_set_gravity(float g);
        const uint8_t *g = save_buf.raw + SAVE_SLOT_BYTES - SAVE_GLOBALS;
        float grav;
        memcpy(&grav, g, 4);
        ents_globals_load(g + 4, SAVE_GLOBALS - 4);
        pm_set_gravity(grav > 0.05f && grav <= 2 ? grav : 1);
    }
    in_game = load_map(sv.map, NULL, NULL);
    autosave_pending = false;   // don't overwrite the autosave just by loading
    if (!in_game) return false;
    player = sv.pl;
    {
        int pos = SAVE_HDR, ne = save_buf.raw[pos] | (save_buf.raw[pos + 1] << 8);
        if (pos + 2 + ne <= SAVE_SLOT_BYTES) {
            ents_apply_snapshot(save_buf.raw + pos + 2, ne, npcs_base_ents());
            pos += 2 + ne;
            int nn = save_buf.raw[pos] | (save_buf.raw[pos + 1] << 8);
            if (pos + 2 + nn <= SAVE_SLOT_BYTES) npcs_apply_snapshot(save_buf.raw + pos + 2, nn);
            pos += 2 + nn;
            // the other maps' remembered states
            int c = pos < SAVE_SLOT_BYTES - SAVE_GLOBALS ? save_buf.raw[pos++] : 0;
            for (int k = 0; k < c && k < MAPMEM_N; k++) {
                if (pos + 20 > SAVE_SLOT_BYTES - SAVE_GLOBALS) break;
                uint16_t ne2, nn2;
                memcpy(&ne2, save_buf.raw + pos + 16, 2); memcpy(&nn2, save_buf.raw + pos + 18, 2);
                if (pos + 20 + ne2 + nn2 > SAVE_SLOT_BYTES - SAVE_GLOBALS) break;
                uint8_t *blob = malloc(ne2 + nn2);
                if (blob) {
                    memcpy(mapmem[k].map, save_buf.raw + pos, 16); mapmem[k].map[15] = 0;
                    memcpy(blob, save_buf.raw + pos + 20, ne2 + nn2);
                    mapmem[k].blob = blob; mapmem[k].ne = ne2; mapmem[k].nn = nn2; mapmem[k].age = ++mapmem_clock;
                }
                pos += 20 + ne2 + nn2;
            }
        }
    }
    pm_reset_player(sv.o);
    // load_map took the "restart after death" snapshot and deployed the weapon while the player
    // was still the fresh one from player_new_game: take them again from the loaded player
    // (dying after a load used to restart without the suit and weapons, and the autosave of the
    // next level then kept that: no HUD, no weapons, chargers refused)
    { weapons_hidden = false; }
    game_set_camera(-1, 0, false);
    player_map_start();
    weapons_map_start();
    memcpy(view_angles, sv.a, 12);
    memcpy(arrive_origin, sv.o, 12);
    memcpy(arrive_angles, sv.a, 12);
    hud_message("Game loaded");
    return true;
}

static bool debug_load;   // the Debug menu's map loader
static bool start_game(const char *map)
{
    if (!strncmp(map, "*save", 5)) return load_save(map[5] ? atoi(map + 5) : -1);
    mapmem_clear();
    num_visited = 0;
    noclip = false;
    player_new_game();
    snd_music_stop();
    end_requested = false;
    arrive_t arr;
    debug_arrive = (debug_load && find_arrive(map, &arr)) ? &arr : NULL;
    debug_load = false;
    in_game = load_map(map, NULL, NULL);
    debug_arrive = NULL;
    return in_game;
}

static void leave_game(void)
{
    in_game = false;
    snd_stop_all();
    snd_music_stop();
    hud_reset();
    ents_player_teleported();
    settings_load();
    menu_open(false);
    snd_menu_music_start();
}

// autosaves start with Office Complex (c1a1): none in Hazard Course, the tram ride or Anomalous Materials
static bool autosave_allowed(void)
{
    if (mod_name[0]) {   // a mod: all but its training maps (ofboot0 -> ofboot*, ba_hazard1 -> ba_hazard*)
        int n = (int)strlen(train_map);
        while (n > 1 && train_map[n - 1] >= '0' && train_map[n - 1] <= '9') n--;
        return !train_map[0] || strncasecmp(cur_map, train_map, n);
    }
    return strncasecmp(cur_map, "t0", 2) && strncasecmp(cur_map, "c0", 2) && strncasecmp(cur_map, "c1a0", 4);
}
void game_autosave_tick(void)
{
    if (autosave_pending && in_game) {
        autosave_pending = false;
        if (autosave_allowed()) { autosave(); hud_message("Autosaved"); }
    }
}

static void do_pending_change(void)
{
    pending_change = false;
    if (!map_in_rom(pending_map)) {
        char b[96];
        snprintf(b, sizeof(b), "%s is not in this ROM", pending_map);
        hud_message(b);
        return;
    }
    float oldlm[3] = {0, 0, 0};
    bool have = false;
    for (int i = ents_find_class("info_landmark", 0); i >= 0; i = ents_find_class("info_landmark", i + 1)) {
        if (!strcasecmp(entities[i].targetname, pending_landmark)) {
            memcpy(oldlm, entities[i].origin, 12);
            have = true;
            break;
        }
    }
    if (have) { ents_save_globals(oldlm); npcs_save_transition(pending_landmark, oldlm); }
    mapmem_store(cur_map);   // after the characters going along were taken out of it
    char map[32], lm[48];
    strcpy(map, pending_map);
    strcpy(lm, pending_landmark);
    load_map(map, have ? lm : NULL, have ? oldlm : NULL);
}

// after a death: back to how the player entered this map (the PC loads the autosave)
static void restart_map(void)
{
    char map[32];
    float o[3], a[3];
    strcpy(map, cur_map);
    memcpy(o, arrive_origin, 12);
    memcpy(a, arrive_angles, 12);
    player_restore_map_start();
    hud_reset();
    load_map(map, NULL, NULL);
    pm_reset_player(o);
    memcpy(view_angles, a, 12);
    memcpy(arrive_origin, o, 12);
    memcpy(arrive_angles, a, 12);
}

// after a death the PC loads the most recent save (the last autosave point or the player's own
// save); with none yet, the map starts again from where the player came in
static void death_reload(void)
{
    if (!load_save(-1)) restart_map();
}

// ------------------------------------------------------------------ HUD
static bool paused;

static float hud_dt;
static void draw_hud(void);
// GoldSrc level change: the last frame stays on screen with "LOADING" over it
bool loading_overlay_active;
sprite_t *loading_lambda;   // loaded at boot
static void draw_hud_loading(void)
{
    draw_hud();
    font_begin(BLEND_ALPHA);
    font_color(RGBA32(255, 160, 0, 255));
    // the lambda and the text are centred on screen together
    extern sprite_t *loading_lambda;
    int tw = font_width(FONT_LARGE, "LOADING");
    int lw = loading_lambda ? loading_lambda->width + 5 : 0;
    int left = 160 - (lw + tw) / 2;
    font_draw_centered(FONT_LARGE, left + lw + tw / 2, 112, "LOADING");
    // the lambda coin just left of the text, at its own size (ui2n64 makes it 24 pixels: scaling
    // a bigger picture down with the RDP's bilinear filter would alias its detail), centred on
    // the letters' ink
    sprite_t *lam = loading_lambda;
    int t0, b0;
    if (lam && font_ink_rows(FONT_LARGE, 'L', &t0, &b0)) {
        int cy = 112 + (t0 + b0) / 2;
        rdpq_sync_pipe();
        rdpq_set_mode_standard();
        rdpq_mode_combiner(RDPQ_COMBINER_TEX);
        rdpq_mode_blender(RDPQ_BLENDER_MULTIPLY);
        rdpq_sprite_blit(lam, left, cy - lam->height / 2, NULL);
    }
}
static void draw_hud(void)
{
#ifndef NOHUD
    if (cam_ent < 0 && !paused) {
        player_draw_hud(hud_dt);
        weapons_draw_hud(hud_dt, true);   // crosshair is part of the HEV HUD
    }
#endif
    hud_draw_fade();
    hud_draw_messages();
    if (cam_ent < 0) hud_draw_train();
    if (player.dead && player_dead_time() > 2.5f) {
        font_begin(BLEND_ALPHA);
        font_color(RGBA32(255, 160, 0, 255));
        font_draw_centered(FONT_SMALL, 160, 200, "Press A to restart");
    }
    if (noclip || settings.show_stats) {
        font_begin(BLEND_ALPHA);
        font_color(RGBA32(255, 160, 0, 255));
        char b[96];
        if (noclip) font_draw(FONT_SMALL, 8, 222, "noclip");
        if (settings.show_stats) {
            float o[3];
            pm_get_origin(o);
            snprintf(b, sizeof(b), "%s  %.1f fps  %d tris  %d chars", world.name, fps_value, rstats.tris, rstats.npcs);
            font_draw(FONT_SMALL, 8, 8, b);
            snprintf(b, sizeof(b), "%.0f %.0f %.0f", o[0], o[1], o[2]);
            font_draw(FONT_SMALL, 8, 19, b);
        }
    }
    if (paused) menu_draw();
}

// ------------------------------------------------------------------ input
static float axis(int v, float dead)
{
    float f = v / 80.0f;
    if (fabsf(f) < dead) return 0;
    f = (f > 0 ? f - dead : f + dead) / (1 - dead);
    if (f > 1) f = 1;
    if (f < -1) f = -1;
    return f;
}

static joypad_port_t cur_port = JOYPAD_PORT_1;   // the controller of the player being handled
static void build_input(float dt, joypad_inputs_t in, joypad_buttons_t pressed)
{
    memset(&input, 0, sizeof(input));
    float sx = axis(in.stick_x, 0.12f), sy = axis(in.stick_y, 0.12f);
    float fwd = 0, side = 0;
    const float speed = 400;                       // cl_forwardspeed / cl_sidespeed
    float sens = settings.look_sens / 5.0f;
    float inv = settings.invert_y ? -1.0f : 1.0f;
    switch (settings.control_scheme) {
    case 0: {
        // stick = move (analog), C buttons = look (cl_yawspeed 210, cl_pitchspeed 225, with a
        // short ramp so taps can aim precisely), D-pad = move
        fwd = sy * speed;
        side = sx * speed;
        if (joypad_get_style(cur_port) == JOYPAD_STYLE_GCN) {   // the GameCube C-stick is analog
            float cx = axis(in.cstick_x, 0.15f), cy = axis(in.cstick_y, 0.15f);
            view_angles[1] -= (200.0f * cx * fabsf(cx) + 40.0f * cx) * sens * dt;
            view_angles[0] -= inv * (140.0f * cy * fabsf(cy) + 30.0f * cy) * sens * dt;
            break;
        }
        bool turning = in.btn.c_left || in.btn.c_right || in.btn.c_up || in.btn.c_down;
        turn_held = turning ? turn_held + dt : 0;
        float ramp = fminf(1.0f, 0.35f + turn_held * 2.5f);
        if (in.btn.c_left) view_angles[1] += 210.0f * sens * ramp * dt;
        if (in.btn.c_right) view_angles[1] -= 210.0f * sens * ramp * dt;
        if (in.btn.c_up) view_angles[0] -= inv * 225.0f * sens * ramp * dt;
        if (in.btn.c_down) view_angles[0] += inv * 225.0f * sens * ramp * dt;
        break;
    }
    case 1: {
        // stick = look (accelerating curve), C buttons / d-pad = move
        float yawrate = (200.0f * sx * fabsf(sx) + 40.0f * sx) * sens;
        float pitchrate = (140.0f * sy * fabsf(sy) + 30.0f * sy) * sens;
        view_angles[1] -= yawrate * dt;
        view_angles[0] -= inv * pitchrate * dt;
        if (in.btn.c_up) fwd += speed;
        if (in.btn.c_down) fwd -= speed;
        if (in.btn.c_left) side -= speed;
        if (in.btn.c_right) side += speed;
        break;
    }
    case 3: case 4: {
        // D-pad = move; the stick (3) or the C buttons (4) look; the other is free for actions
        if (in.btn.d_up) fwd += speed;
        if (in.btn.d_down) fwd -= speed;
        if (in.btn.d_left) side -= speed;
        if (in.btn.d_right) side += speed;
        if (settings.control_scheme == 3) {
            float yawrate = (200.0f * sx * fabsf(sx) + 40.0f * sx) * sens;
            float pitchrate = (140.0f * sy * fabsf(sy) + 30.0f * sy) * sens;
            view_angles[1] -= yawrate * dt;
            view_angles[0] -= inv * pitchrate * dt;
        } else {
            bool turning = in.btn.c_left || in.btn.c_right || in.btn.c_up || in.btn.c_down;
            turn_held = turning ? turn_held + dt : 0;
            float ramp = fminf(1.0f, 0.35f + turn_held * 2.5f);
            if (in.btn.c_left) view_angles[1] += 210.0f * sens * ramp * dt;
            if (in.btn.c_right) view_angles[1] -= 210.0f * sens * ramp * dt;
            if (in.btn.c_up) view_angles[0] -= inv * 225.0f * sens * ramp * dt;
            if (in.btn.c_down) view_angles[0] += inv * 225.0f * sens * ramp * dt;
        }
        break;
    }
    default:
        // GoldenEye 1.1: stick = forward/back + turn, C = look up/down + strafe
        view_angles[1] -= (180.0f * sx * fabsf(sx) + 30.0f * sx) * sens * dt;
        fwd = sy * speed;
        if (in.btn.c_up) view_angles[0] -= inv * 120.0f * sens * dt;
        if (in.btn.c_down) view_angles[0] += inv * 120.0f * sens * dt;
        if (in.btn.c_left) side -= speed;
        if (in.btn.c_right) side += speed;
        break;
    }
    if (view_angles[0] > 89) view_angles[0] = 89;
    if (view_angles[0] < -89) view_angles[0] = -89;
    view_angles[1] = fmodf(view_angles[1] + 360.0f, 360.0f);
    // Z fires, R is the secondary attack, L ducks; the D-pad picks weapons (left/right),
    // reloads (down) and switches the flashlight (up)
    // the action buttons go through the mapping in Options -> Controller Settings -> Button Mapping
    const uint8_t *bd = settings.bind;
    pad_stick_update(&in);
    bool b_jump = pad_held(&in, bd[BIND_JUMP]), b_duck = pad_held(&in, bd[BIND_DUCK]);
    if (b_jump) input.buttons |= IN_JUMP;
    if (b_duck) input.buttons |= IN_DUCK;
    {   // PS2-style crouch-jump: keep jump held after jumping and the legs tuck up in the air
        static PCTX float a_held;
        extern int pm_get_groundent(void);
        a_held = b_jump ? a_held + dt : 0;
        extern int pm_get_waterlevel(void);
        if (a_held > 0.2f && pm_get_groundent() < 0 && !noclip && pm_get_waterlevel() < 2) input.buttons |= IN_DUCK;
    }
    if (pad_held(&in, bd[BIND_USE])) input.buttons |= IN_USE;
    weapon_fire = pad_held(&in, bd[BIND_FIRE]);
    weapon_fire2 = pad_held(&in, bd[BIND_ALTFIRE]);
    weapon_reload = pad_pressed(&pressed, bd[BIND_RELOAD]);
    // a GameCube controller (JoyBus, through a plug adapter): X reloads and Y uses unless the
    // mapping already gives them a job
    bool gcn = joypad_get_style(cur_port) == JOYPAD_STYLE_GCN;
    if (gcn) {
        bool x_bound = false, y_bound = false;
        for (int i = 0; i < NUM_BINDS; i++) { x_bound |= bd[i] == PAD_X; y_bound |= bd[i] == PAD_Y; }
        if (!x_bound && pressed.x) weapon_reload = true;
        if (!y_bound && in.btn.y) input.buttons |= IN_USE;
    }
    weapon_select = pad_pressed(&pressed, bd[BIND_NEXTWEAP]) ? 1 : (pad_pressed(&pressed, bd[BIND_PREVWEAP]) ? -1 : 0);
    if (pad_pressed(&pressed, bd[BIND_FLASHLIGHT]) && !(settings.cheats && b_duck)) player_toggle_flashlight();
    // driving a train: forward/back change speed in steps, a deliberate sidestep gets off
    if (ents_player_driving()) {
        if (fwd > speed * 0.5f) input.buttons |= IN_FORWARD;
        if (fwd < -speed * 0.5f) input.buttons |= IN_BACK;
        if (side < -speed * 0.75f) input.buttons |= IN_MOVELEFT;
        if (side > speed * 0.75f) input.buttons |= IN_MOVERIGHT;
        fwd = side = 0;
        input.buttons &= ~(IN_JUMP | IN_DUCK);
    } else {
        if (fwd > 0) input.buttons |= IN_FORWARD;
        if (fwd < 0) input.buttons |= IN_BACK;
        if (side < 0) input.buttons |= IN_MOVELEFT;
        if (side > 0) input.buttons |= IN_MOVERIGHT;
    }
    input.forward = fwd;
    input.side = side;
    {   // the wished move in world space (pushables use it: a cart blocks the player's velocity)
        extern float g_wish_move[2];
        float yr = view_angles[1] * (float)M_PI / 180;
        g_wish_move[0] = cosf(yr) * fwd + sinf(yr) * side;
        g_wish_move[1] = sinf(yr) * fwd - cosf(yr) * side;
    }
    if (noclip) {
        if (b_jump) input.up += speed;
        if (b_duck) input.up -= speed;
    }
    // cheats: duck + flashlight toggles noclip, duck + reload gives every weapon (impulse 101)
    if (settings.cheats && b_duck && pad_pressed(&pressed, bd[BIND_FLASHLIGHT])) noclip = !noclip;
    if ((settings.cheats && b_duck && pad_pressed(&pressed, bd[BIND_RELOAD])) || dbg_give_all) {
        dbg_give_all = false;
        static const char *all[] = {"item_suit", "weapon_crowbar", "weapon_9mmhandgun", "weapon_357", "weapon_9mmAR", "weapon_shotgun",
                                    "weapon_crossbow", "weapon_rpg", "weapon_gauss", "weapon_egon", "weapon_hornetgun",
                                    "weapon_handgrenade", "weapon_tripmine", "weapon_satchel", "weapon_snark"};
        player.suit = true;
        player.weapons |= 1u << WEAPON_SUIT;
        for (unsigned i = 1; i < sizeof(all) / sizeof(all[0]); i++) { weapons_give(all[i]); weapons_give(all[i]); }
        for (int k = 0; k < 5; k++) { weapons_give_ammo("ammo_9mmbox"); weapons_give_ammo("ammo_ARgrenades"); weapons_give_ammo("ammo_buckshot");
            weapons_give_ammo("ammo_357"); weapons_give_ammo("ammo_crossbow"); weapons_give_ammo("ammo_rpgclip"); weapons_give_ammo("ammo_gaussclip"); }
        player.armor = 100;
        player.longjump = true;   // impulse 101 gives item_longjump too
        weapon_reload = false;
        debugf("cheat: all weapons\n");
    }
    if (dbg_noclip != dbg_noclip_prev) { noclip = dbg_noclip; dbg_noclip_prev = dbg_noclip; }
    if (!settings.cheats && !dbg_noclip) noclip = false;
    input.noclip = noclip;
    memcpy(input.viewangles, view_angles, 12);
}

// ------------------------------------------------------------------ view (cl_dll/view.cpp V_CalcBob/V_CalcRoll)
static float calc_bob(const float *vel, float t)
{
    const float cl_bob = 0.01f, cl_bobcycle = 0.8f, cl_bobup = 0.5f;
    float cycle = t - (int)(t / cl_bobcycle) * cl_bobcycle;
    cycle /= cl_bobcycle;
    if (cycle < cl_bobup) cycle = M_PI * cycle / cl_bobup;
    else cycle = M_PI + M_PI * (cycle - cl_bobup) / (1.0f - cl_bobup);
    float bob = sqrtf(vel[0] * vel[0] + vel[1] * vel[1]) * cl_bob;
    bob = bob * 0.3f + bob * 0.7f * sinf(cycle);
    if (bob > 4) bob = 4;
    if (bob < -7) bob = -7;
    return bob;
}

static float calc_roll(const float *angles, const float *vel)
{
    const float rollangle = 2.0f, rollspeed = 200.0f;
    float y = angles[1] * M_PI / 180;
    float right[3] = {sinf(y), -cosf(y), 0};
    float side = vel[0] * right[0] + vel[1] * right[1];
    float sign = side < 0 ? -1 : 1;
    side = fabsf(side);
    side = side < rollspeed ? side * rollangle / rollspeed : rollangle;
    return side * sign;
}

// trigger_camera view: from the camera entity, turned towards its target (CTriggerCamera::FollowTarget)
static void camera_view(float dt, float *eye, float *ang)
{
    entity_t *c = &entities[cam_ent];
    memcpy(eye, c->origin, 12);
    float tgt[3];
    bool have = false;
    int t = c->target[0] ? ents_find_targetname(c->target, 1) : -1;
    if (t >= 0) {
        if (npc_origin_for_entity(t, tgt)) have = true;
        else {
            memcpy(tgt, entities[t].origin, 12);
            if (entities[t].model > 0) {
                bmodel_t *bm = &world.bmodels[entities[t].model];
                for (int k = 0; k < 3; k++) tgt[k] += (bm->mins[k] + bm->maxs[k]) * 0.5f;
            }
            have = true;
        }
    }
    if (have) {
        float d[3] = {tgt[0] - eye[0], tgt[1] - eye[1], tgt[2] - eye[2]};
        float goal[3] = {-atan2f(d[2], sqrtf(d[0] * d[0] + d[1] * d[1])) * 180 / M_PI, atan2f(d[1], d[0]) * 180 / M_PI, 0};
        if (cam_snap) { memcpy(cam_angles, goal, 12); cam_snap = false; }
        for (int k = 0; k < 2; k++) {
            float dd = fmodf(goal[k] - cam_angles[k] + 540.0f, 360.0f) - 180.0f;
            cam_angles[k] += dd * fminf(1.0f, 2.5f * dt);
        }
    } else if (cam_snap) {
        memcpy(cam_angles, c->angles, 12);
        cam_snap = false;
    }
    memcpy(ang, cam_angles, 12);
}

// ------------------------------------------------------------------ scripted input for automated tests
#ifdef TESTKEYS
// "time:key[:hold]" separated by spaces; keys: A B Z S(start) R L DU DD DL DR CU CD CL CR SU SD SL SR
static void test_keys(float t, joypad_inputs_t *in, joypad_buttons_t *pressed)
{
    static const char *script = TESTKEYS;
    static float last_t;
    const char *p = script;
    while (*p) {
        float at, hold = 0.1f;
        char key[4] = {0};
        int n = 0;
        if (sscanf(p, "%f:%3[A-Z]%n", &at, key, &n) < 2) break;
        p += n;
        if (*p == ':') { int m = 0; sscanf(p + 1, "%f%n", &hold, &m); p += 1 + m; }
        while (*p == ' ' || *p == ',') p++;
        bool down = t >= at && t < at + hold;
        bool edge = last_t < at && t >= at;
#define K(name, field) if (!strcmp(key, name)) { if (down) in->btn.field = 1; if (edge) pressed->field = 1; }
        K("A", a) K("B", b) K("Z", z) K("S", start) K("R", r) K("L", l)
        K("DU", d_up) K("DD", d_down) K("DL", d_left) K("DR", d_right)
        K("CU", c_up) K("CD", c_down) K("CL", c_left) K("CR", c_right)
#undef K
        if (down && !strcmp(key, "SU")) in->stick_y = 80;
        if (down && !strcmp(key, "SD")) in->stick_y = -80;
        if (down && !strcmp(key, "SL")) in->stick_x = -80;
        if (down && !strcmp(key, "SR")) in->stick_x = 80;
    }
    last_t = t;
}
#endif


// ------------------------------------------------------------------ Head-To-Head (h2h.c)
// Each frame: the world moves once (doors, items, projectiles of the world) with player 1's
// context in, then each player in turn: the other's damage, input from their own controller,
// movement, the suit and weapons, their view. Then the screen: player 1 on top, player 2 below.
static int pause_owner;
static void h2h_hud(void)
{
#ifndef NOHUD
    if (!paused) {
        player_draw_hud(hud_dt);
        weapons_draw_hud(hud_dt, true);
    }
#endif
    hud_draw_fade();
    h2h_draw_hud(h2h_cur);
}

static void h2h_render(void)
{
    render_begin();
    for (int p = 0; p < 2; p++) {
        h2h_switch(p);
        hud_y0 = p * 120; hud_h = 120;
        float eye[3], ang[3];
        h2h_view(p, eye, ang);
        render_view(eye, ang, h2h_hud, 0, p * 120, 320, 120);
    }
    hud_y0 = 0; hud_h = 240;
    rdpq_set_scissor(0, 0, 320, 240);
    rdpq_set_mode_fill(RGBA32(0, 0, 0, 255));
    rdpq_fill_rectangle(0, 119, 320, 121);   // the line between the halves
    rdpq_set_mode_standard();
    if (paused) menu_draw();
    render_end();
}

static bool any_button(joypad_buttons_t b) { return b.a || b.b || b.z || b.l || b.r; }

#ifdef H2HTRACE
#define HT(x) do { if (game_clock > H2HTRACE) debugf("HT %s\n", x); } while (0)
#else
#define HT(x)
#endif
static void h2h_frame(float dt)
{
    joypad_inputs_t in[2];
    joypad_buttons_t pr[2];
    for (int k = 0; k < 2; k++) {
        in[k] = joypad_get_inputs(k ? JOYPAD_PORT_2 : JOYPAD_PORT_1);
        pr[k] = joypad_get_buttons_pressed(k ? JOYPAD_PORT_2 : JOYPAD_PORT_1);
    }
#ifdef TESTKEYS
    test_keys(game_clock, &in[0], &pr[0]);
#endif
#ifdef TESTKEYS2
    {   // player 2's script (the same format; run with its own clock so the edges are its own)
        static float t2;
        t2 += dt;
        static const char *s2 = TESTKEYS2;
        joypad_inputs_t *ip = &in[1]; joypad_buttons_t *pp = &pr[1];
        const char *p = s2; static float last2;
        while (*p) {
            float at, hold = 0.1f; char key[4] = {0}; int n = 0;
            if (sscanf(p, "%f:%3[A-Z]%n", &at, key, &n) < 2) break;
            p += n;
            if (*p == ':') { int m = 0; sscanf(p + 1, "%f%n", &hold, &m); p += 1 + m; }
            while (*p == ' ' || *p == ',') p++;
            bool down = t2 >= at && t2 < at + hold, edge = last2 < at && t2 >= at;
#define K2(name, field) if (!strcmp(key, name)) { if (down) ip->btn.field = 1; if (edge) pp->field = 1; }
            K2("A", a) K2("B", b) K2("Z", z) K2("R", r) K2("L", l) K2("CL", c_left) K2("CR", c_right) K2("CU", c_up) K2("CD", c_down)
#undef K2
            if (down && !strcmp(key, "SU")) ip->stick_y = 80;
            if (down && !strcmp(key, "SD")) ip->stick_y = -80;
            if (down && !strcmp(key, "SL")) ip->stick_x = -80;
            if (down && !strcmp(key, "SR")) ip->stick_x = 80;
        }
        last2 = t2;
    }
#endif
    {   // the listener is player 1 (each player's own sounds play at full volume for both)
        float e[3], a[3];
        h2h_view(0, e, a);
        float y = a[1] * M_PI / 180, right[3] = {sinf(y), -cosf(y), 0};
        snd_update(e, right);
    }
    // ---- pause menu (either player's Start; that player drives it)
    if (menu_is_open()) {
        char map[32] = "";
        menu_action_t act = menu_update(dt, in[pause_owner], pr[pause_owner], map, sizeof(map));
        if (act == MENU_ACT_LEAVE) { h2h_end(); leave_game(); return; }
        paused = menu_is_open();
        if (paused) { h2h_render(); return; }
    }
    paused = false;
    for (int k = 0; k < 2; k++)
        if (pr[k].start) { pause_owner = k; menu_open(true); paused = true; h2h_render(); return; }

    hud_update(dt);
    hud_dt = dt;
    // ---- the world, with player 1's context
    HT("world");
    h2h_switch(0);
    h2h_inflictor = -1;
    pm_clear_basevelocity();
    ents_think(dt);
    HT("ents");
    { extern void lights_think(float dt); lights_think(dt); }
    game_trace_begin_frame();
    npcs_think(dt);
    HT("npcs");
    // ---- each player
    bool over = h2h_intermission();
    for (int p = 0; p < 2; p++) {
        h2h_switch(p);
        if (p == 1) {
            extern void ents_touch_only(float dt);
            pm_clear_basevelocity();
            ents_touch_only(dt);
            npcs_items_touch();
        }
        HT("turn");
        h2h_turn_begin(p);
        HT("begun");
        cur_port = p ? JOYPAD_PORT_2 : JOYPAD_PORT_1;
#ifdef H2HITEM
        if (p == 1) {   // test: player 2 walks over every item in turn
            static float nt = 5; static int k = -1;
            if (game_clock > nt) {
                nt = game_clock + 1.5f;
                for (int i = k + 1; i < num_npcs; i++)
                    if (npc_is_item(i) && !entities[npcs[i].ent].removed) {
                        k = i;
                        float o[3] = {npcs[i].origin[0], npcs[i].origin[1], npcs[i].origin[2] + 40};
                        extern void pm_set_origin(const float *o); pm_set_origin(o);
                        debugf("H2HITEM p2 to %s\n", entities[npcs[i].ent].classname);
                        break;
                    }
            }
        }
#endif
#ifdef H2HAIM
        if (p == 1 && game_clock > 6) {   // test: player 2 turns to player 1 and holds the trigger
            extern void h2h_origin(int p, float *o);
            float a[3], b[3]; h2h_origin(0, a); pm_get_origin(b);
            static bool moved;
            if (!moved) {   // next to player 1, where there is room
                moved = true;
                static const float off[8][2] = {{160, 0}, {-160, 0}, {0, 160}, {0, -160}, {120, 120}, {-120, 120}, {120, -120}, {-120, -120}};
                for (int k = 0; k < 8; k++) {
                    float o[3] = {a[0] + off[k][0], a[1] + off[k][1], a[2]};
                    if (pm_position_free(o) && game_visible(a, o)) { extern void pm_set_origin(const float *o); pm_set_origin(o); memcpy(b, o, 12); debugf("H2HAIM moved p2 to %.0f %.0f %.0f\n", o[0], o[1], o[2]); break; }
                }
            }
            view_angles[1] = atan2f(a[1] - b[1], a[0] - b[0]) * 180 / M_PI;
            view_angles[0] = -atan2f(a[2] - b[2], sqrtf((a[0] - b[0]) * (a[0] - b[0]) + (a[1] - b[1]) * (a[1] - b[1]))) * 180 / M_PI;
            in[1].btn.z = 1;
        }
#endif
#ifdef H2HDBG
        { static float nd; if (p == 0 && game_clock > nd) { nd = game_clock + 1; extern void h2h_debug(void); h2h_debug(); debugf("   hp p%d %.0f\n", p, player.health); } }
        if (p == 1) { static float nd2; if (game_clock > nd2) { nd2 = game_clock + 1; debugf("   hp p1 %.0f\n", player.health); } }
#endif
        joypad_inputs_t pin = in[p];
        joypad_buttons_t ppr = pr[p];
        if (over) { memset(&pin, 0, sizeof(pin)); memset(&ppr, 0, sizeof(ppr)); }
        build_input(dt, pin, ppr);
        int newly = input.buttons & ~prev_buttons;
        prev_buttons = input.buttons;
        if (player.dead) {
            h2h_turn_dead(p, any_button(pr[p]));
            input.forward = input.side = input.up = 0;
            input.buttons = 0;
            weapon_fire = weapon_fire2 = weapon_reload = false;
            weapon_select = 0;
        }
        float origin[3], vofs[3], vel[3], punch[3];
        if ((input.buttons & IN_USE) && player_alive()) {
            pm_get_origin(origin);
            pm_get_view_ofs(vofs);
            float eye0[3] = {origin[0] + vofs[0], origin[1] + vofs[1], origin[2] + vofs[2]};
            float y = view_angles[1] * M_PI / 180, pi = view_angles[0] * M_PI / 180;
            float fwd[3] = {cosf(pi) * cosf(y), cosf(pi) * sinf(y), -sinf(pi)};
            ents_player_use_hold(eye0, fwd, (newly & IN_USE) != 0);
        }
        HT("pm");
        h2h_inflictor = -1;
        pm_run(&input, dt);
        pm_unstick(dt);
        HT("think");
        player_think(dt);
        {   // at a gun's controls (stalkyard2): the view aims it and the trigger fires it
            extern bool ents_tank_driving(void); extern void ents_tank_input(const float *view, bool fire);
            weapons_hidden = ents_tank_driving();
            if (weapons_hidden) { ents_tank_input(view_angles, weapon_fire); weapon_fire = weapon_fire2 = false; }
        }
        HT("weap");
        weapons_think(dt, view_angles, weapon_fire, weapon_fire2, weapon_reload, weapon_select, !noclip && !over);
        h2h_inflictor = -1;
        pm_get_origin(origin);
        pm_get_view_ofs(vofs);
        pm_get_velocity(vel);
        pm_get_punch(punch);
        float eye[3] = {origin[0] + vofs[0], origin[1] + vofs[1], origin[2] + vofs[2]};
        if (!noclip && !player.dead) eye[2] += calc_bob(vel, game_clock);
        float ang[3] = {view_angles[0] + punch[0], view_angles[1] + punch[1], view_angles[2] + punch[2]};
        ang[2] += calc_roll(view_angles, vel);
        if (player.dead) ang[2] = 80;
        if (shake_end > game_clock) {
            float a = shake_amp * (shake_end - game_clock) / (shake_dur > 0 ? shake_dur : 1);
            for (int k = 0; k < 3; k++) eye[k] += a * ((rand() % 200) - 100) / 100.0f * 0.5f;
            ang[2] += a * sinf(game_clock * shake_freq) * 0.5f;
        }
        memcpy(last_eye, eye, 12);
        memcpy(last_ang, ang, 12);
        HT("end");
        h2h_turn_end(p, eye, ang, dt, weapon_fire && player_alive());
    }
    HT("render");
    cur_port = JOYPAD_PORT_1;
    if (h2h_think(dt, any_button(pr[0]) || any_button(pr[1]))) {
        h2h_end();
        leave_game();
        menu_open_h2h();
#ifdef H2HTHENSP
        { extern bool test_then_sp; test_then_sp = true; }
#endif
        return;
    }
    h2h_render();
    HT("done");
}

// a Head-To-Head match on a map: load it, then both players in
static void start_h2h(const char *map, int c1, int c2, int frags, int minutes)
{
    h2h_end();
    if (!start_game(map)) return;
    title_delay = 0;
    hud_reset();
    h2h_begin(c1, c2, frags, minutes);
#ifdef H2HGIVE
    {   // test: player 1 holds this gun (weapons.h id)
        extern void weapons_test_select(int id);
        weapons_give("weapon_shotgun"); weapons_give("weapon_9mmAR"); weapons_give("weapon_crossbow");
        weapons_give_ammo("ammo_buckshot");
        weapons_test_select(H2HGIVE);
    }
#endif
#ifdef H2HPOS
    { float tp[5] = {H2HPOS}; pm_reset_player(tp); view_angles[1] = tp[3]; view_angles[0] = tp[4]; }
#endif
#ifdef H2HPOS2
    { h2h_switch(1); float tp[5] = {H2HPOS2}; pm_reset_player(tp); view_angles[1] = tp[3]; view_angles[0] = tp[4]; h2h_switch(0); }
#endif
}

// ------------------------------------------------------------------ main
#ifdef WATCHDOG
static volatile int wd_frames, wd_last, wd_stall;
static void wd_cb(int ovfl)
{
    (void)ovfl;
    if (wd_frames == wd_last) { if (++wd_stall >= 20) { debugf("WATCHDOG: main loop stalled\n"); assertf(0, "watchdog"); } }
    else wd_stall = 0;
    wd_last = wd_frames;
}
#endif
#define TR(x) do { if (trace_frames > 0) debugf("%s\n", x); } while (0)
int main(void)
{
    // the game needs 8 MB: say so, instead of running out of memory at the menu
    assertf(is_memory_expanded(), "Half-Life 64 needs the Expansion Pak (8 MB of memory).\n"
            "Turn the Expansion Pak on in your emulator's settings for this ROM, or put one in your N64.");
#ifdef HL64_DEBUG
    // the debug log (test builds only): on a flashcart with no PC listening, every line can stall
    // the game (an EverDrive's USB write waits up to 100 ms for a host that isn't there) and the
    // IS-Viewer buffer sits in the cartridge's own address space, which an EverDrive lets it write
    debug_init_isviewer();
    debug_init_usblog();
#endif
    dfs_init(DFS_DEFAULT_LOCATION);
    asset_init_compression(2);
    asset_init_compression(3);   // maps are Shrinkler-compressed
    joypad_init();
    render_init();
    snd_init();
    pm_init();
    hud_init();
    skill_init();
    player_new_game();
    weapons_hud_init();   // HUD sprites stay loaded: allocate them before any map
    loading_lambda = sprite_load("rom:/ui/lambda.sprite");
    {   // newlib allocates FILE structs in blocks the first time many files are open at once and
        // never frees them: open a dozen now so that block sits at the bottom of the heap instead
        // of splitting it in the middle of a map (which left later maps without room to load)
        FILE *fs[12];
        for (int i = 0; i < 12; i++) fs[i] = fopen("rom:/titles.txt", "rb");
        for (int i = 0; i < 12; i++) if (fs[i]) fclose(fs[i]);
    }
    {   // printf of floats allocates newlib's big-number cache on first use and keeps it forever;
        // do it now so it isn't left in the middle of a map's memory (it split the heap)
        char tmp[64];
        volatile float vals[] = {0.5f, 123.456f, 1e-7f, 98765.4321f, 3.0e8f, -0.001f};
        for (int i = 0; i < 6; i++) { snprintf(tmp, sizeof(tmp), "%f %.1f %e %g", vals[i], vals[i], vals[i], vals[i]); (void)tmp; }
    }
    game_saves_scan();
    load_maplist();
    menu_init();
    debugf("HL64 boot: %d maps, heap %d KB\n", num_maps, (int)(get_memory_size() / 1024));
#ifdef RDPVALIDATE
    rdpq_debug_start();
#endif
#ifndef H2HSTART
    { void intro_play(void); intro_play(); }   // the Valve intro, then the libdragon and tiny3d cards
#endif
    menu_open(false);
    snd_menu_music_start();

#ifdef H2HMENUMAP
    menu_open_h2h();
#endif
#ifdef H2HSTART
    menu_close();
#ifndef H2HFRAGS
#define H2HFRAGS 50
#endif
    start_h2h(H2HSTART, 0, 1, H2HFRAGS, 0);
    settings.show_stats = true;
#endif
#ifdef AUTOSTART_MAP
    menu_close();
#ifdef DEBUGWARP
    debug_load = true;
#endif
    start_game(AUTOSTART_MAP);
#ifdef TRACESTART
    trace_frames = TRACESTART;
#endif
    settings.show_stats = true;
    settings.cheats = true;
#ifdef TESTPOS
    { float tp[5] = {TESTPOS}; pm_reset_player(tp); view_angles[1] = tp[3]; view_angles[0] = tp[4]; }
#ifdef TESTDUCK
    { extern void pm_set_ducked(void); pm_set_ducked(); }
#endif
#ifdef TESTNOCLIP
    settings.cheats = true; dbg_noclip = true; dbg_god = true; player.suit = true; dbg_give_all = true;
#endif
#ifdef TESTGOD
    settings.cheats = true; dbg_god = true; player.suit = true; dbg_give_all = true;
#endif
#endif
#endif

#ifdef WATCHDOG
    timer_init();
    new_timer(TIMER_TICKS(1000000), TF_CONTINUOUS, wd_cb);
#endif
    uint64_t last = get_ticks();
    float fps_acc = 0; int fps_frames = 0;
    for (;;) {
#ifdef WATCHDOG
        wd_frames++;
#endif
        TR("T"); uint64_t now = get_ticks();
        float dt = TICKS_DISTANCE(last, now) / (float)TICKS_PER_SECOND;
        last = now;
        if (dt > 0.1f) dt = 0.1f;
        if (dt < 0.001f) dt = 0.001f;
        game_clock += dt;
        fps_acc += dt; fps_frames++;
        if (fps_acc >= 1.0f) {
            fps_value = fps_frames / fps_acc;
            float po[3]; pm_get_origin(po);
            debugf("t=%.1f ai %.1fms fps %.1f tris %d ents %d npcs %d leaf %d pos %.0f %.0f %.0f yaw %.0f%s\n", game_clock, TICKS_TO_US(prof_npc) / 1000.0f / (fps_frames ? fps_frames : 1), fps_value, rstats.tris,
                   rstats.ents, rstats.npcs, rstats.leaf, po[0], po[1], po[2], view_angles[1],
                   in_game ? "" : " (menu)");
            {   // per-frame CPU milliseconds: game logic, then the renderer's parts (wait = for a free framebuffer)
                float k = 1.0f / 1000.0f / (fps_frames ? fps_frames : 1);
                debugf("  prof lights %.1f gtb %.1f ents %.1f npc %.1f pm %.1f play %.1f | rend %.1f: vis %.1f wait %.1f sky %.1f world %.1f mdl %.1f (brush %.1f npc %.1f)\n",
                       TICKS_TO_US(prof_lights) * k, TICKS_TO_US(prof_gtb) * k, TICKS_TO_US(prof_ents) * k, TICKS_TO_US(prof_npc) * k, TICKS_TO_US(prof_pm) * k, TICKS_TO_US(prof_play) * k,
                       TICKS_TO_US(prof_rend) * k, TICKS_TO_US(rstats.t_vis) * k, TICKS_TO_US(rstats.t_wait) * k, TICKS_TO_US(rstats.t_sky) * k,
                       TICKS_TO_US(rstats.t_world) * k, TICKS_TO_US(rstats.t_ents) * k, TICKS_TO_US(rstats.t_bents) * k, TICKS_TO_US(rstats.t_npcs) * k);
                prof_lights = prof_gtb = prof_ents = prof_pm = prof_play = prof_rend = 0;
                rstats.t_vis = rstats.t_wait = rstats.t_sky = rstats.t_world = rstats.t_ents = rstats.t_bents = rstats.t_npcs = 0;
            }
            fps_acc = 0; fps_frames = 0; prof_npc = 0;
        }

        TR("j"); joypad_poll(); TR("J");
        joypad_inputs_t in = joypad_get_inputs(JOYPAD_PORT_1);
        joypad_buttons_t pressed = joypad_get_buttons_pressed(JOYPAD_PORT_1);
#ifdef TESTKEYS
        test_keys(game_clock, &in, &pressed);
#endif
#ifdef MAPCYCLE
        // automated test: load every map in the ROM in turn and render it from a few angles
        {
#ifndef MAPCYCLE_START
#define MAPCYCLE_START 0
#endif
            static int cyc = MAPCYCLE_START - 1; static float next;
#ifdef ARRIVECYCLE
            { static int lc = -1; if (in_game && cyc >= MAPCYCLE_START && lc != cyc && game_clock >= next - 0.3f) { lc = cyc; float o[3]; pm_get_origin(o);
                debugf("SETTLED %s at %.0f %.0f %.0f leaf %d tris %d\n", maplist[cyc], o[0], o[1], o[2], bsp_leaf_for_point(o), (int)rstats.tris); } }
#endif
            if (game_clock >= next) {
                cyc++;
                if (cyc >= num_maps) { debugf("MAPCYCLE DONE\n"); cyc = 0; }
                heap_stats_t hs; sys_get_heap_stats(&hs);
                debugf("MAPCYCLE %d %s heap used %d KB of %d KB\n", cyc, maplist[cyc], hs.used / 1024, hs.total / 1024);
                menu_close();
#ifdef ARRIVECYCLE
                debug_load = true;
#endif
                start_game(maplist[cyc]);
#ifdef ARRIVECYCLE
                { float o[3]; pm_get_origin(o); debugf("ARRIVE %s at %.0f %.0f %.0f leaf %d\n", maplist[cyc], o[0], o[1], o[2], bsp_leaf_for_point(o)); }
                next = game_clock + 2.0f;
                continue;
#endif
                player.suit = true; weapons_give("weapon_crossbow");
                dbg_give_all = true; dbg_god = true;
                player.flashlight = true;
                next = game_clock + 3.5f;
            }
            memset(&in, 0, sizeof(in)); memset(&pressed, 0, sizeof(pressed));
            view_angles[1] = fmodf(game_clock * 90.0f, 360.0f);
            // exercise effects: fire, gibs, blood, a save and a load
            {
                float ph = fmodf(game_clock, 3.5f);
                in.btn.z = ph > 1.0f && ph < 2.0f;
                static int stage = -1;
                int st = (int)(ph * 2);
                if (st != stage) {
                    stage = st;
                    float o[3]; pm_get_origin(o);
                    o[0] += 64;
                    extern void game_spawn_gibs(const float *o, int count, bool alien, float speed);
                    if (st == 3) { game_spawn_gibs(o, 8, cyc & 1, 200); debugf("TEST gibs\n"); }
#ifdef SAVECYCLE
                    const int sv_every = 1, ld_every = 1;   // every map: saved, then loaded back
#else
                    const int sv_every = 5, ld_every = 10;
#endif
                    if (st == 4 && (cyc % sv_every) == 0) { game_save_manual(); debugf("TEST save\n"); }
                    if (st == 5 && (cyc % ld_every) == 0) { debugf("TEST load\n"); load_save(-1); }
                    if (st == 6) { pressed.d_right = 1; }
                }
            }
        }
#endif
#ifdef CHAINTEST
        // automated test: take every trigger_changelevel in every map and check the arrival
        {
#ifndef CHAINTEST_START
#define CHAINTEST_START 0
#endif
            static int cm = CHAINTEST_START, ck = 0, cst = 0;
            static float ct, az; static char dst[32], src[32]; static bool in_air;
            extern bool pm_position_free(const float *pos);
            memset(&in, 0, sizeof(in)); memset(&pressed, 0, sizeof(pressed));
            if (cst == 0) {
                if (cm >= num_maps) { debugf("CHAIN DONE\n"); cst = 9; }
                else { menu_close(); start_game(maplist[cm]); player.suit = true; strcpy(src, maplist[cm]); cst = 1; ct = game_clock + 0.6f; }
            } else if (cst == 1 && game_clock > ct) {
                int i = -1, n = 0;
                for (int j = ents_find_class("trigger_changelevel", 0); j >= 0; j = ents_find_class("trigger_changelevel", j + 1))
                    if (n++ == ck) { i = j; break; }
                if (i < 0) { cm++; ck = 0; cst = 0; }
                else {
                    entity_t *e = &entities[i];
                    char mpb[32] = "", lmb[48] = ""; const char *v;
                    if ((v = ent_value(e, "map"))) strncpy(mpb, v, 31);
                    if ((v = ent_value(e, "landmark"))) strncpy(lmb, v, 47);
                    const char *mp = mpb[0] ? mpb : NULL, *lm = lmb;
                    if (!mp || !map_in_rom(mp)) { debugf("CHAIN %s #%d -> %s NOT IN ROM\n", src, ck, mp ? mp : "?"); ck++; cst = 0; }
                    else {
                        bmodel_t *bm = &world.bmodels[e->model];
                        float c[3];
                        for (int k = 0; k < 3; k++) c[k] = e->origin[k] + (bm->mins[k] + bm->maxs[k]) * 0.5f;
                        pm_find_free_position(c);
                        {   // a trigger up in the air (on a train's path): falling after the change is expected
                            static const float hmn[3] = {-16, -16, -36}, hmx[3] = {16, 16, 36};
                            float dn[3] = {c[0], c[1], c[2] - 200};
                            gtrace_t tr; game_trace(c, dn, hmn, hmx, TR_IGNORE_PLAYER | TR_IGNORE_MONSTERS, -1, &tr);
                            in_air = tr.fraction >= 1;
                        }
                        pm_reset_player(c);
                        strcpy(dst, mp);
                        game_request_changelevel(mp, lm);
                        cst = 2; ct = game_clock + 8;
                    }
                }
            } else if (cst == 2) {
                if (!strcasecmp(cur_map, dst)) { cst = 3; ct = game_clock + 3; float o[3]; pm_get_origin(o); az = o[2]; }
                else if (game_clock > ct) { debugf("CHAIN %s #%d -> %s FAILED (map %s)\n", src, ck, dst, cur_map); ck++; cst = 0; }
            } else if (cst == 3 && game_clock > ct) {
                float o[3]; pm_get_origin(o);
                const char *res = "OK";
                if (strcasecmp(cur_map, dst)) res = "BOUNCED";
                else if (player.dead) res = "DIED";
                else if (!pm_position_free(o)) res = "STUCK";
                else if (az - o[2] > 300) res = in_air ? "fell (trigger in the air)" : "FELL";
                debugf("CHAIN %s #%d -> %s %s at %.0f %.0f %.0f hp %.0f\n", src, ck, dst, res, o[0], o[1], o[2], player.health);
                ck++; cst = 0;
            }
        }
#endif
#ifdef TESTMS
        { extern void ents_debug_ms(void); static float nt = 1; if (in_game && game_clock > nt) { nt = game_clock + 1; ents_debug_ms(); } }
#endif
#ifdef TESTFIRE
        { static bool done; if (!done && in_game && game_clock > 3) { done = true; debugf("TESTFIRE %s\n", TESTFIRE); { char tl[128]; strncpy(tl, TESTFIRE, 127); tl[127] = 0; for (char *t = strtok(tl, ","); t; t = strtok(NULL, ",")) ents_fire_targets(t); } } }
        { static float nx; if (in_game && game_clock > nx) { nx = game_clock + 0.5f;
            for (int i = 0; i < num_npcs; i++) if (!strcmp(entities[npcs[i].ent].classname, "monster_alien_slave")) debugf("SLAVE %d %.0f %.0f %.0f ai %d %s\n", i, npcs[i].origin[0], npcs[i].origin[1], npcs[i].origin[2], npcs[i].ai, entities[npcs[i].ent].removed ? "GONE" : "");
            for (int i = 0; i < num_npcs; i++) if (entities[npcs[i].ent].targetname[0] || !strcmp(entities[npcs[i].ent].classname, "monster_scientist")) debugf("NPC %s %.0f %.0f %.0f hp %.0f ai %d script %d seq %s %s\n", entities[npcs[i].ent].targetname, npcs[i].origin[0], npcs[i].origin[1], npcs[i].origin[2], npcs[i].health, npcs[i].ai, npcs[i].script, npcs[i].model && npcs[i].seq >= 0 && npcs[i].seq < npcs[i].model->numseqs ? npcs[i].model->seqs[npcs[i].seq].name : "?", entities[npcs[i].ent].removed ? "GONE" : ""); } }
#endif
#ifdef TESTENTLOG
        { static float nx; if (in_game && game_clock > nx) { nx = game_clock + 0.5f; int k = ents_find_targetname(TESTENTLOG, 0);
            if (k >= 0) debugf("ENT %s %.0f %.0f %.0f state %d ang %.0f %.0f %.0f\n", TESTENTLOG, entities[k].origin[0], entities[k].origin[1], entities[k].origin[2], entities[k].state, entities[k].angles[0], entities[k].angles[1], entities[k].angles[2]); } }
#endif
#ifdef TESTHP
        { static float nx; if (in_game && game_clock > nx) { nx = game_clock + 1; extern int pm_get_waterlevel(void);
            debugf("HP %.0f armor %.0f water %d\n", player.health, player.armor, pm_get_waterlevel()); } }
#endif
#ifdef TESTDMGENT
        { static bool done; if (!done && in_game && game_clock > 10) { done = true; int k = ents_find_targetname(TESTDMGENT, 0);
            extern void ents_damage_brush(int ent, float dmg, int dmgtype, const float *dir);
            debugf("TESTDMGENT %s %d\n", TESTDMGENT, k); if (k >= 0) ents_damage_brush(k, 10, DMG_BULLET, NULL); } }
#endif
#ifdef TESTWEAPONS
        { extern void weapons_test_select(int id); static int k = 0; static float nt = 3;
          if (in_game && game_clock > nt && k < 15) { nt = game_clock + 2.5f; k++; dbg_give_all = true; weapons_test_select(k); debugf("TESTWEAPONS %d\n", k); } }
#endif
#ifdef TESTFLASH
        if (in_game && game_clock > 2) { player.suit = true; player.flashlight = true; }
#endif
#ifdef TESTWEAPON
        { extern void weapons_test_select(int id); static bool done; if (!done && in_game && game_clock > 2) { done = true; dbg_give_all = true; } else if (done == 1 && in_game && game_clock > 2.5f) { static bool d2; if (!d2) { d2 = true; weapons_test_select(TESTWEAPON); } } }
#endif
#ifdef TESTENTMODEL
        { static float nt = 1; if (in_game && game_clock > nt) { nt = game_clock + 0.5f; float o[3]; pm_get_origin(o);
            for (int i = 1; i < num_entities; i++) if (entities[i].model == TESTENTMODEL) debugf("ENTM t=%.1f %.1f %.1f %.1f player %.0f %.0f %.0f\n", game_clock, entities[i].origin[0], entities[i].origin[1], entities[i].origin[2], o[0], o[1], o[2]); } }
#endif
#ifdef TESTCART
        { static float nt = 1; if (in_game && game_clock > nt) { nt = game_clock + 1;
            int i = ents_find_targetname(TESTCART, 1); float o[3]; pm_get_origin(o);
            if (i > 0) debugf("CART t=%.0f %.1f %.1f %.1f player %.0f %.0f %.0f\n", game_clock, entities[i].origin[0], entities[i].origin[1], entities[i].origin[2], o[0], o[1], o[2]); } }
#endif
#ifdef TESTBARNEY
        {   // a zombie in front of the first Barney, the camera beside him
            static int st = 0; static int bi = -1;
            if (in_game && game_clock > 3 && st == 0) {
                st = 1;
                for (int i = 0; i < num_npcs; i++) if (!strcmp(entities[npcs[i].ent].classname, "monster_barney")) { bi = i; break; }
                if (bi >= 0) {
                    npc_t *b = &npcs[bi];
                    float y = b->yaw * (float)M_PI / 180;
                    float z[3] = {b->origin[0] + cosf(y) * 220, b->origin[1] + sinf(y) * 220, b->origin[2] + 8};
                    extern int npc_spawn_monster(const char *classname, const float *origin, float yaw, const char *targetname, int maker);
                    int zi = npc_spawn_monster("monster_zombie", z, b->yaw + 180, "", 0);
                    float c[3] = {b->origin[0] + cosf(y) * 90 - sinf(y) * 110, b->origin[1] + sinf(y) * 90 + cosf(y) * 110, b->origin[2] + 40};
                    pm_reset_player(c);
                    view_angles[1] = b->yaw - 120; view_angles[0] = 5;
                    debugf("TESTBARNEY barney %d at %.0f %.0f %.0f yaw %.0f zombie %d\n", bi, b->origin[0], b->origin[1], b->origin[2], b->yaw, zi);
                }
            }
        }
#endif
#ifdef TESTCROWBAR
        { extern void weapons_test_select(int id); static bool sel; if (in_game && game_clock > 2 && !sel) { sel = true; weapons_test_select(WEAPON_CROWBAR); } }
        { static float nt; if (in_game && game_clock > nt) { nt = game_clock + 1; for (int i = 0; i < num_npcs; i++) if (!strcmp(entities[npcs[i].ent].classname, "monster_scientist_dead")) debugf("BODY %d %.0f %.0f %s\n", i, npcs[i].origin[0], npcs[i].origin[1], entities[npcs[i].ent].removed ? "GONE" : "there"); } }
#endif
#ifdef TESTSPRDUMP
        { static bool done; if (!done) { done = true;
            const char *names[] = {"fx_blood","fx_cball","fx_expl0","fx_expl3","fx_flare","fx_laserbeam","fx_lgtning","fx_mspit","fx_muzzle1","fx_muzzle2","fx_muzzle3","fx_nball","fx_spit","fx_tball","fx_wallpuff","fx_xbeam","fx_xspark0","lambda","title"};
            for (int i = 0; i < (int)(sizeof names / sizeof *names); i++) {
                char p[64]; snprintf(p, sizeof p, "rom:/ui/%s.sprite", names[i]);
                sprite_t *sp = sprite_load(p);
                if (!sp) { debugf("SPRDUMP %s missing\n", names[i]); continue; }
                surface_t s = sprite_get_pixels(sp);
                uint32_t sum = 0; const uint8_t *px = s.buffer;
                for (int y = 0; y < s.height; y++) for (int x = 0; x < s.stride; x++) sum = sum * 31 + px[y * s.stride + x];
                debugf("SPRDUMP %s %dx%d fmt %s hs %d vs %d stride %d sum %08lx\n", names[i], sp->width, sp->height, tex_format_name(sprite_get_format(sp)), sp->hslices, sp->vslices, s.stride, (unsigned long)sum);
                // first row of pixels (to recognise the source)
                char hex[200]; int n = 0; for (int x = 0; x < s.stride && n < 190; x++) n += snprintf(hex + n, sizeof hex - n, "%02x", px[(s.height / 2) * s.stride + x]);
                debugf("SPRROW %s %s\n", names[i], hex);
                if (!strcmp(names[i], "fx_blood") || !strcmp(names[i], "fx_wallpuff") || !strcmp(names[i], "fx_laserbeam"))
                    for (int y = 0; y < s.height; y++) { char h2[200]; int m = 0; for (int x = 0; x < s.stride && m < 190; x++) m += snprintf(h2 + m, sizeof h2 - m, "%02x", px[y * s.stride + x]); debugf("SPRFULL %s %d %s\n", names[i], y, h2); }
                sprite_free(sp);
            } } }
#endif
#ifdef TESTNIH
        {   // the Nihilanth fight, scripted: crystals, then shots into the open head from above it
            static float nt = 3; static int stage;
            extern void ents_damage_brush(int ent, float dmg, int dmgtype, const float *dir);
            if (in_game && game_clock > nt && stage == 0) { stage = 1; dbg_give_all = true; dbg_god = true; nt = game_clock + 22; }
            else if (in_game && game_clock > nt && stage == 1) {
                stage = 2; nt = game_clock + 2;
                for (int k = 1; k <= 3; k++) {
                    char nm[16]; snprintf(nm, sizeof(nm), "crystal%d", k);
                    int e = ents_find_targetname(nm, 1);
                    float d[3] = {0, 0, -1};
                    // three RPG hits each
                    for (int h = 0; h < 3 && e > 0; h++) ents_damage_brush(e, 40, DMG_BLAST, d);
                    debugf("TESTNIH crystal%d ent %d removed %d\n", k, e, e > 0 ? entities[e].removed : -1);
                }
            } else if (in_game && game_clock > nt && stage >= 2 && stage < 400 && !strcmp(world.name, "c4a3")) {
                nt = game_clock + 0.5f; stage++;
                for (int i = 0; i < num_npcs; i++) {
                    if (npcs[i].bkind != 1) continue;
                    npc_t *n = &npcs[i];
                    // stand level with his skull (the launch pads' job)
                    float o[3] = {n->origin[0] + 260, n->origin[1], n->origin[2] + 330};
                    if (n->bstate != 3) { pm_reset_player(o); }
                    npc_take_damage(i, 60, DMG_BLAST, NULL, 0);
                    debugf("TESTNIH t=%.1f health %.0f open %d state %d\n", game_clock, n->health, n->bi[2], n->bstate);
                }
            }
        }
#endif
#ifdef TESTCORPSE
        {   // weapons reach corpses: a downward trace onto each body, then crowbar hits until it gibs
            static float nt = 3; static int k;
            if (in_game && game_clock > nt && k < 12) {
                nt = game_clock + 0.4f; k++;
                for (int i = 0; i < num_npcs; i++) {
                    entity_t *e = &entities[npcs[i].ent];
                    if (e->removed || npc_alive(i)) continue;
                    float a[3] = {npcs[i].origin[0] + 4, npcs[i].origin[1] + 4, npcs[i].origin[2] + 60};
                    float b[3] = {a[0], a[1], npcs[i].origin[2] - 10};
                    gtrace_t tr;
                    game_trace(a, b, NULL, NULL, TR_IGNORE_PLAYER | TR_HIT_CORPSES, -1, &tr);
                    if (tr.npc != i) { debugf("TESTCORPSE %d %s: trace missed (npc %d)\n", i, e->classname, tr.npc); continue; }
                    npc_take_damage(i, 10, DMG_CLUB, NULL, 0);
                    debugf("TESTCORPSE %d %s hit %d hp %.1f %s\n", i, e->classname, k, npcs[i].corpse_hp, e->removed ? "GIBBED" : "");
                }
            }
        }
#endif
#ifdef TESTDMG
        { static float nt = 4; static int k; if (in_game && game_clock > nt && k < 4) { nt = game_clock + 0.5f; k++;
            for (int i = 0; i < num_npcs; i++) {
                entity_t *e = &entities[npcs[i].ent];
                if (e->removed) continue;
                bool corpse = strstr(e->classname, "_dead") != NULL;
                npc_take_damage(i, corpse ? 10 : 60, DMG_CLUB, NULL, 0);
                debugf("TESTDMG %d %s hit %d -> health %.0f %s\n", i, e->classname, k, npcs[i].health, e->removed ? "GIBBED" : "");
            } } }
#endif
#ifdef TESTFX
        {   // effects test: explosions in front, then the gluon gun firing
            static float nt = 3; static int k;
            extern void game_effect_explosion(const float *o, float m);
            extern void weapons_test_select(int id);
            if (in_game && game_clock > nt) {
                nt = game_clock + 1.0f; k++;
                float y = view_angles[1] * (float)M_PI / 180;
                float o[3]; pm_get_origin(o);
                o[0] += cosf(y) * 130; o[1] += sinf(y) * 130;
                if (k == 1) { dbg_give_all = true; dbg_god = true; }
                if (k >= 2 && k <= 4) { game_effect_explosion(o, 120); debugf("TESTFX explosion\n"); }
                if (k == 5) { weapons_test_select(4); debugf("TESTFX mp5\n"); }
                if (k == 7) { weapons_test_select(10); debugf("TESTFX egon\n"); }
            }
            if (k >= 5) in.btn.z = 1;
        }
#endif
#ifdef TESTSPAWN
        { static bool done; if (!done && in_game && game_clock > 3) { done = true; extern int npc_spawn_monster(const char *, const float *, float, const char *, int);
            float y = view_angles[1] * (float)M_PI / 180, o[3]; pm_get_origin(o); o[0] += cosf(y) * 130; o[1] += sinf(y) * 130; o[2] -= 20;
            debugf("TESTSPAWN %d\n", npc_spawn_monster(TESTSPAWN, o, view_angles[1] + 180, "", 0)); } }
#endif
#ifdef TESTZAP
        { static float nz = 4; if (in_game && game_clock > nz) { nz = game_clock + 0.25f; extern void game_effect_zap(const float *, const float *, int, int, int);
            extern void game_effect_armbeam(const float *, int, int, int);
            float y = view_angles[1] * (float)M_PI / 180, a[3], b[3]; pm_get_origin(a); memcpy(b, a, 12);
            a[0] += cosf(y) * 300 + sinf(y) * 80; a[1] += sinf(y) * 300 - cosf(y) * 80; b[0] += cosf(y) * 60 - sinf(y) * 40; b[1] += sinf(y) * 60 + cosf(y) * 40; b[2] -= 10;
            if (((int)(game_clock * 4)) & 1) game_effect_zap(a, b, 180, 255, 96); else game_effect_armbeam(a, 96, 128, 16); } }
#endif
#ifdef TESTTENT
        { static float nt = 3; if (in_game && game_clock > nt) { nt = game_clock + 3; extern void npc_hear(const float *o, float r, int s);
            float o[3] = {-640, -980, -1010}; npc_hear(o, 400, -1); debugf("TT noise\n"); }
          static bool burnt; if (in_game && game_clock > 12 && !burnt) { burnt = true; ents_fire_targets("tentacle_thrash"); }
          static bool died; if (in_game && game_clock > 16 && !died) { died = true; ents_fire_targets("tentacle_die"); } }
#endif
#ifdef TESTSAVELOAD
#ifndef TSL_AT
#define TSL_AT 3
#endif
        { static int st; if (in_game && game_clock > TSL_AT && st == 0) { st = 1; game_save_manual(); debugf("TSL saved\n"); }
          if (in_game && game_clock > TSL_AT + 2 && st == 1) { st = 2; debugf("TSL loading\n"); load_save(-1); debugf("TSL loaded\n"); for (int i = 0; i < MAPMEM_N; i++) if (mapmem[i].blob) debugf("TSL mem %s %d %d\n", mapmem[i].map, mapmem[i].ne, mapmem[i].nn); } }
#endif
#ifdef TESTCHANGE
#ifndef TESTLANDMARK
#define TESTLANDMARK NULL
#endif
        { static bool done; if (!done && in_game && game_clock > 4) { done = true; game_request_changelevel(TESTCHANGE, TESTLANDMARK); } }
#ifdef TESTCHANGEBACK
        { static bool d2; if (!d2 && in_game && game_clock > 9 && !strcmp(cur_map, TESTCHANGE)) { d2 = true; game_request_changelevel(TESTCHANGEBACK, TESTLANDMARK); } }
#endif
#endif
        if (!settings.cheats) { dbg_god = false; dbg_noclip = false; dbg_give_all = false; dbg_thirdperson = false; }   // cheats only when enabled
        TR("V"); snd_set_volume(settings.volume / 10.0f);
        {
            float y = last_ang[1] * M_PI / 180;
            float right[3] = {sinf(y), -cosf(y), 0};
            TR("S"); snd_update(last_eye, right); TR("s");
        }

        // ---- title screen
        if (!in_game) {
            char map[32] = "";
            menu_action_t act = menu_update(dt, in, pressed, map, sizeof(map));
            if (act == MENU_ACT_START_MAP) { debug_load = map[0] != '*' && menu_debug_warped(); start_game(map); continue; }
#ifdef H2HTHENSP
            { extern bool test_then_sp; static int fr; if (test_then_sp && ++fr > 60) { test_then_sp = false; menu_close(); debugf("H2HTHENSP: starting %s\n", H2HTHENSP); start_game(H2HTHENSP); settings.show_stats = true; continue; } }
#endif
            if (act == MENU_ACT_START_H2H) {
                int c1, c2, fr, mn;
                menu_h2h_settings(&c1, &c2, &fr, &mn);
                start_h2h(map, c1, c2, fr, mn);
                continue;
            }
            if (!menu_is_open()) menu_open(false);
            rdpq_attach_clear(display_get(), NULL);
            menu_draw();
            rdpq_detach_show();
            continue;
        }

        if (h2h_active) { h2h_frame(dt); continue; }

        // ---- pause menu over the frozen game
        if (menu_is_open()) {
            char map[32] = "";
            menu_action_t act = menu_update(dt, in, pressed, map, sizeof(map));
            if (act == MENU_ACT_START_MAP) { menu_close(); debug_load = map[0] != '*' && menu_debug_warped(); start_game(map); continue; }
            if (act == MENU_ACT_LEAVE) { leave_game(); continue; }
            paused = menu_is_open();
            if (paused) { render_frame(last_eye, last_ang, draw_hud); continue; }
        }
        paused = false;
        if (pressed.start) { menu_open(true); paused = true; render_frame(last_eye, last_ang, draw_hud); continue; }

        // ---- game tick
        hud_update(dt);
        if (title_delay > 0 && (title_delay -= dt) <= 0) hud_show_message(title_name);
        if (cam_ent >= 0 && cam_freeze) { memset(&in, 0, sizeof(in)); memset(&pressed, 0, sizeof(pressed)); }
        build_input(dt, in, pressed);
        int newly = input.buttons & ~prev_buttons;
        prev_buttons = input.buttons;

        float origin[3], vofs[3], vel[3], punch[3];
        pm_get_origin(origin);
        pm_get_view_ofs(vofs);
        float eye0[3] = {origin[0] + vofs[0], origin[1] + vofs[1], origin[2] + vofs[2]};
        if ((input.buttons & IN_USE) && player_alive()) {
            // +use: take or leave a train's controls, otherwise use what's in front of us
            // (chargers keep working while it is held)
            if (!(newly & IN_USE) || !ents_player_train_use()) {
                float y = view_angles[1] * M_PI / 180, p = view_angles[0] * M_PI / 180;
                float fwd[3] = {cosf(p) * cosf(y), cosf(p) * sinf(y), -sinf(p)};
                ents_player_use_hold(eye0, fwd, (newly & IN_USE) != 0);
            }
        }
        hud_set_train(ents_player_train_update(input.buttons, newly));

        if (restart_at > 0 && game_clock >= restart_at) { restart_at = 0; death_reload(); continue; }   // player_loadsaved
        if (player.dead) {
            // dead: no moving; a button press after a moment starts the map again
            input.forward = input.side = input.up = 0;
            input.buttons = 0;
            if (player_dead_time() > 2.5f && (pressed.a || pressed.b || pressed.z)) { death_reload(); continue; }
        }
        hud_dt = dt;
        pm_clear_basevelocity();
        uint32_t te0 = TICKS_READ();
        TR("E"); ents_think(dt);
        uint32_t te1 = TICKS_READ();
        { extern void lights_think(float dt); lights_think(dt); }
        prof_ents += TICKS_DISTANCE(te0, te1); prof_lights += TICKS_DISTANCE(te1, TICKS_READ());
#ifndef NONPC
        TR("N"); uint32_t tn0 = TICKS_READ(); game_trace_begin_frame(); prof_gtb += TICKS_DISTANCE(tn0, TICKS_READ()); npcs_think(dt); prof_npc += TICKS_DISTANCE(tn0, TICKS_READ());
#endif
        uint32_t tp0 = TICKS_READ();
        TR("P"); pm_run(&input, dt);
        pm_unstick(dt);
        uint32_t tp1 = TICKS_READ();
        TR("L"); player_think(dt); game_autosave_tick(); TR("W");
        { extern bool ents_tank_driving(void); extern void ents_tank_input(const float *view, bool fire);

          weapons_hidden = ents_tank_driving();
          if (weapons_hidden) { ents_tank_input(view_angles, weapon_fire); weapon_fire = weapon_fire2 = false; } }
        weapons_think(dt, view_angles, weapon_fire && cam_ent < 0, weapon_fire2 && cam_ent < 0, weapon_reload, weapon_select,
                      cam_ent < 0 && !ents_player_driving() && !noclip);
        prof_pm += TICKS_DISTANCE(tp0, tp1); prof_play += TICKS_DISTANCE(tp1, TICKS_READ());

        pm_get_origin(origin);
        pm_get_view_ofs(vofs);
        pm_get_velocity(vel);
        pm_get_punch(punch);
        float eye[3] = {origin[0] + vofs[0], origin[1] + vofs[1], origin[2] + vofs[2]};
        if (!noclip) eye[2] += calc_bob(vel, game_clock);
        float ang[3] = {view_angles[0] + punch[0], view_angles[1] + punch[1], view_angles[2] + punch[2]};
        ang[2] += calc_roll(view_angles, vel);
        if (player.dead) ang[2] = 80;    // V_CalcRefdef: the dead view rolls over
        if (shake_end > game_clock) {
            float a = shake_amp * (shake_end - game_clock) / (shake_dur > 0 ? shake_dur : 1);
            for (int k = 0; k < 3; k++) eye[k] += a * ((rand() % 200) - 100) / 100.0f * 0.5f;
            ang[2] += a * sinf(game_clock * shake_freq) * 0.5f;
        }
        if (cam_ent >= 0) camera_view(dt, eye, ang);
        else if (dbg_thirdperson && !player.dead) {
            // the third-person cheat (the PC's "thirdperson": cam_idealdist 64): behind the eye along
            // the view, pulled in where a wall is nearer
            float sp = sinf(ang[0] * (float)M_PI / 180), cp = cosf(ang[0] * (float)M_PI / 180);
            float sy = sinf(ang[1] * (float)M_PI / 180), cy = cosf(ang[1] * (float)M_PI / 180);
            float back[3] = {eye[0] - cp * cy * 64, eye[1] - cp * sy * 64, eye[2] + sp * 64};
            static const float cmn[3] = {-4, -4, -4}, cmx[3] = {4, 4, 4};
            gtrace_t ct;
            game_trace(eye, back, cmn, cmx, TR_IGNORE_MONSTERS | TR_IGNORE_PLAYER, -1, &ct);
            if (!ct.startsolid) memcpy(eye, ct.endpos, 12);
        }
        memcpy(last_eye, eye, 12);
        memcpy(last_ang, ang, 12);

        uint32_t tr0 = TICKS_READ();
        TR("R"); render_frame(eye, ang, draw_hud); prof_rend += TICKS_DISTANCE(tr0, TICKS_READ()); TR("r\n"); if (trace_frames > 0) trace_frames--;
        if (hud_end_of_game() || end_requested) { end_requested = false; leave_game(); continue; }
        if (pending_change) {
            render_frame(eye, ang, draw_hud_loading);
            loading_overlay_active = true;
            do_pending_change();
            loading_overlay_active = false;
#ifdef TESTPOS2
            { float tp[5] = {TESTPOS2}; pm_reset_player(tp); view_angles[1] = tp[3]; view_angles[0] = tp[4]; }
#endif
        }
    }
}
