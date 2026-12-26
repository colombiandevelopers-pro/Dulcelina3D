/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_nav.h - Rejilla de navegacion y A* determinista (F4).
 *
 * Pensada para NPCs y enemigos: rejilla fija, sin malloc y con desempate
 * estable (menor indice de nodo) para que el mismo mapa y los mismos
 * obstaculos den siempre el mismo camino.
 */
#ifndef MW_NAV_H_INCLUDED
#define MW_NAV_H_INCLUDED

#include "mw_types.h"

#define MW_NAV_W         32
#define MW_NAV_H         32
#define MW_NAV_MAX_PATH  128

typedef struct {
    u8  blocked[MW_NAV_W * MW_NAV_H];
    s32 cost[MW_NAV_W * MW_NAV_H];
    s16 parent[MW_NAV_W * MW_NAV_H];
    u16 seen[MW_NAV_W * MW_NAV_H];
    u16 closed[MW_NAV_W * MW_NAV_H];
    u16 open_stamp[MW_NAV_W * MW_NAV_H];
    u16 tick;
} mw_nav_grid;

void mw_nav_init(mw_nav_grid *g);
void mw_nav_set_blocked(mw_nav_grid *g, int x, int z, int blocked);
int  mw_nav_blocked(const mw_nav_grid *g, int x, int z);

/* A* de 4 vecinos. Escribe el camino (incluidos inicio y destino) en
 * out_x/out_z y devuelve el numero de nodos, o 0 si no hay camino.
 * max_nodes limita el destino. */
int mw_nav_find_path(mw_nav_grid *g, int sx, int sz, int tx, int tz,
                     u8 *out_x, u8 *out_z, int max_nodes);

#endif /* MW_NAV_H_INCLUDED */
