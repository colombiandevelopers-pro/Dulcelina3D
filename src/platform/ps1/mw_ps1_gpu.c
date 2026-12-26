/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_ps1_gpu.c - Backend mw_render_backend para PS1 GPU usando Ordering Table.
 *
 * Emite POLY_GT3 (textura indexada + sombreado Gouraud por vertice) cuando
 * hay pagina/CLUT subidas a VRAM, POLY_G3 en modo sin textura, y proyecta
 * con GTE (cop2 rtps) para vertices dentro de rango int16 (fallback software
 * para geometria lejana o muy cercana).
 */
#include "mw_ps1_gpu.h"
#include "mw_palette.h"
#include "mw_texture.h"
#include "mw_config.h"

#include <string.h>

#if defined(PSN00BSDK)
#  include <psxgpu.h>
#  include <psxgte.h>
#  include <inline_c.h>
#endif

static mw_ps1_ot *g_ot;
static mw_camera g_cam;
static mw_vec3 g_cam_r, g_cam_u, g_cam_f;
static s64 g_cam_focal = MW_FOCAL;
static int g_gte_ready;
static int g_vram_tex_ready;
static u16 g_tpage;
static u16 g_tpages[MW_MAX_TEXTURES];
static u8  g_tex_loaded[MW_MAX_TEXTURES];
static u16 g_clut;

void mw_ps1_gpu_init_gte(void)
{
#if defined(PSN00BSDK)
    MATRIX id;
    VECTOR tr;

    InitGeom();
    memset(&id, 0, sizeof(id));
    id.m[0][0] = 4096;
    id.m[1][1] = 4096;
    id.m[2][2] = 4096;
    tr.vx = 0; tr.vy = 0; tr.vz = 0;
    gte_SetRotMatrix(&id);
    gte_SetTransMatrix(&tr);
    gte_SetGeomOffset(MW_SCREEN_W / 2, MW_SCREEN_H / 2);
    gte_SetGeomScreen((long)(g_cam_focal > 0 ? g_cam_focal : MW_FOCAL));
    g_gte_ready = 1;
#endif
}

static void ps1_cache_basis(const mw_camera *cam)
{
    if (cam->custom) {
        g_cam_r = cam->right;
        g_cam_u = cam->up;
        g_cam_f = cam->fwd;
    } else {
        fx sy = fx_sin(cam->yaw), cy = fx_cos(cam->yaw);
        fx sp = fx_sin(cam->pitch), cp = fx_cos(cam->pitch);
        g_cam_f.x = fx_mul(sy, cp);
        g_cam_f.y = sp;
        g_cam_f.z = fx_mul(cy, cp);
        g_cam_r.x = cy; g_cam_r.y = 0; g_cam_r.z = -sy;
        g_cam_u.x = -fx_mul(sp, sy);
        g_cam_u.y = cp;
        g_cam_u.z = -fx_mul(sp, cy);
    }
    /* cam->focal viene en 16.16 (FX(MW_FOCAL)); convertir a pixeles enteros. */
    g_cam_focal = (cam->focal > 0) ? (s64)(cam->focal >> 16) : (s64)MW_FOCAL;
    if (g_cam_focal < 16)
        g_cam_focal = MW_FOCAL;
#if defined(PSN00BSDK)
    if (g_gte_ready)
        gte_SetGeomScreen((long)g_cam_focal);
#endif
}

static u32 ps1_color_from_shade(int texture, int shade, int fog)
{
    u32 base;
    int r, g, bl;
    u8 idx;

    if (shade < 0) shade = 0;
    if (shade > 15) shade = 15;
    if (fog < 0) fog = 0;
    if (fog > 15) fog = 15;

    idx = (u8)((texture >= 0 ? (texture & 7) * 16 : 16) + shade);
    base = mw_pal_rgb[idx];
    r = (int)((base >> 16) & 0xFFu);
    g = (int)((base >> 8) & 0xFFu);
    bl = (int)(base & 0xFFu);

    if (fog > 0) {
        /* Division por 15 mediante constante magica (n * 34953) >> 19. */
        u32 fb = mw_pal_rgb[MW_FOG_INDEX];
        int fr = (int)((fb >> 16) & 0xFFu);
        int fg = (int)((fb >> 8) & 0xFFu);
        int fbl = (int)(fb & 0xFFu);
        int inv = 15 - fog;
        r = ((r * inv + fr * fog) * 34953) >> 19;
        g = ((g * inv + fg * fog) * 34953) >> 19;
        bl = ((bl * inv + fbl * fog) * 34953) >> 19;
    }

    return ((u32)r) | ((u32)g << 8) | ((u32)bl << 16);
}

