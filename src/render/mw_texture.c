/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_texture.c - Generadores de texturas 64x64 (32x64 para el arbol).
 */
#include "mw_texture.h"
#include "mw_palette.h"
#include "mw_noise.h"
#include "mw_fixed.h"
#include "mw_file.h"
#include "mw_platform.h"

#include <string.h>

mw_texture mw_textures[MW_MAX_TEXTURES];

#if MW_PLATFORM_TINY_MEM
#  define MW_TEX_SZ 32
#else
#  define MW_TEX_SZ 64
#endif

static MW_EWRAM_BSS u8 g_tex_data[10][MW_TEX_SZ * MW_TEX_SZ];
static MW_EWRAM_BSS u8 g_tex_tree[32 * 64];
static MW_EWRAM_BSS u8 g_tex_beacon[32 * 64];
#if MW_ENABLE_EXTRA_TEX
static u8 g_extra_data[MW_TEX_COUNT_ALL - MW_TEX_ROAD][64 * 64];
#endif
static u32 g_tex_generation = 1;

static u32 tex_hash(int x, int y, u32 seed)
{
    return mw_hash2_u32(x, y, seed);
}

static u8 ramp(int hue, int shade)
{
    if (shade < 0) shade = 0;
    if (shade > 15) shade = 15;
    return MW_PAL_RAMP(hue, shade);
}

/* ------------------------------------------------------------------------- */
static void gen_grass(u8 *p, int w, int h)
{
    int x, y;
    for (y = 0; y < h; ++y) {
        for (x = 0; x < w; ++x) {
            u32 n = tex_hash(x, y, 0x1A2B3C4Du);
            int shade = 5 + (int)((n >> 9) & 3);
            int hue = MW_HUE_GRASS;

            if (((x * 3 + y * 5) & 31) == 0)
                shade += 2;
            if (((x + y * 2) & 23) == 3)
                shade -= 2;
            if (((n >> 20) & 31) == 0) {
                hue = MW_HUE_LEAF;
                shade += 1;
            }

            p[y * w + x] = ramp(hue, shade);
        }
    }
}

static void gen_sand(u8 *p, int w, int h)
{
    int x, y;
    for (y = 0; y < h; ++y) {
        for (x = 0; x < w; ++x) {
            u32 n = tex_hash(x, y, 0x51EE77u);
            int shade = 9 + (int)((n >> 10) & 2);
            if (((x + y) & 15) == 0)
                shade -= 2;
            if (((n >> 18) & 63) == 0)
                shade += 2;
            p[y * w + x] = ramp(MW_HUE_SAND, shade);
        }
    }
}

static void gen_rock(u8 *p, int w, int h)
{
    int x, y;
    for (y = 0; y < h; ++y) {
        for (x = 0; x < w; ++x) {
            u32 n = tex_hash(x, y, 0x9BADF00Du);
            int shade = 5 + (int)((n >> 11) & 3);
            if (((x * 3 + y * 7) & 27) < 2)
                shade -= 3;
            if (((x * 5 - y * 2) & 19) == 0)
                shade += 2;
            p[y * w + x] = ramp(MW_HUE_ROCK, shade);
        }
    }
}

static void gen_water(u8 *p, int w, int h)
{
    int x, y;
    for (y = 0; y < h; ++y) {
        for (x = 0; x < w; ++x) {
            /* Ondas enteras: sumamos dos senos con la tabla CORDIC. */
            fx wave = fx_sin((x * 64 + y * 128) & MW_ANGLE_MASK);
            fx wave2 = fx_sin((x * 256 - y * 96) & MW_ANGLE_MASK);
            int shade = 6 + (int)((wave + FX_ONE) >> 17)
                          + (int)((wave2 + FX_ONE) >> 18);
            u32 n = tex_hash(x, y, 0x71CE55u);
            if (((n >> 16) & 63) == 0)
                shade = 14;   /* brillo del sol */
            if (shade < 2) shade = 2;
            if (shade > 15) shade = 15;
            p[y * w + x] = ramp(MW_HUE_CYAN, shade);
        }
    }
}

static void gen_wall_a(u8 *p, int w, int h)
{
    int x, y;
    for (y = 0; y < h; ++y) {
        int row = y / 16;
        for (x = 0; x < w; ++x) {
            int off = (row & 1) ? 16 : 0;
            int bx = (x + off) % 32;
            int by = y % 16;
            u32 n = tex_hash(x / 4 + row * 17, y / 4, 0xBEEF01u);
            u8 c;

            if (by < 2 || bx < 2) {
                c = ramp(MW_HUE_GRAY, 3);
            } else {
                int shade = 6 + (int)((n >> 12) & 3);
                if (by > 12)
                    shade -= 2;
                c = ramp(MW_HUE_BROWN, shade);
            }
            p[y * w + x] = c;
        }
    }
}

static void gen_wall_b(u8 *p, int w, int h)
{
    int x, y;
    for (y = 0; y < h; ++y) {
        for (x = 0; x < w; ++x) {
            int px = x & 31, py = y & 31;
            u32 n = tex_hash(x / 2, y / 2, 0x77AA33u);
            int shade = 7 + (int)((n >> 13) & 2);
            u8 c;

            if (px < 2 || py < 2) {
                c = ramp(MW_HUE_GRAY, 2);
            } else if ((px == 4 || px == 27) && (py == 4 || py == 27)) {
                c = ramp(MW_HUE_GRAY, 13);     /* remaches */
            } else {
                if (((x + y) & 31) == 0)
                    shade += 2;
                c = ramp(MW_HUE_BLUE, shade);
            }
            p[y * w + x] = c;
        }
    }
}

