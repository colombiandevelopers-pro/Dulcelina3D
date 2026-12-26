/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_switch_deko.c - Backend 3D hardware Nintendo Switch (Tegra X1 / deko3d).
 *
 * - Shaders Maxwell GLSL 460 compilados con uam.exe (mw_switch_dksh.h).
 * - Descriptores de imagen/sampler cacheados en pool GPU; texturas RGBA8
 *   cargadas por staging buffer con dkCmdBufCopyBufferToImage.
 * - Z-buffer DkImageFormat_Z24S8, sombreado Gouraud + niebla en vertice,
 *   cutout por alfa (billboards/HUD), alpha-blend para agua (2a pasada),
 *   scissor dinamico por portal y overlay HUD 512x256.
 */
#if defined(MW_SWITCH_USE_DEKO3D) && MW_SWITCH_USE_DEKO3D

#include "mw_switch_deko.h"
#include "mw_switch_dksh.h"
#include "mw_render.h"
#include "mw_palette.h"
#include "mw_texture.h"
#include "mw_config.h"
#include "mw_math.h"
#include "mw_fixed.h"

#include <switch.h>
#include <deko3d.h>
#include <string.h>

#define DK_FB_NUM     2
#define DK_FB_W       1280
#define DK_FB_H       720
#define DK_NEAR       0.5f
#define DK_MAX_VERTS  (16384 * 3)
#define DK_HUD_W      512
#define DK_HUD_H      256

#define DK_IMG_SLOT_WHITE MW_MAX_TEXTURES
#define DK_IMG_SLOT_HUD   (MW_MAX_TEXTURES + 1)
#define DK_MAX_IMAGES     (MW_MAX_TEXTURES + 2)
#define DK_MAX_SAMPLERS   2

#define DK_CODE_MEM   (64u * 1024u)
#define DK_CMD_MEM    (256u * 1024u)
#define DK_IMG_MEM    (32u * 1024u * 1024u)
#define DK_DATA_MEM   (8u * 1024u * 1024u)

typedef struct {
    float x, y, z;
    float u, v;
    float r, g, b, a;
} dk_vert;

typedef struct {
    float x, y, z;
    float u, v;
    float s, f;
} dk_vv;

typedef struct {
    int tex_id;
    int mode; /* 0=opaque, 1=masked, 2=water */
    int first;
    int count;
    mw_region region;
    u8 has_region;
} dk_draw;

static DkDevice    g_dev;
static DkQueue     g_queue;
static DkSwapchain g_swap;
static DkMemBlock  g_mem_img;
static DkMemBlock  g_mem_code;
static DkMemBlock  g_mem_data;
static DkMemBlock  g_mem_cmd;
static uint32_t    g_img_off;
static uint32_t    g_data_off;

static DkImage     g_fbs[DK_FB_NUM];
static DkImage     g_depth;
static DkCmdBuf    g_cmdbuf;
static DkCmdList   g_cmd_bind[DK_FB_NUM];

static DkShader    g_vsh;
static DkShader    g_fsh;

static DkImageDescriptor   *g_img_descs;
static DkGpuAddr            g_img_descs_gpu;
static DkSamplerDescriptor *g_smp_descs;
static DkGpuAddr            g_smp_descs_gpu;

static DkImage  g_tex_img[MW_MAX_TEXTURES];
static uint32_t g_tex_w[MW_MAX_TEXTURES];
static uint32_t g_tex_h[MW_MAX_TEXTURES];
static u32      g_tex_gen[MW_MAX_TEXTURES];
static u8       g_tex_ok[MW_MAX_TEXTURES];

static DkImage  g_white_img;
static DkImage  g_hud_img;
static u8      *g_stage_cpu;
static DkGpuAddr g_stage_gpu;
static uint32_t g_stage_cap;

static dk_vert  *g_vbuf_cpu;
static DkGpuAddr g_vbuf_gpu;
static int       g_vcount;

/* Cola ligera de draws en 2 pasadas (opaco/masked primero, agua despues). */
#define DK_MAX_DRAWS 4096
static dk_draw g_draws[DK_MAX_DRAWS];
static int     g_draw_count;
static mw_region g_cur_region;
static u8        g_has_region;

static u32 g_pal_rgba[256];
static u32 g_pal_hud[256];

static int g_ready;
static int g_in_frame;
static int g_slot;

static mw_camera g_cam;
static float g_rx, g_ry, g_rz;
static float g_ux, g_uy, g_uz;
static float g_fx, g_fy, g_fz;
static float g_cx, g_cy, g_cz;
static float g_focal;

static float fxf(fx v)
{
    return (float)v * (1.0f / 65536.0f);
}

