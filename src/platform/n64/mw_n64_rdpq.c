/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_n64_rdpq.c - Backend 3D hardware Nintendo 64 (libdragon rdpq).
 */
#include "mw_n64_rdpq.h"
#include "mw_palette.h"
#include "mw_texture.h"
#include "mw_config.h"
#include "mw_math.h"
#include "mw_fixed.h"

#include <string.h>

#define N64_W 320
#define N64_H 240
#define N64_NEAR 0.5f

static surface_t g_zbuf;
static int g_rdpq_ready;
static int g_in_frame;

/* Tres TLUTs RGBA5551 alineados a 16 bytes (512 B en la mitad alta de TMEM):
 *   0: mundo opaco, 1: billboards color-key (indice 0 transparente),
 *   2: HUD 8bpp (MW_HUD_TRANSPARENT = 255 transparente). */
static u16 g_tlut_opaque[256] __attribute__((aligned(16)));
static u16 g_tlut_mask[256]   __attribute__((aligned(16)));
static u16 g_tlut_hud[256]    __attribute__((aligned(16)));
static int g_tlut_mode = -1;

static int g_cur_tex = -1;
static int g_cur_water = -1;
static int g_cur_fog = -1;

static mw_camera g_cam;
static float g_rx, g_ry, g_rz;
static float g_ux, g_uy, g_uz;
static float g_fx, g_fy, g_fz;
static float g_cx, g_cy, g_cz;
static float g_focal;
static float g_yoff;

typedef struct {
    float x, y, z;
    float u, v;
    float s, f;
} n64_v;

static float fxf(fx v)
{
    return (float)v * (1.0f / 65536.0f);
}

static u16 pack_rgba5551(u32 rgb, u16 alpha)
{
    u16 r = (u16)(((rgb >> 16) & 0xFFu) >> 3);
    u16 g = (u16)(((rgb >> 8) & 0xFFu) >> 3);
    u16 b = (u16)((rgb & 0xFFu) >> 3);
    return (u16)((r << 11) | (g << 6) | (b << 1) | (alpha & 1u));
}

static void build_tluts(void)
{
    int i;
    for (i = 0; i < 256; ++i) {
        u32 c = mw_pal_rgb[i];
        g_tlut_opaque[i] = pack_rgba5551(c, 1u);
        g_tlut_mask[i]   = pack_rgba5551(c, (i == 0) ? 0u : 1u);
        g_tlut_hud[i]    = pack_rgba5551(c, (i == MW_HUD_TRANSPARENT) ? 0u : 1u);
    }
}

static void ensure_tlut(int mode)
{
    if (g_tlut_mode == mode)
        return;
    rdpq_mode_tlut(TLUT_RGBA16);
    if (mode == 0)
        rdpq_tex_upload_tlut(g_tlut_opaque, 0, 256);
    else if (mode == 1)
        rdpq_tex_upload_tlut(g_tlut_mask, 0, 256);
    else
        rdpq_tex_upload_tlut(g_tlut_hud, 0, 256);
    g_tlut_mode = mode;
    g_cur_tex = -1;
}

static void apply_scissor(const mw_region *r)
{
    int x0, y0, x1, y1;
    if (!r || r->fullscreen || r->maxx < r->minx || r->maxy < r->miny) {
        rdpq_set_scissor(0, 0, N64_W, N64_H);
        return;
    }
    x0 = r->minx;
    y0 = r->miny + (int)g_yoff;
    x1 = r->maxx + 1;
    y1 = r->maxy + 1 + (int)g_yoff;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > N64_W) x1 = N64_W;
    if (y1 > N64_H) y1 = N64_H;
    rdpq_set_scissor(x0, y0, x1, y1);
}

