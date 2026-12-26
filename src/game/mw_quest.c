/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_quest.c - Estado y textos de la mision del jefe de la mazmorra.
 */
#include "mw_quest.h"

#include <string.h>

static void quest_put_u32(u8 *p, u32 v)
{
    p[0] = (u8)(v & 0xFF);
    p[1] = (u8)((v >> 8) & 0xFF);
    p[2] = (u8)((v >> 16) & 0xFF);
    p[3] = (u8)((v >> 24) & 0xFF);
}

static u32 quest_get_u32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) |
           ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

void mw_quest_init(mw_quest *q)
{
    memset(q, 0, sizeof(*q));
    q->status = MW_QUEST_NONE;
    q->kind = 0;
}

int mw_quest_accept(mw_quest *q, u32 seed)
{
    if (!q || q->status != MW_QUEST_NONE)
        return 0;
    q->status = MW_QUEST_ACTIVE;
    q->kind = 0;
    q->progress = 0;
    q->seed = seed;
    return 1;
}

void mw_quest_boss_defeated(mw_quest *q)
{
    if (!q || q->status != MW_QUEST_ACTIVE || q->kind != 0)
        return;
    q->progress = 1;
    q->status = MW_QUEST_READY;
}

int mw_quest_turn_in(mw_quest *q)
{
    if (!q || q->status != MW_QUEST_READY)
        return 0;
    q->status = MW_QUEST_DONE;
    return 1;
}

int mw_quest_active(const mw_quest *q)
{
    return q && q->status == MW_QUEST_ACTIVE;
}

int mw_quest_ready(const mw_quest *q)
{
    return q && q->status == MW_QUEST_READY;
}

int mw_quest_done(const mw_quest *q)
{
    return q && q->status == MW_QUEST_DONE;
}

s32 mw_quest_gold_reward(const mw_quest *q)
{
    if (!q)
        return 0;
    return 40 + (s32)(q->seed % 21u);
}

s32 mw_quest_xp_reward(const mw_quest *q)
{
    if (!q)
        return 0;
    return 50 + (s32)(q->seed % 31u);
}

const char *mw_quest_title(const mw_quest *q)
{
    (void)q;
    return "EL SENOR DE LA MAZMORRA";
}

const char *mw_quest_objective(const mw_quest *q)
{
    if (!q || q->status == MW_QUEST_NONE)
        return "HABLA CON EL ANCIANO DE LA PLAZA";
    if (q->status == MW_QUEST_ACTIVE)
        return "ENTRA EN LA MAZMORRA Y DERROTA AL JEFE";
    if (q->status == MW_QUEST_READY)
        return "VUELVE CON EL ANCIANO PARA COBRAR";
    return "MISION COMPLETADA";
}

const char *mw_quest_status_text(const mw_quest *q)
{
    if (!q || q->status == MW_QUEST_NONE)
        return "SIN MISION";
    if (q->status == MW_QUEST_ACTIVE)
        return "EN CURSO";
    if (q->status == MW_QUEST_READY)
        return "LISTA PARA COBRAR";
    return "COMPLETADA";
}

u32 mw_quest_serialize(const mw_quest *q, u8 *buf, u32 cap)
{
    if (!q || !buf || cap < MW_QUEST_SERIAL_SIZE ||
        q->status > MW_QUEST_DONE || q->kind > 0)
        return 0;
    memset(buf, 0, MW_QUEST_SERIAL_SIZE);
    buf[0] = 0x51;               /* 'Q' */
    buf[1] = 1;
    buf[2] = q->status;
    buf[3] = q->kind;
    buf[4] = (u8)(q->progress & 0xFF);
    buf[5] = (u8)((q->progress >> 8) & 0xFF);
    quest_put_u32(buf + 8, q->seed);
    return MW_QUEST_SERIAL_SIZE;
}

int mw_quest_deserialize(mw_quest *q, const u8 *buf, u32 size)
{
    mw_quest tmp;

    if (!q || !buf || size < MW_QUEST_SERIAL_SIZE ||
        buf[0] != 0x51 || buf[1] != 1)
        return 0;
    memset(&tmp, 0, sizeof(tmp));
    tmp.status = buf[2];
    tmp.kind = buf[3];
    tmp.progress = (u16)((u16)buf[4] | ((u16)buf[5] << 8));
    tmp.seed = quest_get_u32(buf + 8);
    if (tmp.status > MW_QUEST_DONE || tmp.kind > 0)
        return 0;
    if (tmp.status != MW_QUEST_NONE && tmp.seed == 0)
        tmp.seed = 1;
    *q = tmp;
    return 1;
}