static uint32_t align_up(uint32_t v, uint32_t a)
{
    return (a > 1u) ? ((v + a - 1u) & ~(a - 1u)) : v;
}

static uint32_t alloc_img(uint32_t size, uint32_t align)
{
    uint32_t off = align_up(g_img_off, align);
    if (off + size > DK_IMG_MEM)
        return 0xFFFFFFFFu;
    g_img_off = off + size;
    return off;
}

static uint32_t alloc_data(uint32_t size, uint32_t align)
{
    uint32_t off = align_up(g_data_off, align);
    if (off + size > DK_DATA_MEM)
        return 0xFFFFFFFFu;
    g_data_off = off + size;
    return off;
}

static u32 pack_abgr(u32 rgb, u32 a)
{
    u32 r = (rgb >> 16) & 0xFFu;
    u32 g = (rgb >> 8) & 0xFFu;
    u32 b = rgb & 0xFFu;
    return (a << 24) | (b << 16) | (g << 8) | r;
}

static void build_palettes(void)
{
    int i;
    for (i = 0; i < 256; ++i) {
        u32 c = mw_pal_rgb[i];
        g_pal_rgba[i] = pack_abgr(c, (i == 0) ? 0u : 255u);
        g_pal_hud[i]  = pack_abgr(c, (i == MW_HUD_TRANSPARENT) ? 0u : 255u);
    }
}

static void upload_image_rgba(DkImage *img, uint32_t w, uint32_t h,
                              const u8 *src, int sw, int sh,
                              const u32 *pal, int opaque_zero)
{
    uint32_t bytes = w * h * 4u;
    u32 *dst;
    DkCopyBuf copy_src;
    DkImageView view;
    DkImageRect rect;
    int y, x;

    if (bytes > g_stage_cap)
        return;
    dst = (u32 *)g_stage_cpu;
    memset(dst, 0, bytes);
    for (y = 0; y < sh && y < (int)h; ++y) {
        for (x = 0; x < sw && x < (int)w; ++x) {
            u8 idx = src[y * sw + x];
            u32 col = pal[idx];
            if (opaque_zero && idx == 0)
                col |= 0xFF000000u;
            dst[y * (int)w + x] = col;
        }
    }

    dkImageViewDefaults(&view, img);
    copy_src.addr = g_stage_gpu;
    copy_src.rowLength = w;
    copy_src.imageHeight = h;
    rect.x = 0; rect.y = 0; rect.z = 0;
    rect.width = w; rect.height = h; rect.depth = 1;

    dkCmdBufCopyBufferToImage(g_cmdbuf, &copy_src, &view, &rect, 0);
    dkCmdBufBarrier(g_cmdbuf, DkBarrier_Full, DkInvalidateFlags_Image);
    dkQueueSubmitCommands(g_queue, dkCmdBufFinishList(g_cmdbuf));
    dkQueueWaitIdle(g_queue);
    dkCmdBufClear(g_cmdbuf);
}

static void update_image_desc(uint32_t slot, DkImage *img)
{
    DkImageView view;
    dkImageViewDefaults(&view, img);
    dkImageDescriptorInitialize(&g_img_descs[slot], &view, false, false);
}

static int ensure_texture(int idx)
{
    const mw_texture *t;
    uint32_t w = 8, h = 8;

    if (idx < 0 || idx >= MW_MAX_TEXTURES)
        return 0;
    t = &mw_textures[idx];
    if (!t->pixels || t->w == 0 || t->h == 0)
        return 0;
    if (g_tex_ok[idx] && g_tex_gen[idx] == t->generation)
        return 1;

    while (w < (uint32_t)t->w && w < 64u) w <<= 1;
    while (h < (uint32_t)t->h && h < 64u) h <<= 1;

    if (!g_tex_ok[idx]) {
        DkImageLayoutMaker lm;
        DkImageLayout layout;
        uint32_t off;
        dkImageLayoutMakerDefaults(&lm, g_dev);
        lm.flags = DkImageFlags_Usage2DEngine;
        lm.format = DkImageFormat_RGBA8_Unorm;
        lm.dimensions[0] = w;
        lm.dimensions[1] = h;
        dkImageLayoutInitialize(&layout, &lm);
        off = alloc_img((uint32_t)dkImageLayoutGetSize(&layout),
                        dkImageLayoutGetAlignment(&layout));
        if (off == 0xFFFFFFFFu)
            return 0;
        dkImageInitialize(&g_tex_img[idx], &layout, g_mem_img, off);
        update_image_desc((uint32_t)idx, &g_tex_img[idx]);
        g_tex_w[idx] = w;
        g_tex_h[idx] = h;
        g_tex_ok[idx] = 1;
    }

    upload_image_rgba(&g_tex_img[idx], g_tex_w[idx], g_tex_h[idx],
                      t->pixels, (int)t->w, (int)t->h,
                      g_pal_rgba, !t->masked);
    g_tex_gen[idx] = t->generation;
    return 1;
}

