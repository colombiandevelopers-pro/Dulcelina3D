/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_ps2_gs.c - Backend 3D hardware PlayStation 2 (GS/gsKit + DMA/GIF).
 *
 * - Texturas nativas GS_PSM_T8 (8bpp) cacheadas en VRAM + 3 CLUTs CSM1
 *   (opaco, color-key idx 0 alfa 0, HUD idx 255 alfa 0).
 * - Clipping contra plano cercano + proyeccion perspectiva + Z-buffer
 *   hardware GS_PSMZ_16S + sombreado Gouraud (128 = modulacion 1.0x).
 * - Envio por cola DMA/GIF (gsKit_queue_exec) y sync_flip.
 */
#if defined(MW_PS2_USE_PS2SDK) && MW_PS2_USE_PS2SDK

#include "mw_ps2_gs.h"
#include "mw_palette.h"
#include "mw_texture.h"
#include "mw_config.h"
#include "mw_math.h"
#include "mw_fixed.h"

#include <string.h>

/* Evita conflicto de typedef u32/s32/u64/s64 entre mw_types.h y tamtypes.h. */
#define u32 ps2_u32
#define s32 ps2_s32
#define u64 ps2_u64
#define s64 ps2_s64
#include <kernel.h>
#include <tamtypes.h>
#include <gsKit.h>
#include <gsInline.h>
#include <dmaKit.h>
#undef u32
#undef s32
#undef u64
#undef s64

#define PS2_NEAR    0.5f
#define PS2_HUD_W   512
#define PS2_HUD_H   256
#define PS2_TEX_MAX 64

static GSGLOBAL *g_gs;
static int g_gs_ready;

/* 3 CLUTs CSM1 de 256 entradas (1 KB c/u en EE y VRAM). */
static u32 g_clut_opaque[256] __attribute__((aligned(64)));
static u32 g_clut_mask[256]   __attribute__((aligned(64)));
static u32 g_clut_hud[256]    __attribute__((aligned(64)));
static ps2_u32 g_vram_clut[3];

/* Texturas 8bpp cacheadas en VRAM (64x64 máx). */
static u8        g_tex_ee[MW_MAX_TEXTURES][PS2_TEX_MAX * PS2_TEX_MAX] __attribute__((aligned(64)));
static GSTEXTURE g_tex_gs[MW_MAX_TEXTURES];
static u32       g_tex_gen[MW_MAX_TEXTURES];

/* HUD 8bpp 512x256 (128 KB). */
static u8        g_hud_ee[PS2_HUD_W * PS2_HUD_H] __attribute__((aligned(64)));
static GSTEXTURE g_hud_gs;

static mw_camera g_cam;
static float g_rx, g_ry, g_rz;
static float g_ux, g_uy, g_uz;
static float g_fx, g_fy, g_fz;
static float g_cx, g_cy, g_cz;
static float g_focal;
static float g_sx, g_sy;

/* Batch STQ por textura/alfa para minimizar overhead de tags GIF/DMA. */
#define PS2_STQ_BATCH_VERTS (512 * 3)
static GSPRIMSTQPOINT g_stq_batch[PS2_STQ_BATCH_VERTS] __attribute__((aligned(64)));
static int g_stq_count;
static int g_stq_tex = -1;
static int g_stq_alpha = -1;

static void flush_stq_batch(void)
{
    if (g_stq_count <= 0 || g_stq_tex < 0) {
        g_stq_count = 0;
        return;
    }
    gsKit_prim_list_triangle_goraud_texture_stq_3d(
        g_gs, &g_tex_gs[g_stq_tex], g_stq_count, g_stq_batch);
    g_stq_count = 0;
}

static float fxf(fx v)
{
    return (float)v * (1.0f / 65536.0f);
}

