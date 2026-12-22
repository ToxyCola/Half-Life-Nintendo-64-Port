// HL64 - world and brush-entity renderer (tiny3d on the RSP, CI8 textures on the RDP).
#include <libdragon.h>
#include <t3d/t3d.h>
#include <t3d/t3dmath.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <malloc.h>
#include <math.h>
#include "bsp.h"
#include "game.h"
#include "render.h"
#include "studio.h"
#include "npc.h"

#define FB_COUNT 3
#define MAX_ENT_MATS 128

static T3DViewport viewport;
static T3DMat4FP *mat_pool;          // POOL_SETS * (1 + MAX_ENT_MATS), uncached
// matrices the RSP reads: one set for the frame being built, one for the frame it may still be
// drawing (display_get hands out a buffer only once the frame before last has finished)
#define POOL_SETS 2
static int pool_set;
static int frame_index;
static int view_slot;      // frame_index, plus FB_COUNT for the second split-screen view

static int framecount = 1;
#define ENT_MAX_LEAFS 32
typedef struct { float org[3]; int16_t n; uint16_t leaf[ENT_MAX_LEAFS]; } ent_leafs_t;
static ent_leafs_t *ent_leafs;
static int ent_leafs_count;

static int *face_visframe;
static uint8_t *leaf_inpvs;   // 1 = leaf is in the PVS of the camera leaf
static int32_t *tex_chain;           // head face per texture
static int32_t *face_next;
static int cached_leaf = -2;
static int32_t *vis_faces;
static int16_t (*face_box)[6];   // per-face world-space AABB (mins, maxs) for frustum culling
static int num_vis_faces;
static int numvisleafs;
static uint16_t *visleaf_list;

render_stats_t rstats;
#define FOG_START 900.0f
#define FOG_END 2600.0f
static bool fog_on;
color_t sky_color = {0x40, 0x48, 0x58, 0xff};

static uint8_t *sky_data;              // 'SKY1' + 6 x (palette + 4 tiles)
static T3DVertPacked *sky_verts;       // 6 faces x 4 tiles x 4 verts
static T3DMat4FP *sky_mats;            // one per framebuffer
static rspq_block_t *sky_block;        // pre-recorded uploads + draws for the 24 sky tiles

void render_init(void)
{
    display_init(RESOLUTION_320x240, DEPTH_16_BPP, FB_COUNT, GAMMA_NONE, FILTERS_RESAMPLE_ANTIALIAS_DEDITHER);
    rdpq_init();
    display_get_zbuf();   // now, not on the first frame of a game: a save of a big map loaded from the title has no room left for it
    t3d_init((T3DInitParams){});
    viewport = t3d_viewport_create_buffered(FB_COUNT * 8);   // several attaches per view (the gun's projection), two views a frame
    mat_pool = malloc_uncached(sizeof(T3DMat4FP) * POOL_SETS * (1 + MAX_ENT_MATS));   // per frame (split screen: half each view)
    // long-lived buffers are allocated up front, so they don't split the heap between maps
    sky_data = (uint8_t *)memalign(16, 16 + 6 * (512 + 4096)) + 12;   /* header at +12 so the texels after it are 16-byte aligned (the RDP hangs on misaligned loads) */
    sky_verts = malloc_uncached(sizeof(T3DVertPacked) * 48);
    sky_mats = malloc_uncached(sizeof(T3DMat4FP) * FB_COUNT * 2);
    studio_begin_frame(0);
    rdpq_text_register_font(FONT_BUILTIN_DEBUG_MONO, rdpq_font_load_builtin(FONT_BUILTIN_DEBUG_MONO));
}

static void free_texture_blocks(void);
static void record_texture_blocks(void);
static void build_tex_anims(void);
static void build_strips(void);
static void record_model_blocks(void);
static int *model_tris;   // triangles per brush model (stats)
static void free_model_blocks(void);

void render_new_map(void)
{
    free_model_blocks();
    free_texture_blocks();
    record_texture_blocks();
    build_tex_anims();
    build_strips();
    record_model_blocks();
    free(face_visframe); free(tex_chain); free(face_next); free(visleaf_list);
    face_visframe = calloc(world.numfaces, sizeof(int));
    tex_chain = malloc(world.numtextures * sizeof(int32_t));
    face_next = malloc(world.numfaces * sizeof(int32_t));
    visleaf_list = malloc(world.numleafs * sizeof(uint16_t));
    free(leaf_inpvs);
    leaf_inpvs = calloc(world.numleafs, 1);
    free(vis_faces);
    vis_faces = malloc(world.numfaces * sizeof(int32_t));
    // the culling helpers are optional: only when the heap keeps room for the sky and play
    #define HEAP_MARGIN (160 * 1024)
    free(ent_leafs);
    ent_leafs_count = num_entities;
    ent_leafs = NULL;
    {
        size_t need = sizeof(ent_leafs_t) * ent_leafs_count;
        void *t = malloc(need + HEAP_MARGIN);
        if (t) { free(t); ent_leafs = malloc(need); }
    }
    if (ent_leafs) for (int i = 0; i < ent_leafs_count; i++) ent_leafs[i].n = -2;
    free(face_box);
    face_box = NULL;
    {
        size_t need = world.numfaces * sizeof(*face_box);
        void *t = malloc(need + HEAP_MARGIN);
        if (t) { free(t); face_box = malloc(need); }
    }
    float inv = 1.0f / world.vertscale;
    for (int fi = 0; face_box && fi < world.numfaces; fi++) {
        bface_t *f = &world.faces[fi];
        float mn[3] = {1e9f, 1e9f, 1e9f}, mx[3] = {-1e9f, -1e9f, -1e9f};
        for (int c = 0; c < f->numchunks; c++) {
            bchunk_t *ch = &world.chunks[f->firstchunk + c];
            for (int v = 0; v < ch->numverts; v++) {
                int vi = ch->firstvert + v;
                const int16_t *pos = (vi & 1) ? world.verts[vi >> 1].posB : world.verts[vi >> 1].posA;
                for (int k = 0; k < 3; k++) { float x = pos[k] * inv; if (x < mn[k]) mn[k] = x; if (x > mx[k]) mx[k] = x; }
            }
        }
        for (int k = 0; k < 3; k++) {
            if (mn[k] > mx[k]) { mn[k] = 32000; mx[k] = -32000; }
            face_box[fi][k] = (int16_t)fmaxf(-32767, floorf(mn[k]) - 1);
            face_box[fi][k + 3] = (int16_t)fminf(32767, ceilf(mx[k]) + 1);
        }
    }
    debugf("face bounds: %d faces (%d KB)\n", world.numfaces, (int)(world.numfaces * sizeof(*face_box) / 1024));
    cached_leaf = -2;
    framecount = 1;
}

// ---------------------------------------------------------------- frustum
typedef struct { float n[3]; float d; } fplane_t;
static fplane_t frustum[4];

static void setup_frustum(const float *eye, const float *f, const float *r, const float *u, float fovx, float fovy)
{
    float a = fovx * 0.5f * (M_PI / 180), b = fovy * 0.5f * (M_PI / 180);
    float sa = sinf(a), ca = cosf(a), sb = sinf(b), cb = cosf(b);
    for (int i = 0; i < 3; i++) {
        frustum[0].n[i] = f[i] * sa + r[i] * ca;  // left
        frustum[1].n[i] = f[i] * sa - r[i] * ca;  // right
        frustum[2].n[i] = f[i] * sb + u[i] * cb;  // bottom
        frustum[3].n[i] = f[i] * sb - u[i] * cb;  // top
    }
    for (int p = 0; p < 4; p++)
        frustum[p].d = frustum[p].n[0] * eye[0] + frustum[p].n[1] * eye[1] + frustum[p].n[2] * eye[2];
}

static bool box_culled(const float *mins, const float *maxs)
{
    for (int p = 0; p < 4; p++) {
        const float *n = frustum[p].n;
        float x = n[0] >= 0 ? maxs[0] : mins[0];
        float y = n[1] >= 0 ? maxs[1] : mins[1];
        float z = n[2] >= 0 ? maxs[2] : mins[2];
        if (n[0] * x + n[1] * y + n[2] * z - frustum[p].d < -8.0f) return true;
    }
    return false;
}

// ---------------------------------------------------------------- texture binding
static int bound_tex = -1;
static int bound_alpha = -1;

uint32_t prof_bind_ticks, prof_binds, prof_flush_ticks;
static rspq_block_t **tex_blocks;   // pre-recorded TLUT + texture upload per texture
static int num_tex_blocks;

static void record_texture_blocks(void)
{
    num_tex_blocks = world.numtextures;
    tex_blocks = calloc(num_tex_blocks, sizeof(rspq_block_t *));
    for (int t = 0; t < num_tex_blocks; t++) {
        btexture_t *tx = &world.textures[t];
        if (tx->flags & (FF_NODRAW | FF_SKY)) continue;
        rspq_block_begin();
        rdpq_tex_upload_tlut((uint16_t *)(world.texdata + tx->palofs), 0, 256);
        surface_t surf = surface_make_linear(world.texdata + tx->dataofs, FMT_CI8, tx->w, tx->h);
        rdpq_tex_upload(TILE0, &surf, &(rdpq_texparms_t){
            .s.repeats = REPEAT_INFINITE, .t.repeats = REPEAT_INFINITE,
        });
        tex_blocks[t] = rspq_block_end();
    }
}