static void push_vert(float x, float y, float z, float u, float v,
                      float r, float g, float b, float a)
{
    dk_vert *o = &g_vbuf_cpu[g_vcount++];
    o->x = x; o->y = y; o->z = z;
    o->u = u; o->v = v;
    o->r = r; o->g = g; o->b = b; o->a = a;
}

static void record_draw(int tex_id, int mode, int first, int count)
{
    dk_draw *d;
    if (count <= 0)
        return;
    if (g_draw_count > 0) {
        dk_draw *prev = &g_draws[g_draw_count - 1];
        if (prev->tex_id == tex_id && prev->mode == mode &&
            prev->first + prev->count == first &&
            prev->has_region == g_has_region &&
            (!g_has_region ||
             (prev->region.minx == g_cur_region.minx &&
              prev->region.miny == g_cur_region.miny &&
              prev->region.maxx == g_cur_region.maxx &&
              prev->region.maxy == g_cur_region.maxy))) {
            prev->count += count;
            return;
        }
    }
    if (g_draw_count >= DK_MAX_DRAWS)
        return;
    d = &g_draws[g_draw_count++];
    d->tex_id = tex_id;
    d->mode = mode;
    d->first = first;
    d->count = count;
    d->has_region = g_has_region;
    d->region = g_cur_region;
}

static void emit_tri(int tex_id, int mode, const dk_vv *a, const dk_vv *b,
                     const dk_vv *c, float alpha, int under, int scene)
{
    const dk_vv *in[3] = { a, b, c };
    float inv_w = 1.0f / (float)g_tex_w[tex_id];
    float inv_h = 1.0f / (float)g_tex_h[tex_id];
    u32 fc = under ? mw_pal_rgb[MW_PAL_RAMP(MW_HUE_TEAL, 4)]
                   : mw_pal_rgb[scene == 2 ? MW_FOG_SPACE : MW_FOG_INDEX];
    float fr = (float)((fc >> 16) & 0xFFu) / 255.0f;
    float fg = (float)((fc >> 8) & 0xFFu) / 255.0f;
    float fb = (float)(fc & 0xFFu) / 255.0f;
    int first = g_vcount, i;

    if (g_vcount + 3 > DK_MAX_VERTS)
        return;
    for (i = 0; i < 3; ++i) {
        float iz = 1.0f / in[i]->z;
        float sx = 160.0f + in[i]->x * g_focal * iz;
        float sy = 100.0f - in[i]->y * g_focal * iz;
        float nx = (sx / (float)MW_SCREEN_W) * 2.0f - 1.0f;
        float ny = 1.0f - (sy / (float)MW_SCREEN_H) * 2.0f;
        float z01 = 1.0f - (DK_NEAR * iz);
        float sh = 0.08f + 0.92f * in[i]->s;
        float f = in[i]->f;
        float r = sh * (1.0f - f) + fr * f;
        float g = sh * (1.0f - f) + fg * f;
        float bl = sh * (1.0f - f) + fb * f;
        if (z01 < 0.0f) z01 = 0.0f;
        if (z01 > 1.0f) z01 = 1.0f;
        push_vert(nx, ny, z01,
                  in[i]->u * inv_w, in[i]->v * inv_h,
                  r, g, bl, (mode == 1) ? -1.0f : alpha);
    }
    record_draw(tex_id, mode, first, 3);
}

static void clip_and_emit(int tex_id, int mode, const dk_vv in[3], float alpha)
{
    dk_vv out[4];
    int n = 0, i;
    int under = mw_render_env_underwater();
    int scene = mw_render_env_scene();

    for (i = 0; i < 3; ++i) {
        const dk_vv *a = &in[i];
        const dk_vv *b = &in[(i + 1) % 3];
        int ina = (a->z >= DK_NEAR);
        int inb = (b->z >= DK_NEAR);
        if (ina && inb) {
            out[n++] = *b;
        } else if (ina && !inb) {
            float t = (DK_NEAR - a->z) / (b->z - a->z);
            dk_vv m = { a->x + (b->x - a->x) * t, a->y + (b->y - a->y) * t, DK_NEAR,
                        a->u + (b->u - a->u) * t, a->v + (b->v - a->v) * t,
                        a->s + (b->s - a->s) * t, a->f + (b->f - a->f) * t };
            out[n++] = m;
        } else if (!ina && inb) {
            float t = (DK_NEAR - a->z) / (b->z - a->z);
            dk_vv m = { a->x + (b->x - a->x) * t, a->y + (b->y - a->y) * t, DK_NEAR,
                        a->u + (b->u - a->u) * t, a->v + (b->v - a->v) * t,
                        a->s + (b->s - a->s) * t, a->f + (b->f - a->f) * t };
            out[n++] = m;
            out[n++] = *b;
        }
    }
    if (n < 3)
        return;
    emit_tri(tex_id, mode, &out[0], &out[1], &out[2], alpha, under, scene);
    if (n == 4)
        emit_tri(tex_id, mode, &out[0], &out[2], &out[3], alpha, under, scene);
}