static void build_cluts(void)
{
    int i;
    for (i = 0; i < 256; ++i) {
        u32 c = mw_pal_rgb[i];
        u32 r = (c >> 16) & 0xFFu;
        u32 g = (c >> 8) & 0xFFu;
        u32 b = c & 0xFFu;
        int swz = (i & 0xE7) | ((i & 0x08) << 1) | ((i & 0x10) >> 1);
        g_clut_opaque[swz] = 0x80000000u | (b << 16) | (g << 8) | r;
        g_clut_mask[swz]   = ((i == 0) ? 0x00000000u : 0x80000000u) | (b << 16) | (g << 8) | r;
        g_clut_hud[swz]    = ((i == MW_HUD_TRANSPARENT) ? 0x00000000u : 0x80000000u) | (b << 16) | (g << 8) | r;
    }
    FlushCache(0);
    for (i = 0; i < 3; ++i) {
        g_vram_clut[i] = gsKit_vram_alloc(g_gs,
                                          gsKit_texture_size(16, 16, GS_PSM_CT32),
                                          GSKIT_ALLOC_USERBUFFER);
    }
}

static int ensure_texture(int idx)
{
    const mw_texture *t;
    int w, h, y;

    if (idx < 0 || idx >= MW_MAX_TEXTURES)
        return 0;
    t = &mw_textures[idx];
    if (!t->pixels || t->w == 0 || t->h == 0)
        return 0;
    if (g_tex_gen[idx] == t->generation && g_tex_gs[idx].Width > 0)
        return 1;

    w = (int)t->w;
    h = (int)t->h;
    if (w > PS2_TEX_MAX) w = PS2_TEX_MAX;
    if (h > PS2_TEX_MAX) h = PS2_TEX_MAX;
    for (y = 0; y < h; ++y)
        memcpy(g_tex_ee[idx] + y * w, t->pixels + y * t->w, (size_t)w);
    FlushCache(0);

    if (g_tex_gs[idx].Vram == 0) {
        memset(&g_tex_gs[idx], 0, sizeof(g_tex_gs[idx]));
        g_tex_gs[idx].Width = (ps2_u32)w;
        g_tex_gs[idx].Height = (ps2_u32)h;
        g_tex_gs[idx].PSM = GS_PSM_T8;
        g_tex_gs[idx].ClutPSM = GS_PSM_CT32;
        g_tex_gs[idx].ClutStorageMode = GS_CLUT_STORAGE_CSM1;
        g_tex_gs[idx].Filter = GS_FILTER_NEAREST;
        g_tex_gs[idx].Vram = gsKit_vram_alloc(g_gs,
                                              gsKit_texture_size(w, h, GS_PSM_T8),
                                              GSKIT_ALLOC_USERBUFFER);
        g_tex_gs[idx].VramClut = t->masked ? g_vram_clut[1] : g_vram_clut[0];
    }
    g_tex_gs[idx].Mem = (ps2_u32 *)g_tex_ee[idx];
    g_tex_gs[idx].Clut = (ps2_u32 *)(t->masked ? g_clut_mask : g_clut_opaque);
    gsKit_texture_upload(g_gs, &g_tex_gs[idx]);
    g_tex_gen[idx] = t->generation;
    return 1;
}

typedef struct {
    float x, y, z;
    float u, v;
    float s, f;
} ps2_v;

static void mod_rgb(float shade, float fog, int under, int scene,
                    u8 *or_, u8 *og, u8 *ob)
{
    int lum = (int)((0.08f + 0.92f * shade) * 128.0f);
    int r = lum, g = lum, b = lum;
    if (fog > 0.0f) {
        u32 fc = under ? mw_pal_rgb[MW_PAL_RAMP(MW_HUE_TEAL, 4)]
                       : mw_pal_rgb[scene == 2 ? MW_FOG_SPACE : MW_FOG_INDEX];
        int fr = (int)(((fc >> 16) & 0xFFu) >> 1);
        int fg = (int)(((fc >> 8) & 0xFFu) >> 1);
        int fb = (int)((fc & 0xFFu) >> 1);
        r = (int)(r * (1.0f - fog) + fr * fog);
        g = (int)(g * (1.0f - fog) + fg * fog);
        b = (int)(b * (1.0f - fog) + fb * fog);
    }
    if (r < 0) r = 0; else if (r > 255) r = 255;
    if (g < 0) g = 0; else if (g > 255) g = 255;
    if (b < 0) b = 0; else if (b > 255) b = 255;
    *or_ = (u8)r;
    *og  = (u8)g;
    *ob  = (u8)b;
}

