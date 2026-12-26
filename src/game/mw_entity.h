/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_entity.h - Pool estatico de entidades (sin malloc).
 *
 * El pool es un arreglo fijo alineado a 4 bytes: en PS1/Saturn no se
 * fragmenta la memoria y el guardado/carga es un volcado directo.
 */
#ifndef MW_ENTITY_H
#define MW_ENTITY_H

#include "mw_render.h"
#include "mw_config.h"

enum {
    MW_ENT_NONE = 0,
    MW_ENT_BILLBOARD
};

typedef struct {
    fx x, y, z;      /* base inferior */
    fx w, h;         /* tamano mundo  */
    u8 type;         /* MW_ENT_*      */
    u8 tex;
    u8 shade;
    u8 active;
} mw_entity;

typedef struct {
    mw_entity items[MW_MAX_ENTITIES];
    int count;
} mw_entity_pool;

void mw_entity_pool_init(mw_entity_pool *pool);
int  mw_entity_spawn(mw_entity_pool *pool, u8 type, u8 tex,
                     fx x, fx y, fx z, fx w, fx h, u8 shade);
void mw_entity_render(const mw_entity_pool *pool, const mw_camera *cam,
                      fx max_dist);

#endif /* MW_ENTITY_H */
