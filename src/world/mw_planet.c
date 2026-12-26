/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_planet.c - Mini planeta procedural con quadtree esferico y niebla.
 *
 * Render sin malla persistente:
 *   - 6 caras de cubo, cada una recorrida como quadtree.
 *   - Un nodo se subdivide si su radio proyectado supera un umbral de pixeles.
 *   - Las hojas generan una rejilla de 4x4 quads muestreando el ruido 3D.
 *   - La niebla (calculada desde el horizonte) oculta los cambios de LOD y
 *     define la distancia de corte: los nodos mas lejanos ni se procesan.
 *
 * RAM constante independientemente del radio del planeta.
 */
#include "mw_planet.h"
#include "mw_noise.h"
#include "mw_texture.h"
#include "mw_palette.h"

#include <string.h>

#ifdef MW_PATCH_DEBUG
#include <stdio.h>
#endif

/* ------------------------------------------------------------------------- */
/* Cubo-esfera                                                               */
/* ------------------------------------------------------------------------- */
static mw_vec3 face_dir(int face, fx u, fx v)
{
    switch (face) {
    case 0:  return mw_vec3_make(FX_ONE, v, -u);        /* +X */
    case 1:  return mw_vec3_make(-FX_ONE, v, u);        /* -X */
    case 2:  return mw_vec3_make(u, FX_ONE, -v);        /* +Y */
    case 3:  return mw_vec3_make(u, -FX_ONE, v);        /* -Y */
    case 4:  return mw_vec3_make(u, v, FX_ONE);         /* +Z */
    default: return mw_vec3_make(-u, v, -FX_ONE);       /* -Z */
    }
}

static mw_vec3 face_uv_dir(int face, fx u, fx v)
{
    return mw_vec3_normalize(face_dir(face, u, v));
}

static void cache_clear(void);

/* ------------------------------------------------------------------------- */
/* Terreno procedural 3D                                                     */
/* ------------------------------------------------------------------------- */
fx mw_planet_height(const mw_planet *p, mw_vec3 dir)
{
    fx n, n2, ridge, h;
    int i;

    n = mw_fbm3(fx_mul(dir.x, FX(2.2)),
                fx_mul(dir.y, FX(2.2)),
                fx_mul(dir.z, FX(2.2)),
                4, p->seed);

    h = fx_mul(n - FX(0.5), FX(5.2));

    n2 = mw_noise3(fx_mul(dir.x, FX(7.0)),
                   fx_mul(dir.y, FX(7.0)),
                   fx_mul(dir.z, FX(7.0)),
                   p->seed ^ 0x51ED270Bu);
    h += fx_mul(n2 - FX_HALF, FX(0.7));

    /* Crestas: cordilleras con picos en vez de colinas redondeadas. */
    ridge = mw_noise3(fx_mul(dir.x, FX(4.5)),
                      fx_mul(dir.y, FX(4.5)),
                      fx_mul(dir.z, FX(4.5)),
                      p->seed ^ 0x2C1B3C6Du);
    ridge = FX_ONE - fx_abs(ridge * 2 - FX_ONE);
    h += fx_mul(ridge - FX_HALF, FX(1.8));

    /*
     * Cratones con perfil radial: cuenco parabolico, borde elevado, pico
     * central y borde irregular (el ruido de detalle perturba el radio).
     * t = (distancia/radio)^2, de modo que no hace falta sqrt.
     */
    for (i = 0; i < MW_PLANET_CRATERS; ++i) {
        fx cosang = mw_vec3_dot(dir, p->crater_dir[i]);
        fx d2 = (FX_ONE - cosang) * 2;
        fx t, floor_h, bump;

        if (d2 <= 0)
            d2 = 0;
        t = fx_mul(d2, p->crater_inv_r2[i]);
        t += fx_mul(n2 - FX_HALF, FX(0.18));   /* borde erosionado */
        if (t < 0)
            t = 0;
        if (t >= FX(1.7))
            continue;

        if (t < FX_ONE) {
            /* Fondo del cráter relativo a la esfera base, mezclado con el
             * terreno para "aplastar" montañas dentro del impacto. */
            floor_h = fx_mul(p->crater_depth[i], t - FX_ONE);
            h += fx_mul(floor_h - h, FX_ONE - t);

            if (t < FX(0.0625)) {
                fx pk = FX_ONE - fx_mul(t, FX(16));
                h += fx_mul(p->crater_peak[i], pk);
            }
        }

        bump = FX_ONE - fx_mul(fx_abs(t - FX_ONE), FX(2));
        if (bump > 0)
            h += fx_mul(p->crater_rim[i], bump);
    }

    if (h > FX(5.0)) h = FX(5.0);
    if (h < FX(-3.8)) h = FX(-3.8);
    return h;
}

