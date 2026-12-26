/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_archi.c - Planeta cubo-esfera de 6 islas conectadas (v2.1).
 *
 * Plano logico 2D (face, u, v, h) con LUT de adyacencia de 24 entradas y
 * plano visual 3D por chunks esfericos precalculados. Ver mw_archi.h.
 *
 * Todo el codigo es C99 de punto fijo, sin malloc ni float.
 */
#include "mw_archi.h"
#include "mw_palette.h"
#include "mw_texture.h"
#include "mw_noise.h"

#include <string.h>

#define AN   MW_ARCHI_N
#define ACH  MW_ARCHI_CHUNK
#define ACV  MW_ARCHI_CV
#define ACHN MW_ARCHI_CH

#define IDX(f, i, j) ((((f) * AN + (j)) * AN) + (i))
#define CHUNK_ID(f, cx, cz) (((f) * MW_ARCHI_CHUNKS_PER_FACE) + \
                             ((cz) * ACHN) + (cx))
#define HFX(h) ((fx)((u32)(h) << 16))

#define ARCHI_RIVER_DROP  22   /* 2.75 u en pasos de altura (1/8 u) */
#define ARCHI_RIVER_LIFT  (ARCHI_RIVER_DROP - 2)
/* fx 16.16 -> unidades de 1/128 u redondeadas (floor(x/512 + 0.5)). */
#define ARCHI_Q128(x)     ((s32)(((x) + 256) >> 9))
#define ARCHI_TPC         16   /* texeles de terreno por celda         */
#define ARCHI_MAX_PROPS   110

/* ========================================================================= */
/* Topologia: LUT estatica de 24 entradas (6 caras x 4 bordes)               */
/*                                                                           */
/* Bordes: 0 = Norte (v >= N), 1 = Este (u >= N), 2 = Sur (v < 0),           */
/*         3 = Oeste (u < 0).                                                */
/* Transformacion afín: u' = m00*u + m01*v + k0*N ;                          */
/*                      v' = m10*u + m11*v + k1*N.                           */
/* Verificada contra la esfera 3D en mw_archi_check_topology().              */
/* ========================================================================= */
typedef struct {
    u8 nb;
    s8 m00, m01, m10, m11;
    s8 k0, k1;
} archi_adj;

static const archi_adj k_adj[MW_ARCHI_FACES][4] = {
    /* 0 FRONTAL (+Z) */
    { {4,  1, 0,  0, 1,  0,-1}, {1,  1, 0,  0, 1, -1, 0},
      {5,  1, 0,  0, 1,  0, 1}, {3,  1, 0,  0, 1,  1, 0} },
    /* 1 DERECHA (+X) */
    { {4,  0,-1,  1, 0,  2, 0}, {2,  1, 0,  0, 1, -1, 0},
      {5,  0, 1, -1, 0,  1, 1}, {0,  1, 0,  0, 1,  1, 0} },
    /* 2 TRASERA (-Z) */
    { {4, -1, 0,  0,-1,  1, 2}, {3,  1, 0,  0, 1, -1, 0},
      {5, -1, 0,  0,-1,  1, 0}, {1,  1, 0,  0, 1,  1, 0} },
    /* 3 IZQUIERDA (-X) */
    { {4,  0, 1, -1, 0, -1, 1}, {0,  1, 0,  0, 1, -1, 0},
      {5,  0,-1,  1, 0,  0, 0}, {2,  1, 0,  0, 1,  1, 0} },
    /* 4 SUPERIOR (+Y) */
    { {2, -1, 0,  0,-1,  1, 2}, {1,  0, 1, -1, 0,  0, 2},
      {0,  1, 0,  0, 1,  0, 1}, {3,  0,-1,  1, 0,  1, 1} },
    /* 5 INFERIOR (-Y) */
    { {0,  1, 0,  0, 1,  0,-1}, {1,  0,-1,  1, 0,  1,-1},
      {2, -1, 0,  0,-1,  1, 0}, {3,  0, 1, -1, 0,  0, 0} }
};

static const char *const k_face_names[MW_ARCHI_FACES] = {
    "FRONTAL", "DERECHA", "TRASERA", "IZQUIERDA", "SUPERIOR", "INFERIOR"
};

/* LUT equiangular 1D: tan(pi/4 * t) en 16.16 para t = 2i/64 - 1. 260 bytes. */
static const fx k_equi[AN + 1] = {
    -65536, -62395, -59398, -56532, -53784, -51145, -48605, -46156,
    -43790, -41500, -39281, -37126, -35030, -32988, -30996, -29050,
    -27146, -25280, -23449, -21650, -19880, -18136, -16416, -14717,
    -13036, -11372,  -9721,  -8083,  -6455,  -4834,  -3220,  -1609,
         0,   1609,   3220,   4834,   6455,   8083,   9721,  11372,
     13036,  14717,  16416,  18136,  19880,  21650,  23449,  25280,
     27146,  29050,  30996,  32988,  35030,  37126,  39281,  41500,
     43790,  46156,  48605,  51145,  53784,  56532,  59398,  62395,
     65536
};

/* Matriz de Whittaker 8x8: filas = temperatura (0 frio .. 7 calido),
 * columnas = humedad (0 seco .. 7 humedo). */
static const u8 k_whittaker[8][8] = {
    { MW_ARCHI_B_SNOW,     MW_ARCHI_B_SNOW,     MW_ARCHI_B_SNOW,     MW_ARCHI_B_TUNDRA,  MW_ARCHI_B_TUNDRA,   MW_ARCHI_B_TUNDRA,  MW_ARCHI_B_SNOW,    MW_ARCHI_B_SNOW },
    { MW_ARCHI_B_TUNDRA,   MW_ARCHI_B_TUNDRA,   MW_ARCHI_B_TUNDRA,   MW_ARCHI_B_TUNDRA,  MW_ARCHI_B_HIGHLAND, MW_ARCHI_B_HIGHLAND,MW_ARCHI_B_TUNDRA,  MW_ARCHI_B_TUNDRA },
    { MW_ARCHI_B_HIGHLAND, MW_ARCHI_B_HIGHLAND, MW_ARCHI_B_TUNDRA,   MW_ARCHI_B_TUNDRA,  MW_ARCHI_B_GRASSLAND,MW_ARCHI_B_FOREST,  MW_ARCHI_B_FOREST,  MW_ARCHI_B_TUNDRA },
    { MW_ARCHI_B_HIGHLAND, MW_ARCHI_B_GRASSLAND,MW_ARCHI_B_GRASSLAND,MW_ARCHI_B_FOREST,  MW_ARCHI_B_FOREST,   MW_ARCHI_B_FOREST,  MW_ARCHI_B_FOREST,  MW_ARCHI_B_FOREST },
    { MW_ARCHI_B_SAVANNA,  MW_ARCHI_B_GRASSLAND,MW_ARCHI_B_GRASSLAND,MW_ARCHI_B_GRASSLAND,MW_ARCHI_B_FOREST,  MW_ARCHI_B_FOREST,  MW_ARCHI_B_FOREST,  MW_ARCHI_B_FOREST },
    { MW_ARCHI_B_DESERT,   MW_ARCHI_B_SAVANNA,  MW_ARCHI_B_SAVANNA,  MW_ARCHI_B_GRASSLAND,MW_ARCHI_B_GRASSLAND,MW_ARCHI_B_FOREST,  MW_ARCHI_B_FOREST,  MW_ARCHI_B_JUNGLE },
    { MW_ARCHI_B_DESERT,   MW_ARCHI_B_DESERT,   MW_ARCHI_B_SAVANNA,  MW_ARCHI_B_SAVANNA, MW_ARCHI_B_GRASSLAND,MW_ARCHI_B_FOREST,  MW_ARCHI_B_JUNGLE,  MW_ARCHI_B_JUNGLE },
    { MW_ARCHI_B_DESERT,   MW_ARCHI_B_DESERT,   MW_ARCHI_B_DESERT,   MW_ARCHI_B_SAVANNA, MW_ARCHI_B_SAVANNA,  MW_ARCHI_B_GRASSLAND,MW_ARCHI_B_JUNGLE, MW_ARCHI_B_JUNGLE }
};

/* Clima predominante por cara (sesgo de temperatura y humedad). */
static const fx k_ftemp[MW_ARCHI_FACES] = {
    0, FX(0.06), FX(0.03), FX(-0.04), 0, 0
};
static const fx k_fmoist[MW_ARCHI_FACES] = {
    0, FX(-0.28), FX(0.30), 0, FX(-0.04), FX(0.04)
};

static const char *const k_biome_names[MW_ARCHI_B_COUNT] = {
    "FONDO MARINO", "PLAYA", "DESIERTO", "SABANA", "PRADERA", "BOSQUE",
    "SELVA", "ALTIPLANO", "ROCA", "TUNDRA", "NIEVE", "LECHO DE RIO"
};

static const char *const k_prop_names[5] = {
    "NADA", "ARBOL", "ROCA", "PALMERA", "PINAR"
};

/* ========================================================================= */
/* Ruido 3D envolvente: tabla de 16x16x16 bytes (4 KB) + trilineal           */
/* ========================================================================= */
static u8 g_nz[16 * 16 * 16];
static u8 g_nz_ready;

static void archi_noise_init(void)
{
    int x, y, z;

    if (g_nz_ready)
        return;
    for (z = 0; z < 16; ++z) {
        for (y = 0; y < 16; ++y) {
            for (x = 0; x < 16; ++x) {
                u32 h = mw_hash3_u32(x, y, z, 0x51ED270Bu);
                g_nz[(z << 8) | (y << 4) | x] = (u8)(h >> 24);
            }
        }
    }
    g_nz_ready = 1;
}

static fx archi_smooth(fx f)
{
    fx f2 = fx_mul(f, f);
    return fx_mul(f2, (fx)(3 * FX_ONE - 2 * f));
}

/* Ruido 3D trilineal periodico (mascara & 15). Devuelve 0..~1 en 16.16. */
static fx archi_nz3(fx x, fx y, fx z)
{
    s32 ix = x >> 16, iy = y >> 16, iz = z >> 16;
    fx u = archi_smooth(x & 0xFFFF);
    fx v = archi_smooth(y & 0xFFFF);
    fx w = archi_smooth(z & 0xFFFF);
    int x0 = ix & 15, x1 = (ix + 1) & 15;
    int y0 = iy & 15, y1 = (iy + 1) & 15;
    int z0 = iz & 15, z1 = (iz + 1) & 15;
    fx c000 = (fx)((u32)g_nz[(z0 << 8) | (y0 << 4) | x0] << 8);
    fx c100 = (fx)((u32)g_nz[(z0 << 8) | (y0 << 4) | x1] << 8);
    fx c010 = (fx)((u32)g_nz[(z0 << 8) | (y1 << 4) | x0] << 8);
    fx c110 = (fx)((u32)g_nz[(z0 << 8) | (y1 << 4) | x1] << 8);
    fx c001 = (fx)((u32)g_nz[(z1 << 8) | (y0 << 4) | x0] << 8);
    fx c101 = (fx)((u32)g_nz[(z1 << 8) | (y0 << 4) | x1] << 8);
    fx c011 = (fx)((u32)g_nz[(z1 << 8) | (y1 << 4) | x0] << 8);
    fx c111 = (fx)((u32)g_nz[(z1 << 8) | (y1 << 4) | x1] << 8);
    fx a0 = c000 + fx_mul(c100 - c000, u);
    fx a1 = c010 + fx_mul(c110 - c010, u);
    fx b0 = c001 + fx_mul(c101 - c001, u);
    fx b1 = c011 + fx_mul(c111 - c011, u);
    fx p0 = a0 + fx_mul(a1 - a0, v);
    fx p1 = b0 + fx_mul(b1 - b0, v);
    return p0 + fx_mul(p1 - p0, w);
}

static fx archi_nz_oct(const mw_archi *a, mw_vec3 d, int off, fx scale)
{
    return archi_nz3(fx_mul(d.x, scale) + a->off[off].x,
                     fx_mul(d.y, scale) + a->off[off].y,
                     fx_mul(d.z, scale) + a->off[off].z);
}

/* ========================================================================= */
/* Matematicas de la esfera y rejilla                                        */
/* ========================================================================= */
static mw_vec3 archi_dir_sph(int face, fx s, fx t)
{
    mw_vec3 q;

    switch (face) {
    case 0:  q = mw_vec3_make(s, t, FX_ONE); break;           /* +Z */
    case 1:  q = mw_vec3_make(FX_ONE, t, -s); break;          /* +X */
    case 2:  q = mw_vec3_make(-s, t, -FX_ONE); break;         /* -Z */
    case 3:  q = mw_vec3_make(-FX_ONE, t, s); break;          /* -X */
    case 4:  q = mw_vec3_make(s, FX_ONE, -t); break;          /* +Y */
    default: q = mw_vec3_make(s, -FX_ONE, t); break;          /* -Y */
    }
    return mw_vec3_normalize(q);
}

/* Ejes unitarios de la cara: U (u), V (v), W (normal). */
static void archi_axes(int face, mw_vec3 *u, mw_vec3 *v)
{
    switch (face) {
    case 0:  *u = mw_vec3_make(FX_ONE, 0, 0); *v = mw_vec3_make(0, FX_ONE, 0); break;
    case 1:  *u = mw_vec3_make(0, 0, -FX_ONE); *v = mw_vec3_make(0, FX_ONE, 0); break;
    case 2:  *u = mw_vec3_make(-FX_ONE, 0, 0); *v = mw_vec3_make(0, FX_ONE, 0); break;
    case 3:  *u = mw_vec3_make(0, 0, FX_ONE); *v = mw_vec3_make(0, FX_ONE, 0); break;
    case 4:  *u = mw_vec3_make(FX_ONE, 0, 0); *v = mw_vec3_make(0, 0, -FX_ONE); break;
    default: *u = mw_vec3_make(FX_ONE, 0, 0); *v = mw_vec3_make(0, 0, FX_ONE); break;
    }
}

