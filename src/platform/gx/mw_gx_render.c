/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_gx_render.c - Backend 3D hardware compartido GameCube / Wii (libogc GX).
 *
 * - FIFO GX alineado a 32 bytes (256 KB, cero malloc).
 * - Texturas nativas GX_TF_CI8 (bloques 8x4) + 3 TLUTs GX_TL_RGB5A3
 *   (opaco, color-key idx 0 y HUD idx 255 transparente).
 * - Proyeccion perspectiva hardware, fog lineal GX_FOG_PERSP_LIN,
 *   recorte scissor para portales y overlay HUD ortogonal.
 */
#if (defined(MW_GC_USE_LIBOGC) && MW_GC_USE_LIBOGC) || \
    (defined(MW_WII_USE_LIBOGC) && MW_WII_USE_LIBOGC)

#include "mw_gx_render.h"
#include "mw_palette.h"
#include "mw_texture.h"
#include "mw_config.h"
#include "mw_math.h"
#include "mw_fixed.h"

#include <ogc/cache.h>
#include <string.h>

#define GX_FIFO_SIZE (256 * 1024)
static u8 g_fifo[GX_FIFO_SIZE] __attribute__((aligned(32)));

static GXRModeObj *g_rmode;
static int g_gx_ready;

/* TLUTs RGB5A3 (16-bit big-endian, 256 entradas). */
static u16 g_tlut_data[3][256] __attribute__((aligned(32)));
static GXTlutObj g_tlut_obj[3];

/* Pool estatico para texturas CI8 tiled 8x4 (hasta 64x64 = 4 KB c/u). */
#define GX_MAX_TEX_BYTES (64 * 64)
static u8 g_tex_mem[MW_MAX_TEXTURES][GX_MAX_TEX_BYTES] __attribute__((aligned(32)));
static GXTexObj g_tex_obj[MW_MAX_TEXTURES];
static u32 g_tex_gen[MW_MAX_TEXTURES];
static int g_tex_w[MW_MAX_TEXTURES];
static int g_tex_h[MW_MAX_TEXTURES];
static int g_cur_tex = -1;
static int g_cur_pass = -1;

/* HUD 320x200 en CI8 tiled 8x4 (320 % 8 == 0, 200 % 4 == 0). */
static u8 g_hud_mem[MW_SCREEN_W * MW_SCREEN_H] __attribute__((aligned(32)));
static GXTexObj g_hud_obj;

static mw_camera g_cam;
static Mtx g_view;
static Mtx44 g_proj;
static float g_focal;

static float fxf(fx v)
{
    return (float)v * (1.0f / 65536.0f);
}

static u16 pack_rgb5a3(u32 rgb, int transparent)
{
    if (transparent)
        return 0x0000u; /* bit 15 = 0, alfa 3-bit = 0 */
    {
        u16 r = (u16)(((rgb >> 16) & 0xFFu) >> 3);
        u16 g = (u16)(((rgb >> 8) & 0xFFu) >> 3);
        u16 b = (u16)((rgb & 0xFFu) >> 3);
        return (u16)(0x8000u | (r << 10) | (g << 5) | b);
    }
}

static void build_tluts(void)
{
    int i;
    for (i = 0; i < 256; ++i) {
        u32 c = mw_pal_rgb[i];
        g_tlut_data[0][i] = pack_rgb5a3(c, 0);
        g_tlut_data[1][i] = pack_rgb5a3(c, i == 0);
        g_tlut_data[2][i] = pack_rgb5a3(c, i == MW_HUD_TRANSPARENT);
    }
    DCFlushRange(g_tlut_data, sizeof(g_tlut_data));
    for (i = 0; i < 3; ++i)
        GX_InitTlutObj(&g_tlut_obj[i], g_tlut_data[i], GX_TL_RGB5A3, 256);
}

/* Convierte textura lineal 8bpp a formato GX_TF_CI8 (bloques 8x4). */
static void tile_ci8(const u8 *src, int sw, int sh, u8 *dst, int dw, int dh)
{
    int by, bx, ty, tx;
    u8 *p = dst;
    for (by = 0; by < dh; by += 4) {
        for (bx = 0; bx < dw; bx += 8) {
            for (ty = 0; ty < 4; ++ty) {
                int y = by + ty;
                for (tx = 0; tx < 8; ++tx) {
                    int x = bx + tx;
                    *p++ = (y < sh && x < sw) ? src[y * sw + x] : 0u;
                }
            }
        }
    }
}