static void free_texture_blocks(void)
{
    if (!tex_blocks) return;
    rspq_wait();
    for (int t = 0; t < num_tex_blocks; t++)
        if (tex_blocks[t]) rspq_block_free(tex_blocks[t]);
    free(tex_blocks);
    tex_blocks = NULL;
}

// animated textures (+0name .. +9name cycle at 10 a second, +aname .. +jname the alternate set a
// pressed button or a switched func_wall shows: R_TextureAnimation)
#define MAX_TEX_ANIMS 48
static struct { int16_t main[10], alt[10]; uint8_t nmain, nalt; } tex_anims[MAX_TEX_ANIMS];
static int num_tex_anims;
#define MAX_ANIM_TEXTURES 1024
static int16_t tex_anim_buf[MAX_ANIM_TEXTURES];   // static: nothing allocated between the map's buffers
static int16_t *tex_anim_of;    // per texture: group, -1 none; +100 for the alternate set
static void build_tex_anims(void)
{
    tex_anim_of = world.numtextures <= MAX_ANIM_TEXTURES ? tex_anim_buf : NULL;
    num_tex_anims = 0;
    if (!tex_anim_of) return;
    for (int t = 0; t < world.numtextures; t++) tex_anim_of[t] = -1;
    for (int t = 0; t < world.numtextures; t++) {
        const char *nm = world.textures[t].name;
        if (nm[0] != '+' || !nm[1] || tex_anim_of[t] >= 0) continue;
        if (num_tex_anims >= MAX_TEX_ANIMS) break;
        int g = num_tex_anims++;
        memset(&tex_anims[g], 0, sizeof(tex_anims[g]));
        for (int k = 0; k < 10; k++) tex_anims[g].main[k] = tex_anims[g].alt[k] = -1;
        for (int u = 0; u < world.numtextures; u++) {
            const char *n2 = world.textures[u].name;
            if (n2[0] != '+' || strncasecmp(n2 + 2, nm + 2, 14)) continue;
            int c = tolower((unsigned char)n2[1]);
            if (c >= '0' && c <= '9') { tex_anims[g].main[c - '0'] = u; if (c - '0' + 1 > tex_anims[g].nmain) tex_anims[g].nmain = c - '0' + 1; tex_anim_of[u] = g; }
            else if (c >= 'a' && c <= 'j') { tex_anims[g].alt[c - 'a'] = u; if (c - 'a' + 1 > tex_anims[g].nalt) tex_anims[g].nalt = c - 'a' + 1; tex_anim_of[u] = g + 100; }
        }
    }
    debugf("animated textures: %d\n", num_tex_anims);
}
static int anim_texture(int t, int frame)
{
    if (!tex_anim_of || t < 0 || t >= world.numtextures || tex_anim_of[t] < 0) return t;
    int g = tex_anim_of[t] % 100;
    bool alt = tex_anim_of[t] >= 100;
    if (frame) { if (alt ? tex_anims[g].nmain : tex_anims[g].nalt) alt = !alt; }
    int n = alt ? tex_anims[g].nalt : tex_anims[g].nmain;
    if (n <= 0) return t;
    int idx = (int)(game_time() * 10) % n;
    int r = alt ? tex_anims[g].alt[idx] : tex_anims[g].main[idx];
    for (int k = 0; r < 0 && k < n; k++) r = alt ? tex_anims[g].alt[k] : tex_anims[g].main[k];   // a gap in the frames
    return r >= 0 ? r : t;
}

static void bind_texture(int t)
{
    if (t == bound_tex) return;
    uint32_t a = TICKS_READ();
    bound_tex = t;
    btexture_t *tx = &world.textures[t];
    int alpha = (tx->flags & FF_ALPHATEST) ? 1 : 0;
    if (alpha != bound_alpha) {
        rdpq_mode_alphacompare(alpha ? 128 : 0);
        bound_alpha = alpha;
    }
    if (tex_blocks[t]) rspq_block_run(tex_blocks[t]);
    prof_bind_ticks += TICKS_DISTANCE(a, TICKS_READ());
    prof_binds++;
}

// ---------------------------------------------------------------- chunk drawing
// Each chunk (<= 64 vertices) is drawn with one vertex load and one or more tiny3d strip
// commands whose index lists were built at map load; the RSP fetches them by DMA, so the
// CPU issues a handful of commands per chunk instead of one per triangle.
typedef struct { uint32_t first; uint16_t nstrips, pad; } chunkstrips_t;
typedef struct { uint32_t offset; uint16_t count, pad; } strip_t;  // offset in int16 units, 8-byte aligned
static chunkstrips_t *chunk_strips;
static strip_t *strips;
static int16_t *strip_idx;

// two passes (count, then fill) so the index and strip arrays are allocated at their exact size
static int strips_pass(int16_t *idx, strip_t *st, int *out_nst)
{
    int nidx = 0, nst = 0;
#define PUT(v) do { if (idx) idx[nidx] = (v); nidx++; } while (0)
    for (int c = 0; c < world.numchunks; c++) {
        bchunk_t *ch = &world.chunks[c];
        if (idx) { chunk_strips[c].first = nst; chunk_strips[c].nstrips = 0; }
        // indices are DMA'd into DMEM just after the vertex cache: keep each list short enough
        int limit = ((T3D_VERTEX_CACHE_SIZE - ch->numverts) * 36) / 2 - 8;
        if (limit > 240) limit = 240;
        if (limit < 6) limit = 6;
        const uint8_t *tri = world.tris + ch->firsttri * 3;
        int start = -1, a = -1, b = -1;
        for (int i = 0; i < ch->numtris; i++) {
            int t0 = tri[i * 3], t1 = tri[i * 3 + 1], t2 = tri[i * 3 + 2];
            int ext = -1;
            if (start >= 0 && nidx - start + 1 <= limit) {
                // can the strip (…, a, b) continue with this triangle?
                int v[3] = {t0, t1, t2};
                for (int k = 0; k < 3; k++) {
                    int x = v[k], y = v[(k + 1) % 3], z = v[(k + 2) % 3];
                    if ((y == a && z == b) || (y == b && z == a)) { ext = x; break; }
                }
            }
            if (ext >= 0) { PUT(ext); a = b; b = ext; continue; }
            if (start < 0 || nidx - start + 3 > limit) {
                // close the current strip, begin a new one (8-byte aligned)
                if (start >= 0) { if (st) st[nst - 1].count = nidx - start; while (nidx & 3) PUT(0); }
                start = nidx;
                if (st) { st[nst].offset = nidx; st[nst].count = 0; chunk_strips[c].nstrips++; }
                nst++;
                PUT(t0); PUT(t1); PUT(t2);
            } else {
                PUT((int16_t)(t0 | 0x8000)); PUT(t1); PUT(t2);
            }
            a = t1; b = t2;
        }
        if (start >= 0) { if (st) st[nst - 1].count = nidx - start; while (nidx & 3) PUT(0); }
    }
#undef PUT
    *out_nst = nst;
    return nidx;
}

static void build_strips(void)
{
    free(chunk_strips); free(strips); free(strip_idx);
    chunk_strips = malloc(sizeof(chunkstrips_t) * (world.numchunks + 1));
    int nst = 0;
    int nidx = strips_pass(NULL, NULL, &nst);
    int16_t *idx = memalign(16, nidx * sizeof(int16_t) + 16);
    strip_t *st = malloc(sizeof(strip_t) * (nst + 1));
    assertf(chunk_strips && idx && st, "out of memory for the map's strips");
    strips_pass(idx, st, &nst);
    // convert each strip to tiny3d's DMEM-pointer format
    for (int i = 0; i < nst; i++) t3d_indexbuffer_convert(&idx[st[i].offset], st[i].count);
    data_cache_hit_writeback(idx, nidx * sizeof(int16_t));
    strip_idx = idx;
    strips = st;
    debugf("strips: %d chunks -> %d strips, %d indices (%d KB)\n", world.numchunks, nst, nidx, nidx * 2 / 1024);
}

static inline void flush_cache(void) { }

static void draw_face(int fi)
{
    bface_t *f = &world.faces[fi];
    for (int c = 0; c < f->numchunks; c++) {
        int ci = f->firstchunk + c;
        bchunk_t *ch = &world.chunks[ci];
        chunkstrips_t *cs = &chunk_strips[ci];
        if (!cs->nstrips) continue;
#ifdef EXP_NOLOAD
        if (0)
#endif
        t3d_vert_load(&world.verts[ch->firstvert >> 1], 0, ch->numverts);
#ifdef EXP_NOSTRIP
        if (0)
#endif
        for (int k = 0; k < cs->nstrips; k++) {
            strip_t *sp = &strips[cs->first + k];
            if (k == cs->nstrips - 1) t3d_tri_draw_strip_and_sync(&strip_idx[sp->offset], sp->count);
            else t3d_tri_draw_strip(&strip_idx[sp->offset], sp->count);
        }
        rstats.tris += ch->numtris;
    }
}

