/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_palette.h - Paleta de 256 colores generada en runtime (estilo 8 bits).
 *
 * Distribucion:
 *   0        : negro / transparente (color-key de billboards)
 *   1..15    : rampa de grises (HUD y utilidades)
 *   16..31   : rampa de cielo (16 = horizonte/niebla, 31 = zenit)
 *   32..255  : 14 familias de color x 16 niveles de sombra
 *
 * Se genera con HSV entero: cero floats, cero assets externos.
 */
#ifndef MW_PALETTE_H
#define MW_PALETTE_H

#include "mw_types.h"

#define MW_PAL_HUES        14
#define MW_PAL_SHADES      16
#define MW_PAL_RAMP(h, s)  ((u8)(32 + (h) * MW_PAL_SHADES + (s)))
#define MW_PAL_GRAY(i)     ((u8)(1 + (i)))      /* i: 0..14 */
#define MW_PAL_SKY(i)      ((u8)(16 + (i)))     /* i: 0..15 */
#define MW_PAL_BLACK       0
#define MW_PAL_WHITE       MW_PAL_GRAY(14)

/* Familias de color (indice de hue). */
enum {
    MW_HUE_BROWN = 0,
    MW_HUE_GRASS = 1,
    MW_HUE_LEAF  = 2,
    MW_HUE_BLUE  = 3,
    MW_HUE_CYAN  = 4,
    MW_HUE_SAND  = 5,
    MW_HUE_ROCK  = 6,
    MW_HUE_GRAY  = 7,
    MW_HUE_RED   = 8,
    MW_HUE_ORANGE= 9,
    MW_HUE_PURPLE= 10,
    MW_HUE_MAGENTA=11,
    MW_HUE_TEAL  = 12,
    MW_HUE_PALE  = 13
};

/* Color de niebla = color del horizonte. */
#define MW_FOG_INDEX MW_PAL_SKY(0)

/* Niebla atmosferica para mini planetas (espacio). */
#define MW_FOG_SPACE MW_PAL_SKY(8)

extern u32 mw_pal_rgb[256];        /* 0x00RRGGBB para backends de escritorio */
extern u8  mw_pal_vga[256][3];     /* 6 bits por canal para VGA             */
extern u8  mw_shade_lut[16][256];  /* nivel de luz -> indice de paleta      */

void mw_palette_init(void);

/* Tabla de dithering ordenado 4x4 (0..15) y 8x8 (0..63). */
extern const u8 mw_bayer4[16];
extern const u8 mw_bayer8[64];

#endif /* MW_PALETTE_H */
