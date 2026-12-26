/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_audio.c - Cola minima de eventos de audio.
 */
#include "mw_audio.h"

/* Por defecto los ejemplos arrancan en silencio: la tecla N activa el audio.
 * Se puede compilar con -DMW_AUDIO_START_MUTED=0 para arrancar con sonido. */
#ifndef MW_AUDIO_START_MUTED
#define MW_AUDIO_START_MUTED 1
#endif

static mw_audio_sink_fn g_sink;
static int g_muted;
static u32 g_played;
static mw_sfx g_last;

void mw_audio_init(mw_audio_sink_fn sink)
{
    g_sink = sink;
    g_muted = MW_AUDIO_START_MUTED ? 1 : 0;
    g_played = 0;
    g_last = MW_SFX_STEP;
}

void mw_audio_shutdown(void)
{
    g_sink = MW_NULL;
    g_muted = 0;
}

void mw_audio_play(mw_sfx sfx)
{
    if ((u32)sfx >= (u32)MW_SFX_COUNT)
        return;

    g_last = sfx;
    if (g_muted)
        return;

    ++g_played;
    if (g_sink)
        g_sink((int)sfx);
}

void mw_audio_set_muted(int muted)
{
    g_muted = muted ? 1 : 0;
}

int mw_audio_muted(void)
{
    return g_muted;
}

int mw_audio_toggle_mute(void)
{
    g_muted = !g_muted;
    return g_muted;
}

u32 mw_audio_played(void)
{
    return g_played;
}

mw_sfx mw_audio_last(void)
{
    return g_last;
}