static inline bool face_back(int fi, const float *eye)
{
    bface_t *f = &world.faces[fi];
    bplane_t *pl = &world.planes[f->planenum];
    float d = pl->normal[0] * eye[0] + pl->normal[1] * eye[1] + pl->normal[2] * eye[2] - pl->dist;
    if (f->side) d = -d;
    return d < 0.01f;
}

static float cur_fovy = 74, cur_far = 4096;
// the first-person weapon's projection: the world's on the full screen; in a split-screen half the
// full screen's, so the gun looks the same size and sits at the bottom of the half
static int view_rect[4] = {0, 0, 320, 240};
void render_viewmodel_projection(bool on)
{
    int *r = view_rect;
    if (r[3] < 240) {
        // a split-screen half: the gun is drawn as on the full screen, its lower half showing in
        // this player's half (the narrow view would push it out of the bottom)
        if (on) {
            // the full screen's projection, cut down to the band from 0.85 below the centre to
            // 0.15 above it (an off-centre frustum: y' = 2 (y - a) - 1 in clip space)
            const float full_fovy = 73.74f, a = -0.85f;
            t3d_viewport_set_perspective(&viewport, full_fovy * M_PI / 180, 4.0f / 3.0f, 4.0f, 256.0f);
            T3DMat4 m = viewport.matProj;
            for (int c = 0; c < 4; c++) m.m[c][1] = 2 * m.m[c][1] - (2 * a + 1) * m.m[c][3];
            t3d_viewport_set_projection_matrix(&viewport, &m);
        } else {
            t3d_viewport_set_projection(&viewport, cur_fovy * M_PI / 180, 4.0f, cur_far);
        }
        t3d_viewport_attach(&viewport);
        return;
    }
    // full screen: the gun is drawn with the world's projection (1.1 dropped the near-plane change)
}

// ---------------------------------------------------------------- world
static void mark_visible(const float *eye)
{
    int leaf = bsp_leaf_for_point(eye);
    if (leaf != cached_leaf) {
        cached_leaf = leaf;
        const uint8_t *pvs = bsp_leaf_pvs(leaf);
        int nvis = world.bmodels[0].visleafs;
        numvisleafs = 0;
        memset(leaf_inpvs, 0, world.numleafs);
        for (int i = 0; i < nvis; i++)
            if (pvs[i >> 3] & (1 << (i & 7))) { visleaf_list[numvisleafs++] = i + 1; leaf_inpvs[i + 1] = 1; }
    }
    rstats.leaf = leaf;
    num_vis_faces = 0;
    for (int k = 0; k < numvisleafs; k++) {
        bleaf_t *lf = &world.leafs[visleaf_list[k]];
        float mn[3] = {lf->mins[0], lf->mins[1], lf->mins[2]}, mx[3] = {lf->maxs[0], lf->maxs[1], lf->maxs[2]};
        if (box_culled(mn, mx)) continue;
        uint16_t *m = &world.marks[lf->firstmark];
        for (int i = 0; i < lf->nummark; i++) {
            int fi = m[i];
            if (face_visframe[fi] != framecount) {
                face_visframe[fi] = framecount;
                vis_faces[num_vis_faces++] = fi;
            }
        }
    }
}

static bool sky_visible;
#ifdef CULLDBG
static int cull_n, cull_frames;
#define CULLDBG_INC cull_n++
#define CULLDBG_PRINT if (++cull_frames % 30 == 0) debugf("cull: drawn %d faces, face-bounds culled %d more\n", nf, cull_n); cull_n = 0
#else
#define CULLDBG_INC
#define CULLDBG_PRINT
#endif

static void collect_world(const float *eye)
{
    sky_visible = false;
    for (int t = 0; t < world.numtextures; t++) tex_chain[t] = -1;
    bmodel_t *wm = &world.bmodels[0];
    int nf = 0;
    int wlast = wm->firstface + wm->numfaces;
    for (int k = 0; k < num_vis_faces; k++) {
        int fi = vis_faces[k];
        if (fi < wm->firstface || fi >= wlast) continue;
        bface_t *f = &world.faces[fi];
        if (f->flags & FF_SKY) { if (!sky_visible && !face_back(fi, eye)) sky_visible = true; continue; }
        if (f->flags & FF_NODRAW || !f->numchunks) continue;
        if (face_back(fi, eye)) continue;
        if (face_box) {   // drop faces whose own bounds are outside the view (big leaves straddle the frustum)
            const int16_t *b = face_box[fi];
            float mn[3] = {b[0], b[1], b[2]}, mx[3] = {b[3], b[4], b[5]};
            if (box_culled(mn, mx)) { CULLDBG_INC; continue; }
        }
        face_next[fi] = tex_chain[f->texture];
        tex_chain[f->texture] = fi;
        nf++;
    }
    rstats.faces = nf;
    CULLDBG_PRINT;
}

static void draw_world(void)
{
    for (int t = 0; t < world.numtextures; t++) {
        if (tex_chain[t] < 0) continue;
        flush_cache();
        bind_texture(anim_texture(t, 0));
        for (int fi = tex_chain[t]; fi >= 0; fi = face_next[fi]) draw_face(fi);
    }
    flush_cache();
}