static fx archi_equi_interp(fx g)
{
    s32 i = g >> 16;
    fx f = g & 0xFFFF;

    if (i < 0)
        return k_equi[0];
    if (i >= AN)
        return k_equi[AN];
    return k_equi[i] + fx_mul(k_equi[i + 1] - k_equi[i], f);
}

/* Direccion unitaria de un vertice entero de la rejilla (0..N). */
static mw_vec3 archi_dir_grid(int face, int gx, int gz)
{
    return archi_dir_sph(face, k_equi[gx], k_equi[gz]);
}

/* Direccion unitaria continua (u,v en 0..N en 16.16). */
static mw_vec3 archi_dir_pos(int face, fx u, fx v)
{
    return archi_dir_sph(face, archi_equi_interp(u), archi_equi_interp(v));
}

/* Tangentes unitarias (tu, tv) en un punto de la cara. */
static void archi_tangents(int face, mw_vec3 up, mw_vec3 *tu, mw_vec3 *tv)
{
    mw_vec3 U, V, q;
    fx d;

    archi_axes(face, &U, &V);
    d = mw_vec3_dot(up, U);
    q = mw_vec3_sub(U, mw_vec3_scale(up, d));
    *tu = mw_vec3_normalize(q);
    d = mw_vec3_dot(up, V);
    q = mw_vec3_sub(V, mw_vec3_scale(up, d));
    *tv = mw_vec3_normalize(q);
}

/*
 * Resuelve una celda logica (ci,cj) que puede estar fuera de [0,N-1].
 * Usa el CENTRO de la celda (ci+0.5, cj+0.5) y la LUT de adyacencia; si el
 * centro cae fuera tras un salto (diagonal inexistente en una esquina del
 * cubo) devuelve 0. Si es valida actualiza *face,*ci,*cj.
 */
static int archi_cell_ref(u8 *face, s32 *ci, s32 *cj)
{
    int guard;
    fx u = (fx)((*ci << 16) + 32768);
    fx v = (fx)((*cj << 16) + 32768);

    for (guard = 0; guard < 3; ++guard) {
        const archi_adj *e;
        fx nu, nv;

        if (u >= 0 && u < FX(AN) && v >= 0 && v < FX(AN)) {
            *ci = u >> 16;
            *cj = v >> 16;
            return 1;
        }
        if (u < 0)
            e = &k_adj[*face][3];
        else if (u >= FX(AN))
            e = &k_adj[*face][1];
        else if (v < 0)
            e = &k_adj[*face][2];
        else
            e = &k_adj[*face][0];

        nu = (fx)(e->m00 * u + e->m01 * v + (fx)e->k0 * FX(AN));
        nv = (fx)(e->m10 * u + e->m11 * v + (fx)e->k1 * FX(AN));
        if (nu < 0 || nu >= FX(AN) || nv < 0 || nv >= FX(AN))
            return 0;
        *face = e->nb;
        u = nu;
        v = nv;
    }
    *ci = u >> 16;
    *cj = v >> 16;
    return 1;
}

/*
 * Altura de un vertice entero de la rejilla (gx,gz en 0..N): promedio de las
 * celdas adyacentes validas. En aristas y esquinas del cubo las celdas de las
 * caras vecinas se obtienen con la LUT, de modo que la costura es exacta.
 * Devuelve la altura H en 16.16 (pasos de 1/8 u).
 */
static fx archi_vheight(const mw_archi *a, int face, int gx, int gz)
{
    fx sum = 0;
    int cnt = 0;
    int dx, dz;

    for (dz = -1; dz <= 0; ++dz) {
        for (dx = -1; dx <= 0; ++dx) {
            u8 f = (u8)face;
            s32 ci = gx + dx, cj = gz + dz;
            if (archi_cell_ref(&f, &ci, &cj)) {
                sum += HFX(a->hgt[IDX(f, ci, cj)]);
                cnt++;
            }
        }
    }
    if (cnt == 0)
        return 0;
    return sum / cnt;
}

static fx archi_alt_from_hfx(fx hfx)
{
    return (fx)((hfx - HFX(MW_ARCHI_H_SEA)) >> 3);
}

/* Resuelve (u,v) continuos que salen de [0,N) cruzando aristas con la LUT. */
static void archi_resolve_pos(u8 *face, fx *u, fx *v)
{
    int guard;
    fx fn = FX(AN);

    for (guard = 0; guard < 4; ++guard) {
        const archi_adj *e;
        fx nu, nv;

        if (*u >= 0 && *u < fn && *v >= 0 && *v < fn)
            return;
        if (*u < 0)
            e = &k_adj[*face][3];
        else if (*u >= fn)
            e = &k_adj[*face][1];
        else if (*v < 0)
            e = &k_adj[*face][2];
        else
            e = &k_adj[*face][0];
        nu = (fx)(e->m00 * (*u) + e->m01 * (*v) + (fx)e->k0 * fn);
        nv = (fx)(e->m10 * (*u) + e->m11 * (*v) + (fx)e->k1 * fn);
        *face = e->nb;
        *u = nu;
        *v = nv;
    }
    if (*u < 0) *u = 0;
    if (*u >= fn) *u = fn - 1;
    if (*v < 0) *v = 0;
    if (*v >= fn) *v = fn - 1;
}

/* ========================================================================= */
/* Generacion procedural global                                              */
/* ========================================================================= */
typedef struct {
    fx alt;        /* altura caminable sobre el nivel del mar (fx)        */
    fx hfx;        /* altura H interpolada (fx en pasos de 1/8 u)         */
    u8 kind;       /* 0 tierra, 1 mar, 2 rio                              */
    u8 biome;
} archi_ground;

static fx archi_river_level(const mw_archi *a, int face, int gx, int gz);

/* Altura caminable (suelo, mar o lamina de rio) en (u,v) continuo. */
static void archi_ground_at(const mw_archi *a, int face, fx u, fx v,
                            archi_ground *g)
{
    s32 i0, j0;
    fx fu, fv, h00, h10, h01, h11, ha, hb, hf, alt;
    u8 attr;

    if (u < 0) u = 0;
    if (v < 0) v = 0;
    if (u >= FX(AN)) u = FX(AN) - 1;
    if (v >= FX(AN)) v = FX(AN) - 1;
    i0 = u >> 16;
    j0 = v >> 16;
    fu = u & 0xFFFF;
    fv = v & 0xFFFF;

    h00 = archi_vheight(a, face, (int)i0, (int)j0);
    h10 = archi_vheight(a, face, (int)i0 + 1, (int)j0);
    h01 = archi_vheight(a, face, (int)i0, (int)j0 + 1);
    h11 = archi_vheight(a, face, (int)i0 + 1, (int)j0 + 1);
    ha = h00 + fx_mul(h10 - h00, fu);
    hb = h01 + fx_mul(h11 - h01, fu);
    hf = ha + fx_mul(hb - ha, fv);
    alt = archi_alt_from_hfx(hf);

    attr = a->att[IDX(face, i0, j0)];
    g->hfx = hf;
    g->biome = MW_ARCHI_BIOME(attr);
    g->kind = 0;
    if (attr & MW_ARCHI_RIVER_BIT) {
        /* Lamina interpolada con las mismas alturas pre-tallado que usa el
         * dibujo del agua: sin escalones entre celdas de rio contiguas. */
        fx p00 = archi_river_level(a, face, (int)i0, (int)j0);
        fx p10 = archi_river_level(a, face, (int)i0 + 1, (int)j0);
        fx p01 = archi_river_level(a, face, (int)i0, (int)j0 + 1);
        fx p11 = archi_river_level(a, face, (int)i0 + 1, (int)j0 + 1);
        fx pa = p00 + fx_mul(p10 - p00, fu);
        fx pb = p01 + fx_mul(p11 - p01, fu);
        fx ralt = archi_alt_from_hfx(pa + fx_mul(pb - pa, fv)) - FX(0.25);
        if (ralt > alt)
            alt = ralt;
        g->kind = 2;
    }
    if (alt < 0) {
        alt = 0;
        if (g->kind == 0)
            g->kind = 1;
    }
    g->alt = alt;
}

static fx archi_rnd_off(u32 *s)
{
    *s = *s * 1664525u + 1013904223u;
    return (fx)((((*s) >> 16) & 0xFFFFu) * 10u);
}

static u8 archi_gen_height(const mw_archi *a, mw_vec3 d)
{
    fx n1, n2, cont, x, e, h;
    fx r, ridge, mm, micro;

    n1 = archi_nz_oct(a, d, 0, FX(2.0));
    n2 = archi_nz_oct(a, d, 1, FX(4.3));
    cont = n1 - (n1 >> 2) + (n2 >> 2);          /* 0.75*n1 + 0.25*n2 */
    x = cont - FX(0.555);                       /* > 0 tierra          */

    r = archi_nz_oct(a, d, 2, FX(5.5));
    ridge = FX_ONE - fx_abs((r << 1) - FX_ONE); /* 1 - |2r - 1|        */
    ridge = fx_mul(ridge, ridge);               /* cordilleras afiladas */
    mm = archi_nz_oct(a, d, 3, FX(1.7));
    mm = fx_clamp(fx_mul(mm - FX(0.38), FX(2.6)), 0, FX_ONE);
    micro = archi_nz_oct(a, d, 4, FX(9.0)) - FX_HALF;

    if (x > 0) {
        fx rise = fx_clamp(fx_mul(x, FX(3.5)), 0, FX_ONE);
        fx mfac = fx_mul(mm, rise);
        e = fx_mul(x, FX(118));
        e += fx_mul(fx_mul(ridge, mfac), FX(150));
        e += fx_mul(micro, FX(9));
    } else {
        fx dpt = -x;
        fx shelf = fx_clamp(fx_mul(dpt, FX(5.0)), 0, FX_ONE);
        e = -fx_mul(shelf, FX(16)) - fx_mul(dpt, FX(56));
        e += fx_mul(micro, FX(4));
    }
    h = HFX(MW_ARCHI_H_SEA) + e;
    if (h < 0)
        h = 0;
    if (h > FX(208))
        h = FX(208);
    return (u8)((h + FX_HALF) >> 16);
}

/* Temperatura 0..1 (1 = calido) segun latitud 3D, cara y altitud. */
static fx archi_temperature(const mw_archi *a, int face, mw_vec3 d,
                            fx e_hfx)
{
    fx absy = fx_abs(d.y);
    fx n = archi_nz_oct(a, d, 5, FX(3.1));
    fx t = FX(1.0) - fx_mul(absy, FX(0.96));

    t += k_ftemp[face];
    t += fx_mul(n - FX_HALF, FX(0.16));
    if (e_hfx > 0)
        t -= fx_mul(e_hfx, FX(0.0011));
    return fx_clamp(t, 0, FX_ONE);
}

/* Humedad 0..1 (ruido de dos octavas + sesgo de cara). */
static fx archi_moisture(const mw_archi *a, int face, mw_vec3 d)
{
    fx m1 = archi_nz_oct(a, d, 6, FX(2.6));
    fx m2 = archi_nz_oct(a, d, 7, FX(5.4));
    fx m = m1 - (m1 >> 2) + (m2 >> 2) + k_fmoist[face];

    return fx_clamp(m, 0, FX_ONE);
}

static int archi_band8(fx v)
{
    int b;
    if (v <= 0)
        return 0;
    if (v >= FX_ONE)
        return 7;
    b = (int)((v << 3) >> 16);
    if (b > 7) b = 7;
    return b;
}

static u8 archi_biome_tex(u8 biome)
{
    switch (biome) {
    case MW_ARCHI_B_SEABED:
    case MW_ARCHI_B_BEACH:
    case MW_ARCHI_B_DESERT:
        return 0;    /* arena */
    case MW_ARCHI_B_HIGHLAND:
    case MW_ARCHI_B_ROCK:
    case MW_ARCHI_B_TUNDRA:
    case MW_ARCHI_B_RIVERBED:
        return 2;    /* roca */
    case MW_ARCHI_B_SNOW:
        return 3;    /* nieve */
    default:
        return 1;    /* hierba */
    }
}

static u8 archi_pick_prop(const mw_archi *a, int face, int i, int j,
                          u8 biome, u8 h)
{
    u32 hs;

    if (h <= MW_ARCHI_H_SEA + 2)
        return MW_ARCHI_PROP_NONE;
    hs = ((u32)(face * 131 + i + 1) * 73856093u) ^
         ((u32)(j + 3) * 19349663u) ^ a->seed;
    switch (biome) {
    case MW_ARCHI_B_FOREST:
        return (hs & 7u) == 0u ? MW_ARCHI_PROP_TREE : MW_ARCHI_PROP_NONE;
    case MW_ARCHI_B_JUNGLE:
        return (hs & 7u) == 0u ? MW_ARCHI_PROP_TREE : MW_ARCHI_PROP_NONE;
    case MW_ARCHI_B_GRASSLAND:
        return (hs & 31u) == 0u ? MW_ARCHI_PROP_TREE : MW_ARCHI_PROP_NONE;
    case MW_ARCHI_B_SAVANNA:
        return (hs & 31u) == 0u ? MW_ARCHI_PROP_TREE : MW_ARCHI_PROP_NONE;
    case MW_ARCHI_B_BEACH:
        return (hs & 63u) == 0u ? MW_ARCHI_PROP_PALM : MW_ARCHI_PROP_NONE;
    case MW_ARCHI_B_DESERT:
    case MW_ARCHI_B_HIGHLAND:
    case MW_ARCHI_B_ROCK:
        return (hs & 31u) == 0u ? MW_ARCHI_PROP_ROCK : MW_ARCHI_PROP_NONE;
    case MW_ARCHI_B_TUNDRA:
        return (hs & 15u) == 0u ? MW_ARCHI_PROP_PINE : MW_ARCHI_PROP_NONE;
    case MW_ARCHI_B_SNOW:
        return (hs & 63u) == 0u ? MW_ARCHI_PROP_ROCK : MW_ARCHI_PROP_NONE;
    default:
        return MW_ARCHI_PROP_NONE;
    }
}

/* Rios globales: descenso voraz sobre las 6 caras con la LUT de 24 entradas. */
typedef struct {
    u8 face, i, j, h;
} archi_rpath;