static int ensure_texture(int idx)
{
    const mw_texture *t;
    int w, h;

    if (idx < 0 || idx >= MW_MAX_TEXTURES)
        return 0;
    t = &mw_textures[idx];
    if (!t->pixels || t->w == 0 || t->h == 0)
        return 0;
    if (g_tex_gen[idx] == t->generation && g_tex_w[idx] > 0)
        return 1;

    w = (int)t->w;
    h = (int)t->h;
    if (w > 64) w = 64;
    if (h > 64) h = 64;
    w = (w + 7) & ~7;
    h = (h + 3) & ~3;
    if (w * h > GX_MAX_TEX_BYTES)
        return 0;

    tile_ci8(t->pixels, (int)t->w, (int)t->h, g_tex_mem[idx], w, h);
    DCFlushRange(g_tex_mem[idx], (u32)(w * h));
    GX_InitTexObjCI(&g_tex_obj[idx], g_tex_mem[idx], (u16)w, (u16)h,
                    GX_TF_CI8, t->masked ? GX_CLAMP : GX_REPEAT,
                    t->masked ? GX_CLAMP : GX_REPEAT, GX_FALSE,
                    t->masked ? GX_TLUT1 : GX_TLUT0);
    GX_InitTexObjLOD(&g_tex_obj[idx], GX_NEAR, GX_NEAR, 0.0f, 0.0f, 0.0f,
                     GX_FALSE, GX_FALSE, GX_ANISO_1);
    g_tex_w[idx] = w;
    g_tex_h[idx] = h;
    g_tex_gen[idx] = t->generation;
    return 1;
}

static void apply_scissor(const mw_region *r)
{
    u32 x, y, w, h;
    if (!r || r->fullscreen || r->maxx < r->minx || r->maxy < r->miny) {
        GX_SetScissor(0, 0, g_rmode->fbWidth, g_rmode->efbHeight);
        return;
    }
    x = (u32)((r->minx * (int)g_rmode->fbWidth) / MW_SCREEN_W);
    y = (u32)((r->miny * (int)g_rmode->efbHeight) / MW_SCREEN_H);
    w = (u32)(((r->maxx - r->minx + 1) * (int)g_rmode->fbWidth) / MW_SCREEN_W);
    h = (u32)(((r->maxy - r->miny + 1) * (int)g_rmode->efbHeight) / MW_SCREEN_H);
    if (x >= g_rmode->fbWidth) x = g_rmode->fbWidth - 1;
    if (y >= g_rmode->efbHeight) y = g_rmode->efbHeight - 1;
    if (x + w > g_rmode->fbWidth) w = g_rmode->fbWidth - x;
    if (y + h > g_rmode->efbHeight) h = g_rmode->efbHeight - y;
    GX_SetScissor(x, y, w, h);
}

static void set_3d_state(int pass)
{
    /* pass: 0 = opaco, 1 = alfa-key billboard, 2 = agua translucida. */
    if (g_cur_pass == pass)
        return;
    GX_SetNumChans(1);
    GX_SetNumTexGens(1);
    GX_SetNumTevStages(1);
    GX_SetTevOrder(GX_TEVSTAGE0, GX_TEXCOORD0, GX_TEXMAP0, GX_COLOR0A0);
    GX_SetTevOp(GX_TEVSTAGE0, GX_MODULATE);
    GX_SetTexCoordGen(GX_TEXCOORD0, GX_TG_MTX2x4, GX_TG_TEX0, GX_IDENTITY);
    if (pass == 2) {
        GX_SetBlendMode(GX_BM_BLEND, GX_BL_SRCALPHA, GX_BL_INVSRCALPHA, GX_LO_CLEAR);
        GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_FALSE);
        GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
    } else if (pass == 1) {
        GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
        GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
        GX_SetAlphaCompare(GX_GREATER, 0, GX_AOP_AND, GX_ALWAYS, 0);
    } else {
        GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
        GX_SetZMode(GX_TRUE, GX_LEQUAL, GX_TRUE);
        GX_SetAlphaCompare(GX_ALWAYS, 0, GX_AOP_AND, GX_ALWAYS, 0);
    }
    g_cur_pass = pass;
}