static void gen_ceil(u8 *p, int w, int h)
{
    int x, y;
    for (y = 0; y < h; ++y) {
        for (x = 0; x < w; ++x) {
            int px = x & 15, py = y & 15;
            u32 n = tex_hash(x, y, 0xCAFE77u);
            int shade = 4 + (int)((n >> 14) & 1);
            u8 c;
            if (px == 0 || py == 0)
                c = ramp(MW_HUE_GRAY, 1);
            else {
                if (px == 8 || py == 8)
                    shade += 1;
                c = ramp(MW_HUE_GRAY, shade);
            }
            p[y * w + x] = c;
        }
    }
}

static void gen_floor(u8 *p, int w, int h)
{
    int x, y;
    for (y = 0; y < h; ++y) {
        for (x = 0; x < w; ++x) {
            int cx = (x >> 3) & 1;
            int cy = (y >> 3) & 1;
            int shade = (cx ^ cy) ? 6 : 3;
            if ((x & 7) == 0 || (y & 7) == 0)
                shade -= 1;
            p[y * w + x] = ramp(MW_HUE_GRAY, shade);
        }
    }
}

static void gen_tree(u8 *p, int w, int h)
{    int x, y;
    for (y = 0; y < h; ++y) {
        for (x = 0; x < w; ++x) {
            int in_leaf = 0;
            u32 n = tex_hash(x, y, 0x7EE7u);

            /* Copa: union de 3 circulos con borde ruidoso. */
            {
                int cxs[3] = {16, 10, 22};
                int cys[3] = {22, 31, 31};
                int rs[3]  = {13, 9, 9};
                int i;
                for (i = 0; i < 3; ++i) {
                    int dx = x - cxs[i];
                    int dy = y - cys[i];
                    int r = rs[i] + (int)((n >> (i * 3)) & 1);
                    if (dx * dx + dy * dy <= r * r)
                        in_leaf = 1;
                }
            }

            if (in_leaf) {
                int shade = 4 + (int)((n >> 9) & 3);
                if (((x + y) & 15) == 0)
                    shade += 2;
                if (((n >> 19) & 31) == 0)
                    p[y * w + x] = 0;   /* huecos entre hojas */
                else
                    p[y * w + x] = ramp(MW_HUE_LEAF, shade);
            } else if (x >= 14 && x <= 17 && y >= 36 && y < h) {
                int shade = 3 + (int)((n >> 8) & 2);
                p[y * w + x] = ramp(MW_HUE_BROWN, shade);
            } else {
                p[y * w + x] = 0;       /* transparente */
            }
        }
    }
}

/* ------------------------------------------------------------------------- */
static void gen_snow(u8 *p, int w, int h)
{
    int x, y;
    for (y = 0; y < h; ++y) {
        for (x = 0; x < w; ++x) {
            u32 n = tex_hash(x, y, 0x5A0F11u);
            int shade = 11 + (int)((n >> 9) & 3);   /* gris 12..15 */
            u8 c = MW_PAL_GRAY(shade);
            if (((x + y) & 15) == 0)
                c = MW_PAL_GRAY(14);
            if (((n >> 18) & 63) == 0)
                c = MW_PAL_RAMP(MW_HUE_BLUE, 13);   /* brillo azulado */
            p[y * w + x] = c;
        }
    }
}

static void gen_beacon(u8 *p, int w, int h)
{
    int x, y;
    memset(p, 0, (size_t)w * h);

    /* Poste luminoso. */
    for (y = 10; y < 52; ++y) {
        for (x = 13; x <= 18; ++x) {
            int shade = 10 + ((x + y / 5) & 3);
            u8 c = MW_PAL_RAMP(MW_HUE_CYAN, shade);
            if (x == 15 || x == 16)
                c = MW_PAL_RAMP(MW_HUE_ORANGE, 14);
            p[y * w + x] = c;
        }
    }

    /* Rombo superior. */
    for (y = 3; y <= 13; ++y) {
        int half = 5 - (y > 8 ? y - 8 : 8 - y);
        if (half < 0) half = 0;
        for (x = 16 - half; x <= 16 + half; ++x) {
            if (x >= 0 && x < w) {
                u8 c = MW_PAL_RAMP(MW_HUE_ORANGE, 13 + ((x + y) & 1));
                if (half >= 4)
                    c = MW_PAL_RAMP(MW_HUE_ORANGE, 15);
                p[y * w + x] = c;
            }
        }
    }

    /* Base. */
    for (y = 56; y < h; ++y) {
        for (x = 10; x <= 21; ++x) {
            u8 c = MW_PAL_RAMP(MW_HUE_GRAY, 4 + ((x + 1) & 3));
            if (y >= h - 2)
                c = MW_PAL_RAMP(MW_HUE_BROWN, 4);
            p[y * w + x] = c;
        }
    }
}

static void gen_model(u8 *p, int w, int h)
{
    int x, y;
    for (y = 0; y < h; ++y) {
        for (x = 0; x < w; ++x) {
            int px = x & 31, py = y & 31;
            u32 n = tex_hash(x / 3, y / 3, 0x4D4F4445u);
            int shade = 8 + (int)((n >> 11) & 3);
            u8 c;

            if (px < 2 || py < 2) {
                c = ramp(MW_HUE_GRAY, 4);       /* juntas del panel */
            } else if ((px == 6 || px == 26) && (py == 6 || py == 26)) {
                c = ramp(MW_HUE_ORANGE, 14);    /* remaches */
            } else {
                if (((x >> 3) + (y >> 3)) & 1)
                    shade += 1;
                if (((x + y) & 15) == 0)
                    shade += 2;
                c = ramp(MW_HUE_BLUE, shade);
            }
            p[y * w + x] = c;
        }
    }
}

#if MW_ENABLE_EXTRA_TEX
/* ------------------------------------------------------------------------- */
static void gen_road(u8 *p, int w, int h)
{
    int x, y;
    for (y = 0; y < h; ++y) {
        for (x = 0; x < w; ++x) {
            u32 n = tex_hash(x, y, 0x0DDBA11u);
            int g = 2 + (int)((n >> 12) & 3);
            if (((x * 7 + y * 3) & 31) == 0)
                g += 1;
            if (((x + y * 5) & 47) == 2)
                g -= 1;
            if (g < 0) g = 0;
            if (g > 6) g = 6;
            p[y * w + x] = MW_PAL_GRAY(g);
        }
    }
}