static void archi_carve_rivers(mw_archi *a)
{
    u8 spf[20], spi[20], spj[20];
    int nsp = 0, pass, f, i, j, s;

    for (pass = 0; pass < 2 && nsp < 20; ++pass) {
        int minh = (pass == 0) ? 150 : 124;
        for (f = 0; f < MW_ARCHI_FACES && nsp < 20; ++f) {
            for (j = 0; j < AN && nsp < 20; ++j) {
                for (i = 0; i < AN && nsp < 20; ++i) {
                    u8 h = a->hgt[IDX(f, i, j)];
                    int di, dj, ok = 1, peak = 1;
                    if (h < minh || (a->att[IDX(f, i, j)] & MW_ARCHI_RIVER_BIT))
                        continue;
                    for (dj = -1; dj <= 1 && peak; ++dj) {
                        for (di = -1; di <= 1; ++di) {
                            u8 nf = (u8)f;
                            s32 ni = i + di, nj = j + dj;
                            if ((!di && !dj) || !archi_cell_ref(&nf, &ni, &nj))
                                continue;
                            if (a->hgt[IDX(nf, ni, nj)] > h) {
                                peak = 0;
                                break;
                            }
                        }
                    }
                    if (!peak)
                        continue;
                    for (s = 0; s < nsp; ++s) {
                        if (spf[s] == (u8)f &&
                            ((spi[s] > i ? spi[s] - i : i - spi[s]) < 6) &&
                            ((spj[s] > j ? spj[s] - j : j - spj[s]) < 6)) {
                            ok = 0;
                            break;
                        }
                    }
                    if (!ok)
                        continue;
                    spf[nsp] = (u8)f;
                    spi[nsp] = (u8)i;
                    spj[nsp] = (u8)j;
                    nsp++;
                }
            }
        }
    }

    for (s = 0; s < nsp; ++s) {
        archi_rpath path[150];
        int plen = 0, p;
        int cf = spf[s], ci = spi[s], cj = spj[s];
        u8 ch = a->hgt[IDX(cf, ci, cj)];

        while (plen < 150) {
            int di, dj, best = 0, bf = 0, bi = 0, bj = 0, bh = 1000, used;
            if (ch <= MW_ARCHI_H_SEA + 1)
                break;
            if (a->att[IDX(cf, ci, cj)] & MW_ARCHI_RIVER_BIT)
                break;
            path[plen].face = (u8)cf;
            path[plen].i = (u8)ci;
            path[plen].j = (u8)cj;
            path[plen].h = ch;
            plen++;
            for (dj = -1; dj <= 1; ++dj) {
                for (di = -1; di <= 1; ++di) {
                    u8 nf = (u8)cf;
                    s32 ni = ci + di, nj = cj + dj;
                    u8 nh;
                    if (!di && !dj)
                        continue;
                    if (!archi_cell_ref(&nf, &ni, &nj))
                        continue;
                    used = 0;
                    for (p = 0; p < plen; ++p) {
                        if (path[p].face == nf && path[p].i == ni &&
                            path[p].j == nj) {
                            used = 1;
                            break;
                        }
                    }
                    if (used)
                        continue;
                    nh = a->hgt[IDX(nf, ni, nj)];
                    if (nh < bh) {
                        bh = nh;
                        bf = nf;
                        bi = (int)ni;
                        bj = (int)nj;
                        best = 1;
                    }
                }
            }
            if (!best)
                break;
            if (bh < ch) {
                cf = bf; ci = bi; cj = bj; ch = (u8)bh;
            } else if (bh - ch <= 14 && plen < 120) {
                /* depresion: desbordar por el paso mas bajo */
                cf = bf; ci = bi; cj = bj; ch = (u8)bh;
            } else {
                break;
            }
        }

        for (p = 0; p < plen; ++p) {
            int ix = IDX(path[p].face, path[p].i, path[p].j);
            if (a->att[ix] & MW_ARCHI_RIVER_BIT)
                continue;
            if (a->hgt[ix] > ARCHI_RIVER_DROP + 2)
                a->hgt[ix] = (u8)(a->hgt[ix] - ARCHI_RIVER_DROP);
            else
                a->hgt[ix] = 2;
            a->att[ix] = (u8)((a->att[ix] & ~0xE0u) | MW_ARCHI_RIVER_BIT |
                              MW_ARCHI_B_RIVERBED);
            a->river_cells++;
        }
    }
}

/* ========================================================================= */
/* Inicializacion: mapa logico, metadatos, spawn                             */
/* ========================================================================= */
static void archi_meta_init(mw_archi *a)
{
    int f, cx, cz, lx, lz;

    for (f = 0; f < MW_ARCHI_FACES; ++f) {
        for (cz = 0; cz < ACHN; ++cz) {
            for (cx = 0; cx < ACHN; ++cx) {
                int id = CHUNK_ID(f, cx, cz);
                mw_archi_meta *m = &a->meta[id];
                fx maxd = 0;

                m->dir = archi_dir_grid(f, cx * ACH + ACH / 2,
                                        cz * ACH + ACH / 2);
                m->center = mw_vec3_scale(m->dir, a->radius);
                for (lz = 0; lz <= ACH; ++lz) {
                    for (lx = 0; lx <= ACH; ++lx) {
                        int gx = cx * ACH + lx, gz = cz * ACH + lz;
                        fx hfx = archi_vheight(a, f, gx, gz);
                        mw_vec3 dir = archi_dir_grid(f, gx, gz);
                        mw_vec3 p = mw_vec3_scale(dir,
                                                  a->radius + archi_alt_from_hfx(hfx));
                        fx d = mw_vec3_length(mw_vec3_sub(p, m->center));
                        if (d > maxd)
                            maxd = d;
                    }
                }
                m->bound_r = maxd + FX(0.6);
            }
        }
    }
}

static void archi_player_ground_sync(mw_archi *a)
{
    archi_ground g;
    archi_ground_at(a, a->face, a->u, a->v, &g);
    a->alt = g.alt;
    a->mode = g.kind;
    a->biome = g.biome;
    a->vy = 0;
    a->on_ground = 1;
}

/* Coloca al jugador con una direccion horizontal 3D ya calculada. */
static void archi_place_dir(mw_archi *a, int face, fx u, fx v,
                            mw_vec3 yaw_fwd, s32 pitch)
{
    u8 f = (u8)face;

    archi_resolve_pos(&f, &u, &v);
    a->face = f;
    a->u = u;
    a->v = v;
    a->up = archi_dir_pos(f, u, v);
    archi_player_ground_sync(a);
    {
        fx d = mw_vec3_dot(yaw_fwd, a->up);
        yaw_fwd = mw_vec3_sub(yaw_fwd, mw_vec3_scale(a->up, d));
        if (mw_vec3_length(yaw_fwd) < FX(0.05)) {
            mw_vec3 tu, tv;
            archi_tangents(f, a->up, &tu, &tv);
            yaw_fwd = tv;
        }
        a->yaw_fwd = mw_vec3_normalize(yaw_fwd);
    }
    a->last_move = a->yaw_fwd;
    a->pitch = pitch;
    if (a->pitch > 700) a->pitch = 700;
    if (a->pitch < -700) a->pitch = -700;
}

void mw_archi_place(mw_archi *a, int face, fx u, fx v, s32 local_yaw,
                    s32 pitch)
{
    u8 f = (u8)(face % MW_ARCHI_FACES);
    mw_vec3 tu, tv, yaw_fwd;

    if (f >= MW_ARCHI_FACES)
        f = 0;
    archi_resolve_pos(&f, &u, &v);
    {
        mw_vec3 up = archi_dir_pos(f, u, v);
        archi_tangents(f, up, &tu, &tv);
    }
    yaw_fwd = mw_vec3_add(mw_vec3_scale(tu, fx_sin(local_yaw)),
                          mw_vec3_scale(tv, fx_cos(local_yaw)));
    if (mw_vec3_length(yaw_fwd) < FX(0.05))
        yaw_fwd = tu;
    archi_place_dir(a, f, u, v, yaw_fwd, pitch);
}

/*
 * Busca un mirador: una loma baja y despejada (cerrotestigo) con una cumbre
 * mayor a 5..10 celdas. La vista inicial mira hacia esa cumbre: primer plano
 * abierto, horizonte curvo y montana al fondo.
 */
/*
 * Busca el punto de aparicion: el primer punto de tierra firme y transitable
 * (sin rio, roca ni nieve) empezando en anillos alrededor del centro de la
 * cara Frontal, con al menos 15 celdas de tierra a su alrededor; si la cara 0
 * no tiene ninguno, recorre las demas caras. Despues orienta la vista hacia
 * la cumbre mas alta a 5..11 celdas (o al centro de la cara si no la hay).
 */
static void archi_find_spawn(mw_archi *a)
{
    int bf = -1, bi = AN / 2, bj = AN / 2;
    int bti = AN / 2, btj = AN / 2, have_target = 0;
    int pass, f, r, di, dj;
    mw_vec3 yaw_fwd = mw_vec3_make(0, 0, FX_ONE);
    s32 pitch = -42;

    /* 1. Primer punto de tierra firme y transitable empezando por el centro
     *    de la cara Frontal (y si no, de cualquier cara). */
    for (pass = 0; pass < 2 && bf < 0; ++pass) {
        int f1 = pass == 0 ? 1 : MW_ARCHI_FACES;
        for (f = 0; f < f1 && bf < 0; ++f) {
            for (r = 0; r <= 24 && bf < 0; ++r) {
                    for (dj = -r; dj <= r && bf < 0; ++dj) {
                    for (di = -r; di <= r; ++di) {
                        int ix, land = 0, x, y, kx, ky;
                        u8 h, at, bio;
                        if (((di < 0 ? -di : di) != r) &&
                            ((dj < 0 ? -dj : dj) != r))
                            continue;
                        x = AN / 2 + di;
                        y = AN / 2 + dj;
                        if (x < 4 || y < 4 || x >= AN - 4 || y >= AN - 4)
                            continue;
                        ix = IDX(f, x, y);
                        h = a->hgt[ix];
                        at = a->att[ix];
                        bio = MW_ARCHI_BIOME(at);
                        if (h < MW_ARCHI_H_SEA + 2 || h > MW_ARCHI_H_SEA + 44)
                            continue;
                        if (at & MW_ARCHI_RIVER_BIT)
                            continue;
                        if (bio == MW_ARCHI_B_ROCK ||
                            bio == MW_ARCHI_B_SNOW ||
                            bio == MW_ARCHI_B_SEABED)
                            continue;
                        for (ky = -2; ky <= 2; ++ky) {
                            for (kx = -2; kx <= 2; ++kx) {
                                u8 nf = (u8)f;
                                s32 ni = x + kx, nj = y + ky;
                                if (archi_cell_ref(&nf, &ni, &nj) &&
                                    nf == (u8)f &&
                                    a->hgt[IDX(nf, ni, nj)] >
                                        MW_ARCHI_H_SEA)
                                    land++;
                            }
                        }
                        if (land >= 15) {
                            bf = f; bi = x; bj = y;
                            break;
                        }
                    }
                    }
            }
        }
    }
    if (bf < 0) {
        bf = 0;
        bi = AN / 2;
        bj = AN / 2;
    }

    /* 2. Objetivo de la vista: la cumbre mas alta a 5..11 celdas. */
    {
        int besth = 120;
        for (dj = -11; dj <= 11; ++dj) {
            for (di = -11; di <= 11; ++di) {
                u8 nf = (u8)bf;
                s32 ni = bi + di, nj = bj + dj;
                int r2 = di * di + dj * dj;
                if (r2 > 121 || r2 < 25)
                    continue;
                if (!archi_cell_ref(&nf, &ni, &nj))
                    continue;
                if (nf == (u8)bf && a->hgt[IDX(nf, ni, nj)] > besth) {
                    besth = a->hgt[IDX(nf, ni, nj)];
                    bti = (int)ni;
                    btj = (int)nj;
                    have_target = 1;
                }
            }
        }
    }
    if (!have_target) {
        bti = bi > AN / 2 ? bi - 1 : bi + 1;
        btj = bj;
    }

    archi_place_dir(a, bf, ((fx)bi << 16) + FX_HALF,
                    ((fx)bj << 16) + FX_HALF, yaw_fwd, pitch);
    a->up = archi_dir_pos(a->face, a->u, a->v);

    /* Direccion de vista hacia la cumbre (o hacia el centro de la cara). */
    {
        mw_vec3 target = archi_dir_grid(bf, bti, btj);
        mw_vec3 to = mw_vec3_sub(target, a->up);
        fx d = mw_vec3_dot(to, a->up);
        to = mw_vec3_sub(to, mw_vec3_scale(a->up, d));
        if (mw_vec3_length(to) > FX(0.05))
            yaw_fwd = to;
        else {
            mw_vec3 tu, tv;
            archi_tangents(a->face, a->up, &tu, &tv);
            yaw_fwd = tv;
        }
    }
    {
        fx d = mw_vec3_dot(yaw_fwd, a->up);
        yaw_fwd = mw_vec3_sub(yaw_fwd, mw_vec3_scale(a->up, d));
        a->yaw_fwd = mw_vec3_normalize(yaw_fwd);
        a->last_move = a->yaw_fwd;
        a->pitch = pitch;
    }
}

static void archi_fauna_spawn(mw_archi *a, int idx, int around);

