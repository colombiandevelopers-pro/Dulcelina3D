/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_gl.c - Backend OpenGL 1.x por hardware para MOTOR3D (Win32/WGL).
 *
 * Recibe las mismas primitivas que el rasterizador software:
 *   - triangulos texturizados con shade por vertice y niebla,
 *   - billboards con color-key,
 *   - regiones convexas de recorte (portales) via stencil,
 * y compone el HUD 8bpp como overlay con transparencia.
 *
 * No usa shaders ni extensiones obligatorias: funciona con OpenGL 1.1.
 */
#define WIN32_LEAN_AND_MEAN
#include <windows.h>
#include <GL/gl.h>
#include <GL/glext.h>

#include <math.h>
#include <string.h>
#include <stdio.h>
#include <stdlib.h>

#include "mw_gl.h"
#include "mw_render.h"
#include "mw_palette.h"
#include "mw_texture.h"
#include "mw_config.h"
#include "mw_math.h"
#include "mw_fixed.h"
#include "mw_model.h"

#ifndef GL_R8
#define GL_R8 0x8229
#endif
#ifndef GL_RED
#define GL_RED 0x1903
#endif
#ifndef GL_CLAMP_TO_EDGE
#define GL_CLAMP_TO_EDGE 0x812F
#endif
#ifndef GL_TEXTURE0
#define GL_TEXTURE0 0x84C0
#endif
#ifndef GL_TEXTURE1
#define GL_TEXTURE1 0x84C1
#endif

#ifndef APIENTRY
#define APIENTRY
#endif

typedef BOOL (APIENTRY *PFN_wglSwapIntervalEXT)(int);
typedef void (APIENTRY *PFN_glFogCoordf)(GLfloat);
typedef void (APIENTRY *PFN_glFogCoordPointer)(GLenum, GLsizei, const void *);

#ifndef GL_FOG_COORDINATE_SOURCE_EXT
#define GL_FOG_COORDINATE_SOURCE_EXT 0x8450
#define GL_FOG_COORDINATE_EXT        0x8451
#define GL_FRAGMENT_DEPTH_EXT        0x8452
#endif

static HWND   g_hwnd;
static HDC    g_dc;
static HGLRC  g_rc;
static int    g_ready;
static int    g_sw = MW_SCREEN_W * MW_WIN_SCALE;
static int    g_sh = MW_SCREEN_H * MW_WIN_SCALE;
static const char *g_renderer = "OpenGL";
static char   g_version[96];

static mw_camera g_cam;
static mw_vec3 g_cam_r, g_cam_u, g_cam_f;
static float g_proj_mat[16], g_view_mat[16], g_mvp_mat[16];

static GLuint g_tex_gl[MW_MAX_TEXTURES];
static u32    g_tex_gen[MW_MAX_TEXTURES];
static GLuint g_white_tex;
static GLuint g_hud_tex;
static int    g_hud_alloc;
static GLuint g_hud_idx_tex;
static int    g_hud_idx_alloc;
static GLuint g_pal_tex;
static int    g_pal_ready;
static GLuint g_bound_tex;
static int    g_alpha_test_on;
static int    g_stencil_on;
static int    g_scissor_on;

static u8  g_tex_rgba[256 * 256 * 4];
#define MW_HUD_TEX_W 512
#define MW_HUD_TEX_H 256
static u8  g_hud_rgba[MW_SCREEN_W * MW_SCREEN_H * 4];

/* Batch dinamico de triangulos y billboards agrupados por textura/alpha
 * (evita glBegin/glEnd, glBindTexture y cambios de shader por primitiva). */
#define MW_GL_BATCH_VERTS 3072
typedef struct {
    float x, y, z;
    float u, v;
    float r, g, b;
    float fog;
} gl_batch_vert;
static gl_batch_vert g_batch[MW_GL_BATCH_VERTS];
static int g_batch_count;
static int g_batch_tex = -1;
static int g_batch_alpha;
static mw_region g_batch_region;
static int g_batch_has_region;

static int  g_batch_ok;
static int  g_hud_ok;
static void batch_flush(void);
static int  batch_flush_gl3(GLuint id);
static int  compose_hud_gl3(void);
static void gl3_shutdown_resources(void);

#define MW_GL_STARS 220
static float g_star[MW_GL_STARS][3];
static u8    g_star_bright[MW_GL_STARS];

static mw_region g_region_cache;
static int g_region_valid;

/* Niebla por vertice (GL_EXT_fog_coord / GL 1.5): alinea OpenGL con el
 * atributo fog 0..15 que calcula el motor para cada vertice. */
static PFN_glFogCoordf g_fog_coord_fn;
static PFN_glFogCoordPointer g_fog_coord_ptr_fn;
static int g_fog_vtx;
static void (APIENTRY *p_glGenerateMipmap)(GLenum);

static void setup_fog(void);
static int inst_init(void);
static void *glget(const char *name);

static void bind_tex_cached(GLuint id)
{
    if (g_bound_tex != id) {
        glBindTexture(GL_TEXTURE_2D, id);
        g_bound_tex = id;
    }
}

static void set_alpha_test_cached(int on)
{
    if (g_alpha_test_on != on) {
        if (on) {
            glEnable(GL_ALPHA_TEST);
            glAlphaFunc(GL_GREATER, 0.01f);
        } else {
            glDisable(GL_ALPHA_TEST);
        }
        g_alpha_test_on = on;
    }
}

/* Agua por shader (definida mas abajo; se recolecta en gl_backend_tri). */
static int g_water_ok;
static int g_water_count;
static void water_add_tri(const mw_vertex *a, const mw_vertex *b,
                          const mw_vertex *c);
static void water_flush(void);
static void mat_mul4(float out[16], const float a[16], const float b[16]);

static float fxf(fx v)
{
    return (float)v * (1.0f / 65536.0f);
}

static void pal_color(u8 index, float out[3])
{
    u32 c = mw_pal_rgb[index];
    out[0] = (float)((c >> 16) & 0xFF) / 255.0f;
    out[1] = (float)((c >> 8) & 0xFF) / 255.0f;
    out[2] = (float)(c & 0xFF) / 255.0f;
}

/* Indice de paleta de la niebla: respeta el color por escena del nucleo
 * (mw_render_set_fog_color) para que GL y software mezclen al mismo color. */
static u8 fog_pal_index(int scene)
{
    u8 o = mw_render_fog_color();
    if (o)
        return o;
    return (scene == 2) ? MW_FOG_SPACE : MW_FOG_INDEX;
}

static void camera_basis(const mw_camera *cam, mw_vec3 *r, mw_vec3 *u,
                         mw_vec3 *f)
{
    if (cam->custom) {
        *r = cam->right;
        *u = cam->up;
        *f = cam->fwd;
        return;
    }
    {
        fx sy = fx_sin(cam->yaw);
        fx cy = fx_cos(cam->yaw);
        fx sp = fx_sin(cam->pitch);
        fx cp = fx_cos(cam->pitch);

        f->x = fx_mul(sy, cp);
        f->y = sp;
        f->z = fx_mul(cy, cp);
        r->x = cy; r->y = 0; r->z = -sy;
        u->x = -fx_mul(sp, sy);
        u->y = cp;
        u->z = -fx_mul(sp, cy);
    }
}

/* ------------------------------------------------------------------------- */
/* Texturas                                                                  */
/* ------------------------------------------------------------------------- */
static GLuint upload_texture(int index)
{
    const mw_texture *t;
    GLuint id;
    int x, y, w, h;

    if (index < 0 || index >= MW_MAX_TEXTURES)
        return g_white_tex;
    t = &mw_textures[index];
    if (!t->pixels || t->w == 0 || t->h == 0)
        return g_white_tex;

    if (g_tex_gl[index] == 0) {
        glGenTextures(1, &g_tex_gl[index]);
        g_tex_gen[index] = 0;
    }
    id = g_tex_gl[index];
    if (g_tex_gen[index] == t->generation)
        return id;

    w = t->w;
    h = t->h;
    if (w > 256) w = 256;
    if (h > 256) h = 256;
    for (y = 0; y < h; ++y) {
        for (x = 0; x < w; ++x) {
            u8 idx = t->pixels[y * t->w + x];
            u32 c = mw_pal_rgb[idx];
            u8 *d = &g_tex_rgba[(y * w + x) * 4];
            d[0] = (u8)((c >> 16) & 0xFF);
            d[1] = (u8)((c >> 8) & 0xFF);
            d[2] = (u8)(c & 0xFF);
            d[3] = (u8)((t->masked && idx == 0) ? 0 : 255);
        }
    }

    bind_tex_cached(id);
    if (!t->masked && p_glGenerateMipmap) {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER,
                        GL_NEAREST_MIPMAP_LINEAR);
    } else {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
    }
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_REPEAT);
    glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_REPEAT);
    glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, w, h, 0, GL_RGBA,
                 GL_UNSIGNED_BYTE, g_tex_rgba);
    if (!t->masked && p_glGenerateMipmap)
        p_glGenerateMipmap(GL_TEXTURE_2D);
    g_tex_gen[index] = t->generation;
    return id;
}

/* ------------------------------------------------------------------------- */
/* Camara / proyeccion                                                       */
/* ------------------------------------------------------------------------- */
static void set_3d_projection(void)
{
    mw_vec3 r, u, f;
    fx px = g_cam.x, py = g_cam.y, pz = g_cam.z;
    const float nearz = 1.0f;
    const float farz = 200000.0f;
    float focal = fxf(g_cam.focal);
    float halfw, halfh;
    GLfloat m[16];

    if (focal <= 1.0f)
        focal = (float)MW_FOCAL;

    halfw = nearz * ((float)MW_SCREEN_W * 0.5f) / focal;
    halfh = nearz * ((float)MW_SCREEN_H * 0.5f) / focal;

    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glFrustum(-halfw, halfw, -halfh, halfh, nearz, farz);
    glGetFloatv(GL_PROJECTION_MATRIX, g_proj_mat);

    r = g_cam_r; u = g_cam_u; f = g_cam_f;
    m[0]  = fxf(r.x); m[4]  = fxf(r.y); m[8]  = fxf(r.z);
    m[12] = -fxf(fx_mul(r.x, px) + fx_mul(r.y, py) + fx_mul(r.z, pz));
    m[1]  = fxf(u.x); m[5]  = fxf(u.y); m[9]  = fxf(u.z);
    m[13] = -fxf(fx_mul(u.x, px) + fx_mul(u.y, py) + fx_mul(u.z, pz));
    m[2]  = -fxf(f.x); m[6]  = -fxf(f.y); m[10] = -fxf(f.z);
    m[14] = fxf(fx_mul(f.x, px) + fx_mul(f.y, py) + fx_mul(f.z, pz));
    m[3] = 0.0f; m[7] = 0.0f; m[11] = 0.0f; m[15] = 1.0f;
    memcpy(g_view_mat, m, sizeof(g_view_mat));
    mat_mul4(g_mvp_mat, g_proj_mat, g_view_mat);

    glMatrixMode(GL_MODELVIEW);
    glLoadMatrixf(m);
}