static void to_view(const mw_vertex *v, dk_vv *out)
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

static void dk_begin(const mw_camera *cam)
{
    if (!g_in_frame || !cam)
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
    g_vcount = 0;
    g_draw_count = 0;
    g_has_region = 0;
}

static void dk_set_region(const mw_region *r)
{
    if (!r || r->fullscreen || r->maxx < r->minx || r->maxy < r->miny) {
        g_has_region = 0;
    } else {
        g_has_region = 1;
        g_cur_region = *r;
    }
}

static void dk_tri(const mw_vertex *a, const mw_vertex *b, const mw_vertex *c,
                   int texture, const mw_region *region)
{
    dk_vv tri[3];
    int mode;
    if (!g_in_frame || !a || !b || !c)
        return;
    if (region && region->maxx < region->minx)
        return;
    dk_set_region(region);
    if (!ensure_texture(texture))
        return;
    mode = (texture == MW_TEX_WATER) ? 2 : (mw_textures[texture].masked ? 1 : 0);
    to_view(a, &tri[0]);
    to_view(b, &tri[1]);
    to_view(c, &tri[2]);
    clip_and_emit(texture, mode, tri, (mode == 2) ? 0.72f : 1.0f);
}

static void dk_billboard(fx x, fx y, fx z, fx w, fx h,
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
    dk_vv t0[3], t1[3];

    if (!g_in_frame || vz < DK_NEAR)
        return;
    if (region && region->maxx < region->minx)
        return;
    dk_set_region(region);
    if (!ensure_texture(texture))
        return;
    tw = (float)mw_textures[texture].w;
    th = (float)mw_textures[texture].h;

    t0[0] = (dk_vv){ vx - hw, vy - hh, vz, 0,  th, s, f };
    t0[1] = (dk_vv){ vx + hw, vy - hh, vz, tw, th, s, f };
    t0[2] = (dk_vv){ vx + hw, vy + hh, vz, tw, 0,  s, f };
    t1[0] = t0[0];
    t1[1] = t0[2];
    t1[2] = (dk_vv){ vx - hw, vy + hh, vz, 0,  0,  s, f };
    clip_and_emit(texture, 1, t0, 1.0f);
    clip_and_emit(texture, 1, t1, 1.0f);
}

