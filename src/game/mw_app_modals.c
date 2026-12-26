/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_app_modals.c - Dibujado de modales (pausa, dialogo, inventario, diario).
 */
#include "mw_app_modals.h"
#include "mw_app_ui.h"
#include "mw_render.h"
#include "mw_font.h"
#include "mw_palette.h"
#include "mw_config.h"

#include <stdio.h>

static void modal_box(int x, int y, int w, int h, u8 fill)
{
    mw_fb_rect(x, y, w, h, fill);
    mw_fb_rect(x, y, w, 1, MW_PAL_GRAY(12));
    mw_fb_rect(x, y + h - 1, w, 1, MW_PAL_GRAY(12));
    mw_fb_rect(x, y, 1, h, MW_PAL_GRAY(12));
    mw_fb_rect(x + w - 1, y, 1, h, MW_PAL_GRAY(12));
}

void mw_app_modal_pause_draw(int mx, int my, int inside, int inside_dungeon,
                             const mw_rpg *rpg, int fps)
{
    const int x = 66, y = 36, w = 188, h = 132;
    char buf[64];

    modal_box(x, y, w, h, MW_PAL_BLACK);

    snprintf(buf, sizeof(buf), "PAUSA  %s",
             inside ? "INTERIOR" : inside_dungeon ? "MAZMORRA"
                                                  : "MUNDO ABIERTO");
    mw_font_draw(x + 8, y + 8, buf, MW_PAL_RAMP(MW_HUE_SAND, 14));

    mw_app_ui_button(mx, my, x + 18, y + 28, 152, 16,
                     "CONTINUAR  [ESC]", MW_PAL_GRAY(13));
    mw_app_ui_button(mx, my, x + 18, y + 50, 152, 16,
                     "GUARDAR    [F5]", MW_PAL_GRAY(13));
    mw_app_ui_button(mx, my, x + 18, y + 72, 152, 16,
                     "CARGAR     [F9]", MW_PAL_GRAY(13));
    mw_app_ui_button(mx, my, x + 18, y + 94, 152, 16,
                     "SALIR", MW_PAL_GRAY(13));

    snprintf(buf, sizeof(buf), "ORO %d  HP %d/%d  FPS %d",
             (int)rpg->gold, (int)rpg->hp, (int)rpg->hp_max, fps);
    mw_font_draw(x + 8, y + 116, buf, MW_PAL_GRAY(10));
}

void mw_app_modal_dialog_draw(int mx, int my, int npc_type, u32 dialog_seed,
                              int dialog_page, int dialog_note,
                              const mw_rpg *rpg, const mw_quest *quest)
{
    const int x = 6, y = 100, w = MW_SCREEN_W - 12, h = 82;
    char buf[96];
    const char *line;
    const char *note = "";
    const char *opt1 = "[1] RUMOR";

    modal_box(x, y, w, h, 0);

    snprintf(buf, sizeof(buf), "%s   ORO %d   POCIONES %d",
             mw_rpg_npc_name(npc_type), (int)rpg->gold, (int)rpg->potions);
    mw_font_draw(x + 6, y + 6, buf, MW_PAL_RAMP(MW_HUE_SAND, 14));

    line = mw_rpg_line(npc_type, dialog_seed, dialog_page);
    mw_font_draw(x + 6, y + 20, line, MW_PAL_WHITE);

    if (npc_type == 3) {
        if (mw_quest_active(quest)) {
            opt1 = "[1] MISION";
            note = "MATA AL JEFE DE LA MAZMORRA";
        } else if (mw_quest_ready(quest)) {
            opt1 = "[1] COBRAR";
            note = "RECOMPENSA DISPONIBLE";
        } else if (!mw_quest_done(quest)) {
            opt1 = "[1] MISION";
            note = "HAY UNA MAZMORRA AL ESTE";
        } else {
            note = "EL PUEBLO VUELVE A ESTAR TRANQUILO";
        }
    }

    if (dialog_note == 1)
        note = "NO TIENES ORO SUFICIENTE";
    else if (dialog_note == 2)
        note = "POCION COMPRADA POR 10 ORO";
    else if (dialog_note == 3)
        note = "MISION ACEPTADA: DERROTA AL JEFE";
    else if (dialog_note == 5)
        note = "BUSCA LA PUERTA DE LA MAZMORRA";
    else if (dialog_note == 6)
        note = "MISION COMPLETADA. GRACIAS, VIAJERO";
    if (note[0])
        mw_font_draw(x + 6, y + 32, note, MW_PAL_RAMP(MW_HUE_ORANGE, 14));

    mw_app_ui_button(mx, my, x + 6, y + 46, 58, 14, opt1, MW_PAL_GRAY(13));
    mw_app_ui_button(mx, my, x + 70, y + 46, 114, 14,
                     "[2] COMPRAR POCION", MW_PAL_GRAY(13));
    mw_app_ui_button(mx, my, x + 190, y + 46, 58, 14,
                     "[3] ADIOS", MW_PAL_GRAY(13));
    mw_font_draw(x + 6, y + 64, "1/2/3 O CLIC PARA ELEGIR", MW_PAL_GRAY(9));
}