static void gen_lane(u8 *p, int w, int h)
{
    int x, y;
    for (y = 0; y < h; ++y)
        for (x = 0; x < w; ++x)
            p[y * w + x] = MW_PAL_RAMP(MW_HUE_SAND, 13);
}

static void gen_smoke(u8 *p, int w, int h)
{
    int x, y;
    for (y = 0; y < h; ++y) {
        for (x = 0; x < w; ++x) {
            int dx = x - w / 2, dy = y - h / 2;
            int d2 = dx * dx + dy * dy;
            int r2 = (w * w) / 4;
            u32 n = tex_hash(x, y, 0x5A0E5u);
            int a = 0;
            if (d2 < r2) {
                int edge = (r2 - d2) * 15 / r2;
                a = edge + (int)((n >> 24) & 3);
                if (a < 2) a = 2;
                if (a > 15) a = 15;
                p[y * w + x] = MW_PAL_GRAY(3 + (a * 11) / 15);
            } else {
                p[y * w + x] = 0;
            }
        }
    }
}

static void gen_lava(u8 *p, int w, int h)
{
    int x, y;
    for (y = 0; y < h; ++y) {
        for (x = 0; x < w; ++x) {
            u32 n = tex_hash(x, y, 0x1A7A9u);
            int s = 8 + (int)((n >> 8) & 7);
            if (((x * 5 + y * 3) & 31) == 0)
                s = 15;
            p[y * w + x] = MW_PAL_RAMP(MW_HUE_ORANGE, s);
        }
    }
}

/* Cofre: billboard con fondo transparente (interactuable en mw_stream). */
static void gen_chest(u8 *p, int w, int h)
{
    int x, y;

    memset(p, 0, (size_t)w * h);
    for (y = 16; y < 58; ++y) {
        for (x = 9; x < 55; ++x) {
            int border = (x < 12 || x > 51 || y < 19 || y > 54);
            int lid = (y < 30);
            int band = ((x >= 28 && x <= 35) || (y >= 28 && y <= 31));
            int s;

            if (border) {
                p[y * w + x] = MW_PAL_RAMP(MW_HUE_BROWN, 3);
                continue;
            }
            s = lid ? 9 : 7;
            s += (int)((tex_hash(x / 2, y / 2, 0xC4E57u) >> 12) & 1);
            if (band) {
                p[y * w + x] = MW_PAL_RAMP(MW_HUE_SAND, 13);
            } else {
                p[y * w + x] = MW_PAL_RAMP(MW_HUE_BROWN, s);
            }
        }
    }
    /* Remaches de las esquinas. */
    for (y = 20; y <= 52; y += 8) {
        p[y * w + 14] = MW_PAL_RAMP(MW_HUE_SAND, 15);
        p[y * w + 49] = MW_PAL_RAMP(MW_HUE_SAND, 15);
    }
    /* Cierre central. */
    p[32 * w + 31] = MW_PAL_RAMP(MW_HUE_ORANGE, 15);
    p[32 * w + 32] = MW_PAL_RAMP(MW_HUE_ORANGE, 15);
}

/* Lluvia: gotas alargadas sobre fondo transparente. */
static void gen_rain(u8 *p, int w, int h)
{
    int x, y;

    memset(p, 0, (size_t)w * h);
    for (x = 6; x < w; x += 13) {
        for (y = 2; y < h - 6; ++y) {
            int t = (x + y) & 7;
            if (t < 3)
                p[y * w + x] = MW_PAL_RAMP(MW_HUE_BLUE, 9 + (t & 1));
        }
    }
}

/* Nieve: motas claras dispersas. */
static void gen_snowflake(u8 *p, int w, int h)
{
    int x, y;

    memset(p, 0, (size_t)w * h);
    for (y = 4; y < h; y += 9) {
        for (x = 4; x < w; x += 9) {
            u32 n = tex_hash(x, y, 0x5A0F5u);
            int ox = (int)(n & 5);
            int oy = (int)((n >> 4) & 5);
            p[(y + oy) * w + x + ox] = MW_PAL_GRAY(14);
            if ((n >> 8) & 1)
                p[(y + oy) * w + x + ox + 1] = MW_PAL_GRAY(11);
        }
    }
}

/* NPC billboard simple (aldeano). Fondo transparente. */
static void gen_npc(u8 *p, int w, int h)
{
    int x, y;

    memset(p, 0, (size_t)w * h);

    /* Cabeza. */
    for (y = 7; y <= 23; ++y) {
        for (x = 24; x <= 40; ++x) {
            int dx = x - 32, dy = y - 15;
            if (dx * dx + dy * dy <= 64)
                p[y * w + x] = MW_PAL_RAMP(MW_HUE_SAND,
                    (dy < -3) ? 6 : (8 + ((tex_hash(x, y, 7u) >> 12) & 1)));
        }
    }
    /* Pelo. */
    for (y = 7; y <= 12; ++y)
        for (x = 25; x <= 39; ++x)
            if (y <= 10 || (x >= 25 && x <= 29) || (x >= 35 && x <= 39))
                p[y * w + x] = MW_PAL_RAMP(MW_HUE_BROWN, 4);

    /* Torso. */
    for (y = 23; y <= 44; ++y)
        for (x = 23; x <= 41; ++x)
            p[y * w + x] = MW_PAL_RAMP(MW_HUE_BLUE,
                6 + ((tex_hash(x / 2, y / 2, 0xB10E5u) >> 13) & 3));

    /* Brazos. */
    for (y = 24; y <= 42; ++y) {
        p[y * w + 20] = MW_PAL_RAMP(MW_HUE_BLUE, 7);
        p[y * w + 21] = MW_PAL_RAMP(MW_HUE_SAND, 9);
        p[y * w + 43] = MW_PAL_RAMP(MW_HUE_BLUE, 7);
        p[y * w + 44] = MW_PAL_RAMP(MW_HUE_SAND, 9);
    }

    /* Piernas. */
    for (y = 45; y <= 59; ++y) {
        for (x = 25; x <= 31; ++x)
            p[y * w + x] = MW_PAL_RAMP(MW_HUE_GRAY, 5);
        for (x = 33; x <= 39; ++x)
            p[y * w + x] = MW_PAL_RAMP(MW_HUE_GRAY, 5);
    }
    /* Botas. */
    for (y = 58; y <= 60; ++y) {
        for (x = 24; x <= 32; ++x)
            p[y * w + x] = MW_PAL_RAMP(MW_HUE_BROWN, 3);
        for (x = 32; x <= 40; ++x)
            p[y * w + x] = MW_PAL_RAMP(MW_HUE_BROWN, 3);
    }
}