void mw_archi_init(mw_archi *a, u32 seed)
{
    int f, i, j, k;

    memset(a, 0, sizeof(*a));
    archi_noise_init();
    a->seed = seed ? seed : 1u;
    a->radius = MW_ARCHI_RADIUS;
    a->cell_arc = fx_div(fx_mul(a->radius, FX(1.5707963)), fx_from_int(AN));
    a->inv_arc1 = fx_div(FX_ONE, a->cell_arc);
    a->inv_arc2 = fx_div(FX_ONE, fx_mul(FX(2), a->cell_arc));
    a->hd_dist = fx_mul(FX(19), a->cell_arc);

    {
        u32 s = a->seed ^ 0x9E3779B9u;
        for (k = 0; k < 8; ++k) {
            a->off[k].x = archi_rnd_off(&s);
            a->off[k].y = archi_rnd_off(&s);
            a->off[k].z = archi_rnd_off(&s);
        }
    }

    for (i = 0; i < MW_ARCHI_TOTAL_CHUNKS; ++i)
        a->slot_of[i] = -1;

    /* 1. Alturas (muestras por celda, 6 x 64 x 64). */
    for (f = 0; f < MW_ARCHI_FACES; ++f) {
        for (j = 0; j < AN; ++j) {
            for (i = 0; i < AN; ++i) {
                mw_vec3 d = archi_dir_grid(f, i, j);
                a->hgt[IDX(f, i, j)] = archi_gen_height(a, d);
            }
        }
    }

    /* 2. Biomas, props y flags (ya con alturas de vecinos disponibles). */
    for (f = 0; f < MW_ARCHI_FACES; ++f) {
        for (j = 0; j < AN; ++j) {
            for (i = 0; i < AN; ++i) {
                mw_vec3 d = archi_dir_grid(f, i, j);
                u8 h = a->hgt[IDX(f, i, j)];
                fx e_hfx = HFX(h) - HFX(MW_ARCHI_H_SEA);
                fx temp = archi_temperature(a, f, d, e_hfx);
                fx moist = archi_moisture(a, f, d);
                int tb = archi_band8(temp);
                int mb = archi_band8(moist);
                u8 biome = k_whittaker[tb][mb];
                fx c00 = archi_vheight(a, f, i, j);
                fx c10 = archi_vheight(a, f, i + 1, j);
                fx c01 = archi_vheight(a, f, i, j + 1);
                fx c11 = archi_vheight(a, f, i + 1, j + 1);
                fx hmax = c00 > c10 ? c00 : c10;
                fx hmin = c00 < c10 ? c00 : c10;
                if (c01 > hmax) hmax = c01;
                if (c01 < hmin) hmin = c01;
                if (c11 > hmax) hmax = c11;
                if (c11 < hmin) hmin = c11;
                if (h <= MW_ARCHI_H_SEA) {
                    biome = MW_ARCHI_B_SEABED;
                } else {
                    if (h <= MW_ARCHI_H_SEA + 4) {
                        biome = (temp > FX(0.22)) ? MW_ARCHI_B_BEACH
                                                  : MW_ARCHI_B_SNOW;
                    }
                    if ((hmax - hmin) > HFX(18) && biome != MW_ARCHI_B_SNOW)
                        biome = MW_ARCHI_B_ROCK;
                    if (h > 156 && temp < FX(0.30))
                        biome = MW_ARCHI_B_SNOW;
                }
                {
                    u8 prop = archi_pick_prop(a, f, i, j, biome, h);
                    a->att[IDX(f, i, j)] =
                        (u8)(biome | (u8)(prop << 5));
                }
            }
        }
    }

    /* 3. Rios globales (descenso voraz entre las 6 caras). */
    archi_carve_rivers(a);

    /* 4. Metadatos de chunks (centro, normal, radio envolvente). */
    archi_meta_init(a);
    a->stamp_counter = 1;

    /* 5. Spawn y fauna inicial. */
    archi_find_spawn(a);
    a->time = 0;
    for (k = 0; k < MW_ARCHI_FAUNA; ++k) {
        a->fauna[k].active = 0;
        archi_fauna_spawn(a, k, 1);
    }
    a->biome = MW_ARCHI_B_COUNT;   /* se calcula en el primer update */
}

/* ========================================================================= */
/* Camara 3D continua y movimiento del jugador                               */
/* ========================================================================= */
static void archi_fill_cam(mw_archi *a, mw_camera *cam)
{
    fx cp = fx_cos(a->pitch), sp = fx_sin(a->pitch);
    mw_vec3 fwd3 = mw_vec3_add(mw_vec3_scale(a->yaw_fwd, cp),
                               mw_vec3_scale(a->up, sp));
    fx eye_r = a->radius + a->alt + MW_ARCHI_EYE;

    a->eye = mw_vec3_scale(a->up, eye_r);
    a->cam_fwd = mw_vec3_normalize(fwd3);
    cam->focal = FX(MW_FOCAL);
    cam->yaw = 0;
    cam->pitch = a->pitch;
    mw_camera_set_basis(cam, a->eye, a->cam_fwd, a->up);
    cam->space = 0;
}

static int archi_act(const mw_input *in, int act)
{
    return (in->held & ((u32)1 << act)) != 0;
}

static int archi_pressed(const mw_input *in, int act)
{
    return (in->pressed & ((u32)1 << act)) != 0;
}

/* Intenta mover el jugador (du,dv en celdas) con limite de pendiente. */
static int archi_try_step(mw_archi *a, fx du, fx dv, int grounded,
                          u8 *of, fx *ou, fx *ov, archi_ground *og)
{
    u8 nf = a->face;
    fx nu = a->u + du;
    fx nv = a->v + dv;
    archi_ground g;

    archi_resolve_pos(&nf, &nu, &nv);
    archi_ground_at(a, nf, nu, nv, &g);
    if (grounded) {
        fx rise = g.alt - a->alt;
        if (rise > 0) {
            fx run = fx_mul(fx_abs(du) + fx_abs(dv), a->cell_arc);
            /* talud maximo ~58 grados (tan 58 = 1.6) */
            if (rise > fx_mul(run, FX(1.6)) + FX(0.015))
                return 0;
        }
    }
    *of = nf;
    *ou = nu;
    *ov = nv;
    *og = g;
    return 1;
}

void mw_archi_player_update(mw_archi *a, const mw_input *in, fx dt,
                            mw_camera *cam)
{
    fx fwd = 0, str = 0, speed, step;
    s32 turn_units, look_units;
    int run;

    if (dt <= 0)
        dt = FX_ONE / 60;
    if (dt > FX(0.2))
        dt = FX(0.2);

    /* Mirar: girar el vector tangente 3D alrededor de la normal radial. */
    a->up = archi_dir_pos(a->face, a->u, a->v);
    turn_units = fx_to_int(fx_mul(FX(MW_TURN_SPEED), dt));
    look_units = fx_to_int(fx_mul(FX(MW_LOOK_SPEED), dt));
    {
        s32 t = 0, l = 0;
        if (archi_act(in, MW_ACT_TURN_L)) t -= turn_units;
        if (archi_act(in, MW_ACT_TURN_R)) t += turn_units;
        if (archi_act(in, MW_ACT_LOOK_UP)) l += look_units;
        if (archi_act(in, MW_ACT_LOOK_DOWN)) l -= look_units;
        if (t != 0) {
            mw_vec3 right = mw_vec3_cross(a->up, a->yaw_fwd);
            fx s = fx_sin(t), c = fx_cos(t);
            a->yaw_fwd = mw_vec3_normalize(
                mw_vec3_add(mw_vec3_scale(a->yaw_fwd, c),
                            mw_vec3_scale(right, s)));
        }
        a->pitch += l;
        if (a->pitch > 700) a->pitch = 700;
        if (a->pitch < -700) a->pitch = -700;
    }

    if (archi_act(in, MW_ACT_FORWARD)) fwd += FX_ONE;
    if (archi_act(in, MW_ACT_BACK))    fwd -= FX_ONE;
    if (archi_act(in, MW_ACT_RIGHT))   str += FX_ONE;
    if (archi_act(in, MW_ACT_LEFT))    str -= FX_ONE;
    run = archi_act(in, MW_ACT_RUN);

    {
        archi_ground g0;
        archi_ground_at(a, a->face, a->u, a->v, &g0);
        a->mode = g0.kind;
        a->biome = g0.biome;
        if (g0.kind == 1)
            speed = run ? FX(9.0) : FX(3.4);       /* navegar / nadar */
        else if (g0.kind == 2)
            speed = run ? FX(6.0) : FX(3.0);       /* vadear rio      */
        else
            speed = run ? FX(7.0) : FX(4.0);       /* correr / andar  */
    }
    step = fx_mul(speed, dt);

    if (fwd != 0 || str != 0) {
        mw_vec3 right = mw_vec3_cross(a->up, a->yaw_fwd);
        mw_vec3 m3 = mw_vec3_add(mw_vec3_scale(a->yaw_fwd, fwd),
                                 mw_vec3_scale(right, str));
        mw_vec3 tu, tv;
        fx scale, du, dv;
        u8 of = a->face;
        fx ou = a->u, ov = a->v;
        archi_ground og;
        int moved = 0;

        if (fwd != 0 && str != 0)
            step = fx_mul(step, FX(0.70710678));
        if (mw_vec3_length(m3) < FX(0.05))
            m3 = a->yaw_fwd;
        m3 = mw_vec3_normalize(m3);
        archi_tangents(a->face, a->up, &tu, &tv);
        scale = fx_div(step, a->cell_arc);
        du = fx_mul(mw_vec3_dot(m3, tu), scale);
        dv = fx_mul(mw_vec3_dot(m3, tv), scale);

        if (archi_try_step(a, du, dv, a->on_ground, &of, &ou, &ov, &og))
            moved = 1;
        else if (archi_try_step(a, du, 0, a->on_ground, &of, &ou, &ov, &og))
            moved = 1;
        else if (archi_try_step(a, 0, dv, a->on_ground, &of, &ou, &ov, &og))
            moved = 1;

        if (moved) {
            if (of != a->face)
                a->crossings++;
            a->face = of;
            a->u = ou;
            a->v = ov;
            a->mode = og.kind;
            a->biome = og.biome;
            a->traveled += step;
            a->last_move = m3;
            a->up = archi_dir_pos(a->face, a->u, a->v);
            {
                fx d = mw_vec3_dot(a->yaw_fwd, a->up);
                mw_vec3 y = mw_vec3_sub(a->yaw_fwd,
                                        mw_vec3_scale(a->up, d));
                if (mw_vec3_length(y) < FX(0.05)) {
                    archi_tangents(a->face, a->up, &tu, &tv);
                    y = tv;
                }
                a->yaw_fwd = mw_vec3_normalize(y);
            }
        }
    }

    /* Gravedad, salto y apoyo. */
    {
        archi_ground g;
        archi_ground_at(a, a->face, a->u, a->v, &g);
        a->mode = g.kind;
        a->biome = g.biome;
        if (archi_pressed(in, MW_ACT_JUMP) && a->on_ground && g.kind == 0) {
            a->vy = MW_JUMP_SPEED;
            a->on_ground = 0;
        }
        if (!a->on_ground) {
            a->alt += fx_mul(a->vy, dt);
            a->vy -= fx_mul(MW_GRAVITY, dt);
            if (a->alt <= g.alt) {
                a->alt = g.alt;
                a->vy = 0;
                a->on_ground = 1;
            }
        } else {
            if (g.alt < a->alt - FX(1.2)) {
                a->on_ground = 0;
                a->vy = 0;
            } else {
                a->alt = g.alt;
            }
        }
    }

    archi_fill_cam(a, cam);
}