static void submit_scene_cmds(void)
{
    DkViewport vp = { 0.0f, 0.0f, (float)DK_FB_W, (float)DK_FB_H, 0.0f, 1.0f };
    DkScissor full = { 0, 0, DK_FB_W, DK_FB_H };
    DkShader const *shaders[2] = { &g_vsh, &g_fsh };
    DkRasterizerState rast;
    DkColorState col_op, col_blend;
    DkColorWriteState cwrite;
    DkBlendState blend;
    DkDepthStencilState ds_sky, ds_op, ds_water;
    DkVtxAttribState attribs[3] = {
        { 0, 0, 0,                  DkVtxAttribSize_3x32, DkVtxAttribType_Float, 0 },
        { 0, 0, 3 * sizeof(float),  DkVtxAttribSize_2x32, DkVtxAttribType_Float, 0 },
        { 0, 0, 5 * sizeof(float),  DkVtxAttribSize_4x32, DkVtxAttribType_Float, 0 }
    };
    DkVtxBufferState vstate = { sizeof(dk_vert), 0 };
    int phase, i, sky_first = -1;
    u32 bg;

    dkRasterizerStateDefaults(&rast);
    rast.cullMode = DkFace_None;
    dkColorStateDefaults(&col_op);
    dkColorStateDefaults(&col_blend);
    col_blend.blendEnableMask = 0x1u;
    dkColorWriteStateDefaults(&cwrite);
    dkBlendStateSetFactors(&blend, DkBlendFactor_SrcAlpha,
                           DkBlendFactor_InvSrcAlpha,
                           DkBlendFactor_One, DkBlendFactor_Zero);
    blend.colorBlendOp = DkBlendOp_Add;
    blend.alphaBlendOp = DkBlendOp_Add;
    dkDepthStencilStateDefaults(&ds_sky);
    ds_sky.depthTestEnable = false;
    ds_sky.depthWriteEnable = false;
    dkDepthStencilStateDefaults(&ds_op);
    dkDepthStencilStateDefaults(&ds_water);
    ds_water.depthWriteEnable = false;

    if (!g_cam.space && mw_render_env_scene() != 2 && g_vcount + 6 <= DK_MAX_VERTS) {
        u32 top = mw_pal_rgb[MW_PAL_SKY(15)];
        u32 hor = mw_pal_rgb[MW_PAL_SKY(0)];
        float tr = (float)((top >> 16) & 0xFFu) / 255.0f;
        float tg = (float)((top >> 8) & 0xFFu) / 255.0f;
        float tb = (float)(top & 0xFFu) / 255.0f;
        float hr = (float)((hor >> 16) & 0xFFu) / 255.0f;
        float hg = (float)((hor >> 8) & 0xFFu) / 255.0f;
        float hb = (float)(hor & 0xFFu) / 255.0f;
        sky_first = g_vcount;
        push_vert(-1, -1, 1, 0, 0, hr, hg, hb, 1);
        push_vert( 1, -1, 1, 0, 0, hr, hg, hb, 1);
        push_vert( 1,  1, 1, 0, 0, tr, tg, tb, 1);
        push_vert(-1, -1, 1, 0, 0, hr, hg, hb, 1);
        push_vert( 1,  1, 1, 0, 0, tr, tg, tb, 1);
        push_vert(-1,  1, 1, 0, 0, tr, tg, tb, 1);
    }

    bg = (g_cam.space || mw_render_env_scene() == 2) ? 0u : mw_pal_rgb[MW_PAL_SKY(0)];
    dkCmdBufSetViewports(g_cmdbuf, 0, &vp, 1);
    dkCmdBufSetScissors(g_cmdbuf, 0, &full, 1);
    dkCmdBufClearColorFloat(g_cmdbuf, 0, DkColorMask_RGBA,
                            (float)((bg >> 16) & 0xFFu) / 255.0f,
                            (float)((bg >> 8) & 0xFFu) / 255.0f,
                            (float)(bg & 0xFFu) / 255.0f, 1.0f);
    dkCmdBufClearDepthStencil(g_cmdbuf, true, 1.0f, 0, 0);
    dkCmdBufBindShaders(g_cmdbuf, DkStageFlag_GraphicsMask, shaders, 2);
    dkCmdBufBindRasterizerState(g_cmdbuf, &rast);
    dkCmdBufBindColorWriteState(g_cmdbuf, &cwrite);
    dkCmdBufBindBlendStates(g_cmdbuf, 0, &blend, 1);
    dkCmdBufBindVtxAttribState(g_cmdbuf, attribs, 3);
    dkCmdBufBindVtxBufferState(g_cmdbuf, &vstate, 1);
    dkCmdBufBindVtxBuffer(g_cmdbuf, 0, g_vbuf_gpu,
                         (uint32_t)(DK_MAX_VERTS * sizeof(dk_vert)));
    dkCmdBufBindImageDescriptorSet(g_cmdbuf, g_img_descs_gpu, DK_MAX_IMAGES);
    dkCmdBufBindSamplerDescriptorSet(g_cmdbuf, g_smp_descs_gpu, DK_MAX_SAMPLERS);

    if (sky_first >= 0) {
        dkCmdBufBindDepthStencilState(g_cmdbuf, &ds_sky);
        dkCmdBufBindColorState(g_cmdbuf, &col_op);
        dkCmdBufBindTexture(g_cmdbuf, DkStage_Fragment, 0,
                            dkMakeTextureHandle(DK_IMG_SLOT_WHITE, 0));
        dkCmdBufDraw(g_cmdbuf, DkPrimitive_Triangles, 6, 1, (uint32_t)sky_first, 0);
    }

    for (phase = 0; phase < 2; ++phase) {
        dkCmdBufBindDepthStencilState(g_cmdbuf, phase == 0 ? &ds_op : &ds_water);
        dkCmdBufBindColorState(g_cmdbuf, phase == 0 ? &col_op : &col_blend);
        for (i = 0; i < g_draw_count; ++i) {
            const dk_draw *d = &g_draws[i];
            int is_water = (d->mode == 2);
            if (is_water != phase)
                continue;
            if (d->has_region) {
                uint32_t sx = (uint32_t)(d->region.minx * DK_FB_W / MW_SCREEN_W);
                uint32_t sy = (uint32_t)(d->region.miny * DK_FB_H / MW_SCREEN_H);
                uint32_t sw = (uint32_t)((d->region.maxx + 1 - d->region.minx) * DK_FB_W / MW_SCREEN_W);
                uint32_t sh = (uint32_t)((d->region.maxy + 1 - d->region.miny) * DK_FB_H / MW_SCREEN_H);
                DkScissor sc = { sx, sy, sw, sh };
                dkCmdBufSetScissors(g_cmdbuf, 0, &sc, 1);
            } else {
                dkCmdBufSetScissors(g_cmdbuf, 0, &full, 1);
            }
            dkCmdBufBindTexture(g_cmdbuf, DkStage_Fragment, 0,
                                dkMakeTextureHandle((uint32_t)d->tex_id,
                                                    d->mode == 1 ? 1u : 0u));
            dkCmdBufDraw(g_cmdbuf, DkPrimitive_Triangles,
                         (uint32_t)d->count, 1, (uint32_t)d->first, 0);
        }
    }
    dkQueueSubmitCommands(g_queue, dkCmdBufFinishList(g_cmdbuf));
    dkQueueWaitIdle(g_queue);
    dkCmdBufClear(g_cmdbuf);
}

