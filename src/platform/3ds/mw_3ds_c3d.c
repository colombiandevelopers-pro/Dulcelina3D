/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_3ds_c3d.c - Backend 3D hardware Nintendo 3DS (PICA200 / citro3d).
 *
 * - Shader de vertices PICA200 ensamblado con picasso.exe (vshader_shbin.h).
 * - Texturas GPU_RGBA8 en mosaico Morton 8x8 cacheadas en VRAM/linearAlloc.
 * - Z-buffer GPU_RB_DEPTH24_STENCIL8, modulacion Gouraud + niebla en vertice,
 *   alpha-test para billboards y alpha-blend para agua.
 * - Scissor por portal (C3D_SetScissor) y HUD 8bpp->RGBA8 512x256.
 */
#if defined(MW_3DS_USE_C3D) && MW_3DS_USE_C3D

#include "mw_3ds_c3d.h"
#include "vshader_shbin.h"
#include "mw_render.h"
#include "mw_palette.h"
#include "mw_texture.h"
#include "mw_config.h"
#include "mw_math.h"
#include "mw_fixed.h"

#include <3ds.h>
#include <citro3d.h>
#include <string.h>

#define C3D_SCR_W 400
#define C3D_SCR_H 240
#define C3D_SX ((float)C3D_SCR_W / (float)MW_SCREEN_W)
#define C3D_SY ((float)C3D_SCR_H / (float)MW_SCREEN_H)
#define C3D_NEAR 0.5f
#define C3D_MAX_VERTS (16384)
#define C3D_HUD_W 512
#define C3D_HUD_H 256

#define C3D_DISPLAY_TRANSFER_FLAGS \
    (GX_TRANSFER_FLIP_VERT(0) | GX_TRANSFER_OUT_TILED(0) | GX_TRANSFER_RAW_COPY(0) | \
     GX_TRANSFER_IN_FORMAT(GX_TRANSFER_FMT_RGBA8) | \
     GX_TRANSFER_OUT_FORMAT(GX_TRANSFER_FMT_RGB8) | \
     GX_TRANSFER_SCALING(GX_TRANSFER_SCALE_NO))

typedef struct {
    float x, y, z;
    float u, v;
    float r, g, b, a;
} c3d_vert;

typedef struct {
    float x, y, z;
    float u, v;
    float s, f;
} c3d_vv;

static C3D_RenderTarget *g_target;
static DVLB_s *g_dvlb;
static shaderProgram_s g_prog;
static int g_uloc_proj;
static C3D_Mtx g_proj;

static c3d_vert *g_vbo;
static int g_vcount;
static int g_batch_start;
static int g_batch_tex = -1;
static int g_batch_mode = -1; /* 0=solid, 1=masked, 2=water, 3=untex */

static C3D_Tex g_tex[MW_MAX_TEXTURES];
static u32     g_tex_gen[MW_MAX_TEXTURES];
static u8      g_tex_ok[MW_MAX_TEXTURES];
static u32     g_pal_abgr[256]; /* RGBA8 little-endian: (R<<24)|(G<<16)|(B<<8)|A */
static u32     g_pal_hud[256];

static C3D_Tex g_hud_tex;
static u8      g_hud_ok;
static C3D_Tex g_white_tex;

static int g_c3d_ready;
static int g_in_frame;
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

/* Mapeo Morton dentro de un tile 8x8 de PICA200. */
static const u8 k_morton8[64] = {
     0,  1,  4,  5, 16, 17, 20, 21,
     2,  3,  6,  7, 18, 19, 22, 23,
     8,  9, 12, 13, 24, 25, 28, 29,
    10, 11, 14, 15, 26, 27, 30, 31,
    32, 33, 36, 37, 48, 49, 52, 53,
    34, 35, 38, 39, 50, 51, 54, 55,
    40, 41, 44, 45, 56, 57, 60, 61,
    42, 43, 46, 47, 58, 59, 62, 63
};

