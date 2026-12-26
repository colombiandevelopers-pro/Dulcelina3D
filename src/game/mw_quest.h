/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_quest.h - Misiones simples y diario de aventura.
 *
 * La primera mision encadena el bucle basico del vertical slice:
 *
 *   hablar con el anciano -> aceptar -> entrar en la mazmorra ->
 *   derrotar al jefe -> volver al anciano -> recompensa
 *
 * El estado es un bloque pequeno y determinista que viaja en el guardado.
 * No depende del render: mw_app decide cuando ofrecer, completar y dibujar.
 */
#ifndef MW_QUEST_H
#define MW_QUEST_H

#include "mw_types.h"

#define MW_QUEST_SERIAL_SIZE 16

enum {
    MW_QUEST_NONE = 0,
    MW_QUEST_ACTIVE,
    MW_QUEST_READY,
    MW_QUEST_DONE
};

typedef struct {
    u8  status;
    u8  kind;       /* 0 = derrotar al jefe de la mazmorra */
    u16 progress;   /* objetivos cumplidos */
    u32 seed;       /* semilla de textos/recompensa */
} mw_quest;

void mw_quest_init(mw_quest *q);
int  mw_quest_accept(mw_quest *q, u32 seed);
void mw_quest_boss_defeated(mw_quest *q);
int  mw_quest_turn_in(mw_quest *q);
int  mw_quest_active(const mw_quest *q);
int  mw_quest_ready(const mw_quest *q);
int  mw_quest_done(const mw_quest *q);

s32  mw_quest_gold_reward(const mw_quest *q);
s32  mw_quest_xp_reward(const mw_quest *q);

const char *mw_quest_title(const mw_quest *q);
const char *mw_quest_objective(const mw_quest *q);
const char *mw_quest_status_text(const mw_quest *q);

/* Serializacion portable (16 bytes, little-endian campo a campo). */
u32 mw_quest_serialize(const mw_quest *q, u8 *buf, u32 cap);
int mw_quest_deserialize(mw_quest *q, const u8 *buf, u32 size);

#endif /* MW_QUEST_H */
