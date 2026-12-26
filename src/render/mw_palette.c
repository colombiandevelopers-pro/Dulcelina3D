/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_palette.c - Generacion de paleta y tablas de sombreado.
 */
#include "mw_palette.h"
#include "mw_platform.h"

u32 mw_pal_rgb[256];
u8  mw_pal_vga[256][3];
MW_EWRAM_BSS u8  mw_shade_lut[16][256];

const u8 mw_bayer4[16] = {
     0,  8,  2, 10,
    12,  4, 14,  6,
     3, 11,  1,  9,
    15,  7, 13,  5
};

const u8 mw_bayer8[64] = {
     0, 32,  8, 40,  2, 34, 10, 42,
    48, 16, 56, 24, 50, 18, 58, 26,
    12, 44,  4, 36, 14, 46,  6, 38,
    60, 28, 52, 20, 62, 30, 54, 22,
     3, 35, 11, 43,  1, 33,  9, 41,
    51, 19, 59, 27, 49, 17, 57, 25,
    15, 47,  7, 39, 13, 45,  5, 37,
    63, 31, 55, 23, 61, 29, 53, 21
};

/* Definicion de las familias: tono (grados), saturacion (0..255). */
static const u16 k_hue_deg[MW_PAL_HUES] = {
     28,  98, 135, 220, 190,  48, 210,   0,
      0,  25, 275, 320, 170,  45
};
static const u8 k_hue_sat[MW_PAL_HUES] = {
    165, 150, 160, 165, 140, 170,  55,   0,
    190, 195, 150, 160, 140,  40
};

static void hsv_to_rgb(int h, int s, int v, int *r, int *g, int *b)
{
    int c, x, m, sector;

    if (s <= 0) {
        *r = *g = *b = v;
        return;
    }

    h %= 360;
    if (h < 0)
        h += 360;

    c = (v * s) / 255;
    sector = h / 60;
    {
        int m2 = (h % 120) - 60;
        if (m2 < 0) m2 = -m2;
        x = (c * (60 - m2)) / 60;
    }

    switch (sector) {
    case 0:  *r = c; *g = x; *b = 0; break;
    case 1:  *r = x; *g = c; *b = 0; break;
    case 2:  *r = 0; *g = c; *b = x; break;
    case 3:  *r = 0; *g = x; *b = c; break;
    case 4:  *r = x; *g = 0; *b = c; break;
    default: *r = c; *g = 0; *b = x; break;
    }

    m = v - c;
    *r += m;
    *g += m;
    *b += m;
}

static void set_color(int index, int r, int g, int b)
{
    if (r < 0) r = 0;
    if (r > 255) r = 255;
    if (g < 0) g = 0;
    if (g > 255) g = 255;
    if (b < 0) b = 0;
    if (b > 255) b = 255;
    mw_pal_rgb[index] = ((u32)r << 16) | ((u32)g << 8) | (u32)b;
    mw_pal_vga[index][0] = (u8)(r >> 2);
    mw_pal_vga[index][1] = (u8)(g >> 2);
    mw_pal_vga[index][2] = (u8)(b >> 2);
}

void mw_palette_init(void)
{
    int i, h, s;

    /* 0: negro transparente. */
    set_color(0, 0, 0, 0);

    /* 1..15: grises. */
    for (i = 0; i < 15; ++i) {
        int v = 8 + i * 16;
        set_color(1 + i, v, v, v);
    }

    /* 16..31: cielo (0 = horizonte palido, 15 = zenit). */
    for (i = 0; i < 16; ++i) {
        int r = 188 - (i * 160) / 15;
        int g = 214 - (i * 158) / 15;
        int b = 236 - (i * 112) / 15;
        set_color(16 + i, r, g, b);
    }

    /* 32..255: 14 rampas x 16 sombras. */
    for (h = 0; h < MW_PAL_HUES; ++h) {
        int deg = k_hue_deg[h];
        int sat = k_hue_sat[h];
        for (s = 0; s < MW_PAL_SHADES; ++s) {
            int v = 22 + s * 15;         /* 22..247 */
            int r, g, b;
            hsv_to_rgb(deg, sat, v, &r, &g, &b);
            set_color(32 + h * MW_PAL_SHADES + s, r, g, b);
        }
    }

    /* Tabla de sombreado por vertice/luz. */
    for (i = 0; i < 16; ++i) {
        int c;
        for (c = 0; c < 256; ++c) {
            if (c >= 32) {
                int hue = (c - 32) / MW_PAL_SHADES;
                int shade = (c - 32) % MW_PAL_SHADES;
                int ns = (shade * i + 7) / 15;
                if (ns > 15) ns = 15;
                mw_shade_lut[i][c] = (u8)(32 + hue * MW_PAL_SHADES + ns);
            } else {
                mw_shade_lut[i][c] = (u8)c;
            }
        }
    }
}