static void gx_begin(const mw_camera *cam)
{
    mw_vec3 r, u, f;
    float px, py, pz, halfw, halfh;
    int scene = mw_render_env_scene();
    int under = mw_render_env_underwater();
    GXColor fogc;

    if (!g_gx_ready || !cam)
        return;
    g_cam = *cam;
    if (g_cam.custom) {
        r = g_cam.right; u = g_cam.up; f = g_cam.fwd;
    } else {
        fx sy = fx_sin(g_cam.yaw), cy = fx_cos(g_cam.yaw);
        fx sp = fx_sin(g_cam.pitch), cp = fx_cos(g_cam.pitch);
        f.x = fx_mul(sy, cp); f.y = sp; f.z = fx_mul(cy, cp);
        r.x = cy; r.y = 0; r.z = -sy;
        u.x = -fx_mul(sp, sy); u.y = cp; u.z = -fx_mul(sp, cy);
    }
    px = fxf(g_cam.x); py = fxf(g_cam.y); pz = fxf(g_cam.z);
    g_focal = (g_cam.focal > 0) ? fxf(g_cam.focal) : (float)MW_FOCAL;

    {
        u32 bg = (g_cam.space || scene == 2) ? 0u : mw_pal_rgb[MW_PAL_SKY(8)];
        GXColor cc = { (u8)((bg >> 16) & 0xFFu), (u8)((bg >> 8) & 0xFFu),
                       (u8)(bg & 0xFFu), 255 };
        GX_SetCopyClear(cc, GX_MAX_Z24);
    }

    GX_SetViewport(0.0f, 0.0f, (f32)g_rmode->fbWidth, (f32)g_rmode->efbHeight,
                   0.0f, 1.0f);
    GX_SetScissor(0, 0, g_rmode->fbWidth, g_rmode->efbHeight);
    GX_SetCullMode(GX_CULL_NONE);

    halfw = 0.5f * ((float)MW_SCREEN_W * 0.5f) / g_focal;
    halfh = 0.5f * ((float)MW_SCREEN_H * 0.5f) / g_focal;
    guFrustum(g_proj, halfh, -halfh, -halfw, halfw, 0.5f, 1000.0f);
    GX_LoadProjectionMtx(g_proj, GX_PERSPECTIVE);

    g_view[0][0] = fxf(r.x);  g_view[0][1] = fxf(r.y);  g_view[0][2] = fxf(r.z);
    g_view[0][3] = -(g_view[0][0] * px + g_view[0][1] * py + g_view[0][2] * pz);
    g_view[1][0] = fxf(u.x);  g_view[1][1] = fxf(u.y);  g_view[1][2] = fxf(u.z);
    g_view[1][3] = -(g_view[1][0] * px + g_view[1][1] * py + g_view[1][2] * pz);
    g_view[2][0] = -fxf(f.x); g_view[2][1] = -fxf(f.y); g_view[2][2] = -fxf(f.z);
    g_view[2][3] = -(g_view[2][0] * px + g_view[2][1] * py + g_view[2][2] * pz);
    GX_LoadPosMtxImm(g_view, GX_PNMTX0);
    GX_SetCurrentMtx(GX_PNMTX0);

    {
        u32 fc = under ? mw_pal_rgb[MW_PAL_RAMP(MW_HUE_TEAL, 4)]
                       : mw_pal_rgb[scene == 2 ? MW_FOG_SPACE : MW_FOG_INDEX];
        fogc.r = (u8)((fc >> 16) & 0xFFu);
        fogc.g = (u8)((fc >> 8) & 0xFFu);
        fogc.b = (u8)(fc & 0xFFu);
        fogc.a = 255;
        GX_SetFog(GX_FOG_PERSP_LIN, under ? 0.5f : 24.0f,
                  under ? 18.0f : 64.0f, 0.5f, 1000.0f, fogc);
    }

    GX_ClearVtxDesc();
    GX_SetVtxDesc(GX_VA_POS, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_CLR0, GX_DIRECT);
    GX_SetVtxDesc(GX_VA_TEX0, GX_DIRECT);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_POS, GX_POS_XYZ, GX_F32, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_CLR0, GX_CLR_RGBA, GX_RGBA8, 0);
    GX_SetVtxAttrFmt(GX_VTXFMT0, GX_VA_TEX0, GX_TEX_ST, GX_F32, 0);

    GX_LoadTlut(&g_tlut_obj[0], GX_TLUT0);
    GX_LoadTlut(&g_tlut_obj[1], GX_TLUT1);
    GX_LoadTlut(&g_tlut_obj[2], GX_TLUT2);
    g_cur_tex = -1;
    g_cur_pass = -1;
    set_3d_state(0);
}

static void gx_set_region(const mw_region *r)
{
    if (g_gx_ready)
        apply_scissor(r);
}

