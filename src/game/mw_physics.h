/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_physics.h - Jugador con gravedad, salto y colision con el terreno.
 *
 * Todo en punto fijo. La altura exacta sobre rampas se obtiene por
 * interpolacion bilineal de las 4 esquinas de la celda.
 *
 * El controlador no depende de un mundo concreto: recibe un callback de
 * altura. Asi el mismo jugador funciona en la isla fija (mw_world), en el
 * mundo grande con streaming (mw_stream) o en cualquier otro proveedor.
 */
#ifndef MW_PHYSICS_H
#define MW_PHYSICS_H

#include "mw_fixed.h"
#include "mw_input.h"
#include "mw_terrain.h"

typedef struct {
    fx x, y, z;      /* posicion de los pies */
    fx vy;
    u8 on_ground;
    u8 airborne;
} mw_player;

/* Devuelve la altura del suelo en (x,z). ctx es opaco para la fisica. */
typedef fx (*mw_ground_fn)(void *ctx, fx x, fx z);

void mw_player_spawn(mw_player *p, const mw_world *w, fx x, fx z);
void mw_player_update(mw_player *p, const mw_input *in, s32 yaw,
                      fx dt, const mw_world *w);

/* Variante generica con callback (streaming, planetas, editores...). */
void mw_player_spawn_ground(mw_player *p, mw_ground_fn ground, void *ctx,
                            fx x, fx z);
void mw_player_update_ground(mw_player *p, const mw_input *in, s32 yaw,
                             fx dt, mw_ground_fn ground, void *ctx);

#endif /* MW_PHYSICS_H */