static void set_ortho(void)
{
    glMatrixMode(GL_PROJECTION);
    glLoadIdentity();
    glOrtho(0.0, (double)MW_SCREEN_W, (double)MW_SCREEN_H, 0.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glLoadIdentity();
}

/* ------------------------------------------------------------------------- */
/* Cielo                                                                     */
/* ------------------------------------------------------------------------- */
static void draw_sky_gradient(void)
{
    float top[3], hor[3];
    fx sp = fx_sin(g_cam.pitch);
    fx cp = fx_cos(g_cam.pitch);
    float t, off, horizon;

    if (cp < (FX_ONE / 16))
        cp = FX_ONE / 16;
    t = (float)sp / (float)cp;
    if (t > 3.0f) t = 3.0f;
    if (t < -3.0f) t = -3.0f;
    off = fxf(g_cam.focal) * t;
    horizon = (float)MW_SCREEN_H * 0.5f + off;
    if (horizon < 0.0f) horizon = 0.0f;
    if (horizon > (float)MW_SCREEN_H) horizon = (float)MW_SCREEN_H;

    pal_color(MW_PAL_SKY(15), top);
    pal_color(MW_PAL_SKY(0), hor);

    glBegin(GL_QUADS);
    glColor3fv(top);
    glVertex2f(0.0f, 0.0f);
    glVertex2f((float)MW_SCREEN_W, 0.0f);
    glColor3fv(hor);
    glVertex2f((float)MW_SCREEN_W, horizon);
    glVertex2f(0.0f, horizon);

    glColor3fv(hor);
    glVertex2f(0.0f, horizon);
    glVertex2f((float)MW_SCREEN_W, horizon);
    glVertex2f((float)MW_SCREEN_W, (float)MW_SCREEN_H);
    glVertex2f(0.0f, (float)MW_SCREEN_H);
    glEnd();
}

static void draw_stars(void)
{
    mw_vec3 r, u, f;
    float focal = fxf(g_cam.focal);
    int i;

    camera_basis(&g_cam, &r, &u, &f);
    glPointSize(3.0f);
    glBegin(GL_POINTS);
    for (i = 0; i < MW_GL_STARS; ++i) {
        float vx = g_star[i][0] * fxf(r.x) + g_star[i][1] * fxf(r.y) +
                   g_star[i][2] * fxf(r.z);
        float vy = g_star[i][0] * fxf(u.x) + g_star[i][1] * fxf(u.y) +
                   g_star[i][2] * fxf(u.z);
        float vz = g_star[i][0] * fxf(f.x) + g_star[i][1] * fxf(f.y) +
                   g_star[i][2] * fxf(f.z);
        float sx, sy, c;
        if (vz <= 0.3f)
            continue;
        sx = (float)MW_SCREEN_W * 0.5f + vx * focal / vz;
        sy = (float)MW_SCREEN_H * 0.5f - vy * focal / vz;
        if (sx < 0.0f || sx >= (float)MW_SCREEN_W ||
            sy < 0.0f || sy >= (float)MW_SCREEN_H)
            continue;
        c = 0.35f + 0.65f * ((float)g_star_bright[i] / 15.0f);
        glColor3f(c, c, c);
        glVertex2f(sx, sy);
    }
    glEnd();
    glPointSize(1.0f);

    /* Sol: cuadrado con halo, en coordenadas de pantalla del motor. */
    {
        float vx = fxf(mw_sun_dir.x) * fxf(r.x) +
                   fxf(mw_sun_dir.y) * fxf(r.y) + fxf(mw_sun_dir.z) * fxf(r.z);
        float vy = fxf(mw_sun_dir.x) * fxf(u.x) +
                   fxf(mw_sun_dir.y) * fxf(u.y) + fxf(mw_sun_dir.z) * fxf(u.z);
        float vz = fxf(mw_sun_dir.x) * fxf(f.x) +
                   fxf(mw_sun_dir.y) * fxf(f.y) + fxf(mw_sun_dir.z) * fxf(f.z);
        if (vz > 0.1f) {
            float sx = (float)MW_SCREEN_W * 0.5f + vx * focal / vz;
            float sy = (float)MW_SCREEN_H * 0.5f - vy * focal / vz;
            float c[3];
            pal_color(MW_PAL_GRAY(14), c);
            glColor3fv(c);
            glBegin(GL_QUADS);
            glVertex2f(sx - 8.0f, sy - 8.0f);
            glVertex2f(sx + 8.0f, sy - 8.0f);
            glVertex2f(sx + 8.0f, sy + 8.0f);
            glVertex2f(sx - 8.0f, sy + 8.0f);
            glEnd();
        }
    }
}

static void draw_sky(void)
{
    glDisable(GL_DEPTH_TEST);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_FOG);
    glDisable(GL_BLEND);
    glDisable(GL_ALPHA_TEST);
    glDepthMask(GL_FALSE);
    set_ortho();

    if (g_cam.space) {
        float black[3] = {0.0f, 0.0f, 0.0f};
        glClearColor(black[0], black[1], black[2], 1.0f);
        glClear(GL_COLOR_BUFFER_BIT);
        draw_stars();
    } else {
        draw_sky_gradient();
    }

    glDepthMask(GL_TRUE);
}

/* ------------------------------------------------------------------------- */
/* Region convexa (portales) via stencil                                     */
/* ------------------------------------------------------------------------- */
static int region_same(const mw_region *a, const mw_region *b)
{
    int i;
    if (a->n != b->n || a->fullscreen != b->fullscreen)
        return 0;
    if (a->minx != b->minx || a->miny != b->miny ||
        a->maxx != b->maxx || a->maxy != b->maxy)
        return 0;
    for (i = 0; i < a->n; ++i)
        if (a->x[i] != b->x[i] || a->y[i] != b->y[i])
            return 0;
    return 1;
}

static void apply_scissor_region(const mw_region *r)
{
    int sx, ex, sy_top, ey_bot, sw, sh, sy;

    if (!r || r->fullscreen || r->maxx < r->minx || r->maxy < r->miny) {
        if (g_scissor_on) {
            glDisable(GL_SCISSOR_TEST);
            g_scissor_on = 0;
        }
        return;
    }
    sx = (r->minx * g_sw) / MW_SCREEN_W;
    ex = ((r->maxx + 1) * g_sw + MW_SCREEN_W - 1) / MW_SCREEN_W;
    sy_top = (r->miny * g_sh) / MW_SCREEN_H;
    ey_bot = ((r->maxy + 1) * g_sh + MW_SCREEN_H - 1) / MW_SCREEN_H;
    if (sx < 0) sx = 0;
    if (ex > g_sw) ex = g_sw;
    if (sy_top < 0) sy_top = 0;
    if (ey_bot > g_sh) ey_bot = g_sh;
    sw = ex - sx;
    sh = ey_bot - sy_top;
    sy = g_sh - ey_bot;
    if (sw <= 0 || sh <= 0) {
        sx = 0; sy = 0; sw = 0; sh = 0;
    }
    glEnable(GL_SCISSOR_TEST);
    glScissor(sx, sy, sw, sh);
    g_scissor_on = 1;
}

static void apply_region(const mw_region *r)
{
    int i;

    if (!r || r->fullscreen || r->maxx < r->minx || r->maxy < r->miny) {
        if (g_scissor_on) {
            glDisable(GL_SCISSOR_TEST);
            g_scissor_on = 0;
        }
        if (g_stencil_on) {
            glDisable(GL_STENCIL_TEST);
            g_stencil_on = 0;
        }
        return;
    }
    if (g_region_valid && region_same(r, &g_region_cache)) {
        if (!g_stencil_on) {
            glEnable(GL_STENCIL_TEST);
            glStencilFunc(GL_EQUAL, 1, 0xFF);
            glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
            g_stencil_on = 1;
        }
        apply_scissor_region(r);
        return;
    }
    g_region_cache = *r;
    g_region_valid = 1;

    if (g_scissor_on) {
        glDisable(GL_SCISSOR_TEST);
        g_scissor_on = 0;
    }
    glEnable(GL_STENCIL_TEST);
    g_stencil_on = 1;
    glStencilMask(0xFF);
    glClearStencil(0);
    glClear(GL_STENCIL_BUFFER_BIT);

    glStencilFunc(GL_ALWAYS, 1, 0xFF);
    glStencilOp(GL_KEEP, GL_KEEP, GL_REPLACE);
    glColorMask(GL_FALSE, GL_FALSE, GL_FALSE, GL_FALSE);
    glDepthMask(GL_FALSE);
    glDisable(GL_TEXTURE_2D);
    glDisable(GL_FOG);
    glDisable(GL_CULL_FACE);

    glMatrixMode(GL_PROJECTION);
    glPushMatrix();
    glLoadIdentity();
    glOrtho(0.0, (double)MW_SCREEN_W, (double)MW_SCREEN_H, 0.0, -1.0, 1.0);
    glMatrixMode(GL_MODELVIEW);
    glPushMatrix();
    glLoadIdentity();

    glBegin(GL_TRIANGLE_FAN);
    for (i = 0; i < r->n; ++i)
        glVertex2f(fxf(r->x[i]), fxf(r->y[i]));
    glEnd();

    glPopMatrix();
    glMatrixMode(GL_PROJECTION);
    glPopMatrix();
    glMatrixMode(GL_MODELVIEW);

    glColorMask(GL_TRUE, GL_TRUE, GL_TRUE, GL_TRUE);
    glDepthMask(GL_TRUE);
    glEnable(GL_TEXTURE_2D);
    setup_fog();

    glStencilFunc(GL_EQUAL, 1, 0xFF);
    glStencilOp(GL_KEEP, GL_KEEP, GL_KEEP);
    apply_scissor_region(r);
}

/* ------------------------------------------------------------------------- */
/* Niebla / estado 3D                                                        */
/* ------------------------------------------------------------------------- */
static void setup_fog(void)
{
    int scene = mw_render_env_scene();
    float c[3];

    g_fog_vtx = 0;

    if (mw_render_env_underwater()) {
        pal_color(MW_PAL_RAMP(MW_HUE_TEAL, 4), c);
        glEnable(GL_FOG);
        glFogi(GL_FOG_MODE, GL_LINEAR);
        glFogf(GL_FOG_START, 0.5f);
        glFogf(GL_FOG_END, 18.0f);
        glFogfv(GL_FOG_COLOR, c);
        if (g_fog_coord_fn)
            glFogi(GL_FOG_COORDINATE_SOURCE_EXT, GL_FRAGMENT_DEPTH_EXT);
        return;
    }

    if (g_fog_coord_fn) {
        /* El motor ya entrega fog 0..15 por vertice en todas las escenas
         * (terreno, planetas, streaming, particles...). El color depende de
         * la escena: atmosfera planetaria o niebla del horizonte. */
        pal_color(fog_pal_index(scene), c);
        glEnable(GL_FOG);
        glFogi(GL_FOG_MODE, GL_LINEAR);
        glFogf(GL_FOG_START, 0.0f);
        glFogf(GL_FOG_END, 1.0f);
        glFogfv(GL_FOG_COLOR, c);
        glFogi(GL_FOG_COORDINATE_SOURCE_EXT, GL_FOG_COORDINATE_EXT);
        g_fog_vtx = 1;
        return;
    }

    /* Sin extension de fog coord: niebla lineal por distancia aproximada. */
    if (scene == 0) {
        pal_color(fog_pal_index(scene), c);
        glEnable(GL_FOG);
        glFogi(GL_FOG_MODE, GL_LINEAR);
        glFogf(GL_FOG_START, 24.0f);
        glFogf(GL_FOG_END, 54.0f);
        glFogfv(GL_FOG_COLOR, c);
    } else if (scene == 2) {
        pal_color(fog_pal_index(scene), c);
        glEnable(GL_FOG);
        glFogi(GL_FOG_MODE, GL_LINEAR);
        glFogf(GL_FOG_START, 1.0f);
        glFogf(GL_FOG_END, 8.0f);
        glFogfv(GL_FOG_COLOR, c);
    } else {
        glDisable(GL_FOG);
    }
}

static void begin_3d(void)
{
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_TRUE);
    glEnable(GL_TEXTURE_2D);
    glDisable(GL_CULL_FACE);
    glDisable(GL_BLEND);
    glDisable(GL_ALPHA_TEST);
    glShadeModel(GL_SMOOTH);
    glDisable(GL_DITHER);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);
    set_3d_projection();
    setup_fog();
}

/* ------------------------------------------------------------------------- */
/* Backend                                                                   */
/* ------------------------------------------------------------------------- */
static void gl_backend_begin(const mw_camera *cam)
{
    g_cam = *cam;
    if (g_cam.focal <= 0)
        g_cam.focal = FX(MW_FOCAL);
    camera_basis(&g_cam, &g_cam_r, &g_cam_u, &g_cam_f);

    g_region_valid = 0;
    g_water_count = 0;
    g_batch_count = 0;
    g_batch_tex = -1;
    g_batch_alpha = 0;
    g_batch_has_region = 0;
    g_bound_tex = 0;
    g_alpha_test_on = 0;
    g_stencil_on = 0;
    g_scissor_on = 0;
    glViewport(0, 0, g_sw, g_sh);
    glDisable(GL_SCISSOR_TEST);
    glDisable(GL_STENCIL_TEST);
    glClearColor(0.0f, 0.0f, 0.0f, 1.0f);
    glClearDepth(1.0);
    glClear(GL_COLOR_BUFFER_BIT | GL_DEPTH_BUFFER_BIT | GL_STENCIL_BUFFER_BIT);

    draw_sky();
    begin_3d();
}

static void gl_backend_set_region(const mw_region *r)
{
    if (r && g_region_valid && region_same(r, &g_region_cache))
        return;
    batch_flush();
    g_region_valid = 0;
}