static int select_texture(int tex_id, int is_water, int is_masked,
                          float *out_su, float *out_sv)
{
    const mw_texture *t;
    const u8 *pix;
    int w, h, lvl;
    surface_t surf;
    rdpq_texparms_t tp;

    if (tex_id < 0 || tex_id >= MW_MAX_TEXTURES)
        return 0;
    t = &mw_textures[tex_id];
    if (!t->pixels || t->w == 0 || t->h == 0)
        return 0;

    /* TMEM = 4 KB; TLUT CI8 ocupa 2 KB altos, asi que elegimos el primer mip
     * que quepa en los 2 KB bajos (p. ej. mip[1] 32x32 = 1 KB). */
    lvl = 0;
    while (lvl + 1 < MW_TEX_MIP_LEVELS && t->mip[lvl + 1] &&
           ((int)t->mip_w[lvl] * (int)t->mip_h[lvl]) > 2048) {
        lvl++;
    }
    if (t->mip[lvl] && t->mip_w[lvl] > 0 && t->mip_h[lvl] > 0) {
        pix = t->mip[lvl];
        w = (int)t->mip_w[lvl];
        h = (int)t->mip_h[lvl];
    } else {
        pix = t->pixels;
        w = (int)t->w;
        h = (int)t->h;
    }
    if (w * h > 2048)
        return 0;

    *out_su = (float)w / (float)t->w;
    *out_sv = (float)h / (float)t->h;

    if (g_cur_tex == tex_id && g_cur_water == is_water &&
        g_tlut_mode == (is_masked ? 1 : 0))
        return 1;

    ensure_tlut(is_masked ? 1 : 0);

    rdpq_mode_begin();
    rdpq_set_mode_standard();
    rdpq_mode_tlut(TLUT_RGBA16);
    rdpq_mode_filter(FILTER_POINT);
    rdpq_mode_persp(true);
    rdpq_mode_combiner(RDPQ_COMBINER_TEX_SHADE);
    if (is_water) {
        rdpq_mode_zbuf(true, false);
        rdpq_mode_blender(RDPQ_BLENDER_MULTIPLY);
        rdpq_mode_alphacompare(0);
    } else if (is_masked) {
        rdpq_mode_zbuf(true, true);
        rdpq_mode_blender(0);
        rdpq_mode_alphacompare(1);
    } else {
        rdpq_mode_zbuf(true, true);
        rdpq_mode_blender(0);
        rdpq_mode_alphacompare(0);
    }
    if (mw_render_env_underwater()) {
        u32 fc = mw_pal_rgb[MW_PAL_RAMP(MW_HUE_TEAL, 4)];
        rdpq_set_fog_color(RGBA32((fc >> 16) & 0xFF, (fc >> 8) & 0xFF,
                                  fc & 0xFF, 0xFF));
        rdpq_mode_fog(RDPQ_FOG_STANDARD);
        g_cur_fog = 1;
    } else if (g_cur_fog != 0) {
        rdpq_mode_fog(0);
        g_cur_fog = 0;
    }
    rdpq_mode_end();

    surf = surface_make((void *)pix, FMT_CI8, (uint16_t)w, (uint16_t)h,
                        (uint16_t)w);
    memset(&tp, 0, sizeof(tp));
    tp.tmem_addr = 0;
    tp.s.repeats = is_masked ? 1.0f : (float)REPEAT_INFINITE;
    tp.t.repeats = is_masked ? 1.0f : (float)REPEAT_INFINITE;
    rdpq_tex_upload(TILE0, &surf, &tp);

    g_cur_tex = tex_id;
    g_cur_water = is_water;
    return 1;
}

static void draw_sky(void)
{
    int scene = mw_render_env_scene();
    if (g_cam.space || scene == 2) {
        rdpq_clear(RGBA32(0, 0, 0, 255));
        return;
    }
    {
        u32 top = mw_pal_rgb[MW_PAL_SKY(15)];
        u32 hor = mw_pal_rgb[MW_PAL_SKY(0)];
        float tr = (float)((top >> 16) & 0xFFu) / 255.0f;
        float tg = (float)((top >> 8) & 0xFFu) / 255.0f;
        float tb = (float)(top & 0xFFu) / 255.0f;
        float hr = (float)((hor >> 16) & 0xFFu) / 255.0f;
        float hg = (float)((hor >> 8) & 0xFFu) / 255.0f;
        float hb = (float)(hor & 0xFFu) / 255.0f;
        float v0[6] = { 0.0f,  0.0f,  tr, tg, tb, 1.0f };
        float v1[6] = { 320.0f, 0.0f, tr, tg, tb, 1.0f };
        float v2[6] = { 320.0f, 240.0f, hr, hg, hb, 1.0f };
        float v3[6] = { 0.0f,  240.0f, hr, hg, hb, 1.0f };

        rdpq_set_mode_standard();
        rdpq_mode_combiner(RDPQ_COMBINER_SHADE);
        rdpq_mode_zbuf(false, false);
        rdpq_triangle(&TRIFMT_SHADE, v0, v1, v2);
        rdpq_triangle(&TRIFMT_SHADE, v0, v2, v3);
    }
}