void mw_app_modal_inventory_draw(int mx, int my, const mw_rpg *rpg)
{
    const int x = 44, y = 46, w = 232, h = 130;
    char buf[96];

    modal_box(x, y, w, h, 0);

    mw_font_draw(x + 8, y + 7, "INVENTARIO / ESTADO",
                 MW_PAL_RAMP(MW_HUE_SAND, 14));
    snprintf(buf, sizeof(buf), "VIDA      %d / %d",
             (int)rpg->hp, (int)rpg->hp_max);
    mw_font_draw(x + 8, y + 22, buf, MW_PAL_WHITE);
    snprintf(buf, sizeof(buf), "AGUANTE   %d / %d",
             (int)rpg->stamina, (int)rpg->stamina_max);
    mw_font_draw(x + 8, y + 32, buf, MW_PAL_WHITE);
    snprintf(buf, sizeof(buf), "NIVEL     %d   XP %d",
             (int)rpg->level, (int)rpg->xp);
    mw_font_draw(x + 8, y + 42, buf, MW_PAL_WHITE);
    snprintf(buf, sizeof(buf), "ORO       %d", (int)rpg->gold);
    mw_font_draw(x + 8, y + 52, buf, MW_PAL_RAMP(MW_HUE_SAND, 13));
    snprintf(buf, sizeof(buf), "POCIONES  %d   LLAVES %d   RELIQUIAS %d",
             (int)rpg->potions, (int)rpg->keys, (int)rpg->relics);
    mw_font_draw(x + 8, y + 62, buf, MW_PAL_WHITE);
    snprintf(buf, sizeof(buf), "ARMA      %s   MANA %d/%d",
             mw_rpg_weapon_name(rpg), (int)rpg->mana, (int)rpg->mana_max);
    mw_font_draw(x + 8, y + 72, buf, MW_PAL_WHITE);
    snprintf(buf, sizeof(buf), "ARMADURA  %s   HECHIZO %s",
             mw_rpg_armor_name(rpg), mw_rpg_spell_name(rpg));
    mw_font_draw(x + 8, y + 82, buf, MW_PAL_WHITE);

    mw_app_ui_button(mx, my, x + 8, y + 96, 68, 16, "U POCION",
                     MW_PAL_RAMP(MW_HUE_TEAL, 13));
    mw_app_ui_button(mx, my, x + 80, y + 96, 68, 16, "1 CURAR",
                     MW_PAL_RAMP(MW_HUE_TEAL, 13));
    mw_app_ui_button(mx, my, x + 152, y + 96, 64, 16, "I CERRAR",
                     MW_PAL_RAMP(MW_HUE_TEAL, 13));
    mw_font_draw(x + 8, y + 116, "CLIC EN LOS BOTONES O TECLAS", MW_PAL_GRAY(9));
}

void mw_app_modal_quest_draw(int mx, int my, const mw_quest *quest,
                             int dungeon_built)
{
    const int x = 30, y = 38, w = 260, h = 124;
    char buf[96];

    modal_box(x, y, w, h, 0);

    mw_font_draw(x + 8, y + 7, "DIARIO DE MISIONES",
                 MW_PAL_RAMP(MW_HUE_SAND, 14));
    snprintf(buf, sizeof(buf), "%s", mw_quest_title(quest));
    mw_font_draw(x + 8, y + 24, buf, MW_PAL_WHITE);
    snprintf(buf, sizeof(buf), "ESTADO  %s", mw_quest_status_text(quest));
    mw_font_draw(x + 8, y + 38, buf,
                 mw_quest_active(quest) ?
                     MW_PAL_RAMP(MW_HUE_ORANGE, 14) : MW_PAL_GRAY(13));
    mw_font_draw(x + 8, y + 54, mw_quest_objective(quest),
                 MW_PAL_GRAY(13));

    if (mw_quest_ready(quest) || mw_quest_active(quest)) {
        snprintf(buf, sizeof(buf), "RECOMPENSA  %d ORO  %d XP",
                 (int)mw_quest_gold_reward(quest),
                 (int)mw_quest_xp_reward(quest));
        mw_font_draw(x + 8, y + 72, buf, MW_PAL_RAMP(MW_HUE_SAND, 13));
    }

    if (quest->status != MW_QUEST_NONE) {
        snprintf(buf, sizeof(buf), "JEFE %s   MAZMORRA %s",
                 mw_quest_ready(quest) || mw_quest_done(quest) ?
                     "DERROTADO" : "VIVO",
                 dungeon_built ? "MARCADA" : "SIN EXPLORAR");
        mw_font_draw(x + 8, y + 88, buf, MW_PAL_GRAY(11));
    } else {
        mw_font_draw(x + 8, y + 88, "HABLA CON EL ANCIANO DE LA PLAZA",
                     MW_PAL_GRAY(11));
    }

    mw_app_ui_button(mx, my, x + 8, y + 104, 68, 14, "J CERRAR",
                     MW_PAL_RAMP(MW_HUE_TEAL, 13));
    mw_font_draw(x + 84, y + 108, "CLIC TAMBIEN CIERRA", MW_PAL_GRAY(9));
}