/* Roca billboard con fondo transparente. */
static void gen_boulder(u8 *p, int w, int h)
{
    int x, y;

    memset(p, 0, (size_t)w * h);
    for (y = 26; y <= 58; ++y) {
        for (x = 8; x <= 56; ++x) {
            int dx = x - 32;
            int dy = y - 46;
            int d2 = (dx * dx * 10) / 4 + dy * dy;
            u32 n = tex_hash(x, y, 0xB0D1E5u);

            if (d2 > 420)
                continue;
            if (d2 > 360 && (n & 1))
                continue;
            {
                int s = 4 + (int)((n >> 13) & 3);
                if (dx + dy < -10) s += 1;      /* luz superior izquierda */
                if (dx + dy > 18) s -= 2;       /* sombra inferior derecha */
                if (s < 2) s = 2;
                if (s > 12) s = 12;
                p[y * w + x] = MW_PAL_RAMP(MW_HUE_ROCK, s);
            }
        }
    }
}

/* Enemigo: salteador encapuchado con ojos rojos. */
static void gen_enemy(u8 *p, int w, int h)
{
    int x, y;

    memset(p, 0, (size_t)w * h);

    /* Capa/cuerpo. */
    for (y = 18; y <= 60; ++y) {
        int half = 9 + (y - 18) / 4;
        for (x = 32 - half; x <= 32 + half; ++x) {
            u32 n = tex_hash(x / 2, y / 2, 0xE9E11u);
            int s = 3 + (int)((n >> 13) & 3);
            if (x < 32 - half + 2 || x > 32 + half - 2) s -= 1;
            if (s < 2) s = 2;
            p[y * w + x] = MW_PAL_RAMP(MW_HUE_PURPLE, s);
        }
    }

    /* Capucha. */
    for (y = 6; y <= 22; ++y) {
        for (x = 24; x <= 40; ++x) {
            int dx = x - 32, dy = y - 14;
            if (dx * dx + dy * dy <= 72)
                p[y * w + x] = MW_PAL_RAMP(MW_HUE_PURPLE, 2);
        }
    }

    /* Sombra de la cara y ojos. */
    for (y = 12; y <= 22; ++y)
        for (x = 27; x <= 37; ++x)
            p[y * w + x] = MW_PAL_GRAY(2);
    p[16 * w + 29] = MW_PAL_RAMP(MW_HUE_RED, 15);
    p[16 * w + 35] = MW_PAL_RAMP(MW_HUE_RED, 15);

    /* Cinturon. */
    for (x = 24; x <= 40; ++x)
        p[40 * w + x] = MW_PAL_RAMP(MW_HUE_BROWN, 4);
}

/* Trampa: placa de pinchos con borde metalico. */
static void gen_trap(u8 *p, int w, int h)
{
    int x, y;

    memset(p, 0, (size_t)w * h);
    for (y = 0; y < h; ++y) {
        for (x = 0; x < w; ++x) {
            int dx = x - 31, dy = y - 31;
            if (dx * dx + dy * dy > 620)
                continue;
            p[y * w + x] = MW_PAL_GRAY((x + y) & 1 ? 2 : 3);
        }
    }
    /* Borde. */
    for (y = 8; y < h - 8; ++y) {
        p[y * w + 10] = MW_PAL_GRAY(7);
        p[y * w + w - 11] = MW_PAL_GRAY(7);
    }
    for (x = 10; x < w - 10; ++x) {
        p[8 * w + x] = MW_PAL_GRAY(7);
        p[(h - 9) * w + x] = MW_PAL_GRAY(7);
    }
    /* Pinchos en diagonal. */
    for (y = 16; y <= 46; y += 10) {
        for (x = 16; x <= 46; x += 10) {
            int k;
            for (k = 0; k < 4; ++k) {
                p[(y + k) * w + x] = MW_PAL_RAMP(MW_HUE_RED, 9 + k);
                p[(y + k) * w + x + 1] = MW_PAL_RAMP(MW_HUE_RED, 8 + k);
            }
            p[(y - 1) * w + x + 1] = MW_PAL_GRAY(13);
        }
    }
}

/* Puerta: madera con herrajes. */
static void gen_door(u8 *p, int w, int h)
{
    int x, y;

    for (y = 0; y < h; ++y) {
        for (x = 0; x < w; ++x) {
            u32 n = tex_hash(x / 4, y / 8, 0xD00Fu);
            int s = 3 + (int)((n >> 13) & 3);
            if (x < 3 || x >= w - 3 || y < 2 || y >= h - 2)
                s = 1;
            p[y * w + x] = MW_PAL_RAMP(MW_HUE_BROWN, s);
        }
    }
    for (y = 10; y <= 52; y += 14) {
        for (x = 4; x < w - 4; ++x)
            p[y * w + x] = MW_PAL_GRAY(8);
        for (x = 4; x < w - 4; ++x)
            p[(y + 1) * w + x] = MW_PAL_GRAY(4);
    }
    for (x = 6; x < w - 6; ++x) {
        p[6 * w + x] = MW_PAL_GRAY(10);
        p[(h - 7) * w + x] = MW_PAL_GRAY(10);
    }
    p[(h / 2) * w + (w - 10)] = MW_PAL_RAMP(MW_HUE_SAND, 15);
    p[((h / 2) + 1) * w + (w - 10)] = MW_PAL_RAMP(MW_HUE_SAND, 8);
}

