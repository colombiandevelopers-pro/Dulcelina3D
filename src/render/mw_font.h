/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_font.h - Fuente de mapa de bits 5x7 incluida en el motor (sin assets).
 */
#ifndef MW_FONT_H
#define MW_FONT_H

#include "mw_types.h"

#define MW_FONT_W 6
#define MW_FONT_CH 8

void mw_font_draw_char(int x, int y, char c, u8 color);
void mw_font_draw(int x, int y, const char *text, u8 color);
void mw_font_drawf(int x, int y, u8 color, const char *fmt, ...);
int  mw_font_width(const char *text);

#endif /* MW_FONT_H */
