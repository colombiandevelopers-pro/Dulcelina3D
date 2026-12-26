/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_render.c - Rasterizador por software 8bpp con pipeline estilo PS1.
 *
 * Pipeline por primitiva:
 *   mundo -> vista -> recorte frustum (5 planos) -> proyeccion ->
 *   recorte por region convexa (portales) -> rasterizado afin + z-buffer.
 *
 * El mapeado de texturas es AFIN a proposito (sin correccion de
 * perspectiva): reproduce el "wobble" de PlayStation 1.
 */
#include "mw_render.h"
#include "mw_palette.h"
#include "mw_profile.h"

#include <string.h>

#if defined(MW_NDS_USE_LIBNDS) && MW_NDS_USE_LIBNDS
#  include <nds/ndstypes.h>
#  define MW_HOT_CODE ITCM_CODE
#else
#  define MW_HOT_CODE
#endif

#ifdef MW_TRACE
#include <stdio.h>
#endif

MW_EWRAM_BSS u8  mw_fb[MW_FB_PIXELS];
#if MW_USE_ZBUF
MW_EWRAM_BSS u16 mw_zbuf[MW_FB_PIXELS];
#endif
mw_render_stats mw_stats;
mw_vec3 mw_sun_dir;

static mw_camera g_cam;
static mw_vec3 g_basis_r, g_basis_u, g_basis_f;
static int g_basis_valid;
static fx g_side_nz, g_vert_nz;
static mw_region g_region;
static u8 g_fog_index = MW_FOG_INDEX;
static u8 g_fog_override;
static const mw_render_backend *g_backend = MW_NULL;
static u32 g_backend_caps;
static const char *g_backend_name = "SOFTWARE";
static int g_env_scene;
static int g_env_underwater;
static u32 g_env_tick;
static int g_light = 15;
/* Mapa de iluminacion global 0..15 -> 0..15. Evita la division por 15 en el
 * bucle de pixeles; con g_light == 15 es la identidad. */
static u8 g_light_lut[16] = {
    0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15
};

typedef struct {
    fx x, y, z;
    s64 r2;
    int intensity;
} point_light;

static point_light g_lights[MW_MAX_LIGHTS];
static int g_light_count;

static fx project_axis(fx coord, fx z, fx focal);
static void defer_reset(void);

u32 mw_render_caps(void)
{
    return g_backend_caps;
}

void mw_render_set_caps(u32 caps)
{
    g_backend_caps = caps;
}

const char *mw_render_backend_name(void)
{
    return g_backend_name;
}

void mw_render_set_backend_name(const char *name)
{
    g_backend_name = name ? name : "SOFTWARE";
}

void mw_render_set_backend(const mw_render_backend *backend)
{
    g_backend = backend;
    if (!backend) {
        g_backend_caps = 0;
        g_backend_name = "SOFTWARE";
    }
}

int mw_render_hardware(void)
{
    return g_backend != MW_NULL;
}

void mw_render_set_env(int scene, int underwater, u32 tick)
{
    g_env_scene = scene;
    g_env_underwater = underwater ? 1 : 0;
    g_env_tick = tick;
}

int mw_render_env_scene(void)      { return g_env_scene; }
int mw_render_env_underwater(void) { return g_env_underwater; }
u32 mw_render_env_tick(void)       { return g_env_tick; }

void mw_render_set_light(int level)
{
    int i;

    if (level < 0) level = 0;
    if (level > 15) level = 15;
    if (level == g_light)
        return;
    g_light = level;
    for (i = 0; i < 16; ++i)
        g_light_lut[i] = (u8)(i * level / 15);
}

int mw_render_light(void)
{
    return g_light;
}

void mw_render_set_fog_color(u8 index)
{
    g_fog_override = index;
}

u8 mw_render_fog_color(void)
{
    return g_fog_override;
}

void mw_render_clear_lights(void)
{
    g_light_count = 0;
}

void mw_render_add_light(fx x, fx y, fx z, fx radius, int intensity)
{
    point_light *l;

    if (g_light_count >= MW_MAX_LIGHTS || radius <= 0 || intensity <= 0)
        return;
    l = &g_lights[g_light_count++];
    l->x = x;
    l->y = y;
    l->z = z;
    l->r2 = (s64)radius * radius;
    l->intensity = intensity > 15 ? 15 : intensity;
}

int mw_render_light_count(void)
{
    return g_light_count;
}

/* Suma la contribucion de las luces puntuales a un vertice (0..15). */
static int light_shade(fx x, fx y, fx z, int shade)
{
    int i;

    if (g_light_count == 0)
        return shade;

    for (i = 0; i < g_light_count; ++i) {
        const point_light *l = &g_lights[i];
        s64 dx = (s64)x - l->x;
        s64 dy = (s64)y - l->y;
        s64 dz = (s64)z - l->z;
        s64 d2 = dx * dx + dy * dy + dz * dz;

        if (d2 < l->r2) {
            int add = (int)(((l->r2 - d2) * (s64)l->intensity) / l->r2);
            shade += add;
        }
    }
    if (shade < 0) shade = 0;
    if (shade > 15) shade = 15;
    return shade;
}

#define MW_STAR_COUNT 220
static MW_EWRAM_BSS mw_vec3 g_stars[MW_STAR_COUNT];
static u8 g_star_bright[MW_STAR_COUNT];

typedef struct {
    fx x, y, z;
    fx u, v;
    fx shade, fog;
} view_vert;

typedef struct {
    fx x, y;
    fx u, v;
    fx shade, fog;
    fx invz;
} screen_vert;

/* ------------------------------------------------------------------------- */
/* Utilidades de framebuffer                                                 */
/* ------------------------------------------------------------------------- */
void mw_fb_clear(u8 color)
{
    memset(mw_fb, color, sizeof(mw_fb));
}

void mw_fb_pixel(int x, int y, u8 color)
{
    if ((unsigned)x < MW_SCREEN_W && (unsigned)y < MW_SCREEN_H)
        mw_fb[y * MW_SCREEN_W + x] = color;
}

void mw_fb_rect(int x, int y, int w, int h, u8 color)
{
    int x0 = x, y0 = y, x1, y1, j;

    if (w <= 0 || h <= 0)
        return;
    x1 = x + w;
    y1 = y + h;
    if (x0 < 0) x0 = 0;
    if (y0 < 0) y0 = 0;
    if (x1 > MW_SCREEN_W) x1 = MW_SCREEN_W;
    if (y1 > MW_SCREEN_H) y1 = MW_SCREEN_H;
    if (x0 >= x1 || y0 >= y1)
        return;
    for (j = y0; j < y1; ++j)
        memset(&mw_fb[j * MW_SCREEN_W + x0], color, (size_t)(x1 - x0));
}

/* ------------------------------------------------------------------------- */
/* Camara                                                                    */
/* ------------------------------------------------------------------------- */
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

        r->x = cy;
        r->y = 0;
        r->z = -sy;

        u->x = -fx_mul(sp, sy);
        u->y = cp;
        u->z = -fx_mul(sp, cy);
    }
}

/* Compara dos vectores 16.16 exactamente (sin normalizar ni redondear). */
static int vec3_same(mw_vec3 a, mw_vec3 b)
{
    return a.x == b.x && a.y == b.y && a.z == b.z;
}

/*
 * Base de camara con cache de un frame: si la camara consultada tiene la
 * misma orientacion que la de mw_render_begin, reutiliza la base ya calculada
 * (evita seno/coseno por celda, nodo de planeta, chunk o entidad).
 */
static void camera_cached_basis(const mw_camera *cam, mw_vec3 *r, mw_vec3 *u,
                                mw_vec3 *f)
{
    if (g_basis_valid) {
        if (cam->custom) {
            if (g_cam.custom && vec3_same(cam->right, g_cam.right) &&
                vec3_same(cam->up, g_cam.up) && vec3_same(cam->fwd, g_cam.fwd)) {
                *r = g_basis_r; *u = g_basis_u; *f = g_basis_f;
                return;
            }
        } else if (!g_cam.custom && cam->yaw == g_cam.yaw &&
                   cam->pitch == g_cam.pitch) {
            *r = g_basis_r; *u = g_basis_u; *f = g_basis_f;
            return;
        }
    }
    camera_basis(cam, r, u, f);
}

void mw_camera_set_basis(mw_camera *cam, mw_vec3 pos, mw_vec3 fwd, mw_vec3 up)
{
    mw_vec3 f = mw_vec3_normalize(fwd);
    mw_vec3 un = mw_vec3_normalize(up);
    mw_vec3 r = mw_vec3_cross(un, f);
    mw_vec3 u;

    if (mw_vec3_length(r) < FX(0.01))
        r = mw_vec3_make(FX(1), 0, 0);
    r = mw_vec3_normalize(r);
    u = mw_vec3_normalize(mw_vec3_cross(f, r));

    cam->x = pos.x;
    cam->y = pos.y;
    cam->z = pos.z;
    cam->right = r;
    cam->up = u;
    cam->fwd = f;
    cam->custom = 1;
}