// ---------------------------------------------------------------- dynamic light on the world
// GoldSrc lights the lightmaps of every surface near a dlight (R_AddDynamicLights): here the
// visible world faces near it are drawn again, additively, shaded per vertex by the distance to
// the light. skip_n / skip_d: the plane the caller lights itself (the flashlight's spot)
// the flashlight's strength at a point `in` of the way in from its edge (0 rim, 1 middle): a smooth
// fall to nothing at the rim (the spot and the light around it run into each other, no hard ring),
// and never more than half opaque - the surface shows through, as the PC's light brightens its
// lightmap rather than painting it white
static inline float flash_alpha(float bright, float in)
{
    if (in <= 0) return 0;
    if (in > 1) in = 1;
    float s = in * in * (3 - 2 * in);
    float a = bright * 0.55f * s;
    return a > 0.5f ? 0.5f : a;
}
// the flashlight's spot on the surface it hits: a disc of radius R around c, cut to the triangles
// of the faces on that plane (the plain disc hung past the wall's edges and over the space behind)
static int clip_tri_poly(float (*in)[2], int n, const float (*t)[2], float (*out)[2])
{
    // Sutherland-Hodgman against each edge of the (either-winding) triangle t
    float area = (t[1][0] - t[0][0]) * (t[2][1] - t[0][1]) - (t[1][1] - t[0][1]) * (t[2][0] - t[0][0]);
    if (fabsf(area) < 1e-3f) return 0;
    float sgn = area > 0 ? 1 : -1;
    float buf[2][12][2];
    float (*src)[2] = in, (*dst)[2] = buf[0];
    for (int e = 0; e < 3 && n > 0; e++) {
        const float *a = t[e], *b = t[(e + 1) % 3];
        float ex = b[0] - a[0], ey = b[1] - a[1];
        int m = 0;
        for (int i = 0; i < n; i++) {
            const float *p = src[i], *q = src[(i + 1) % n];
            float dp = sgn * (ex * (p[1] - a[1]) - ey * (p[0] - a[0])), dq = sgn * (ex * (q[1] - a[1]) - ey * (q[0] - a[0]));
            if (dp >= 0 && m < 12) { dst[m][0] = p[0]; dst[m][1] = p[1]; m++; }
            if ((dp >= 0) != (dq >= 0) && m < 12) {
                float f = dp / (dp - dq);
                dst[m][0] = p[0] + (q[0] - p[0]) * f; dst[m][1] = p[1] + (q[1] - p[1]) * f; m++;
            }
        }
        n = m;
        src = dst;
        dst = (e & 1) ? buf[0] : buf[1];
    }
    for (int i = 0; i < n; i++) { out[i][0] = src[i][0]; out[i][1] = src[i][1]; }
    return n;
}
typedef struct { const float *c, *U, *V; float R, bright, pd; const float *n; float ofs[3]; bool mode; int tris; } spot_t;
static float spot_ring[13][2];
static void spot_face(spot_t *sp, int fi)
{
    bface_t *f = &world.faces[fi];
    bplane_t *pl = &world.planes[f->planenum];
    float nx = pl->normal[0], ny = pl->normal[1], nz = pl->normal[2];
    float fd = pl->dist + nx * sp->ofs[0] + ny * sp->ofs[1] + nz * sp->ofs[2];
    if (f->side) { nx = -nx; ny = -ny; nz = -nz; fd = -fd; }
    const float *n = sp->n, *c = sp->c, *U = sp->U, *V = sp->V;
    float R = sp->R;
    if (nx * n[0] + ny * n[1] + nz * n[2] < 0.99f || fabsf(fd - sp->pd) > 2) return;   // only the lit plane
    float inv = 1.0f / world.vertscale;
    for (int ci = 0; ci < f->numchunks; ci++) {
        bchunk_t *ch = &world.chunks[f->firstchunk + ci];
        const uint8_t *tri = world.tris + ch->firsttri * 3;
        for (int k = 0; k < ch->numtris && sp->tris < 64; k++, tri += 3) {
            float tv[3][2], mn[2] = {1e9f, 1e9f}, mx[2] = {-1e9f, -1e9f};
            for (int q = 0; q < 3; q++) {
                int vi = ch->firstvert + tri[q];
                const int16_t *pos = (vi & 1) ? world.verts[vi >> 1].posB : world.verts[vi >> 1].posA;
                float w[3] = {pos[0] * inv + sp->ofs[0] - c[0], pos[1] * inv + sp->ofs[1] - c[1], pos[2] * inv + sp->ofs[2] - c[2]};
                tv[q][0] = w[0] * U[0] + w[1] * U[1] + w[2] * U[2];
                tv[q][1] = w[0] * V[0] + w[1] * V[1] + w[2] * V[2];
                for (int z = 0; z < 2; z++) { mn[z] = fminf(mn[z], tv[q][z]); mx[z] = fmaxf(mx[z], tv[q][z]); }
            }
            if (mn[0] > R || mx[0] < -R || mn[1] > R || mx[1] < -R) continue;
            sp->tris++;
            for (int r = 0; r < 12; r++)
            for (int ring = 0; ring < 4; ring++) {
                // one piece of the disc (a ring segment: the soft falloff needs vertices between the
                // middle and the rim), cut to this triangle
                float r0 = R * ring / 4, r1 = R * (ring + 1) / 4;
                const float *c0 = spot_ring[r], *c1 = spot_ring[r + 1];
                float piece[4][2] = {{c0[0] * r0, c0[1] * r0}, {c0[0] * r1, c0[1] * r1}, {c1[0] * r1, c1[1] * r1}, {c1[0] * r0, c1[1] * r0}};
                int pn = ring == 0 ? 3 : 4;
                if (ring == 0) { piece[2][0] = c1[0] * r1; piece[2][1] = c1[1] * r1; }   // (the middle: a wedge)
                float poly[12][2];
                int m = clip_tri_poly(piece, pn, (const float (*)[2])tv, poly);
                if (m < 3) continue;
                float sv[12][7];
                bool ok = true;
                for (int q = 0; q < m && ok; q++) {
                    float w[3];
                    for (int z = 0; z < 3; z++) w[z] = c[z] + U[z] * poly[q][0] + V[z] * poly[q][1];
                    T3DVec3 p3 = {{w[0], w[1], w[2]}}, o3;
                    t3d_viewport_calc_viewspace_pos(&viewport, &o3, &p3);
                    ok = o3.v[2] > 0 && o3.v[2] < 1 && fabsf(o3.v[0]) < 1500 && fabsf(o3.v[1]) < 1500;
                    float al = flash_alpha(sp->bright, 1 - sqrtf(poly[q][0] * poly[q][0] + poly[q][1] * poly[q][1]) / R);
                    sv[q][0] = o3.v[0]; sv[q][1] = o3.v[1]; sv[q][2] = (o3.v[2] + 1) * 0.5f - 0.0004f;
                    sv[q][3] = 1; sv[q][4] = 0.97f; sv[q][5] = 0.88f; sv[q][6] = al;
                }
                if (!ok) continue;
                if (!sp->mode) {
                    rdpq_set_mode_standard();
                    rdpq_mode_combiner(RDPQ_COMBINER_SHADE);
                    rdpq_mode_blender(RDPQ_BLENDER_MULTIPLY);
                    rdpq_mode_zbuf(true, false);
                    sp->mode = true;
                }
                for (int q = 1; q + 1 < m; q++) rdpq_triangle(&TRIFMT_ZBUF_SHADE, sv[0], sv[q], sv[q + 1]);
            }
        }
    }
}
// model: 0 the world, else a brush model placed at ofs (unrotated)
void render_flash_spot(const float *c, const float *n, float R, float bright, int model, const float *ofs)
{
    if (!tex_chain || !face_box) return;
    float a[3] = {fabsf(n[2]) < 0.9f ? 0 : 1, 0, fabsf(n[2]) < 0.9f ? 1 : 0}, U[3], V[3];
    U[0] = n[1] * a[2] - n[2] * a[1]; U[1] = n[2] * a[0] - n[0] * a[2]; U[2] = n[0] * a[1] - n[1] * a[0];
    float ul = sqrtf(U[0] * U[0] + U[1] * U[1] + U[2] * U[2]); if (ul < 1e-4f) return;
    for (int k = 0; k < 3; k++) U[k] /= ul;
    V[0] = n[1] * U[2] - n[2] * U[1]; V[1] = n[2] * U[0] - n[0] * U[2]; V[2] = n[0] * U[1] - n[1] * U[0];
    if (spot_ring[1][0] == 0) for (int k = 0; k <= 12; k++) { spot_ring[k][0] = cosf(k * (float)M_PI / 6); spot_ring[k][1] = sinf(k * (float)M_PI / 6); }
    spot_t sp = {c, U, V, R, bright, n[0] * c[0] + n[1] * c[1] + n[2] * c[2], n, {0, 0, 0}, false, 0};
    if (model <= 0) {
        for (int t = 0; t < world.numtextures; t++)
            for (int fi = tex_chain[t]; fi >= 0; fi = face_next[fi]) {
                const int16_t *b = face_box[fi];
                float d2 = 0;
                for (int k = 0; k < 3; k++) { float v = c[k] < b[k] ? b[k] - c[k] : c[k] > b[k + 3] ? c[k] - b[k + 3] : 0; d2 += v * v; }
                if (d2 <= R * R) spot_face(&sp, fi);
            }
    } else if (model < world.nummodels) {
        memcpy(sp.ofs, ofs, 12);
        bmodel_t *bm = &world.bmodels[model];
        for (int i = 0; i < bm->numfaces && i < 512; i++) spot_face(&sp, bm->firstface + i);
    }
    if (sp.mode) rdpq_set_mode_standard();
}

void render_dlight_world(const float *c, float R, float bright, const float *skip_n, float skip_d)
{
    if (!tex_chain || !face_box) return;
    float inv = 1.0f / world.vertscale;
    bool mode = false;
    int faces = 0;
    for (int t = 0; t < world.numtextures && faces < 24; t++) {
        for (int fi = tex_chain[t]; fi >= 0 && faces < 24; fi = face_next[fi]) {
            const int16_t *b = face_box[fi];
            // the sphere against the face's bounds
            float d2 = 0;
            for (int k = 0; k < 3; k++) { float v = c[k] < b[k] ? b[k] - c[k] : c[k] > b[k + 3] ? c[k] - b[k + 3] : 0; d2 += v * v; }
            if (d2 > R * R) continue;
            bface_t *f = &world.faces[fi];
            bplane_t *pl = &world.planes[f->planenum];
            float nx = pl->normal[0], ny = pl->normal[1], nz = pl->normal[2], pd = pl->dist;
            if (f->side) { nx = -nx; ny = -ny; nz = -nz; pd = -pd; }
            float above = c[0] * nx + c[1] * ny + c[2] * nz - pd;   // the light must be in front of the face
            if (above < -4 || above > R) continue;
            if (skip_n && nx * skip_n[0] + ny * skip_n[1] + nz * skip_n[2] > 0.99f && fabsf(pd - skip_d) < 2) continue;
            faces++;
            for (int ci = 0; ci < f->numchunks; ci++) {
                bchunk_t *ch = &world.chunks[f->firstchunk + ci];
                float sv[64][7];
                bool vok[64];
                bool any = false;
                for (int v = 0; v < ch->numverts && v < 64; v++) {
                    int vi = ch->firstvert + v;
                    const int16_t *pos = (vi & 1) ? world.verts[vi >> 1].posB : world.verts[vi >> 1].posA;
                    float w[3] = {pos[0] * inv, pos[1] * inv, pos[2] * inv};
                    float dd = sqrtf((w[0] - c[0]) * (w[0] - c[0]) + (w[1] - c[1]) * (w[1] - c[1]) + (w[2] - c[2]) * (w[2] - c[2]));
                    // R_AddDynamicLights: radius less the light's height over the face, less the
                    // distance across it; shown through the light gamma (bright: the peak, already so)
                    float inplane = sqrtf(fmaxf(dd * dd - above * above, 0));
                    float in = (R - fabsf(above) - inplane) / R;
                    if (in < 0) in = 0;
                    T3DVec3 p3 = {{w[0], w[1], w[2]}}, o3;
                    t3d_viewport_calc_viewspace_pos(&viewport, &o3, &p3);
                    vok[v] = o3.v[2] > 0 && o3.v[2] < 1 && fabsf(o3.v[0]) < 1500 && fabsf(o3.v[1]) < 1500;
                    // blended toward warm white by the light's strength: an additive blend wraps
                    // past full brightness on the RDP and turned lit surfaces blue/green
                    float a = flash_alpha(bright, in);
                    sv[v][0] = o3.v[0]; sv[v][1] = o3.v[1]; sv[v][2] = (o3.v[2] + 1) * 0.5f - 0.0004f;   // (tiny3d's depth: clip z -1..1 -> 0..1)
                    sv[v][3] = 1; sv[v][4] = 0.97f; sv[v][5] = 0.88f; sv[v][6] = a;
                    if (in > 0) any = true;
                }
                if (!any) continue;
                if (!mode) {
                    rdpq_set_mode_standard();
                    rdpq_mode_combiner(RDPQ_COMBINER_SHADE);
                    rdpq_mode_blender(RDPQ_BLENDER_MULTIPLY);
                    rdpq_mode_zbuf(true, false);
                    mode = true;
                }
                const uint8_t *tri = world.tris + ch->firsttri * 3;
                for (int k = 0; k < ch->numtris; k++, tri += 3) {
                    int a0 = tri[0], a1 = tri[1], a2 = tri[2];
                    if (a0 >= 64 || a1 >= 64 || a2 >= 64 || !vok[a0] || !vok[a1] || !vok[a2]) continue;
                    if (sv[a0][6] + sv[a1][6] + sv[a2][6] <= 0) continue;
                    rdpq_triangle(&TRIFMT_ZBUF_SHADE, sv[a0], sv[a1], sv[a2]);
                }
            }
        }
    }
    if (mode) rdpq_set_mode_standard();
}