fx mw_planet_sea(const mw_planet *p)
{
    return p ? p->sea : 0;
}

int mw_planet_is_water(const mw_planet *p, mw_vec3 dir)
{
    return p && mw_planet_height(p, mw_vec3_normalize(dir)) < p->sea;
}

fx mw_planet_radius_at(const mw_planet *p, mw_vec3 dir)
{
    return p->radius + mw_planet_height(p, dir);
}

mw_vec3 mw_planet_surface(const mw_planet *p, mw_vec3 dir)
{
    return mw_vec3_add(p->center,
                       mw_vec3_scale(dir, mw_planet_radius_at(p, dir)));
}

/* ------------------------------------------------------------------------- */
/* Materiales y props                                                        */
/* ------------------------------------------------------------------------- */
/* Splatting por altura y pendiente (no por latitud). */
static u8 pick_texture(fx avg_h, fx slope, fx sea)
{
    if (avg_h < sea)
        return MW_TEX_SAND;      /* fondo marino */
    if (slope > FX(0.9))
        return MW_TEX_ROCK;      /* laderas pronunciadas */
    if (avg_h > FX(2.4))
        return MW_TEX_SNOW;      /* cumbres */
    if (avg_h < FX(0.5))
        return MW_TEX_GRASS;     /* valles */
    if (avg_h < FX(1.8))
        return MW_TEX_ROCK;
    return MW_TEX_SNOW;
}

static mw_vec3 planet_tangent(mw_vec3 up)
{
    mw_vec3 ref = mw_vec3_make(0, 0, FX_ONE);
    mw_vec3 t = mw_vec3_cross(up, ref);

    if (mw_vec3_length(t) < FX(0.1))
        t = mw_vec3_cross(up, mw_vec3_make(FX_ONE, 0, 0));
    return mw_vec3_normalize(t);
}

static int try_add_prop(mw_planet *p, mw_vec3 dir)
{
    fx h, dp;

    dir = mw_vec3_normalize(dir);
    if (dir.y > FX(0.68) || dir.y < FX(-0.68))
        return 0;

    h = mw_planet_height(p, dir);
    if (h < p->sea + FX(0.3) || h > FX(1.3))
        return 0;

    dp = mw_vec3_dot(dir, p->spawn_dir);
    if (dp > FX(0.985))
        return 0;

    if (p->prop_count >= MW_PLANET_PROPS)
        return 0;

    p->prop_h[p->prop_count] = h;
    p->prop_dir[p->prop_count++] = dir;
    return 1;
}

void mw_planet_init(mw_planet *p, fx radius, u32 seed)
{
    u32 s;
    int tries;
    int i;

    memset(p, 0, sizeof(*p));
    cache_clear();
    p->center = mw_vec3_make(0, 0, 0);
    p->radius = radius;
    p->seed = seed;
    p->body_id = 0;
    p->sea = FX(-0.6);

    /* Cratones deterministas: cuenco + borde. */
    s = seed ^ 0xA5A5F00Du;
    for (i = 0; i < MW_PLANET_CRATERS; ++i) {
        mw_vec3 d;
        fx len, r;

        do {
            s = s * 1664525u + 1013904223u;
            d.x = (fx)(s & 0xFFFF) * 2 - FX_ONE;
            s = s * 1664525u + 1013904223u;
            d.y = (fx)(s & 0xFFFF) * 2 - FX_ONE;
            s = s * 1664525u + 1013904223u;
            d.z = (fx)(s & 0xFFFF) * 2 - FX_ONE;
            len = mw_vec3_length(d);
        } while (len < FX(0.25));

        p->crater_dir[i] = mw_vec3_normalize(d);
        r = FX(0.12) + (fx)((s >> 8) & 0x3FFF);
        p->crater_r2[i] = fx_mul(r, r);
        p->crater_inv_r2[i] = fx_div(FX_ONE, p->crater_r2[i]);
        p->crater_depth[i] = FX(0.8) + (fx)((s >> 12) & 0x7FFF);
        p->crater_rim[i] = FX(0.2) + (fx)((s >> 4) & 0x1FFF);
        p->crater_peak[i] = (fx)((s >> 20) & 0x3FFF) / 4;
    }

    p->spawn_dir = mw_vec3_normalize(mw_vec3_make(FX(0.58), FX(0.36), FX(0.73)));
    p->spawn_height = mw_planet_height(p, p->spawn_dir);

    /* Buscar tierra seca para el spawn. */
    for (tries = 0; tries < 64 && p->spawn_height < p->sea + FX(0.6); ++tries) {
        mw_vec3 t = planet_tangent(p->spawn_dir);
        s32 a = 200 + tries * 137;

        p->spawn_dir = mw_vec3_normalize(
            mw_vec3_add(mw_vec3_scale(p->spawn_dir, fx_cos(a)),
                        mw_vec3_scale(t, fx_sin(a))));
        p->spawn_height = mw_planet_height(p, p->spawn_dir);
    }

    /* Baliza unos metros delante del spawn, en tierra si se puede. */
    {
        mw_vec3 t = planet_tangent(p->spawn_dir);
        s32 a = 150;   /* ~0.23 rad */

        for (i = 0; i < 8; ++i) {
            p->marker_dir = mw_vec3_normalize(
                mw_vec3_add(mw_vec3_scale(p->spawn_dir, fx_cos(a)),
                            mw_vec3_scale(t, fx_sin(a))));
            if (mw_planet_height(p, p->marker_dir) > p->sea + FX(0.2))
                break;
            a += 200;
        }
    }

    /* Vegetacion determinista sobre zonas de hierba. */
    s = seed ^ 0x7F4A7C15u;
    tries = 0;
    while (p->prop_count < MW_PLANET_PROPS && tries < 8000) {
        mw_vec3 d;
        fx len;

        ++tries;
        s = s * 1664525u + 1013904223u;
        d.x = (fx)(s & 0xFFFF) * 2 - FX_ONE;
        s = s * 1664525u + 1013904223u;
        d.y = (fx)(s & 0xFFFF) * 2 - FX_ONE;
        s = s * 1664525u + 1013904223u;
        d.z = (fx)(s & 0xFFFF) * 2 - FX_ONE;

        len = mw_vec3_length(d);
        if (len < FX(0.25))
            continue;
        try_add_prop(p, mw_vec3_normalize(d));
    }
}

