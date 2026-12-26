/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_dc_pvr.c - Backend 3D hardware PowerVR2 para Sega Dreamcast (KallistiOS).
 */
#if defined(MW_DC_USE_KOS) && MW_DC_USE_KOS

#include "mw_dc_pvr.h"
#include "mw_palette.h"
#include "mw_texture.h"
#include "mw_config.h"
#include "mw_math.h"
#include "mw_fixed.h"

#include <kos.h>
#include <dc/pvr.h>
#include <string.h>

#define DC_W 640.0f
#define DC_H 480.0f
#define DC_SX (DC_W / (float)MW_SCREEN_W)
#define DC_SY (DC_H / (float)MW_SCREEN_H)
#define DC_NEAR 0.5f

typedef struct {
    int texture;
    int list_type; /* 0 = OP, 1 = PT, 2 = TR */
    float x, y, iz;
    float u, v;
    uint32_t argb;
} dc_queued_vert;

#define DC_MAX_DEFERRED_VERTS (2048 * 3)
static dc_queued_vert g_pt_verts[DC_MAX_DEFERRED_VERTS];
static int g_pt_count;
static dc_queued_vert g_tr_verts[DC_MAX_DEFERRED_VERTS];
static int g_tr_count;

static pvr_ptr_t g_tex_vram[MW_MAX_TEXTURES];
static int       g_tex_w[MW_MAX_TEXTURES];
static int       g_tex_h[MW_MAX_TEXTURES];
static u32       g_tex_gen[MW_MAX_TEXTURES];
static pvr_poly_hdr_t g_hdr_op[MW_MAX_TEXTURES];
static pvr_poly_hdr_t g_hdr_pt[MW_MAX_TEXTURES];
static pvr_poly_hdr_t g_hdr_tr[MW_MAX_TEXTURES];

static pvr_ptr_t g_hud_vram;
static pvr_poly_hdr_t g_hud_hdr;
/* HUD ARGB1555 lineal (no-twiddled): evita el coste CPU de Morton cada frame. */
static u16 g_hud_pal1555[256];
static u16 g_hud_buf[512 * 256] __attribute__((aligned(32)));
static u8  g_twid_tmp[256 * 256] __attribute__((aligned(32)));

static inline void dc_ta_send32(const void *src)
{
    uint32_t *dst = (uint32_t *)pvr_dr_target();
    const uint32_t *s = (const uint32_t *)src;
    dst[0] = s[0]; dst[1] = s[1]; dst[2] = s[2]; dst[3] = s[3];
    dst[4] = s[4]; dst[5] = s[5]; dst[6] = s[6]; dst[7] = s[7];
    pvr_dr_commit(dst);
}

static int g_op_open;
static int g_last_op_tex = -1;
static int g_pvr_ready;

static mw_camera g_cam;
static float g_rx, g_ry, g_rz;
static float g_ux, g_uy, g_uz;
static float g_fx, g_fy, g_fz;
static float g_cx, g_cy, g_cz;
static float g_focal;

typedef struct {
    float x, y, z;
    float u, v;
    float s, f;
} dc_v;

static float fxf(fx v)
{
    return (float)v * (1.0f / 65536.0f);
}

static uint32_t pack_argb1555(u32 rgb, uint32_t a)
{
    uint32_t r = ((rgb >> 16) & 0xFFu) >> 3;
    uint32_t g = ((rgb >> 8) & 0xFFu) >> 3;
    uint32_t b = (rgb & 0xFFu) >> 3;
    return ((a & 1u) << 15) | (r << 10) | (g << 5) | b;
}

static uint32_t morton_index(uint32_t x, uint32_t y, uint32_t w, uint32_t h)
{
    uint32_t res = 0, shift = 0;
    while (w > 1 || h > 1) {
        if (h > 1) {
            res |= (y & 1u) << shift++;
            y >>= 1;
            h >>= 1;
        }
        if (w > 1) {
            res |= (x & 1u) << shift++;
            x >>= 1;
            w >>= 1;
        }
    }
    return res;
}

static void twiddle_8bpp(const u8 *src, int src_w, int src_h,
                         u8 *dst, int dst_w, int dst_h)
{
    int y, x;
    memset(dst, 0, (size_t)dst_w * (size_t)dst_h);
    for (y = 0; y < src_h && y < dst_h; ++y) {
        for (x = 0; x < src_w && x < dst_w; ++x) {
            uint32_t idx = morton_index((uint32_t)x, (uint32_t)y,
                                        (uint32_t)dst_w, (uint32_t)dst_h);
            dst[idx] = src[y * src_w + x];
        }
    }
}

