/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_psp_gu.c - Backend 3D hardware PSP (Graphics Engine via sceGu / sceGum).
 *
 * - Display list de 256 KB alineada a 16 bytes (cero malloc).
 * - Texturas nativas GU_PSM_T8 (8bpp) + 3 CLUTs GU_PSM_8888 (opaco,
 *   color-key idx 0 alfa 0, HUD idx 255 alfa 0).
 * - Transformacion 3D y recorte hardware (GU_TRANSFORM_3D + GU_CLIP_PLANES),
 *   niebla hardware sceGuFog, scissor para portales y overlay HUD 2D.
 */
#if defined(MW_PSP_USE_PSPSDK) && MW_PSP_USE_PSPSDK

#include "mw_psp_gu.h"
#include "mw_palette.h"
#include "mw_texture.h"
#include "mw_config.h"
#include "mw_math.h"
#include "mw_fixed.h"

#include <pspkernel.h>
#include <pspdisplay.h>
#include <pspgu.h>
#include <pspgum.h>
#include <string.h>

#define PSP_SCR_W 480
#define PSP_SCR_H 272
#define PSP_BUF_W 512

#define PSP_GU_LIST_BYTES (256u * 1024u)
static unsigned int __attribute__((aligned(16))) g_gu_list[PSP_GU_LIST_BYTES / 4u];

static u32 __attribute__((aligned(16))) g_clut[3][256];
static u8  __attribute__((aligned(16))) g_hud_tex[512 * 256];

static int g_gu_ready;
static int g_cur_tex = -1;
static int g_cur_pass = -1;
static ScePspFMatrix4 g_view;

typedef struct {
    float u, v;
    u32 col;
    float x, y, z;
} psp_v3d;

typedef struct {
    float u, v;
    u32 col;
    short x, y, z;
} psp_v2d;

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
        u32 abgr = (b << 16) | (g << 8) | r;
        g_clut[0][i] = 0xFF000000u | abgr;
        g_clut[1][i] = ((i == 0) ? 0x00000000u : 0xFF000000u) | abgr;
        g_clut[2][i] = ((i == MW_HUD_TRANSPARENT) ? 0x00000000u : 0xFF000000u) | abgr;
    }
    sceKernelDcacheWritebackRange(g_clut, sizeof(g_clut));
}

static void apply_scissor(const mw_region *r)
{
    int x0, y0, x1, y1;
    if (!r || r->fullscreen || r->maxx < r->minx || r->maxy < r->miny) {
        sceGuScissor(0, 0, PSP_SCR_W, PSP_SCR_H);
        return;
    }
    x0 = (r->minx * PSP_SCR_W) / MW_SCREEN_W;
    y0 = (r->miny * PSP_SCR_H) / MW_SCREEN_H;
    x1 = ((r->maxx + 1) * PSP_SCR_W) / MW_SCREEN_W;
    y1 = ((r->maxy + 1) * PSP_SCR_H) / MW_SCREEN_H;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > PSP_SCR_W) x1 = PSP_SCR_W;
    if (y1 > PSP_SCR_H) y1 = PSP_SCR_H;
    sceGuScissor(x0, y0, x1, y1);
}

static void set_pass(int pass)
{
    /* 0 = opaco, 1 = alfa-key billboard, 2 = agua translucida. */
    if (g_cur_pass == pass)
        return;
    if (pass == 2) {
        sceGuDisable(GU_ALPHA_TEST);
        sceGuEnable(GU_BLEND);
        sceGuBlendFunc(GU_ADD, GU_SRC_ALPHA, GU_ONE_MINUS_SRC_ALPHA, 0, 0);
        sceGuDepthMask(GU_TRUE);
    } else if (pass == 1) {
        sceGuDisable(GU_BLEND);
        sceGuEnable(GU_ALPHA_TEST);
        sceGuAlphaFunc(GU_GREATER, 0, 0xFF);
        sceGuDepthMask(GU_FALSE);
    } else {
        sceGuDisable(GU_BLEND);
        sceGuDisable(GU_ALPHA_TEST);
        sceGuDepthMask(GU_FALSE);
    }
    g_cur_pass = pass;
}