// ---------------------------------------------------------------- brush entities
static int num_model_blocks;

// Brush entity models never change, so record their draw commands once per map
// (texture binds + vertex loads + strips); drawing an entity is then one block call.
// brush models are drawn directly from a per-model face list sorted by texture (recorded rspq
// blocks for every model used to cost several hundred KB of RDRAM per map)
static uint16_t *model_faces;       // face indices, model m's are [model_first[m], model_first[m+1])
static uint32_t *model_first;
static void record_model_blocks(void)
{
    free(model_faces); free(model_first);
    model_faces = NULL; model_first = NULL;
    num_model_blocks = 0;
    int total = 0;
    for (int m = 1; m < world.nummodels; m++) total += world.bmodels[m].numfaces > 0 ? world.bmodels[m].numfaces : 0;
    model_first = malloc((world.nummodels + 1) * sizeof(uint32_t));
    model_faces = malloc((total + 1) * sizeof(uint16_t));
    if (!model_first || !model_faces) { free(model_first); free(model_faces); model_first = NULL; model_faces = NULL; return; }
    int n = 0;
    model_first[0] = 0;
    for (int m = 1; m < world.nummodels; m++) {
        model_first[m] = n;
        bmodel_t *bm = &world.bmodels[m];
        int start = n;
        for (int fi = bm->firstface; fi < bm->firstface + bm->numfaces; fi++) {
            bface_t *f = &world.faces[fi];
            if ((f->flags & (FF_SKY | FF_NODRAW)) || !f->numchunks) continue;
            // insertion by texture (models have few faces)
            int j = n++;
            while (j > start && world.faces[model_faces[j - 1]].texture > f->texture) { model_faces[j] = model_faces[j - 1]; j--; }
            model_faces[j] = fi;
        }
    }
    model_first[world.nummodels] = n;
    num_model_blocks = world.nummodels;
    free(model_tris);
    model_tris = calloc(world.nummodels, sizeof(int));
    for (int m = 1; model_tris && m < world.nummodels; m++)
        for (uint32_t k = model_first[m]; k < model_first[m + 1]; k++) {
            bface_t *f = &world.faces[model_faces[k]];
            for (int c = 0; c < f->numchunks; c++) model_tris[m] += world.chunks[f->firstchunk + c].numtris;
        }
}

static void free_model_blocks(void)
{
    free(model_faces); free(model_first); free(model_tris);
    model_faces = NULL; model_first = NULL; model_tris = NULL;
    num_model_blocks = 0;
}

static void build_entity_matrix(T3DMat4FP *out, const float *origin, const float *angles, float s)
{
    const float k = (float)M_PI / 180;
    float sy = 0, cy = 1, sp = 0, cp = 1, sr = 0, cr = 1;   // most brush entities never turn: no trig
    if (angles[1] != 0) { sy = sinf(angles[1] * k); cy = cosf(angles[1] * k); }
    if (angles[0] != 0) { sp = sinf(angles[0] * k); cp = cosf(angles[0] * k); }
    if (angles[2] != 0) { sr = sinf(angles[2] * k); cr = cosf(angles[2] * k); }
    // GoldSrc AngleMatrix: columns are forward, left, up
    float f[3] = {cp * cy, cp * sy, -sp};
    float l[3] = {sr * sp * cy - cr * sy, sr * sp * sy + cr * cy, sr * cp};
    float u[3] = {cr * sp * cy + sr * sy, cr * sp * sy - sr * cy, cr * cp};
    T3DMat4 m;
    for (int i = 0; i < 3; i++) {
        m.m[0][i] = f[i] * s;
        m.m[1][i] = l[i] * s;
        m.m[2][i] = u[i] * s;
        m.m[3][i] = origin[i];
    }
    m.m[0][3] = m.m[1][3] = m.m[2][3] = 0;
    m.m[3][3] = 1;
    t3d_mat4_to_fixed(out, &m);
}