static void emit_projected_tri(const n64_v *a, const n64_v *b, const n64_v *c,
                               float su, float sv, float alpha)
{
    const n64_v *in[3] = { a, b, c };
    float v[3][10];
    int i;

    for (i = 0; i < 3; ++i) {
        float iz = 1.0f / in[i]->z;
        float sx = 160.0f + (in[i]->x * g_focal) * iz;
        float sy = g_yoff + 100.0f - (in[i]->y * g_focal) * iz;
        float z01 = 1.0f - (N64_NEAR * iz);
        float sh = 0.08f + 0.92f * in[i]->s;
        float fg = in[i]->f;
        if (z01 < 0.0f) z01 = 0.0f;
        if (z01 > 1.0f) z01 = 1.0f;
        v[i][0] = sx;
        v[i][1] = sy;
        v[i][2] = z01;
        v[i][3] = sh;
        v[i][4] = sh;
        v[i][5] = sh;
        v[i][6] = (g_cur_fog > 0) ? (1.0f - fg) : alpha;
        v[i][7] = in[i]->u * su;
        v[i][8] = in[i]->v * sv;
        v[i][9] = iz;
    }
    rdpq_triangle(&TRIFMT_ZBUF_SHADE_TEX, v[0], v[1], v[2]);
}

static int clip_and_emit(const n64_v in[3], float su, float sv, float alpha)
{
    n64_v out[4];
    int n_out = 0;
    int i;

    for (i = 0; i < 3; ++i) {
        const n64_v *a = &in[i];
        const n64_v *b = &in[(i + 1) % 3];
        int ina = (a->z >= N64_NEAR);
        int inb = (b->z >= N64_NEAR);
        if (ina && inb) {
            out[n_out++] = *b;
        } else if (ina && !inb) {
            float t = (N64_NEAR - a->z) / (b->z - a->z);
            n64_v m;
            m.x = a->x + (b->x - a->x) * t;
            m.y = a->y + (b->y - a->y) * t;
            m.z = N64_NEAR;
            m.u = a->u + (b->u - a->u) * t;
            m.v = a->v + (b->v - a->v) * t;
            m.s = a->s + (b->s - a->s) * t;
            m.f = a->f + (b->f - a->f) * t;
            out[n_out++] = m;
        } else if (!ina && inb) {
            float t = (N64_NEAR - a->z) / (b->z - a->z);
            n64_v m;
            m.x = a->x + (b->x - a->x) * t;
            m.y = a->y + (b->y - a->y) * t;
            m.z = N64_NEAR;
            m.u = a->u + (b->u - a->u) * t;
            m.v = a->v + (b->v - a->v) * t;
            m.s = a->s + (b->s - a->s) * t;
            m.f = a->f + (b->f - a->f) * t;
            out[n_out++] = m;
            out[n_out++] = *b;
        }
    }
    if (n_out < 3)
        return 0;
    emit_projected_tri(&out[0], &out[1], &out[2], su, sv, alpha);
    if (n_out == 4)
        emit_projected_tri(&out[0], &out[2], &out[3], su, sv, alpha);
    return 1;
}

static void to_view(const mw_vertex *v, n64_v *out)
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

static void n64_begin(const mw_camera *cam)
{
    if (!cam)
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
    g_yoff = (float)((N64_H - MW_SCREEN_H) / 2);
    g_cur_tex = -1;
    g_cur_water = -1;
    g_cur_fog = -1;
    g_tlut_mode = -1;

    if (!g_in_frame)
        return;
    rdpq_set_scissor(0, 0, N64_W, N64_H);
    rdpq_clear_z(ZBUF_MAX);
    draw_sky();
}

static void n64_set_region(const mw_region *r)
{
    if (g_in_frame)
        apply_scissor(r);
}

static void n64_tri(const mw_vertex *a, const mw_vertex *b, const mw_vertex *c,
                    int texture, const mw_region *region)
{
    n64_v tri[3];
    float su = 1.0f, sv = 1.0f;
    int is_water = (texture == MW_TEX_WATER);
    int is_masked;

    if (!g_in_frame || !a || !b || !c)
        return;
    if (region && region->maxx < region->minx)
        return;
    is_masked = (texture >= 0 && texture < MW_MAX_TEXTURES &&
                 mw_textures[texture].masked);
    apply_scissor(region);
    if (!select_texture(texture, is_water, is_masked, &su, &sv))
        return;

    to_view(a, &tri[0]);
    to_view(b, &tri[1]);
    to_view(c, &tri[2]);
    clip_and_emit(tri, su, sv, is_water ? 0.72f : 1.0f);
}