/* Modulacion neutra para POLY_GT3: en PS1 GPU, 128 = brillo 1.0x. */
static void ps1_tex_mod_rgb(int shade, int fog, u8 *or_, u8 *og, u8 *ob)
{
    int lum, r, g, b;

    if (shade < 0) shade = 0;
    if (shade > 15) shade = 15;
    if (fog < 0) fog = 0;
    if (fog > 15) fog = 15;

    lum = 10 + ((shade * 118 * 34953) >> 19);
    r = lum; g = lum; b = lum;
    if (fog > 0) {
        u32 fb = mw_pal_rgb[MW_FOG_INDEX];
        int fr = (int)(((fb >> 16) & 0xFFu) >> 1);
        int fg = (int)(((fb >> 8) & 0xFFu) >> 1);
        int fbl = (int)((fb & 0xFFu) >> 1);
        int inv = 15 - fog;
        r = ((r * inv + fr * fog) * 34953) >> 19;
        g = ((g * inv + fg * fog) * 34953) >> 19;
        b = ((b * inv + fbl * fog) * 34953) >> 19;
    }
    *or_ = (u8)r;
    *og  = (u8)g;
    *ob  = (u8)b;
}

static void ps1_gpu_begin(const mw_camera *cam)
{
    if (cam) {
        g_cam = *cam;
        ps1_cache_basis(&g_cam);
    }
    if (g_ot)
        mw_ps1_ot_begin(g_ot);
}

static void ps1_gpu_set_region(const mw_region *r)
{
    (void)r;
}

static int ps1_project(const mw_vertex *v, int *ox, int *oy, u32 *oz)
{
    mw_vec3 d = mw_vec3_make(v->x - g_cam.x, v->y - g_cam.y, v->z - g_cam.z);
    fx px = mw_vec3_dot(d, g_cam_r);
    fx py = mw_vec3_dot(d, g_cam_u);
    fx pz = mw_vec3_dot(d, g_cam_f);
    s64 sx, sy;

    if (pz <= FX(0.25))
        return 0;

#if defined(PSN00BSDK)
    /* Ruta rapida GTE: escala >> 8 (1.0 unidad = 256 > H/2) cuando cabe en int16. */
    if (g_gte_ready && pz >= FX(0.5) && pz < FX(127) &&
        px > -FX(127) && px < FX(127) && py > -FX(127) && py < FX(127)) {
        SVECTOR sv;
        u32 sxy;
        int sz = 0;

        sv.vx = (short)(px >> 8);
        sv.vy = (short)(-py >> 8);
        sv.vz = (short)(pz >> 8);
        sv.pad = 0;
        gte_ldv0(&sv);
        gte_rtps();
        gte_stsxy2(&sxy);
        gte_stsz(&sz);
        if (sz <= 0)
            return 0;
        sx = (short)(sxy & 0xFFFFu);
        sy = (short)(sxy >> 16);
    } else
#endif
    {
        sx = (MW_SCREEN_W / 2) + ((s64)px * g_cam_focal) / (s64)pz;
        sy = (MW_SCREEN_H / 2) - ((s64)py * g_cam_focal) / (s64)pz;
    }
    if (sx < -512 || sx > 512 || sy < -512 || sy > 512)
        return 0;

    *ox = (int)sx;
    *oy = (int)sy;
    *oz = (u32)(pz >> 14);
    if (*oz >= MW_PS1_OT_LEN)
        *oz = MW_PS1_OT_LEN - 1u;
    return 1;
}

