/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_app_ui.h - Utilidades reutilizables de HUD e interfaz para mw_app.
 *
 * Extraido de mw_app.c para facilitar el mantenimiento y reducir el tamano
 * del archivo principal de aplicacion.
 */
#ifndef MW_APP_UI_H
#define MW_APP_UI_H

#include "mw_types.h"
#include "mw_input.h"

int  mw_app_ui_hit(const mw_input *in, int x, int y, int w, int h);
int  mw_app_ui_hover(int mx, int my, int x, int y, int w, int h);
int  mw_app_ui_clicked(const mw_input *in, int x, int y, int w, int h);
void mw_app_ui_button(int mx, int my, int x, int y, int w, int h,
                      const char *label, u8 color);
void mw_app_ui_hud_line(int y, const char *text);
void mw_app_ui_bars(s32 hp, s32 hp_max, s32 stamina, s32 stamina_max);

#endif /* MW_APP_UI_H */
