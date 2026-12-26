/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_portal.h - Mundos interiores por Sectores + Portales.
 *
 * Cada sector es una caja (paredes, suelo y techo) con cero o mas portales
 * rectangulares en sus paredes. El renderizado es recursivo:
 *
 *   1. Se dibuja el sector actual recortado a la region visible.
 *   2. Cada portal se proyecta a pantalla y se intersecta con esa region.
 *   3. Se entra al sector vecino dibujando SOLO dentro del portal.
 *
 * Esto da occlusion culling real sin Z-buffer en consolas sin profundidad
 * (PS1) y es la base para interiores de naves/estaciones.
 */
#ifndef MW_PORTAL_H
#define MW_PORTAL_H

#include "mw_render.h"
#include "mw_config.h"

/* Paredes: 0=-X, 1=+X, 2=-Z, 3=+Z */
enum {
    MW_WALL_NX = 0,
    MW_WALL_PX,
    MW_WALL_NZ,
    MW_WALL_PZ
};

typedef struct {
    fx minx, miny, minz;
    fx maxx, maxy, maxz;
    u8 tex_floor;
    u8 tex_ceil;
    u8 tex_wall[4];
    s8 portal[4];        /* indice de portal o -1 */
} mw_sector;

typedef struct {
    u8 a, b;             /* sectores conectados   */
    u8 wall_a, wall_b;   /* pared de cada sector  */
    fx u0, u1;           /* apertura (eje horizontal de la pared) */
    fx v0, v1;           /* apertura (eje vertical)               */
} mw_portal;

typedef struct {
    mw_sector sectors[MW_MAX_SECTORS];
    int sector_count;
    mw_portal portals[MW_MAX_PORTALS];
    int portal_count;
} mw_portal_world;

void mw_portal_world_init(mw_portal_world *pw);

/* Nivel de demostracion: 3 habitaciones conectadas por 2 portales. */
void mw_portal_world_build_demo(mw_portal_world *pw);

/* Dibuja el mundo desde la camara (debe llamarse tras mw_render_begin). */
void mw_portal_world_render(const mw_portal_world *pw, const mw_camera *cam);

/* Sector que contiene un punto, o -1. */
int mw_portal_find_sector(const mw_portal_world *pw, fx x, fx y, fx z);

#endif /* MW_PORTAL_H */