/* ========================================================================= */
/* Pool de chunks: construccion, streaming, culling                          */
/* ========================================================================= */
static void archi_chunk_build(const mw_archi *a, mw_archi_chunk *c,
                              int face, int cx, int cz)
{
    int lx, lz, li, lj, e, k;
    int id = CHUNK_ID(face, cx, cz);
    fx hgrid[ACV * ACV];
    fx maxd = 0;
    mw_vec3 U, V;

    c->face = (u8)face;
    c->cx = (u8)cx;
    c->cz = (u8)cz;
    c->valid = 1;
    c->has_water = 0;
    c->dir = archi_dir_grid(face, cx * ACH + ACH / 2, cz * ACH + ACH / 2);
    c->center = mw_vec3_scale(c->dir, a->radius);
    /* Centro alineado a la rejilla de 1/128 u (512 en 16.16): junto con el
     * redondeo en coordenadas de mundo de cada vertice, un vertice compartido
     * por dos chunks sale identico desde ambos (sin grietas de subpixel). */
    c->center.x = ARCHI_Q128(c->center.x) << 9;
    c->center.y = ARCHI_Q128(c->center.y) << 9;
    c->center.z = ARCHI_Q128(c->center.z) << 9;
    c->bound_r = a->meta[id].bound_r;
    archi_axes(face, &U, &V);

    for (lz = 0; lz <= ACH; ++lz) {
        for (lx = 0; lx <= ACH; ++lx) {
            int gx = cx * ACH + lx;
            int gz = cz * ACH + lz;
            fx hfx = archi_vheight(a, face, gx, gz);
            fx radius = a->radius + archi_alt_from_hfx(hfx);
            mw_vec3 dir = archi_dir_grid(face, gx, gz);
            mw_vec3 p = mw_vec3_scale(dir, radius);
            mw_vec3 rel = mw_vec3_sub(p, c->center);
            fx dist = mw_vec3_length(rel);
            mw_archi_vert *vv = &c->v[lz * ACV + lx];
            int xl = gx > 0 ? gx - 1 : gx;
            int xr = gx < AN ? gx + 1 : gx;
            int zl = gz > 0 ? gz - 1 : gz;
            int zr = gz < AN ? gz + 1 : gz;
            fx hl = archi_vheight(a, face, xl, gz);
            fx hr = archi_vheight(a, face, xr, gz);
            fx hd = archi_vheight(a, face, gx, zl);
            fx hu = archi_vheight(a, face, gx, zr);
            fx sl_u = fx_mul((hr - hl) >> 3,
                             (xr - xl >= 2) ? a->inv_arc2 : a->inv_arc1);
            fx sl_v = fx_mul((hu - hd) >> 3,
                             (zr - zl >= 2) ? a->inv_arc2 : a->inv_arc1);
            fx du = mw_vec3_dot(dir, U);
            fx dv = mw_vec3_dot(dir, V);
            mw_vec3 tu = mw_vec3_normalize(mw_vec3_sub(U, mw_vec3_scale(dir, du)));
            mw_vec3 tv = mw_vec3_normalize(mw_vec3_sub(V, mw_vec3_scale(dir, dv)));
            mw_vec3 nrm = mw_vec3_normalize(
                mw_vec3_sub(mw_vec3_sub(dir, mw_vec3_scale(tu, sl_u)),
                            mw_vec3_scale(tv, sl_v)));
            fx dsun = mw_vec3_dot(nrm, mw_sun_dir);
            fx hemi = (FX_ONE + mw_vec3_dot(nrm, dir)) >> 1;
            fx conc = hfx - ((hl + hr + hd + hu) >> 2);
            fx ao = fx_clamp(FX_HALF + fx_mul(conc, FX(0.06)), 0, FX_ONE);
            fx dif = dsun > 0 ? dsun : 0;
            fx light = FX(0.36) + fx_mul(dif, FX(0.52)) +
                       fx_mul(hemi, FX(0.14));
            int sh;

            light = fx_mul(light, FX(0.78) + fx_mul(ao, FX(0.22)));
            sh = fx_to_int(fx_mul(light, FX(15)) + FX_HALF);
            if (sh < 4) sh = 4;
            if (sh > 15) sh = 15;
            /* Lecho sumergido: se oscurece con la profundidad (1 nivel cada
             * 4 pasos = 0.5 u, desde -2) para que el color del agua domine
             * sobre la arena en la mezcla al 50 % (SW tramado y GL blend). */
            if (hfx < HFX(MW_ARCHI_H_SEA)) {
                s32 depth = (HFX(MW_ARCHI_H_SEA) - hfx) >> 16;
                sh -= 2 + (int)(depth >> 2);
                if (sh < 2) sh = 2;
            }

            vv->x = (s16)(ARCHI_Q128(p.x) - (c->center.x >> 9));
            vv->y = (s16)(ARCHI_Q128(p.y) - (c->center.y >> 9));
            vv->z = (s16)(ARCHI_Q128(p.z) - (c->center.z >> 9));
            vv->u = (u8)gx;
            vv->v = (u8)gz;
            vv->shade = (u8)sh;
            vv->pad = 0;
            hgrid[lz * ACV + lx] = hfx;
            if (dist > maxd)
                maxd = dist;
        }
    }
    if (maxd + FX(0.5) > c->bound_r)
        c->bound_r = maxd + FX(0.5);

    /* Textura por celda: bioma + roca por pendiente. */
    for (lj = 0; lj < ACH; ++lj) {
        for (li = 0; li < ACH; ++li) {
            int i = cx * ACH + li;
            int j = cz * ACH + lj;
            u8 at = a->att[IDX(face, i, j)];
            u8 h = a->hgt[IDX(face, i, j)];
            fx c00 = hgrid[lj * ACV + li];
            fx c10 = hgrid[lj * ACV + li + 1];
            fx c01 = hgrid[(lj + 1) * ACV + li];
            fx c11 = hgrid[(lj + 1) * ACV + li + 1];
            fx hmax = c00 > c10 ? c00 : c10;
            fx hmin = c00 < c10 ? c00 : c10;
            fx sl;
            u8 tx;

            if (c01 > hmax) hmax = c01;
            if (c01 < hmin) hmin = c01;
            if (c11 > hmax) hmax = c11;
            if (c11 < hmin) hmin = c11;
            sl = fx_mul((hmax - hmin) >> 3, a->inv_arc1);
            if (h <= MW_ARCHI_H_SEA) {
                tx = 0;
                c->has_water = 1;
            } else {
                tx = archi_biome_tex(MW_ARCHI_BIOME(at));
                if (sl > FX(1.10) && tx != 3)
                    tx = 2;
            }
            if (at & MW_ARCHI_RIVER_BIT)
                c->has_water = 1;
            c->cell_tex[lj * ACH + li] = tx;
        }
    }

    /* Variante sellada de los bordes impares (para LOD 0 <-> LOD 1). */
    for (e = 0; e < 4; ++e) {
        for (k = 0; k < MW_ARCHI_EDGE_ODD; ++k) {
            int odd = 2 * k + 1;
            int ax, az, bx, bz;
            const mw_archi_vert *va, *vb;
            mw_archi_vert *vo;
            if (e == 0)      { ax = 0;  az = odd - 1; bx = 0;  bz = odd + 1; }
            else if (e == 1) { ax = ACH; az = odd - 1; bx = ACH; bz = odd + 1; }
            else if (e == 2) { ax = odd - 1; az = 0; bx = odd + 1; bz = 0; }
            else             { ax = odd - 1; az = ACH; bx = odd + 1; bz = ACH; }
            va = &c->v[az * ACV + ax];
            vb = &c->v[bz * ACV + bx];
            vo = &c->snap[e][k];
            /* Colapso al extremo A (no punto medio): el borde HD queda como
             * A-A (degenerado) + A-B, identico a la arista A-B del chunk LOD.
             * Un punto medio redondeado dejaba una union en T y la
             * rasterizacion abria grietas de 1 px por las que se veia el
             * cielo (rayas claras en las juntas de chunks). */
            vo->x = va->x;
            vo->y = va->y;
            vo->z = va->z;
            if (e == 0 || e == 1) {
                vo->u = (u8)((e == 0) ? 0 : ACH);
                vo->v = (u8)odd;
            } else {
                vo->u = (u8)odd;
                vo->v = (u8)((e == 2) ? 0 : ACH);
            }
            vo->shade = (u8)(((int)va->shade + (int)vb->shade + 1) >> 1);
            vo->pad = 0;
        }
    }
}

/* Construye un chunk en el pool (desaloja el LRU no necesario si hace falta).
 * Devuelve el slot o -1 si todos los slots son necesarios este frame. */
static int archi_pool_build(mw_archi *a, int id)
{
    int face = id / MW_ARCHI_CHUNKS_PER_FACE;
    int rem = id % MW_ARCHI_CHUNKS_PER_FACE;
    int cz = rem / ACHN;
    int cx = rem % ACHN;
    int slot = -1, i;
    u32 oldest = 0xFFFFFFFFu;
    mw_archi_chunk *c;

    for (i = 0; i < MW_ARCHI_SLOTS; ++i) {
        if (!a->chunks[i].valid) {
            slot = i;
            break;
        }
        if (a->chunks[i].stamp != a->stamp_counter &&
            a->chunks[i].stamp < oldest) {
            oldest = a->chunks[i].stamp;
            slot = i;
        }
    }
    if (slot < 0)
        return -1;
    c = &a->chunks[slot];
    if (c->valid) {
        int old = CHUNK_ID(c->face, c->cx, c->cz);
        a->slot_of[old] = -1;
        a->evictions++;
    }
    archi_chunk_build(a, c, face, cx, cz);
    c->stamp = a->stamp_counter;
    a->slot_of[id] = (s8)slot;
    a->loads++;
    return slot;
}

static s64 archi_dotw(mw_vec3 x, mw_vec3 y)
{
    return (((s64)x.x * y.x) >> 16) + (((s64)x.y * y.y) >> 16) +
           (((s64)x.z * y.z) >> 16);
}

static int archi_hidden_horizon(const mw_archi *a, const mw_archi_meta *m,
                                mw_vec3 cam, fx camlen)
{
    s64 dotc = archi_dotw(m->center, cam);
    s64 rcam = ((s64)m->bound_r * camlen) >> 16;
    s64 r2 = ((s64)a->radius * a->radius) >> 16;

    return (dotc + rcam < r2 - FX(4)) ? 1 : 0;
}

static fx archi_view_setup(mw_archi *a, mw_vec3 cam)
{
    fx rc = mw_vec3_length(cam);
    fx alt = rc - a->radius;
    fx hz, cap, lim;

    if (alt < FX(0.5))
        alt = FX(0.5);
    hz = fx_sqrt(fx_mul(FX(2), fx_mul(a->radius, alt)) + fx_mul(alt, alt));
    cap = fx_mul(fx_from_int(MW_ARCHI_VIEW_CELLS), a->cell_arc);
    lim = hz < cap ? hz : cap;
    if (lim < FX(4))
        lim = FX(4);
    a->horizon_dist = hz;
    a->view_limit = lim;
    return lim;
}

static mw_vec3 archi_cam_fwd(const mw_camera *cam)
{
    if (cam->custom)
        return cam->fwd;
    {
        fx sy = fx_sin(cam->yaw), cy = fx_cos(cam->yaw);
        fx sp = fx_sin(cam->pitch), cp = fx_cos(cam->pitch);
        return mw_vec3_make(fx_mul(sy, cp), sp, fx_mul(cy, cp));
    }
}

/* Cono de vision amplio (~78 grados + radio angular) para precargar. */
static int archi_in_cone(const mw_archi_meta *m, mw_vec3 cam,
                         mw_vec3 camfwd, fx dist)
{
    mw_vec3 to;
    fx proj, c, rr;

    if (dist <= m->bound_r + FX(1.0))
        return 1;
    to = mw_vec3_sub(m->center, cam);
    proj = mw_vec3_dot(to, camfwd);
    c = fx_div(proj, dist);
    rr = fx_div(m->bound_r, dist);
    return (c + rr >= FX(0.20)) ? 1 : 0;
}

/* Actualiza el pool: marca necesarios y construye 1 chunk (rafaga si >6). */
static void archi_stream(mw_archi *a, const mw_camera *cam, mw_vec3 camv,
                         fx camlen, mw_vec3 camfwd)
{
    u32 miss[MW_ARCHI_TOTAL_CHUNKS];
    fx mdist[MW_ARCHI_TOTAL_CHUNKS];
    int nm = 0, i, k, budget;
    fx lim = a->view_limit;
    u32 stamp;

    memset(a->needed_flag, 0, sizeof(a->needed_flag));
    stamp = ++a->stamp_counter;
    a->culled_horizon = a->culled_frustum = a->culled_fog = 0;
    a->last_needed = 0;
    a->last_missing = 0;

    for (i = 0; i < MW_ARCHI_TOTAL_CHUNKS; ++i) {
        const mw_archi_meta *m = &a->meta[i];
        fx dist;
        if (archi_hidden_horizon(a, m, camv, camlen)) {
            a->culled_horizon++;
            continue;
        }
        dist = mw_vec3_length(mw_vec3_sub(m->center, camv));
        if (dist - m->bound_r > lim) {
            a->culled_fog++;
            continue;
        }
        if (!archi_in_cone(m, camv, camfwd, dist)) {
            a->culled_frustum++;
            continue;
        }
        a->needed_flag[i] = 1;
        a->last_needed++;
        if (a->slot_of[i] >= 0) {
            a->chunks[a->slot_of[i]].stamp = stamp;
        } else {
            miss[nm] = (u32)i;
            mdist[nm] = dist;
            nm++;
        }
    }
    if (a->last_needed > a->needed_max)
        a->needed_max = a->last_needed;
    a->last_missing = (u32)nm;
    if (nm <= 0)
        return;
    budget = (nm > 6) ? 8 : 1;

    for (k = 0; k < budget && nm > 0; ++k) {
        int best = 0, j;
        for (j = 1; j < nm; ++j) {
            if (mdist[j] < mdist[best])
                best = j;
        }
        archi_pool_build(a, (int)miss[best]);
        /* quitar de la lista */
        miss[best] = miss[nm - 1];
        mdist[best] = mdist[nm - 1];
        nm--;
    }
    (void)cam;
}

/* ========================================================================= */
/* Emision de geometria (HAL de mw_render)                                   */
/* ========================================================================= */
static const int k_tex_ids[4] = {
    MW_TEX_SAND, MW_TEX_GRASS, MW_TEX_ROCK, MW_TEX_SNOW
};

typedef struct {
    fx limit;
    fx fog_start;
    fx fog_inv;
} archi_view;

static void archi_make_view(const mw_archi *a, archi_view *v)
{
    fx e = fx_mul(a->view_limit, FX(0.97));
    v->limit = a->view_limit;
    v->fog_start = fx_mul(a->view_limit, FX(0.56));
    if (e <= v->fog_start)
        e = v->fog_start + FX(0.5);
    v->fog_inv = fx_div(FX_ONE, e - v->fog_start);
}

static u8 archi_fog_level(const archi_view *v, fx d)
{
    fx t;
    int lvl;

    if (d <= v->fog_start)
        return 0;
    if (d >= v->limit)
        return 15;
    t = fx_mul(d - v->fog_start, v->fog_inv);
    if (t > FX_ONE)
        t = FX_ONE;
    t = fx_mul(t, t);
    lvl = fx_to_int(fx_mul(t, FX(15)) + FX_HALF);
    if (lvl < 0) lvl = 0;
    if (lvl > 15) lvl = 15;
    return (u8)lvl;
}

/* Altura pre-tallado de un vertice de rejilla: como archi_vheight pero los
 * rios recuperan los 22 pasos que se restaron al cauce. Da una lamina de agua
 * continua y suave sobre el canal en V en lugar de placas flotantes. */
static fx archi_pre_vheight(const mw_archi *a, int face, int gx, int gz)
{
    fx sum = 0;
    int cnt = 0, dx, dz;

    for (dz = -1; dz <= 0; ++dz) {
        for (dx = -1; dx <= 0; ++dx) {
            u8 f = (u8)face;
            s32 ci = gx + dx, cj = gz + dz;
            if (archi_cell_ref(&f, &ci, &cj)) {
                int ix = IDX(f, ci, cj);
                s32 h = a->hgt[ix];
                if (a->att[ix] & MW_ARCHI_RIVER_BIT)
                    h += ARCHI_RIVER_DROP;
                sum += HFX(h);
                cnt++;
            }
        }
    }
    return cnt ? sum / cnt : 0;
}

/* Nivel de la lamina de rio en un vertice: pre-tallado suavizado con sus 4
 * vecinos (peso 2 al central). Evita los escalones en tramos empinados; lo
 * usan por igual el dibujo del agua y la altura caminable. */
static fx archi_river_level(const mw_archi *a, int face, int gx, int gz)
{
    static const int dx[4] = { -1, 1, 0, 0 };
    static const int dz[4] = { 0, 0, -1, 1 };
    fx c = archi_pre_vheight(a, face, gx, gz);
    fx sum = c * 2;
    int w = 2, k;

    for (k = 0; k < 4; ++k) {
        fx h = archi_pre_vheight(a, face, gx + dx[k], gz + dz[k]);
        if (h > 0) {   /* 0 = fuera del planeta (esquina de cubo) */
            sum += h;
            w++;
        }
    }
    return sum / w;
}

