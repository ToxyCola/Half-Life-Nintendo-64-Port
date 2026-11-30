// Start-up: the game's own Valve intro (media/valve.avi, converted by the builder to lossy 320x240
// frames and a wav64), then the libdragon and tiny3d cards, each fading in and out over three
// seconds. Start skips the one on screen.
#include <libdragon.h>
#include <lspr3.h>
#include <stdio.h>
#include "game.h"

void snd_music_play_file(const char *path);
void snd_music_stop(void);

static bool file_there(const char *path)
{
    FILE *f = fopen(path, "rb");
    if (f) fclose(f);
    return f != NULL;
}

static bool start_pressed(void)
{
    joypad_poll();
    joypad_buttons_t b = joypad_get_buttons_pressed(JOYPAD_PORT_1);
    return b.start;
}

static void blank(void)
{
    surface_t *fb = display_get();
    rdpq_attach_clear(fb, NULL);
    rdpq_detach_show();
}

static void play_video(void)
{
    FILE *f = fopen("rom:/ui/intro/intro.txt", "r");
    if (!f) return;
    int n = 0;
    float fps = 15;
    if (fscanf(f, "%d %f", &n, &fps) < 1) n = 0;
    fclose(f);
    if (n <= 0 || fps <= 0) return;
    lspr3_init();
    if (file_there("rom:/ui/intro/intro.wav64")) snd_music_play_file("rom:/ui/intro/intro.wav64");
    uint32_t t0 = get_ticks_ms();
    sprite_t *cur = NULL;
    int shown = -1;
    for (;;) {
        snd_poll();
        if (start_pressed()) break;
        int idx = (int)((get_ticks_ms() - t0) * fps / 1000.0f);
        if (idx >= n) break;
        if (idx != shown) {
            // the frame due now (any it fell behind on are skipped: the sound keeps time)
            char path[48];
            snprintf(path, sizeof(path), "rom:/ui/intro/f%03d.sprite", idx);
            if (cur) { rspq_wait(); sprite_free(cur); cur = NULL; }
            if (file_there(path)) cur = sprite_load(path);
            shown = idx;
        }
        surface_t *fb = display_get();
        rdpq_attach_clear(fb, NULL);
        if (cur) {
            rdpq_set_mode_copy(false);
            rdpq_sprite_blit(cur, (display_get_width() - cur->width) / 2, (display_get_height() - cur->height) / 2, NULL);
        }
        rdpq_detach_show();
    }
    rspq_wait();
    if (cur) sprite_free(cur);
    snd_music_stop();
    lspr3_close();
    blank();
}

// one card: fade in (0.5 s), hold, fade out (0.5 s); three seconds in all
static void show_logo(const char *path)
{
    if (!file_there(path)) return;
    sprite_t *s = sprite_load(path);
    if (!s) return;
    uint32_t t0 = get_ticks_ms();
    for (;;) {
        snd_poll();
        if (start_pressed()) break;
        float t = (get_ticks_ms() - t0) / 1000.0f;
        if (t >= 3) break;
        float a = t < 0.5f ? t / 0.5f : t > 2.5f ? (3 - t) / 0.5f : 1;
        if (a < 0) a = 0;
        surface_t *fb = display_get();
        rdpq_attach_clear(fb, NULL);
        rdpq_set_mode_standard();
        rdpq_mode_combiner(RDPQ_COMBINER1((TEX0, 0, PRIM, 0), (0, 0, 0, 1)));
        rdpq_set_prim_color(RGBA32((int)(a * 255), (int)(a * 255), (int)(a * 255), 255));
        rdpq_sprite_blit(s, (display_get_width() - s->width) / 2, (display_get_height() - s->height) / 2, NULL);
        rdpq_detach_show();
    }
    rspq_wait();
    sprite_free(s);
    blank();
}

void intro_play(void)
{
    play_video();
    show_logo("rom:/ui/logo_libdragon.sprite");
    show_logo("rom:/ui/logo_tiny3d.sprite");
}