static void batch_flush(void)
{
    GLuint id;
    int i;

    if (g_batch_count <= 0 || g_batch_tex < 0) {
        g_batch_count = 0;
        return;
    }
    apply_region(g_batch_has_region ? &g_batch_region : MW_NULL);
    id = upload_texture(g_batch_tex);
    if (g_batch_ok && batch_flush_gl3(id)) {
        g_batch_count = 0;
        return;
    }
    bind_tex_cached(id);
    set_alpha_test_cached(g_batch_alpha);

    if (g_fog_vtx && g_fog_coord_ptr_fn) {
        glEnableClientState(GL_VERTEX_ARRAY);
        glEnableClientState(GL_TEXTURE_COORD_ARRAY);
        glEnableClientState(GL_COLOR_ARRAY);
        glEnableClientState(GL_FOG_COORDINATE_ARRAY_EXT);
        glVertexPointer(3, GL_FLOAT, (GLsizei)sizeof(gl_batch_vert),
                        &g_batch[0].x);
        glTexCoordPointer(2, GL_FLOAT, (GLsizei)sizeof(gl_batch_vert),
                          &g_batch[0].u);
        glColorPointer(3, GL_FLOAT, (GLsizei)sizeof(gl_batch_vert),
                       &g_batch[0].r);
        g_fog_coord_ptr_fn(GL_FLOAT, (GLsizei)sizeof(gl_batch_vert),
                           &g_batch[0].fog);
        glDrawArrays(GL_TRIANGLES, 0, g_batch_count);
        glDisableClientState(GL_FOG_COORDINATE_ARRAY_EXT);
        glDisableClientState(GL_COLOR_ARRAY);
        glDisableClientState(GL_TEXTURE_COORD_ARRAY);
        glDisableClientState(GL_VERTEX_ARRAY);
    } else {
        glBegin(GL_TRIANGLES);
        for (i = 0; i < g_batch_count; ++i) {
            const gl_batch_vert *bv = &g_batch[i];
            glColor3f(bv->r, bv->g, bv->b);
            glTexCoord2f(bv->u, bv->v);
            if (g_fog_vtx && g_fog_coord_fn)
                g_fog_coord_fn(bv->fog);
            glVertex3f(bv->x, bv->y, bv->z);
        }
        glEnd();
    }
    g_batch_count = 0;
}

static void gl_backend_tri(const mw_vertex *a, const mw_vertex *b,
                           const mw_vertex *c, int texture,
                           const mw_region *region)
{
    const mw_vertex *v[3];
    const mw_texture *t;
    float inv_w, inv_h;
    int i;

    if (region && region->maxx < region->minx)
        return;

    if (g_water_ok && texture == MW_TEX_WATER) {
        water_add_tri(a, b, c);
        return;
    }

    if (g_batch_count > 0) {
        int same_reg = ((!region && !g_batch_has_region) ||
                        (region && g_batch_has_region &&
                         region_same(region, &g_batch_region)));
        if (texture != g_batch_tex || g_batch_alpha != 0 || !same_reg ||
            g_batch_count + 3 > MW_GL_BATCH_VERTS) {
            batch_flush();
        }
    }

    g_batch_tex = texture;
    g_batch_alpha = 0;
    if (region) {
        g_batch_region = *region;
        g_batch_has_region = 1;
    } else {
        g_batch_has_region = 0;
    }

    t = &mw_textures[texture];
    inv_w = (t->w > 0) ? (1.0f / (float)t->w) : 1.0f;
    inv_h = (t->h > 0) ? (1.0f / (float)t->h) : 1.0f;

    v[0] = a; v[1] = b; v[2] = c;
    for (i = 0; i < 3; ++i) {
        gl_batch_vert *bv = &g_batch[g_batch_count++];
        float s = (v[i]->shade > 15 ? 15.0f : (float)v[i]->shade) / 15.0f;
        s = 0.08f + 0.92f * s;
        bv->x = fxf(v[i]->x);
        bv->y = fxf(v[i]->y);
        bv->z = fxf(v[i]->z);
        bv->u = fxf(v[i]->u) * inv_w;
        bv->v = fxf(v[i]->v) * inv_h;
        bv->r = s; bv->g = s; bv->b = s;
        bv->fog = (float)(v[i]->fog > 15 ? 15u : v[i]->fog) / 15.0f;
    }
}

static void gl_backend_billboard(fx x, fx y, fx z, fx w, fx h,
                                 int texture, u8 shade, u8 fog,
                                 const mw_region *region)
{
    float cx = fxf(x), cy = fxf(y) + fxf(h) * 0.5f, cz = fxf(z);
    float hw = fxf(w) * 0.5f, hh = fxf(h) * 0.5f;
    float rx, ry, rz, ux, uy, uz;
    float s, fg;
    float x0, y0, z0, x1, y1, z1, x2, y2, z2, x3, y3, z3;
    gl_batch_vert *bv;

    if (region && region->maxx < region->minx)
        return;

    if (g_batch_count > 0) {
        int same_reg = ((!region && !g_batch_has_region) ||
                        (region && g_batch_has_region &&
                         region_same(region, &g_batch_region)));
        if (texture != g_batch_tex || g_batch_alpha != 1 || !same_reg ||
            g_batch_count + 6 > MW_GL_BATCH_VERTS) {
            batch_flush();
        }
    }

    g_batch_tex = texture;
    g_batch_alpha = 1;
    if (region) {
        g_batch_region = *region;
        g_batch_has_region = 1;
    } else {
        g_batch_has_region = 0;
    }

    rx = fxf(g_cam_r.x); ry = fxf(g_cam_r.y); rz = fxf(g_cam_r.z);
    ux = fxf(g_cam_u.x); uy = fxf(g_cam_u.y); uz = fxf(g_cam_u.z);

    s = (shade > 15 ? 15.0f : (float)shade) / 15.0f;
    s = 0.08f + 0.92f * s;
    fg = (float)(fog > 15 ? 15u : fog) / 15.0f;

    x0 = cx - rx * hw - ux * hh; y0 = cy - ry * hw - uy * hh; z0 = cz - rz * hw - uz * hh;
    x1 = cx + rx * hw - ux * hh; y1 = cy + ry * hw - uy * hh; z1 = cz + rz * hw - uz * hh;
    x2 = cx + rx * hw + ux * hh; y2 = cy + ry * hw + uy * hh; z2 = cz + rz * hw + uz * hh;
    x3 = cx - rx * hw + ux * hh; y3 = cy - ry * hw + uy * hh; z3 = cz - rz * hw + uz * hh;

    /* Triangulo 0: inferior-izq, inferior-der, superior-der (v=1 abajo, v=0 arriba). */
    bv = &g_batch[g_batch_count++];
    bv->x = x0; bv->y = y0; bv->z = z0; bv->u = 0.0f; bv->v = 1.0f; bv->r = s; bv->g = s; bv->b = s; bv->fog = fg;
    bv = &g_batch[g_batch_count++];
    bv->x = x1; bv->y = y1; bv->z = z1; bv->u = 1.0f; bv->v = 1.0f; bv->r = s; bv->g = s; bv->b = s; bv->fog = fg;
    bv = &g_batch[g_batch_count++];
    bv->x = x2; bv->y = y2; bv->z = z2; bv->u = 1.0f; bv->v = 0.0f; bv->r = s; bv->g = s; bv->b = s; bv->fog = fg;
    /* Triangulo 1: inferior-izq, superior-der, superior-izq. */
    bv = &g_batch[g_batch_count++];
    bv->x = x0; bv->y = y0; bv->z = z0; bv->u = 0.0f; bv->v = 1.0f; bv->r = s; bv->g = s; bv->b = s; bv->fog = fg;
    bv = &g_batch[g_batch_count++];
    bv->x = x2; bv->y = y2; bv->z = z2; bv->u = 1.0f; bv->v = 0.0f; bv->r = s; bv->g = s; bv->b = s; bv->fog = fg;
    bv = &g_batch[g_batch_count++];
    bv->x = x3; bv->y = y3; bv->z = z3; bv->u = 0.0f; bv->v = 0.0f; bv->r = s; bv->g = s; bv->b = s; bv->fog = fg;
}

static void gl_backend_end(void)
{
    batch_flush();
    set_alpha_test_cached(0);
    if (g_scissor_on) {
        glDisable(GL_SCISSOR_TEST);
        g_scissor_on = 0;
    }
    if (g_stencil_on) {
        glDisable(GL_STENCIL_TEST);
        g_stencil_on = 0;
    }
}

static const mw_render_backend k_gl_backend = {
    gl_backend_begin,
    gl_backend_set_region,
    gl_backend_tri,
    gl_backend_billboard,
    gl_backend_end
};

/* ------------------------------------------------------------------------- */
/* Init / presentacion                                                       */
/* ------------------------------------------------------------------------- */
int mw_gl_init(void *hwnd, int vsync)
{
    HWND hw = (HWND)hwnd;
    PIXELFORMATDESCRIPTOR pfd;
    int pf;
    RECT rc;

    if (g_ready)
        return 1;

    g_hwnd = hw;
    g_dc = GetDC(hw);
    if (!g_dc)
        return 0;

    memset(&pfd, 0, sizeof(pfd));
    pfd.nSize = sizeof(pfd);
    pfd.nVersion = 1;
    pfd.dwFlags = PFD_DRAW_TO_WINDOW | PFD_SUPPORT_OPENGL | PFD_DOUBLEBUFFER;
    pfd.iPixelType = PFD_TYPE_RGBA;
    pfd.cColorBits = 32;
    pfd.cDepthBits = 24;
    pfd.cStencilBits = 8;
    pfd.iLayerType = PFD_MAIN_PLANE;

    pf = ChoosePixelFormat(g_dc, &pfd);
    if (!pf)
        goto fail;
    if (!SetPixelFormat(g_dc, pf, &pfd))
        goto fail;

    g_rc = wglCreateContext(g_dc);
    if (!g_rc)
        goto fail;
    if (!wglMakeCurrent(g_dc, g_rc))
        goto fail;

    mw_render_set_backend(&k_gl_backend);
    mw_render_set_caps(MW_CAP_HARDWARE);
    mw_render_set_backend_name("OPENGL");
    inst_init();
    *(void **)&g_fog_coord_fn = glget("glFogCoordfEXT");
    if (!g_fog_coord_fn)
        *(void **)&g_fog_coord_fn = glget("glFogCoordf");
    *(void **)&g_fog_coord_ptr_fn = glget("glFogCoordPointerEXT");
    if (!g_fog_coord_ptr_fn)
        *(void **)&g_fog_coord_ptr_fn = glget("glFogCoordPointer");
    *(void **)&p_glGenerateMipmap = glget("glGenerateMipmap");

    GetClientRect(hw, &rc);
    g_sw = rc.right > 0 ? rc.right : MW_SCREEN_W * MW_WIN_SCALE;
    g_sh = rc.bottom > 0 ? rc.bottom : MW_SCREEN_H * MW_WIN_SCALE;

    g_renderer = (const char *)glGetString(GL_RENDERER);
    if (!g_renderer)
        g_renderer = "OpenGL";
    {
        const char *v = (const char *)glGetString(GL_VERSION);
        snprintf(g_version, sizeof(g_version), "%s", v ? v : "GL 1.1");
    }

    glPixelStorei(GL_UNPACK_ALIGNMENT, 1);
    glDisable(GL_DITHER);
    glDisable(GL_CULL_FACE);
    glShadeModel(GL_SMOOTH);
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glEnable(GL_TEXTURE_2D);
    glTexEnvi(GL_TEXTURE_ENV, GL_TEXTURE_ENV_MODE, GL_MODULATE);

    glGenTextures(1, &g_white_tex);
    glBindTexture(GL_TEXTURE_2D, g_white_tex);
    {
        u8 white[4] = {255, 255, 255, 255};
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 1, 1, 0, GL_RGBA,
                     GL_UNSIGNED_BYTE, white);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
    }
    glGenTextures(1, &g_hud_tex);
    g_hud_alloc = 0;
    g_hud_idx_tex = 0;
    g_hud_idx_alloc = 0;
    g_pal_tex = 0;
    g_pal_ready = 0;
    g_bound_tex = 0;
    memset(g_tex_gl, 0, sizeof(g_tex_gl));
    memset(g_tex_gen, 0, sizeof(g_tex_gen));

    {
        const char *proc = (const char *)wglGetProcAddress("wglSwapIntervalEXT");
        if (proc) {
            PFN_wglSwapIntervalEXT fn = (PFN_wglSwapIntervalEXT)proc;
            fn(vsync ? 1 : 0);
        }
    }

    /* Estrellas deterministicas. */
    {
        u32 s = 0x9E3779B9u;
        int i;
        for (i = 0; i < MW_GL_STARS; ++i) {
            float vx, vy, vz, len;
            s = s * 1664525u + 1013904223u;
            vx = (float)(s & 0xFFFF) / 32768.0f - 1.0f;
            s = s * 1664525u + 1013904223u;
            vy = (float)(s & 0xFFFF) / 32768.0f - 1.0f;
            s = s * 1664525u + 1013904223u;
            vz = (float)(s & 0xFFFF) / 32768.0f - 1.0f;
            len = sqrtf(vx * vx + vy * vy + vz * vz);
            if (len < 0.2f) { vx = 1.0f; vy = 0.0f; vz = 0.0f; len = 1.0f; }
            g_star[i][0] = vx / len;
            g_star[i][1] = vy / len;
            g_star[i][2] = vz / len;
            g_star_bright[i] = (u8)(8 + (int)((s >> 8) % 7));
        }
    }

    g_ready = 1;
    return 1;

fail:
    if (g_rc) {
        wglMakeCurrent(MW_NULL, MW_NULL);
        wglDeleteContext(g_rc);
        g_rc = MW_NULL;
    }
    if (g_dc) {
        ReleaseDC(g_hwnd, g_dc);
        g_dc = MW_NULL;
    }
    return 0;
}