/* Llave dorada con fondo transparente. */
static void gen_key(u8 *p, int w, int h)
{
    int x, y;

    memset(p, 0, (size_t)w * h);
    for (y = 10; y <= 24; ++y) {
        for (x = 12; x <= 26; ++x) {
            int dx = x - 19, dy = y - 17;
            if (dx * dx + dy * dy <= 36 &&
                (dx * dx + dy * dy >= 9 || dx < 0))
                p[y * w + x] = MW_PAL_RAMP(MW_HUE_SAND, 14);
        }
    }
    for (y = 24; y <= 50; ++y) {
        p[y * w + 19] = MW_PAL_RAMP(MW_HUE_SAND, 13);
        p[y * w + 20] = MW_PAL_RAMP(MW_HUE_SAND, 9);
    }
    p[38 * w + 21] = MW_PAL_RAMP(MW_HUE_SAND, 14);
    p[38 * w + 22] = MW_PAL_RAMP(MW_HUE_SAND, 14);
    p[44 * w + 21] = MW_PAL_RAMP(MW_HUE_SAND, 14);
    p[44 * w + 22] = MW_PAL_RAMP(MW_HUE_SAND, 14);
}

/* Escalera: hueco oscuro con escalones de piedra. */
static void gen_stairs(u8 *p, int w, int h)
{
    int x, y, k;

    memset(p, 0, (size_t)w * h);
    for (y = 4; y < h - 2; ++y) {
        for (x = 6; x < w - 6; ++x) {
            int dx = x - w / 2;
            int top = 8 + (dx * dx) / 90;
            if (y < top)
                continue;
            p[y * w + x] = MW_PAL_GRAY(2 + ((x + y) & 1));
        }
    }
    for (k = 0; k < 9; ++k) {
        int sy = 20 + k * 5;
        int inset = 8 + k * 2;
        for (x = inset; x < w - inset; ++x) {
            p[sy * w + x] = MW_PAL_GRAY(9);
            p[(sy + 1) * w + x] = MW_PAL_GRAY(6);
            p[(sy + 2) * w + x] = MW_PAL_GRAY(3);
        }
    }
    for (y = 8; y < h - 4; ++y) {
        p[y * w + 5] = MW_PAL_GRAY(10);
        p[y * w + w - 6] = MW_PAL_GRAY(10);
    }
}
/* Pez: cuerpo ovalado, cola naranja y ojo. Fondo transparente. */
static void gen_fish(u8 *p, int w, int h)
{
    int x, y;

    memset(p, 0, (size_t)w * h);
    for (y = 20; y < 44; ++y) {
        for (x = 10; x < 54; ++x) {
            int dx = x - 28, dy = y - 32;
            int d2 = (dx * dx * 4) / 9 + dy * dy * 3 / 2;
            if (d2 <= 90) {
                int s = 8 + ((dy < -3) ? 4 : 0) + ((x + y) & 1);
                p[y * w + x] = MW_PAL_RAMP(MW_HUE_CYAN, s);
                if (dy > 3)
                    p[y * w + x] = MW_PAL_RAMP(MW_HUE_PALE, 13);
            }
        }
    }
    /* Cola. */
    for (y = 14; y < 50; ++y) {
        int span = (y < 32) ? (y - 14) : (50 - y);
        int x0 = 48, x1 = 48 + span * 2 / 3;
        if (x1 > w - 1) x1 = w - 1;
        for (x = x0; x <= x1; ++x) {
            if (((x + y) & 3) != 0)
                p[y * w + x] = MW_PAL_RAMP(MW_HUE_ORANGE, 10 + (x & 1));
        }
    }
    /* Aleta dorsal y ojo. */
    for (y = 12; y < 22; ++y)
        for (x = 22; x < 34 - (22 - y) / 2; ++x)
            if ((x + y) & 1)
                p[y * w + x] = MW_PAL_RAMP(MW_HUE_BLUE, 8);
    p[28 * w + 17] = MW_PAL_BLACK;
    p[27 * w + 16] = MW_PAL_GRAY(14);
}

/* Ave: alas en V vistas de frente. Fondo transparente. */
static void gen_bird(u8 *p, int w, int h)
{
    int x, y;

    memset(p, 0, (size_t)w * h);
    for (x = 2; x < 62; ++x) {
        int dx = (x < 32) ? (32 - x) : (x - 32);
        int span = dx * 9 / 15;                  /* alas 3:1 */
        int cy = 36 - span;
        int th = 3 - (dx / 9);
        if (th < 1) th = 1;
        for (y = cy - th; y <= cy + th; ++y) {
            if (y >= 0 && y < h) {
                u8 c = MW_PAL_GRAY((dx > 22) ? 13 : 11);
                if (dx < 5) c = MW_PAL_GRAY(5);
                if (dx > 24 && ((x + y) & 1)) c = MW_PAL_GRAY(6);
                p[y * w + x] = c;
            }
        }
    }
    /* Cabeza y pico. */
    for (y = 30; y <= 36; ++y)
        for (x = 29; x <= 35; ++x)
            if (((x - 32) * (x - 32) + (y - 33) * (y - 33)) <= 10)
                p[y * w + x] = MW_PAL_GRAY(14);
    p[33 * w + 36] = MW_PAL_RAMP(MW_HUE_ORANGE, 12);
}