static void emit_tri(int tex_id, const ps2_v *a, const ps2_v *b, const ps2_v *c,
                     int alpha, int under, int scene)
{
    const ps2_v *in[3] = { a, b, c };
    float inv_w = 1.0f / (float)g_tex_gs[tex_id].Width;
    float inv_h = 1.0f / (float)g_tex_gs[tex_id].Height;
    int i;

    if (g_stq_tex != tex_id || g_stq_alpha != alpha ||
        g_stq_count + 3 > PS2_STQ_BATCH_VERTS) {
        flush_stq_batch();
        g_stq_tex = tex_id;
        g_stq_alpha = alpha;
    }

    for (i = 0; i < 3; ++i) {
        float inv_z = 1.0f / in[i]->z;
        float z01 = 1.0f - (PS2_NEAR * inv_z);
        float sx, sy;
        int iz;
        u8 r, g, bl;
        GSPRIMSTQPOINT *p = &g_stq_batch[g_stq_count++];

        if (z01 < 0.0f) z01 = 0.0f;
        if (z01 > 1.0f) z01 = 1.0f;
        sx = (160.0f + in[i]->x * g_focal * inv_z) * g_sx;
        sy = (100.0f - in[i]->y * g_focal * inv_z) * g_sy;
        iz = (int)(1.0f + z01 * 65530.0f);
        mod_rgb(in[i]->s, in[i]->f, under, scene, &r, &g, &bl);

        p->rgbaq = color_to_RGBAQ(r, g, bl, (u8)alpha, inv_z);
        p->stq   = vertex_to_STQ((in[i]->u * inv_w) * inv_z,
                                 (in[i]->v * inv_h) * inv_z);
        p->xyz2  = vertex_to_XYZ2(g_gs, sx, sy, iz);
    }
}

static void clip_and_emit(int tex_id, const ps2_v in[3], int alpha)
{
    ps2_v out[4];
    int n = 0, i;
    int under = mw_render_env_underwater();
    int scene = mw_render_env_scene();

    for (i = 0; i < 3; ++i) {
        const ps2_v *a = &in[i];
        const ps2_v *b = &in[(i + 1) % 3];
        int ina = (a->z >= PS2_NEAR);
        int inb = (b->z >= PS2_NEAR);
        if (ina && inb) {
            out[n++] = *b;
        } else if (ina && !inb) {
            float t = (PS2_NEAR - a->z) / (b->z - a->z);
            ps2_v m = { a->x + (b->x - a->x) * t, a->y + (b->y - a->y) * t, PS2_NEAR,
                        a->u + (b->u - a->u) * t, a->v + (b->v - a->v) * t,
                        a->s + (b->s - a->s) * t, a->f + (b->f - a->f) * t };
            out[n++] = m;
        } else if (!ina && inb) {
            float t = (PS2_NEAR - a->z) / (b->z - a->z);
            ps2_v m = { a->x + (b->x - a->x) * t, a->y + (b->y - a->y) * t, PS2_NEAR,
                        a->u + (b->u - a->u) * t, a->v + (b->v - a->v) * t,
                        a->s + (b->s - a->s) * t, a->f + (b->f - a->f) * t };
            out[n++] = m;
            out[n++] = *b;
        }
    }
    if (n < 3)
        return;
    emit_tri(tex_id, &out[0], &out[1], &out[2], alpha, under, scene);
    if (n == 4)
        emit_tri(tex_id, &out[0], &out[2], &out[3], alpha, under, scene);
}

static void to_view(const mw_vertex *v, ps2_v *out)
{
    float dx = fxf(v->x) - g_cx;
    float dy = fxf(v->y) - g_cy;
    float dz = fxf(v->z) - g_cz;
    out->x = dx * g_rx + dy * g_ry + dz * g_rz;
    out->y = dx * g_ux + dy * g_uy + dz * g_uz;
    out->z = dx * g_fx + dy * g_fy + dz * g_fz;
    out->u = fxf(v->u);
    out->v = fxf(v->v);
    out->s = (float)(v->shade > 15 ? 15u : v->shade) / 15.0f;
    out->f = (float)(v->fog > 15 ? 15u : v->fog) / 15.0f;
}