/* ------------------------------------------------------------------------- */
/* Niebla automatica: se calcula desde el horizonte real del planeta         */
/* ------------------------------------------------------------------------- */
typedef struct {
    const mw_planet *p;
    const mw_camera *cam;
    mw_vec3 cpos;       /* posicion de camara relativa al centro */
    mw_vec3 campos;     /* posicion absoluta de camara */
    fx cam_len;
    fx r2;
    fx side_k, vert_k;
    fx fog_start, fog_end;
    int budget;
    int near_surface;
} planet_ctx;

/* Producto escalar en 64 bits sin el truncado a fx de mw_vec3_dot: los
 * planetas lejanos necesitan dot(centro, camara) ~ 150 u * 900 u = 135000
 * unidades^2, muy por encima del maximo representable en fx (32767). */
static s64 dot_wide(mw_vec3 a, mw_vec3 b)
{
    return (((s64)a.x * b.x) >> 16) +
           (((s64)a.y * b.y) >> 16) +
           (((s64)a.z * b.z) >> 16);
}

/* ------------------------------------------------------------------------- */
/* Cache LRU de parches                                                     */
/*                                                                          */
/* La geometria de un parche solo depende de (cara, profundidad, ix, iy):    */
/* es determinista. Se cachea el vertice/UV/sombra/textura y se recalcula    */
/* solo la niebla por frame. Esto evita regenerar ruido 3D cada frame.       */
/* ------------------------------------------------------------------------- */
/* no redefinir MW_PLANET_CACHE_ENTRIES: viene de mw_planet.h */
#define MW_PLANET_LEAF_VERTS ((MW_PLANET_LEAF_RES + 1) * (MW_PLANET_LEAF_RES + 1))

typedef struct {
    u32 key;
    u32 stamp;
    u8 valid;
    mw_vec3 up;      /* normal media del parche (para el plano de agua) */
    u8 tex[MW_PLANET_LEAF_RES * MW_PLANET_LEAF_RES];
    u8 water[MW_PLANET_LEAF_RES * MW_PLANET_LEAF_RES];
    mw_vertex verts[MW_PLANET_LEAF_VERTS];
} planet_patch;

#if MW_PLATFORM_TINY_MEM
#  define MW_PLANET_HASH_BITS 6
#elif MW_PLATFORM_LOW_MEM
#  define MW_PLANET_HASH_BITS 8
#else
#  define MW_PLANET_HASH_BITS 9
#endif
#define MW_PLANET_HASH_SIZE  (1 << MW_PLANET_HASH_BITS)
#define MW_PLANET_HASH_MASK  (MW_PLANET_HASH_SIZE - 1)

static MW_EWRAM_BSS planet_patch g_patch_cache[MW_PLANET_CACHE_ENTRIES];
static s16 g_patch_hash[MW_PLANET_HASH_SIZE];
static u32 g_patch_stamp;
static u32 g_cache_hits;
static u32 g_cache_misses;
static u32 g_water_tris;

