/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_weather.c - Gotas de lluvia/nieve recicladas en un volumen alrededor
 * de la camara y dibujadas como billboards.
 */
#include "mw_weather.h"
#include "mw_texture.h"
#include "mw_noise.h"
#include "mw_platform.h"

#include <string.h>

void mw_weather_init(mw_weather *w)
{
    if (w)
        memset(w, 0, sizeof(*w));
}

void mw_weather_set(mw_weather *w, int kind, u32 seed)
{
#if !MW_ENABLE_WEATHER
    (void)kind;
    (void)seed;
    if (w) {
        w->kind = MW_WEATHER_CLEAR;
        w->count = 0;
    }
    return;
#else
    int i;

    if (!w)
        return;
    if (kind < MW_WEATHER_CLEAR || kind > MW_WEATHER_SNOW)
        kind = MW_WEATHER_CLEAR;

    w->kind = kind;
    w->seed = seed;
    w->count = (kind == MW_WEATHER_CLEAR) ? 0 : MW_WEATHER_DROPS;

    for (i = 0; i < w->count; ++i) {
        u32 h = mw_hash2_u32(i, 0, seed);
        mw_weather_drop *d = &w->drops[i];

        d->x = fx_mul((fx)((s32)(h & 0xFFFF) * 2 - FX_ONE), FX(12));
        d->z = fx_mul((fx)((s32)((h >> 16) & 0xFFFF) * 2 - FX_ONE), FX(12));
        d->y = fx_mul((fx)((h >> 7) & 0xFFFF), FX(18)) - FX(4);
        d->vy = (kind == MW_WEATHER_RAIN) ? FX(-30) : FX(-2.2);
        d->phase = (u16)(h >> 8);
    }
#endif
}

void mw_weather_update(mw_weather *w, fx dt, u32 tick)
{
#if !MW_ENABLE_WEATHER
    (void)w;
    (void)dt;
    (void)tick;
    return;
#else
    int i;

    if (!w || w->kind == MW_WEATHER_CLEAR)
        return;

    w->tick = tick;
    for (i = 0; i < w->count; ++i) {
        mw_weather_drop *d = &w->drops[i];

        d->y += fx_mul(d->vy, dt);
        if (w->kind == MW_WEATHER_SNOW)
            d->x += fx_mul(fx_sin((s32)(tick * 9u + d->phase)), FX(0.35));

        while (d->y < FX(-6))
            d->y += FX(22);
        while (d->y > FX(18))
            d->y -= FX(22);
    }
#endif
}

void mw_weather_render(const mw_weather *w, const mw_camera *cam)
{
#if !MW_ENABLE_WEATHER
    (void)w;
    (void)cam;
    return;
#else
    int i;

    if (!w || !cam || w->kind == MW_WEATHER_CLEAR)
        return;

    for (i = 0; i < w->count; ++i) {
        const mw_weather_drop *d = &w->drops[i];
        fx x = cam->x + d->x;
        fx y = cam->y + d->y;
        fx z = cam->z + d->z;

        if (w->kind == MW_WEATHER_RAIN)
            mw_render_billboard(x, y, z, FX(0.12), FX(0.7),
                                MW_TEX_RAIN, 9, 0);
        else
            mw_render_billboard(x, y, z, FX(0.2), FX(0.2),
                                MW_TEX_SNOWFLAKE, 14, 0);
    }
#endif
}