void mw_gl_shutdown(void)
{
    int i;
    if (!g_ready)
        return;
    mw_model_set_instance_backend(MW_NULL);
    mw_render_set_backend(MW_NULL);
    gl3_shutdown_resources();
    for (i = 0; i < MW_MAX_TEXTURES; ++i)
        if (g_tex_gl[i])
            glDeleteTextures(1, &g_tex_gl[i]);
    if (g_hud_tex)
        glDeleteTextures(1, &g_hud_tex);
    if (g_hud_idx_tex)
        glDeleteTextures(1, &g_hud_idx_tex);
    if (g_pal_tex)
        glDeleteTextures(1, &g_pal_tex);
    if (g_white_tex)
        glDeleteTextures(1, &g_white_tex);
    wglMakeCurrent(MW_NULL, MW_NULL);
    if (g_rc)
        wglDeleteContext(g_rc);
    if (g_dc)
        ReleaseDC(g_hwnd, g_dc);
    g_rc = MW_NULL;
    g_dc = MW_NULL;
    g_hwnd = MW_NULL;
    g_ready = 0;
}

int mw_gl_ready(void)
{
    return g_ready;
}

const char *mw_gl_renderer_name(void)
{
    return g_renderer;
}

const char *mw_gl_version(void)
{
    return g_version;
}

static void compose_hud(void)
{
    int x, y;

    glViewport(0, 0, g_sw, g_sh);
    if (g_scissor_on) {
        glDisable(GL_SCISSOR_TEST);
        g_scissor_on = 0;
    }

    if (mw_render_env_underwater()) {
        glDisable(GL_DEPTH_TEST);
        glDisable(GL_STENCIL_TEST);
        g_stencil_on = 0;
        glDisable(GL_FOG);
        glDisable(GL_TEXTURE_2D);
        glEnable(GL_BLEND);
        glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
        set_ortho();
        glColor4f(0.05f, 0.22f, 0.38f, 0.35f);
        glBegin(GL_QUADS);
        glVertex2f(0.0f, 0.0f);
        glVertex2f((float)MW_SCREEN_W, 0.0f);
        glVertex2f((float)MW_SCREEN_W, (float)MW_SCREEN_H);
        glVertex2f(0.0f, (float)MW_SCREEN_H);
        glEnd();
        glDisable(GL_BLEND);
        glColor4f(1.0f, 1.0f, 1.0f, 1.0f);
    }

    glDisable(GL_DEPTH_TEST);
    glDisable(GL_STENCIL_TEST);
    g_stencil_on = 0;
    glDisable(GL_FOG);
    glDisable(GL_BLEND);
    glDisable(GL_CULL_FACE);

    if (g_hud_ok && compose_hud_gl3())
        return;

    for (y = 0; y < MW_SCREEN_H; ++y) {
        const u8 *src = &mw_fb[y * MW_SCREEN_W];
        u8 *d = &g_hud_rgba[(size_t)y * MW_SCREEN_W * 4];
        for (x = 0; x < MW_SCREEN_W; ++x) {
            u8 idx = src[x];
            u32 c = mw_pal_rgb[idx];
            d[0] = (u8)((c >> 16) & 0xFF);
            d[1] = (u8)((c >> 8) & 0xFF);
            d[2] = (u8)(c & 0xFF);
            d[3] = (idx == MW_HUD_TRANSPARENT) ? 0 : 255;
            d += 4;
        }
    }

    glEnable(GL_TEXTURE_2D);
    bind_tex_cached(g_hud_tex);
    if (!g_hud_alloc) {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, MW_HUD_TEX_W, MW_HUD_TEX_H, 0,
                     GL_RGBA, GL_UNSIGNED_BYTE, MW_NULL);
        g_hud_alloc = 1;
    }
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, MW_SCREEN_W, MW_SCREEN_H,
                    GL_RGBA, GL_UNSIGNED_BYTE, g_hud_rgba);
    set_alpha_test_cached(1);
    glColor3f(1.0f, 1.0f, 1.0f);

    set_ortho();
    glBegin(GL_QUADS);
    glTexCoord2f(0.0f, 0.0f); glVertex2f(0.0f, 0.0f);
    glTexCoord2f((float)MW_SCREEN_W / (float)MW_HUD_TEX_W, 0.0f);
    glVertex2f((float)MW_SCREEN_W, 0.0f);
    glTexCoord2f((float)MW_SCREEN_W / (float)MW_HUD_TEX_W,
                 (float)MW_SCREEN_H / (float)MW_HUD_TEX_H);
    glVertex2f((float)MW_SCREEN_W, (float)MW_SCREEN_H);
    glTexCoord2f(0.0f, (float)MW_SCREEN_H / (float)MW_HUD_TEX_H);
    glVertex2f(0.0f, (float)MW_SCREEN_H);
    glEnd();
    set_alpha_test_cached(0);
}

void mw_gl_present(void)
{
    if (!g_ready)
        return;
    batch_flush();
    water_flush();
    compose_hud();
    SwapBuffers(g_dc);
}

int mw_gl_screenshot(const char *path)
{
    FILE *f;
    u8 *shot_rgb;
    int y;
    size_t need;

    if (!g_ready || !path)
        return 0;

    batch_flush();
    water_flush();
    compose_hud();
    glFinish();
    need = (size_t)g_sw * (size_t)g_sh * 3u;
    shot_rgb = (u8 *)malloc(need);
    if (!shot_rgb)
        return 0;
    glReadBuffer(GL_BACK);
    glReadPixels(0, 0, g_sw, g_sh, GL_RGB, GL_UNSIGNED_BYTE, shot_rgb);

    f = fopen(path, "wb");
    if (!f) {
        free(shot_rgb);
        return 0;
    }
    fprintf(f, "P6\n%d %d\n255\n", g_sw, g_sh);
    for (y = g_sh - 1; y >= 0; --y)
        fwrite(&shot_rgb[(size_t)y * (size_t)g_sw * 3u], 1,
               (size_t)g_sw * 3u, f);
    fclose(f);
    free(shot_rgb);
    return 1;
}

void mw_gl_redraw(void)
{
    if (g_ready && g_dc)
        SwapBuffers(g_dc);
}

/* ========================================================================= */
/* Instancing por hardware (OpenGL 3.3 compatibility + GLSL)                */
/* ========================================================================= */

#define GLX_MAJOR 0x2091
#define GLX_MINOR 0x2092
#define GLX_PROFILE 0x9126
#define GLX_COMPAT 0x2

typedef HGLRC (APIENTRY *PFN_wglCreateContextAttribs)(HDC, HGLRC, const int *);
typedef void (APIENTRY *PFN_glGenBuffers)(GLsizei, GLuint *);
typedef void (APIENTRY *PFN_glBindBuffer)(GLenum, GLuint);
typedef void (APIENTRY *PFN_glBufferData)(GLenum, GLsizeiptr, const void *, GLenum);
typedef void (APIENTRY *PFN_glDeleteBuffers)(GLsizei, const GLuint *);
typedef void (APIENTRY *PFN_glGenVertexArrays)(GLsizei, GLuint *);
typedef void (APIENTRY *PFN_glBindVertexArray)(GLuint);
typedef void (APIENTRY *PFN_glDeleteVertexArrays)(GLsizei, const GLuint *);
typedef void (APIENTRY *PFN_glEnableVertexAttribArray)(GLuint);
typedef void (APIENTRY *PFN_glVertexAttribPointer)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void *);
typedef void (APIENTRY *PFN_glVertexAttribDivisor)(GLuint, GLuint);
typedef void (APIENTRY *PFN_glDrawArraysInstanced)(GLenum, GLint, GLsizei, GLsizei);
typedef GLuint (APIENTRY *PFN_glCreateShader)(GLenum);
typedef void (APIENTRY *PFN_glShaderSource)(GLuint, GLsizei, const char *const *, const GLint *);
typedef void (APIENTRY *PFN_glCompileShader)(GLuint);
typedef void (APIENTRY *PFN_glGetShaderiv)(GLuint, GLenum, GLint *);
typedef void (APIENTRY *PFN_glGetShaderInfoLog)(GLuint, GLsizei, GLsizei *, char *);
typedef void (APIENTRY *PFN_glDeleteShader)(GLuint);
typedef GLuint (APIENTRY *PFN_glCreateProgram)(void);
typedef void (APIENTRY *PFN_glAttachShader)(GLuint, GLuint);
typedef void (APIENTRY *PFN_glLinkProgram)(GLuint);
typedef void (APIENTRY *PFN_glGetProgramiv)(GLuint, GLenum, GLint *);
typedef void (APIENTRY *PFN_glGetProgramInfoLog)(GLuint, GLsizei, GLsizei *, char *);
typedef void (APIENTRY *PFN_glUseProgram)(GLuint);
typedef GLint (APIENTRY *PFN_glGetUniformLocation)(GLuint, const char *);
typedef void (APIENTRY *PFN_glUniformMatrix4fv)(GLint, GLsizei, GLboolean, const GLfloat *);
typedef void (APIENTRY *PFN_glDeleteProgram)(GLuint);
typedef void (APIENTRY *PFN_glUniform1i)(GLint, GLint);
typedef void (APIENTRY *PFN_glUniform1f)(GLint, GLfloat);
typedef void (APIENTRY *PFN_glUniform4fv)(GLint, GLsizei, const GLfloat *);
typedef void (APIENTRY *PFN_glUniform3fv)(GLint, GLsizei, const GLfloat *);
typedef void (APIENTRY *PFN_glBindAttribLocation)(GLuint, GLuint, const char *);
typedef void (APIENTRY *PFN_glActiveTexture)(GLenum);
typedef void (APIENTRY *PFN_glGenerateMipmap)(GLenum);

static PFN_glGenBuffers p_glGenBuffers;
static PFN_glBindBuffer p_glBindBuffer;
static PFN_glBufferData p_glBufferData;
static PFN_glDeleteBuffers p_glDeleteBuffers;
static PFN_glGenVertexArrays p_glGenVertexArrays;
static PFN_glBindVertexArray p_glBindVertexArray;
static PFN_glDeleteVertexArrays p_glDeleteVertexArrays;
static PFN_glEnableVertexAttribArray p_glEnableVertexAttribArray;
static PFN_glVertexAttribPointer p_glVertexAttribPointer;
static PFN_glVertexAttribDivisor p_glVertexAttribDivisor;
static PFN_glDrawArraysInstanced p_glDrawArraysInstanced;
static PFN_glCreateShader p_glCreateShader;
static PFN_glShaderSource p_glShaderSource;
static PFN_glCompileShader p_glCompileShader;
static PFN_glGetShaderiv p_glGetShaderiv;
static PFN_glGetShaderInfoLog p_glGetShaderInfoLog;
static PFN_glDeleteShader p_glDeleteShader;
static PFN_glCreateProgram p_glCreateProgram;
static PFN_glAttachShader p_glAttachShader;
static PFN_glLinkProgram p_glLinkProgram;
static PFN_glGetProgramiv p_glGetProgramiv;
static PFN_glGetProgramInfoLog p_glGetProgramInfoLog;
static PFN_glDeleteProgram p_glDeleteProgram;
static PFN_glUseProgram p_glUseProgram;
static PFN_glGetUniformLocation p_glGetUniformLocation;
static PFN_glUniformMatrix4fv p_glUniformMatrix4fv;
static PFN_glUniform1i p_glUniform1i;
static PFN_glUniform1f p_glUniform1f;
static PFN_glUniform4fv p_glUniform4fv;
static PFN_glUniform3fv p_glUniform3fv;
static PFN_glBindAttribLocation p_glBindAttribLocation;
static PFN_glActiveTexture p_glActiveTexture;

static int g_inst_ok;
static GLuint g_inst_prog;
static GLuint g_inst_instance_vbo;
static GLint g_u_mvp, g_u_view, g_u_tex, g_u_fog_on, g_u_fog_start,
             g_u_fog_end, g_u_fog_color;

/* Batch shader GL 3.3 (triangulos opacos y billboards alpha-tested). */
static GLuint g_batch_prog, g_batch_vao, g_batch_vbo;
static GLint g_b_mvp, g_b_view, g_b_tex, g_b_fog_on, g_b_fog_start,
             g_b_fog_end, g_b_fog_depth, g_b_fog_color, g_b_alpha_test;

/* HUD shader GL 3.3: sube 8bpp raw (64 KB) + LUT paleta 256x1 RGBA. */
static GLuint g_hud_prog, g_hud_vao, g_hud_vbo;
static GLint g_h_idx, g_h_pal, g_h_trans;

/* Agua por shader */
static GLuint g_water_prog, g_water_vao, g_water_vbo;
static GLint g_w_mvp, g_w_view, g_w_tex, g_w_time, g_w_deep, g_w_shallow,
             g_w_under, g_w_fog_on, g_w_fog_start, g_w_fog_end, g_w_fog_color,
             g_w_sky, g_w_sun, g_w_campos, g_w_invtex;