static void build_palettes(void)
{
    int i;
    pvr_set_pal_format(PVR_PAL_ARGB1555);
    /* Banco 0: opaco. Banco 1: punch-through (idx 0 transparente).
     * HUD: LUT lineal ARGB1555 (MW_HUD_TRANSPARENT = 255 transparente). */
    for (i = 0; i < 256; ++i) {
        u32 c = mw_pal_rgb[i];
        pvr_set_pal_entry((uint32_t)i, pack_argb1555(c, 1u));
        pvr_set_pal_entry((uint32_t)(256 + i), pack_argb1555(c, (i == 0) ? 0u : 1u));
        g_hud_pal1555[i] = (u16)pack_argb1555(c, (i == MW_HUD_TRANSPARENT) ? 0u : 1u);
    }
}

static int ensure_texture(int tex_id)
{
    const mw_texture *t;
    int w = 8, h = 8;
    pvr_poly_cxt_t cxt;

    if (tex_id < 0 || tex_id >= MW_MAX_TEXTURES)
        return 0;
    t = &mw_textures[tex_id];
    if (!t->pixels || t->w == 0 || t->h == 0)
        return 0;
    if (g_tex_vram[tex_id] && g_tex_gen[tex_id] == t->generation)
        return 1;

    while (w < (int)t->w && w < 256) w <<= 1;
    while (h < (int)t->h && h < 256) h <<= 1;

    if (!g_tex_vram[tex_id])
        g_tex_vram[tex_id] = pvr_mem_malloc((size_t)(w * h));
    if (!g_tex_vram[tex_id])
        return 0;

    twiddle_8bpp(t->pixels, (int)t->w, (int)t->h, g_twid_tmp, w, h);
    pvr_txr_load(g_twid_tmp, g_tex_vram[tex_id], (uint32_t)(w * h));
    g_tex_w[tex_id] = w;
    g_tex_h[tex_id] = h;
    g_tex_gen[tex_id] = t->generation;

    pvr_poly_cxt_txr(&cxt, PVR_LIST_OP_POLY,
                     PVR_TXRFMT_PAL8BPP | PVR_TXRFMT_TWIDDLED |
                     PVR_TXRFMT_8BPP_PAL(0),
                     w, h, g_tex_vram[tex_id], PVR_FILTER_NONE);
    cxt.gen.culling = PVR_CULLING_NONE;
    cxt.gen.fog_type = PVR_FOG_TABLE;
    cxt.txr.env = PVR_TXRENV_MODULATE;
    pvr_poly_compile(&g_hdr_op[tex_id], &cxt);

    pvr_poly_cxt_txr(&cxt, PVR_LIST_PT_POLY,
                     PVR_TXRFMT_PAL8BPP | PVR_TXRFMT_TWIDDLED |
                     PVR_TXRFMT_8BPP_PAL(1),
                     w, h, g_tex_vram[tex_id], PVR_FILTER_NONE);
    cxt.gen.culling = PVR_CULLING_NONE;
    cxt.gen.fog_type = PVR_FOG_TABLE;
    cxt.txr.env = PVR_TXRENV_MODULATE;
    pvr_poly_compile(&g_hdr_pt[tex_id], &cxt);

    pvr_poly_cxt_txr(&cxt, PVR_LIST_TR_POLY,
                     PVR_TXRFMT_PAL8BPP | PVR_TXRFMT_TWIDDLED |
                     PVR_TXRFMT_8BPP_PAL(0),
                     w, h, g_tex_vram[tex_id], PVR_FILTER_NONE);
    cxt.gen.culling = PVR_CULLING_NONE;
    cxt.gen.fog_type = PVR_FOG_TABLE;
    cxt.txr.env = PVR_TXRENV_MODULATEALPHA;
    pvr_poly_compile(&g_hdr_tr[tex_id], &cxt);
    return 1;
}

static uint32_t shade_to_argb(float s, float a)
{
    uint32_t ia = (uint32_t)(a * 255.0f);
    float m = 0.08f + 0.92f * s;
    uint32_t c = (uint32_t)(m * 255.0f);
    if (ia > 255u) ia = 255u;
    if (c > 255u) c = 255u;
    return (ia << 24) | (c << 16) | (c << 8) | c;
}