#ifndef ENT_CULL
#define ENT_CULL T3D_FLAG_CULL_FRONT
#endif
// brush entity PVS test (the PC client does it for every entity): the leafs an entity's box
// touches (SV_FindTouchedLeafs) are gathered when it moves, and each frame one of them has to be in
// the camera's PVS
static void box_leafs_r(int node, const float *mn, const float *mx, ent_leafs_t *el)
{
    while (node >= 0) {
        if (el->n < 0) return;
        bnode_t *n = &world.nodes[node];
        bplane_t *pl = &world.planes[n->planenum];
        float dmin, dmax;
        if (pl->type < 3) { dmin = mn[pl->type] - pl->dist; dmax = mx[pl->type] - pl->dist; }
        else {
            dmin = dmax = -pl->dist;
            for (int k = 0; k < 3; k++) {
                float a = pl->normal[k] * mn[k], b = pl->normal[k] * mx[k];
                dmin += fminf(a, b); dmax += fmaxf(a, b);
            }
        }
        if (dmin >= 0) node = n->children[0];
        else if (dmax < 0) node = n->children[1];
        else { box_leafs_r(n->children[0], mn, mx, el); node = n->children[1]; }
    }
    int leaf = -node - 1;
    if (leaf <= 0 || el->n < 0) return;
    if (el->n >= ENT_MAX_LEAFS) { el->n = -1; return; }   // too big: always drawn (frustum still applies)
    el->leaf[el->n++] = leaf;
}
static bool ent_in_pvs(int i, const entity_t *e, const float *mn, const float *mx)
{
#ifdef NO_ENT_PVS
    return true;
#endif
    if (numvisleafs <= 0 || !ent_leafs || i >= ent_leafs_count) return true;
    ent_leafs_t *el = &ent_leafs[i];
    if (el->n == -2 || el->org[0] != e->origin[0] || el->org[1] != e->origin[1] || el->org[2] != e->origin[2]) {
        memcpy(el->org, e->origin, 12);
        el->n = 0;
        box_leafs_r(world.bmodels[0].headnode[0], mn, mx, el);
    }
    if (el->n < 0) return true;
    for (int k = 0; k < el->n; k++) if (leaf_inpvs[el->leaf[k]]) return true;
    return false;
}
// translucent brush entities (glass, water, energy fields) wait until the effects are drawn, so a
// beam, glow or portal behind a window shows through the glass instead of painting over it
#define MAX_TRANS_ENTS 48
static struct { int16_t ent; T3DMat4FP *mat; float d; } trans_ents[MAX_TRANS_ENTS];
static int num_trans_ents;
static void draw_bmodel_faces(entity_t *e)
{
    if (model_first && e->model < num_model_blocks) {
        bound_tex = -1;
        // pev->frame: a button shows its alternate textures while pressed in (CBaseButton), a
        // func_wall after it is used (CFuncWall::Use)
        int frame = e->texframe;
        if ((e->type == ENT_BUTTON || e->type == ENT_ROT_BUTTON) && (e->state == MS_AT_TOP)) frame = 1;
        for (uint32_t k = model_first[e->model]; k < model_first[e->model + 1]; k++) {
            int fi = model_faces[k];
            bind_texture(anim_texture(world.faces[fi].texture, frame));
            draw_face(fi);
        }
        if (model_tris) rstats.tris += model_tris[e->model];
    }
    bound_tex = -1;
    bound_alpha = -1;
}
// called by weapons.c after the effects and before the view model (which clears the depth buffer)
void render_draw_translucent(void)
{
    if (!num_trans_ents) return;
    // far to near
    for (int i = 1; i < num_trans_ents; i++)
        for (int j = i; j > 0 && trans_ents[j].d > trans_ents[j - 1].d; j--) {
            __typeof__(trans_ents[0]) t = trans_ents[j]; trans_ents[j] = trans_ents[j - 1]; trans_ents[j - 1] = t;
        }
    rdpq_sync_pipe(); rdpq_sync_tile(); rdpq_sync_load();
    rdpq_set_mode_standard();
    rdpq_mode_begin();
    rdpq_mode_tlut(TLUT_RGBA16);
    rdpq_mode_antialias(AA_NONE);
    rdpq_mode_fog(fog_on ? RDPQ_FOG_STANDARD : 0);
    rdpq_mode_persp(true);
    rdpq_mode_end();
    t3d_state_set_drawflags(T3D_FLAG_DEPTH | T3D_FLAG_TEXTURED | T3D_FLAG_SHADED | ENT_CULL);
    for (int i = 0; i < num_trans_ents; i++) {
        entity_t *e = &entities[trans_ents[i].ent];
        t3d_matrix_push(trans_ents[i].mat);
        rdpq_sync_pipe();
        rdpq_mode_begin();
        rdpq_mode_blender(RDPQ_BLENDER_MULTIPLY);   // the RDP's additive blend wraps around: additive surfaces are blended
        rdpq_mode_combiner(RDPQ_COMBINER2((TEX0, 0, SHADE, 0), (0, 0, 0, PRIM), (0, 0, 0, COMBINED), (0, 0, 0, COMBINED)));
        rdpq_mode_zbuf(true, false);
        rdpq_mode_end();
        rdpq_set_prim_color(RGBA32(255, 255, 255, e->rendermode == 5 ? e->renderamt * 3 / 5 : e->renderamt));
        draw_bmodel_faces(e);
        t3d_matrix_pop(1);
    }
    num_trans_ents = 0;
    rdpq_sync_pipe();
    rdpq_mode_begin();
    rdpq_mode_blender(0);
    rdpq_mode_combiner(RDPQ_COMBINER_TEX_SHADE);
    rdpq_mode_zbuf(true, true);
    rdpq_mode_end();
    t3d_state_set_drawflags(T3D_FLAG_DEPTH | T3D_FLAG_TEXTURED | T3D_FLAG_SHADED);
}
static int ent_mat_cap = MAX_ENT_MATS;
static void draw_entities(const float *eye, T3DMat4FP *mats)
{
    int used = 0;
    num_trans_ents = 0;
    t3d_state_set_drawflags(T3D_FLAG_DEPTH | T3D_FLAG_TEXTURED | T3D_FLAG_SHADED | ENT_CULL);
    extern int game_brush_entities(const int16_t **list);
    const int16_t *blist;
    int nb = game_brush_entities(&blist);
    for (int bi = 0; bi < nb && used < ent_mat_cap; bi++) {
        int i = blist[bi];
        entity_t *e = &entities[i];
        if (!e->visible || e->removed || e->model <= 0) continue;
        bmodel_t *bm = &world.bmodels[e->model];
        bool rotated = e->angles[0] != 0 || e->angles[1] != 0 || e->angles[2] != 0;
        float mn[3], mx[3];
        for (int k = 0; k < 3; k++) {
            if (rotated) {
                float r = fmaxf(fabsf(bm->mins[k]), fabsf(bm->maxs[k]));
                float rr = fmaxf(fmaxf(fabsf(bm->mins[0]), fabsf(bm->maxs[0])), fmaxf(fabsf(bm->mins[1]), fabsf(bm->maxs[1])));
                r = fmaxf(r, fmaxf(rr, fmaxf(fabsf(bm->mins[2]), fabsf(bm->maxs[2]))));
                mn[k] = e->origin[k] - r; mx[k] = e->origin[k] + r;
            } else {
                mn[k] = e->origin[k] + bm->mins[k]; mx[k] = e->origin[k] + bm->maxs[k];
            }
        }
        if (box_culled(mn, mx)) continue;
        if (!ent_in_pvs(i, e, mn, mx)) continue;
        T3DMat4FP *mat = &mats[used++];
        build_entity_matrix(mat, e->origin, e->angles, 1.0f / world.vertscale);
        flush_cache();
        t3d_matrix_push(mat);
        bool trans = (e->rendermode == 2 || e->rendermode == 5) && e->renderamt < 255;
        if (trans && num_trans_ents < MAX_TRANS_ENTS) {
            float c[3], d = 0;
            for (int k = 0; k < 3; k++) { c[k] = (mn[k] + mx[k]) * 0.5f - eye[k]; d += c[k] * c[k]; }
            trans_ents[num_trans_ents].ent = i;
            trans_ents[num_trans_ents].mat = mat;
            trans_ents[num_trans_ents].d = d;
            num_trans_ents++;
            t3d_matrix_pop(1);
            continue;
        }
        if (trans) {
            rdpq_sync_pipe();
            rdpq_mode_begin();
            rdpq_mode_blender(RDPQ_BLENDER_MULTIPLY);   // the RDP's additive blend wraps around: additive surfaces are blended
            rdpq_mode_combiner(RDPQ_COMBINER2((TEX0, 0, SHADE, 0), (0, 0, 0, PRIM), (0, 0, 0, COMBINED), (0, 0, 0, COMBINED)));
            rdpq_mode_zbuf(true, false);
            rdpq_mode_end();
            rdpq_set_prim_color(RGBA32(255, 255, 255, e->rendermode == 5 ? e->renderamt * 3 / 5 : e->renderamt));
        }
        // back faces are culled by the RSP (no per-face CPU test)
        draw_bmodel_faces(e);
        if (trans) {
            rdpq_sync_pipe();
            rdpq_mode_begin();
            rdpq_mode_blender(0);
            rdpq_mode_combiner(RDPQ_COMBINER_TEX_SHADE);
            rdpq_mode_zbuf(true, true);
            rdpq_mode_end();
        }
        t3d_matrix_pop(1);
    }
    t3d_state_set_drawflags(T3D_FLAG_DEPTH | T3D_FLAG_TEXTURED | T3D_FLAG_SHADED);
    rstats.ents = used;
}


// ---------------------------------------------------------------- skybox (gfx/env, Quake 2 / GoldSrc layout)
#define SKY_SIZE 1024
static bool sky_ok;

// st_to_vec from Quake 2's gl_warp.c (GoldSrc uses the same convention)
static const int st_to_vec[6][3] = {{3, -1, 2}, {-3, 1, 2}, {1, 3, 2}, {-1, -3, 2}, {-2, -1, 3}, {2, -1, -3}};

static void sky_vec(int face, float s, float t, int16_t *out)
{
    float b[3] = {s * SKY_SIZE, t * SKY_SIZE, SKY_SIZE};
    for (int k = 0; k < 3; k++) {
        int c = st_to_vec[face][k];
        float v = c > 0 ? b[c - 1] : -b[-c - 1];
        out[k] = (int16_t)v;
    }
}

void render_load_sky(const char *name)
{
    sky_ok = false;
    char path[64];
    snprintf(path, sizeof(path), "rom:/sky/%s.sky", name);
    FILE *f = fopen(path, "rb");
    if (!f) { debugf("no sky %s\n", name); return; }
    if (!sky_data) sky_data = (uint8_t *)memalign(16, 16 + 6 * (512 + 4096)) + 12;   /* header at +12 so the texels after it are 16-byte aligned (the RDP hangs on misaligned loads) */
    fread(sky_data, 1, 4 + 6 * (512 + 4096), f);
    fclose(f);
    data_cache_hit_writeback(sky_data, 4 + 6 * (512 + 4096));
    if (!sky_verts) sky_verts = malloc_uncached(sizeof(T3DVertPacked) * 48);
    if (!sky_mats) sky_mats = malloc_uncached(sizeof(T3DMat4FP) * FB_COUNT * 2);
    for (int face = 0; face < 6; face++)
        for (int tile = 0; tile < 4; tile++) {
            int tx = tile & 1, ty = tile >> 1;
            for (int c = 0; c < 4; c++) {
                int cx = (c == 1 || c == 2), cy = (c >= 2);
                float u = (tx * 32 + cx * 32) / 64.0f, v = (ty * 32 + cy * 32) / 64.0f;
                // texture coords (u,v) -> Q2 (s,t): s = 2u-1, t = 1-2v
                int16_t pos[3];
                sky_vec(face, 2 * u - 1, 1 - 2 * v, pos);
                int vi = (face * 4 + tile) * 4 + c;
                T3DVertPacked *p = &sky_verts[vi >> 1];
                int16_t st[2] = {(int16_t)(cx * 32 * 32), (int16_t)(cy * 32 * 32)};
                if (vi & 1) { memcpy(p->posB, pos, 6); p->normB = 0; p->rgbaB = 0xffffffff; memcpy(p->stB, st, 4); }
                else { memcpy(p->posA, pos, 6); p->normA = 0; p->rgbaA = 0xffffffff; memcpy(p->stA, st, 4); }
            }
        }
    if (sky_block) { rspq_wait(); rspq_block_free(sky_block); sky_block = NULL; }
    rspq_block_begin();
    for (int face = 0; face < 6; face++) {
        uint8_t *fd = sky_data + 4 + face * (512 + 4096);
        rdpq_tex_upload_tlut((uint16_t *)fd, 0, 256);
        for (int tile = 0; tile < 4; tile++) {
            surface_t surf = surface_make_linear(fd + 512 + tile * 1024, FMT_CI8, 32, 32);
            rdpq_tex_upload(TILE0, &surf, NULL);
            t3d_vert_load(&sky_verts[(face * 4 + tile) * 2], 0, 4);
            t3d_tri_draw(0, 1, 2);
            t3d_tri_draw(0, 2, 3);
            t3d_tri_sync();
        }
    }
    sky_block = rspq_block_end();
    sky_ok = true;
}