static void ps1_gpu_tri(const mw_vertex *a, const mw_vertex *b,
                        const mw_vertex *c, int texture,
                        const mw_region *region)
{
    int x0, y0, x1, y1, x2, y2;
    u32 z0, z1, z2, zavg;
#if defined(PSN00BSDK)
    POLY_G3 *gpoly;
    POLY_GT3 *gtpoly;
    int has_tex;
#else
    u32 c0, c1, c2;
#endif

    (void)region;
    if (!g_ot || !a || !b || !c)
        return;
    if (!ps1_project(a, &x0, &y0, &z0) ||
        !ps1_project(b, &x1, &y1, &z1) ||
        !ps1_project(c, &x2, &y2, &z2))
        return;

    /* Promedio rapido /3 sin division: (s * 21845) >> 16. */
    zavg = ((z0 + z1 + z2) * 21845u) >> 16;
    if (zavg >= MW_PS1_OT_LEN)
        zavg = MW_PS1_OT_LEN - 1u;

#if defined(PSN00BSDK)
    has_tex = (texture >= 0 && texture < MW_MAX_TEXTURES && g_tex_loaded[texture]);
    if (has_tex || g_vram_tex_ready) {
        u16 tp = has_tex ? g_tpages[texture] : g_tpage;
        u8 r0, g0, b0, r1, g1, b1, r2, g2, b2;
        gtpoly = (POLY_GT3 *)mw_ps1_ot_alloc(g_ot, (u32)sizeof(POLY_GT3), zavg);
        if (!gtpoly)
            return;
        ps1_tex_mod_rgb(a->shade, a->fog, &r0, &g0, &b0);
        ps1_tex_mod_rgb(b->shade, b->fog, &r1, &g1, &b1);
        ps1_tex_mod_rgb(c->shade, c->fog, &r2, &g2, &b2);
        setPolyGT3(gtpoly);
        setShadeTex(gtpoly, 0);
        setRGB0(gtpoly, r0, g0, b0);
        setRGB1(gtpoly, r1, g1, b1);
        setRGB2(gtpoly, r2, g2, b2);
        setXY3(gtpoly, (short)x0, (short)y0, (short)x1, (short)y1,
               (short)x2, (short)y2);
        setUV3(gtpoly,
               (u8)((a->u >> 16) & 0xFF), (u8)((a->v >> 16) & 0xFF),
               (u8)((b->u >> 16) & 0xFF), (u8)((b->v >> 16) & 0xFF),
               (u8)((c->u >> 16) & 0xFF), (u8)((c->v >> 16) & 0xFF));
        gtpoly->tpage = tp;
        gtpoly->clut = g_clut;
        return;
    }

    {
        u32 col0 = ps1_color_from_shade(texture, a->shade, a->fog);
        u32 col1 = ps1_color_from_shade(texture, b->shade, b->fog);
        u32 col2 = ps1_color_from_shade(texture, c->shade, c->fog);
        gpoly = (POLY_G3 *)mw_ps1_ot_alloc(g_ot, (u32)sizeof(POLY_G3), zavg);
        if (!gpoly)
            return;
        setPolyG3(gpoly);
        setRGB0(gpoly, (u8)(col0 & 0xFFu), (u8)((col0 >> 8) & 0xFFu),
                (u8)((col0 >> 16) & 0xFFu));
        setRGB1(gpoly, (u8)(col1 & 0xFFu), (u8)((col1 >> 8) & 0xFFu),
                (u8)((col1 >> 16) & 0xFFu));
        setRGB2(gpoly, (u8)(col2 & 0xFFu), (u8)((col2 >> 8) & 0xFFu),
                (u8)((col2 >> 16) & 0xFFu));
        setXY3(gpoly, (short)x0, (short)y0, (short)x1, (short)y1,
               (short)x2, (short)y2);
    }
#else
    c0 = ps1_color_from_shade(texture, a->shade, a->fog);
    c1 = ps1_color_from_shade(texture, b->shade, b->fog);
    c2 = ps1_color_from_shade(texture, c->shade, c->fog);
    {
        u8 tr, tg, tb;
        ps1_tex_mod_rgb(a->shade, a->fog, &tr, &tg, &tb);
        (void)tr; (void)tg; (void)tb;
    }
    (void)zavg; (void)c0; (void)c1; (void)c2; (void)g_gte_ready;
    (void)g_vram_tex_ready; (void)g_tpage; (void)g_tpages;
    (void)g_tex_loaded; (void)g_clut;
#endif
}