static int bind_texture(int tex_id)
{
    const mw_texture *t;
    if (tex_id < 0 || tex_id >= MW_MAX_TEXTURES)
        return 0;
    t = &mw_textures[tex_id];
    if (!t->pixels || t->w == 0 || t->h == 0)
        return 0;
    if (g_cur_tex == tex_id)
        return 1;

    sceGuClutMode(GU_PSM_8888, 0, 0xFF, 0);
    sceGuClutLoad(256 / 8, t->masked ? g_clut[1] : g_clut[0]);
    sceGuTexMode(GU_PSM_T8, 0, 0, 0);
    sceGuTexImage(0, (int)t->w, (int)t->h, (int)t->w, t->pixels);
    sceGuTexFunc(GU_TFX_MODULATE, GU_TCC_RGBA);
    sceGuTexFilter(GU_NEAREST, GU_NEAREST);
    sceGuTexWrap(t->masked ? GU_CLAMP : GU_REPEAT,
                 t->masked ? GU_CLAMP : GU_REPEAT);
    g_cur_tex = tex_id;
    return 1;
}

static void psp_begin(const mw_camera *cam)
{
    mw_vec3 r, u, f;
    float px, py, pz, focal, fovy;
    int scene = mw_render_env_scene();
    int under = mw_render_env_underwater();
    u32 bg;

    if (!g_gu_ready || !cam)
        return;

    if (cam->custom) {
        r = cam->right; u = cam->up; f = cam->fwd;
    } else {
        fx sy = fx_sin(cam->yaw), cy = fx_cos(cam->yaw);
        fx sp = fx_sin(cam->pitch), cp = fx_cos(cam->pitch);
        f.x = fx_mul(sy, cp); f.y = sp; f.z = fx_mul(cy, cp);
        r.x = cy; r.y = 0; r.z = -sy;
        u.x = -fx_mul(sp, sy); u.y = cp; u.z = -fx_mul(sp, cy);
    }
    px = fxf(cam->x); py = fxf(cam->y); pz = fxf(cam->z);
    focal = (cam->focal > 0) ? fxf(cam->focal) : (float)MW_FOCAL;

    sceGuStart(GU_DIRECT, g_gu_list);
    sceGuViewport(2048, 2048, PSP_SCR_W, PSP_SCR_H);
    sceGuScissor(0, 0, PSP_SCR_W, PSP_SCR_H);
    sceGuEnable(GU_SCISSOR_TEST);
    sceGuEnable(GU_DEPTH_TEST);
    sceGuDepthFunc(GU_GEQUAL);
    sceGuEnable(GU_CLIP_PLANES);
    sceGuEnable(GU_TEXTURE_2D);
    sceGuDisable(GU_CULL_FACE);

    bg = (cam->space || scene == 2) ? 0u : mw_pal_rgb[MW_PAL_SKY(8)];
    sceGuClearColor(0xFF000000u | (((bg & 0xFFu) << 16) | (bg & 0xFF00u) |
                                   ((bg >> 16) & 0xFFu)));
    sceGuClearDepth(0);
    sceGuClear(GU_COLOR_BUFFER_BIT | GU_DEPTH_BUFFER_BIT);

    {
        u32 fc = under ? mw_pal_rgb[MW_PAL_RAMP(MW_HUE_TEAL, 4)]
                       : mw_pal_rgb[scene == 2 ? MW_FOG_SPACE : MW_FOG_INDEX];
        u32 abgr = ((fc & 0xFFu) << 16) | (fc & 0xFF00u) | ((fc >> 16) & 0xFFu);
        sceGuEnable(GU_FOG);
        sceGuFog(under ? 0.5f : 24.0f, under ? 18.0f : 64.0f, abgr);
    }

    /* FOV vertical aproximado desde MW_SCREEN_H / (2 * focal) en grados. */
    fovy = (float)(2.0f * 57.29578f * ((float)MW_SCREEN_H * 0.5f) / focal);
    if (fovy < 25.0f) fovy = 25.0f;
    if (fovy > 110.0f) fovy = 110.0f;

    sceGumMatrixMode(GU_PROJECTION);
    sceGumLoadIdentity();
    sceGumPerspective(fovy, (float)PSP_SCR_W / (float)PSP_SCR_H, 0.5f, 1000.0f);

    g_view.x.x = fxf(r.x);  g_view.y.x = fxf(r.y);  g_view.z.x = fxf(r.z);
    g_view.w.x = -(g_view.x.x * px + g_view.y.x * py + g_view.z.x * pz);
    g_view.x.y = fxf(u.x);  g_view.y.y = fxf(u.y);  g_view.z.y = fxf(u.z);
    g_view.w.y = -(g_view.x.y * px + g_view.y.y * py + g_view.z.y * pz);
    g_view.x.z = -fxf(f.x); g_view.y.z = -fxf(f.y); g_view.z.z = -fxf(f.z);
    g_view.w.z = -(g_view.x.z * px + g_view.y.z * py + g_view.z.z * pz);
    g_view.x.w = 0.0f; g_view.y.w = 0.0f; g_view.z.w = 0.0f; g_view.w.w = 1.0f;

    sceGumMatrixMode(GU_VIEW);
    sceGumLoadMatrix(&g_view);
    sceGumMatrixMode(GU_MODEL);
    sceGumLoadIdentity();

    g_cur_tex = -1;
    g_cur_pass = -1;
    set_pass(0);
}