static void gx_tri(const mw_vertex *a, const mw_vertex *b, const mw_vertex *c,
                   int texture, const mw_region *region)
{
    const mw_vertex *v[3] = { a, b, c };
    int is_water = (texture == MW_TEX_WATER);
    int pass, i;
    float inv_w, inv_h;

    if (!g_gx_ready || !a || !b || !c)
        return;
    if (region && region->maxx < region->minx)
        return;
    if (!ensure_texture(texture))
        return;

    apply_scissor(region);
    pass = is_water ? 2 : (mw_textures[texture].masked ? 1 : 0);
    set_3d_state(pass);
    if (g_cur_tex != texture) {
        GX_LoadTexObj(&g_tex_obj[texture], GX_TEXMAP0);
        g_cur_tex = texture;
    }

    inv_w = 1.0f / (float)g_tex_w[texture];
    inv_h = 1.0f / (float)g_tex_h[texture];
    GX_Begin(GX_TRIANGLES, GX_VTXFMT0, 3);
    for (i = 0; i < 3; ++i) {
        float s = 0.08f + 0.92f * ((float)(v[i]->shade > 15 ? 15u : v[i]->shade) / 15.0f);
        u8 sc = (u8)(s * 255.0f);
        GX_Position3f32(fxf(v[i]->x), fxf(v[i]->y), fxf(v[i]->z));
        GX_Color4u8(sc, sc, sc, is_water ? 196 : 255);
        GX_TexCoord2f32(fxf(v[i]->u) * inv_w, fxf(v[i]->v) * inv_h);
    }
    GX_End();
}

static void gx_billboard(fx x, fx y, fx z, fx w, fx h,
                         int texture, u8 shade, u8 fog,
                         const mw_region *region)
{
    float cx = fxf(x), cy = fxf(y) + fxf(h) * 0.5f, cz = fxf(z);
    float hw = fxf(w) * 0.5f, hh = fxf(h) * 0.5f;
    float rx = g_view[0][0], ry = g_view[0][1], rz = g_view[0][2];
    float ux = g_view[1][0], uy = g_view[1][1], uz = g_view[1][2];
    u8 sc = (u8)((0.08f + 0.92f * ((float)(shade > 15 ? 15u : shade) / 15.0f)) * 255.0f);

    (void)fog;
    if (!g_gx_ready || !ensure_texture(texture))
        return;
    if (region && region->maxx < region->minx)
        return;
    apply_scissor(region);
    set_3d_state(1);
    if (g_cur_tex != texture) {
        GX_LoadTexObj(&g_tex_obj[texture], GX_TEXMAP0);
        g_cur_tex = texture;
    }

    GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
    GX_Position3f32(cx - rx * hw - ux * hh, cy - ry * hw - uy * hh, cz - rz * hw - uz * hh);
    GX_Color4u8(sc, sc, sc, 255);
    GX_TexCoord2f32(0.0f, 1.0f);
    GX_Position3f32(cx + rx * hw - ux * hh, cy + ry * hw - uy * hh, cz + rz * hw - uz * hh);
    GX_Color4u8(sc, sc, sc, 255);
    GX_TexCoord2f32(1.0f, 1.0f);
    GX_Position3f32(cx + rx * hw + ux * hh, cy + ry * hw + uy * hh, cz + rz * hw + uz * hh);
    GX_Color4u8(sc, sc, sc, 255);
    GX_TexCoord2f32(1.0f, 0.0f);
    GX_Position3f32(cx - rx * hw + ux * hh, cy - ry * hw + uy * hh, cz - rz * hw + uz * hh);
    GX_Color4u8(sc, sc, sc, 255);
    GX_TexCoord2f32(0.0f, 0.0f);
    GX_End();
}

static void gx_end(void)
{
}

static const mw_render_backend k_gx_backend = {
    gx_begin,
    gx_set_region,
    gx_tri,
    gx_billboard,
    gx_end
};