static void ps1_gpu_billboard(fx x, fx y, fx z, fx w, fx h,
                              int texture, u8 shade, u8 fog,
                              const mw_region *region)
{
    fx hw = w >> 1;
    mw_vertex v0, v1, v2, v3;
    int x0, y0, x1, y1, x2, y2, x3, y3;
    u32 z0, z1, z2, z3, zavg;

    (void)region;
    if (!g_ot)
        return;

    v0.x = x - hw; v0.y = y;     v0.z = z; v0.u = 0;      v0.v = FX(63); v0.shade = shade; v0.fog = fog;
    v1.x = x + hw; v1.y = y;     v1.z = z; v1.u = FX(63); v1.v = FX(63); v1.shade = shade; v1.fog = fog;
    v2.x = x + hw; v2.y = y + h; v2.z = z; v2.u = FX(63); v2.v = 0;      v2.shade = shade; v2.fog = fog;
    v3.x = x - hw; v3.y = y + h; v3.z = z; v3.u = 0;      v3.v = 0;      v3.shade = shade; v3.fog = fog;

#if defined(PSN00BSDK)
    if (!ps1_project(&v0, &x0, &y0, &z0) ||
        !ps1_project(&v1, &x1, &y1, &z1) ||
        !ps1_project(&v2, &x2, &y2, &z2) ||
        !ps1_project(&v3, &x3, &y3, &z3))
        return;

    zavg = (z0 + z1 + z2 + z3) >> 2;
    if (zavg >= MW_PS1_OT_LEN)
        zavg = MW_PS1_OT_LEN - 1u;

    {
        int has_tex = (texture >= 0 && texture < MW_MAX_TEXTURES && g_tex_loaded[texture]);
        if (has_tex || g_vram_tex_ready) {
            POLY_GT4 *q = (POLY_GT4 *)mw_ps1_ot_alloc(g_ot, (u32)sizeof(POLY_GT4), zavg);
            u8 r, g, b;
            if (!q)
                return;
            ps1_tex_mod_rgb(shade, fog, &r, &g, &b);
            setPolyGT4(q);
            setShadeTex(q, 0);
            setRGB0(q, r, g, b);
            setRGB1(q, r, g, b);
            setRGB2(q, r, g, b);
            setRGB3(q, r, g, b);
            /* Orden en PS1 POLY_*4: v0(BL), v1(BR), v2(TL), v3(TR). */
            setXY4(q, (short)x0, (short)y0, (short)x1, (short)y1,
                      (short)x3, (short)y3, (short)x2, (short)y2);
            setUV4(q, 0, 63, 63, 63, 0, 0, 63, 0);
            q->tpage = has_tex ? g_tpages[texture] : g_tpage;
            q->clut = g_clut;
            return;
        }
    }
#endif
    (void)x0; (void)y0; (void)x1; (void)y1; (void)x2; (void)y2; (void)x3; (void)y3;
    (void)z0; (void)z1; (void)z2; (void)z3; (void)zavg;
    ps1_gpu_tri(&v0, &v1, &v2, texture, region);
    ps1_gpu_tri(&v0, &v2, &v3, texture, region);
}

static void ps1_gpu_end(void)
{
}

static const mw_render_backend g_ps1_backend = {
    ps1_gpu_begin,
    ps1_gpu_set_region,
    ps1_gpu_tri,
    ps1_gpu_billboard,
    ps1_gpu_end
};

void mw_ps1_gpu_register(mw_ps1_ot *ot)
{
    g_ot = ot;
    mw_render_set_backend(&g_ps1_backend);
    mw_render_set_backend_name("PS1_GPU_OT");
    mw_render_set_caps(MW_CAP_HARDWARE);
}

void mw_ps1_gpu_set_vram_tex(u16 tpage, u16 clut)
{
    g_tpage = tpage;
    g_clut = clut;
    g_vram_tex_ready = 1;
}

void mw_ps1_gpu_upload_clut_palette(int vram_x, int vram_y)
{
#if defined(PSN00BSDK)
    static u16 clut_buf[256];
    RECT r;
    int i;

    for (i = 0; i < 256; ++i) {
        u32 c = mw_pal_rgb[i];
        u16 red = (u16)(((c >> 16) & 0xFFu) >> 3);
        u16 grn = (u16)(((c >> 8) & 0xFFu) >> 3);
        u16 blu = (u16)((c & 0xFFu) >> 3);
        clut_buf[i] = (u16)((blu << 10) | (grn << 5) | red);
    }
    r.x = (short)vram_x;
    r.y = (short)vram_y;
    r.w = 256;
    r.h = 1;
    LoadImage(&r, (u32 *)clut_buf);
    DrawSync(0);
    g_clut = getClut(vram_x, vram_y);
#else
    (void)vram_x;
    (void)vram_y;
#endif
}

int mw_ps1_gpu_upload_texture(int tex_slot, int vram_x, int vram_y)
{
#if defined(PSN00BSDK)
    const mw_texture *t;
    RECT r;

    if (tex_slot < 0 || tex_slot >= MW_MAX_TEXTURES)
        return 0;
    t = &mw_textures[tex_slot];
    if (!t->pixels || t->w == 0 || t->h == 0)
        return 0;

    /* En VRAM de PS1 una textura 8bpp de WxH ocupa (W/2)xH halfwords (16bpp). */
    r.x = (short)vram_x;
    r.y = (short)vram_y;
    r.w = (short)(t->w / 2);
    r.h = (short)t->h;
    LoadImage(&r, (u32 *)t->pixels);
    DrawSync(0);
    g_tpage = getTPage(1 /* 8bpp */, 0, vram_x, vram_y);
    g_tpages[tex_slot] = g_tpage;
    g_tex_loaded[tex_slot] = 1;
    g_vram_tex_ready = 1;
    return 1;
#else
    (void)tex_slot;
    (void)vram_x;
    (void)vram_y;
    return 0;
#endif
}

void mw_ps1_gpu_clear_vram_tex(void)
{
    g_vram_tex_ready = 0;
}

void mw_ps1_gpu_flush(void)
{
#if defined(PSN00BSDK)
    if (g_ot)
        DrawOTag(mw_ps1_ot_root(g_ot));
#endif
}
