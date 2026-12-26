/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_weather.h - Clima simple: lluvia o nieve alrededor de la camara.
 *
 * Sin malloc: un pool fijo de gotas relativas a la camara que se reciclan.
 * El update es determinista para (semilla, tick, dt).
 */
#ifndef MW_WEATHER_H
#define MW_WEATHER_H

#include "mw_types.h"
#include "mw_fixed.h"
#include "mw_platform.h"
#include "mw_render.h"

#if MW_PLATFORM_TINY_MEM
#  define MW_WEATHER_DROPS 16
#elif MW_PLATFORM_LOW_MEM || MW_PLATFORM_MID_MEM
#  define MW_WEATHER_DROPS 48
#else
#  define MW_WEATHER_DROPS 96
#endif

enum {
    MW_WEATHER_CLEAR = 0,
    MW_WEATHER_RAIN,
    MW_WEATHER_SNOW
};

typedef struct {
    fx x, y, z;    /* offset respecto a la camara */
    fx vy;
    u16 phase;
} mw_weather_drop;

typedef struct {
    mw_weather_drop drops[MW_WEATHER_DROPS];
    int kind;
    int count;
    u32 seed;
    u32 tick;
} mw_weather;

void mw_weather_init(mw_weather *w);
void mw_weather_set(mw_weather *w, int kind, u32 seed);
void mw_weather_update(mw_weather *w, fx dt, u32 tick);
void mw_weather_render(const mw_weather *w, const mw_camera *cam);

#endif /* MW_WEATHER_H */