static mw_vec3 view_of_dir(const mw_camera *cam, mw_vec3 d)
{
    mw_vec3 r, u, f;
    camera_cached_basis(cam, &r, &u, &f);
    return mw_vec3_make(mw_vec3_dot(d, r),
                        mw_vec3_dot(d, u),
                        mw_vec3_dot(d, f));
}

mw_vec3 mw_camera_view(const mw_camera *cam, fx x, fx y, fx z)
{
    mw_vec3 d = mw_vec3_make(x - cam->x, y - cam->y, z - cam->z);
    return view_of_dir(cam, d);
}

int mw_render_sphere_visible(fx x, fx y, fx z, fx radius, fx max_dist)
{
    mw_vec3 d, v;
    fx r;
    s64 limx, limy;
    s64 ax, ay;

    if (!g_basis_valid)
        return 1;
    if (radius < 0)
        radius = 0;
    if (max_dist > 0) {
        s64 dx = (s64)x - (s64)g_cam.x;
        s64 dy = (s64)y - (s64)g_cam.y;
        s64 dz = (s64)z - (s64)g_cam.z;
        s64 lim = (s64)max_dist + (s64)radius;
        s64 d2 = ((dx * dx) >> 16) + ((dy * dy) >> 16) + ((dz * dz) >> 16);
        s64 l2 = (lim * lim) >> 16;
        if (d2 > l2)
            return 0;
    }

    /* Margen para redondeos de proyeccion y clipping. */
    r = radius + FX(0.5);
    d = mw_vec3_make(x - g_cam.x, y - g_cam.y, z - g_cam.z);
    v.x = mw_vec3_dot(d, g_basis_r);
    v.y = mw_vec3_dot(d, g_basis_u);
    v.z = mw_vec3_dot(d, g_basis_f);

    if (v.z + r <= FX_ONE / 2)
        return 0;                 /* completamente detras del near */
    if (v.z < FX_ONE / 2)
        return 1;                 /* cruza el plano near: conservador */

    limx = (s64)v.z * (MW_SCREEN_W << 15) / g_cam.focal + (s64)r;
    limy = (s64)v.z * (MW_SCREEN_H << 15) / g_cam.focal + (s64)r;
    ax = (s64)v.x;
    ay = (s64)v.y;
    if (ax < 0) ax = -ax;
    if (ay < 0) ay = -ay;
    if (ax > limx || ay > limy)
        return 0;
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Cielo + limpieza                                                          */
/* ------------------------------------------------------------------------- */
static void draw_sky_gradient(void)
{
    fx sp = fx_sin(g_cam.pitch);
    fx cp = fx_cos(g_cam.pitch);
    fx t, off;
    int horizon;
    int y, x;

    if (cp < (FX_ONE / 16))
        cp = FX_ONE / 16;
    t = fx_div(sp, cp);
    if (t > FX(3))  t = FX(3);
    if (t < -FX(3)) t = -FX(3);
    off = fx_mul(g_cam.focal, t);
    horizon = MW_SCREEN_H / 2 + fx_to_int(off);

    for (y = 0; y < MW_SCREEN_H; ++y) {
        u8 *row = &mw_fb[y * MW_SCREEN_W];
        int idx;
        int thr;

        if (y < horizon) {
            int num = horizon - y;
            int den = horizon > 0 ? horizon : 1;
            fx tt;
            if (num > den) num = den;
            tt = (fx)((((s64)num) << 16) / den);       /* 0..1 */
            {
                fx g = fx_mul(tt, FX(15));
                int whole = fx_to_int(g);
                fx frac = g & 0xFFFF;
                idx = 16 + whole;
                if (idx > 31) idx = 31;
                thr = (int)((frac * 64) >> 16);
            }
        } else {
            idx = 16;
            thr = 0;
        }

        if (thr <= 0) {
            memset(row, (int)idx, MW_SCREEN_W);
        } else {
            for (x = 0; x < MW_SCREEN_W; ++x) {
                int d = mw_bayer8[((y & 7) << 3) | (x & 7)];
                int c = idx + (d < thr ? 1 : 0);
                if (c > 31) c = 31;
                row[x] = (u8)c;
            }
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Cielo espacial: estrellas + sol (para mini planetas)                      */
/* ------------------------------------------------------------------------- */
static void draw_sun(mw_vec3 v)
{
    int cx, cy, dx, dy;

    if (v.z <= FX_ONE / 8)
        return;

    cx = MW_SCREEN_W / 2 + fx_to_int(project_axis(v.x, v.z, g_cam.focal));
    cy = MW_SCREEN_H / 2 - fx_to_int(project_axis(v.y, v.z, g_cam.focal));

    for (dy = -12; dy <= 12; ++dy) {
        for (dx = -12; dx <= 12; ++dx) {
            int d2 = dx * dx + dy * dy;
            if (d2 <= 36) {
                mw_fb_pixel(cx + dx, cy + dy, MW_PAL_GRAY(14));
            } else if (d2 <= 121 && ((dx + dy) & 1) == 0) {
                mw_fb_pixel(cx + dx, cy + dy, MW_PAL_GRAY(12));
            }
        }
    }
}

static void draw_sky_space(void)
{
    int i;

    mw_fb_clear(MW_PAL_BLACK);

    for (i = 0; i < MW_STAR_COUNT; ++i) {
        mw_vec3 v = view_of_dir(&g_cam, g_stars[i]);
        int sx, sy;

        if (v.z <= FX_ONE / 3)
            continue;
        sx = MW_SCREEN_W / 2 +
             fx_to_int(project_axis(v.x, v.z, g_cam.focal));
        sy = MW_SCREEN_H / 2 -
             fx_to_int(project_axis(v.y, v.z, g_cam.focal));
        if ((unsigned)sx < MW_SCREEN_W && (unsigned)sy < MW_SCREEN_H) {
            mw_fb_pixel(sx, sy, g_star_bright[i]);
            if (g_star_bright[i] >= 13)
                mw_fb_pixel(sx + 1, sy, g_star_bright[i] - 3);
        }
    }

    draw_sun(view_of_dir(&g_cam, mw_sun_dir));
}

static void draw_sky(void)
{
    if (g_cam.space)
        draw_sky_space();
    else
        draw_sky_gradient();
}

void mw_render_begin(const mw_camera *cam)
{
    g_cam = *cam;
    if (g_cam.focal <= 0)
        g_cam.focal = FX(MW_FOCAL);

    /* La base y las normales del frustum se calculan una vez por frame. */
    camera_basis(&g_cam, &g_basis_r, &g_basis_u, &g_basis_f);
    g_basis_valid = 1;
    g_side_nz = fx_div((fx)(MW_SCREEN_W << 15), g_cam.focal);
    g_vert_nz = fx_div((fx)(MW_SCREEN_H << 15), g_cam.focal);

    g_fog_index = g_fog_override ? g_fog_override
                                 : (g_cam.space ? MW_FOG_SPACE : MW_FOG_INDEX);

#if MW_USE_ZBUF
    memset(mw_zbuf, 0, sizeof(mw_zbuf));
#endif
    mw_region_screen(&g_region);
    defer_reset();   /* un frame sin mw_render_end() no arrastra agua */

    mw_stats.triangles = 0;
    mw_stats.portals = 0;
    mw_stats.draw_calls = 0;
    mw_render_clear_lights();

    if (g_backend) {
        /* El framebuffer 8bpp queda solo para el HUD/overlay. */
        mw_fb_clear((u8)MW_HUD_TRANSPARENT);
        g_backend->begin(&g_cam);
        return;
    }

    draw_sky();
}

void mw_render_set_region(const mw_region *r)
{
    if (!r) {
        mw_region_screen(&g_region);
        if (g_backend && g_backend->set_region)
            g_backend->set_region(&g_region);
        return;
    }
    if (r->n < 3 || r->maxx < r->minx || r->maxy < r->miny) {
        /* Region vacia: no dibujar nada. */
        g_region = *r;
        g_region.minx = 0;
        g_region.miny = 0;
        g_region.maxx = -1;
        g_region.maxy = -1;
        if (g_backend && g_backend->set_region)
            g_backend->set_region(&g_region);
        return;
    }
    g_region = *r;
    if (g_backend && g_backend->set_region)
        g_backend->set_region(&g_region);
}

const mw_region *mw_render_get_region(void)
{
    return &g_region;
}

const mw_camera *mw_render_camera(void)
{
    return &g_cam;
}

/* ------------------------------------------------------------------------- */
/* Recorte 3D contra los planos del frustum                                  */
/* ------------------------------------------------------------------------- */
static view_vert view_lerp(const view_vert *a, const view_vert *b, fx t)
{
    view_vert o;
    o.x = a->x + fx_mul(b->x - a->x, t);
    o.y = a->y + fx_mul(b->y - a->y, t);
    o.z = a->z + fx_mul(b->z - a->z, t);
    o.u = a->u + fx_mul(b->u - a->u, t);
    o.v = a->v + fx_mul(b->v - a->v, t);
    o.shade = a->shade + fx_mul(b->shade - a->shade, t);
    o.fog = a->fog + fx_mul(b->fog - a->fog, t);
    return o;
}

static int clip_view_plane(const view_vert *in, int n, view_vert *out,
                           fx nx, fx ny, fx nz)
{
    s64 d[MW_MAX_VIEW_POLY + 2];
    int i, m = 0;

    for (i = 0; i < n; ++i)
        d[i] = (s64)nx * in[i].x + (s64)ny * in[i].y + (s64)nz * in[i].z;

    for (i = 0; i < n; ++i) {
        int j = (i + 1) % n;
        int di = (d[i] >= 0);
        int dj = (d[j] >= 0);

        if (di)
            out[m++] = in[i];

        if (di != dj) {
            s64 den = d[i] - d[j];
            fx t = 0;
            if (den != 0)
                t = (fx)((d[i] << 16) / den);
            out[m++] = view_lerp(&in[i], &in[j], t);
        }
    }

    return m;
}

/* Recorta el poligono contra el plano near (z >= FX_ONE). */
static int clip_near(const view_vert *in, int n, view_vert *out)
{
    s64 d[MW_MAX_VIEW_POLY + 2];
    int i, m = 0;

    for (i = 0; i < n; ++i)
        d[i] = (s64)in[i].z - FX_ONE;

    for (i = 0; i < n; ++i) {
        int j = (i + 1) % n;
        int di = (d[i] >= 0);
        int dj = (d[j] >= 0);

        if (di)
            out[m++] = in[i];

        if (di != dj) {
            s64 den = d[i] - d[j];
            fx t = 0;
            if (den != 0)
                t = (fx)((d[i] << 16) / den);
            out[m++] = view_lerp(&in[i], &in[j], t);
        }
    }

    return m;
}

/* ------------------------------------------------------------------------- */
/* Proyeccion                                                                */
/* ------------------------------------------------------------------------- */
/*
 * Proyecta un eje: (coord * focal) / z. El producto se hace en 64 bits antes
 * de dividir; hacer fx_mul(coord, focal) primero desbordaba en cuanto
 * |coord| > 256 u aunque coord/z estuviera dentro de pantalla.
 */
static fx project_axis(fx coord, fx z, fx focal)
{
    if (z == 0)
        return 0;
    return (fx)(((s64)coord * focal) / z);
}

/* Reciproco rapido de z (z >= FX_ONE) usando division de 32 bits. */
static fx fast_inv_z(fx z)
{
    u32 uz;
    int s = 0;

    if (z <= FX_ONE)
        return FX_ONE;
    uz = (u32)z;
    while (uz > 0xFFFFu) {
        uz >>= 1;
        ++s;
    }
    return (fx)((0xFFFFFFFFu / uz) >> s);
}

static void project_vert(const view_vert *v, screen_vert *s)
{
    fx iz;
    fx sx = (fx)(MW_SCREEN_W << 15) +
            project_axis(v->x, v->z, g_cam.focal);
    fx sy = (fx)(MW_SCREEN_H << 15) -
            project_axis(v->y, v->z, g_cam.focal);

    s->x = sx;
    s->y = sy;
    s->u = v->u;
    s->v = v->v;
    s->shade = v->shade;
    s->fog = v->fog;

    iz = (v->z > 0) ? fast_inv_z(v->z) : 0;
    if (iz < 0) iz = 0;
    if (iz > FX_ONE) iz = FX_ONE;
    s->invz = iz;
}

/* ------------------------------------------------------------------------- */
/* Regiones convexas                                                         */
/* ------------------------------------------------------------------------- */
void mw_region_bbox(mw_region *r)
{
    int i;

    if (r->n < 3) {
        r->minx = 0; r->maxx = -1; r->miny = 0; r->maxy = -1;
        return;
    }

    r->minx = MW_SCREEN_W;
    r->maxx = -1;
    r->miny = MW_SCREEN_H;
    r->maxy = -1;

    for (i = 0; i < r->n; ++i) {
        int x = fx_to_int(r->x[i]);
        int y = fx_to_int(r->y[i]);
        if (x < r->minx) r->minx = x;
        if (x > r->maxx) r->maxx = x;
        if (y < r->miny) r->miny = y;
        if (y > r->maxy) r->maxy = y;
    }

    if (r->minx < 0) r->minx = 0;
    if (r->miny < 0) r->miny = 0;
    if (r->maxx >= MW_SCREEN_W) r->maxx = MW_SCREEN_W - 1;
    if (r->maxy >= MW_SCREEN_H) r->maxy = MW_SCREEN_H - 1;
}

static int region_from_poly(mw_region *r, const fx *xs, const fx *ys, int n)
{
    s64 area = 0;
    int i;

    if (n < 3 || n > MW_REGION_MAX)
        return 0;

    for (i = 0; i < n; ++i) {
        int j = (i + 1) % n;
        area += (s64)(xs[i] >> 8) * (ys[j] >> 8) -
                (s64)(xs[j] >> 8) * (ys[i] >> 8);
    }

    if (area == 0)
        return 0;

    r->n = n;
    if (area > 0) {
        for (i = 0; i < n; ++i) {
            r->x[i] = xs[i];
            r->y[i] = ys[i];
        }
    } else {
        for (i = 0; i < n; ++i) {
            r->x[i] = xs[n - 1 - i];
            r->y[i] = ys[n - 1 - i];
        }
    }
    r->fullscreen = 0;
    mw_region_bbox(r);
    return (r->maxx >= r->minx && r->maxy >= r->miny);
}

void mw_region_screen(mw_region *r)
{
    r->n = 4;
    r->x[0] = 0;                       r->y[0] = 0;
    r->x[1] = (fx)(MW_SCREEN_W << 16); r->y[1] = 0;
    r->x[2] = (fx)(MW_SCREEN_W << 16); r->y[2] = (fx)(MW_SCREEN_H << 16);
    r->x[3] = 0;                       r->y[3] = (fx)(MW_SCREEN_H << 16);
    r->minx = 0;
    r->miny = 0;
    r->maxx = MW_SCREEN_W - 1;
    r->maxy = MW_SCREEN_H - 1;
    r->fullscreen = 1;
}

/* d = cross(b-a, p-a) usando coords 8.8 para no desbordar. */
static s64 edge_dist(fx px, fx py, fx ax, fx ay, fx bx, fx by)
{
    s64 pX = px >> 8, pY = py >> 8;
    s64 aX = ax >> 8, aY = ay >> 8;
    s64 bX = bx >> 8, bY = by >> 8;
    return (bX - aX) * (pY - aY) - (bY - aY) * (pX - aX);
}

static int clip_region_edge(const fx *ix, const fx *iy, int n,
                            fx ax, fx ay, fx bx, fx by,
                            fx *ox, fx *oy)
{
    s64 d[MW_POLY_TMP];
    int i, m = 0;

    if (n > MW_POLY_TMP - 1)
        return 0;

    for (i = 0; i < n; ++i)
        d[i] = edge_dist(ix[i], iy[i], ax, ay, bx, by);

    for (i = 0; i < n; ++i) {
        int j = (i + 1) % n;
        int di = (d[i] >= 0);
        int dj = (d[j] >= 0);

        if (di) {
            ox[m] = ix[i];
            oy[m] = iy[i];
            ++m;
        }

        if (di != dj) {
            s64 den = d[i] - d[j];
            fx t = 0;
            if (den != 0)
                t = (fx)((d[i] << 16) / den);
            ox[m] = ix[i] + fx_mul(ix[j] - ix[i], t);
            oy[m] = iy[i] + fx_mul(iy[j] - iy[i], t);
            ++m;
        }
    }

    return m;
}

int mw_region_intersect(mw_region *out, const mw_region *a,
                        const mw_region *b)
{
    fx xs[MW_POLY_TMP], ys[MW_POLY_TMP];
    fx tx[MW_POLY_TMP], ty[MW_POLY_TMP];
    int n, i;

    if (!a || !b || a->n < 3 || b->n < 3 ||
        a->maxx < a->minx || b->maxx < b->minx)
        return 0;

    if (b->fullscreen) {
        *out = *a;
        return 1;
    }
    if (a->fullscreen) {
        *out = *b;
        return 1;
    }

    /* Bounding-box reject. */
    if (a->minx > b->maxx || b->minx > a->maxx ||
        a->miny > b->maxy || b->miny > a->maxy)
        return 0;

    n = a->n;
    for (i = 0; i < n; ++i) {
        xs[i] = a->x[i];
        ys[i] = a->y[i];
    }

    for (i = 0; i < b->n && n >= 3; ++i) {
        int j = (i + 1) % b->n;
        n = clip_region_edge(xs, ys, n,
                             b->x[i], b->y[i], b->x[j], b->y[j],
                             tx, ty);
        {
            int k;
            for (k = 0; k < n; ++k) {
                xs[k] = tx[k];
                ys[k] = ty[k];
            }
        }
    }

    if (n < 3)
        return 0;

    return region_from_poly(out, xs, ys, n);
}

/* ------------------------------------------------------------------------- */
/* Recorte 2D de triangulos contra la region                                 */
/* ------------------------------------------------------------------------- */
static screen_vert svert_lerp(const screen_vert *a, const screen_vert *b, fx t)
{
    screen_vert o;
    o.x = a->x + fx_mul(b->x - a->x, t);
    o.y = a->y + fx_mul(b->y - a->y, t);
    o.u = a->u + fx_mul(b->u - a->u, t);
    o.v = a->v + fx_mul(b->v - a->v, t);
    o.shade = a->shade + fx_mul(b->shade - a->shade, t);
    o.fog = a->fog + fx_mul(b->fog - a->fog, t);
    o.invz = a->invz + fx_mul(b->invz - a->invz, t);
    return o;
}

static int clip_screen_edge(const screen_vert *in, int n, screen_vert *out,
                            fx ax, fx ay, fx bx, fx by)
{
    s64 d[MW_SCREEN_POLY_MAX + 2];
    int i, m = 0;

    if (n > MW_SCREEN_POLY_MAX)
        return 0;

    for (i = 0; i < n; ++i)
        d[i] = edge_dist(in[i].x, in[i].y, ax, ay, bx, by);

    for (i = 0; i < n; ++i) {
        int j = (i + 1) % n;
        int di = (d[i] >= 0);
        int dj = (d[j] >= 0);

        if (di)
            out[m++] = in[i];

        if (di != dj) {
            s64 den = d[i] - d[j];
            fx t = 0;
            if (den != 0)
                t = (fx)((d[i] << 16) / den);
            out[m++] = svert_lerp(&in[i], &in[j], t);
        }
    }

    return m;
}

/* ------------------------------------------------------------------------- */
/* Rasterizado de un triangulo afin                                         */
/* ------------------------------------------------------------------------- */
/*
 * Arista incremental: x(y) avanza con paso constante. Una division por
 * arista y triangulo, no una por scanline.
 */
typedef struct {
    fx x;
    fx dxdy;
    int active;
} edge_dda;

static void edge_dda_init(edge_dda *e, const screen_vert *a,
                          const screen_vert *b, fx ys)
{
    fx dy = b->y - a->y;

    if (dy <= 0) {
        e->x = a->x;
        e->dxdy = 0;
        e->active = 0;
        return;
    }
    e->dxdy = fx_div(b->x - a->x, dy);
    e->x = a->x + fx_mul(ys - a->y, e->dxdy);
    e->active = 1;
}

static fx edge_dda_step(edge_dda *e)
{
    fx x = e->x;
    if (e->active)
        e->x += e->dxdy;
    return x;
}

/*
 * Gradientes de un atributo afin. (x,y) van en 8.8 y area es el
 * determinante en 8.8^2; el resultado queda en 16.16 por pixel.
 * 8.8 conserva subpixel (los triangulos finos no pierden el gradiente) y
 * el rango de s64 sobra para 320x200.
 */
/*
 * Reciproco normalizado del area: reemplaza las 10 divisiones s64 de
 * plane_gx/plane_gy por una sola division y 10 multiplicaciones.
 */
typedef struct {
    s64 area;
    s64 inv;      /* signo incluido en [2^22, 2^23] */
    int rshift;
} area_recip;

static void area_recip_init(area_recip *ar, s64 area)
{
    u64 aa = (u64)(area < 0 ? -area : area);
    int sh = 38;
    u64 inv;

    ar->area = area;
    while (aa > 0xFFFFFFull) {
        aa >>= 1;
        ++sh;
    }
    while (aa < 0x800000ull) {
        aa <<= 1;
        --sh;
    }
    inv = (1ull << 46) / aa;
    ar->inv = (area < 0) ? -(s64)inv : (s64)inv;
    ar->rshift = sh;
}

static fx plane_grad(s64 num, const area_recip *ar)
{
    int rs = ar->rshift;
    /* Normaliza num si supera 2^38 para evitar overflow y __divdi3. */
    while (rs > 0 && ((num >> 38) != 0 && (num >> 38) != -1)) {
        num >>= 1;
        --rs;
    }
    if (rs <= 0)
        return 0;
    return (fx)((num * ar->inv) >> rs);
}

static fx plane_gx(s64 x0, s64 y0, s64 x1, s64 y1, s64 x2, s64 y2,
                   const area_recip *ar, fx a0, fx a1, fx a2)
{
    s64 num = ((s64)a1 - a0) * (y2 - y0) - ((s64)a2 - a0) * (y1 - y0);
    (void)x0; (void)x1; (void)x2;
    return plane_grad(num, ar);
}

static fx plane_gy(s64 x0, s64 y0, s64 x1, s64 y1, s64 x2, s64 y2,
                   const area_recip *ar, fx a0, fx a1, fx a2)
{
    s64 num = ((s64)a2 - a0) * (x1 - x0) - ((s64)a1 - a0) * (x2 - x0);
    (void)y0; (void)y1; (void)y2;
    return plane_grad(num, ar);
}

/*
 * thr = floor(fg*64 / (15*65536)) sin division de 64 bits.
 * fg se acota a [0,15] y el numerador resultante es <= 1023, asi que la
 * division por 15 se hace con la constante magica exacta (n*34953)>>19.
 */
static int fog_threshold(fx fg)
{
    s64 n;

    if (fg < 0)
        fg = 0;
    else if (fg > 15 * FX_ONE)
        fg = 15 * FX_ONE;
    n = ((s64)(fg >> 16)) * 64 + (((s64)(fg & 0xFFFF) * 64) >> 16);
    return (int)((n * 34953) >> 19);
}

static fx fog_clamp_fx(s64 v)
{
    if (v > 0x3FFFFFFFll) return 0x3FFFFFFF;
    if (v < -0x3FFFFFFFll) return -0x3FFFFFFF;
    return (fx)v;
}

/*
 * Rasteriza un triangulo afin.
 *
 * Orden del bucle por pixel (optimizacion F1 de la ronda 9):
 *   1. test de profundidad primero; si falla no se toca la textura,
 *   2. solo los pixeles visibles hacen fetch de textura y sombreado,
 *   3. caminos rapidos por span: niebla total (color constante, sin textura)
 *      y sin niebla (sin umbral ni dithering),
 *   4. nivel de mipmap y luz global se eligen una vez por triangulo/span.
 * El resultado visible es identico al rasterizador anterior.
 */
static MW_HOT_CODE void raster_tri(screen_vert *v0, screen_vert *v1, screen_vert *v2,
                                   const mw_texture *tex)
{
#if !MW_USE_ZBUF
    (void)v0; (void)v1; (void)v2; (void)tex;
    return;
#else
    screen_vert p[3];
    edge_dda e_left, e_ra, e_rb;
    s64 area;
    fx gx_u, gy_u, gx_v, gy_v, gx_sh, gy_sh, gx_fg, gy_fg, gx_iz, gy_iz;
    fx row_u, row_v, row_sh, row_fg, row_iz;
    fx ys0;
    const u8 *tpix;
    const u8 *flat_slut = MW_NULL;
    int tw, twm, thm, mipshift;
    int mip_lvl = 0;
    int fast_opaque;
    int is_64;
    int const_fog;
    int y, y0, y1;

    p[0] = *v0;
    p[1] = *v1;
    p[2] = *v2;

    /* Ordenar por Y (3 elementos). */
    if (p[0].y > p[1].y) { screen_vert t = p[0]; p[0] = p[1]; p[1] = t; }
    if (p[1].y > p[2].y) { screen_vert t = p[1]; p[1] = p[2]; p[2] = t; }
    if (p[0].y > p[1].y) { screen_vert t = p[0]; p[0] = p[1]; p[1] = t; }

    y0 = (p[0].y + FX_HALF) >> 16;
    y1 = (p[2].y - FX_HALF) >> 16;
    if (y0 < g_region.miny) y0 = g_region.miny;
    if (y1 > g_region.maxy) y1 = g_region.maxy;
    if (y0 > y1)
        return;

    {
        s64 X0 = p[0].x >> 8, Y0 = p[0].y >> 8;
        s64 X1 = p[1].x >> 8, Y1 = p[1].y >> 8;
        s64 X2 = p[2].x >> 8, Y2 = p[2].y >> 8;
        area_recip ar;

        area = (X1 - X0) * (Y2 - Y0) - (X2 - X0) * (Y1 - Y0);
        if (area == 0)
            return;
        area_recip_init(&ar, area);

        /* Gradientes del plano afin: constantes para todo el triangulo. */
        gx_u  = plane_gx(X0, Y0, X1, Y1, X2, Y2, &ar, p[0].u, p[1].u, p[2].u);
        gy_u  = plane_gy(X0, Y0, X1, Y1, X2, Y2, &ar, p[0].u, p[1].u, p[2].u);
        gx_v  = plane_gx(X0, Y0, X1, Y1, X2, Y2, &ar, p[0].v, p[1].v, p[2].v);
        gy_v  = plane_gy(X0, Y0, X1, Y1, X2, Y2, &ar, p[0].v, p[1].v, p[2].v);
        gx_sh = plane_gx(X0, Y0, X1, Y1, X2, Y2, &ar,
                         p[0].shade, p[1].shade, p[2].shade);
        gy_sh = plane_gy(X0, Y0, X1, Y1, X2, Y2, &ar,
                         p[0].shade, p[1].shade, p[2].shade);
        gx_fg = plane_gx(X0, Y0, X1, Y1, X2, Y2, &ar,
                         p[0].fog, p[1].fog, p[2].fog);
        gy_fg = plane_gy(X0, Y0, X1, Y1, X2, Y2, &ar,
                         p[0].fog, p[1].fog, p[2].fog);
        gx_iz = plane_gx(X0, Y0, X1, Y1, X2, Y2, &ar,
                         p[0].invz, p[1].invz, p[2].invz);
        gy_iz = plane_gy(X0, Y0, X1, Y1, X2, Y2, &ar,
                         p[0].invz, p[1].invz, p[2].invz);
    }

    /*
     * Nivel de mipmap: depende solo del gradiente de textura del triangulo,
     * no de la scanline. Se elige una vez y no por span.
     */
    {
        fx mag = (gx_u < 0) ? -gx_u : gx_u;
        fx magv = (gx_v < 0) ? -gx_v : gx_v;

        if (magv > mag)
            mag = magv;
        while (mip_lvl + 1 < tex->mip_count && mag >= (fx)(2 << 16)) {
            mag >>= 1;
            ++mip_lvl;
        }
        tpix = tex->pixels;
        tw = tex->w;
        twm = tex->wmask;
        thm = tex->hmask;
        mipshift = 0;
        if (mip_lvl > 0 && tex->mip[mip_lvl]) {
            tpix = tex->mip[mip_lvl];
            tw = tex->mip_w[mip_lvl];
            twm = tw - 1;
            thm = tex->mip_h[mip_lvl] - 1;
            mipshift = mip_lvl;
        }
    }
    fast_opaque = !tex->masked && !tex->transparent;
    is_64 = (tw == 64 && thm == 63 && mipshift == 0);
    const_fog = (gx_fg == 0 && gy_fg == 0);
    if (gx_sh == 0 && gy_sh == 0 &&
        p[0].shade == p[1].shade && p[1].shade == p[2].shade) {
        int ti = (int)(p[0].shade >> 16);
        if (ti < 0) ti = 0;
        else if (ti > 15) ti = 15;
        flat_slut = mw_shade_lut[g_light_lut[ti]];
    }

    ys0 = (fx)(((s64)y0 << 16) + FX_HALF);

    /* Valor de cada atributo en x=0 para la primera scanline; por fila se
     * avanza con gy. */
    row_u  = (fx)((s64)p[0].u  - (((s64)gx_u  * p[0].x) >> 16) +
                  (((s64)gy_u  * (ys0 - p[0].y)) >> 16));
    row_v  = (fx)((s64)p[0].v  - (((s64)gx_v  * p[0].x) >> 16) +
                  (((s64)gy_v  * (ys0 - p[0].y)) >> 16));
    row_sh = (fx)((s64)p[0].shade - (((s64)gx_sh * p[0].x) >> 16) +
                  (((s64)gy_sh * (ys0 - p[0].y)) >> 16));
    row_fg = (fx)((s64)p[0].fog - (((s64)gx_fg * p[0].x) >> 16) +
                  (((s64)gy_fg * (ys0 - p[0].y)) >> 16));
    row_iz = (fx)((s64)p[0].invz - (((s64)gx_iz * p[0].x) >> 16) +
                  (((s64)gy_iz * (ys0 - p[0].y)) >> 16));

    edge_dda_init(&e_left, &p[0], &p[2], ys0);
    edge_dda_init(&e_ra, &p[0], &p[1], ys0);
    edge_dda_init(&e_rb, &p[1], &p[2], ys0);

    for (y = y0; y <= y1; ++y) {
        fx ys = (fx)(((s64)y << 16) + FX_HALF);
        fx lx;
        fx ra;
        fx rb;
        fx rx;
        fx u, v, sh, fg, iz;
        int x0, x1, x, thr;
        s64 rem, fstep;
        u8 *row;
        u16 *zrow;
        const u8 *drow;

        /* La fila corresponde a y: se avanza al entrar, de modo que los
         * `continue` de spans vacios no descuadren las filas siguientes. */
        if (y != y0) {
            row_u  += gy_u;
            row_v  += gy_v;
            row_sh += gy_sh;
            row_fg += gy_fg;
            row_iz += gy_iz;
        }

        lx = edge_dda_step(&e_left);
        ra = edge_dda_step(&e_ra);
        rb = edge_dda_step(&e_rb);
        rx = (ys < p[1].y) ? ra : rb;

        {
            fx span;
            if (lx > rx) { fx t = lx; lx = rx; rx = t; }
            span = rx - lx;
            if (span <= 0)
                continue;
        }

        x0 = (int)((lx + 0xFFFF) >> 16);
        x1 = (int)((rx - 1) >> 16);
        if (x0 < g_region.minx) x0 = g_region.minx;
        if (x1 > g_region.maxx) x1 = g_region.maxx;
        if (x0 > x1)
            continue;

        MW_PROF_ADD(spans, 1);
        MW_PROF_ADD(pixels_shaded, x1 - x0 + 1);
        MW_PROF_ADD(mip_samples[mip_lvl], 1);

        {
            fx xs = (fx)((s64)x0 << 16);
            u  = (fx)((s64)row_u  + (((s64)gx_u  * xs) >> 16));
            v  = (fx)((s64)row_v  + (((s64)gx_v  * xs) >> 16));
            sh = (fx)((s64)row_sh + (((s64)gx_sh * xs) >> 16));
            fg = (fx)((s64)row_fg + (((s64)gx_fg * xs) >> 16));
            iz = (fx)((s64)row_iz + (((s64)gx_iz * xs) >> 16));
        }

        row = &mw_fb[y * MW_SCREEN_W];
        zrow = &mw_zbuf[y * MW_SCREEN_W];
        drow = &mw_bayer8[(y & 7) << 3];

        if (fast_opaque) {
            s64 fge = (s64)fg + (s64)gx_fg * (x1 - x0);
            fx fg_lo = fog_clamp_fx(fg < fge ? fg : fge);
            fx fg_hi = fog_clamp_fx(fg > fge ? fg : fge);

            if (fog_threshold(fg_lo) >= 64) {
                /* Niebla total: todos los pixeles del span son del color de
                 * niebla; basta el z-test y escribir el color. */
                for (x = x0; x <= x1; ++x) {
                    u16 z = (iz >= FX_ONE) ? 0xFFFF : (u16)iz;

                    MW_PROF_ADD(pixels_ztested, 1);
                    if (z > zrow[x]) {
                        zrow[x] = z;
                        row[x] = g_fog_index;
                        MW_PROF_ADD(pixels_written, 1);
                    } else {
                        MW_PROF_ADD(pixels_zrejected, 1);
                    }
                    iz += gx_iz;
                }
            } else if (fg_hi <= 0) {
                /* Sin niebla: no hay umbral ni dithering que evaluar. */
                if (flat_slut && is_64) {
                    for (x = x0; x <= x1; ++x) {
                        u16 z = (iz >= FX_ONE) ? 0xFFFF : (u16)iz;

                        MW_PROF_ADD(pixels_ztested, 1);
                        if (z > zrow[x]) {
                            u8 c = tpix[((v >> 10) & 0xFC0) | ((u >> 16) & 63)];
                            MW_PROF_ADD(pixels_texels, 1);
                            zrow[x] = z;
                            row[x] = flat_slut[c];
                            MW_PROF_ADD(pixels_written, 1);
                        } else {
                            MW_PROF_ADD(pixels_zrejected, 1);
                        }
                        u += gx_u; v += gx_v; iz += gx_iz;
                    }
                } else {
                    for (x = x0; x <= x1; ++x) {
                        u16 z = (iz >= FX_ONE) ? 0xFFFF : (u16)iz;

                        MW_PROF_ADD(pixels_ztested, 1);
                        if (z > zrow[x]) {
                            int ti = (int)(sh >> 16);
                            int tx = (int)((u >> (16 + mipshift)) & twm);
                            int ty = (int)((v >> (16 + mipshift)) & thm);
                            u8 c = tpix[ty * tw + tx];

                            MW_PROF_ADD(pixels_texels, 1);
                            if (ti < 0) ti = 0;
                            else if (ti > 15) ti = 15;
                            c = mw_shade_lut[g_light_lut[ti]][c];
                            zrow[x] = z;
                            row[x] = c;
                            MW_PROF_ADD(pixels_written, 1);
                        } else {
                            MW_PROF_ADD(pixels_zrejected, 1);
                        }
                        u += gx_u; v += gx_v; sh += gx_sh; iz += gx_iz;
                    }
                }
            } else if (const_fog) {
                /* Niebla constante: evita rem/fstep/while por pixel. */
                thr = fog_threshold(fg_lo);
                for (x = x0; x <= x1; ++x) {
                    u16 z = (iz >= FX_ONE) ? 0xFFFF : (u16)iz;

                    MW_PROF_ADD(pixels_ztested, 1);
                    if (z > zrow[x]) {
                        u8 c;
                        if (drow[x & 7] < thr) {
                            c = g_fog_index;
                        } else {
                            int tx = (int)((u >> (16 + mipshift)) & twm);
                            int ty = (int)((v >> (16 + mipshift)) & thm);
                            c = tpix[ty * tw + tx];
                            MW_PROF_ADD(pixels_texels, 1);
                            if (flat_slut) {
                                c = flat_slut[c];
                            } else {
                                int ti = (int)(sh >> 16);
                                if (ti < 0) ti = 0;
                                else if (ti > 15) ti = 15;
                                c = mw_shade_lut[g_light_lut[ti]][c];
                            }
                        }
                        zrow[x] = z;
                        row[x] = c;
                        MW_PROF_ADD(pixels_written, 1);
                    } else {
                        MW_PROF_ADD(pixels_zrejected, 1);
                    }
                    u += gx_u; v += gx_v; sh += gx_sh; iz += gx_iz;
                }
            } else {
                /* Niebla ditherizada: z-test antes de textura y sombreado. */
                thr = fog_threshold(fg);
                rem = (s64)fg * 64 - (s64)thr * (15 * FX_ONE);
                fstep = (s64)gx_fg * 64;

                for (x = x0; x <= x1; ++x) {
                    u16 z = (iz >= FX_ONE) ? 0xFFFF : (u16)iz;

                    MW_PROF_ADD(pixels_ztested, 1);
                    if (z > zrow[x]) {
                        int ti = (int)(sh >> 16);
                        int tx = (int)((u >> (16 + mipshift)) & twm);
                        int ty = (int)((v >> (16 + mipshift)) & thm);
                        u8 c = tpix[ty * tw + tx];

                        MW_PROF_ADD(pixels_texels, 1);
                        if (ti < 0) ti = 0;
                        else if (ti > 15) ti = 15;
                        c = mw_shade_lut[g_light_lut[ti]][c];
                        if (drow[x & 7] < thr)
                            c = g_fog_index;
                        zrow[x] = z;
                        row[x] = c;
                        MW_PROF_ADD(pixels_written, 1);
                    } else {
                        MW_PROF_ADD(pixels_zrejected, 1);
                    }

                    u += gx_u; v += gx_v; sh += gx_sh; fg += gx_fg; iz += gx_iz;
                    rem += fstep;
                    while (rem >= (s64)(15 * FX_ONE)) { rem -= 15 * FX_ONE; ++thr; }
                    while (rem < 0) { rem += 15 * FX_ONE; --thr; }
                }
            }
            continue;
        }

        /* Camino general: texturas con mascara (billboards) o transparentes
         * (agua). Se conserva el orden original para no alterar el dithering
         * ni el conteo de pixeles enmascarados. */
        thr = fog_threshold(fg);
        rem = (s64)fg * 64 - (s64)thr * (15 * FX_ONE);
        fstep = (s64)gx_fg * 64;

        for (x = x0; x <= x1; ++x) {
            int ti = (int)(sh >> 16);
            int tx = (int)((u >> (16 + mipshift)) & twm);
            int ty = (int)((v >> (16 + mipshift)) & thm);
            u8 c = tpix[ty * tw + tx];

            MW_PROF_ADD(pixels_texels, 1);

            if (!(tex->masked && c == 0)) {
                u16 z;

                MW_PROF_ADD(pixels_ztested, 1);

                if (ti < 0) ti = 0;
                else if (ti > 15) ti = 15;

                c = mw_shade_lut[g_light_lut[ti]][c];

                if (drow[x & 7] < thr)
                    c = g_fog_index;

                z = (iz >= FX_ONE) ? 0xFFFF : (u16)iz;
                if (z > zrow[x]) {
                    if (tex->transparent) {
                        /* Mezcla retro por dithering: no escribe z para no
                         * tapar lo que hay detras. */
                        if (drow[x & 7] < 32) {
                            row[x] = c;
                            MW_PROF_ADD(pixels_written, 1);
                        }
                    } else {
                        zrow[x] = z;
                        row[x] = c;
                        MW_PROF_ADD(pixels_written, 1);
                    }
                } else {
                    MW_PROF_ADD(pixels_zrejected, 1);
                }
            }

            u += gx_u; v += gx_v; sh += gx_sh; fg += gx_fg; iz += gx_iz;

            rem += fstep;
            while (rem >= (s64)(15 * FX_ONE)) { rem -= 15 * FX_ONE; ++thr; }
            while (rem < 0) { rem += 15 * FX_ONE; --thr; }
        }
    }
#endif /* MW_USE_ZBUF */
}

/* ------------------------------------------------------------------------- */
/* Emision de poligonos ya en espacio de vista                               */
/* ------------------------------------------------------------------------- */
static void emit_view_poly(view_vert *poly, int n, int texture)
{
    view_vert a[MW_MAX_VIEW_POLY], b[MW_MAX_VIEW_POLY];
    view_vert *in = a, *out = b;
    screen_vert sp[MW_SCREEN_POLY_MAX + 2];
    int i;

    if (n < 3)
        return;

    for (i = 0; i < n; ++i)
        a[i] = poly[i];

    /* Frustum: near (z >= 1.0) + 4 planos laterales precalculados.
     * Outcodes de 5 bits: descarte o aceptacion trivial sin recortar. */
    {
        fx side_nz = g_side_nz;
        fx vert_nz = g_vert_nz;
        unsigned all_out = 0x1Fu;
        unsigned any_out = 0u;

        for (i = 0; i < n; ++i) {
            unsigned mask = 0u;
            if (in[i].z < FX_ONE)
                mask |= 1u;
            if ((s64)in[i].x * FX_ONE + (s64)side_nz * in[i].z < 0)
                mask |= 2u;
            if ((s64)-in[i].x * FX_ONE + (s64)side_nz * in[i].z < 0)
                mask |= 4u;
            if ((s64)in[i].y * FX_ONE + (s64)vert_nz * in[i].z < 0)
                mask |= 8u;
            if ((s64)-in[i].y * FX_ONE + (s64)vert_nz * in[i].z < 0)
                mask |= 16u;
            all_out &= mask;
            any_out |= mask;
        }
        if (all_out != 0u)
            return;
        if (any_out != 0u) {
            n = clip_near(in, n, out);
            { view_vert *t = in; in = out; out = t; }
            if (n < 3) return;

            n = clip_view_plane(in, n, out, FX_ONE, 0, side_nz);
            { view_vert *t = in; in = out; out = t; }
            if (n < 3) return;

            n = clip_view_plane(in, n, out, -FX_ONE, 0, side_nz);
            { view_vert *t = in; in = out; out = t; }
            if (n < 3) return;

            n = clip_view_plane(in, n, out, 0, FX_ONE, vert_nz);
            { view_vert *t = in; in = out; out = t; }
            if (n < 3) return;

            n = clip_view_plane(in, n, out, 0, -FX_ONE, vert_nz);
            { view_vert *t = in; in = out; out = t; }
            if (n < 3) return;
        }
    }

    for (i = 0; i < n; ++i)
        project_vert(&in[i], &sp[i]);

    if (!g_region.fullscreen) {
        screen_vert tmp[MW_SCREEN_POLY_MAX + 2];
        int all_in = 1;
        int k;

        /* Rechazo por bounding box: el poligono entero esta fuera. */
        {
            int bx0 = (int)(sp[0].x >> 16), bx1 = bx0;
            int by0 = (int)(sp[0].y >> 16), by1 = by0;
            for (k = 1; k < n; ++k) {
                int px = (int)(sp[k].x >> 16);
                int py = (int)(sp[k].y >> 16);
                if (px < bx0) bx0 = px;
                if (px > bx1) bx1 = px;
                if (py < by0) by0 = py;
                if (py > by1) by1 = py;
            }
            if (bx0 > g_region.maxx || bx1 < g_region.minx ||
                by0 > g_region.maxy || by1 < g_region.miny)
                return;
        }

        /*
         * Si todos los vertices estan dentro de todas las aristas, el
         * recorte convexo no puede cambiar nada: se salta.
         */
        for (i = 0; i < g_region.n; ++i) {
            int j = (i + 1) % g_region.n;
            int any_in = 0;
            int outside_all = 1;

            for (k = 0; k < n; ++k) {
                if (edge_dist(sp[k].x, sp[k].y,
                              g_region.x[i], g_region.y[i],
                              g_region.x[j], g_region.y[j]) >= 0)
                    any_in = 1;
                else
                    outside_all = 0;
            }
            if (!any_in)
                return;
            if (!outside_all)
                all_in = 0;
        }

        if (!all_in) {
            for (i = 0; i < g_region.n && n >= 3; ++i) {
                int j = (i + 1) % g_region.n;
                n = clip_screen_edge(sp, n, tmp,
                                     g_region.x[i], g_region.y[i],
                                     g_region.x[j], g_region.y[j]);
                {
                    int q;
                    for (q = 0; q < n; ++q)
                        sp[q] = tmp[q];
                }
            }
        }
    }

    for (i = 1; i + 1 < n; ++i) {
        raster_tri(&sp[0], &sp[i], &sp[i + 1], &mw_textures[texture]);
        mw_stats.triangles++;
        MW_PROF_ADD(triangles, 1);
    }
#ifdef MW_TRACE
    {
        static int trace_count;
        if (trace_count < 80) {
            int bx0 = 32767, bx1 = -32768, by0 = 32767, by1 = -32768;
            int k;
            for (k = 0; k < n; ++k) {
                int sx = sp[k].x >> 16;
                int sy = sp[k].y >> 16;
                if (sx < bx0) bx0 = sx;
                if (sx > bx1) bx1 = sx;
                if (sy < by0) by0 = sy;
                if (sy > by1) by1 = sy;
            }
            printf("[tri] tex=%d n=%d bbox=(%d,%d)-(%d,%d) reg=(%d,%d)-(%d,%d)\n",
                   texture, n, bx0, by0, bx1, by1,
                   g_region.minx, g_region.miny, g_region.maxx, g_region.maxy);
            trace_count++;
        }
    }
#endif
    mw_stats.draw_calls++;
    MW_PROF_ADD(draw_calls, 1);
}

/* ------------------------------------------------------------------------- */
/* Cola de transparentes (agua) del rasterizador software                    */
/* ------------------------------------------------------------------------- */
/*
 * El agua se mezcla por tramado y no escribe z. Si se rasteriza en el orden
 * de emision, el terreno que se dibuja despues y queda DETRAS del agua pasa
 * el z-test y la tapa (la isla perdia casi todo su rio). Con la cola activa
 * (mw_render_set_defer) los triangulos transparentes se guardan en espacio
 * de mundo con su region de portal y se rasterizan en mw_render_end(), tras
 * la geometria opaca: el mismo orden que usa el backend OpenGL.
 * Memoria fija; si la cola se llena, el triangulo se dibuja en el acto
 * (comportamiento anterior).
 */
#if MW_PLATFORM_LOW_MEM
#  define MW_DEFER_TRIS    256
#  define MW_DEFER_REGIONS 4
#elif MW_PLATFORM_MID_MEM
#  define MW_DEFER_TRIS    768
#  define MW_DEFER_REGIONS 8
#else
#  define MW_DEFER_TRIS    2048
#  define MW_DEFER_REGIONS 16
#endif

typedef struct {
    mw_vertex v[3];
    u16 tex;
    u8  region;
    u8  pad;
} defer_tri;

static defer_tri g_defer[MW_DEFER_TRIS];
static mw_region g_defer_regions[MW_DEFER_REGIONS];
static int g_defer_count;
static int g_defer_region_count;
static int g_defer_on;
static int g_defer_flushing;
static u32 g_defer_overflow;

static int region_equal(const mw_region *a, const mw_region *b)
{
    int i;

    if (a->n != b->n || a->fullscreen != b->fullscreen ||
        a->minx != b->minx || a->miny != b->miny ||
        a->maxx != b->maxx || a->maxy != b->maxy)
        return 0;
    for (i = 0; i < a->n && i < MW_REGION_MAX; ++i)
        if (a->x[i] != b->x[i] || a->y[i] != b->y[i])
            return 0;
    return 1;
}

static int defer_push(const mw_vertex *a, const mw_vertex *b,
                      const mw_vertex *c, int texture)
{
    defer_tri *t;
    int r = g_defer_region_count - 1;

    if (g_defer_count >= MW_DEFER_TRIS) {
        g_defer_overflow++;
        return 0;
    }
    if (r < 0 || !region_equal(&g_defer_regions[r], &g_region)) {
        if (g_defer_region_count >= MW_DEFER_REGIONS) {
            g_defer_overflow++;
            return 0;
        }
        r = g_defer_region_count++;
        g_defer_regions[r] = g_region;
    }
    t = &g_defer[g_defer_count++];
    t->v[0] = *a;
    t->v[1] = *b;
    t->v[2] = *c;
    t->tex = (u16)texture;
    t->region = (u8)r;
    return 1;
}

static void defer_reset(void)
{
    g_defer_count = 0;
    g_defer_region_count = 0;
}

void mw_render_set_defer(int on)
{
    g_defer_on = on ? 1 : 0;
    if (!g_defer_on)
        defer_reset();
}

u32 mw_render_defer_overflow(void)
{
    return g_defer_overflow;
}

void mw_render_end(void)
{
    mw_region saved;
    int i;

    if (g_backend || g_defer_count == 0) {
        defer_reset();
        return;
    }
    saved = g_region;
    g_defer_flushing = 1;
    for (i = 0; i < g_defer_count; ++i) {
        const defer_tri *t = &g_defer[i];
        g_region = g_defer_regions[t->region];
        mw_render_tri(&t->v[0], &t->v[1], &t->v[2], t->tex);
    }
    g_defer_flushing = 0;
    g_region = saved;
    defer_reset();
}

static int defer_wanted(int texture)
{
    return g_defer_on && !g_defer_flushing && !g_backend &&
           mw_textures[texture].transparent;
}

/* ------------------------------------------------------------------------- */
/* API publica de dibujo                                                     */
/* ------------------------------------------------------------------------- */
void mw_render_tri(const mw_vertex *a, const mw_vertex *b,
                   const mw_vertex *c, int texture)
{
    view_vert poly[3];
    const mw_vertex *src[3];
    int i;

    if (texture < 0 || texture >= MW_MAX_TEXTURES ||
        mw_textures[texture].pixels == MW_NULL)
        return;

    if (defer_wanted(texture) && defer_push(a, b, c, texture))
        return;

    if (g_backend) {
        if (g_light != 15 || g_light_count > 0) {
            mw_vertex va = *a, vb = *b, vc = *c;
            int sa = light_shade(va.x, va.y, va.z, va.shade);
            int sb = light_shade(vb.x, vb.y, vb.z, vb.shade);
            int sc = light_shade(vc.x, vc.y, vc.z, vc.shade);

            if (g_light != 15) {
                sa = sa * g_light / 15;
                sb = sb * g_light / 15;
                sc = sc * g_light / 15;
            }
            va.shade = (u8)sa;
            vb.shade = (u8)sb;
            vc.shade = (u8)sc;
            g_backend->tri(&va, &vb, &vc, texture, &g_region);
        } else {
            g_backend->tri(a, b, c, texture, &g_region);
        }
        mw_stats.triangles++;
        mw_stats.draw_calls++;
        MW_PROF_ADD(triangles, 1);
        MW_PROF_ADD(draw_calls, 1);
        return;
    }

    src[0] = a;
    src[1] = b;
    src[2] = c;

    for (i = 0; i < 3; ++i) {
        mw_vec3 d = mw_vec3_make(src[i]->x - g_cam.x, src[i]->y - g_cam.y,
                                src[i]->z - g_cam.z);
        poly[i].x = mw_vec3_dot(d, g_basis_r);
        poly[i].y = mw_vec3_dot(d, g_basis_u);
        poly[i].z = mw_vec3_dot(d, g_basis_f);
        poly[i].u = src[i]->u;
        poly[i].v = src[i]->v;
        poly[i].shade = (fx)((s32)light_shade(src[i]->x, src[i]->y,
                                             src[i]->z, src[i]->shade) << 16);
        poly[i].fog = (fx)((s32)src[i]->fog << 16);
    }

    emit_view_poly(poly, 3, texture);
}

void mw_render_quad(const mw_vertex *a, const mw_vertex *b,
                    const mw_vertex *c, const mw_vertex *d, int texture)
{
    view_vert poly[4];
    const mw_vertex *src[4];
    int i;

    if (texture < 0 || texture >= MW_MAX_TEXTURES ||
        mw_textures[texture].pixels == MW_NULL)
        return;

    /* Hardware, o transparente diferido: dos triangulos (mw_render_tri
     * encola, o dibuja en el acto si la cola esta llena). */
    if (g_backend || defer_wanted(texture)) {
        mw_render_tri(a, b, c, texture);
        mw_render_tri(a, c, d, texture);
        return;
    }

    src[0] = a; src[1] = b; src[2] = c; src[3] = d;
    for (i = 0; i < 4; ++i) {
        mw_vec3 dv = mw_vec3_make(src[i]->x - g_cam.x, src[i]->y - g_cam.y,
                                  src[i]->z - g_cam.z);
        poly[i].x = mw_vec3_dot(dv, g_basis_r);
        poly[i].y = mw_vec3_dot(dv, g_basis_u);
        poly[i].z = mw_vec3_dot(dv, g_basis_f);
        poly[i].u = src[i]->u;
        poly[i].v = src[i]->v;
        poly[i].shade = (fx)((s32)light_shade(src[i]->x, src[i]->y,
                                             src[i]->z, src[i]->shade) << 16);
        poly[i].fog = (fx)((s32)src[i]->fog << 16);
    }
    emit_view_poly(poly, 4, texture);
}

#if MW_USE_ZBUF
/* Blit rapido de billboard 2D sin clipping de 5 planos ni area_recip. */
static int sprite_blit_2d(const mw_texture *tex, mw_vec3 c, fx w, fx h,
                          u8 shade, u8 fog)
{
    fx sx_c, sy_c, hw_px, hh_px;
    int x0, y0, x1, y1, ix0, iy0, ix1, iy1, x, y;
    fx du, dv, u0, v0;
    u16 z;
    const u8 *slut;
    int thr;

    if (c.z < FX_ONE || !tex || !tex->pixels || tex->w == 0 || tex->h == 0)
        return 0;

    sx_c = (fx)(MW_SCREEN_W << 15) + project_axis(c.x, c.z, g_cam.focal);
    sy_c = (fx)(MW_SCREEN_H << 15) - project_axis(c.y, c.z, g_cam.focal);
    hw_px = project_axis(w >> 1, c.z, g_cam.focal);
    hh_px = project_axis(h >> 1, c.z, g_cam.focal);
    if (hw_px <= 0 || hh_px <= 0)
        return 0;

    x0 = (int)((sx_c - hw_px) >> 16);
    x1 = (int)((sx_c + hw_px) >> 16);
    y0 = (int)((sy_c - hh_px) >> 16);
    y1 = (int)((sy_c + hh_px) >> 16);
    if (x1 <= x0 || y1 <= y0)
        return 1;
    if (x1 < g_region.minx || x0 > g_region.maxx ||
        y1 < g_region.miny || y0 > g_region.maxy)
        return 1;

    du = fx_div(fx_from_int((s32)tex->w), fx_from_int(x1 - x0));
    dv = fx_div(fx_from_int((s32)tex->h), fx_from_int(y1 - y0));

    ix0 = (x0 < g_region.minx) ? g_region.minx : x0;
    ix1 = (x1 > g_region.maxx) ? g_region.maxx : x1;
    iy0 = (y0 < g_region.miny) ? g_region.miny : y0;
    iy1 = (y1 > g_region.maxy) ? g_region.maxy : y1;

    u0 = fx_mul(fx_from_int(ix0 - x0), du);
    v0 = fx_mul(fx_from_int(iy0 - y0), dv);
    {
        fx iz = fast_inv_z(c.z);
        z = (iz >= FX_ONE) ? 0xFFFF : (u16)iz;
    }
    if (shade > 15) shade = 15;
    slut = mw_shade_lut[g_light_lut[shade]];
    thr = fog_threshold((fx)((s32)fog << 16));

    for (y = iy0; y <= iy1; ++y) {
        int ty = (v0 >> 16);
        u8 *row = &mw_fb[y * MW_SCREEN_W];
        u16 *zrow = &mw_zbuf[y * MW_SCREEN_W];
        const u8 *drow = &mw_bayer8[(y & 7) << 3];
        fx u = u0;

        if (ty >= (int)tex->h) ty = (int)tex->h - 1;
        if (ty < 0) ty = 0;
        for (x = ix0; x <= ix1; ++x) {
            int tx = (u >> 16);
            u8 col;
            if (tx >= (int)tex->w) tx = (int)tex->w - 1;
            if (tx < 0) tx = 0;
            col = tex->pixels[ty * tex->w + tx];
            if (!(tex->masked && col == 0)) {
                if (z > zrow[x]) {
                    col = (drow[x & 7] < thr) ? g_fog_index : slut[col];
                    zrow[x] = z;
                    row[x] = col;
                }
            }
            u += du;
        }
        v0 += dv;
    }
    mw_stats.triangles += 2;
    mw_stats.draw_calls++;
    MW_PROF_ADD(triangles, 2);
    MW_PROF_ADD(draw_calls, 1);
    return 1;
}
#endif

void mw_render_billboard(fx x, fx y, fx z, fx w, fx h,
                         int texture, u8 shade, u8 fog)
{
    view_vert poly[4];
    mw_vec3 c;
    fx hw = w / 2;
    fx cx, cy;
    int i;

    if (texture < 0 || texture >= MW_MAX_TEXTURES ||
        mw_textures[texture].pixels == MW_NULL)
        return;

    shade = (u8)light_shade(x, y + h / 2, z, shade);

    if (g_backend) {
        if (g_light != 15)
            shade = (u8)((int)shade * g_light / 15);
        g_backend->billboard(x, y, z, w, h, texture, shade, fog, &g_region);
        mw_stats.draw_calls++;
        MW_PROF_ADD(draw_calls, 1);
        return;
    }

    {
        mw_vec3 d = mw_vec3_make(x - g_cam.x, y + h / 2 - g_cam.y,
                                z - g_cam.z);
        c.x = mw_vec3_dot(d, g_basis_r);
        c.y = mw_vec3_dot(d, g_basis_u);
        c.z = mw_vec3_dot(d, g_basis_f);
    }
    if (c.z < FX_ONE)
        return;

#if MW_USE_ZBUF
    if (g_region.fullscreen &&
        (texture == MW_TEX_RAIN || texture == MW_TEX_SNOWFLAKE ||
         texture == MW_TEX_SMOKE || texture == MW_TEX_LAVA)) {
        if (sprite_blit_2d(&mw_textures[texture], c, w, h, shade, fog))
            return;
    }
#endif

    cx = c.x;
    cy = c.y;

    poly[0].x = cx - hw; poly[0].y = cy + h / 2; poly[0].z = c.z;
    poly[0].u = 0;       poly[0].v = 0;
    poly[1].x = cx + hw; poly[1].y = cy + h / 2; poly[1].z = c.z;
    poly[1].u = (fx)(mw_textures[texture].w << 16); poly[1].v = 0;
    poly[2].x = cx + hw; poly[2].y = cy - h / 2; poly[2].z = c.z;
    poly[2].u = (fx)(mw_textures[texture].w << 16);
    poly[2].v = (fx)(mw_textures[texture].h << 16);
    poly[3].x = cx - hw; poly[3].y = cy - h / 2; poly[3].z = c.z;
    poly[3].u = 0; poly[3].v = (fx)(mw_textures[texture].h << 16);

    for (i = 0; i < 4; ++i) {
        poly[i].shade = (fx)((s32)shade << 16);
        poly[i].fog = (fx)((s32)fog << 16);
    }

    emit_view_poly(poly, 4, texture);
}

/* ------------------------------------------------------------------------- */
/* Proyeccion de portales                                                    */
/* ------------------------------------------------------------------------- */
int mw_render_project_region(const mw_camera *cam, const mw_vertex *pts,
                             int n, const mw_region *base, mw_region *out)
{
    view_vert poly[MW_MAX_VIEW_POLY];
    view_vert clipped[MW_MAX_VIEW_POLY + 2];
    fx xs[MW_MAX_VIEW_POLY + 2];
    fx ys[MW_MAX_VIEW_POLY + 2];
    mw_region proj;
    mw_vec3 r, u, f;
    int i, m;

    if (n < 3 || n > MW_MAX_VIEW_POLY)
        return 0;

    camera_cached_basis(cam, &r, &u, &f);
    for (i = 0; i < n; ++i) {
        mw_vec3 d = mw_vec3_make(pts[i].x - cam->x, pts[i].y - cam->y,
                                pts[i].z - cam->z);
        poly[i].x = mw_vec3_dot(d, r);
        poly[i].y = mw_vec3_dot(d, u);
        poly[i].z = mw_vec3_dot(d, f);
        poly[i].u = 0;
        poly[i].v = 0;
        poly[i].shade = 0;
        poly[i].fog = 0;
    }

    m = clip_near(poly, n, clipped);
    if (m < 3)
        return 0;

    for (i = 0; i < m; ++i) {
        screen_vert s;
        project_vert(&clipped[i], &s);
        xs[i] = s.x;
        ys[i] = s.y;
    }

    if (!region_from_poly(&proj, xs, ys, m))
        return 0;

    mw_stats.portals++;
    return mw_region_intersect(out, base, &proj);
}

void mw_render_init(void)
{
    u32 s = 0x9E3779B9u;
    int i;

    memset(&mw_stats, 0, sizeof(mw_stats));
    mw_region_screen(&g_region);

    mw_sun_dir = mw_vec3_normalize(mw_vec3_make(FX(0.06), FX(0.86), FX(0.50)));

    /* Estrellas deterministas sobre la esfera celeste. */
    for (i = 0; i < MW_STAR_COUNT; ++i) {
        mw_vec3 v;
        fx len;

        s = s * 1664525u + 1013904223u;
        v.x = (fx)(s & 0xFFFF) * 2 - FX_ONE;
        s = s * 1664525u + 1013904223u;
        v.y = (fx)(s & 0xFFFF) * 2 - FX_ONE;
        s = s * 1664525u + 1013904223u;
        v.z = (fx)(s & 0xFFFF) * 2 - FX_ONE;

        len = mw_vec3_length(v);
        if (len < FX(0.2)) {
            v = mw_vec3_make(FX_ONE, 0, 0);
        } else {
            v = mw_vec3_normalize(v);
        }
        g_stars[i] = v;
        g_star_bright[i] = (u8)(8 + (int)((s >> 8) % 7));
    }
}
