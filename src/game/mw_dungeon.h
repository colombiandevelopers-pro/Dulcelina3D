/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_dungeon.h - Mazmorra modular determinista por sectores y portales.
 *
 * Layout: rejilla de 3x3 salas de 12x12, conectadas por pasillos estrechos.
 * Cada sala y cada pasillo es un sector; las puertas son portales entre sus
 * paredes. El jugador colisiona contra rectangulos transitables (salas y
 * pasillos), lo que deja pasar por las aberturas.
 */
#ifndef MW_DUNGEON_H
#define MW_DUNGEON_H

#include "mw_portal.h"
#include "mw_nav.h"

#define MW_DUNGEON_GRID 3
#define MW_DUNGEON_SPACING FX(16)
#define MW_DUNGEON_ROOM_SIZE FX(12)
#define MW_DUNGEON_ROOM_MARGIN FX(2)
#define MW_DUNGEON_HEIGHT FX(4.5)
#define MW_DUNGEON_CORRIDOR_HALF FX(1.5)
#define MW_DUNGEON_CHESTS 8
#define MW_DUNGEON_ENEMIES 12
#define MW_DUNGEON_TRAPS 8
#define MW_DUNGEON_DOORS 2
#define MW_DUNGEON_KEYS 2
#define MW_DUNGEON_RECTS 32
#define MW_DUNGEON_SERIAL_SIZE 48

typedef struct {
    fx x0, z0, x1, z1;
} mw_dungeon_rect;

typedef struct {
    fx x, z;
    u16 phase;
    u8 type;
    u8 alive;
    s16 wp_x, wp_z;   /* siguiente celda de navegacion (-1 = ninguna) */
} mw_dungeon_enemy;

typedef struct {
    fx x, z;
    fx half;        /* media anchura del pasillo cubierto */
    fx anim;        /* 0 cerrada .. FX_ONE abierta (visual) */
    u8 axis;        /* 0: bloquea en X, 1: bloquea en Z */
    u8 locked;
    u8 open;
} mw_dungeon_door;

typedef struct {
    fx x, z;
    fx radius;
    u8 armed;
    u8 damage;
} mw_dungeon_trap;

typedef struct {
    fx x, z;
    u8 taken;
} mw_dungeon_key;

/* Jefe de la camara del tesoro. Tiene vida propia y varias fases. */
typedef struct {
    fx x, z;
    s32 hp, hp_max;
    u16 phase;
    u8 alive;
} mw_dungeon_boss;

typedef struct {
    mw_portal_world pw;
    mw_dungeon_rect rects[MW_DUNGEON_RECTS];
    int rect_count;
    int room_count;
    fx start_x, start_z;
    fx exit_x, exit_z;
    fx chest_x[MW_DUNGEON_CHESTS];
    fx chest_z[MW_DUNGEON_CHESTS];
    u8 chest_looted[MW_DUNGEON_CHESTS];
    int chest_count;
    mw_dungeon_enemy enemies[MW_DUNGEON_ENEMIES];
    int enemy_count;
    mw_dungeon_door doors[MW_DUNGEON_DOORS];
    int door_count;
    mw_dungeon_trap traps[MW_DUNGEON_TRAPS];
    int trap_count;
    mw_dungeon_key keys[MW_DUNGEON_KEYS];
    int key_count;
    mw_dungeon_boss boss;
    fx stair_x, stair_z;
    int treasure_room;
    u8 has_stair;
    u8 built;

    /* Navegacion de enemigos (no se serializa). */
    mw_nav_grid nav;
    u16 nav_frame;
    s16 nav_cx, nav_cz;
    u8 nav_ready;
} mw_dungeon;

void mw_dungeon_build(mw_dungeon *d, u32 seed);
void mw_dungeon_render(const mw_dungeon *d, const mw_camera *cam, u32 tick);

int mw_dungeon_walkable(const mw_dungeon *d, fx x, fx z);
int mw_dungeon_near_exit(const mw_dungeon *d, fx x, fx z);
int mw_dungeon_near_stair(const mw_dungeon *d, fx x, fx z);
int mw_dungeon_chest_near(const mw_dungeon *d, fx x, fx z);
void mw_dungeon_loot_chest(mw_dungeon *d, int index);

/* Persecucion: mueve los enemigos vivos hacia el jugador con A*. */
void mw_dungeon_update_enemies(mw_dungeon *d, fx px, fx pz, fx dt);

int mw_dungeon_threat(const mw_dungeon *d, fx x, fx z);
int mw_dungeon_attack(mw_dungeon *d, fx x, fx z);

/* Jefe de la mazmorra. */
int mw_dungeon_boss_near(const mw_dungeon *d, fx x, fx z);
int mw_dungeon_boss_hit(mw_dungeon *d, int damage);
int mw_dungeon_boss_alive(const mw_dungeon *d);

/* Puertas con llave, llaves y trampas. */
void mw_dungeon_update_doors(mw_dungeon *d, fx dt);
int mw_dungeon_door_near(const mw_dungeon *d, fx x, fx z);
int mw_dungeon_unlock_door(mw_dungeon *d, int index);
int mw_dungeon_key_near(const mw_dungeon *d, fx x, fx z);
int mw_dungeon_take_key(mw_dungeon *d, int index);
int mw_dungeon_trap_check(mw_dungeon *d, fx x, fx z);

/* Persistencia compacta de cofres/enemigos/puertas/llaves/trampas. */
u32 mw_dungeon_serialize(const mw_dungeon *d, u8 *buf, u32 cap);
int mw_dungeon_deserialize(mw_dungeon *d, const u8 *buf, u32 size);

#endif /* MW_DUNGEON_H */
