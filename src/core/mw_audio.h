/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_audio.h - Efectos de sonido procedurales.
 *
 * El nucleo solo conoce eventos (MW_SFX_*) y un sink opcional que instala
 * cada plataforma. Asi el juego y los tests no dependen de Win32/DOS y la
 * sintesis/mezcla queda en el backend.
 */
#ifndef MW_AUDIO_H
#define MW_AUDIO_H

#include "mw_types.h"

typedef enum {
    MW_SFX_STEP = 0,
    MW_SFX_ATTACK,
    MW_SFX_HIT,
    MW_SFX_HURT,
    MW_SFX_LOOT,
    MW_SFX_POTION,
    MW_SFX_DOOR,
    MW_SFX_LEVEL,
    MW_SFX_MAGIC,
    MW_SFX_COUNT
} mw_sfx;

typedef void (*mw_audio_sink_fn)(int sfx);

void mw_audio_init(mw_audio_sink_fn sink);
void mw_audio_shutdown(void);

/* Reproduce un efecto; los eventos silenciados no llegan al sink. */
void mw_audio_play(mw_sfx sfx);

void mw_audio_set_muted(int muted);
int  mw_audio_muted(void);
int  mw_audio_toggle_mute(void);

/* Contadores utiles para tests headless. */
u32    mw_audio_played(void);
mw_sfx mw_audio_last(void);

#endif /* MW_AUDIO_H */
