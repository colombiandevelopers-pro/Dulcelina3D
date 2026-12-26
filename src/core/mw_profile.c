/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_profile.c - Implementacion de contadores/tiempos por subsistema.
 */
#include "mw_profile.h"
#include "mw_platform.h"

#if !MW_PLATFORM_NO_CLOCK
#include <time.h>
#endif

mw_profile_stats          mw_profile_global;
static mw_profile_tick_fn g_tick_fn;
#if MW_PLATFORM_NO_CLOCK
static u32                g_ticks_per_sec = 1;
#else
static u32                g_ticks_per_sec = (u32)CLOCKS_PER_SEC;
#endif
static u32                g_start[MW_PROF_COUNT];
static u8                 g_active[MW_PROF_COUNT];

static u32 default_ticks(void)
{
#if MW_PLATFORM_NO_CLOCK
    /* La plataforma puede aportar un reloj (timer o contador de VSync). */
    return 0;
#else
    return (u32)clock();
#endif
}

void mw_profile_reset(void)
{
    mw_profile_global.frames = 0;
    {
        int i;
        for (i = 0; i < MW_PROF_COUNT; ++i) {
            mw_profile_global.ticks_total[i] = 0;
            mw_profile_global.ticks_last[i] = 0;
            g_start[i] = 0;
            g_active[i] = 0;
        }
    }
    mw_profile_global.ticks_per_sec = g_ticks_per_sec;
    mw_profile_global.ms_last = 0;
    mw_profile_global.ms_avg = 0;
    mw_profile_global.triangles = 0;
    mw_profile_global.draw_calls = 0;
    mw_profile_global.spans = 0;
    mw_profile_global.pixels_shaded = 0;
    mw_profile_global.pixels_ztested = 0;
    mw_profile_global.pixels_zrejected = 0;
    mw_profile_global.pixels_texels = 0;
    mw_profile_global.pixels_written = 0;
    {
        int i;
        for (i = 0; i < 4; ++i)
            mw_profile_global.mip_samples[i] = 0;
    }
}

void mw_profile_set_tick_fn(mw_profile_tick_fn fn)
{
    g_tick_fn = fn;
}

void mw_profile_set_ticks_per_sec(u32 ticks_per_sec)
{
    if (ticks_per_sec > 0) {
        g_ticks_per_sec = ticks_per_sec;
        mw_profile_global.ticks_per_sec = ticks_per_sec;
    }
}

u32 mw_profile_ticks(void)
{
    return g_tick_fn ? g_tick_fn() : default_ticks();
}

void mw_profile_begin_frame(void)
{
    mw_profile_begin(MW_PROF_FRAME);
}

void mw_profile_end_frame(void)
{
    mw_profile_end(MW_PROF_FRAME);
    mw_profile_global.frames++;
    mw_profile_global.ms_last =
        (u32)((u64)mw_profile_global.ticks_last[MW_PROF_FRAME] * 1000u / g_ticks_per_sec);
    mw_profile_global.ms_avg = (u32)(mw_profile_global.ticks_total[MW_PROF_FRAME] * 1000u /
                           (u64)g_ticks_per_sec / mw_profile_global.frames);
}

void mw_profile_begin(mw_profile_subsystem sys)
{
    if ((u32)sys >= (u32)MW_PROF_COUNT)
        return;
    g_start[sys] = mw_profile_ticks();
    g_active[sys] = 1;
}

void mw_profile_end(mw_profile_subsystem sys)
{
    u32 delta;

    if ((u32)sys >= (u32)MW_PROF_COUNT || !g_active[sys])
        return;
    delta = mw_profile_ticks() - g_start[sys];
    g_active[sys] = 0;
    mw_profile_global.ticks_last[sys] = delta;
    mw_profile_global.ticks_total[sys] += delta;
}

mw_profile_stats *mw_profile_counters(void)
{
    return &mw_profile_global;
}

void mw_profile_snapshot(mw_profile_stats *out)
{
    if (out)
        *out = mw_profile_global;
}
