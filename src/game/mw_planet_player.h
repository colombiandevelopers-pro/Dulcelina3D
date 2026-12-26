/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_planet_player.h - Caminar sobre un mini planeta esferico.
 *
 * El jugador se mueve en el plano tangente local, la gravedad apunta al
 * centro del planeta y la altura se consulta al terreno procedural. La
 * direccion de avance se transporta en paralelo sobre la esfera, de modo
 * que caminar recto da la vuelta completa y regresa al inicio.
 */
#ifndef MW_PLANET_PLAYER_H
#define MW_PLANET_PLAYER_H

#include "mw_planet.h"
#include "mw_input.h"

typedef struct {
    mw_vec3 pos;      /* pies sobre la superficie */
    mw_vec3 up;       /* normal local (radial)     */
    mw_vec3 heading;  /* direccion tangente de avance */
    mw_vec3 home;     /* punto de inicio           */
    fx jump;          /* altura sobre el suelo      */
    fx vy;            /* velocidad radial           */
    fx traveled;      /* distancia recorrida        */
    u32 laps;
    u16 lap_flash;    /* frames restantes de aviso  */
    u8 on_ground;
} mw_planet_player;

void mw_planet_player_spawn(mw_planet_player *p, const mw_planet *planet);
void mw_planet_player_place(mw_planet_player *p, const mw_planet *planet,
                            mw_vec3 dir, mw_vec3 heading);
void mw_planet_player_update(mw_planet_player *p, const mw_planet *planet,
                             const mw_input *in, fx dt);

fx mw_planet_player_circumference(const mw_planet *planet);
fx mw_planet_player_home_distance(const mw_planet_player *p);

#endif /* MW_PLANET_PLAYER_H */