/* Pendiente local de la lamina (pasos de 1/8 u por celda) para la espuma. */
static fx archi_river_slope(const mw_archi *a, int face, int gx, int gz)
{
    fx sx = archi_pre_vheight(a, face, gx + 1, gz) -
            archi_pre_vheight(a, face, gx - 1, gz);
    fx sz = archi_pre_vheight(a, face, gx, gz + 1) -
            archi_pre_vheight(a, face, gx, gz - 1);
    if (sx < 0) sx = -sx;
    if (sz < 0) sz = -sz;
    return (sx + sz) >> 1;
}
/* Vecino logico de un chunk por una de sus 4 aristas locales. */
static int archi_neighbor_chunk(int face, int cx, int cz, int edge,
                                int *nf, int *ncx, int *ncz)
{
    s32 ci, cj;
    u8 f = (u8)face;

    if (edge == 0)      { ci = cx * ACH - 1;        cj = cz * ACH + ACH / 2; }
    else if (edge == 1) { ci = cx * ACH + ACH;      cj = cz * ACH + ACH / 2; }
    else if (edge == 2) { ci = cx * ACH + ACH / 2;  cj = cz * ACH - 1; }
    else                { ci = cx * ACH + ACH / 2;  cj = cz * ACH + ACH; }
    if (!archi_cell_ref(&f, &ci, &cj))
        return 0;
    *nf = f;
    *ncx = (int)(ci / ACH);
    *ncz = (int)(cj / ACH);
    return 1;
}

static void archi_corner(const mw_archi_chunk *c, const u8 *vfog,
                         int lx, int lz, int lod, u8 snap,
                         mw_archi_vert *out, u8 *fog)
{
    int ix = lod ? (lx & ~1) : lx;
    int iz = lod ? (lz & ~1) : lz;

    *out = c->v[iz * ACV + ix];
    *fog = vfog[iz * ACV + ix];
    if (!lod) {
        if ((ix == 0 || ix == ACH) && (iz & 1)) {
            u8 e = (u8)(ix == 0 ? 0 : 1);
            if (snap & (1u << e)) {
                *out = c->snap[e][iz >> 1];
                *fog = (u8)((vfog[(iz - 1) * ACV + ix] +
                             vfog[(iz + 1) * ACV + ix] + 1) >> 1);
            }
        } else if ((iz == 0 || iz == ACH) && (ix & 1)) {
            u8 e = (u8)(iz == 0 ? 2 : 3);
            if (snap & (1u << e)) {
                *out = c->snap[e][ix >> 1];
                *fog = (u8)((vfog[iz * ACV + (ix - 1)] +
                             vfog[iz * ACV + (ix + 1)] + 1) >> 1);
            }
        }
    }
}

static void archi_mkvert(const mw_archi_chunk *c, const mw_archi_vert *v,
                         u8 fog, mw_vertex *out)
{
    out->x = c->center.x + (fx)((s32)v->x * 512);
    out->y = c->center.y + (fx)((s32)v->y * 512);
    out->z = c->center.z + (fx)((s32)v->z * 512);
    out->u = (fx)((u32)v->u * ARCHI_TPC) << 16;
    out->v = (fx)((u32)v->v * ARCHI_TPC) << 16;
    out->shade = v->shade;
    out->fog = fog;
}

static void archi_emit_terrain(const mw_archi_chunk *c, const archi_view *view,
                               mw_vec3 camv, int lod, u8 snap)
{
    u8 vfog[ACV * ACV];
    int lx, lz, st = lod ? 2 : 1;
    int t, li, lj;

    for (lz = 0; lz <= ACH; lz += st) {
        for (lx = 0; lx <= ACH; lx += st) {
            const mw_archi_vert *v = &c->v[lz * ACV + lx];
            fx x = c->center.x + (fx)((s32)v->x * 512);
            fx y = c->center.y + (fx)((s32)v->y * 512);
            fx z = c->center.z + (fx)((s32)v->z * 512);
            fx d = fx_dist3d(x, y, z, camv.x, camv.y, camv.z);
            vfog[lz * ACV + lx] = archi_fog_level(view, d);
        }
    }

    for (t = 0; t < 4; ++t) {
        int tex = k_tex_ids[t];
        if (!mw_texture_ready(tex))
            continue;
        for (lj = 0; lj < ACH; lj += st) {
            for (li = 0; li < ACH; li += st) {
                mw_archi_vert cv[4];
                mw_vertex vv[4];
                u8 fg[4];
                int k;
                static const int ox[4] = { 0, 1, 1, 0 };
                static const int oz[4] = { 0, 0, 1, 1 };
                if (c->cell_tex[lj * ACH + li] != t)
                    continue;
                for (k = 0; k < 4; ++k) {
                    int qx = li + ox[k] * st;
                    int qz = lj + oz[k] * st;
                    archi_corner(c, vfog, qx, qz, lod, snap, &cv[k], &fg[k]);
                    archi_mkvert(c, &cv[k], fg[k], &vv[k]);
                }
                mw_render_tri(&vv[0], &vv[1], &vv[2], tex);
                mw_render_tri(&vv[0], &vv[2], &vv[3], tex);
            }
        }
    }
}

static void archi_emit_water(mw_archi *a, const mw_archi_chunk *c, int face,
                             int cx, int cz, const archi_view *view,
                             mw_vec3 camv, u32 tick)
{
    fx su = (fx)((u32)((tick & 0xFFFFFu) * 460u));
    fx sv = (fx)((u32)((tick & 0xFFFFFu) * 295u));
    static const int ox[4] = { 0, 1, 1, 0 };
    static const int oz[4] = { 0, 0, 1, 1 };
    int bi, bj, ci, cj;

    if (!mw_texture_ready(MW_TEX_WATER))
        return;

    /* Mar: malla gruesa (paso 4 celdas) solo donde hay agua. */
    for (bj = 0; bj < ACH; bj += 4) {
        for (bi = 0; bi < ACH; bi += 4) {
            fx hh[4];
            mw_vertex vv[4];
            int k, any = 0;
            fx hc;

            for (k = 0; k < 4; ++k) {
                int gx = cx * ACH + bi + ox[k] * 4;
                int gz = cz * ACH + bj + oz[k] * 4;
                hh[k] = archi_vheight(a, face, gx, gz);
                if (hh[k] <= HFX(MW_ARCHI_H_SEA))
                    any = 1;
            }
            hc = archi_vheight(a, face, cx * ACH + bi + 2,
                               cz * ACH + bj + 2);
            if (hc <= HFX(MW_ARCHI_H_SEA))
                any = 1;
            if (!any)
                continue;

            for (k = 0; k < 4; ++k) {
                int gx = cx * ACH + bi + ox[k] * 4;
                int gz = cz * ACH + bj + oz[k] * 4;
                mw_vec3 dir = archi_dir_grid(face, gx, gz);
                mw_vec3 p = mw_vec3_scale(dir, a->radius);
                fx depth = HFX(MW_ARCHI_H_SEA) - hh[k];
                u8 sh;
                fx d = fx_dist3d(p.x, p.y, p.z, camv.x, camv.y, camv.z);

                if (depth < HFX(6))
                    sh = (u8)(12 + (((tick / 130u) + (u32)gx + (u32)gz) & 1u));
                else if (depth < HFX(20))
                    sh = 11;
                else
                    sh = 10;
                vv[k].x = p.x;
                vv[k].y = p.y;
                vv[k].z = p.z;
                vv[k].u = (fx)(gx * 8) * FX_ONE + su;
                vv[k].v = (fx)(gz * 8) * FX_ONE + sv;
                vv[k].shade = sh;
                vv[k].fog = archi_fog_level(view, d);
            }
            mw_render_tri(&vv[0], &vv[1], &vv[2], MW_TEX_WATER);
            mw_render_tri(&vv[0], &vv[2], &vv[3], MW_TEX_WATER);
        }
    }

    /* Rios: lamina plana por celda de rio a su nivel pre-tallado. */
    for (cj = 0; cj < ACH; ++cj) {
        for (ci = 0; ci < ACH; ++ci) {
            int i = cx * ACH + ci;
            int j = cz * ACH + cj;
            int at;
            mw_vertex vv[4];
            int k;

            at = a->att[IDX(face, i, j)];
            if (!(at & MW_ARCHI_RIVER_BIT))
                continue;
            for (k = 0; k < 4; ++k) {
                int gx = i + ox[k];
                int gz = j + oz[k];
                mw_vec3 dir = archi_dir_grid(face, gx, gz);
                fx walt = archi_alt_from_hfx(
                    archi_river_level(a, face, gx, gz));
                fx slope = archi_river_slope(a, face, gx, gz);
                mw_vec3 p;
                fx d;

                if (walt < 0)
                    walt = 0;
                walt -= FX(0.22);
                p = mw_vec3_scale(dir, a->radius + walt);
                d = fx_dist3d(p.x, p.y, p.z, camv.x, camv.y, camv.z);
                vv[k].x = p.x;
                vv[k].y = p.y;
                vv[k].z = p.z;
                vv[k].u = (fx)(gx * 8) * FX_ONE + su;
                vv[k].v = (fx)(gz * 8) * FX_ONE + sv;
                /* espuma: mas claro y animado cuanto mas empinada la lamina */
                if (slope > FX(9))
                    vv[k].shade = (u8)(14 + ((tick / 60u + (u32)(gx + gz)) & 1u));
                else if (slope > FX(4))
                    vv[k].shade = 13;
                else
                    vv[k].shade = (u8)(12 + ((tick / 90u + (u32)(gx + gz)) & 1u));
                vv[k].fog = archi_fog_level(view, d);
            }
            mw_render_tri(&vv[0], &vv[1], &vv[2], MW_TEX_WATER);
            mw_render_tri(&vv[0], &vv[2], &vv[3], MW_TEX_WATER);
        }
    }
}

typedef struct {
    u8 id;
    u8 slot;
    u8 lod;
    u8 pad;
    fx dist;
} archi_draw;

/* Emite un chunk completo (terreno + agua). */
static void archi_emit_chunk(mw_archi *a, int id, const mw_archi_chunk *c,
                             int lod, const archi_view *view, mw_vec3 camv,
                             u32 tick)
{
    int face = id / MW_ARCHI_CHUNKS_PER_FACE;
    int rem = id % MW_ARCHI_CHUNKS_PER_FACE;
    int cz = rem / ACHN;
    int cx = rem % ACHN;
    u8 snap = 0;

    if (lod == 0) {
        int e;
        for (e = 0; e < 4; ++e) {
            int nf, ncx, ncz;
            if (archi_neighbor_chunk(face, cx, cz, e, &nf, &ncx, &ncz)) {
                int nid = CHUNK_ID(nf, ncx, ncz);
                if (a->draw_state[nid] != 2)
                    snap |= (u8)(1u << e);
            } else {
                snap |= (u8)(1u << e);
            }
        }
    }
    archi_emit_terrain(c, view, camv, lod, snap);
    archi_emit_water(a, c, face, cx, cz, view, camv, tick);
}

/* Vegetacion determinista via bits de prop + hash espacial (solo chunks HD). */
static void archi_emit_props(mw_archi *a, const archi_draw *dl, int nd,
                             const archi_view *view, mw_vec3 camv)
{
    int di, cnt = 0;

    for (di = 0; di < nd && cnt < ARCHI_MAX_PROPS; ++di) {
        int face = dl[di].id / MW_ARCHI_CHUNKS_PER_FACE;
        int rem = dl[di].id % MW_ARCHI_CHUNKS_PER_FACE;
        int cz = rem / ACHN;
        int cx = rem % ACHN;
        int ci, cj;

        if (dl[di].lod != 0)
            continue;
        for (cj = 0; cj < ACH && cnt < ARCHI_MAX_PROPS; ++cj) {
            for (ci = 0; ci < ACH && cnt < ARCHI_MAX_PROPS; ++ci) {
                int i = cx * ACH + ci;
                int j = cz * ACH + cj;
                u8 at = a->att[IDX(face, i, j)];
                u8 prop = MW_ARCHI_PROP(at);
                mw_vec3 dir, pos;
                fx gu, gv, hfx, alt, d, fog;
                fx w, h, sc;
                int tex, shade;
                u32 hs;

                if (prop == MW_ARCHI_PROP_NONE)
                    continue;
                if (at & MW_ARCHI_RIVER_BIT)
                    continue;
                gu = ((fx)i << 16) + FX_HALF;
                gv = ((fx)j << 16) + FX_HALF;
                dir = archi_dir_pos(face, gu, gv);
                hfx = (archi_vheight(a, face, i, j) +
                       archi_vheight(a, face, i + 1, j) +
                       archi_vheight(a, face, i, j + 1) +
                       archi_vheight(a, face, i + 1, j + 1)) >> 2;
                alt = archi_alt_from_hfx(hfx);
                pos = mw_vec3_scale(dir, a->radius + alt);
                d = fx_dist3d(pos.x, pos.y, pos.z, camv.x, camv.y, camv.z);
                if (d > fx_mul(view->limit, FX(0.97)))
                    continue;
                fog = archi_fog_level(view, d);
                if (fog >= 15)
                    continue;
                hs = ((u32)(face * 131 + i + 1) * 73856093u) ^
                     ((u32)(j + 3) * 19349663u) ^ a->seed;
                sc = FX(0.80) + (fx)((s32)(hs & 15u) * 1790);  /* 0.80..1.17 */
                tex = MW_TEX_TREE;
                shade = 12;
                switch (prop) {
                case MW_ARCHI_PROP_TREE:
                    w = fx_mul(FX(1.7), sc); h = fx_mul(FX(3.1), sc);
                    shade = 11 + (int)((hs >> 4) & 2u);
                    break;
                case MW_ARCHI_PROP_PINE:
                    w = fx_mul(FX(1.35), sc); h = fx_mul(FX(3.7), sc);
                    shade = 8 + (int)((hs >> 4) & 2u);
                    break;
                case MW_ARCHI_PROP_PALM:
                    w = fx_mul(FX(1.55), sc); h = fx_mul(FX(3.3), sc);
                    shade = 13;
                    break;
                default:
                    w = fx_mul(FX(1.3), sc); h = fx_mul(FX(1.0), sc);
                    tex = MW_TEX_BOULDER;
                    shade = 10 + (int)((hs >> 4) & 2u);
                    break;
                }
                if (!mw_texture_ready(tex))
                    continue;
                mw_render_billboard(pos.x, pos.y, pos.z, w, h, tex,
                                    (u8)shade, (u8)fog);
                cnt++;
            }
        }
    }
}