#define MW_GL_WATER_VERTS 12288
#define MW_GL_WATER_STRIDE 7   /* pos(3) uv(2) fog(1) shade(1) */
static float g_water_data[MW_GL_WATER_VERTS * MW_GL_WATER_STRIDE];

#define MW_GL_INST_CACHE 48
typedef struct {
    const mw_model_asset *model;
    int frame;
    int texture;
    GLuint vao;
    GLuint vbo;
    int verts;
    u32 stamp;
} inst_mesh_cache;

static inst_mesh_cache g_inst_cache[MW_GL_INST_CACHE];
static u32 g_inst_stamp;

static void *glget(const char *name)
{
    return (void *)wglGetProcAddress(name);
}

static int inst_load(void)
{
    int ok = 1;
#define LOAD(field, type, name) \
    field = (type)glget(name); if (!field) ok = 0
    LOAD(p_glGenBuffers, PFN_glGenBuffers, "glGenBuffers");
    LOAD(p_glBindBuffer, PFN_glBindBuffer, "glBindBuffer");
    LOAD(p_glBufferData, PFN_glBufferData, "glBufferData");
    LOAD(p_glDeleteBuffers, PFN_glDeleteBuffers, "glDeleteBuffers");
    LOAD(p_glGenVertexArrays, PFN_glGenVertexArrays, "glGenVertexArrays");
    LOAD(p_glBindVertexArray, PFN_glBindVertexArray, "glBindVertexArray");
    LOAD(p_glDeleteVertexArrays, PFN_glDeleteVertexArrays, "glDeleteVertexArrays");
    LOAD(p_glEnableVertexAttribArray, PFN_glEnableVertexAttribArray, "glEnableVertexAttribArray");
    LOAD(p_glVertexAttribPointer, PFN_glVertexAttribPointer, "glVertexAttribPointer");
    LOAD(p_glVertexAttribDivisor, PFN_glVertexAttribDivisor, "glVertexAttribDivisor");
    LOAD(p_glDrawArraysInstanced, PFN_glDrawArraysInstanced, "glDrawArraysInstanced");
    LOAD(p_glCreateShader, PFN_glCreateShader, "glCreateShader");
    LOAD(p_glShaderSource, PFN_glShaderSource, "glShaderSource");
    LOAD(p_glCompileShader, PFN_glCompileShader, "glCompileShader");
    LOAD(p_glGetShaderiv, PFN_glGetShaderiv, "glGetShaderiv");
    LOAD(p_glGetShaderInfoLog, PFN_glGetShaderInfoLog, "glGetShaderInfoLog");
    LOAD(p_glDeleteShader, PFN_glDeleteShader, "glDeleteShader");
    LOAD(p_glCreateProgram, PFN_glCreateProgram, "glCreateProgram");
    LOAD(p_glAttachShader, PFN_glAttachShader, "glAttachShader");
    LOAD(p_glLinkProgram, PFN_glLinkProgram, "glLinkProgram");
    LOAD(p_glGetProgramiv, PFN_glGetProgramiv, "glGetProgramiv");
    LOAD(p_glGetProgramInfoLog, PFN_glGetProgramInfoLog, "glGetProgramInfoLog");
    LOAD(p_glUseProgram, PFN_glUseProgram, "glUseProgram");
    p_glDeleteProgram = (PFN_glDeleteProgram)glget("glDeleteProgram");
    LOAD(p_glGetUniformLocation, PFN_glGetUniformLocation, "glGetUniformLocation");
    LOAD(p_glUniformMatrix4fv, PFN_glUniformMatrix4fv, "glUniformMatrix4fv");
    LOAD(p_glUniform1i, PFN_glUniform1i, "glUniform1i");
    LOAD(p_glUniform1f, PFN_glUniform1f, "glUniform1f");
    LOAD(p_glUniform4fv, PFN_glUniform4fv, "glUniform4fv");
    LOAD(p_glUniform3fv, PFN_glUniform3fv, "glUniform3fv");
    LOAD(p_glBindAttribLocation, PFN_glBindAttribLocation, "glBindAttribLocation");
    LOAD(p_glActiveTexture, PFN_glActiveTexture, "glActiveTexture");
#undef LOAD
    return ok;
}

static GLuint compile_shader(GLenum type, const char *src)
{
    GLuint s = p_glCreateShader(type);
    GLint ok = 0;

    if (!s)
        return 0;
    p_glShaderSource(s, 1, &src, MW_NULL);
    p_glCompileShader(s);
    p_glGetShaderiv(s, GL_COMPILE_STATUS, &ok);
    if (!ok) {
        char log[512];
        p_glGetShaderInfoLog(s, sizeof(log), MW_NULL, log);
        OutputDebugStringA(log);
        p_glDeleteShader(s);
        return 0;
    }
    return s;
}

static int inst_shader_init(void)
{
    static const char *vs =
        "#version 330 compatibility\n"
        "uniform mat4 uMVP;\n"
        "uniform mat4 uView;\n"
        "layout(location=0) in vec3 aPos;\n"
        "layout(location=1) in vec2 aUV;\n"
        "layout(location=2) in float aShade;\n"
        "layout(location=3) in mat4 aModel;\n"
        "out vec2 vUV;\n"
        "out float vShade;\n"
        "out float vDepth;\n"
        "void main() {\n"
        "  vec4 wp = aModel * vec4(aPos, 1.0);\n"
        "  vUV = aUV; vShade = aShade;\n"
        "  vDepth = -(uView * wp).z;\n"
        "  gl_Position = uMVP * wp;\n"
        "}\n";
    static const char *fs =
        "#version 330 compatibility\n"
        "uniform sampler2D uTex;\n"
        "uniform float uFogOn;\n"
        "uniform float uFogStart;\n"
        "uniform float uFogEnd;\n"
        "uniform vec4 uFogColor;\n"
        "in vec2 vUV;\n"
        "in float vShade;\n"
        "in float vDepth;\n"
        "out vec4 fragColor;\n"
        "void main() {\n"
        "  vec4 c = texture(uTex, vUV);\n"
        "  float s = 0.08 + 0.92 * (vShade / 15.0);\n"
        "  c.rgb *= s;\n"
        "  if (uFogOn > 0.5) {\n"
        "    float f = clamp((vDepth - uFogStart) /\n"
        "                    max(0.001, uFogEnd - uFogStart), 0.0, 1.0);\n"
        "    c.rgb = mix(c.rgb, uFogColor.rgb, f);\n"
        "  }\n"
        "  fragColor = vec4(c.rgb, 1.0);\n"
        "}\n";
    GLuint v, f, p;
    GLint ok = 0;

    v = compile_shader(GL_VERTEX_SHADER, vs);
    f = compile_shader(GL_FRAGMENT_SHADER, fs);
    if (!v || !f)
        return 0;
    p = p_glCreateProgram();
    p_glAttachShader(p, v);
    p_glAttachShader(p, f);
    p_glBindAttribLocation(p, 0, "aPos");
    p_glBindAttribLocation(p, 1, "aUV");
    p_glBindAttribLocation(p, 2, "aShade");
    p_glBindAttribLocation(p, 3, "aModel");
    p_glLinkProgram(p);
    p_glGetProgramiv(p, GL_LINK_STATUS, &ok);
    p_glDeleteShader(v);
    p_glDeleteShader(f);
    if (!ok)
        return 0;
    g_inst_prog = p;
    g_u_mvp = p_glGetUniformLocation(p, "uMVP");
    g_u_view = p_glGetUniformLocation(p, "uView");
    g_u_tex = p_glGetUniformLocation(p, "uTex");
    g_u_fog_on = p_glGetUniformLocation(p, "uFogOn");
    g_u_fog_start = p_glGetUniformLocation(p, "uFogStart");
    g_u_fog_end = p_glGetUniformLocation(p, "uFogEnd");
    g_u_fog_color = p_glGetUniformLocation(p, "uFogColor");
    p_glGenBuffers(1, &g_inst_instance_vbo);
    return 1;
}

static int batch_shader_init(void)
{
    static const char *vs =
        "#version 330 compatibility\n"
        "uniform mat4 uMVP;\n"
        "uniform mat4 uView;\n"
        "layout(location=0) in vec3 aPos;\n"
        "layout(location=1) in vec2 aUV;\n"
        "layout(location=2) in vec3 aCol;\n"
        "layout(location=3) in float aFog;\n"
        "out vec2 vUV;\n"
        "out vec3 vCol;\n"
        "out float vFog;\n"
        "out float vDepth;\n"
        "void main() {\n"
        "  vec4 wp = vec4(aPos, 1.0);\n"
        "  vUV = aUV;\n"
        "  vCol = aCol;\n"
        "  vFog = aFog;\n"
        "  vDepth = -(uView * wp).z;\n"
        "  gl_Position = uMVP * wp;\n"
        "}\n";
    static const char *fs =
        "#version 330 compatibility\n"
        "uniform sampler2D uTex;\n"
        "uniform float uFogOn;\n"
        "uniform float uFogStart;\n"
        "uniform float uFogEnd;\n"
        "uniform float uFogDepth;\n"
        "uniform vec4 uFogColor;\n"
        "uniform float uAlphaTest;\n"
        "in vec2 vUV;\n"
        "in vec3 vCol;\n"
        "in float vFog;\n"
        "in float vDepth;\n"
        "out vec4 fragColor;\n"
        "void main() {\n"
        "  vec4 c = texture(uTex, vUV);\n"
        "  if (uAlphaTest > 0.5 && c.a <= 0.01)\n"
        "    discard;\n"
        "  vec3 col = c.rgb * vCol;\n"
        "  if (uFogOn > 0.5) {\n"
        "    float f = (uFogDepth > 0.5)\n"
        "      ? clamp((vDepth - uFogStart) / max(0.001, uFogEnd - uFogStart), 0.0, 1.0)\n"
        "      : clamp(vFog, 0.0, 1.0);\n"
        "    col = mix(col, uFogColor.rgb, f);\n"
        "  }\n"
        "  fragColor = vec4(col, 1.0);\n"
        "}\n";
    GLuint v, f, p;
    GLint ok = 0;

    v = compile_shader(GL_VERTEX_SHADER, vs);
    f = compile_shader(GL_FRAGMENT_SHADER, fs);
    if (!v || !f)
        return 0;
    p = p_glCreateProgram();
    p_glAttachShader(p, v);
    p_glAttachShader(p, f);
    p_glLinkProgram(p);
    p_glGetProgramiv(p, GL_LINK_STATUS, &ok);
    p_glDeleteShader(v);
    p_glDeleteShader(f);
    if (!ok)
        return 0;
    g_batch_prog = p;
    g_b_mvp = p_glGetUniformLocation(p, "uMVP");
    g_b_view = p_glGetUniformLocation(p, "uView");
    g_b_tex = p_glGetUniformLocation(p, "uTex");
    g_b_fog_on = p_glGetUniformLocation(p, "uFogOn");
    g_b_fog_start = p_glGetUniformLocation(p, "uFogStart");
    g_b_fog_end = p_glGetUniformLocation(p, "uFogEnd");
    g_b_fog_depth = p_glGetUniformLocation(p, "uFogDepth");
    g_b_fog_color = p_glGetUniformLocation(p, "uFogColor");
    g_b_alpha_test = p_glGetUniformLocation(p, "uAlphaTest");

    p_glGenVertexArrays(1, &g_batch_vao);
    p_glGenBuffers(1, &g_batch_vbo);
    p_glBindVertexArray(g_batch_vao);
    p_glBindBuffer(GL_ARRAY_BUFFER, g_batch_vbo);
    p_glEnableVertexAttribArray(0);
    p_glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE,
                            (GLsizei)sizeof(gl_batch_vert), (const void *)0);
    p_glEnableVertexAttribArray(1);
    p_glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE,
                            (GLsizei)sizeof(gl_batch_vert),
                            (const void *)(3 * sizeof(float)));
    p_glEnableVertexAttribArray(2);
    p_glVertexAttribPointer(2, 3, GL_FLOAT, GL_FALSE,
                            (GLsizei)sizeof(gl_batch_vert),
                            (const void *)(5 * sizeof(float)));
    p_glEnableVertexAttribArray(3);
    p_glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE,
                            (GLsizei)sizeof(gl_batch_vert),
                            (const void *)(8 * sizeof(float)));
    p_glBindBuffer(GL_ARRAY_BUFFER, 0);
    p_glBindVertexArray(0);
    return 1;
}