/* Critter: cuadrupedo rechoncho (llama/capibara). Fondo transparente. */
static void gen_critter(u8 *p, int w, int h)
{
    int x, y;

    memset(p, 0, (size_t)w * h);
    /* Cuerpo. */
    for (y = 26; y <= 46; ++y) {
        for (x = 12; x <= 46; ++x) {
            int dx = x - 29, dy = y - 37;
            int d2 = (dx * dx) / 5 + (dy * dy) / 2;
            if (d2 <= 30) {
                int s = 7 + ((dy < 0) ? 1 : 0) + ((tex_hash(x, y, 0x11A11A) >> 12) & 1);
                p[y * w + x] = MW_PAL_RAMP(MW_HUE_BROWN, s);
            }
        }
    }
    /* Cuello y cabeza. */
    for (y = 12; y <= 34; ++y)
        for (x = 38; x <= 46; ++x)
            if (x >= 39 + (34 - y) / 6 - 1)
                p[y * w + x] = MW_PAL_RAMP(MW_HUE_BROWN, 8 + (x & 1));
    for (y = 8; y <= 18; ++y)
        for (x = 38; x <= 52; ++x) {
            int dx = x - 44, dy = y - 13;
            if ((dx * dx) / 3 + dy * dy <= 14)
                p[y * w + x] = MW_PAL_RAMP(MW_HUE_SAND, 9 + ((y < 12) ? 1 : 0));
        }
    /* Orejas. */
    for (y = 3; y <= 9; ++y) {
        p[y * w + 41] = MW_PAL_RAMP(MW_HUE_BROWN, 6);
        p[y * w + 47] = MW_PAL_RAMP(MW_HUE_BROWN, 6);
    }
    /* Ojo y hocico. */
    p[12 * w + 49] = MW_PAL_BLACK;
    p[15 * w + 52] = MW_PAL_RAMP(MW_HUE_BROWN, 3);
    /* Patas. */
    for (x = 16; x < 46; x += 9) {
        for (y = 44; y < 56; ++y) {
            p[y * w + x] = MW_PAL_RAMP(MW_HUE_BROWN, 5);
            p[y * w + x + 1] = MW_PAL_RAMP(MW_HUE_BROWN, 4);
            p[y * w + x + 2] = MW_PAL_RAMP(MW_HUE_BROWN, 5);
            p[y * w + x + 3] = MW_PAL_RAMP(MW_HUE_BROWN, 4);
        }
        p[56 * w + x + 1] = MW_PAL_RAMP(MW_HUE_GRAY, 2);
        p[56 * w + x + 2] = MW_PAL_RAMP(MW_HUE_GRAY, 2);
    }
}

#endif /* MW_ENABLE_EXTRA_TEX */

/* ------------------------------------------------------------------------- */
static void setup(int id, u8 *buf, int w, int h, int masked)
{
    mw_textures[id].pixels = buf;
    mw_textures[id].w = (u16)w;
    mw_textures[id].h = (u16)h;
    mw_textures[id].wmask = (u16)(w - 1);
    mw_textures[id].hmask = (u16)(h - 1);
    mw_textures[id].masked = (u8)masked;
    mw_textures[id].transparent = 0;
    mw_textures[id].external = 0;
    mw_textures[id].generation = ++g_tex_generation;
    mw_textures[id].mip[0] = buf;
    mw_textures[id].mip_w[0] = (u16)w;
    mw_textures[id].mip_h[0] = (u16)h;
    mw_textures[id].mip_count = 1;
}

#if !MW_PLATFORM_LOW_MEM
#define MW_MIP_POOL_SIZE (48u * 1024u)
static u8 g_mip_pool[MW_MIP_POOL_SIZE];
static u32 g_mip_used;

/* Color mas frecuente de un bloque 2x2 (desempate: el primero). */
static u8 mode4(u8 a, u8 b, u8 c, u8 d)
{
    u8 cand[4];
    int best = -1;
    u8 out = a;
    int k, j;

    cand[0] = a; cand[1] = b; cand[2] = c; cand[3] = d;
    for (k = 0; k < 4; ++k) {
        int cnt = 0;
        for (j = 0; j < 4; ++j)
            if (cand[j] == cand[k])
                cnt++;
        if (cnt > best) {
            best = cnt;
            out = cand[k];
        }
    }
    return out;
}

/* Construye niveles 1/2, 1/4... de cada textura procedural. */
static void build_mips(void)
{
    int id, lvl;

    /* mw_textures_init puede llamarse varias veces (tests): se reutiliza
     * el pool en vez de consumirlo en cada llamada. */
    g_mip_used = 0;

    for (id = 0; id < MW_TEX_COUNT_ALL; ++id) {
        mw_texture *t = &mw_textures[id];

        if (!t->pixels || t->w == 0 || t->h == 0 || t->mip_count != 1)
            continue;

        for (lvl = 1; lvl < MW_TEX_MIP_LEVELS; ++lvl) {
            int pw = t->mip_w[lvl - 1] >> 1;
            int ph = t->mip_h[lvl - 1] >> 1;
            int sw = t->mip_w[lvl - 1];
            u32 need;
            u8 *dst;
            int x, y;

            if (pw < 4 || ph < 4)
                break;
            need = (u32)pw * (u32)ph;
            if (g_mip_used + need > MW_MIP_POOL_SIZE)
                break;

            dst = &g_mip_pool[g_mip_used];
            g_mip_used += need;
            for (y = 0; y < ph; ++y) {
                for (x = 0; x < pw; ++x) {
                    const u8 *s = t->mip[lvl - 1];
                    dst[y * pw + x] =
                        mode4(s[(y * 2) * sw + x * 2],
                              s[(y * 2) * sw + x * 2 + 1],
                              s[(y * 2 + 1) * sw + x * 2],
                              s[(y * 2 + 1) * sw + x * 2 + 1]);
                }
            }
            t->mip[lvl] = dst;
            t->mip_w[lvl] = (u16)pw;
            t->mip_h[lvl] = (u16)ph;
            t->mip_count = (u8)(lvl + 1);
        }
    }
}
#endif

