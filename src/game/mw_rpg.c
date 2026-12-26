/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_rpg.c - Estado RPG mínimo, botín, niveles, diálogo y serialización.
 */
#include "mw_rpg.h"

#include <string.h>

static void rpg_put_u32(u8 *p, u32 v)
{
    p[0] = (u8)(v & 0xFF);
    p[1] = (u8)((v >> 8) & 0xFF);
    p[2] = (u8)((v >> 16) & 0xFF);
    p[3] = (u8)((v >> 24) & 0xFF);
}

static u32 rpg_get_u32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) |
           ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

void mw_rpg_init(mw_rpg *r)
{
    memset(r, 0, sizeof(*r));
    r->hp_max = 100;
    r->hp = 100;
    r->stamina_max = 100;
    r->stamina = 100;
    r->gold = 20;
    r->potions = 2;
    r->level = 1;
    r->weapon = 0;
    r->mana_max = 40;
    r->mana = 40;
    r->armor = 0;
    r->spell = 0;
}

int mw_rpg_add_xp(mw_rpg *r, int amount)
{
    int gained = 0;

    if (amount <= 0)
        return 0;
    r->xp += amount;
    while (r->xp >= r->level * 100) {
        r->xp -= r->level * 100;
        r->level++;
        r->hp_max += 10;
        r->stamina_max += 5;
        r->mana_max += 5;
        r->hp = r->hp_max;
        r->stamina = r->stamina_max;
        r->mana = r->mana_max;
        if (r->level >= 2 && r->spell == 0)
            r->spell = 1;                 /* aprende CURAR */
        if (r->level % 3 == 0 && r->armor < 3)
            r->armor++;                   /* mejora la armadura */
        gained++;
    }
    return gained;
}

void mw_rpg_loot(mw_rpg *r, int item_type, u32 rnd)
{
    switch (item_type) {
    case 0:   /* oro */
        r->gold += 5 + (s32)(rnd % 21);
        break;
    case 1:   /* poción */
        if (r->potions < 99)
            r->potions++;
        else
            r->gold += 10;
        break;
    case 2:   /* arma */
        if (r->weapon < 2) {
            r->weapon++;
        } else {
            r->gold += 15;
            mw_rpg_add_xp(r, 5);
        }
        break;
    default:  /* reliquia */
        r->relics++;
        r->gold += 10;
        mw_rpg_add_xp(r, 10);
        break;
    }
}

int mw_rpg_use_potion(mw_rpg *r)
{
    if (r->potions == 0 || r->hp >= r->hp_max)
        return 0;
    r->potions--;
    r->hp += 35;
    if (r->hp > r->hp_max)
        r->hp = r->hp_max;
    mw_rpg_restore_mana(r, 15);
    return 1;
}

int mw_rpg_buy_potion(mw_rpg *r)
{
    if (r->gold < 10 || r->potions >= 99)
        return 0;
    r->gold -= 10;
    r->potions++;
    return 1;
}

int mw_rpg_damage(mw_rpg *r, int amount)
{
    if (amount <= 0)
        return r->hp <= 0;
    if (r->armor > 0) {
        amount -= (int)r->armor * 2;
        if (amount < 1)
            amount = 1;
    }
    r->hp -= amount;
    if (r->hp < 0)
        r->hp = 0;
    return r->hp <= 0;
}

void mw_rpg_heal(mw_rpg *r, int amount)
{
    if (amount <= 0)
        return;
    r->hp += amount;
    if (r->hp > r->hp_max)
        r->hp = r->hp_max;
}

int mw_rpg_attack_damage(const mw_rpg *r)
{
    return 4 + (int)r->weapon * 4 + (int)(r->level / 2);
}

void mw_rpg_respawn(mw_rpg *r)
{
    r->hp = r->hp_max / 2;
    if (r->hp < 1)
        r->hp = 1;
    r->stamina = r->stamina_max;
    r->mana = r->mana_max;
    r->gold /= 2;
}

void mw_rpg_restore_mana(mw_rpg *r, int amount)
{
    if (!r || amount <= 0)
        return;
    r->mana += amount;
    if (r->mana > r->mana_max)
        r->mana = r->mana_max;
}

int mw_rpg_cast_heal(mw_rpg *r)
{
    if (!r || r->spell < 1 || r->mana < 20 || r->hp >= r->hp_max)
        return 0;
    r->mana -= 20;
    mw_rpg_heal(r, 35);
    return 1;
}

const char *mw_rpg_armor_name(const mw_rpg *r)
{
    switch (r ? r->armor : 0) {
    case 1:  return "CUERO";
    case 2:  return "MALLA";
    case 3:  return "PLACAS";
    default: return "NADA";
    }
}

const char *mw_rpg_spell_name(const mw_rpg *r)
{
    return (r && r->spell > 0) ? "CURAR" : "NINGUNO";
}

const char *mw_rpg_weapon_name(const mw_rpg *r)
{
    switch (r->weapon) {
    case 1:  return "DAGA";
    case 2:  return "ESPADA";
    default: return "PUNOS";
    }
}

const char *mw_rpg_npc_name(int npc_type)
{
    switch (npc_type & 3) {
    case 1:  return "MERCADER";
    case 2:  return "GUARDIA";
    case 3:  return "ANCIANO";
    default: return "ALDEANO";
    }
}