static int batch_flush_gl3(GLuint id)
{
    int scene = mw_render_env_scene();
    int under = mw_render_env_underwater();
    float fogc[3], fc[4];

    if (!g_batch_prog || !g_batch_vao || !g_batch_vbo)
        return 0;

    p_glUseProgram(g_batch_prog);
    p_glUniformMatrix4fv(g_b_mvp, 1, GL_FALSE, g_mvp_mat);
    p_glUniformMatrix4fv(g_b_view, 1, GL_FALSE, g_view_mat);
    p_glUniform1i(g_b_tex, 0);
    p_glUniform1f(g_b_alpha_test, g_batch_alpha ? 1.0f : 0.0f);
    if (under) {
        pal_color(MW_PAL_RAMP(MW_HUE_TEAL, 4), fogc);
        p_glUniform1f(g_b_fog_on, 1.0f);
        p_glUniform1f(g_b_fog_depth, 1.0f);
        p_glUniform1f(g_b_fog_start, 0.5f);
        p_glUniform1f(g_b_fog_end, 18.0f);
    } else {
        pal_color(fog_pal_index(scene), fogc);
        p_glUniform1f(g_b_fog_on, 1.0f);
        p_glUniform1f(g_b_fog_depth, 0.0f);
        p_glUniform1f(g_b_fog_start, 0.0f);
        p_glUniform1f(g_b_fog_end, 1.0f);
    }
    fc[0] = fogc[0]; fc[1] = fogc[1]; fc[2] = fogc[2]; fc[3] = 1.0f;
    p_glUniform4fv(g_b_fog_color, 1, fc);

    p_glActiveTexture(GL_TEXTURE0);
    bind_tex_cached(id);
    set_alpha_test_cached(0);

    p_glBindVertexArray(g_batch_vao);
    p_glBindBuffer(GL_ARRAY_BUFFER, g_batch_vbo);
    p_glBufferData(GL_ARRAY_BUFFER,
                   (GLsizeiptr)g_batch_count * (GLsizeiptr)sizeof(gl_batch_vert),
                   MW_NULL, GL_STREAM_DRAW);
    p_glBufferData(GL_ARRAY_BUFFER,
                   (GLsizeiptr)g_batch_count * (GLsizeiptr)sizeof(gl_batch_vert),
                   g_batch, GL_STREAM_DRAW);
    glDrawArrays(GL_TRIANGLES, 0, g_batch_count);
    p_glBindBuffer(GL_ARRAY_BUFFER, 0);
    p_glBindVertexArray(0);
    p_glUseProgram(0);
    return 1;
}

static int hud_shader_init(void)
{
    static const char *vs =
        "#version 330 compatibility\n"
        "layout(location=0) in vec2 aPos;\n"
        "layout(location=1) in vec2 aUV;\n"
        "out vec2 vUV;\n"
        "void main() {\n"
        "  vUV = aUV;\n"
        "  gl_Position = vec4(aPos, 0.0, 1.0);\n"
        "}\n";
    static const char *fs =
        "#version 330 compatibility\n"
        "uniform sampler2D uIdxTex;\n"
        "uniform sampler2D uPalTex;\n"
        "uniform int uTrans;\n"
        "in vec2 vUV;\n"
        "out vec4 fragColor;\n"
        "void main() {\n"
        "  int idx = int(texture(uIdxTex, vUV).r * 255.0 + 0.5);\n"
        "  if (idx == uTrans)\n"
        "    discard;\n"
        "  fragColor = vec4(texture(uPalTex, vec2((float(idx) + 0.5) / 256.0, 0.5)).rgb, 1.0);\n"
        "}\n";
    static const float quad[6 * 4] = {
        -1.0f,  1.0f, 0.0f, 0.0f,
         1.0f,  1.0f, 1.0f, 0.0f,
         1.0f, -1.0f, 1.0f, 1.0f,
        -1.0f,  1.0f, 0.0f, 0.0f,
         1.0f, -1.0f, 1.0f, 1.0f,
        -1.0f, -1.0f, 0.0f, 1.0f
    };
    GLuint v, f, p;
    GLint ok = 0;

    v = compile_shader(GL_VERTEX_SHADER, vs);
    f = compile_shader(GL_FRAGMENT_SHADER, fs);
    if (!v || !f)
        return 0;
    p = p_glCreateProgram();
    p_glAttachShader(p, v);
    p_glAttachShader(p, f);
    p_glLinkProgram(p);
    p_glGetProgramiv(p, GL_LINK_STATUS, &ok);
    p_glDeleteShader(v);
    p_glDeleteShader(f);
    if (!ok)
        return 0;
    g_hud_prog = p;
    g_h_idx = p_glGetUniformLocation(p, "uIdxTex");
    g_h_pal = p_glGetUniformLocation(p, "uPalTex");
    g_h_trans = p_glGetUniformLocation(p, "uTrans");

    p_glGenVertexArrays(1, &g_hud_vao);
    p_glGenBuffers(1, &g_hud_vbo);
    p_glBindVertexArray(g_hud_vao);
    p_glBindBuffer(GL_ARRAY_BUFFER, g_hud_vbo);
    p_glBufferData(GL_ARRAY_BUFFER, sizeof(quad), quad, GL_STATIC_DRAW);
    p_glEnableVertexAttribArray(0);
    p_glVertexAttribPointer(0, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float),
                            (const void *)0);
    p_glEnableVertexAttribArray(1);
    p_glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 4 * sizeof(float),
                            (const void *)(2 * sizeof(float)));
    p_glBindBuffer(GL_ARRAY_BUFFER, 0);
    p_glBindVertexArray(0);
    return 1;
}

static int compose_hud_gl3(void)
{
    if (!g_hud_prog || !g_hud_vao)
        return 0;

    if (!g_pal_tex) {
        glGenTextures(1, &g_pal_tex);
        g_pal_ready = 0;
    }
    if (!g_pal_ready) {
        u8 pal_rgba[256 * 4];
        int i;
        for (i = 0; i < 256; ++i) {
            u32 c = mw_pal_rgb[i];
            pal_rgba[i * 4 + 0] = (u8)((c >> 16) & 0xFFu);
            pal_rgba[i * 4 + 1] = (u8)((c >> 8) & 0xFFu);
            pal_rgba[i * 4 + 2] = (u8)(c & 0xFFu);
            pal_rgba[i * 4 + 3] = (i == MW_HUD_TRANSPARENT) ? 0u : 255u;
        }
        p_glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, g_pal_tex);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA, 256, 1, 0, GL_RGBA,
                     GL_UNSIGNED_BYTE, pal_rgba);
        g_pal_ready = 1;
    } else {
        p_glActiveTexture(GL_TEXTURE1);
        glBindTexture(GL_TEXTURE_2D, g_pal_tex);
    }

    if (!g_hud_idx_tex) {
        glGenTextures(1, &g_hud_idx_tex);
        g_hud_idx_alloc = 0;
    }
    p_glActiveTexture(GL_TEXTURE0);
    glBindTexture(GL_TEXTURE_2D, g_hud_idx_tex);
    g_bound_tex = g_hud_idx_tex;
    if (!g_hud_idx_alloc) {
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MIN_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_MAG_FILTER, GL_NEAREST);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_S, GL_CLAMP_TO_EDGE);
        glTexParameteri(GL_TEXTURE_2D, GL_TEXTURE_WRAP_T, GL_CLAMP_TO_EDGE);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_R8, MW_SCREEN_W, MW_SCREEN_H, 0,
                     GL_RED, GL_UNSIGNED_BYTE, MW_NULL);
        g_hud_idx_alloc = 1;
    }
    glTexSubImage2D(GL_TEXTURE_2D, 0, 0, 0, MW_SCREEN_W, MW_SCREEN_H,
                    GL_RED, GL_UNSIGNED_BYTE, mw_fb);

    set_alpha_test_cached(0);
    p_glUseProgram(g_hud_prog);
    p_glUniform1i(g_h_idx, 0);
    p_glUniform1i(g_h_pal, 1);
    p_glUniform1i(g_h_trans, (int)MW_HUD_TRANSPARENT);
    p_glBindVertexArray(g_hud_vao);
    glDrawArrays(GL_TRIANGLES, 0, 6);
    p_glBindVertexArray(0);
    p_glUseProgram(0);
    p_glActiveTexture(GL_TEXTURE0);
    return 1;
}

static int water_shader_init(void)
{    static const char *vs =
        "#version 330 compatibility\n"
        "uniform mat4 uMVP;\n"
        "uniform mat4 uView;\n"
        "uniform float uTime;\n"
        "uniform float uUnder;\n"
        "layout(location=0) in vec3 aPos;\n"
        "layout(location=1) in vec2 aUV;\n"
        "layout(location=2) in float aFog;\n"
        "layout(location=3) in float aShade;\n"
        "out vec2 vUV;\n"
        "out vec3 vWorld;\n"
        "out float vDepth;\n"
        "out float vFog;\n"
        "out float vShade;\n"
        "void main() {\n"
        "  vUV = aUV;\n"
        "  vFog = aFog;\n"
        "  vShade = aShade;\n"
        "  vec3 wp = aPos;\n"
        "  wp.y += (sin(wp.x * 0.9 + uTime * 1.6) * 0.06\n"
        "         + cos(wp.z * 1.1 + uTime * 1.3) * 0.06) * step(0.5, uUnder);\n"
        "  vWorld = wp;\n"
        "  vec4 wv = vec4(wp, 1.0);\n"
        "  vDepth = -(uView * wv).z;\n"
        "  gl_Position = uMVP * wv;\n"
        "}\n";
    static const char *fs =
        "#version 330 compatibility\n"
        "uniform sampler2D uTex;\n"
        "uniform float uTime;\n"
        "uniform vec3 uDeep;\n"
        "uniform vec3 uShallow;\n"
        "uniform vec3 uSky;\n"
        "uniform vec3 uSun;\n"
        "uniform vec3 uCamPos;\n"
        "uniform float uUnder;\n"
        "uniform float uFogOn;\n"
        "uniform float uFogStart;\n"
        "uniform float uFogEnd;\n"
        "uniform vec4 uFogColor;\n"
        "uniform vec3 uInvTex;\n"
        "in vec2 vUV;\n"
        "in vec3 vWorld;\n"
        "in float vDepth;\n"
        "in float vFog;\n"
        "in float vShade;\n"
        "out vec4 fragColor;\n"
        "void main() {\n"
        /* Sobre la superficie: mismo resultado que el rasterizador software
         * (textura de paleta x shade, mezcla 50 % como su tramado Bayer
         * drow < 32, niebla por vertice). Paridad SW/GL: scripts/parity.ps1 */
        "  if (uUnder < 0.5) {\n"
        "    vec3 base = texture(uTex, vUV * uInvTex.xy).rgb * vShade;\n"
        "    if (uFogOn > 0.5)\n"
        "      base = mix(base, uFogColor.rgb, vFog);\n"
        "    fragColor = vec4(base, 0.5);\n"
        "    return;\n"
        "  }\n"
        "  vec2 uv1 = vUV * (1.0 / 64.0) + vec2(uTime * 0.015, uTime * 0.010);\n"
        "  vec2 uv2 = vUV * (1.0 / 32.0) - vec2(uTime * 0.011, uTime * 0.017);\n"
        "  float w1 = texture(uTex, uv1).r;\n"
        "  float w2 = texture(uTex, uv2).r;\n"
        "  float w = w1 * 0.65 + w2 * 0.35;\n"
        "  vec3 V = normalize(uCamPos - vWorld);\n"
        "  float fres = pow(1.0 - clamp(abs(V.y), 0.0, 1.0), 3.0);\n"
        "  float ripple = 0.5 + 0.5 * sin(uTime * 1.7 +\n"
        "                                vWorld.x * 0.35 + vWorld.z * 0.27);\n"
        "  vec3 col = mix(uDeep, uShallow,\n"
        "                 clamp(w * 1.4 + ripple * 0.2, 0.0, 1.0));\n"
        "  col = mix(col, uSky, fres * 0.45);\n"
        "  vec3 N = vec3(0.0, 1.0, 0.0);\n"
        "  vec3 H = normalize(uSun + V);\n"
        "  float spec = pow(max(dot(N, H), 0.0), 48.0);\n"
        "  float glint = smoothstep(0.55, 1.0, w) * (0.4 + 0.6 * ripple);\n"
        "  col += vec3(1.0, 0.98, 0.9) * spec * glint * 0.9;\n"
        "  if (uUnder > 0.5)\n"
        "    col = mix(col, vec3(0.02, 0.12, 0.20), 0.55);\n"
        "  float fogAmt = vFog;\n"
        "  if (uUnder > 0.5)\n"
        "    fogAmt = clamp((vDepth - uFogStart) /\n"
        "                   max(0.001, uFogEnd - uFogStart), 0.0, 1.0);\n"
        "  if (uFogOn > 0.5)\n"
        "    col = mix(col, uFogColor.rgb, fogAmt);\n"
        "  fragColor = vec4(col, uUnder > 0.5 ? 0.92 : 0.78);\n"
        "}\n";
    GLuint v, f, p;
    GLint ok = 0;

    v = compile_shader(GL_VERTEX_SHADER, vs);
    f = compile_shader(GL_FRAGMENT_SHADER, fs);
    if (!v || !f)
        return 0;
    p = p_glCreateProgram();
    p_glAttachShader(p, v);
    p_glAttachShader(p, f);
    p_glLinkProgram(p);
    p_glGetProgramiv(p, GL_LINK_STATUS, &ok);
    p_glDeleteShader(v);
    p_glDeleteShader(f);
    if (!ok)
        return 0;
    g_water_prog = p;
    g_w_mvp = p_glGetUniformLocation(p, "uMVP");
    g_w_view = p_glGetUniformLocation(p, "uView");
    g_w_tex = p_glGetUniformLocation(p, "uTex");
    g_w_time = p_glGetUniformLocation(p, "uTime");
    g_w_deep = p_glGetUniformLocation(p, "uDeep");
    g_w_shallow = p_glGetUniformLocation(p, "uShallow");
    g_w_under = p_glGetUniformLocation(p, "uUnder");
    g_w_fog_on = p_glGetUniformLocation(p, "uFogOn");
    g_w_fog_start = p_glGetUniformLocation(p, "uFogStart");
    g_w_fog_end = p_glGetUniformLocation(p, "uFogEnd");
    g_w_fog_color = p_glGetUniformLocation(p, "uFogColor");
    g_w_sky = p_glGetUniformLocation(p, "uSky");
    g_w_sun = p_glGetUniformLocation(p, "uSun");
    g_w_campos = p_glGetUniformLocation(p, "uCamPos");
    g_w_invtex = p_glGetUniformLocation(p, "uInvTex");
    p_glGenVertexArrays(1, &g_water_vao);
    p_glGenBuffers(1, &g_water_vbo);
    return 1;
}