static void dk_end(void)
{
    if (!g_in_frame)
        return;
    submit_scene_cmds();
}

static const mw_render_backend k_deko_backend = {
    dk_begin,
    dk_set_region,
    dk_tri,
    dk_billboard,
    dk_end
};

static void load_shader_mem(DkShader *sh, const uint8_t *data, uint32_t size,
                            uint32_t *code_off)
{
    DkShaderMaker sm;
    uint32_t off = align_up(*code_off, DK_SHADER_CODE_ALIGNMENT);
    memcpy((uint8_t *)dkMemBlockGetCpuAddr(g_mem_code) + off, data, size);
    dkShaderMakerDefaults(&sm, g_mem_code, off);
    dkShaderInitialize(sh, &sm);
    *code_off = off + size;
}

int mw_switch_deko_init(void)
{
    DkDeviceMaker dm;
    DkQueueMaker qm;
    DkMemBlockMaker mm;
    DkImageLayoutMaker lm;
    DkImageLayout fb_layout, z_layout, w_layout, h_layout;
    DkImage const *fb_ptrs[DK_FB_NUM];
    DkSwapchainMaker swm;
    DkCmdBufMaker cbm;
    DkSampler smp_rep, smp_clp;
    uint32_t code_off = 0, off, i;
    static const u8 white_px[8 * 8] = { 0 };
    u32 white_pal[256];

    if (g_ready)
        return 1;

    dkDeviceMakerDefaults(&dm);
    g_dev = dkDeviceCreate(&dm);
    if (!g_dev)
        return 0;

    dkQueueMakerDefaults(&qm, g_dev);
    qm.flags = DkQueueFlags_Graphics;
    g_queue = dkQueueCreate(&qm);

    dkMemBlockMakerDefaults(&mm, g_dev, DK_IMG_MEM);
    mm.flags = DkMemBlockFlags_GpuCached | DkMemBlockFlags_Image;
    g_mem_img = dkMemBlockCreate(&mm);

    dkMemBlockMakerDefaults(&mm, g_dev, DK_CODE_MEM);
    mm.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached | DkMemBlockFlags_Code;
    g_mem_code = dkMemBlockCreate(&mm);

    dkMemBlockMakerDefaults(&mm, g_dev, DK_DATA_MEM);
    mm.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
    g_mem_data = dkMemBlockCreate(&mm);

    dkMemBlockMakerDefaults(&mm, g_dev, DK_CMD_MEM);
    mm.flags = DkMemBlockFlags_CpuUncached | DkMemBlockFlags_GpuCached;
    g_mem_cmd = dkMemBlockCreate(&mm);

    dkCmdBufMakerDefaults(&cbm, g_dev);
    g_cmdbuf = dkCmdBufCreate(&cbm);
    dkCmdBufAddMemory(g_cmdbuf, g_mem_cmd, 0, DK_CMD_MEM);

    dkImageLayoutMakerDefaults(&lm, g_dev);
    lm.flags = DkImageFlags_UsageRender | DkImageFlags_UsagePresent | DkImageFlags_HwCompression;
    lm.format = DkImageFormat_RGBA8_Unorm;
    lm.dimensions[0] = DK_FB_W;
    lm.dimensions[1] = DK_FB_H;
    dkImageLayoutInitialize(&fb_layout, &lm);
    for (i = 0; i < DK_FB_NUM; ++i) {
        off = alloc_img((uint32_t)dkImageLayoutGetSize(&fb_layout),
                        dkImageLayoutGetAlignment(&fb_layout));
        dkImageInitialize(&g_fbs[i], &fb_layout, g_mem_img, off);
        fb_ptrs[i] = &g_fbs[i];
        {
            DkImageView cv, zv;
            DkImageView const *cvs[1] = { &cv };
            if (i == 0) {
                dkImageLayoutMakerDefaults(&lm, g_dev);
                lm.flags = DkImageFlags_UsageRender | DkImageFlags_HwCompression;
                lm.format = DkImageFormat_Z24S8;
                lm.dimensions[0] = DK_FB_W;
                lm.dimensions[1] = DK_FB_H;
                dkImageLayoutInitialize(&z_layout, &lm);
                off = alloc_img((uint32_t)dkImageLayoutGetSize(&z_layout),
                                dkImageLayoutGetAlignment(&z_layout));
                dkImageInitialize(&g_depth, &z_layout, g_mem_img, off);
            }
            dkImageViewDefaults(&cv, &g_fbs[i]);
            dkImageViewDefaults(&zv, &g_depth);
            dkCmdBufBindRenderTargets(g_cmdbuf, cvs, 1, &zv);
            g_cmd_bind[i] = dkCmdBufFinishList(g_cmdbuf);
        }
    }

    dkSwapchainMakerDefaults(&swm, g_dev, nwindowGetDefault(), fb_ptrs, DK_FB_NUM);
    g_swap = dkSwapchainCreate(&swm);

    load_shader_mem(&g_vsh, sw_world_vsh_dksh, sw_world_vsh_size, &code_off);
    load_shader_mem(&g_fsh, sw_world_fsh_dksh, sw_world_fsh_size, &code_off);

    off = alloc_data(DK_MAX_IMAGES * sizeof(DkImageDescriptor), DK_IMAGE_DESCRIPTOR_ALIGNMENT);
    g_img_descs = (DkImageDescriptor *)((u8 *)dkMemBlockGetCpuAddr(g_mem_data) + off);
    g_img_descs_gpu = dkMemBlockGetGpuAddr(g_mem_data) + off;

    off = alloc_data(DK_MAX_SAMPLERS * sizeof(DkSamplerDescriptor), DK_SAMPLER_DESCRIPTOR_ALIGNMENT);
    g_smp_descs = (DkSamplerDescriptor *)((u8 *)dkMemBlockGetCpuAddr(g_mem_data) + off);
    g_smp_descs_gpu = dkMemBlockGetGpuAddr(g_mem_data) + off;

    g_stage_cap = DK_HUD_W * DK_HUD_H * 4u;
    off = alloc_data(g_stage_cap, 256u);
    g_stage_cpu = (u8 *)dkMemBlockGetCpuAddr(g_mem_data) + off;
    g_stage_gpu = dkMemBlockGetGpuAddr(g_mem_data) + off;

    off = alloc_data((uint32_t)(DK_MAX_VERTS * sizeof(dk_vert)), 16u);
    g_vbuf_cpu = (dk_vert *)((u8 *)dkMemBlockGetCpuAddr(g_mem_data) + off);
    g_vbuf_gpu = dkMemBlockGetGpuAddr(g_mem_data) + off;

    dkSamplerDefaults(&smp_rep);
    smp_rep.wrapMode[0] = DkWrapMode_Repeat;
    smp_rep.wrapMode[1] = DkWrapMode_Repeat;
    smp_rep.wrapMode[2] = DkWrapMode_ClampToEdge;
    dkSamplerDescriptorInitialize(&g_smp_descs[0], &smp_rep);

    dkSamplerDefaults(&smp_clp);
    smp_clp.wrapMode[0] = DkWrapMode_ClampToEdge;
    smp_clp.wrapMode[1] = DkWrapMode_ClampToEdge;
    smp_clp.wrapMode[2] = DkWrapMode_ClampToEdge;
    dkSamplerDescriptorInitialize(&g_smp_descs[1], &smp_clp);

    build_palettes();
    memset(white_pal, 0xFF, sizeof(white_pal));

    dkImageLayoutMakerDefaults(&lm, g_dev);
    lm.flags = DkImageFlags_Usage2DEngine;
    lm.format = DkImageFormat_RGBA8_Unorm;
    lm.dimensions[0] = 8;
    lm.dimensions[1] = 8;
    dkImageLayoutInitialize(&w_layout, &lm);
    off = alloc_img((uint32_t)dkImageLayoutGetSize(&w_layout),
                    dkImageLayoutGetAlignment(&w_layout));
    dkImageInitialize(&g_white_img, &w_layout, g_mem_img, off);
    upload_image_rgba(&g_white_img, 8, 8, white_px, 8, 8, white_pal, 1);
    update_image_desc(DK_IMG_SLOT_WHITE, &g_white_img);

    lm.dimensions[0] = DK_HUD_W;
    lm.dimensions[1] = DK_HUD_H;
    dkImageLayoutInitialize(&h_layout, &lm);
    off = alloc_img((uint32_t)dkImageLayoutGetSize(&h_layout),
                    dkImageLayoutGetAlignment(&h_layout));
    dkImageInitialize(&g_hud_img, &h_layout, g_mem_img, off);
    update_image_desc(DK_IMG_SLOT_HUD, &g_hud_img);

    memset(g_tex_ok, 0, sizeof(g_tex_ok));
    memset(g_tex_gen, 0, sizeof(g_tex_gen));
    g_ready = 1;
    return 1;
}

