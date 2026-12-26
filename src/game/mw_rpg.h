/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_rpg.h - Estado RPG mínimo para la vertical slice de mundo abierto.
 *
 * Mantiene atributos, oro, pociones, arma, experiencia y contadores de kills /
 * conversaciones. No depende del render ni de mw_stream: la capa de juego
 * decide cuándo dar botín, cuándo dañar y cómo dibujar el estado.
 *
 * El guardado de este estado es un bloque de bytes little-endian que viaja
 * como "extra" dentro del guardado de mw_stream (v3).
 */
#ifndef MW_RPG_H
#define MW_RPG_H

#include "mw_types.h"

#define MW_RPG_SERIAL_SIZE 40
#define MW_RPG_EXT_SIZE    16   /* bloque adicional: mana, armadura, hechizo */

typedef struct {
    s32 hp, hp_max;
    s32 stamina, stamina_max;
    s32 gold;
    s32 xp;
    s32 level;
    u8  potions;
    u8  weapon;      /* 0 puños, 1 daga, 2 espada */
    u8  keys;
    u8  relics;
    u32 kills;
    u32 talks;

    /* Extension (viaja en un bloque aparte para no romper guardados viejos). */
    s32 mana, mana_max;
    u8  armor;       /* 0..3 */
    u8  spell;       /* 0 ninguno, 1 curar */
} mw_rpg;

void mw_rpg_init(mw_rpg *r);

/* Botín de un objeto del streaming. item_type: 0 oro, 1 poción, 2 arma, 3 reliquia.
 * rnd es una semilla determinista del objeto. */
void mw_rpg_loot(mw_rpg *r, int item_type, u32 rnd);

/* Devuelve 1 si se usó una poción (restaura vida y algo de maná). */
int mw_rpg_use_potion(mw_rpg *r);
/* Compra una poción por 10 de oro. */
int mw_rpg_buy_potion(mw_rpg *r);

/* Magia: el hechizo se aprende al subir de nivel. Gasta maná. */
int mw_rpg_cast_heal(mw_rpg *r);
void mw_rpg_restore_mana(mw_rpg *r, int amount);
const char *mw_rpg_armor_name(const mw_rpg *r);
const char *mw_rpg_spell_name(const mw_rpg *r);

/* Daño al jugador. Devuelve 1 si ha caído. */
int mw_rpg_damage(mw_rpg *r, int amount);
void mw_rpg_heal(mw_rpg *r, int amount);

/* Suma XP y devuelve los niveles ganados. */
int mw_rpg_add_xp(mw_rpg *r, int amount);

int  mw_rpg_attack_damage(const mw_rpg *r);

/* Reaparecer: mitad de vida, mitad de oro. */
void mw_rpg_respawn(mw_rpg *r);

const char *mw_rpg_weapon_name(const mw_rpg *r);
const char *mw_rpg_npc_name(int npc_type);
const char *mw_rpg_line(int npc_type, u32 seed, int page);

/* Serialización portable (40 bytes, little-endian campo a campo). */
u32  mw_rpg_serialize(const mw_rpg *r, u8 *buf, u32 cap);
int  mw_rpg_deserialize(mw_rpg *r, const u8 *buf, u32 size);

/* Bloque extendido (16 bytes, magic propio). Los guardados antiguos que no
 * lo traen siguen cargando con los valores por defecto. */
u32  mw_rpg_serialize_ext(const mw_rpg *r, u8 *buf, u32 cap);
int  mw_rpg_deserialize_ext(mw_rpg *r, const u8 *buf, u32 size);

#endif /* MW_RPG_H */