static void ps2_begin(const mw_camera *cam)
{
    int scene = mw_render_env_scene();
    u32 bg;
    if (!g_gs_ready || !cam)
        return;
    g_cam = *cam;
    if (g_cam.custom) {
        g_rx = fxf(g_cam.right.x); g_ry = fxf(g_cam.right.y); g_rz = fxf(g_cam.right.z);
        g_ux = fxf(g_cam.up.x);    g_uy = fxf(g_cam.up.y);    g_uz = fxf(g_cam.up.z);
        g_fx = fxf(g_cam.fwd.x);   g_fy = fxf(g_cam.fwd.y);   g_fz = fxf(g_cam.fwd.z);
    } else {
        fx sy = fx_sin(g_cam.yaw), cy = fx_cos(g_cam.yaw);
        fx sp = fx_sin(g_cam.pitch), cp = fx_cos(g_cam.pitch);
        g_fx = fxf(fx_mul(sy, cp)); g_fy = fxf(sp); g_fz = fxf(fx_mul(cy, cp));
        g_rx = fxf(cy); g_ry = 0.0f; g_rz = -fxf(sy);
        g_ux = -fxf(fx_mul(sp, sy)); g_uy = fxf(cp); g_uz = -fxf(fx_mul(sp, cy));
    }
    g_cx = fxf(g_cam.x);
    g_cy = fxf(g_cam.y);
    g_cz = fxf(g_cam.z);
    g_focal = (g_cam.focal > 0) ? fxf(g_cam.focal) : (float)MW_FOCAL;
    g_sx = (float)g_gs->Width / (float)MW_SCREEN_W;
    g_sy = (float)g_gs->Height / (float)MW_SCREEN_H;

    g_stq_count = 0;
    g_stq_tex = -1;
    g_stq_alpha = -1;
    bg = (g_cam.space || scene == 2) ? 0u : mw_pal_rgb[MW_PAL_SKY(8)];
    gsKit_clear(g_gs, GS_SETREG_RGBAQ((bg >> 16) & 0xFFu, (bg >> 8) & 0xFFu,
                                      bg & 0xFFu, 0x80, 0x00));
    gsKit_set_test(g_gs, GS_ZTEST_ON);
    gsKit_set_test(g_gs, GS_ATEST_ON);
}

static void ps2_set_region(const mw_region *r)
{
    (void)r;
}

static void ps2_tri(const mw_vertex *a, const mw_vertex *b, const mw_vertex *c,
                    int texture, const mw_region *region)
{
    ps2_v tri[3];
    if (!g_gs_ready || !a || !b || !c)
        return;
    if (region && region->maxx < region->minx)
        return;
    if (!ensure_texture(texture))
        return;
    to_view(a, &tri[0]);
    to_view(b, &tri[1]);
    to_view(c, &tri[2]);
    clip_and_emit(texture, tri, (texture == MW_TEX_WATER) ? 0x60 : 0x80);
}

static void ps2_billboard(fx x, fx y, fx z, fx w, fx h,
                          int texture, u8 shade, u8 fog,
                          const mw_region *region)
{
    float cx = fxf(x) - g_cx;
    float cy = fxf(y) + fxf(h) * 0.5f - g_cy;
    float cz = fxf(z) - g_cz;
    float vx = cx * g_rx + cy * g_ry + cz * g_rz;
    float vy = cx * g_ux + cy * g_uy + cz * g_uz;
    float vz = cx * g_fx + cy * g_fy + cz * g_fz;
    float hw = fxf(w) * 0.5f, hh = fxf(h) * 0.5f;
    float tw, th;
    float s = (float)(shade > 15 ? 15u : shade) / 15.0f;
    float f = (float)(fog > 15 ? 15u : fog) / 15.0f;
    ps2_v t0[3], t1[3];

    if (!g_gs_ready || vz < PS2_NEAR)
        return;
    if (region && region->maxx < region->minx)
        return;
    if (!ensure_texture(texture))
        return;
    tw = (float)g_tex_gs[texture].Width;
    th = (float)g_tex_gs[texture].Height;

    t0[0] = (ps2_v){ vx - hw, vy - hh, vz, 0,  th, s, f };
    t0[1] = (ps2_v){ vx + hw, vy - hh, vz, tw, th, s, f };
    t0[2] = (ps2_v){ vx + hw, vy + hh, vz, tw, 0,  s, f };
    t1[0] = t0[0];
    t1[1] = t0[2];
    t1[2] = (ps2_v){ vx - hw, vy + hh, vz, 0,  0,  s, f };
    clip_and_emit(texture, t0, 0x80);
    clip_and_emit(texture, t1, 0x80);
}