static u32 pack_pica_rgba8(u32 rgb, u32 a)
{
    u32 r = (rgb >> 16) & 0xFFu;
    u32 g = (rgb >> 8) & 0xFFu;
    u32 b = rgb & 0xFFu;
    /* PICA200 RGBA8 en memoria little-endian: byte0=A, byte1=B, byte2=G, byte3=R. */
    return (r << 24) | (g << 16) | (b << 8) | (a & 0xFFu);
}

static void build_palettes(void)
{
    int i;
    for (i = 0; i < 256; ++i) {
        u32 c = mw_pal_rgb[i];
        g_pal_abgr[i] = pack_pica_rgba8(c, (i == 0) ? 0u : 255u);
        g_pal_hud[i]  = pack_pica_rgba8(c, (i == MW_HUD_TRANSPARENT) ? 0u : 255u);
    }
}

static void upload_tiled_rgba8(C3D_Tex *dst, const u8 *src, int sw, int sh,
                               const u32 *pal, int opaque_zero)
{
    u32 *out = (u32 *)dst->data;
    int tw = (int)dst->width;
    int th = (int)dst->height;
    int y, x;

    memset(out, 0, (size_t)tw * (size_t)th * 4u);
    for (y = 0; y < sh && y < th; ++y) {
        int ty = (th - 1 - y); /* V=0 abajo en PICA200 */
        int tile_y = ty >> 3;
        int iy = ty & 7;
        for (x = 0; x < sw && x < tw; ++x) {
            int tile_x = x >> 3;
            int ix = x & 7;
            u8 idx = src[y * sw + x];
            u32 col = pal[idx];
            if (opaque_zero && idx == 0)
                col |= 0xFFu;
            out[((tile_y * (tw >> 3) + tile_x) << 6) + k_morton8[(iy << 3) + ix]] = col;
        }
    }
    GSPGPU_FlushDataCache(out, (u32)(tw * th * 4));
}

static int ensure_texture(int idx)
{
    const mw_texture *t;
    int w = 8, h = 8;

    if (idx < 0 || idx >= MW_MAX_TEXTURES)
        return 0;
    t = &mw_textures[idx];
    if (!t->pixels || t->w == 0 || t->h == 0)
        return 0;
    if (g_tex_ok[idx] && g_tex_gen[idx] == t->generation)
        return 1;

    while (w < (int)t->w && w < 64) w <<= 1;
    while (h < (int)t->h && h < 64) h <<= 1;

    if (!g_tex_ok[idx]) {
        if (!C3D_TexInit(&g_tex[idx], (u16)w, (u16)h, GPU_RGBA8))
            return 0;
        C3D_TexSetFilter(&g_tex[idx], GPU_NEAREST, GPU_NEAREST);
        C3D_TexSetWrap(&g_tex[idx],
                       t->masked ? GPU_CLAMP_TO_EDGE : GPU_REPEAT,
                       t->masked ? GPU_CLAMP_TO_EDGE : GPU_REPEAT);
        g_tex_ok[idx] = 1;
    }
    upload_tiled_rgba8(&g_tex[idx], t->pixels, (int)t->w, (int)t->h,
                       g_pal_abgr, !t->masked);
    g_tex_gen[idx] = t->generation;
    return 1;
}

static void flush_batch(void)
{
    int count = g_vcount - g_batch_start;
    if (count <= 0)
        return;

    if (g_batch_mode == 3) {
        C3D_TexBind(0, &g_white_tex);
        C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
        C3D_AlphaTest(false, GPU_ALWAYS, 0);
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
    } else if (g_batch_mode == 2) {
        C3D_TexBind(0, &g_tex[g_batch_tex]);
        C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_COLOR);
        C3D_AlphaTest(false, GPU_ALWAYS, 0);
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD,
                       GPU_SRC_ALPHA, GPU_ONE_MINUS_SRC_ALPHA, GPU_ONE, GPU_ZERO);
    } else if (g_batch_mode == 1) {
        C3D_TexBind(0, &g_tex[g_batch_tex]);
        C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL);
        C3D_AlphaTest(true, GPU_GREATER, 127);
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
    } else {
        C3D_TexBind(0, &g_tex[g_batch_tex]);
        C3D_DepthTest(true, GPU_GEQUAL, GPU_WRITE_ALL);
        C3D_AlphaTest(false, GPU_ALWAYS, 0);
        C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
    }
    C3D_DrawArrays(GPU_TRIANGLES, g_batch_start, count);
    g_batch_start = g_vcount;
}

