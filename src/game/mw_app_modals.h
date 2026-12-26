/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_app_modals.h - Modales de interfaz de mw_app (pausa, dialogo,
 * inventario y diario de misiones).
 */
#ifndef MW_APP_MODALS_H
#define MW_APP_MODALS_H

#include "mw_types.h"
#include "mw_rpg.h"
#include "mw_quest.h"

void mw_app_modal_pause_draw(int mx, int my, int inside, int inside_dungeon,
                             const mw_rpg *rpg, int fps);

void mw_app_modal_dialog_draw(int mx, int my, int npc_type, u32 dialog_seed,
                              int dialog_page, int dialog_note,
                              const mw_rpg *rpg, const mw_quest *quest);

void mw_app_modal_inventory_draw(int mx, int my, const mw_rpg *rpg);

void mw_app_modal_quest_draw(int mx, int my, const mw_quest *quest,
                             int dungeon_built);

#endif /* MW_APP_MODALS_H */