static void psp_set_region(const mw_region *r)
{
    if (g_gu_ready)
        apply_scissor(r);
}

static u32 shade_abgr(u8 shade, u8 alpha)
{
    float s = 0.08f + 0.92f * ((float)(shade > 15 ? 15u : shade) / 15.0f);
    u32 c = (u32)(s * 255.0f);
    if (c > 255u) c = 255u;
    return ((u32)alpha << 24) | (c << 16) | (c << 8) | c;
}

static void psp_tri(const mw_vertex *a, const mw_vertex *b, const mw_vertex *c,
                    int texture, const mw_region *region)
{
    psp_v3d *v;
    const mw_vertex *in[3] = { a, b, c };
    int is_water = (texture == MW_TEX_WATER);
    int i;
    float inv_w, inv_h;

    if (!g_gu_ready || !a || !b || !c)
        return;
    if (region && region->maxx < region->minx)
        return;
    if (!bind_texture(texture))
        return;

    apply_scissor(region);
    set_pass(is_water ? 2 : (mw_textures[texture].masked ? 1 : 0));

    inv_w = 1.0f / (float)mw_textures[texture].w;
    inv_h = 1.0f / (float)mw_textures[texture].h;

    v = (psp_v3d *)sceGuGetMemory(3 * (int)sizeof(psp_v3d));
    for (i = 0; i < 3; ++i) {
        v[i].u = fxf(in[i]->u) * inv_w;
        v[i].v = fxf(in[i]->v) * inv_h;
        v[i].col = shade_abgr(in[i]->shade, is_water ? 196u : 255u);
        v[i].x = fxf(in[i]->x);
        v[i].y = fxf(in[i]->y);
        v[i].z = fxf(in[i]->z);
    }
    sceGumDrawArray(GU_TRIANGLES,
                    GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF |
                    GU_TRANSFORM_3D,
                    3, 0, v);
}

static void psp_billboard(fx x, fx y, fx z, fx w, fx h,
                          int texture, u8 shade, u8 fog,
                          const mw_region *region)
{
    float cx = fxf(x), cy = fxf(y) + fxf(h) * 0.5f, cz = fxf(z);
    float hw = fxf(w) * 0.5f, hh = fxf(h) * 0.5f;
    float rx = g_view.x.x, ry = g_view.y.x, rz = g_view.z.x;
    float ux = g_view.x.y, uy = g_view.y.y, uz = g_view.z.y;
    u32 col = shade_abgr(shade, 255u);
    psp_v3d *v;

    (void)fog;
    if (!g_gu_ready || !bind_texture(texture))
        return;
    if (region && region->maxx < region->minx)
        return;
    apply_scissor(region);
    set_pass(1);

    v = (psp_v3d *)sceGuGetMemory(6 * (int)sizeof(psp_v3d));
    v[0] = (psp_v3d){ 0.0f, 1.0f, col, cx - rx*hw - ux*hh, cy - ry*hw - uy*hh, cz - rz*hw - uz*hh };
    v[1] = (psp_v3d){ 1.0f, 1.0f, col, cx + rx*hw - ux*hh, cy + ry*hw - uy*hh, cz + rz*hw - uz*hh };
    v[2] = (psp_v3d){ 1.0f, 0.0f, col, cx + rx*hw + ux*hh, cy + ry*hw + uy*hh, cz + rz*hw + uz*hh };
    v[3] = v[0];
    v[4] = v[2];
    v[5] = (psp_v3d){ 0.0f, 0.0f, col, cx - rx*hw + ux*hh, cy - ry*hw + uy*hh, cz - rz*hw + uz*hh };
    sceGumDrawArray(GU_TRIANGLES,
                    GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_32BITF |
                    GU_TRANSFORM_3D,
                    6, 0, v);
}

