/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_nds_gx.c - Backend 3D hardware Nintendo DS (ARM946E-S / videoGL).
 *
 * - Texturas indexadas GL_RGB256 (8bpp en VRAM_A/B) + paleta RGB555 en VRAM_E.
 * - Escala de vista 1/16 para aprovechar el formato v16 (4.12) sin overflow.
 * - Niebla hardware GL_FOG, water translucido y HUD 8bpp por quad ortogonal.
 * - Conserva el sondeo de REG_VCOUNT en main_nds.c (bug IRQ_VBLANK calico).
 */
#if defined(MW_NDS_USE_LIBNDS) && MW_NDS_USE_LIBNDS

#include "mw_nds_gx.h"
#include "mw_palette.h"
#include "mw_texture.h"
#include "mw_config.h"
#include "mw_math.h"
#include "mw_fixed.h"

#include <nds.h>
#include <string.h>

/* Escala de mundo -> espacio GX v16 (4.12, rango [-8, +8)). */
#define NDS_VSCALE (1.0f / 16.0f)
#define NDS_NEAR   (0.5f * NDS_VSCALE)
#define NDS_FAR    (120.0f * NDS_VSCALE)

static int g_gx_ready;
static int g_tex_id[MW_MAX_TEXTURES];
static u32 g_tex_gen[MW_MAX_TEXTURES];
static int g_tex_w[MW_MAX_TEXTURES];
static int g_tex_h[MW_MAX_TEXTURES];
static int g_cur_tex = -1;
static int g_cur_fmt = -1;

static u16 g_pal_opaque[256];
static u16 g_pal_hud[256];
static u8  g_hud_remap[256];
static int g_hud_tex;
static u8  g_hud_buf[512 * 256];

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

static v16 to_v16(float x)
{
    float s = x * 4096.0f;
    if (s > 32767.0f) s = 32767.0f;
    if (s < -32768.0f) s = -32768.0f;
    return (v16)(int)s;
}

static void build_palettes(void)
{
    int i;
    for (i = 0; i < 256; ++i) {
        u32 c = mw_pal_rgb[i];
        u16 r = (u16)(((c >> 16) & 0xFFu) >> 3);
        u16 g = (u16)(((c >> 8) & 0xFFu) >> 3);
        u16 b = (u16)((c & 0xFFu) >> 3);
        g_pal_opaque[i] = RGB15(r, g, b);
        g_pal_hud[i] = RGB15(r, g, b);
        g_hud_remap[i] = (u8)i;
    }
    /* NDS usa indice 0 como transparente (COLOR0_TRANSPARENT); el motor usa
     * MW_HUD_TRANSPARENT = 255, asi que intercambiamos 0 y 255 en el HUD. */
    {
        u16 tmp = g_pal_hud[0];
        g_pal_hud[0] = g_pal_hud[MW_HUD_TRANSPARENT];
        g_pal_hud[MW_HUD_TRANSPARENT] = tmp;
        g_hud_remap[0] = MW_HUD_TRANSPARENT;
        g_hud_remap[MW_HUD_TRANSPARENT] = 0;
    }
}

static int ensure_texture(int idx)
{
    const mw_texture *t;
    int param, size_x, size_y;

    if (idx < 0 || idx >= MW_MAX_TEXTURES)
        return 0;
    t = &mw_textures[idx];
    if (!t->pixels || t->w == 0 || t->h == 0)
        return 0;
    if (g_tex_id[idx] != 0 && g_tex_gen[idx] == t->generation)
        return g_tex_id[idx];

    if (g_tex_id[idx] == 0)
        glGenTextures(1, &g_tex_id[idx]);
    glBindTexture(0, g_tex_id[idx]);

    size_x = (t->w <= 8) ? TEXTURE_SIZE_8 : (t->w <= 16) ? TEXTURE_SIZE_16 :
             (t->w <= 32) ? TEXTURE_SIZE_32 : (t->w <= 64) ? TEXTURE_SIZE_64 :
             (t->w <= 128) ? TEXTURE_SIZE_128 : TEXTURE_SIZE_256;
    size_y = (t->h <= 8) ? TEXTURE_SIZE_8 : (t->h <= 16) ? TEXTURE_SIZE_16 :
             (t->h <= 32) ? TEXTURE_SIZE_32 : (t->h <= 64) ? TEXTURE_SIZE_64 :
             (t->h <= 128) ? TEXTURE_SIZE_128 : TEXTURE_SIZE_256;

    param = TEXGEN_TEXCOORD | GL_TEXTURE_WRAP_S | GL_TEXTURE_WRAP_T;
    if (t->masked)
        param |= GL_TEXTURE_COLOR0_TRANSPARENT;

    glTexImage2D(0, 0, GL_RGB256, size_x, size_y, 0, param, t->pixels);
    glColorTableEXT(0, 0, 256, 0, 0, g_pal_opaque);
    g_tex_w[idx] = (int)t->w;
    g_tex_h[idx] = (int)t->h;
    g_tex_gen[idx] = t->generation;
    return g_tex_id[idx];
}