static void push_vert(float x, float y, float z, float u, float v,
                      float r, float g, float b, float a)
{
    c3d_vert *o = &g_vbo[g_vcount++];
    o->x = x; o->y = y; o->z = z;
    o->u = u; o->v = v;
    o->r = r; o->g = g; o->b = b; o->a = a;
}

static void emit_tri(int tex_id, int mode, const c3d_vv *a, const c3d_vv *b,
                     const c3d_vv *c, float alpha, int under, int scene)
{
    const c3d_vv *in[3] = { a, b, c };
    float inv_w = 1.0f / (float)g_tex[tex_id].width;
    float inv_h = 1.0f / (float)g_tex[tex_id].height;
    u32 fc = under ? mw_pal_rgb[MW_PAL_RAMP(MW_HUE_TEAL, 4)]
                   : mw_pal_rgb[scene == 2 ? MW_FOG_SPACE : MW_FOG_INDEX];
    float fr = (float)((fc >> 16) & 0xFFu) / 255.0f;
    float fg = (float)((fc >> 8) & 0xFFu) / 255.0f;
    float fb = (float)(fc & 0xFFu) / 255.0f;
    int i;

    if (g_vcount + 3 > C3D_MAX_VERTS)
        return;
    if (g_batch_tex != tex_id || g_batch_mode != mode) {
        flush_batch();
        g_batch_tex = tex_id;
        g_batch_mode = mode;
    }
    for (i = 0; i < 3; ++i) {
        float iz = 1.0f / in[i]->z;
        float sx = (160.0f + in[i]->x * g_focal * iz) * C3D_SX;
        float sy = (100.0f - in[i]->y * g_focal * iz) * C3D_SY;
        float z01 = 1.0f - (C3D_NEAR * iz);
        float sh = 0.08f + 0.92f * in[i]->s;
        float f = in[i]->f;
        float r = sh * (1.0f - f) + fr * f;
        float g = sh * (1.0f - f) + fg * f;
        float bl = sh * (1.0f - f) + fb * f;
        float u = in[i]->u * inv_w;
        float v = 1.0f - (in[i]->v * inv_h);
        if (z01 < 0.0f) z01 = 0.0f;
        if (z01 > 1.0f) z01 = 1.0f;
        push_vert(sx, sy, -z01, u, v, r, g, bl, alpha);
    }
}