/* ========================================================================= */
/* Fauna: pool activo de 12 animales reciclados delante del jugador          */
/* ========================================================================= */
static void archi_fauna_spawn(mw_archi *a, int idx, int around)
{
    mw_archi_animal *an = &a->fauna[idx];
    u32 h = (a->fauna_counter++) * 2654435761u + a->seed * 7919u +
            (u32)idx * 104729u;
    fx dist = FX(4.0) + fx_mul(fx_from_int((s32)(h & 255u)), FX(0.045));
    fx mu, mv;
    u8 nf = a->face;
    fx nu, nv;
    archi_ground g;

    if (around) {
        s32 ang = (s32)(h & 4095u);
        mu = fx_sin(ang);
        mv = fx_cos(ang);
    } else {
        mw_vec3 tu, tv, move = a->last_move;
        fx s, c, fu, fv;
        s32 la;
        if (mw_vec3_length(move) < FX(0.05))
            move = a->yaw_fwd;
        archi_tangents(a->face, a->up, &tu, &tv);
        fu = mw_vec3_dot(move, tu);
        fv = mw_vec3_dot(move, tv);
        la = (s32)((h >> 8) & 31u) * 40 - 620;   /* +-55 grados */
        s = fx_sin(la);
        c = fx_cos(la);
        mu = fx_mul(fu, c) - fx_mul(fv, s);
        mv = fx_mul(fu, s) + fx_mul(fv, c);
    }
    nu = a->u + fx_mul(mu, dist);
    nv = a->v + fx_mul(mv, dist);
    archi_resolve_pos(&nf, &nu, &nv);
    archi_ground_at(a, nf, nu, nv, &g);
    an->active = 1;
    an->face = nf;
    an->u = nu;
    an->v = nv;
    an->phase = fx_from_int((s32)((h >> 4) & 4095u));
    an->counter = (u16)(h & 0xFFFFu);
    an->pad = 0;
    if (g.kind != 0) {
        an->kind = 0;   /* pez en mar o rio */
        an->speed = fx_from_int(90 + (s32)((h >> 13) & 3u) * 30);
        an->radius_off = 0;
    } else if (g.biome == MW_ARCHI_B_HIGHLAND ||
               g.biome == MW_ARCHI_B_ROCK ||
               g.biome == MW_ARCHI_B_SNOW ||
               g.biome == MW_ARCHI_B_TUNDRA ||
               ((h >> 16) & 7u) == 0u) {
        an->kind = 1;   /* ave sobre montanas o al azar */
        an->speed = fx_from_int(180 + (s32)((h >> 13) & 3u) * 60);
        an->radius_off = FX(3.2) + (fx)((s32)((h >> 18) & 3u) * 52429);
    } else {
        an->kind = 2;   /* critter terrestre */
        an->speed = fx_from_int(70 + (s32)((h >> 13) & 3u) * 25);
        an->radius_off = 0;
    }
}

/* Posicion 3D actual de un animal (animacion circular local + apoyo). */
static int archi_fauna_pos(const mw_archi *a, const mw_archi_animal *an,
                           mw_vec3 *pos)
{
    s32 ang = fx_to_int(an->phase) +
              fx_to_int(fx_mul(a->time, an->speed));
    fx s = fx_sin(ang), c = fx_cos(ang);
    fx ou, ov, extra = 0;
    u8 nf = an->face;
    fx nu, nv;
    archi_ground g;

    if (an->kind == 0) {
        ou = fx_mul(s, FX(1.5));
        ov = fx_mul(c, FX(1.0));
    } else if (an->kind == 1) {
        ou = fx_mul(s, FX(3.0));
        ov = fx_mul(c, FX(3.0));
        extra = an->radius_off + fx_mul(fx_sin(ang * 2), FX(0.6));
    } else {
        ou = fx_mul(s, FX(1.2));
        ov = fx_mul(c, FX(0.8));
    }
    nu = an->u + ou;
    nv = an->v + ov;
    archi_resolve_pos(&nf, &nu, &nv);
    archi_ground_at(a, nf, nu, nv, &g);
    if (an->kind == 0) {
        if (g.kind == 0) {
            /* el pez no debe quedar sobre tierra: volver al ancla */
            nf = an->face;
            nu = an->u;
            nv = an->v;
            archi_ground_at(a, nf, nu, nv, &g);
            if (g.kind == 0)
                return 0;
        }
        *pos = mw_vec3_scale(archi_dir_pos(nf, nu, nv),
                             a->radius + g.alt + FX(0.05));
    } else if (an->kind == 1) {
        *pos = mw_vec3_scale(archi_dir_pos(nf, nu, nv),
                             a->radius + g.alt + extra);
    } else {
        *pos = mw_vec3_scale(archi_dir_pos(nf, nu, nv),
                             a->radius + g.alt);
    }
    return 1;
}

static void archi_fauna_render(mw_archi *a, const archi_view *view,
                               mw_vec3 camv)
{
    int i;

    for (i = 0; i < MW_ARCHI_FAUNA; ++i) {
        const mw_archi_animal *an = &a->fauna[i];
        mw_vec3 pos;
        fx d, fog, w, h;
        int tex;
        u8 shade;

        if (!an->active || !archi_fauna_pos(a, an, &pos))
            continue;
        d = fx_dist3d(pos.x, pos.y, pos.z, camv.x, camv.y, camv.z);
        if (d > fx_mul(view->limit, FX(0.9)))
            continue;
        fog = archi_fog_level(view, d);
        if (fog >= 15)
            continue;
        if (an->kind == 0) {
            tex = MW_TEX_FISH;
            w = FX(1.3);
            h = FX(0.55);
            shade = 13;
        } else if (an->kind == 1) {
            fx flap = fx_abs(fx_sin(fx_to_int(fx_mul(a->time, FX(420))) +
                                    fx_to_int(an->phase)));
            tex = MW_TEX_BIRD;
            w = FX(2.1);
            h = FX(0.9) + fx_mul(flap, FX(0.7));
            shade = 14;
        } else {
            tex = MW_TEX_CRITTER;
            w = FX(1.5);
            h = FX(1.25);
            shade = 12;
        }
        if (!mw_texture_ready(tex))
            continue;
        if (an->kind == 0 || an->kind == 1)
            mw_render_billboard(pos.x, pos.y - (h >> 1), pos.z, w, h, tex,
                                shade, (u8)fog);
        else
            mw_render_billboard(pos.x, pos.y, pos.z, w, h, tex, shade,
                                (u8)fog);
    }
}

/* ========================================================================= */
/* Vista orbital: globo completo de baja resolucion desde el mapa logico     */
/* ========================================================================= */
#define ARCHI_ORBIT_G 16   /* 16x16 quads por cara (paso 4 celdas) */

static void archi_render_orbit(mw_archi *a, const mw_camera *cam, u32 tick)
{
    static const int ox[4] = { 0, 1, 1, 0 };
    static const int oz[4] = { 0, 0, 1, 1 };
    mw_vec3 camv = mw_vec3_make(cam->x, cam->y, cam->z);
    const int G = ARCHI_ORBIT_G;
    const int step = AN / G;
    s64 limb = a->radius;   /* cd (unitario) . cam >= R  <=>  visible */
    int face, t, j, i;

    for (face = 0; face < MW_ARCHI_FACES; ++face) {
        mw_vertex vert[17 * 17];
        fx hcor[17 * 17];
        mw_vec3 dirs[17 * 17];
        int ix, iz;

        for (iz = 0; iz <= G; ++iz) {
            for (ix = 0; ix <= G; ++ix) {
                int gx = ix * step, gz = iz * step;
                int o = iz * (G + 1) + ix;
                fx hfx = archi_vheight(a, face, gx, gz);
                fx alt = archi_alt_from_hfx(hfx);
                mw_vec3 dir = archi_dir_grid(face, gx, gz);
                mw_vec3 p = mw_vec3_scale(dir, a->radius + alt);
                hcor[o] = hfx;
                dirs[o] = dir;
                vert[o].x = p.x;
                vert[o].y = p.y;
                vert[o].z = p.z;
                vert[o].u = (fx)(gx * ARCHI_TPC) << 16;
                vert[o].v = (fx)(gz * ARCHI_TPC) << 16;
                vert[o].shade = 12;
                vert[o].fog = 0;
            }
        }

        for (t = 0; t < 4; ++t) {
            if (!mw_texture_ready(k_tex_ids[t]))
                continue;
            for (j = 0; j < G; ++j) {
                for (i = 0; i < G; ++i) {
                    int c00 = j * (G + 1) + i;
                    int c10 = c00 + 1;
                    int c01 = c00 + (G + 1);
                    int c11 = c01 + 1;
                    int ids[4];
                    int gi = i * step, gj = j * step;
                    u8 at, tx;
                    mw_vec3 cd, tu, tv, nrm;
                    fx l1, l2, dsun, shade_f;
                    mw_vertex vv[4];
                    int q, sh;

                    ids[0] = c00; ids[1] = c10; ids[2] = c11; ids[3] = c01;
                    at = a->att[IDX(face, gi, gj)];
                    tx = archi_biome_tex(MW_ARCHI_BIOME(at));
                    if (tx != t)
                        continue;
                    cd = dirs[c00];
                    /* cara trasera o mas alla del limbo respecto al mar */
                    if (archi_dotw(cd, camv) < limb - FX(2))
                        continue;
                    /* fondo marino profundo: lo cubre el agua orbital */
                    if (hcor[c00] <= HFX(MW_ARCHI_H_SEA) &&
                        hcor[c10] <= HFX(MW_ARCHI_H_SEA) &&
                        hcor[c01] <= HFX(MW_ARCHI_H_SEA) &&
                        hcor[c11] <= HFX(MW_ARCHI_H_SEA))
                        continue;

                    l1 = fx_mul((hcor[c10] - hcor[c00]) >> 3, a->inv_arc1);
                    l2 = fx_mul((hcor[c01] - hcor[c00]) >> 3, a->inv_arc1);
                    archi_tangents(face, cd, &tu, &tv);
                    nrm = mw_vec3_normalize(
                        mw_vec3_sub(mw_vec3_sub(cd, mw_vec3_scale(tu, l1)),
                                    mw_vec3_scale(tv, l2)));
                    dsun = mw_vec3_dot(nrm, mw_sun_dir);
                    if (dsun < 0)
                        dsun = 0;
                    shade_f = FX(0.42) + fx_mul(dsun, FX(0.56));
                    sh = fx_to_int(fx_mul(shade_f, FX(15)) + FX_HALF);
                    if (sh < 3) sh = 3;
                    if (sh > 15) sh = 15;
                    for (q = 0; q < 4; ++q) {
                        vv[q] = vert[ids[q]];
                        vv[q].shade = (u8)sh;
                        if (hcor[ids[q]] <= HFX(MW_ARCHI_H_SEA))
                            vv[q].shade = (u8)(sh * 3 / 4);
                    }
                    mw_render_tri(&vv[0], &vv[1], &vv[2], k_tex_ids[t]);
                    mw_render_tri(&vv[0], &vv[2], &vv[3], k_tex_ids[t]);
                }
            }
        }

        /* Agua orbital: quads de 4 celdas sobre la esfera de radio R. */
        if (mw_texture_ready(MW_TEX_WATER)) {
            fx su = (fx)((u32)((tick & 0xFFFFFu) * 460u));
            fx sv = (fx)((u32)((tick & 0xFFFFFu) * 295u));
            for (j = 0; j < G; ++j) {
                for (i = 0; i < G; ++i) {
                    int gx = i * step, gz = j * step;
                    int any = 0;
                    mw_vertex vv[4];
                    int q;
                    for (q = 0; q < 4; ++q) {
                        int cx = gx + ox[q] * step;
                        int cz = gz + oz[q] * step;
                        if (archi_vheight(a, face, cx, cz) <=
                            HFX(MW_ARCHI_H_SEA))
                            any = 1;
                    }
                    if (!any)
                        continue;
                    if (archi_dotw(archi_dir_grid(face, gx + step / 2,
                                                  gz + step / 2), camv) <
                        limb - FX(3))
                        continue;
                    for (q = 0; q < 4; ++q) {
                        int cx = gx + ox[q] * step;
                        int cz = gz + oz[q] * step;
                        mw_vec3 dir = archi_dir_grid(face, cx, cz);
                        mw_vec3 p = mw_vec3_scale(dir, a->radius);
                        vv[q].x = p.x;
                        vv[q].y = p.y;
                        vv[q].z = p.z;
                        vv[q].u = (fx)(cx * 8) * FX_ONE + su;
                        vv[q].v = (fx)(cz * 8) * FX_ONE + sv;
                        vv[q].shade = 11;
                        vv[q].fog = 0;
                    }
                    mw_render_tri(&vv[0], &vv[1], &vv[2], MW_TEX_WATER);
                    mw_render_tri(&vv[0], &vv[2], &vv[3], MW_TEX_WATER);
                }
            }
        }
    }
}

