/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_planet.h - Mini planeta esferico caminable (mundos con curvatura cerrada).
 *
 * CAMBIO CLAVE: no se guarda ninguna malla en memoria. La superficie se
 * genera en tiempo real con un **quadtree sobre las 6 caras del cubo-esfera**
 * y LOD por tamano proyectado. La niebla automatica se calcula a partir del
 * horizonte real del planeta, oculta el cambio de nivel y sirve como distancia
 * de corte para descartar parches lejanos.
 *
 * El planeta puede crecer de radio sin aumentar la RAM (solo sube el coste
 * de CPU de los parches visibles, acotado por presupuesto).
 */
#ifndef MW_PLANET_H
#define MW_PLANET_H

#include "mw_platform.h"
#include "mw_render.h"
#include "mw_math.h"

#define MW_PLANET_MAX_DEPTH     5
#define MW_PLANET_LEAF_RES      4
#define MW_PLANET_PATCH_MIN_PX  38
#define MW_PLANET_TRI_BUDGET    6000
#define MW_PLANET_UV_REPEAT     16
#define MW_PLANET_CRATERS       8
#if MW_PLATFORM_TINY_MEM
#  define MW_PLANET_PROPS         48
#  define MW_PLANET_CACHE_ENTRIES 16
#elif MW_PLATFORM_LOW_MEM
#  define MW_PLANET_PROPS         120
#  define MW_PLANET_CACHE_ENTRIES 128
#elif MW_PLATFORM_MID_MEM
#  define MW_PLANET_PROPS         200
#  define MW_PLANET_CACHE_ENTRIES 192
#else
#  define MW_PLANET_PROPS         200
#  define MW_PLANET_CACHE_ENTRIES 384
#endif

typedef struct {
    mw_vec3 center;
    fx radius;
    u32 seed;
    mw_vec3 spawn_dir;
    mw_vec3 marker_dir;
    fx spawn_height;
    u8 body_id;        /* identifica el cuerpo en la cache global */

    fx sea;            /* nivel del mar relativo al radio */
    mw_vec3 crater_dir[MW_PLANET_CRATERS];
    fx crater_r2[MW_PLANET_CRATERS];
    fx crater_inv_r2[MW_PLANET_CRATERS];
    fx crater_depth[MW_PLANET_CRATERS];
    fx crater_rim[MW_PLANET_CRATERS];
    fx crater_peak[MW_PLANET_CRATERS];

    mw_vec3 prop_dir[MW_PLANET_PROPS];
    fx prop_h[MW_PLANET_PROPS];   /* altura precalculada en mw_planet_init */
    u8 prop_count;
} mw_planet;

void mw_planet_init(mw_planet *p, fx radius, u32 seed);

/* Nivel del mar (relativo al radio) y test de agua. */
fx  mw_planet_sea(const mw_planet *p);
int mw_planet_is_water(const mw_planet *p, mw_vec3 dir);

/* Desplazamiento radial del terreno (unidades, 16.16). */
fx mw_planet_height(const mw_planet *p, mw_vec3 dir);

/* Radio/posicion de la superficie en una direccion unitaria. */
fx mw_planet_radius_at(const mw_planet *p, mw_vec3 dir);
mw_vec3 mw_planet_surface(const mw_planet *p, mw_vec3 dir);

void mw_planet_render(const mw_planet *p, const mw_camera *cam);

/* Estadisticas de la cache de parches (para tests y tuning). */
void mw_planet_cache_stats(u32 *hits, u32 *misses);

/* Triangulos de agua emitidos en el ultimo mw_planet_render(). */
u32 mw_planet_water_tris(void);

/* Limpia la cache compartida (cambio de planeta activo, reinit, etc.). */
void mw_planet_cache_clear(void);

#endif /* MW_PLANET_H */