static void submit_op_tri(int tex_id, const dc_v *a, const dc_v *b, const dc_v *c)
{
    const dc_v *in[3] = { a, b, c };
    float inv_w = 1.0f / (float)g_tex_w[tex_id];
    float inv_h = 1.0f / (float)g_tex_h[tex_id];
    int i;

    if (g_last_op_tex != tex_id) {
        dc_ta_send32(&g_hdr_op[tex_id]);
        g_last_op_tex = tex_id;
    }
    for (i = 0; i < 3; ++i) {
        pvr_vertex_t v;
        float iz = 1.0f / in[i]->z;
        v.flags = (i == 2) ? PVR_CMD_VERTEX_EOL : PVR_CMD_VERTEX;
        v.x = (160.0f + in[i]->x * g_focal * iz) * DC_SX;
        v.y = (100.0f - in[i]->y * g_focal * iz) * DC_SY;
        v.z = iz;
        v.u = in[i]->u * inv_w;
        v.v = in[i]->v * inv_h;
        v.argb = shade_to_argb(in[i]->s, 1.0f);
        v.oargb = 0;
        dc_ta_send32(&v);
    }
}

static void queue_deferred_tri(int list_type, int tex_id,
                               const dc_v *a, const dc_v *b, const dc_v *c,
                               float alpha)
{
    dc_queued_vert *buf = (list_type == 1) ? g_pt_verts : g_tr_verts;
    int *cnt = (list_type == 1) ? &g_pt_count : &g_tr_count;
    const dc_v *in[3] = { a, b, c };
    float inv_w = 1.0f / (float)g_tex_w[tex_id];
    float inv_h = 1.0f / (float)g_tex_h[tex_id];
    int i;

    if (*cnt + 3 > DC_MAX_DEFERRED_VERTS)
        return;
    for (i = 0; i < 3; ++i) {
        dc_queued_vert *q = &buf[(*cnt)++];
        float iz = 1.0f / in[i]->z;
        q->texture = tex_id;
        q->list_type = list_type;
        q->x = (160.0f + in[i]->x * g_focal * iz) * DC_SX;
        q->y = (100.0f - in[i]->y * g_focal * iz) * DC_SY;
        q->iz = iz;
        q->u = in[i]->u * inv_w;
        q->v = in[i]->v * inv_h;
        q->argb = shade_to_argb(in[i]->s, alpha);
    }
}

static void clip_and_emit(int list_type, int tex_id, const dc_v in[3], float alpha)
{
    dc_v out[4];
    int n = 0, i;

    for (i = 0; i < 3; ++i) {
        const dc_v *a = &in[i];
        const dc_v *b = &in[(i + 1) % 3];
        int ina = (a->z >= DC_NEAR);
        int inb = (b->z >= DC_NEAR);
        if (ina && inb) {
            out[n++] = *b;
        } else if (ina && !inb) {
            float t = (DC_NEAR - a->z) / (b->z - a->z);
            dc_v m = { a->x + (b->x - a->x) * t, a->y + (b->y - a->y) * t, DC_NEAR,
                       a->u + (b->u - a->u) * t, a->v + (b->v - a->v) * t,
                       a->s + (b->s - a->s) * t, a->f + (b->f - a->f) * t };
            out[n++] = m;
        } else if (!ina && inb) {
            float t = (DC_NEAR - a->z) / (b->z - a->z);
            dc_v m = { a->x + (b->x - a->x) * t, a->y + (b->y - a->y) * t, DC_NEAR,
                       a->u + (b->u - a->u) * t, a->v + (b->v - a->v) * t,
                       a->s + (b->s - a->s) * t, a->f + (b->f - a->f) * t };
            out[n++] = m;
            out[n++] = *b;
        }
    }
    if (n < 3)
        return;
    if (list_type == 0) {
        submit_op_tri(tex_id, &out[0], &out[1], &out[2]);
        if (n == 4) submit_op_tri(tex_id, &out[0], &out[2], &out[3]);
    } else {
        queue_deferred_tri(list_type, tex_id, &out[0], &out[1], &out[2], alpha);
        if (n == 4) queue_deferred_tri(list_type, tex_id, &out[0], &out[2], &out[3], alpha);
    }
}

