/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_town.c - Generación determinista de un poblado en anillo.
 */
#include "mw_town.h"

#include <string.h>

s64 mw_town_distance(mw_worldpos a, mw_worldpos b)
{
    s64 dx = a.x - b.x;
    s64 dz = a.z - b.z;

    if (dx < 0) dx = -dx;
    if (dz < 0) dz = -dz;
    return dx + dz;
}

void mw_town_generate(mw_town *t, mw_worldpos center, u32 seed)
{
    fx radius;
    s32 base_angle;
    int i;

    memset(t, 0, sizeof(*t));
    t->center = center;
    t->count = MW_TOWN_BUILDINGS;
    t->npc_count = MW_TOWN_NPCS;
    t->ready = 1;

    radius = FX(20) + (fx)((seed & 3) * (1 << 15));  /* 20..21.5 u */
    base_angle = (s32)(seed & (MW_TURN - 1));

    for (i = 0; i < MW_TOWN_BUILDINGS; ++i) {
        mw_town_building *b = &t->b[i];
        s32 angle = fx_angle_norm(base_angle + i * (MW_TURN / MW_TOWN_BUILDINGS));
        fx sx = fx_sin(angle);
        fx cz = fx_cos(angle);
        fx door_dx = -fx_mul(sx, FX(4.4));
        fx door_dz = -fx_mul(cz, FX(4.4));

        b->pos = center;
        b->pos.x += fx_mul(sx, radius);
        b->pos.z += fx_mul(cz, radius);
        b->door = b->pos;
        b->door.x += door_dx;
        b->door.z += door_dz;
        b->yaw = fx_angle_norm(angle + MW_HALF_TURN);
        b->kind = (u8)(i == 0 ? 1 : 0);
        b->scale = (fx)(i == 0 ? FX(1.0) : FX(0.8));
        b->valid = 1;
        b->visited = 0;
    }

    /* Vecinos con rutina diaria. El anciano (indice 0) permanece en la
     * plaza y es quien ofrece la mision; mercader y guardia tienen spots
     * propios; el resto son aldeanos. */
    for (i = 0; i < MW_TOWN_NPCS; ++i) {
        mw_town_npc *n = &t->npc[i];
        int bi = i % MW_TOWN_BUILDINGS;
        const mw_town_building *b = &t->b[bi];
        s32 angle;
        fx sx, cz;

        n->valid = 1;
        n->phase = (u16)((((seed >> 8) + (u32)i * 1237u) &
                          (MW_TURN - 1)));
        if (i == 0)
            n->kind = 3;
        else if (i == 1)
            n->kind = 1;
        else if (i == 2)
            n->kind = 2;
        else
            n->kind = (u8)(i & 1);

        angle = fx_angle_norm(base_angle +
                              bi * (MW_TURN / MW_TOWN_BUILDINGS));
        sx = fx_sin(angle);
        cz = fx_cos(angle);

        if (i == 0) {
            /* Anciano: siempre cerca de la plaza. */
            n->spot[0] = center;
            n->spot[0].x += fx_mul(sx, FX(2.4));
            n->spot[0].z += fx_mul(cz, FX(2.4));
            n->spot[1] = center;
            n->spot[1].x += fx_mul(sx, FX(3.6));
            n->spot[1].z += fx_mul(cz, FX(3.6));
            n->spot[2] = center;
            n->spot[2].x -= fx_mul(sx, FX(2.8));
            n->spot[2].z -= fx_mul(cz, FX(2.8));
            n->spot[3] = center;
            n->spot[3].x += fx_mul(cz, FX(3.2));
            n->spot[3].z -= fx_mul(sx, FX(3.2));
        } else {
            n->spot[0] = b->door;                 /* casa   */
            n->spot[1] = center;                  /* mercado */
            n->spot[1].x += fx_mul(sx, FX(8.5));
            n->spot[1].z += fx_mul(cz, FX(8.5));
            n->spot[2] = center;                  /* plaza   */
            n->spot[2].x += fx_mul(cz, FX(4.0));
            n->spot[2].z -= fx_mul(sx, FX(4.0));
            n->spot[3] = center;                  /* paseo   */
            n->spot[3].x -= fx_mul(sx, FX(11));
            n->spot[3].z -= fx_mul(cz, FX(11));
        }
    }
}

int mw_town_hour(u32 tick)
{
    /* Un dia de juego dura 12 minutos reales; empieza a las 09:00. */
    return (int)((9u + tick / 30000u) % 24u);
}

void mw_town_npc_pos(const mw_town_npc *n, u32 tick, mw_worldpos *out)
{
    int hour, slot;
    s32 a;

    if (!n || !out || !n->valid)
        return;

    hour = mw_town_hour(tick);
    if (n->kind == 3) {
        slot = (hour >= 6 && hour < 22) ? 2 : 0;
    } else if (hour >= 7 && hour < 12) {
        slot = 1;                 /* mercado */
    } else if (hour >= 12 && hour < 15) {
        slot = 2;                 /* plaza   */
    } else if (hour >= 15 && hour < 21) {
        slot = 3;                 /* paseo   */
    } else {
        slot = 0;                 /* casa    */
    }

    *out = n->spot[slot & 3];
    a = (s32)(tick / 90u + n->phase);
    out->x += (s64)fx_mul(fx_sin(a), FX(1.1));
    out->z += (s64)fx_mul(fx_cos(a), FX(1.1));
}

int mw_town_npc_near(const mw_town *t, mw_worldpos p, u32 tick, fx radius)
{
    int i;
    s64 best = (s64)0x7FFFFFFFFFFFFFFFll;
    int found = -1;

    if (!t || !t->ready)
        return -1;

    for (i = 0; i < t->npc_count; ++i) {
        mw_worldpos np;
        s64 d;

        if (!t->npc[i].valid)
            continue;
        mw_town_npc_pos(&t->npc[i], tick, &np);
        d = mw_town_distance(p, np);
        if (d <= (s64)radius && d < best) {
            best = d;
            found = i;
        }
    }
    return found;
}

int mw_town_door_near(const mw_town *t, mw_worldpos p, fx radius)
{
    int i;

    if (!t || !t->ready)
        return -1;

    for (i = 0; i < t->count; ++i) {
        const mw_town_building *b = &t->b[i];
        if (!b->valid)
            continue;
        if (mw_town_distance(p, b->door) <= radius)
            return i;
    }
    return -1;
}