const char *mw_rpg_line(int npc_type, u32 seed, int page)
{
    static const char *const lines[4][4] = {
        {
            "BUENOS DIAS, VIAJERO.",
            "EL MAR ESTA AL NORTE DE AQUI.",
            "HE VISTO LUCES ENTRE LAS COLINAS.",
            "CUIDADO CON LOS SALTEADORES."
        },
        {
            "TENGO POCIONES A DIEZ MONEDAS.",
            "LA PIEL DE LOBO SE PAGA BIEN.",
            "COMPRO RELIQUIAS DE RUINAS.",
            "EL ORO ABRE MUCHAS PUERTAS."
        },
        {
            "NO PROVOQUEIS PROBLEMAS.",
            "LAS RUTAS DEL ESTE SON PELIGROSAS.",
            "LAS BALIZAS MARCAN LUGARES SEGUROS.",
            "SI VES HUMO, NO ES BUENA SENAL."
        },
        {
            "LAS BALIZAS ANTIGUAS AUN BRILLAN.",
            "BAJO LAS MONTAÑAS HAY RUINAS.",
            "LOS CHUNKS GUARDAN MEMORIA.",
            "VIAJA LEJOS Y VOLVERAS CAMBIADO."
        }
    };
    int t = npc_type & 3;
    int i = (int)((seed + (u32)page) & 3);

    return lines[t][i];
}

u32 mw_rpg_serialize(const mw_rpg *r, u8 *buf, u32 cap)
{
    if (!buf || cap < MW_RPG_SERIAL_SIZE)
        return 0;
    memset(buf, 0, MW_RPG_SERIAL_SIZE);
    rpg_put_u32(buf + 0, (u32)r->hp);
    rpg_put_u32(buf + 4, (u32)r->hp_max);
    rpg_put_u32(buf + 8, (u32)r->stamina);
    rpg_put_u32(buf + 12, (u32)r->stamina_max);
    rpg_put_u32(buf + 16, (u32)r->gold);
    rpg_put_u32(buf + 20, (u32)r->xp);
    rpg_put_u32(buf + 24, (u32)r->level);
    buf[28] = r->potions;
    buf[29] = r->weapon;
    buf[30] = r->keys;
    buf[31] = r->relics;
    rpg_put_u32(buf + 32, r->kills);
    rpg_put_u32(buf + 36, r->talks);
    return MW_RPG_SERIAL_SIZE;
}

int mw_rpg_deserialize(mw_rpg *r, const u8 *buf, u32 size)
{
    mw_rpg tmp;

    if (!buf || size != MW_RPG_SERIAL_SIZE)
        return 0;
    memset(&tmp, 0, sizeof(tmp));
    tmp.hp = (s32)rpg_get_u32(buf + 0);
    tmp.hp_max = (s32)rpg_get_u32(buf + 4);
    tmp.stamina = (s32)rpg_get_u32(buf + 8);
    tmp.stamina_max = (s32)rpg_get_u32(buf + 12);
    tmp.gold = (s32)rpg_get_u32(buf + 16);
    tmp.xp = (s32)rpg_get_u32(buf + 20);
    tmp.level = (s32)rpg_get_u32(buf + 24);
    tmp.potions = buf[28];
    tmp.weapon = buf[29];
    tmp.keys = buf[30];
    tmp.relics = buf[31];
    tmp.kills = rpg_get_u32(buf + 32);
    tmp.talks = rpg_get_u32(buf + 36);

    if (tmp.hp_max < 1 || tmp.hp_max > 100000 ||
        tmp.stamina_max < 0 || tmp.stamina_max > 100000 ||
        tmp.hp < 0 || tmp.hp > tmp.hp_max ||
        tmp.stamina < 0 || tmp.stamina > tmp.stamina_max ||
        tmp.gold < 0 || tmp.gold > 100000000 ||
        tmp.xp < 0 || tmp.level < 1 || tmp.level > 1000 ||
        tmp.weapon > 2 || tmp.potions > 99 || tmp.relics > 99)
        return 0;

    *r = tmp;
    return 1;
}

#define MW_RPG_EXT_MAGIC 0x3158524Du   /* "MRX1" little-endian */

u32 mw_rpg_serialize_ext(const mw_rpg *r, u8 *buf, u32 cap)
{
    if (!r || !buf || cap < MW_RPG_EXT_SIZE)
        return 0;
    memset(buf, 0, MW_RPG_EXT_SIZE);
    rpg_put_u32(buf + 0, MW_RPG_EXT_MAGIC);
    buf[4] = r->armor;
    buf[5] = r->spell;
    rpg_put_u32(buf + 8, (u32)r->mana);
    rpg_put_u32(buf + 12, (u32)r->mana_max);
    return MW_RPG_EXT_SIZE;
}

int mw_rpg_deserialize_ext(mw_rpg *r, const u8 *buf, u32 size)
{
    u8 armor, spell;
    s32 mana, mana_max;

    if (!r || !buf || size != MW_RPG_EXT_SIZE ||
        rpg_get_u32(buf) != MW_RPG_EXT_MAGIC)
        return 0;

    armor = buf[4];
    spell = buf[5];
    mana = (s32)rpg_get_u32(buf + 8);
    mana_max = (s32)rpg_get_u32(buf + 12);

    if (armor > 3 || spell > 1 || mana_max < 1 || mana_max > 100000 ||
        mana < 0 || mana > mana_max)
        return 0;

    r->armor = armor;
    r->spell = spell;
    r->mana = mana;
    r->mana_max = mana_max;
    return 1;
}