static u32 patch_hash_idx(u32 key)
{
    return ((key * 2654435761u) >> (32 - MW_PLANET_HASH_BITS)) &
           MW_PLANET_HASH_MASK;
}

u32 mw_planet_water_tris(void)
{
    return g_water_tris;
}

void mw_planet_cache_stats(u32 *hits, u32 *misses)
{
    if (hits) *hits = g_cache_hits;
    if (misses) *misses = g_cache_misses;
}

static void patch_key(u32 *out, int body, int face, int depth, int ix, int iy)
{
    *out = ((u32)body & 0x0F) |
           ((u32)(face & 0x07) << 4) |
           ((u32)(depth & 0x07) << 7) |
           ((u32)(ix & 0x1F) << 10) |
           ((u32)(iy & 0x1F) << 15);
}

static void cache_clear(void)
{
    int i;
    memset(g_patch_cache, 0, sizeof(g_patch_cache));
    for (i = 0; i < MW_PLANET_HASH_SIZE; ++i)
        g_patch_hash[i] = -1;
    g_patch_stamp = 1;
    g_cache_hits = 0;
    g_cache_misses = 0;
}

void mw_planet_cache_clear(void)
{
    cache_clear();
}

static fx planet_fog_of(const planet_ctx *ctx, fx dist)
{
    fx t;

    if (dist <= ctx->fog_start)
        return 0;
    if (dist >= ctx->fog_end)
        return FX(15);

    t = fx_div(dist - ctx->fog_start, ctx->fog_end - ctx->fog_start);
    t = fx_mul(t, t);   /* mas limpio cerca, mas denso al horizonte */
    return fx_mul(t, FX(15));
}