static void water_add_tri(const mw_vertex *a, const mw_vertex *b,
                          const mw_vertex *c)
{
    const mw_vertex *v[3];
    int i;

    v[0] = a; v[1] = b; v[2] = c;
    if (g_water_count + 3 > MW_GL_WATER_VERTS) {
        water_flush();
        if (g_water_count + 3 > MW_GL_WATER_VERTS)
            return;
    }
    for (i = 0; i < 3; ++i) {
        float *d = &g_water_data[g_water_count * MW_GL_WATER_STRIDE];
        float s = (v[i]->shade > 15 ? 15.0f : (float)v[i]->shade) / 15.0f;
        d[0] = fxf(v[i]->x);
        d[1] = fxf(v[i]->y);
        d[2] = fxf(v[i]->z);
        d[3] = fxf(v[i]->u);
        d[4] = fxf(v[i]->v);
        d[5] = (float)(v[i]->fog > 15 ? 15u : v[i]->fog) / 15.0f;
        d[6] = 0.08f + 0.92f * s;   /* misma rampa que gl_backend_tri */
        ++g_water_count;
    }
}

static void water_flush(void)
{
    float deep[3], shallow[3], fogc[3], sky[3], sun[3], campos[3];
    float tsec = (float)(mw_render_env_tick() & 0xFFFFFFu) * 0.001f;
    int under;
    int scene = mw_render_env_scene();

    if (!g_water_ok || g_water_count <= 0)
        return;

    under = mw_render_env_underwater();
    p_glUseProgram(g_water_prog);
    p_glUniformMatrix4fv(g_w_mvp, 1, GL_FALSE, g_mvp_mat);
    p_glUniformMatrix4fv(g_w_view, 1, GL_FALSE, g_view_mat);
    p_glUniform1i(g_w_tex, 0);
    p_glUniform1f(g_w_time, tsec);
    p_glUniform1f(g_w_under, under ? 1.0f : 0.0f);
    deep[0] = 0.02f; deep[1] = 0.12f; deep[2] = 0.24f;
    shallow[0] = 0.20f; shallow[1] = 0.62f; shallow[2] = 0.72f;
    p_glUniform3fv(g_w_deep, 1, deep);
    p_glUniform3fv(g_w_shallow, 1, shallow);

    pal_color(MW_PAL_RAMP(MW_HUE_BLUE, 13), sky);
    p_glUniform3fv(g_w_sky, 1, sky);
    sun[0] = fxf(mw_sun_dir.x);
    sun[1] = fxf(mw_sun_dir.y);
    sun[2] = fxf(mw_sun_dir.z);
    p_glUniform3fv(g_w_sun, 1, sun);
    campos[0] = fxf(g_cam.x);
    campos[1] = fxf(g_cam.y);
    campos[2] = fxf(g_cam.z);
    p_glUniform3fv(g_w_campos, 1, campos);
    if (under) {
        pal_color(MW_PAL_RAMP(MW_HUE_TEAL, 4), fogc);
        p_glUniform1f(g_w_fog_on, 1.0f);
        p_glUniform1f(g_w_fog_start, 0.5f);
        p_glUniform1f(g_w_fog_end, 18.0f);
    } else {
        /* Niebla por vertice (misma que software) con el color de la escena. */
        pal_color(fog_pal_index(scene), fogc);
        p_glUniform1f(g_w_fog_on, 1.0f);
        p_glUniform1f(g_w_fog_start, 0.0f);
        p_glUniform1f(g_w_fog_end, 1.0f);
    }
    {
        float f4[4] = {fogc[0], fogc[1], fogc[2], 1.0f};
        p_glUniform4fv(g_w_fog_color, 1, f4);
    }

    p_glActiveTexture(GL_TEXTURE0);
    bind_tex_cached(upload_texture(MW_TEX_WATER));
    p_glBindVertexArray(g_water_vao);
    p_glBindBuffer(GL_ARRAY_BUFFER, g_water_vbo);
    {
        const mw_texture *wt = &mw_textures[MW_TEX_WATER];
        float inv[3];
        inv[0] = wt->w > 0 ? 1.0f / (float)wt->w : 1.0f;
        inv[1] = wt->h > 0 ? 1.0f / (float)wt->h : 1.0f;
        inv[2] = 0.0f;
        p_glUniform3fv(g_w_invtex, 1, inv);
    }
    p_glBufferData(GL_ARRAY_BUFFER,
                   (GLsizeiptr)g_water_count * MW_GL_WATER_STRIDE *
                       sizeof(float),
                   MW_NULL, GL_STREAM_DRAW);
    p_glBufferData(GL_ARRAY_BUFFER,
                   (GLsizeiptr)g_water_count * MW_GL_WATER_STRIDE *
                       sizeof(float),
                   g_water_data, GL_STREAM_DRAW);
    p_glEnableVertexAttribArray(0);
    p_glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE,
                            MW_GL_WATER_STRIDE * sizeof(float),
                            (const void *)0);
    p_glVertexAttribDivisor(0, 0);
    p_glEnableVertexAttribArray(1);
    p_glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE,
                            MW_GL_WATER_STRIDE * sizeof(float),
                            (const void *)(3 * sizeof(float)));
    p_glVertexAttribDivisor(1, 0);
    p_glEnableVertexAttribArray(2);
    p_glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE,
                            MW_GL_WATER_STRIDE * sizeof(float),
                            (const void *)(5 * sizeof(float)));
    p_glVertexAttribDivisor(2, 0);
    p_glEnableVertexAttribArray(3);
    p_glVertexAttribPointer(3, 1, GL_FLOAT, GL_FALSE,
                            MW_GL_WATER_STRIDE * sizeof(float),
                            (const void *)(6 * sizeof(float)));
    p_glVertexAttribDivisor(3, 0);
    glDisable(GL_CULL_FACE);
    if (g_scissor_on) {
        glDisable(GL_SCISSOR_TEST);
        g_scissor_on = 0;
    }
    glDisable(GL_STENCIL_TEST);
    g_stencil_on = 0;
    glEnable(GL_DEPTH_TEST);
    glDepthMask(GL_FALSE);
    glEnable(GL_BLEND);
    glBlendFunc(GL_SRC_ALPHA, GL_ONE_MINUS_SRC_ALPHA);
    set_alpha_test_cached(0);
    glDrawArrays(GL_TRIANGLES, 0, g_water_count);
    glDisable(GL_BLEND);
    glDepthMask(GL_TRUE);
    p_glBindBuffer(GL_ARRAY_BUFFER, 0);
    p_glBindVertexArray(0);
    p_glUseProgram(0);
    g_water_count = 0;
}

static void mat_mul4(float out[16], const float a[16], const float b[16])
{
    int i, j;
    for (j = 0; j < 4; ++j) {
        for (i = 0; i < 4; ++i) {
            out[j * 4 + i] =
                a[0 * 4 + i] * b[j * 4 + 0] +
                a[1 * 4 + i] * b[j * 4 + 1] +
                a[2 * 4 + i] * b[j * 4 + 2] +
                a[3 * 4 + i] * b[j * 4 + 3];
        }
    }
}

static void instance_matrix(const mw_model_instance *in, float m[16])
{
    fx cy = fx_cos(in->yaw), sy = fx_sin(in->yaw);
    fx cp = fx_cos(in->pitch), sp = fx_sin(in->pitch);
    fx cr = fx_cos(in->roll), sr = fx_sin(in->roll);
    float sc = fxf(in->scale > 0 ? in->scale : FX_ONE);
    float r00 = fxf(cr), r01 = -fxf(sr);
    float r10 = fxf(fx_mul(cp, sr)), r11 = fxf(fx_mul(cp, cr)),
          r12 = -fxf(sp);
    float r20 = fxf(fx_mul(sp, sr)), r21 = fxf(fx_mul(sp, cr)),
          r22 = fxf(cp);
    float a00 = fxf(cy), a01 = fxf(sy), a10 = -fxf(sy), a11 = fxf(cy);

    /*
     * Misma R = Ry(yaw) * Rx(pitch) * Rz(roll) que model_rot_build() en
     * mw_model.c. OpenGL espera column-major: m[col*4 + row].
     */
    m[0]  = (a00 * r00 + a01 * r20) * sc;
    m[1]  = r10 * sc;
    m[2]  = (a10 * r00 + a11 * r20) * sc;
    m[3]  = 0.0f;

    m[4]  = (a00 * r01 + a01 * r21) * sc;
    m[5]  = r11 * sc;
    m[6]  = (a10 * r01 + a11 * r21) * sc;
    m[7]  = 0.0f;

    m[8]  = (a01 * r22) * sc;          /* r02 = 0 */
    m[9]  = r12 * sc;
    m[10] = (a11 * r22) * sc;          /* r02 = 0 */
    m[11] = 0.0f;

    m[12] = fxf(in->pos.x);
    m[13] = fxf(in->pos.y);
    m[14] = fxf(in->pos.z);
    m[15] = 1.0f;
}

static inst_mesh_cache *cache_find(const mw_model_asset *m, int frame,
                                   int tex)
{
    int i, oldest = 0;
    u32 stamp = 0xFFFFFFFFu;
    for (i = 0; i < MW_GL_INST_CACHE; ++i) {
        if (g_inst_cache[i].model == m && g_inst_cache[i].frame == frame &&
            g_inst_cache[i].texture == tex)
            return &g_inst_cache[i];
        if (g_inst_cache[i].stamp < stamp) {
            stamp = g_inst_cache[i].stamp;
            oldest = i;
        }
    }
    if (g_inst_cache[oldest].vao) {
        p_glDeleteVertexArrays(1, &g_inst_cache[oldest].vao);
        g_inst_cache[oldest].vao = 0;
    }
    if (g_inst_cache[oldest].vbo) {
        p_glDeleteBuffers(1, &g_inst_cache[oldest].vbo);
        g_inst_cache[oldest].vbo = 0;
    }
    memset(&g_inst_cache[oldest], 0, sizeof(g_inst_cache[oldest]));
    g_inst_cache[oldest].model = m;
    g_inst_cache[oldest].frame = frame;
    g_inst_cache[oldest].texture = tex;
    return &g_inst_cache[oldest];
}