static void clip_and_emit(int tex_id, int mode, const c3d_vv in[3], float alpha)
{
    c3d_vv out[4];
    int n = 0, i;
    int under = mw_render_env_underwater();
    int scene = mw_render_env_scene();

    for (i = 0; i < 3; ++i) {
        const c3d_vv *a = &in[i];
        const c3d_vv *b = &in[(i + 1) % 3];
        int ina = (a->z >= C3D_NEAR);
        int inb = (b->z >= C3D_NEAR);
        if (ina && inb) {
            out[n++] = *b;
        } else if (ina && !inb) {
            float t = (C3D_NEAR - a->z) / (b->z - a->z);
            c3d_vv m = { a->x + (b->x - a->x) * t, a->y + (b->y - a->y) * t, C3D_NEAR,
                         a->u + (b->u - a->u) * t, a->v + (b->v - a->v) * t,
                         a->s + (b->s - a->s) * t, a->f + (b->f - a->f) * t };
            out[n++] = m;
        } else if (!ina && inb) {
            float t = (C3D_NEAR - a->z) / (b->z - a->z);
            c3d_vv m = { a->x + (b->x - a->x) * t, a->y + (b->y - a->y) * t, C3D_NEAR,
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

static void to_view(const mw_vertex *v, c3d_vv *out)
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

static void draw_sky(void)
{
    u32 top, hor;
    float tr, tg, tb, hr, hg, hb;
    if (g_cam.space || mw_render_env_scene() == 2)
        return;
    top = mw_pal_rgb[MW_PAL_SKY(15)];
    hor = mw_pal_rgb[MW_PAL_SKY(0)];
    tr = (float)((top >> 16) & 0xFFu) / 255.0f;
    tg = (float)((top >> 8) & 0xFFu) / 255.0f;
    tb = (float)(top & 0xFFu) / 255.0f;
    hr = (float)((hor >> 16) & 0xFFu) / 255.0f;
    hg = (float)((hor >> 8) & 0xFFu) / 255.0f;
    hb = (float)(hor & 0xFFu) / 255.0f;

    if (g_vcount + 6 > C3D_MAX_VERTS)
        return;
    if (g_batch_mode != 3) {
        flush_batch();
        g_batch_mode = 3;
        g_batch_tex = -1;
    }
    push_vert(0.0f, (float)C3D_SCR_H, -0.999f, 0, 0, hr, hg, hb, 1);
    push_vert((float)C3D_SCR_W, (float)C3D_SCR_H, -0.999f, 0, 0, hr, hg, hb, 1);
    push_vert((float)C3D_SCR_W, 0.0f, -0.999f, 0, 0, tr, tg, tb, 1);
    push_vert(0.0f, (float)C3D_SCR_H, -0.999f, 0, 0, hr, hg, hb, 1);
    push_vert((float)C3D_SCR_W, 0.0f, -0.999f, 0, 0, tr, tg, tb, 1);
    push_vert(0.0f, 0.0f, -0.999f, 0, 0, tr, tg, tb, 1);
}

static void apply_scissor(const mw_region *r)
{
    flush_batch();
    if (!r || r->fullscreen || r->maxx < r->minx || r->maxy < r->miny) {
        C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);
        return;
    }
    /* Render target superior rotado: left/top/right/bottom en espacio 240x400. */
    {
        u32 x0 = (u32)(r->minx * C3D_SX);
        u32 x1 = (u32)((r->maxx + 1) * C3D_SX);
        u32 y0 = (u32)(r->miny * C3D_SY);
        u32 y1 = (u32)((r->maxy + 1) * C3D_SY);
        if (x1 > C3D_SCR_W) x1 = C3D_SCR_W;
        if (y1 > C3D_SCR_H) y1 = C3D_SCR_H;
        C3D_SetScissor(GPU_SCISSOR_NORMAL,
                       (u32)(C3D_SCR_H - y1), x0,
                       (u32)(C3D_SCR_H - y0), x1);
    }
}

static void c3d_begin(const mw_camera *cam)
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
    g_batch_start = 0;
    g_batch_tex = -1;
    g_batch_mode = -1;

    C3D_FVUnifMtx4x4(GPU_VERTEX_SHADER, g_uloc_proj, &g_proj);
    C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);
    draw_sky();
}

static void c3d_set_region(const mw_region *r)
{
    if (g_in_frame)
        apply_scissor(r);
}

static void c3d_tri(const mw_vertex *a, const mw_vertex *b, const mw_vertex *c,
                    int texture, const mw_region *region)
{
    c3d_vv tri[3];
    int mode;
    if (!g_in_frame || !a || !b || !c)
        return;
    if (region && region->maxx < region->minx)
        return;
    if (!ensure_texture(texture))
        return;
    mode = (texture == MW_TEX_WATER) ? 2 : (mw_textures[texture].masked ? 1 : 0);
    to_view(a, &tri[0]);
    to_view(b, &tri[1]);
    to_view(c, &tri[2]);
    clip_and_emit(texture, mode, tri, (mode == 2) ? 0.72f : 1.0f);
}

static void c3d_billboard(fx x, fx y, fx z, fx w, fx h,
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
    c3d_vv t0[3], t1[3];

    if (!g_in_frame || vz < C3D_NEAR)
        return;
    if (region && region->maxx < region->minx)
        return;
    if (!ensure_texture(texture))
        return;
    tw = (float)mw_textures[texture].w;
    th = (float)mw_textures[texture].h;

    t0[0] = (c3d_vv){ vx - hw, vy - hh, vz, 0,  th, s, f };
    t0[1] = (c3d_vv){ vx + hw, vy - hh, vz, tw, th, s, f };
    t0[2] = (c3d_vv){ vx + hw, vy + hh, vz, tw, 0,  s, f };
    t1[0] = t0[0];
    t1[1] = t0[2];
    t1[2] = (c3d_vv){ vx - hw, vy + hh, vz, 0,  0,  s, f };
    clip_and_emit(texture, 1, t0, 1.0f);
    clip_and_emit(texture, 1, t1, 1.0f);
}

static void c3d_end(void)
{
    if (!g_in_frame)
        return;
    flush_batch();
    GSPGPU_FlushDataCache(g_vbo, (u32)(g_vcount * (int)sizeof(c3d_vert)));
}

static const mw_render_backend k_c3d_backend = {
    c3d_begin,
    c3d_set_region,
    c3d_tri,
    c3d_billboard,
    c3d_end
};

int mw_3ds_c3d_init(void)
{
    C3D_AttrInfo *attr;
    C3D_BufInfo *buf;
    C3D_TexEnv *env;

    if (g_c3d_ready)
        return 1;
    if (!C3D_Init(C3D_DEFAULT_CMDBUF_SIZE))
        return 0;

    g_target = C3D_RenderTargetCreate(C3D_SCR_H, C3D_SCR_W,
                                      GPU_RB_RGBA8, GPU_RB_DEPTH24_STENCIL8);
    if (!g_target) {
        C3D_Fini();
        return 0;
    }
    C3D_RenderTargetSetOutput(g_target, GFX_TOP, GFX_LEFT, C3D_DISPLAY_TRANSFER_FLAGS);

    g_dvlb = DVLB_ParseFile((u32 *)vshader_shbin, vshader_shbin_size);
    if (!g_dvlb)
        return 0;
    shaderProgramInit(&g_prog);
    shaderProgramSetVsh(&g_prog, &g_dvlb->DVLE[0]);
    C3D_BindProgram(&g_prog);
    g_uloc_proj = shaderInstanceGetUniformLocation(g_prog.vertexShader, "projection");

    attr = C3D_GetAttrInfo();
    AttrInfo_Init(attr);
    AttrInfo_AddLoader(attr, 0, GPU_FLOAT, 3);
    AttrInfo_AddLoader(attr, 1, GPU_FLOAT, 2);
    AttrInfo_AddLoader(attr, 2, GPU_FLOAT, 4);

    g_vbo = (c3d_vert *)linearAlloc(sizeof(c3d_vert) * C3D_MAX_VERTS);
    if (!g_vbo)
        return 0;

    buf = C3D_GetBufInfo();
    BufInfo_Init(buf);
    BufInfo_Add(buf, g_vbo, (int)sizeof(c3d_vert), 3, 0x210);

    env = C3D_GetTexEnv(0);
    C3D_TexEnvInit(env);
    C3D_TexEnvSrc(env, C3D_Both, GPU_TEXTURE0, GPU_PRIMARY_COLOR, 0);
    C3D_TexEnvFunc(env, C3D_Both, GPU_MODULATE);

    Mtx_OrthoTilt(&g_proj, 0.0f, (float)C3D_SCR_W, (float)C3D_SCR_H, 0.0f,
                  0.0f, 1.0f, true);
    C3D_CullFace(GPU_CULL_NONE);

    build_palettes();

    if (C3D_TexInit(&g_white_tex, 8, 8, GPU_RGBA8)) {
        memset(g_white_tex.data, 0xFF, 8 * 8 * 4);
        GSPGPU_FlushDataCache(g_white_tex.data, 8 * 8 * 4);
    }
    if (C3D_TexInit(&g_hud_tex, C3D_HUD_W, C3D_HUD_H, GPU_RGBA8)) {
        C3D_TexSetFilter(&g_hud_tex, GPU_NEAREST, GPU_NEAREST);
        g_hud_ok = 1;
    }

    memset(g_tex_ok, 0, sizeof(g_tex_ok));
    memset(g_tex_gen, 0, sizeof(g_tex_gen));
    g_c3d_ready = 1;
    return 1;
}

void mw_3ds_c3d_register(void)
{
    mw_render_set_backend(&k_c3d_backend);
    mw_render_set_caps(MW_CAP_HARDWARE);
    mw_render_set_backend_name("3DS_CITRO3D_PICA");
}

void mw_3ds_c3d_begin_frame(void)
{
    if (!g_c3d_ready)
        return;
    C3D_FrameBegin(C3D_FRAME_SYNCDRAW);
    C3D_RenderTargetClear(g_target, C3D_CLEAR_ALL, 0x000000FFu, 0);
    C3D_FrameDrawOn(g_target);
    g_in_frame = 1;
}

void mw_3ds_c3d_draw_hud(void)
{
    float u1 = (float)MW_SCREEN_W / (float)C3D_HUD_W;
    float v0 = 1.0f - ((float)MW_SCREEN_H / (float)C3D_HUD_H);
    int start;

    if (!g_in_frame || !g_hud_ok || g_vcount + 6 > C3D_MAX_VERTS)
        return;
    upload_tiled_rgba8(&g_hud_tex, mw_fb, MW_SCREEN_W, MW_SCREEN_H,
                       g_pal_hud, 0);

    C3D_SetScissor(GPU_SCISSOR_DISABLE, 0, 0, 0, 0);
    start = g_vcount;
    push_vert(0.0f, (float)C3D_SCR_H, -0.01f, 0.0f, v0,   1, 1, 1, 1);
    push_vert((float)C3D_SCR_W, (float)C3D_SCR_H, -0.01f, u1, v0, 1, 1, 1, 1);
    push_vert((float)C3D_SCR_W, 0.0f, -0.01f, u1, 1.0f, 1, 1, 1, 1);
    push_vert(0.0f, (float)C3D_SCR_H, -0.01f, 0.0f, v0,   1, 1, 1, 1);
    push_vert((float)C3D_SCR_W, 0.0f, -0.01f, u1, 1.0f, 1, 1, 1, 1);
    push_vert(0.0f, 0.0f, -0.01f, 0.0f, 1.0f, 1, 1, 1, 1);
    GSPGPU_FlushDataCache(g_vbo + start, (u32)(6 * sizeof(c3d_vert)));

    C3D_TexBind(0, &g_hud_tex);
    C3D_DepthTest(false, GPU_ALWAYS, GPU_WRITE_COLOR);
    C3D_AlphaTest(true, GPU_GREATER, 127);
    C3D_AlphaBlend(GPU_BLEND_ADD, GPU_BLEND_ADD, GPU_ONE, GPU_ZERO, GPU_ONE, GPU_ZERO);
    C3D_DrawArrays(GPU_TRIANGLES, start, 6);
}

void mw_3ds_c3d_end_frame(void)
{
    if (!g_in_frame)
        return;
    g_in_frame = 0;
    C3D_FrameEnd(0);
}

void mw_3ds_c3d_shutdown(void)
{
    int i;
    if (!g_c3d_ready)
        return;
    for (i = 0; i < MW_MAX_TEXTURES; ++i)
        if (g_tex_ok[i]) C3D_TexDelete(&g_tex[i]);
    if (g_hud_ok) C3D_TexDelete(&g_hud_tex);
    C3D_TexDelete(&g_white_tex);
    if (g_vbo) linearFree(g_vbo);
    shaderProgramFree(&g_prog);
    if (g_dvlb) DVLB_Free(g_dvlb);
    C3D_Fini();
    g_c3d_ready = 0;
}

#endif /* MW_3DS_USE_C3D */