void mw_textures_init(void)
{
    gen_grass(g_tex_data[MW_TEX_GRASS], MW_TEX_SZ, MW_TEX_SZ);
    gen_sand(g_tex_data[MW_TEX_SAND], MW_TEX_SZ, MW_TEX_SZ);
    gen_rock(g_tex_data[MW_TEX_ROCK], MW_TEX_SZ, MW_TEX_SZ);
    gen_water(g_tex_data[MW_TEX_WATER], MW_TEX_SZ, MW_TEX_SZ);
    gen_wall_a(g_tex_data[MW_TEX_WALL_A], MW_TEX_SZ, MW_TEX_SZ);
    gen_wall_b(g_tex_data[MW_TEX_WALL_B], MW_TEX_SZ, MW_TEX_SZ);
    gen_ceil(g_tex_data[MW_TEX_CEIL], MW_TEX_SZ, MW_TEX_SZ);
    gen_floor(g_tex_data[MW_TEX_FLOOR], MW_TEX_SZ, MW_TEX_SZ);
    gen_tree(g_tex_tree, 32, 64);
    gen_snow(g_tex_data[8], MW_TEX_SZ, MW_TEX_SZ);
    gen_beacon(g_tex_beacon, 32, 64);
    gen_model(g_tex_data[9], MW_TEX_SZ, MW_TEX_SZ);

    setup(MW_TEX_GRASS,  g_tex_data[MW_TEX_GRASS],  MW_TEX_SZ, MW_TEX_SZ, 0);
    setup(MW_TEX_SAND,   g_tex_data[MW_TEX_SAND],   MW_TEX_SZ, MW_TEX_SZ, 0);
    setup(MW_TEX_ROCK,   g_tex_data[MW_TEX_ROCK],   MW_TEX_SZ, MW_TEX_SZ, 0);
    setup(MW_TEX_WATER,  g_tex_data[MW_TEX_WATER],  MW_TEX_SZ, MW_TEX_SZ, 0);
    setup(MW_TEX_WALL_A, g_tex_data[MW_TEX_WALL_A], MW_TEX_SZ, MW_TEX_SZ, 0);
    setup(MW_TEX_WALL_B, g_tex_data[MW_TEX_WALL_B], MW_TEX_SZ, MW_TEX_SZ, 0);
    setup(MW_TEX_CEIL,   g_tex_data[MW_TEX_CEIL],   MW_TEX_SZ, MW_TEX_SZ, 0);
    setup(MW_TEX_FLOOR,  g_tex_data[MW_TEX_FLOOR],  MW_TEX_SZ, MW_TEX_SZ, 0);
    setup(MW_TEX_TREE,   g_tex_tree,                32, 64, 1);
    setup(MW_TEX_SNOW,   g_tex_data[8],             MW_TEX_SZ, MW_TEX_SZ, 0);
    setup(MW_TEX_BEACON, g_tex_beacon,              32, 64, 1);
    setup(MW_TEX_MODEL,  g_tex_data[9],             MW_TEX_SZ, MW_TEX_SZ, 0);

    /* El agua se mezcla con lo ya dibujado (dithering 50 %). */
    mw_textures[MW_TEX_WATER].transparent = 1;

#if MW_ENABLE_EXTRA_TEX
    gen_road(g_extra_data[MW_TEX_ROAD - MW_TEX_ROAD], 64, 64);
    gen_lane(g_extra_data[MW_TEX_LANE - MW_TEX_ROAD], 64, 64);
    gen_smoke(g_extra_data[MW_TEX_SMOKE - MW_TEX_ROAD], 64, 64);
    gen_lava(g_extra_data[MW_TEX_LAVA - MW_TEX_ROAD], 64, 64);
    gen_chest(g_extra_data[MW_TEX_CHEST - MW_TEX_ROAD], 64, 64);
    gen_npc(g_extra_data[MW_TEX_NPC - MW_TEX_ROAD], 64, 64);
    gen_boulder(g_extra_data[MW_TEX_BOULDER - MW_TEX_ROAD], 64, 64);
    gen_enemy(g_extra_data[MW_TEX_ENEMY - MW_TEX_ROAD], 64, 64);
    gen_trap(g_extra_data[MW_TEX_TRAP - MW_TEX_ROAD], 64, 64);
    gen_door(g_extra_data[MW_TEX_DOOR - MW_TEX_ROAD], 64, 64);
    gen_key(g_extra_data[MW_TEX_KEY - MW_TEX_ROAD], 64, 64);
    gen_stairs(g_extra_data[MW_TEX_STAIRS - MW_TEX_ROAD], 64, 64);
    gen_rain(g_extra_data[MW_TEX_RAIN - MW_TEX_ROAD], 64, 64);
    gen_snowflake(g_extra_data[MW_TEX_SNOWFLAKE - MW_TEX_ROAD], 64, 64);
    gen_fish(g_extra_data[MW_TEX_FISH - MW_TEX_ROAD], 64, 64);
    gen_bird(g_extra_data[MW_TEX_BIRD - MW_TEX_ROAD], 64, 64);
    gen_critter(g_extra_data[MW_TEX_CRITTER - MW_TEX_ROAD], 64, 64);
    setup(MW_TEX_ROAD,  g_extra_data[MW_TEX_ROAD - MW_TEX_ROAD],  64, 64, 0);
    setup(MW_TEX_LANE,  g_extra_data[MW_TEX_LANE - MW_TEX_ROAD],  64, 64, 0);
    setup(MW_TEX_SMOKE, g_extra_data[MW_TEX_SMOKE - MW_TEX_ROAD], 64, 64, 1);
    setup(MW_TEX_LAVA,  g_extra_data[MW_TEX_LAVA - MW_TEX_ROAD],  64, 64, 0);
    setup(MW_TEX_CHEST, g_extra_data[MW_TEX_CHEST - MW_TEX_ROAD], 64, 64, 1);
    setup(MW_TEX_NPC,   g_extra_data[MW_TEX_NPC - MW_TEX_ROAD],   64, 64, 1);
    setup(MW_TEX_BOULDER, g_extra_data[MW_TEX_BOULDER - MW_TEX_ROAD], 64, 64, 1);
    setup(MW_TEX_ENEMY, g_extra_data[MW_TEX_ENEMY - MW_TEX_ROAD], 64, 64, 1);
    setup(MW_TEX_TRAP,  g_extra_data[MW_TEX_TRAP - MW_TEX_ROAD],  64, 64, 1);
    setup(MW_TEX_DOOR,  g_extra_data[MW_TEX_DOOR - MW_TEX_ROAD],  64, 64, 0);
    setup(MW_TEX_KEY,   g_extra_data[MW_TEX_KEY - MW_TEX_ROAD],   64, 64, 1);
    setup(MW_TEX_STAIRS,g_extra_data[MW_TEX_STAIRS - MW_TEX_ROAD],64, 64, 0);
    setup(MW_TEX_RAIN,  g_extra_data[MW_TEX_RAIN - MW_TEX_ROAD],  64, 64, 1);
    setup(MW_TEX_SNOWFLAKE, g_extra_data[MW_TEX_SNOWFLAKE - MW_TEX_ROAD], 64, 64, 1);
    setup(MW_TEX_FISH, g_extra_data[MW_TEX_FISH - MW_TEX_ROAD], 64, 64, 1);
    setup(MW_TEX_BIRD, g_extra_data[MW_TEX_BIRD - MW_TEX_ROAD], 64, 64, 1);
    setup(MW_TEX_CRITTER, g_extra_data[MW_TEX_CRITTER - MW_TEX_ROAD], 64, 64, 1);
#endif

#if !MW_PLATFORM_LOW_MEM
    build_mips();
#endif
}

