/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_audio_ps1.c - Driver base de SPU para PlayStation 1 (PSn00bSDK).
 */
#include "mw_audio_ps1.h"
#include "mw_types.h"

#if defined(PSN00BSDK)
#  include <psxspu.h>
#endif

static int g_spu_ready;

void mw_audio_ps1_init(void)
{
#if defined(PSN00BSDK)
    SpuInit();
    g_spu_ready = 1;
#else
    g_spu_ready = 0;
#endif
}

void mw_audio_ps1_play(int sfx)
{
    if (!g_spu_ready)
        return;
    /* Punto de enganche para subir/disparar voces ADPCM en SPU RAM. */
    (void)sfx;
}