static void nds_begin(const mw_camera *cam)
{
    int scene = mw_render_env_scene();
    int under = mw_render_env_underwater();
    u32 clear_c;
    float halfw, halfh;

    if (!g_gx_ready || !cam)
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

    if (g_cam.space || scene == 2)
        clear_c = 0;
    else
        clear_c = mw_pal_rgb[MW_PAL_SKY(8)];
    glClearColor((u8)(((clear_c >> 16) & 0xFFu) >> 3),
                 (u8)(((clear_c >> 8) & 0xFFu) >> 3),
                 (u8)((clear_c & 0xFFu) >> 3), 31);
    glClearDepth(GL_MAX_DEPTH);
    glViewport(0, 0, 255, 191);

    /* Niebla hardware NDS (32 niveles en profundidad). */
    {
        u32 fc = under ? mw_pal_rgb[MW_PAL_RAMP(MW_HUE_TEAL, 4)]
                       : mw_pal_rgb[scene == 2 ? MW_FOG_SPACE : MW_FOG_INDEX];
        int i;
        glFogColor((u8)(((fc >> 16) & 0xFFu) >> 3),
                   (u8)(((fc >> 8) & 0xFFu) >> 3),
                   (u8)((fc & 0xFFu) >> 3), 31);
        glFogShift(4);
        glFogOffset(under ? 0x2000 : 0x6000);
        for (i = 0; i < 32; ++i)
            glFogDensity(i, (i * 4 > 127) ? 127 : (i * 4));
    }

    halfw = NDS_NEAR * ((float)MW_SCREEN_W * 0.5f) / g_focal;
    halfh = NDS_NEAR * ((float)MW_SCREEN_H * 0.5f) / g_focal;
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glFrustumf32(floattof32(-halfw), floattof32(halfw),
                 floattof32(-halfh), floattof32(halfh),
                 floattof32(NDS_NEAR), floattof32(NDS_FAR));

    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();

    glEnable(GL_TEXTURE_2D | GL_BLEND | GL_FOG);
    g_cur_tex = -1;
    g_cur_fmt = -1;
}

static void nds_set_region(const mw_region *r)
{
    (void)r;
}

static void emit_vtx(const mw_vertex *v)
{
    float dx = fxf(v->x) - g_cx;
    float dy = fxf(v->y) - g_cy;
    float dz = fxf(v->z) - g_cz;
    float vx = (dx * g_rx + dy * g_ry + dz * g_rz) * NDS_VSCALE;
    float vy = (dx * g_ux + dy * g_uy + dz * g_uz) * NDS_VSCALE;
    float vz = -(dx * g_fx + dy * g_fy + dz * g_fz) * NDS_VSCALE;
    float s = 0.08f + 0.92f * ((float)(v->shade > 15 ? 15u : v->shade) / 15.0f);
    u8 c = (u8)(s * 255.0f);
    glColor3b(c, c, c);
    glTexCoord2t16((t16)(v->u >> 12), (t16)(v->v >> 12));
    glVertex3v16(to_v16(vx), to_v16(vy), to_v16(vz));
}

static void nds_tri(const mw_vertex *a, const mw_vertex *b, const mw_vertex *c,
                    int texture, const mw_region *region)
{
    int id, fmt;
    int is_water = (texture == MW_TEX_WATER);

    if (!g_gx_ready || !a || !b || !c)
        return;
    if (region && region->maxx < region->minx)
        return;
    id = ensure_texture(texture);
    if (!id)
        return;

    fmt = POLY_CULL_NONE | POLY_FOG | POLY_ID(is_water ? 1 : 0) |
          POLY_ALPHA(is_water ? 22 : 31);
    if (fmt != g_cur_fmt) {
        glPolyFmt(fmt);
        g_cur_fmt = fmt;
    }
    if (g_cur_tex != id) {
        glBindTexture(0, id);
        g_cur_tex = id;
    }
    glBegin(GL_TRIANGLES);
    emit_vtx(a);
    emit_vtx(b);
    emit_vtx(c);
    glEnd();
}