static void to_view(const mw_vertex *v, dc_v *out)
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
    pvr_poly_cxt_t cxt;
    pvr_poly_hdr_t hdr;
    pvr_vertex_t v;
    u32 top, hor;
    uint32_t ctop, chor;

    if (g_cam.space || mw_render_env_scene() == 2)
        return;
    top = mw_pal_rgb[MW_PAL_SKY(15)];
    hor = mw_pal_rgb[MW_PAL_SKY(0)];
    ctop = 0xFF000000u | (top & 0x00FFFFFFu);
    chor = 0xFF000000u | (hor & 0x00FFFFFFu);

    pvr_poly_cxt_col(&cxt, PVR_LIST_OP_POLY);
    cxt.gen.culling = PVR_CULLING_NONE;
    cxt.gen.fog_type = PVR_FOG_DISABLE;
    pvr_poly_compile(&hdr, &cxt);
    dc_ta_send32(&hdr);

    v.z = 0.0001f; v.u = 0.0f; v.v = 0.0f; v.oargb = 0;
    v.flags = PVR_CMD_VERTEX;     v.x = 0.0f; v.y = 0.0f; v.argb = ctop; dc_ta_send32(&v);
    v.flags = PVR_CMD_VERTEX;     v.x = DC_W; v.y = 0.0f; v.argb = ctop; dc_ta_send32(&v);
    v.flags = PVR_CMD_VERTEX;     v.x = 0.0f; v.y = DC_H; v.argb = chor; dc_ta_send32(&v);
    v.flags = PVR_CMD_VERTEX_EOL; v.x = DC_W; v.y = DC_H; v.argb = chor; dc_ta_send32(&v);
    g_last_op_tex = -1;
}

static void setup_fog(void)
{
    int under = mw_render_env_underwater();
    int scene = mw_render_env_scene();
    u32 fc = under ? mw_pal_rgb[MW_PAL_RAMP(MW_HUE_TEAL, 4)]
                   : mw_pal_rgb[scene == 2 ? MW_FOG_SPACE : MW_FOG_INDEX];
    float r = (float)((fc >> 16) & 0xFFu) / 255.0f;
    float g = (float)((fc >> 8) & 0xFFu) / 255.0f;
    float b = (float)(fc & 0xFFu) / 255.0f;
    pvr_fog_table_color(1.0f, r, g, b);
    if (under)
        pvr_fog_table_linear(0.5f, 18.0f);
    else
        pvr_fog_table_linear(20.0f, 64.0f);
}

static void dc_begin(const mw_camera *cam)
{
    if (!g_pvr_ready || !cam)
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
    g_pt_count = 0;
    g_tr_count = 0;
    g_last_op_tex = -1;

    pvr_wait_ready();
    pvr_scene_begin();
    setup_fog();
    pvr_list_begin(PVR_LIST_OP_POLY);
    g_op_open = 1;
    draw_sky();
}

static void dc_set_region(const mw_region *r)
{
    (void)r;
}

static void dc_tri(const mw_vertex *a, const mw_vertex *b, const mw_vertex *c,
                   int texture, const mw_region *region)
{
    dc_v tri[3];
    int list_type;
    if (!g_op_open || !a || !b || !c)
        return;
    if (region && region->maxx < region->minx)
        return;
    if (!ensure_texture(texture))
        return;
    list_type = (texture == MW_TEX_WATER) ? 2 :
                (mw_textures[texture].masked ? 1 : 0);
    to_view(a, &tri[0]);
    to_view(b, &tri[1]);
    to_view(c, &tri[2]);
    clip_and_emit(list_type, texture, tri, (list_type == 2) ? 0.72f : 1.0f);
}

static void dc_billboard(fx x, fx y, fx z, fx w, fx h,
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
    dc_v t0[3], t1[3];

    if (!g_op_open || vz < DC_NEAR)
        return;
    if (region && region->maxx < region->minx)
        return;
    if (!ensure_texture(texture))
        return;
    tw = (float)mw_textures[texture].w;
    th = (float)mw_textures[texture].h;

    t0[0] = (dc_v){ vx - hw, vy - hh, vz, 0,  th, s, f };
    t0[1] = (dc_v){ vx + hw, vy - hh, vz, tw, th, s, f };
    t0[2] = (dc_v){ vx + hw, vy + hh, vz, tw, 0,  s, f };
    t1[0] = t0[0];
    t1[1] = t0[2];
    t1[2] = (dc_v){ vx - hw, vy + hh, vz, 0,  0,  s, f };
    clip_and_emit(1, texture, t0, 1.0f);
    clip_and_emit(1, texture, t1, 1.0f);
}

