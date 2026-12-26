/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_town.h - Poblado determinista para el mundo streaming.
 *
 * Un poblado es un conjunto de edificios colocados en anillo alrededor de una
 * plaza. Las posiciones se guardan en coordenadas globales (mw_worldpos) para
 * que sobrevivan al rebase del origen. La capa de juego decide cómo dibujar
 * cada edificio (modelo MDL3) y qué pasa al usar su puerta.
 */
#ifndef MW_TOWN_H
#define MW_TOWN_H

#include "mw_fixed.h"
#include "mw_stream.h"

#define MW_TOWN_BUILDINGS 7
#define MW_TOWN_NPCS      6

typedef struct {
    mw_worldpos pos;     /* centro del edificio, global */
    mw_worldpos door;    /* punto de entrada, global   */
    s32 yaw;             /* orientacion hacia la plaza */
    fx  scale;           /* escala del modelo          */
    u8  kind;            /* 0 casa, 1 posada, 2 torre  */
    u8  valid;
    u8  visited;
} mw_town_building;

/* Rutina diaria: cuatro puntos (casa, mercado, plaza, paseo). El NPC
 * elige uno segun la hora del mundo y se mueve alrededor de el. */
typedef struct {
    mw_worldpos spot[4];
    u16 phase;           /* desfase de paseo            */
    u8  kind;            /* 0 aldeano, 1 mercader, 2 guardia, 3 anciano */
    u8  valid;
} mw_town_npc;

typedef struct {
    mw_worldpos center;
    mw_town_building b[MW_TOWN_BUILDINGS];
    mw_town_npc npc[MW_TOWN_NPCS];
    int count;
    int npc_count;
    int ready;
} mw_town;

/* Genera el poblado alrededor de un centro global. */
void mw_town_generate(mw_town *t, mw_worldpos center, u32 seed);

/* Devuelve el indice de la puerta a menos de 'radius' de p, o -1. */
int mw_town_door_near(const mw_town *t, mw_worldpos p, fx radius);

/* Distancia Manhattan global en 16.16. */
s64 mw_town_distance(mw_worldpos a, mw_worldpos b);

/* Hora del mundo (0..23) derivada del reloj del motor. */
int mw_town_hour(u32 tick);

/* Posicion actual de un NPC segun su rutina y el reloj. */
void mw_town_npc_pos(const mw_town_npc *n, u32 tick, mw_worldpos *out);

/* Indice del NPC mas cercano dentro de 'radius' (16.16), o -1. */
int mw_town_npc_near(const mw_town *t, mw_worldpos p, u32 tick, fx radius);

#endif /* MW_TOWN_H */