/* ------------------------------------------------------------------------- */
/* Texturas externas (.mwtex)                                                */
/* ------------------------------------------------------------------------- */
int mw_texture_ready(int slot)
{
    return slot >= 0 && slot < MW_MAX_TEXTURES &&
           mw_textures[slot].pixels != MW_NULL &&
           mw_textures[slot].w > 0 && mw_textures[slot].h > 0;
}

#if !MW_PLATFORM_LOW_MEM
/*
 * Formato MWTX (little-endian):
 *   offset 0  : "MWTX"
 *   offset 4  : u16 version (1)
 *   offset 6  : u16 flags (bit 0 = masked)
 *   offset 8  : u16 width
 *   offset 10 : u16 height
 *   offset 12 : u32 data_size (width * height)
 *   offset 16 : u8 pixels[data_size] (indices de la paleta del motor)
 */
#define MW_TEXFILE_MAGIC 0x5854574Du  /* "MWTX" */
#if MW_PLATFORM_MID_MEM
#  define MW_TEXFILE_POOL_SIZE (192u * 1024u)
#else
#  define MW_TEXFILE_POOL_SIZE (512u * 1024u)
#endif

static u8  g_texfile_pool[MW_TEXFILE_POOL_SIZE];
static u32 g_texfile_used;

static u32 rd_u16(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8);
}

static u32 rd_u32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) |
           ((u32)p[3] << 24);
}

int mw_texture_load_mwtex(int slot, const char *path)
{
    mw_file f;
    u8 hdr[16];
    u32 w, h, size, flags;
    u8 *pixels;

    if (slot < 0 || slot >= MW_MAX_TEXTURES || !path)
        return 0;

    if (!mw_file_open_read(&f, path))
        return 0;
    if (mw_file_read(&f, hdr, sizeof(hdr)) != sizeof(hdr) ||
        rd_u32(hdr) != MW_TEXFILE_MAGIC) {
        mw_file_close(&f);
        return 0;
    }
    if (rd_u16(hdr + 4) != 1u) {
        mw_file_close(&f);
        return 0;
    }
    flags = rd_u16(hdr + 6);
    w = rd_u16(hdr + 8);
    h = rd_u16(hdr + 10);
    size = rd_u32(hdr + 12);

    if (w == 0 || h == 0 || w > 256 || h > 256 || size != w * h ||
        (w & (w - 1)) != 0 || (h & (h - 1)) != 0) {
        mw_file_close(&f);
        return 0;
    }
    if (g_texfile_used + size > MW_TEXFILE_POOL_SIZE) {
        mw_file_close(&f);
        return 0;
    }

    pixels = &g_texfile_pool[g_texfile_used];
    if (mw_file_read(&f, pixels, size) != size) {
        mw_file_close(&f);
        return 0;
    }
    mw_file_close(&f);
    g_texfile_used += (size + 3u) & ~3u;

    mw_textures[slot].pixels = pixels;
    mw_textures[slot].w = (u16)w;
    mw_textures[slot].h = (u16)h;
    mw_textures[slot].wmask = (u16)(w - 1);
    mw_textures[slot].hmask = (u16)(h - 1);
    mw_textures[slot].masked = (u8)(flags & 1u);
    mw_textures[slot].transparent = 0;
    mw_textures[slot].external = 1;
    mw_textures[slot].mip[0] = pixels;
    mw_textures[slot].mip_w[0] = (u16)w;
    mw_textures[slot].mip_h[0] = (u16)h;
    mw_textures[slot].mip_count = 1;
    mw_textures[slot].generation = ++g_tex_generation;
    return 1;
}
#else
int mw_texture_load_mwtex(int slot, const char *path)
{
    (void)slot;
    (void)path;
    return 0;
}
#endif