/* ------------------------------------------------------------------------- */
/* Construccion de un parche (solo en fallo de cache)                        */
/* ------------------------------------------------------------------------- */
static void build_patch(planet_patch *e, planet_ctx *ctx, int face,
                        fx u0, fx v0, fx u1, fx v1)
{
    const int N = MW_PLANET_LEAF_RES;
    const int stride = N + 1;
    fx hgrid[MW_PLANET_LEAF_VERTS];
    fx ua, ub, va, vb, ou;
    fx cell_arc;
    mw_vec3 cdir;
    int i, j;

    /* Pequeno solape para tapar T-junctions entre niveles de LOD. */
    ou = (u1 - u0) >> 5;
    ua = u0 - ou;
    ub = u1 + ou;
    va = v0 - ou;
    vb = v1 + ou;

    cdir = face_uv_dir(face, (u0 + u1) / 2, (v0 + v1) / 2);
    e->up = cdir;

    /* Longitud aproximada de un paso de rejilla sobre la superficie. */
    cell_arc = fx_div(fx_mul(ctx->p->radius, u1 - u0), FX(N));
    if (cell_arc < FX(0.01))
        cell_arc = FX(0.01);

    for (j = 0; j < stride; ++j) {
        fx v = va + (fx)(((s64)(vb - va) * j) / N);
        for (i = 0; i < stride; ++i) {
            fx u = ua + (fx)(((s64)(ub - ua) * i) / N);
            mw_vec3 d = face_uv_dir(face, u, v);
            mw_vec3 pos;
            fx h;
            mw_vertex *vv = &e->verts[j * stride + i];

            h = mw_planet_height(ctx->p, d);
            pos = mw_vec3_add(ctx->p->center,
                              mw_vec3_scale(d, ctx->p->radius + h));

            vv->x = pos.x;
            vv->y = pos.y;
            vv->z = pos.z;
            vv->u = (u + FX_ONE) << 9;   /* 0..1024 px (16 repeticiones) */
            vv->v = (v + FX_ONE) << 9;

            vv->shade = 8;      /* se recalcula con la normal del terreno */
            vv->fog = 0;

            hgrid[j * stride + i] = h;
        }
    }

    /* Normales reales del terreno para el Gouraud: resaltan laderas,
     * cordilleras y las paredes interiores de los cráteres. */
    for (j = 0; j <= N; ++j) {
        for (i = 0; i <= N; ++i) {
            int im = (i > 0) ? i - 1 : i;
            int ip = (i < N) ? i + 1 : i;
            int jm = (j > 0) ? j - 1 : j;
            int jp = (j < N) ? j + 1 : j;
            const mw_vertex *vl = &e->verts[j * stride + im];
            const mw_vertex *vr = &e->verts[j * stride + ip];
            const mw_vertex *vd = &e->verts[jm * stride + i];
            const mw_vertex *vu = &e->verts[jp * stride + i];
            mw_vertex *vv = &e->verts[j * stride + i];
            mw_vec3 t1 = mw_vec3_make(vr->x - vl->x, vr->y - vl->y,
                                      vr->z - vl->z);
            mw_vec3 t2 = mw_vec3_make(vu->x - vd->x, vu->y - vd->y,
                                      vu->z - vd->z);
            mw_vec3 nrm = mw_vec3_cross(t1, t2);
            mw_vec3 d = mw_vec3_normalize(
                mw_vec3_make(vv->x - ctx->p->center.x,
                             vv->y - ctx->p->center.y,
                             vv->z - ctx->p->center.z));
            fx dsun;
            int sh;

            if (mw_vec3_length(nrm) < FX(0.01)) {
                nrm = d;
            } else {
                nrm = mw_vec3_normalize(nrm);
                if (mw_vec3_dot(nrm, d) < 0)
                    nrm = mw_vec3_scale(nrm, -FX_ONE);
            }
            dsun = mw_vec3_dot(nrm, mw_sun_dir);
            sh = 4 + (int)(((s64)(dsun + FX_ONE) * 11) >> 17);
            if (sh < 3) sh = 3;
            if (sh > 15) sh = 15;
            vv->shade = (u8)sh;
        }
    }

    for (j = 0; j < N; ++j) {
        for (i = 0; i < N; ++i) {
            int i0 = j * stride + i;
            int i1 = i0 + 1;
            int i2 = i0 + stride + 1;
            int i3 = i0 + stride;
            fx avg = (hgrid[i0] + hgrid[i1] + hgrid[i2] + hgrid[i3]) / 4;
            fx dhx = (hgrid[i1] - hgrid[i0] + hgrid[i2] - hgrid[i3]) / 2;
            fx dhz = (hgrid[i3] - hgrid[i0] + hgrid[i2] - hgrid[i1]) / 2;
            fx slope = fx_div(
                fx_sqrt(fx_mul(dhx, dhx) + fx_mul(dhz, dhz)), cell_arc);

            e->tex[j * N + i] = pick_texture(avg, slope, ctx->p->sea);
            e->water[j * N + i] = (avg < ctx->p->sea) ? 1 : 0;
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Emision de una hoja del quadtree (con cache LRU)                          */
/* ------------------------------------------------------------------------- */
static void emit_patch(planet_ctx *ctx, int face, int ix, int iy, int depth)
{
    const int N = MW_PLANET_LEAF_RES;
    const int stride = N + 1;
    int cells = 1 << depth;
    fx span = (fx)((2 * FX_ONE) / cells);
    fx u0 = -FX_ONE + (fx)(ix * span);
    fx v0 = -FX_ONE + (fx)(iy * span);
    u32 key = 0;
    patch_key(&key, ctx->p->body_id, face, depth, ix, iy);
    planet_patch *e = MW_NULL;
    u32 oldest = 0xFFFFFFFFu;
    int free_slot = -1;
    int lru_slot = -1;
    int slot;
    int i, j;

    u32 hidx = patch_hash_idx(key);
    s16 hslot = g_patch_hash[hidx];

    if (ctx->budget <= 0)
        return;

    /* Camino rapido O(1) via tabla hash directa. */
    if (hslot >= 0 && hslot < MW_PLANET_CACHE_ENTRIES) {
        planet_patch *c = &g_patch_cache[hslot];
        if (c->valid && c->key == key) {
            e = c;
            g_cache_hits++;
        }
    }

    if (!e) {
        for (i = 0; i < MW_PLANET_CACHE_ENTRIES; ++i) {
            planet_patch *c = &g_patch_cache[i];
            if (c->valid && c->key == key) {
                e = c;
                g_patch_hash[hidx] = (s16)i;
                g_cache_hits++;
                break;
            }
            if (!c->valid) {
                if (free_slot < 0)
                    free_slot = i;
            } else if (c->stamp < oldest) {
                oldest = c->stamp;
                lru_slot = i;
            }
        }
    }

    if (!e) {
        /* Preferir siempre un hueco libre antes que desalojar por LRU. */
        slot = (free_slot >= 0) ? free_slot : lru_slot;
        if (slot < 0)
            slot = 0;
        e = &g_patch_cache[slot];
        build_patch(e, ctx, face, u0, v0, u0 + span, v0 + span);
        e->key = key;
        e->valid = 1;
        g_patch_hash[hidx] = (s16)slot;
        g_cache_misses++;
    }
    e->stamp = ++g_patch_stamp;

    /* La niebla depende de la camara: se recalcula por parche, no se cachea. */
    {
        mw_vertex *cc = &e->verts[(N / 2) * stride + (N / 2)];
        mw_vec3 cpos = mw_vec3_make(cc->x, cc->y, cc->z);
        fx dist = mw_vec3_length(mw_vec3_sub(cpos, ctx->campos));
        u8 fog = (u8)fx_to_int(planet_fog_of(ctx, dist));

        for (i = 0; i < stride * stride; ++i)
            e->verts[i].fog = fog;
    }

    {
        fx sea_r = ctx->p->radius + ctx->p->sea;
        mw_vec3 wpos[MW_PLANET_LEAF_VERTS];
        u8 wready[MW_PLANET_LEAF_VERTS];

        memset(wready, 0, sizeof(wready));
        for (j = 0; j < N; ++j) {
            for (i = 0; i < N; ++i) {
                int i0 = j * stride + i;
                int i1 = i0 + 1;
                int i2 = i0 + stride + 1;
                int i3 = i0 + stride;
                u8 tex = e->tex[j * N + i];

                mw_render_tri(&e->verts[i0], &e->verts[i1], &e->verts[i2], tex);
                mw_render_tri(&e->verts[i0], &e->verts[i2], &e->verts[i3], tex);
                ctx->budget -= 2;
                if (ctx->budget <= 0)
                    return;

                /*
                 * Superficie del mar: cada esquina se proyecta a la esfera de
                 * radio R+sea una sola vez por vertice compartido del parche.
                 */
                if (e->water[j * N + i]) {
                    mw_vertex wv[4];
                    int idx[4];
                    int k;

                    idx[0] = i0; idx[1] = i1; idx[2] = i2; idx[3] = i3;
                    for (k = 0; k < 4; ++k) {
                        int vi = idx[k];
                        const mw_vertex *vs = &e->verts[vi];

                        if (!wready[vi]) {
                            mw_vec3 sp = mw_vec3_make(vs->x, vs->y, vs->z);
                            mw_vec3 wd = mw_vec3_normalize(
                                mw_vec3_sub(sp, ctx->p->center));
                            wpos[vi] = mw_vec3_add(ctx->p->center,
                                                   mw_vec3_scale(wd, sea_r));
                            wready[vi] = 1;
                        }
                        wv[k].x = wpos[vi].x;
                        wv[k].y = wpos[vi].y;
                        wv[k].z = wpos[vi].z;
                        wv[k].u = vs->u;
                        wv[k].v = vs->v;
                        wv[k].shade = 12;
                        wv[k].fog = vs->fog;
                    }
                    mw_render_tri(&wv[0], &wv[1], &wv[2], MW_TEX_WATER);
                    mw_render_tri(&wv[0], &wv[2], &wv[3], MW_TEX_WATER);
                    g_water_tris += 2;
                    ctx->budget -= 2;
                    if (ctx->budget <= 0)
                        return;
                }
            }
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Recorrido del quadtree                                                    */
/* ------------------------------------------------------------------------- */
static void render_node(planet_ctx *ctx, int face, int ix, int iy, int depth)
{
    mw_vec3 d[4], pos[4], center, view, cdir;
    fx radius, dist, proj, zr;
    fx side_k, vert_k, maxchord;
    s64 dotc, rcam, r2;
    int cells = 1 << depth;
    fx span = (fx)((2 * FX_ONE) / cells);
    fx u0 = -FX_ONE + (fx)(ix * span);
    fx v0 = -FX_ONE + (fx)(iy * span);
    fx u1 = u0 + span;
    fx v1 = v0 + span;
    int i;

    if (ctx->budget <= 0)
        return;

    d[0] = face_uv_dir(face, u0, v0);
    d[1] = face_uv_dir(face, u1, v0);
    d[2] = face_uv_dir(face, u1, v1);
    d[3] = face_uv_dir(face, u0, v1);

    if (ctx->near_surface) {
        /*
         * Planeta activo: cota real a partir de las 4 esquinas del parche.
         * Se probo una cota conservadora sin ruido (+4.7 u de margen por la
         * altura) y no dio ganancia medible: el muestreo solo ocurre en los
         * nodos visitados y las hojas ya construidas salen de la cache,
         * mientras que el radio mas grueso deja pasar algunas hojas mas.
         */
        for (i = 0; i < 4; ++i) {
            fx h = mw_planet_height(ctx->p, d[i]);
            pos[i] = mw_vec3_add(ctx->p->center,
                                 mw_vec3_scale(d[i], ctx->p->radius + h));
        }
        center = mw_vec3_make(
            (pos[0].x + pos[1].x + pos[2].x + pos[3].x) / 4,
            (pos[0].y + pos[1].y + pos[2].y + pos[3].y) / 4,
            (pos[0].z + pos[1].z + pos[2].z + pos[3].z) / 4);
        radius = 0;
        for (i = 0; i < 4; ++i) {
            fx dd = mw_vec3_length(mw_vec3_sub(pos[i], center));
            if (dd > radius) radius = dd;
        }
        radius += FX(0.8);
    } else {
        /*
         * Planeta lejano (LOD grueso): cota geometrica sin muestrear ruido.
         * El terreno esta acotado a [-3.8, +5.0] sobre el radio, de modo que
         * un margen de 6 u cubre cualquier altura y evita decenas de
         * evaluaciones de ruido 3D por frame y por planeta.
         */
        cdir = face_uv_dir(face, (u0 + u1) / 2, (v0 + v1) / 2);
        maxchord = 0;
        for (i = 0; i < 4; ++i) {
            fx c = mw_vec3_length(mw_vec3_sub(d[i], cdir));
            if (c > maxchord) maxchord = c;
        }
        center = mw_vec3_add(ctx->p->center,
                             mw_vec3_scale(cdir, ctx->p->radius));
        radius = fx_mul(ctx->p->radius, maxchord) + FX(6);
    }

    /*
     * Culling tras el horizonte: dot(C, cam) + r*|cam| < R^2, todo en s64.
     * Antes dotc+rcam se sumaba en fx (s32): con radios >= ~130 la suma
     * desbordaba y cullaba el planeta entero (planeta 3 de radio 150), y
     * con planetas lejanos dot(C,cam) tambien supera fx.
     */
    dotc = dot_wide(mw_vec3_sub(center, ctx->p->center), ctx->cpos);
    rcam = ((s64)radius * ctx->cam_len) >> 16;
    r2 = ((s64)ctx->p->radius * ctx->p->radius) >> 16;
    if (dotc + rcam < r2 - FX(12))
        return;

    /* Corte por niebla: lo que queda mas alla del horizonte/niebla no se procesa. */
    dist = mw_vec3_length(mw_vec3_sub(center, ctx->campos));
    if (dist - radius > ctx->fog_end)
        return;

    /* Culling de frustum con esfera envolvente. */
    view = mw_camera_view(ctx->cam, center.x, center.y, center.z);
    if (view.z + radius < FX_ONE)
        return;
    zr = view.z + radius;
    if (zr < FX_ONE)
        zr = FX_ONE;
    side_k = ctx->side_k;
    vert_k = ctx->vert_k;
    if (fx_abs(view.x) - radius > zr + fx_mul(zr, side_k) + FX(6))
        return;
    {
        fx ymax = fx_mul(zr, vert_k) + FX(8);
        if (fx_abs(view.y) - radius > ymax)
            return;
    }

    /* LOD: subdividir si el radio proyectado es grande. */
    {
        fx vz = view.z > FX_ONE ? view.z : FX_ONE;
        fx focal = ctx->cam->focal > 0 ? ctx->cam->focal : FX(MW_FOCAL);
        proj = (fx)(((s64)radius * focal) / vz);
    }

    if (depth < MW_PLANET_MAX_DEPTH && proj > FX(MW_PLANET_PATCH_MIN_PX)) {
        render_node(ctx, face, ix * 2,     iy * 2,     depth + 1);
        render_node(ctx, face, ix * 2 + 1, iy * 2,     depth + 1);
        render_node(ctx, face, ix * 2,     iy * 2 + 1, depth + 1);
        render_node(ctx, face, ix * 2 + 1, iy * 2 + 1, depth + 1);
    } else {
        emit_patch(ctx, face, ix, iy, depth);
    }
}

/* ------------------------------------------------------------------------- */
/* Baliza de inicio                                                          */
/* ------------------------------------------------------------------------- */
static void draw_beacon(const mw_planet *p)
{
    mw_vec3 up = p->marker_dir;
    mw_vec3 base = mw_vec3_add(p->center,
                               mw_vec3_scale(up,
                                   mw_planet_radius_at(p, up) + FX(0.1)));
    mw_vec3 right = mw_vec3_cross(up, mw_vec3_make(0, 0, FX_ONE));
    mw_vec3 right2;
    mw_vertex v[4];
    fx h = FX(5);
    fx w = FX(0.7);
    int i;

    if (mw_vec3_length(right) < FX(0.1))
        right = mw_vec3_cross(up, mw_vec3_make(FX_ONE, 0, 0));
    right = mw_vec3_normalize(right);
    right2 = mw_vec3_normalize(mw_vec3_cross(up, right));

    for (i = 0; i < 2; ++i) {
        mw_vec3 r = (i == 0) ? right : right2;
        mw_vec3 rw = mw_vec3_scale(r, w / 2);
        mw_vec3 b0 = mw_vec3_sub(base, rw);
        mw_vec3 b1 = mw_vec3_add(base, rw);
        mw_vec3 t0 = mw_vec3_add(b0, mw_vec3_scale(up, h));
        mw_vec3 t1 = mw_vec3_add(b1, mw_vec3_scale(up, h));

        v[0].x = b0.x; v[0].y = b0.y; v[0].z = b0.z;
        v[0].u = 0; v[0].v = (fx)(64 << 16);
        v[1].x = b1.x; v[1].y = b1.y; v[1].z = b1.z;
        v[1].u = (fx)(32 << 16); v[1].v = (fx)(64 << 16);
        v[2].x = t1.x; v[2].y = t1.y; v[2].z = t1.z;
        v[2].u = (fx)(32 << 16); v[2].v = 0;
        v[3].x = t0.x; v[3].y = t0.y; v[3].z = t0.z;
        v[3].u = 0; v[3].v = 0;

        {
            int k;
            for (k = 0; k < 4; ++k) {
                v[k].shade = 15;
                v[k].fog = 0;
            }
        }

        mw_render_tri(&v[0], &v[1], &v[2], MW_TEX_BEACON);
        mw_render_tri(&v[0], &v[2], &v[3], MW_TEX_BEACON);
    }
}

/* ------------------------------------------------------------------------- */
/* Render principal                                                          */
/* ------------------------------------------------------------------------- */
void mw_planet_render(const mw_planet *p, const mw_camera *cam)
{
    planet_ctx ctx;
    int face;
    fx alt, horizon;
    int near_surface;

#ifdef MW_PATCH_DEBUG
    {
        static int dbg;
        int i, valid = 0;
        for (i = 0; i < MW_PLANET_CACHE_ENTRIES; ++i)
            if (g_patch_cache[i].valid) valid++;
        printf("planet render %d: cache_valid=%d hits=%u misses=%u\n",
               dbg++, valid, (unsigned)g_cache_hits, (unsigned)g_cache_misses);
        fflush(stdout);
    }
#endif

    ctx.p = p;
    ctx.cam = cam;
    ctx.campos = mw_vec3_make(cam->x, cam->y, cam->z);
    ctx.cpos = mw_vec3_sub(ctx.campos, p->center);
    ctx.cam_len = mw_vec3_length(ctx.cpos);
    ctx.r2 = fx_mul(p->radius, p->radius);
    {
        fx focal = (cam->focal > 0) ? cam->focal : FX(MW_FOCAL);
        ctx.side_k = fx_div((fx)(MW_SCREEN_W << 15), focal);
        ctx.vert_k = fx_div((fx)(MW_SCREEN_H << 15), focal);
    }
    ctx.budget = MW_PLANET_TRI_BUDGET;
    ctx.near_surface = 0;
    g_water_tris = 0;

    /* Cerca de la superficie: niebla atmosferica desde el horizonte real.
       Observando desde el espacio: sin niebla y sin recorte por distancia,
       para que los demas planetas se vean completos. */
    alt = ctx.cam_len - p->radius;
    near_surface = (alt < FX(35));
    ctx.near_surface = near_surface;

    if (near_surface) {
        if (alt < FX(0.5))
            alt = FX(0.5);
        horizon = fx_sqrt(fx_mul(FX(2), fx_mul(p->radius, alt)) +
                          fx_mul(alt, alt));
        ctx.fog_end = fx_mul(horizon, FX(1.05)) + FX(3);
        ctx.fog_start = fx_mul(ctx.fog_end, FX(0.20));
    } else {
        ctx.fog_start = FX(10000);
        ctx.fog_end = FX(20000);
    }

    for (face = 0; face < 6; ++face)
        render_node(&ctx, face, 0, 0, 0);

    if (!near_surface)
        return;     /* planeta lejano: solo superficie, sin props ni baliza */

    /* Vegetacion: billboards visibles usando altura precalculada (evita
     * 200 evaluaciones de ruido 3D FBM por frame). */
    {
        int i;
        for (i = 0; i < p->prop_count; ++i) {
            mw_vec3 dir = p->prop_dir[i];
            fx pr = p->radius + p->prop_h[i];
            mw_vec3 rel = mw_vec3_scale(dir, pr);
            mw_vec3 pos = mw_vec3_add(p->center, rel);
            s64 pp = dot_wide(rel, rel);
            s64 dotc = dot_wide(rel, ctx.cpos);
            fx dist, fog;

            if (dotc + FX(2) < pp)
                continue;

            dist = mw_vec3_length(mw_vec3_sub(pos, ctx.campos));
            if (dist - FX(2) > ctx.fog_end)
                continue;

            fog = planet_fog_of(&ctx, dist);
            mw_render_billboard(pos.x, pos.y, pos.z,
                                FX(1.8), FX(3.8), MW_TEX_TREE,
                                (u8)(10 + (i & 3)), (u8)fx_to_int(fog));
        }
    }

    draw_beacon(p);
}