static void draw_sky(const float *eye)
{
    if (!sky_ok) return;
    T3DMat4FP *m = &sky_mats[view_slot];
    t3d_mat4fp_from_srt_euler(m, (float[3]){1, 1, 1}, (float[3]){0, 0, 0}, (float[3]){eye[0], eye[1], eye[2]});
    rdpq_sync_pipe();
    rdpq_mode_begin();
    rdpq_mode_zbuf(false, false);
    rdpq_mode_alphacompare(0);
    rdpq_mode_end();
    t3d_matrix_push(m);
    rspq_block_run(sky_block);
    t3d_matrix_pop(1);
    rdpq_sync_pipe();
    rdpq_mode_begin();
    rdpq_mode_zbuf(true, true);
    rdpq_mode_end();
    bound_tex = -1;
    bound_alpha = 0;
}

// ---------------------------------------------------------------- frame
// ---------------------------------------------------------------- characters
#ifndef NPC_CULL
#define NPC_CULL T3D_FLAG_CULL_FRONT
#endif
#define MAX_DRAWN_NPCS 24    // characters
#define MAX_DRAWN_ITEMS 24    // pickups (one bone, a fixed pose: cheap)
static void draw_npcs(const float *eye)
{
    int order[MAX_NPCS];
    float dist[MAX_NPCS];
    int n = 0;
    for (int i = 0; i < num_npcs; i++) {
        npc_t *c = &npcs[i];
        if (!c->model) continue;
        entity_t *ce = &entities[c->ent];
        if (ce->removed || (ce->rendermode != 0 && ce->renderamt == 0)) continue;   // killed / env_render
        float d2 = 0;
        for (int k = 0; k < 3; k++) { float dd = c->origin[k] - eye[k]; d2 += dd * dd; }
        if (d2 > cur_far * cur_far) continue;   // (as far as the world is drawn: 4096 outdoors, the fog's end indoors)
        float mn[3], mx[3];
        for (int k = 0; k < 3; k++) { mn[k] = c->origin[k] + c->mins[k]; mx[k] = c->origin[k] + c->maxs[k]; }
        mn[2] -= 8; mx[2] += 8;
        // tentacles (Blast Pit) rise ~800 units out of a pit from an origin at its bottom: cull
        // by the whole reach of the model, and don't require the pit floor's leaf to be visible
        bool tall = !strncmp(c->model->name, "tentacle", 8);
        if (tall) for (int k = 0; k < 3; k++) { mn[k] = c->origin[k] - (k < 2 ? 400 : 0); mx[k] = c->origin[k] + (k < 2 ? 400 : 900); }
        if (box_culled(mn, mx)) continue;
        if (tall) {
#ifdef TENTDBG
            { static int cn; if ((cn++ & 63) == 0) debugf("TENT %d seq %d %s frame %.1f\n", i, c->seq, c->model->seqs[c->seq].name, c->frame); }
#endif
            goto visible;
        }
        {   // in a visible leaf: the middle, the origin (it can sit exactly on the floor plane), or,
            // as the PC links an entity into every leaf its box touches, the box's top and corners
            // (a character half in a wall or a doorway, a turret on the ceiling)
            float mid[3] = {c->origin[0], c->origin[1], c->origin[2] + (c->mins[2] + c->maxs[2]) * 0.5f};
            float pts[7][3] = {
                {mid[0], mid[1], mid[2]}, {c->origin[0], c->origin[1], c->origin[2]},
                {c->origin[0], c->origin[1], c->origin[2] + c->maxs[2] - 1},
                {c->origin[0] + c->mins[0] + 1, c->origin[1] + c->mins[1] + 1, mid[2]},
                {c->origin[0] + c->maxs[0] - 1, c->origin[1] + c->mins[1] + 1, mid[2]},
                {c->origin[0] + c->mins[0] + 1, c->origin[1] + c->maxs[1] - 1, mid[2]},
                {c->origin[0] + c->maxs[0] - 1, c->origin[1] + c->maxs[1] - 1, mid[2]}};
            bool seen = false;
            for (int k = 0; k < 7 && !seen; k++) {
                int lf = bsp_leaf_for_point(pts[k]);
                seen = lf > 0 && lf < world.numleafs && leaf_inpvs[lf];
            }
            if (!seen) continue;
        }
    visible:
        // insertion sort by distance, keep the nearest
        int j = n++;
        while (j > 0 && dist[j - 1] > d2) { order[j] = order[j - 1]; dist[j] = dist[j - 1]; j--; }
        order[j] = i; dist[j] = d2;
    }
    {   // the nearest characters and the nearest pickups, each up to its own limit (one count for
        // both used to let a room's ammo and weapons push characters off the list)
        int nc = 0, ni = 0, k = 0;
        for (int i = 0; i < n; i++) {
            bool item = npc_is_item(order[i]);
            if (item ? ni >= MAX_DRAWN_ITEMS : nc >= MAX_DRAWN_NPCS) continue;
            if (item) ni++; else nc++;
            order[k] = order[i]; dist[k] = dist[i]; k++;
        }
        n = k;
    }
    rstats.npcs = n;
    if (!n) return;
    t3d_state_set_drawflags(T3D_FLAG_DEPTH | T3D_FLAG_TEXTURED | T3D_FLAG_SHADED | NPC_CULL);
    bound_tex = -1;
    for (int i = 0; i < n; i++) {
        npc_t *c = &npcs[order[i]];
        studio_draw_t d = {.model = c->model, .yaw = c->yaw, .seq = c->seq, .frame = c->frame,
                           .body = c->body, .skin = c->skin, .att_out = c->att, .att_n = 1, .ctl0 = c->ctl0};
        if (c->ceiling) {   // upside down from the ceiling (turret "orientation" 1): yaw, then a half roll
            float cy = cosf(c->yaw * (float)M_PI / 180), sy = sinf(c->yaw * (float)M_PI / 180);
            float m[3][4] = {{cy, sy, 0, c->origin[0]}, {sy, -cy, 0, c->origin[1]}, {0, 0, -1, c->origin[2]}};
            d.use_xform = true;
            memcpy(d.xform, m, sizeof(m));
        }
        {   // bodies lying still keep their pose: bones computed once (studio.c static pool)
            extern bool npc_pose_final(int i);
            bool fin = npc_pose_final(order[i]);
            if (!fin || c->bone_cache_org[0] != c->origin[0] || c->bone_cache_org[1] != c->origin[1] ||
                c->bone_cache_org[2] != c->origin[2] || c->bone_cache_org[3] != c->yaw) {
                c->bone_cache = -1;
                memcpy(c->bone_cache_org, c->origin, 12); c->bone_cache_org[3] = c->yaw;
            }
            d.cache_slot = &c->bone_cache;
            d.cacheable = fin;
        }
        d.lod_inst = c;
#ifndef NOLOD
        d.lod_half = dist[i] > 550.0f * 550.0f && c->bkind == 0;   // far characters: bones at half rate
#endif
        if (c->model->numatt > 0) { extern float game_time(void); c->att_time = game_time(); }
        memcpy(d.origin, c->origin, 12);
        memcpy(d.light, c->light, 3);
        {   // the flashlight on characters (R_StudioDynamicLight: radius minus the distance from their origin)
            extern int weapons_flashlight_model_add(const float *origin, int base);
            int base = (d.light[0] + d.light[1] + d.light[2]) / 3;
            int add = weapons_flashlight_model_add(c->origin, base);
            for (int k = 0; k < 3; k++) { int v = d.light[k] + add; d.light[k] = v > 255 ? 255 : v; }
        }
        // talking: flap the jaw while the voice channel plays
        if (c->model->mouth_bone >= 0 && snd_playing(c->ent, CHAN_VOICE)) {
            float tt = (float)(get_ticks_ms() % 100000) * 0.001f + order[i];
            float v = 0.5f + 0.3f * sinf(tt * 23.0f) + 0.2f * sinf(tt * 37.0f);
            d.mouth = v < 0 ? 0 : v;
        }
        float hand[3][4];
        studio_t *gun = c->weapmodel;
        if (gun && c->model->hand_bone >= 0) {   // (a Head-To-Head player: its hand, for the gun)
            d.want_bone = c->model->hand_bone; d.bone_out = hand;
            d.cache_slot = NULL; d.cacheable = false; d.lod_half = false;
        }
        studio_draw(&d);
        if (gun && d.bone_out && hand[0][0] < 1e29f) {
            // the gun it holds, hung from its hand (the PC's p_ model, bone-merged to the player)
            studio_draw_t g = {.model = gun, .use_xform = true};
            memcpy(g.xform, hand, sizeof(hand));
            memcpy(g.light, d.light, 3);
            studio_draw(&g);
        }
    }
    t3d_state_set_drawflags(T3D_FLAG_DEPTH | T3D_FLAG_TEXTURED | T3D_FLAG_SHADED);
    bound_tex = -1;
    bound_alpha = -1;
}