static void n64_billboard(fx x, fx y, fx z, fx w, fx h,
                          int texture, u8 shade, u8 fog,
                          const mw_region *region)
{
    float cx = fxf(x) - g_cx;
    float cy = fxf(y) + fxf(h) * 0.5f - g_cy;
    float cz = fxf(z) - g_cz;
    float vx = cx * g_rx + cy * g_ry + cz * g_rz;
    float vy = cx * g_ux + cy * g_uy + cz * g_uz;
    float vz = cx * g_fx + cy * g_fy + cz * g_fz;
    float hw = fxf(w) * 0.5f;
    float hh = fxf(h) * 0.5f;
    float tw, th, su = 1.0f, sv = 1.0f;
    float s = (float)(shade > 15 ? 15u : shade) / 15.0f;
    float f = (float)(fog > 15 ? 15u : fog) / 15.0f;
    n64_v t0[3], t1[3];

    if (!g_in_frame || vz < N64_NEAR)
        return;
    if (region && region->maxx < region->minx)
        return;
    apply_scissor(region);
    if (!select_texture(texture, 0, 1, &su, &sv))
        return;
    tw = (float)mw_textures[texture].w;
    th = (float)mw_textures[texture].h;

    t0[0].x = vx - hw; t0[0].y = vy - hh; t0[0].z = vz; t0[0].u = 0;  t0[0].v = th; t0[0].s = s; t0[0].f = f;
    t0[1].x = vx + hw; t0[1].y = vy - hh; t0[1].z = vz; t0[1].u = tw; t0[1].v = th; t0[1].s = s; t0[1].f = f;
    t0[2].x = vx + hw; t0[2].y = vy + hh; t0[2].z = vz; t0[2].u = tw; t0[2].v = 0;  t0[2].s = s; t0[2].f = f;

    t1[0] = t0[0];
    t1[1] = t0[2];
    t1[2].x = vx - hw; t1[2].y = vy + hh; t1[2].z = vz; t1[2].u = 0;  t1[2].v = 0;  t1[2].s = s; t1[2].f = f;

    clip_and_emit(t0, su, sv, 1.0f);
    clip_and_emit(t1, su, sv, 1.0f);
}

static void n64_end(void)
{
}

static const mw_render_backend k_n64_backend = {
    n64_begin,
    n64_set_region,
    n64_tri,
    n64_billboard,
    n64_end
};

int mw_n64_rdpq_init(void)
{
    if (g_rdpq_ready)
        return 1;
    rdpq_init();
    g_zbuf = surface_alloc(FMT_RGBA16, N64_W, N64_H);
    build_tluts();
    g_rdpq_ready = 1;
    return 1;
}

void mw_n64_rdpq_register(void)
{
    mw_render_set_backend(&k_n64_backend);
    mw_render_set_caps(MW_CAP_HARDWARE);
    mw_render_set_backend_name("N64_RDPQ_3D");
}

void mw_n64_rdpq_begin_frame(surface_t *disp)
{
    if (!g_rdpq_ready || !disp)
        return;
    rdpq_attach(disp, &g_zbuf);
    g_in_frame = 1;
    g_cur_tex = -1;
    g_tlut_mode = -1;
}

void mw_n64_rdpq_draw_hud(void)
{
    /* Sube mw_fb (320x200 CI8) en tiras de 4 filas (1280 B << 2 KB TMEM)
     * con TLUT donde MW_HUD_TRANSPARENT (255) tiene alpha=0. */
    int y;
    const int strip_h = 4;

    if (!g_in_frame)
        return;

    rdpq_set_scissor(0, 0, N64_W, N64_H);
    ensure_tlut(2);
    rdpq_mode_begin();
    rdpq_set_mode_standard();
    rdpq_mode_tlut(TLUT_RGBA16);
    rdpq_mode_filter(FILTER_POINT);
    rdpq_mode_persp(false);
    rdpq_mode_combiner(RDPQ_COMBINER_TEX);
    rdpq_mode_zbuf(false, false);
    rdpq_mode_alphacompare(1);
    rdpq_mode_end();

    for (y = 0; y < MW_SCREEN_H; y += strip_h) {
        int h = (y + strip_h <= MW_SCREEN_H) ? strip_h : (MW_SCREEN_H - y);
        surface_t strip = surface_make(mw_fb + y * MW_SCREEN_W, FMT_CI8,
                                       MW_SCREEN_W, (uint16_t)h, MW_SCREEN_W);
        int y0 = (int)g_yoff + y;
        int y1 = y0 + h;
        rdpq_tex_upload(TILE0, &strip, NULL);
        rdpq_texture_rectangle(TILE0, 0, y0, MW_SCREEN_W, y1, 0, 0);
    }
    g_cur_tex = -1;
}

void mw_n64_rdpq_end_frame(void)
{
    if (!g_in_frame)
        return;
    g_in_frame = 0;
    rdpq_detach_show();
}