/* ========================================================================= */
/* Render de superficie: chunks + props + fauna                              */
/* ========================================================================= */
static void archi_render_surface(mw_archi *a, const mw_camera *cam,
                                 mw_vec3 camv, fx camlen, u32 tick)
{
    archi_view view;
    archi_draw dl[MW_ARCHI_SLOTS + 4];
    int nd = 0, i, j;
    int scratch_ids[8];
    int ns = 0;

    archi_make_view(a, &view);
    a->last_lod0 = 0;
    a->last_lod1 = 0;

    /* 1. Chunks listos del pool, con frustum real del motor. */
    for (i = 0; i < MW_ARCHI_TOTAL_CHUNKS; ++i) {
        int s;
        const mw_archi_meta *m = &a->meta[i];
        fx dist;
        u8 lod;

        if (!a->needed_flag[i])
            continue;
        s = a->slot_of[i];
        if (s < 0)
            continue;
        if (!a->chunks[s].valid || a->chunks[s].stamp != a->stamp_counter)
            continue;
        if (!mw_render_sphere_visible(m->center.x, m->center.y, m->center.z,
                                      m->bound_r, a->view_limit))
            continue;
        dist = mw_vec3_length(mw_vec3_sub(m->center, camv));
        lod = (dist <= a->hd_dist) ? 0 : 1;
        a->draw_state[i] = (u8)(lod == 0 ? 2 : 1);
        if (lod == 0)
            a->last_lod0++;
        else
            a->last_lod1++;
        dl[nd].id = (u8)i;
        dl[nd].slot = (u8)s;
        dl[nd].lod = lod;
        dl[nd].dist = dist;
        nd++;
    }

    /* 2. Huecos: chunks necesarios aun sin construir -> malla temporal LOD 1. */
    for (i = 0; i < MW_ARCHI_TOTAL_CHUNKS && ns < 8; ++i) {
        const mw_archi_meta *m = &a->meta[i];
        if (!a->needed_flag[i] || a->draw_state[i] != 0)
            continue;
        if (!mw_render_sphere_visible(m->center.x, m->center.y, m->center.z,
                                      m->bound_r, a->view_limit))
            continue;
        a->draw_state[i] = 1;
        scratch_ids[ns++] = i;
        a->scratch_builds++;
        a->last_lod1++;
    }

    /* 3. Orden cerca -> lejos (ayuda al z-buffer software a rechazar antes). */
    for (i = 1; i < nd; ++i) {
        archi_draw key = dl[i];
        j = i - 1;
        while (j >= 0 && dl[j].dist > key.dist) {
            dl[j + 1] = dl[j];
            j--;
        }
        dl[j + 1] = key;
    }

    /* 4. Terreno y agua de los chunks del pool. */
    for (i = 0; i < nd; ++i) {
        const mw_archi_chunk *c = &a->chunks[dl[i].slot];
        archi_emit_chunk(a, dl[i].id, c, dl[i].lod, &view, camv, tick);
    }
    /* 5. Chunks temporales (sin cache). */
    for (i = 0; i < ns; ++i) {
        int id = scratch_ids[i];
        int face = id / MW_ARCHI_CHUNKS_PER_FACE;
        int rem = id % MW_ARCHI_CHUNKS_PER_FACE;
        archi_chunk_build(a, &a->scratch, face, rem % ACHN, rem / ACHN);
        a->scratch.stamp = a->stamp_counter;
        archi_emit_chunk(a, id, &a->scratch, 1, &view, camv, tick);
    }

    /* 6. Vegetacion (solo HD, cerca -> lejos) y fauna. */
    archi_emit_props(a, dl, nd, &view, camv);
    archi_fauna_render(a, &view, camv);
}

void mw_archi_render(mw_archi *a, const mw_camera *cam, u32 tick)
{
    mw_vec3 camv = mw_vec3_make(cam->x, cam->y, cam->z);
    fx camlen;

    a->frames++;
    camlen = mw_vec3_length(camv);
    archi_view_setup(a, camv);
    a->orbit = (camlen - a->radius > MW_ARCHI_ORBIT_ALT) ? 1 : 0;

    memset(a->draw_state, 0, sizeof(a->draw_state));
    if (a->orbit) {
        memset(a->needed_flag, 0, sizeof(a->needed_flag));
        a->last_needed = 0;
        a->last_missing = 0;
        a->last_lod0 = 0;
        a->last_lod1 = 0;
        archi_render_orbit(a, cam, tick);
        return;
    }
    archi_stream(a, cam, camv, camlen, archi_cam_fwd(cam));
    archi_render_surface(a, cam, camv, camlen, tick);
    (void)camlen;
}

/* ========================================================================= */
/* Actualizacion de ambiente: fauna y color de niebla por latitud            */
/* ========================================================================= */
static u8 archi_fog_for_player(const mw_archi *a)
{
    mw_vec3 d = archi_dir_pos(a->face, a->u, a->v);
    archi_ground g;
    fx e_hfx, temp;

    archi_ground_at(a, a->face, a->u, a->v, &g);
    e_hfx = g.hfx - HFX(MW_ARCHI_H_SEA);
    temp = archi_temperature(a, a->face, d, e_hfx);
    if (temp < FX(0.30) || g.biome == MW_ARCHI_B_SNOW ||
        g.biome == MW_ARCHI_B_TUNDRA)
        return MW_PAL_SKY(2);                      /* niebla glacial */
    if (g.biome == MW_ARCHI_B_DESERT ||
        (temp > FX(0.62) && g.biome == MW_ARCHI_B_SAVANNA))
        return MW_PAL_RAMP(MW_HUE_SAND, 11);       /* calima dorada */
    return 0;                                      /* cielo de horizonte */
}

void mw_archi_update(mw_archi *a, const mw_camera *cam, fx dt)
{
    int i;

    if (dt <= 0)
        dt = FX_ONE / 60;
    if (dt > FX(0.2))
        dt = FX(0.2);
    a->time += dt;

    for (i = 0; i < MW_ARCHI_FAUNA; ++i) {
        mw_archi_animal *an = &a->fauna[i];
        int far;
        if (!an->active) {
            archi_fauna_spawn(a, i, 0);
            continue;
        }
        if (an->face != a->face)
            far = 1;
        else {
            fx du = fx_abs(an->u - a->u);
            fx dv = fx_abs(an->v - a->v);
            far = (du > FX(21) || dv > FX(21)) ? 1 : 0;
        }
        if (far) {
            /* si el jugador se mueve, reciclar delante; si no, alrededor */
            int moving = (mw_vec3_length(a->last_move) > FX(0.6));
            archi_fauna_spawn(a, i, moving ? 0 : 1);
        }
    }

    if (cam && !cam->custom)
        a->fog_index = MW_FOG_SPACE;
    else
        a->fog_index = archi_fog_for_player(a);
}

u8 mw_archi_fog_color(const mw_archi *a, const mw_camera *cam)
{
    if (!cam->custom)
        return MW_FOG_SPACE;
    return a->fog_index;
}

/* ========================================================================= */
/* Consultas                                                                 */
/* ========================================================================= */
int mw_archi_face(const mw_archi *a) { return (int)a->face; }

const char *mw_archi_face_name(int face)
{
    if (face < 0 || face >= MW_ARCHI_FACES)
        return "?";
    return k_face_names[face];
}

fx mw_archi_altitude(const mw_archi *a) { return a->alt; }

const char *mw_archi_mode_name(const mw_archi *a)
{
    if (a->mode == 1)
        return "NAVEGANDO";
    if (a->mode == 2)
        return "VADEANDO RIO";
    if (!a->on_ground)
        return "SALTANDO";
    return "A PIE";
}

u8 mw_archi_biome(const mw_archi *a)
{
    if (a->biome >= MW_ARCHI_B_COUNT)
        return MW_ARCHI_BIOME(a->att[IDX(a->face, a->u >> 16, a->v >> 16)]);
    return a->biome;
}

const char *mw_archi_biome_name(u8 biome)
{
    if (biome >= MW_ARCHI_B_COUNT)
        return "?";
    return k_biome_names[biome];
}

const char *mw_archi_prop_name(u8 prop)
{
    if (prop > 4)
        return "?";
    return k_prop_names[prop];
}

u32 mw_archi_loads(const mw_archi *a) { return a->loads; }
u32 mw_archi_evictions(const mw_archi *a) { return a->evictions; }
u32 mw_archi_scratch_builds(const mw_archi *a) { return a->scratch_builds; }
u32 mw_archi_crossings(const mw_archi *a) { return a->crossings; }
u32 mw_archi_river_cells(const mw_archi *a) { return a->river_cells; }
fx  mw_archi_traveled(const mw_archi *a) { return a->traveled; }
fx  mw_archi_view_limit(const mw_archi *a) { return a->view_limit; }

int mw_archi_in_orbit(const mw_archi *a, const mw_camera *cam)
{
    mw_vec3 camv = mw_vec3_make(cam->x, cam->y, cam->z);
    return (mw_vec3_length(camv) - a->radius > MW_ARCHI_ORBIT_ALT) ? 1 : 0;
}

int mw_archi_slots_ready(const mw_archi *a)
{
    int i, n = 0;
    for (i = 0; i < MW_ARCHI_SLOTS; ++i)
        if (a->chunks[i].valid)
            n++;
    return n;
}

fx mw_archi_ground_alt(const mw_archi *a, int face, fx u, fx v)
{
    u8 f = (u8)(face % MW_ARCHI_FACES);
    archi_ground g;
    archi_resolve_pos(&f, &u, &v);
    archi_ground_at(a, f, u, v, &g);
    return g.alt;
}

int mw_archi_cell_info(const mw_archi *a, int face, int i, int j,
                       u8 *height, u8 *attr)
{
    u8 f = (u8)face;
    s32 ci = i, cj = j;
    if (face < 0 || face >= MW_ARCHI_FACES)
        return 0;
    if (!archi_cell_ref(&f, &ci, &cj))
        return 0;
    if (height) *height = a->hgt[IDX(f, ci, cj)];
    if (attr) *attr = a->att[IDX(f, ci, cj)];
    return 1;
}

u32 mw_archi_state_bytes(void)
{
    return (u32)sizeof(mw_archi);
}

/* ========================================================================= */
/* Pruebas de integridad                                                     */
/* ========================================================================= */

/* Compara la LUT de adyacencia contra la esfera 3D real. */
int mw_archi_check_topology(void)
{
    int fails = 0;
    int f, e, s;
    fx p_step = fx_div(fx_from_int(AN), fx_from_int(4));

    for (f = 0; f < MW_ARCHI_FACES; ++f) {
        for (e = 0; e < 4; ++e) {
            const archi_adj *ad = &k_adj[f][e];
            for (s = 0; s <= 4; ++s) {
                fx u, v, nu, nv;
                mw_vec3 d1, d2;

                /* punto sobre la arista: parametro 0..N en pasos de N/4 */
                {
                    fx p = p_step * (fx)s;
                    if (e == 0)      { u = p;            v = fx_from_int(AN); }
                    else if (e == 1) { u = fx_from_int(AN); v = p; }
                    else if (e == 2) { u = p;            v = 0; }
                    else             { u = 0;            v = p; }
                }
                nu = (fx)(ad->m00 * u + ad->m01 * v + (fx)ad->k0 * FX(AN));
                nv = (fx)(ad->m10 * u + ad->m11 * v + (fx)ad->k1 * FX(AN));
                d1 = archi_dir_pos(f, u, v);
                d2 = archi_dir_pos(ad->nb, nu, nv);
                if (fx_abs(d1.x - d2.x) > FX(0.01) ||
                    fx_abs(d1.y - d2.y) > FX(0.01) ||
                    fx_abs(d1.z - d2.z) > FX(0.01))
                    fails++;
            }
            /* ida y vuelta: arista de entrada en el vecino */
            {
                fx u, v, nu, nv;
                int e2 = -1;
                fx p = fx_from_int(AN / 2);
                if (e == 0)      { u = p;            v = fx_from_int(AN); }
                else if (e == 1) { u = fx_from_int(AN); v = p; }
                else if (e == 2) { u = p;            v = 0; }
                else             { u = 0;            v = p; }
                nu = (fx)(ad->m00 * u + ad->m01 * v + (fx)ad->k0 * FX(AN));
                nv = (fx)(ad->m10 * u + ad->m11 * v + (fx)ad->k1 * FX(AN));
                if (nu >= FX(AN) - 1) e2 = 1;
                else if (nu <= 1) e2 = 3;
                else if (nv >= FX(AN) - 1) e2 = 0;
                else if (nv <= 1) e2 = 2;
                if (e2 < 0 || k_adj[ad->nb][e2].nb != (u8)f)
                    fails++;
            }
        }
    }
    return fails;
}

/* Comprueba costuras: alturas y direcciones de vertices compartidos. */
int mw_archi_check_seams(const mw_archi *a)
{
    int fails = 0;
    int f, e, k;

    for (f = 0; f < MW_ARCHI_FACES; ++f) {
        for (e = 0; e < 4; ++e) {
            const archi_adj *ad = &k_adj[f][e];
            for (k = 0; k <= AN; ++k) {
                fx u, v, nu, nv;
                fx h1, h2;
                mw_vec3 d1, d2;
                int gx, gz, gx2, gz2;

                if (e == 0)      { u = fx_from_int(k);      v = fx_from_int(AN); }
                else if (e == 1) { u = fx_from_int(AN);     v = fx_from_int(k); }
                else if (e == 2) { u = fx_from_int(k);      v = 0; }
                else             { u = 0;                   v = fx_from_int(k); }
                nu = (fx)(ad->m00 * u + ad->m01 * v + (fx)ad->k0 * FX(AN));
                nv = (fx)(ad->m10 * u + ad->m11 * v + (fx)ad->k1 * FX(AN));
                gx = u >> 16; gz = v >> 16;
                gx2 = nu >> 16; gz2 = nv >> 16;
                if ((nu & 0xFFFF) || (nv & 0xFFFF) ||
                    gx2 < 0 || gx2 > AN || gz2 < 0 || gz2 > AN) {
                    fails++;
                    continue;
                }
                h1 = archi_vheight(a, f, gx, gz);
                h2 = archi_vheight(a, ad->nb, gx2, gz2);
                d1 = archi_dir_grid(f, gx, gz);
                d2 = archi_dir_grid(ad->nb, gx2, gz2);
                if (fx_abs(h1 - h2) > FX(0.02))
                    fails++;
                if (fx_abs(d1.x - d2.x) > FX(0.01) ||
                    fx_abs(d1.y - d2.y) > FX(0.01) ||
                    fx_abs(d1.z - d2.z) > FX(0.01))
                    fails++;
            }
        }
    }
    return fails;
}