void mw_switch_deko_register(void)
{
    mw_render_set_backend(&k_deko_backend);
    mw_render_set_caps(MW_CAP_HARDWARE);
    mw_render_set_backend_name("SWITCH_DEKO3D");
}

void mw_switch_deko_begin_frame(void)
{
    if (!g_ready)
        return;
    g_slot = dkQueueAcquireImage(g_queue, g_swap);
    dkQueueSubmitCommands(g_queue, g_cmd_bind[g_slot]);
    g_in_frame = 1;
}

void mw_switch_deko_draw_hud(void)
{
    float u1 = (float)MW_SCREEN_W / (float)DK_HUD_W;
    float v1 = (float)MW_SCREEN_H / (float)DK_HUD_H;
    DkScissor full = { 0, 0, DK_FB_W, DK_FB_H };
    DkDepthStencilState ds_off;
    DkColorState col_op;
    int first;

    if (!g_in_frame || g_vcount + 6 > DK_MAX_VERTS)
        return;
    upload_image_rgba(&g_hud_img, DK_HUD_W, DK_HUD_H,
                      mw_fb, MW_SCREEN_W, MW_SCREEN_H, g_pal_hud, 0);

    first = g_vcount;
    push_vert(-1, -1, 0, 0,  v1, 1, 1, 1, -1);
    push_vert( 1, -1, 0, u1, v1, 1, 1, 1, -1);
    push_vert( 1,  1, 0, u1, 0,  1, 1, 1, -1);
    push_vert(-1, -1, 0, 0,  v1, 1, 1, 1, -1);
    push_vert( 1,  1, 0, u1, 0,  1, 1, 1, -1);
    push_vert(-1,  1, 0, 0,  0,  1, 1, 1, -1);

    dkDepthStencilStateDefaults(&ds_off);
    ds_off.depthTestEnable = false;
    ds_off.depthWriteEnable = false;
    dkColorStateDefaults(&col_op);

    dkCmdBufSetScissors(g_cmdbuf, 0, &full, 1);
    dkCmdBufBindDepthStencilState(g_cmdbuf, &ds_off);
    dkCmdBufBindColorState(g_cmdbuf, &col_op);
    dkCmdBufBindTexture(g_cmdbuf, DkStage_Fragment, 0,
                        dkMakeTextureHandle(DK_IMG_SLOT_HUD, 1u));
    dkCmdBufDraw(g_cmdbuf, DkPrimitive_Triangles, 6, 1, (uint32_t)first, 0);
    dkQueueSubmitCommands(g_queue, dkCmdBufFinishList(g_cmdbuf));
    dkQueueWaitIdle(g_queue);
    dkCmdBufClear(g_cmdbuf);
}

void mw_switch_deko_end_frame(void)
{
    if (!g_in_frame)
        return;
    g_in_frame = 0;
    dkQueuePresentImage(g_queue, g_swap, g_slot);
}

void mw_switch_deko_shutdown(void)
{
    if (!g_ready)
        return;
    dkQueueWaitIdle(g_queue);
    dkQueueDestroy(g_queue);
    dkCmdBufDestroy(g_cmdbuf);
    dkSwapchainDestroy(g_swap);
    dkMemBlockDestroy(g_mem_cmd);
    dkMemBlockDestroy(g_mem_data);
    dkMemBlockDestroy(g_mem_code);
    dkMemBlockDestroy(g_mem_img);
    dkDeviceDestroy(g_dev);
    g_ready = 0;
}

#endif /* MW_SWITCH_USE_DEKO3D */