static void nds_billboard(fx x, fx y, fx z, fx w, fx h,
                          int texture, u8 shade, u8 fog,
                          const mw_region *region)
{
    float dx = fxf(x) - g_cx;
    float dy = fxf(y) + fxf(h) * 0.5f - g_cy;
    float dz = fxf(z) - g_cz;
    float vx = (dx * g_rx + dy * g_ry + dz * g_rz) * NDS_VSCALE;
    float vy = (dx * g_ux + dy * g_uy + dz * g_uz) * NDS_VSCALE;
    float vz = -(dx * g_fx + dy * g_fy + dz * g_fz) * NDS_VSCALE;
    float hw = fxf(w) * 0.5f * NDS_VSCALE;
    float hh = fxf(h) * 0.5f * NDS_VSCALE;
    int id, fmt;
    u8 c = (u8)((0.08f + 0.92f * ((float)(shade > 15 ? 15u : shade) / 15.0f)) * 255.0f);
    t16 u1, v1;

    (void)fog;
    if (!g_gx_ready || vz >= -NDS_NEAR)
        return;
    if (region && region->maxx < region->minx)
        return;
    id = ensure_texture(texture);
    if (!id)
        return;
    fmt = POLY_CULL_NONE | POLY_FOG | POLY_ALPHA(31) | POLY_ID(2);
    if (fmt != g_cur_fmt) {
        glPolyFmt(fmt);
        g_cur_fmt = fmt;
    }
    if (g_cur_tex != id) {
        glBindTexture(0, id);
        g_cur_tex = id;
    }
    u1 = inttot16(g_tex_w[texture]);
    v1 = inttot16(g_tex_h[texture]);

    glBegin(GL_QUADS);
    glColor3b(c, c, c);
    glTexCoord2t16(0,  v1); glVertex3v16(to_v16(vx - hw), to_v16(vy - hh), to_v16(vz));
    glTexCoord2t16(u1, v1); glVertex3v16(to_v16(vx + hw), to_v16(vy - hh), to_v16(vz));
    glTexCoord2t16(u1, 0);  glVertex3v16(to_v16(vx + hw), to_v16(vy + hh), to_v16(vz));
    glTexCoord2t16(0,  0);  glVertex3v16(to_v16(vx - hw), to_v16(vy + hh), to_v16(vz));
    glEnd();
}

static void nds_end(void)
{
}

static const mw_render_backend k_nds_backend = {
    nds_begin,
    nds_set_region,
    nds_tri,
    nds_billboard,
    nds_end
};

int mw_nds_gx_init(void)
{
    if (g_gx_ready)
        return 1;
    build_palettes();

    videoSetMode(MODE_0_3D);
    vramSetBankA(VRAM_A_TEXTURE);
    vramSetBankB(VRAM_B_TEXTURE);
    vramSetBankE(VRAM_E_TEX_PALETTE);
    glInit();
    glClearColor(0, 0, 0, 31);
    glClearPolyID(63);
    glClearDepth(GL_MAX_DEPTH);
    glViewport(0, 0, 255, 191);
    glMaterialf(GL_AMBIENT, RGB15(31, 31, 31));
    glMaterialf(GL_DIFFUSE, RGB15(31, 31, 31));
    glMaterialf(GL_SPECULAR, RGB15(0, 0, 0));
    glMaterialf(GL_EMISSION, RGB15(0, 0, 0));
    memset(g_tex_id, 0, sizeof(g_tex_id));
    memset(g_tex_gen, 0, sizeof(g_tex_gen));
    g_hud_tex = 0;
    g_gx_ready = 1;
    return 1;
}

void mw_nds_gx_register(void)
{
    mw_render_set_backend(&k_nds_backend);
    mw_render_set_caps(MW_CAP_HARDWARE);
    mw_render_set_backend_name("NDS_GX_3D");
}

void mw_nds_gx_draw_hud(void)
{
    int y, x;
    if (!g_gx_ready)
        return;

    for (y = 0; y < MW_SCREEN_H; ++y) {
        const u8 *src = mw_fb + y * MW_SCREEN_W;
        u8 *dst = g_hud_buf + y * 512;
        for (x = 0; x < MW_SCREEN_W; ++x)
            dst[x] = g_hud_remap[src[x]];
    }
    DC_FlushRange(g_hud_buf, sizeof(g_hud_buf));

    if (!g_hud_tex)
        glGenTextures(1, &g_hud_tex);
    glBindTexture(0, g_hud_tex);
    glTexImage2D(0, 0, GL_RGB256, TEXTURE_SIZE_512, TEXTURE_SIZE_256, 0,
                 TEXGEN_TEXCOORD | GL_TEXTURE_COLOR0_TRANSPARENT, g_hud_buf);
    glColorTableEXT(0, 0, 256, 0, 0, g_pal_hud);

    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrthof32(0, inttof32(2), inttof32(2), 0,
               floattof32(-1.0f), floattof32(1.0f));
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
    glDisable(GL_FOG);
    glPolyFmt(POLY_ALPHA(31) | POLY_CULL_NONE | POLY_ID(62));

    glBegin(GL_QUADS);
    glColor3b(255, 255, 255);
    glTexCoord2t16(0, 0);
    glVertex3v16(0, 0, 0);
    glTexCoord2t16(inttot16(MW_SCREEN_W), 0);
    glVertex3v16(inttov16(2), 0, 0);
    glTexCoord2t16(inttot16(MW_SCREEN_W), inttot16(MW_SCREEN_H));
    glVertex3v16(inttov16(2), inttov16(2), 0);
    glTexCoord2t16(0, inttot16(MW_SCREEN_H));
    glVertex3v16(0, inttov16(2), 0);
    glEnd();
}

void mw_nds_gx_end_frame(void)
{
    if (!g_gx_ready)
        return;
    glFlush(0);
}

#endif /* MW_NDS_USE_LIBNDS */