int mw_gx_init(GXRModeObj *rmode)
{
    f32 yscale;
    u32 xfb_h;
    if (g_gx_ready)
        return 1;
    g_rmode = rmode;
    memset(g_fifo, 0, sizeof(g_fifo));
    GX_Init(g_fifo, GX_FIFO_SIZE);
    GX_SetViewport(0, 0, (f32)rmode->fbWidth, (f32)rmode->efbHeight, 0, 1);
    yscale = GX_GetYScaleFactor(rmode->efbHeight, rmode->xfbHeight);
    xfb_h = GX_SetDispCopyYScale(yscale);
    GX_SetScissor(0, 0, rmode->fbWidth, rmode->efbHeight);
    GX_SetDispCopySrc(0, 0, rmode->fbWidth, rmode->efbHeight);
    GX_SetDispCopyDst(rmode->fbWidth, (u16)xfb_h);
    GX_SetCopyFilter(rmode->aa, rmode->sample_pattern, GX_TRUE, rmode->vfilter);
    GX_SetFieldMode(rmode->field_rendering,
                    (rmode->viHeight == 2 * rmode->xfbHeight) ? GX_ENABLE : GX_DISABLE);
    GX_SetPixelFmt(GX_PF_RGB8_Z24, GX_ZC_LINEAR);
    GX_SetColorUpdate(GX_TRUE);
    GX_SetAlphaUpdate(GX_FALSE);

    build_tluts();
    memset(g_tex_gen, 0, sizeof(g_tex_gen));
    memset(g_tex_w, 0, sizeof(g_tex_w));
    g_gx_ready = 1;
    return 1;
}

void mw_gx_register(const char *name)
{
    mw_render_set_backend(&k_gx_backend);
    mw_render_set_caps(MW_CAP_HARDWARE);
    mw_render_set_backend_name(name ? name : "GX_3D");
}

void mw_gx_draw_hud(void)
{
    Mtx44 ortho;
    Mtx id;
    if (!g_gx_ready)
        return;

    tile_ci8(mw_fb, MW_SCREEN_W, MW_SCREEN_H, g_hud_mem, MW_SCREEN_W, MW_SCREEN_H);
    DCFlushRange(g_hud_mem, sizeof(g_hud_mem));
    GX_InitTexObjCI(&g_hud_obj, g_hud_mem, MW_SCREEN_W, MW_SCREEN_H,
                    GX_TF_CI8, GX_CLAMP, GX_CLAMP, GX_FALSE, GX_TLUT2);
    GX_InitTexObjLOD(&g_hud_obj, GX_NEAR, GX_NEAR, 0.0f, 0.0f, 0.0f,
                     GX_FALSE, GX_FALSE, GX_ANISO_1);

    guOrtho(ortho, 0.0f, (f32)MW_SCREEN_H, 0.0f, (f32)MW_SCREEN_W, 0.0f, 1.0f);
    GX_LoadProjectionMtx(ortho, GX_ORTHOGRAPHIC);
    guMtxIdentity(id);
    GX_LoadPosMtxImm(id, GX_PNMTX0);
    GX_SetScissor(0, 0, g_rmode->fbWidth, g_rmode->efbHeight);
    GX_SetFog(GX_FOG_NONE, 0, 0, 0, 0, (GXColor){ 0, 0, 0, 0 });
    GX_SetZMode(GX_FALSE, GX_ALWAYS, GX_FALSE);
    GX_SetBlendMode(GX_BM_NONE, GX_BL_ONE, GX_BL_ZERO, GX_LO_CLEAR);
    GX_SetAlphaCompare(GX_GREATER, 0, GX_AOP_AND, GX_ALWAYS, 0);
    GX_SetTevOp(GX_TEVSTAGE0, GX_REPLACE);
    GX_LoadTexObj(&g_hud_obj, GX_TEXMAP0);

    GX_Begin(GX_QUADS, GX_VTXFMT0, 4);
    GX_Position3f32(0.0f, 0.0f, 0.0f); GX_Color4u8(255, 255, 255, 255); GX_TexCoord2f32(0.0f, 0.0f);
    GX_Position3f32((f32)MW_SCREEN_W, 0.0f, 0.0f); GX_Color4u8(255, 255, 255, 255); GX_TexCoord2f32(1.0f, 0.0f);
    GX_Position3f32((f32)MW_SCREEN_W, (f32)MW_SCREEN_H, 0.0f); GX_Color4u8(255, 255, 255, 255); GX_TexCoord2f32(1.0f, 1.0f);
    GX_Position3f32(0.0f, (f32)MW_SCREEN_H, 0.0f); GX_Color4u8(255, 255, 255, 255); GX_TexCoord2f32(0.0f, 1.0f);
    GX_End();
    g_cur_tex = -1;
    g_cur_pass = -1;
}

void mw_gx_present(void *xfb)
{
    if (!g_gx_ready || !xfb)
        return;
    GX_DrawDone();
    GX_CopyDisp(xfb, GX_TRUE);
    VIDEO_SetNextFramebuffer(xfb);
    VIDEO_Flush();
    VIDEO_WaitVSync();
}

#endif /* libogc */