static void ps2_end(void)
{
    flush_stq_batch();
}

static const mw_render_backend k_ps2_backend = {
    ps2_begin,
    ps2_set_region,
    ps2_tri,
    ps2_billboard,
    ps2_end
};

int mw_ps2_gs_init(void)
{
    if (g_gs_ready)
        return 1;
    dmaKit_init(D_CTRL_RELE_OFF, D_CTRL_MFD_OFF, D_CTRL_STS_UNSPEC,
                D_CTRL_STD_OFF, D_CTRL_RCYC_8, 1 << DMA_CHANNEL_GIF);
    dmaKit_chan_init(DMA_CHANNEL_GIF);
    g_gs = gsKit_init_global();
    g_gs->PSM = GS_PSM_CT32;
    g_gs->PSMZ = GS_PSMZ_16S;
    g_gs->ZBuffering = GS_SETTING_ON;
    gsKit_init_screen(g_gs);

    build_cluts();

    memset(&g_hud_gs, 0, sizeof(g_hud_gs));
    g_hud_gs.Width = PS2_HUD_W;
    g_hud_gs.Height = PS2_HUD_H;
    g_hud_gs.PSM = GS_PSM_T8;
    g_hud_gs.ClutPSM = GS_PSM_CT32;
    g_hud_gs.ClutStorageMode = GS_CLUT_STORAGE_CSM1;
    g_hud_gs.Filter = GS_FILTER_NEAREST;
    g_hud_gs.Vram = gsKit_vram_alloc(g_gs,
                                     gsKit_texture_size(PS2_HUD_W, PS2_HUD_H, GS_PSM_T8),
                                     GSKIT_ALLOC_USERBUFFER);
    g_hud_gs.VramClut = g_vram_clut[2];
    memset(g_tex_gen, 0, sizeof(g_tex_gen));
    g_gs_ready = 1;
    return 1;
}

void mw_ps2_gs_register(void)
{
    mw_render_set_backend(&k_ps2_backend);
    mw_render_set_caps(MW_CAP_HARDWARE);
    mw_render_set_backend_name("PS2_GS_STQ_DMA");
}

void mw_ps2_gs_draw_hud(void)
{
    int y;
    if (!g_gs_ready)
        return;
    flush_stq_batch();
    for (y = 0; y < MW_SCREEN_H; ++y)
        memcpy(g_hud_ee + y * PS2_HUD_W, mw_fb + y * MW_SCREEN_W, MW_SCREEN_W);
    FlushCache(0);
    g_hud_gs.Mem = (ps2_u32 *)g_hud_ee;
    g_hud_gs.Clut = (ps2_u32 *)g_clut_hud;
    gsKit_texture_upload(g_gs, &g_hud_gs);

    gsKit_set_test(g_gs, GS_ZTEST_OFF);
    gsKit_set_test(g_gs, GS_ATEST_ON);
    gsKit_prim_sprite_texture(g_gs, &g_hud_gs,
                              0.0f, 0.0f, 0.0f, 0.0f,
                              (float)g_gs->Width, (float)g_gs->Height,
                              (float)MW_SCREEN_W, (float)MW_SCREEN_H,
                              1, GS_SETREG_RGBAQ(0x80, 0x80, 0x80, 0x80, 0x00));
}

void mw_ps2_gs_present(void)
{
    if (!g_gs_ready)
        return;
    gsKit_queue_exec(g_gs);
    gsKit_sync_flip(g_gs);
}

#endif /* MW_PS2_USE_PS2SDK */