// a frame is render_begin(), one render_view() per player, render_end(); render_frame() does all
// three for the whole screen
static surface_t *cur_fb;
static int views_this_frame;
void render_begin(void)
{
    frame_index = (frame_index + 1) % FB_COUNT;
    pool_set ^= 1;
    rstats.tris = 0;
    uint32_t t1 = TICKS_READ();
    cur_fb = display_get();
    rstats.t_wait += TICKS_DISTANCE(t1, TICKS_READ());
    rdpq_attach(cur_fb, display_get_zbuf());
    views_this_frame = 0;
}

void render_end(void)
{
    rdpq_detach_show();
}

void render_view(const float *eye, const float *angles, void (*hud)(void), int vx, int vy, int vw, int vh)
{
    // each view of a frame has its own matrices (the RSP may still be drawing the first)
    view_slot = frame_index + FB_COUNT * (views_this_frame++ & 1);
    framecount++;

    float f[3], r[3], u[3];
    {
        float sy = sinf(angles[1] * M_PI / 180), cy = cosf(angles[1] * M_PI / 180);
        float sp = sinf(angles[0] * M_PI / 180), cp = cosf(angles[0] * M_PI / 180);
        float sr = sinf(angles[2] * M_PI / 180), cr = cosf(angles[2] * M_PI / 180);
        f[0] = cp * cy; f[1] = cp * sy; f[2] = -sp;
        r[0] = -sr * sp * cy + cr * sy; r[1] = -sr * sp * sy - cr * cy; r[2] = -sr * cp;
        u[0] = cr * sp * cy + sr * sy; u[1] = cr * sp * sy - sr * cy; u[2] = cr * cp;
    }
    const float fovx = 90.0f;
    const float fovy = 2.0f * atanf(tanf(fovx * 0.5f * M_PI / 180) * vh / (float)vw) * 180 / M_PI;
    t3d_viewport_set_area(&viewport, vx, vy, vw, vh);
    view_rect[0] = vx; view_rect[1] = vy; view_rect[2] = vw; view_rect[3] = vh;

    // the frame's matrices: a split-screen view gets half of them (no more memory for single player)
    bool split = vh < 240;
    int vi = (views_this_frame - 1) & 1, half = (1 + MAX_ENT_MATS) / 2;
    T3DMat4FP *mats = &mat_pool[pool_set * (1 + MAX_ENT_MATS) + (split ? vi * half : 0)];
    ent_mat_cap = split ? half - 1 : MAX_ENT_MATS;
    t3d_mat4fp_from_srt_euler(&mats[0], (float[3]){1.0f / world.vertscale, 1.0f / world.vertscale, 1.0f / world.vertscale},
                              (float[3]){0, 0, 0}, (float[3]){0, 0, 0});

    // indoors (no sky seen last frame from this view): fog hides distant geometry, far plane culls it
    static bool view_sky[2];
    int vslot = (views_this_frame - 1) & 1;
    fog_on = !view_sky[vslot];
    t3d_viewport_set_projection(&viewport, fovy * M_PI / 180, 4.0f, fog_on ? FOG_END + 64 : 4096.0f);
    cur_fovy = fovy; cur_far = fog_on ? FOG_END + 64 : 4096.0f;
    T3DVec3 e = {{eye[0], eye[1], eye[2]}};
    T3DVec3 tgt = {{eye[0] + f[0], eye[1] + f[1], eye[2] + f[2]}};
    T3DVec3 up = {{u[0], u[1], u[2]}};
    t3d_viewport_look_at(&viewport, &e, &tgt, &up);

    uint32_t t0 = TICKS_READ();
    setup_frustum(eye, f, r, u, fovx + 4, fovy + 4);
    mark_visible(eye);
    uint32_t t1 = TICKS_READ();
    rstats.t_vis += TICKS_DISTANCE(t0, t1);

    t3d_frame_start();
#ifdef EXP_SCISSOR
    rdpq_set_scissor(0, 0, 32, 24);
#endif
    t3d_viewport_attach(&viewport);
    rdpq_set_fog_color(sky_color);
    t3d_fog_set_range(FOG_START, FOG_END);
    t3d_fog_set_enabled(fog_on);
    rdpq_mode_begin();
    rdpq_mode_combiner(RDPQ_COMBINER_TEX_SHADE);
    rdpq_mode_tlut(TLUT_RGBA16);
    rdpq_mode_antialias(AA_NONE);
    rdpq_mode_fog(fog_on ? RDPQ_FOG_STANDARD : 0);
    rdpq_mode_end();
    bound_tex = -1;
    bound_alpha = -1;

    collect_world(eye);
    view_sky[vslot] = sky_visible;
    if (!sky_visible || !sky_ok) t3d_screen_clear_color(sky_color);
    t3d_screen_clear_depth();
    uint8_t white[4] = {0xff, 0xff, 0xff, 0xff};
    t3d_light_set_ambient(white);
    t3d_light_set_count(0);
    t3d_state_set_drawflags(T3D_FLAG_DEPTH | T3D_FLAG_TEXTURED | T3D_FLAG_SHADED);

    uint32_t t3 = TICKS_READ();
    if (sky_visible) draw_sky(eye);
    uint32_t t4 = TICKS_READ();
#ifndef NO_WORLD
    t3d_matrix_push(&mats[0]);
    draw_world();
    t3d_matrix_pop(1);
#endif
    uint32_t t5 = TICKS_READ();
    { extern void snd_poll(void); snd_poll(); }   // keep the mixer fed on long frames
#ifndef NO_ENTS
    draw_entities(eye, &mats[1]);
#endif
#ifdef EXP_WAITNPC
    rspq_wait();
#endif
    uint32_t t5a = TICKS_READ();
    rstats.npcs = 0;
    studio_begin_view(pool_set, vi, split ? 2 : 1);
    draw_npcs(eye);
    uint32_t t5b = TICKS_READ();
    rstats.t_bents += TICKS_DISTANCE(t5, t5a);
    rstats.t_npcs += TICKS_DISTANCE(t5a, t5b);
#ifndef NOWHOOK
    {
        // projectiles and the first-person weapon (weapons.c)
        extern void weapons_draw3d(const float *eye, const float *angles, const uint8_t *light);
        extern void pm_get_origin(float *o);
        float po[3];
        uint8_t lt[3];
        pm_get_origin(po);
        bsp_light_at(po, lt);
        t3d_state_set_drawflags(T3D_FLAG_DEPTH | T3D_FLAG_TEXTURED | T3D_FLAG_SHADED | NPC_CULL);
        bound_tex = -1;
        weapons_draw3d(eye, angles, lt);
        t3d_state_set_drawflags(T3D_FLAG_DEPTH | T3D_FLAG_TEXTURED | T3D_FLAG_SHADED);
        bound_tex = -1;
        bound_alpha = -1;
    }
#endif
    uint32_t t6 = TICKS_READ();
    { extern void snd_poll(void); snd_poll(); }
    rstats.t_sky += TICKS_DISTANCE(t3, t4);
    rstats.t_world += TICKS_DISTANCE(t4, t5);
    rstats.t_ents += TICKS_DISTANCE(t5, t6);
    flush_cache();

    // 2D overlay
    rdpq_sync_pipe();
    rdpq_set_mode_standard();
    rdpq_set_scissor(vx, vy, vx + vw, vy + vh);
    if (hud) hud();
}

void render_frame(const float *eye, const float *angles, void (*hud)(void))
{
    render_begin();
    render_view(eye, angles, hud, 0, 0, 320, 240);
    render_end();
}

T3DViewport *render_viewport(void) { return &viewport; }
// is this BSP leaf in the camera's PVS this frame? (effects culling)
bool render_leaf_visible(int leaf) { return numvisleafs <= 0 || (leaf > 0 && leaf < world.numleafs && leaf_inpvs[leaf]); }

// release everything that belongs to the current map (call before loading the next one)
void render_free_map(void)
{
    rspq_wait();
    if (sky_block) { rspq_block_free(sky_block); sky_block = NULL; }
    sky_ok = false;
    free_model_blocks();
    free_texture_blocks();
    free(chunk_strips); chunk_strips = NULL;
    free(strips); strips = NULL;
    free(strip_idx); strip_idx = NULL;
    free(face_visframe); face_visframe = NULL;
    free(tex_chain); tex_chain = NULL;
    free(face_next); face_next = NULL;
    free(visleaf_list); visleaf_list = NULL;
    free(leaf_inpvs); leaf_inpvs = NULL;
    free(vis_faces); vis_faces = NULL;
    free(face_box); face_box = NULL;
    free(ent_leafs); ent_leafs = NULL;
}