static void flush_deferred(pvr_list_t list, const dc_queued_vert *buf,
                           int count, const pvr_poly_hdr_t *hdrs)
{
    int i, cur = -1;
    pvr_list_begin(list);
    for (i = 0; i < count; i += 3) {
        int k;
        if (buf[i].texture != cur) {
            cur = buf[i].texture;
            dc_ta_send32(&hdrs[cur]);
        }
        for (k = 0; k < 3; ++k) {
            pvr_vertex_t v;
            const dc_queued_vert *q = &buf[i + k];
            v.flags = (k == 2) ? PVR_CMD_VERTEX_EOL : PVR_CMD_VERTEX;
            v.x = q->x; v.y = q->y; v.z = q->iz;
            v.u = q->u; v.v = q->v;
            v.argb = q->argb; v.oargb = 0;
            dc_ta_send32(&v);
        }
    }
    pvr_list_finish();
}

static void dc_end(void)
{
    if (!g_op_open)
        return;
    pvr_list_finish();
    g_op_open = 0;

    if (g_pt_count > 0)
        flush_deferred(PVR_LIST_PT_POLY, g_pt_verts, g_pt_count, g_hdr_pt);
    if (g_tr_count > 0)
        flush_deferred(PVR_LIST_TR_POLY, g_tr_verts, g_tr_count, g_hdr_tr);
}

static const mw_render_backend k_dc_backend = {
    dc_begin,
    dc_set_region,
    dc_tri,
    dc_billboard,
    dc_end
};

int mw_dc_pvr_init(void)
{
    pvr_poly_cxt_t cxt;
    if (g_pvr_ready)
        return 1;
    if (pvr_init_defaults() != 0)
        return 0;
    build_palettes();
    g_hud_vram = pvr_mem_malloc(512u * 256u * 2u);
    if (g_hud_vram) {
        pvr_poly_cxt_txr(&cxt, PVR_LIST_PT_POLY,
                         PVR_TXRFMT_ARGB1555 | PVR_TXRFMT_NONTWIDDLED,
                         512, 256, g_hud_vram, PVR_FILTER_NONE);
        cxt.gen.culling = PVR_CULLING_NONE;
        cxt.gen.fog_type = PVR_FOG_DISABLE;
        cxt.txr.env = PVR_TXRENV_REPLACE;
        pvr_poly_compile(&g_hud_hdr, &cxt);
    }
    g_pvr_ready = 1;
    return 1;
}

void mw_dc_pvr_register(void)
{
    mw_render_set_backend(&k_dc_backend);
    mw_render_set_caps(MW_CAP_HARDWARE);
    mw_render_set_backend_name("DC_PVR_3D_SQ");
}

void mw_dc_pvr_draw_hud(void)
{
    pvr_vertex_t v;
    float u1 = (float)MW_SCREEN_W / 512.0f;
    float v1 = (float)MW_SCREEN_H / 256.0f;
    int y, x;

    if (!g_pvr_ready || !g_hud_vram)
        return;
    for (y = 0; y < MW_SCREEN_H; ++y) {
        const u8 *src = mw_fb + y * MW_SCREEN_W;
        u16 *dst = g_hud_buf + y * 512;
        for (x = 0; x < MW_SCREEN_W; ++x)
            dst[x] = g_hud_pal1555[src[x]];
    }
    pvr_txr_load(g_hud_buf, g_hud_vram, 512u * 256u * 2u);

    pvr_list_begin(PVR_LIST_PT_POLY);
    dc_ta_send32(&g_hud_hdr);
    v.z = 5.0f; v.argb = 0xFFFFFFFFu; v.oargb = 0;
    v.flags = PVR_CMD_VERTEX;     v.x = 0.0f; v.y = 0.0f; v.u = 0.0f; v.v = 0.0f; dc_ta_send32(&v);
    v.flags = PVR_CMD_VERTEX;     v.x = DC_W; v.y = 0.0f; v.u = u1;   v.v = 0.0f; dc_ta_send32(&v);
    v.flags = PVR_CMD_VERTEX;     v.x = 0.0f; v.y = DC_H; v.u = 0.0f; v.v = v1;   dc_ta_send32(&v);
    v.flags = PVR_CMD_VERTEX_EOL; v.x = DC_W; v.y = DC_H; v.u = u1;   v.v = v1;   dc_ta_send32(&v);
    pvr_list_finish();
    pvr_scene_finish();
}

#endif /* MW_DC_USE_KOS */