static void psp_end(void)
{
}

static const mw_render_backend k_psp_backend = {
    psp_begin,
    psp_set_region,
    psp_tri,
    psp_billboard,
    psp_end
};

int mw_psp_gu_init(void)
{
    void *fbp0 = (void *)0;
    void *fbp1 = (void *)(PSP_BUF_W * PSP_SCR_H * 4);
    void *zbp  = (void *)(PSP_BUF_W * PSP_SCR_H * 8);

    if (g_gu_ready)
        return 1;
    build_cluts();

    sceGuInit();
    sceGuStart(GU_DIRECT, g_gu_list);
    sceGuDrawBuffer(GU_PSM_8888, fbp0, PSP_BUF_W);
    sceGuDispBuffer(PSP_SCR_W, PSP_SCR_H, fbp1, PSP_BUF_W);
    sceGuDepthBuffer(zbp, PSP_BUF_W);
    sceGuOffset(2048 - (PSP_SCR_W / 2), 2048 - (PSP_SCR_H / 2));
    sceGuViewport(2048, 2048, PSP_SCR_W, PSP_SCR_H);
    sceGuDepthRange(65535, 0);
    sceGuScissor(0, 0, PSP_SCR_W, PSP_SCR_H);
    sceGuEnable(GU_SCISSOR_TEST);
    sceGuDepthFunc(GU_GEQUAL);
    sceGuEnable(GU_DEPTH_TEST);
    sceGuFinish();
    sceGuSync(GU_SYNC_FINISH, GU_SYNC_WHAT_DONE);
    sceDisplayWaitVblankStart();
    sceGuDisplay(GU_TRUE);
    g_gu_ready = 1;
    return 1;
}

void mw_psp_gu_register(void)
{
    mw_render_set_backend(&k_psp_backend);
    mw_render_set_caps(MW_CAP_HARDWARE);
    mw_render_set_backend_name("PSP_GE_GU_3D");
}

void mw_psp_gu_draw_hud(void)
{
    psp_v2d *v;
    int y;
    if (!g_gu_ready)
        return;

    for (y = 0; y < MW_SCREEN_H; ++y)
        memcpy(g_hud_tex + y * 512, mw_fb + y * MW_SCREEN_W, MW_SCREEN_W);
    sceKernelDcacheWritebackRange(g_hud_tex, sizeof(g_hud_tex));

    sceGuScissor(0, 0, PSP_SCR_W, PSP_SCR_H);
    sceGuDisable(GU_FOG);
    sceGuDisable(GU_DEPTH_TEST);
    sceGuDisable(GU_BLEND);
    sceGuEnable(GU_ALPHA_TEST);
    sceGuAlphaFunc(GU_GREATER, 0, 0xFF);
    sceGuClutMode(GU_PSM_8888, 0, 0xFF, 0);
    sceGuClutLoad(256 / 8, g_clut[2]);
    sceGuTexMode(GU_PSM_T8, 0, 0, 0);
    sceGuTexImage(0, 512, 256, 512, g_hud_tex);
    sceGuTexFunc(GU_TFX_REPLACE, GU_TCC_RGBA);
    sceGuTexFilter(GU_NEAREST, GU_NEAREST);
    sceGuTexWrap(GU_CLAMP, GU_CLAMP);

    v = (psp_v2d *)sceGuGetMemory(2 * (int)sizeof(psp_v2d));
    v[0] = (psp_v2d){ 0.0f, 0.0f, 0xFFFFFFFFu, 0, 0, 0 };
    v[1] = (psp_v2d){ (float)MW_SCREEN_W, (float)MW_SCREEN_H, 0xFFFFFFFFu,
                      PSP_SCR_W, PSP_SCR_H, 0 };
    sceGuDrawArray(GU_SPRITES,
                   GU_TEXTURE_32BITF | GU_COLOR_8888 | GU_VERTEX_16BIT |
                   GU_TRANSFORM_2D,
                   2, 0, v);
}

void mw_psp_gu_present(void)
{
    if (!g_gu_ready)
        return;
    sceGuFinish();
    sceGuSync(GU_SYNC_FINISH, GU_SYNC_WHAT_DONE);
    sceDisplayWaitVblankStart();
    sceGuSwapBuffers();
}

#endif /* MW_PSP_USE_PSPSDK */