static int inst_build_mesh(const mw_model_asset *m, int frame, int tex,
                           inst_mesh_cache *c)
{
    const mw_mdl_header *h = m->hdr;
    const mw_mdl_frame *fr;
    const mw_mdl_vert *vb;
    static float buf[16384 * 6];
    int t, n = 0, maxv;

    fr = &m->frames[frame];
    vb = m->verts + fr->first_vert;
    maxv = h->num_tris * 3;
    if (maxv * 6 > (int)(sizeof(buf) / sizeof(buf[0])))
        return 0;
    for (t = 0; t < (int)h->num_tris; ++t) {
        const mw_mdl_tri *tri = &m->tris[t];
        int ttex = (tri->flags & MW_MDL_TRI_TEX) ? tri->pad : h->tex_id;
        int k;
        if (ttex != tex)
            continue;
        for (k = 0; k < 3; ++k) {
            const mw_mdl_vert *v = &vb[tri->v[k]];
            float *d = &buf[(size_t)n * 6];
            d[0] = fxf((fx)((s64)v->x * h->scale[0]));
            d[1] = fxf((fx)((s64)v->y * h->scale[1]));
            d[2] = fxf((fx)((s64)v->z * h->scale[2]));
            d[3] = (float)tri->u[k] / 16.0f / (float)mw_textures[tex].w;
            d[4] = (float)tri->v_tex[k] / 16.0f / (float)mw_textures[tex].h;
            d[5] = (float)v->light;
            ++n;
        }
    }
    if (!n)
        return 0;
    if (!c->vbo)
        p_glGenBuffers(1, &c->vbo);
    if (!c->vao)
        p_glGenVertexArrays(1, &c->vao);
    p_glBindVertexArray(c->vao);
    p_glBindBuffer(GL_ARRAY_BUFFER, c->vbo);
    p_glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)n * 6 * sizeof(float), buf,
                   GL_STATIC_DRAW);
    p_glEnableVertexAttribArray(0);
    p_glVertexAttribPointer(0, 3, GL_FLOAT, GL_FALSE, 6 * sizeof(float),
                            (const void *)0);
    p_glVertexAttribDivisor(0, 0);
    p_glEnableVertexAttribArray(1);
    p_glVertexAttribPointer(1, 2, GL_FLOAT, GL_FALSE, 6 * sizeof(float),
                            (const void *)(3 * sizeof(float)));
    p_glVertexAttribDivisor(1, 0);
    p_glEnableVertexAttribArray(2);
    p_glVertexAttribPointer(2, 1, GL_FLOAT, GL_FALSE, 6 * sizeof(float),
                            (const void *)(5 * sizeof(float)));
    p_glVertexAttribDivisor(2, 0);
    p_glBindBuffer(GL_ARRAY_BUFFER, g_inst_instance_vbo);
    {
        int k;
        for (k = 0; k < 4; ++k) {
            p_glEnableVertexAttribArray(3 + k);
            p_glVertexAttribPointer(3 + k, 4, GL_FLOAT, GL_FALSE,
                                    16 * sizeof(float),
                                    (const void *)(size_t)(k * 4 * sizeof(float)));
            p_glVertexAttribDivisor(3 + k, 1);
        }
    }
    p_glBindBuffer(GL_ARRAY_BUFFER, 0);
    p_glBindVertexArray(0);
    c->verts = n;
    c->stamp = ++g_inst_stamp;
    return 1;
}

/* Cache de mascara de texturas y esfera envolvente por modelo/frame. */
typedef struct {
    const mw_model_asset *model;
    int frame;
    u32 tex_mask;
    fx bound_r;
} inst_meta_cache;

#define MW_GL_META_CACHE 32
static inst_meta_cache g_meta_cache[MW_GL_META_CACHE];
static int g_meta_next;

static inst_meta_cache *inst_get_meta(const mw_model_asset *m, int frame)
{
    int i, t;
    u32 mask = 0;
    mw_vec3 mn, mx, c, ext;

    for (i = 0; i < MW_GL_META_CACHE; ++i) {
        if (g_meta_cache[i].model == m && g_meta_cache[i].frame == frame)
            return &g_meta_cache[i];
    }
    for (t = 0; t < (int)m->hdr->num_tris; ++t) {
        const mw_mdl_tri *tri = &m->tris[t];
        int tt = (tri->flags & MW_MDL_TRI_TEX) ? (int)tri->pad : (int)m->hdr->tex_id;
        if (tt >= 0 && tt < 32)
            mask |= (1u << tt);
    }
    mw_model_bounds(m, frame, FX_ONE, &mn, &mx);
    c = mw_vec3_scale(mw_vec3_add(mn, mx), FX_ONE / 2);
    ext = mw_vec3_sub(mx, c);

    i = g_meta_next;
    g_meta_next = (g_meta_next + 1) % MW_GL_META_CACHE;
    g_meta_cache[i].model = m;
    g_meta_cache[i].frame = frame;
    g_meta_cache[i].tex_mask = mask;
    g_meta_cache[i].bound_r = mw_vec3_length(ext) + mw_vec3_length(c);
    return &g_meta_cache[i];
}

static float g_instance_mats[256 * 16];

static int gl_instances_draw(const mw_model_asset *m, int frame,
                             const mw_model_instance *inst, int count,
                             u8 shade, int texture)
{
    float *mats;
    inst_meta_cache *meta;
    u32 tex_mask;
    int i, tex, visible = 0, drawn = 0;
    int scene;

    (void)shade;
    if (!g_inst_ok || !m || !m->hdr || count <= 0)
        return 0;
    if (frame < 0) frame = 0;
    if (frame >= (int)m->hdr->num_frames) frame = m->hdr->num_frames - 1;

    batch_flush();
    meta = inst_get_meta(m, frame);
    tex_mask = (texture >= 0 && texture < 32) ? (1u << texture) : meta->tex_mask;
    if (!tex_mask)
        return 0;

    p_glUseProgram(g_inst_prog);
    p_glUniformMatrix4fv(g_u_mvp, 1, GL_FALSE, g_mvp_mat);
    p_glUniformMatrix4fv(g_u_view, 1, GL_FALSE, g_view_mat);
    p_glUniform1i(g_u_tex, 0);
    scene = mw_render_env_scene();
    if (mw_render_env_underwater()) {
        float c[3];
        float fc[4];
        pal_color(MW_PAL_RAMP(MW_HUE_TEAL, 4), c);
        fc[0] = c[0]; fc[1] = c[1]; fc[2] = c[2]; fc[3] = 1.0f;
        p_glUniform1f(g_u_fog_on, 1.0f);
        p_glUniform1f(g_u_fog_start, 0.5f);
        p_glUniform1f(g_u_fog_end, 18.0f);
        p_glUniform4fv(g_u_fog_color, 1, fc);
    } else if (scene == 5) {
        float c[3], fc[4];
        pal_color(MW_FOG_INDEX, c);
        fc[0] = c[0]; fc[1] = c[1]; fc[2] = c[2]; fc[3] = 1.0f;
        p_glUniform1f(g_u_fog_on, 1.0f);
        p_glUniform1f(g_u_fog_start, 30.0f);
        p_glUniform1f(g_u_fog_end, 80.0f);
        p_glUniform4fv(g_u_fog_color, 1, fc);
    } else {
        float fc[4] = {0, 0, 0, 1};
        p_glUniform1f(g_u_fog_on, 0.0f);
        p_glUniform1f(g_u_fog_start, 0.0f);
        p_glUniform1f(g_u_fog_end, 1.0f);
        p_glUniform4fv(g_u_fog_color, 1, fc);
    }

    if (mw_model_backface_cull_enabled()) {
        glEnable(GL_CULL_FACE);
        glCullFace(GL_BACK);
    } else {
        glDisable(GL_CULL_FACE);
    }
    glEnable(GL_DEPTH_TEST);
    glDepthFunc(GL_LEQUAL);
    glDepthMask(GL_TRUE);
    set_alpha_test_cached(0);
    glDisable(GL_BLEND);

    mats = g_instance_mats;
    i = 0;
    while (i < count) {
        visible = 0;
        for (; i < count && visible < 256; ++i) {
            fx scale = (inst[i].scale > 0) ? inst[i].scale : FX_ONE;
            if (!mw_render_sphere_visible(inst[i].pos.x, inst[i].pos.y,
                                          inst[i].pos.z,
                                          fx_mul(meta->bound_r, scale), 0))
                continue;
            instance_matrix(&inst[i], &mats[visible * 16]);
            ++visible;
        }
        if (visible <= 0)
            break;

        p_glBindBuffer(GL_ARRAY_BUFFER, g_inst_instance_vbo);
        p_glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)visible * 16 * sizeof(float),
                       MW_NULL, GL_STREAM_DRAW);
        p_glBufferData(GL_ARRAY_BUFFER, (GLsizeiptr)visible * 16 * sizeof(float),
                       mats, GL_STREAM_DRAW);

        for (tex = 0; tex < MW_MAX_TEXTURES; ++tex) {
            inst_mesh_cache *c;
            if (!(tex_mask & (1u << tex)))
                continue;
            c = cache_find(m, frame, tex);
            if (!c->vbo && !inst_build_mesh(m, frame, tex, c))
                continue;
            if (!c->verts)
                continue;
            p_glActiveTexture(GL_TEXTURE0);
            bind_tex_cached(upload_texture(tex));
            p_glBindVertexArray(c->vao);
            p_glDrawArraysInstanced(GL_TRIANGLES, 0, c->verts, visible);
            mw_stats.triangles += (u32)(c->verts / 3) * (u32)visible;
            mw_stats.draw_calls++;
        }
        drawn += visible;
    }

    glDisable(GL_CULL_FACE);
    p_glBindBuffer(GL_ARRAY_BUFFER, 0);
    p_glBindVertexArray(0);
    p_glUseProgram(0);
    return drawn;
}

static void gl3_shutdown_resources(void)
{
    int i;
    for (i = 0; i < MW_GL_INST_CACHE; ++i) {
        if (g_inst_cache[i].vao && p_glDeleteVertexArrays) {
            p_glDeleteVertexArrays(1, &g_inst_cache[i].vao);
            g_inst_cache[i].vao = 0;
        }
        if (g_inst_cache[i].vbo && p_glDeleteBuffers) {
            p_glDeleteBuffers(1, &g_inst_cache[i].vbo);
            g_inst_cache[i].vbo = 0;
        }
    }
    if (g_inst_instance_vbo && p_glDeleteBuffers) {
        p_glDeleteBuffers(1, &g_inst_instance_vbo);
        g_inst_instance_vbo = 0;
    }
    if (g_batch_vao && p_glDeleteVertexArrays) {
        p_glDeleteVertexArrays(1, &g_batch_vao);
        g_batch_vao = 0;
    }
    if (g_batch_vbo && p_glDeleteBuffers) {
        p_glDeleteBuffers(1, &g_batch_vbo);
        g_batch_vbo = 0;
    }
    if (g_hud_vao && p_glDeleteVertexArrays) {
        p_glDeleteVertexArrays(1, &g_hud_vao);
        g_hud_vao = 0;
    }
    if (g_hud_vbo && p_glDeleteBuffers) {
        p_glDeleteBuffers(1, &g_hud_vbo);
        g_hud_vbo = 0;
    }
    if (g_water_vao && p_glDeleteVertexArrays) {
        p_glDeleteVertexArrays(1, &g_water_vao);
        g_water_vao = 0;
    }
    if (g_water_vbo && p_glDeleteBuffers) {
        p_glDeleteBuffers(1, &g_water_vbo);
        g_water_vbo = 0;
    }
    if (p_glDeleteProgram) {
        if (g_inst_prog)  { p_glDeleteProgram(g_inst_prog);  g_inst_prog = 0; }
        if (g_batch_prog) { p_glDeleteProgram(g_batch_prog); g_batch_prog = 0; }
        if (g_hud_prog)   { p_glDeleteProgram(g_hud_prog);   g_hud_prog = 0; }
        if (g_water_prog) { p_glDeleteProgram(g_water_prog); g_water_prog = 0; }
    }
    g_batch_ok = 0;
    g_hud_ok = 0;
    g_water_ok = 0;
    g_inst_ok = 0;
}

static int inst_init(void)
{
    PFN_wglCreateContextAttribs create = MW_NULL;
    HGLRC temp = MW_NULL;

    if (g_inst_ok)
        return 1;
    temp = wglCreateContext(g_dc);
    if (temp) {
        if (wglMakeCurrent(g_dc, temp)) {
            create = MW_NULL;
            *(void **)&create = glget("wglCreateContextAttribsARB");
            if (create) {
                int attribs[] = {
                    GLX_MAJOR, 3, GLX_MINOR, 3,
                    GLX_PROFILE, GLX_COMPAT, 0
                };
                HGLRC ctx = create(g_dc, MW_NULL, attribs);
                if (ctx) {
                    HGLRC old = g_rc;
                    wglMakeCurrent(MW_NULL, MW_NULL);
                    if (wglMakeCurrent(g_dc, ctx)) {
                        wglDeleteContext(old);
                        g_rc = ctx;
                        wglDeleteContext(temp);
                        temp = MW_NULL;
                    } else {
                        wglDeleteContext(ctx);
                        wglMakeCurrent(g_dc, old);
                    }
                }
            }
        }
        if (temp) {
            wglMakeCurrent(MW_NULL, MW_NULL);
            wglDeleteContext(temp);
            wglMakeCurrent(g_dc, g_rc);
        }
    }
    if (!inst_load())
        return 0;
    if (!inst_shader_init())
        return 0;
    g_batch_ok = batch_shader_init();
    g_hud_ok = hud_shader_init();
    g_water_ok = water_shader_init();
    g_inst_ok = 1;
    mw_model_set_instance_backend(gl_instances_draw);
    mw_render_set_caps(MW_CAP_HARDWARE | MW_CAP_SHADERS | MW_CAP_INSTANCING |
                       (g_water_ok ? MW_CAP_WATER_SHADER : 0) |
                       MW_CAP_UNDERWATER);
    mw_render_set_backend_name(g_water_ok ?
                               "OPENGL 3.3 SHADERS+INSTANCING" :
                               "OPENGL 3.3 INSTANCED");
    return 1;
}






