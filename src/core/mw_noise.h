/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_noise.h - Ruido procedural entero (sin float).
 *
 * Value noise con interpolacion cubica + FBM. Todo determinista a partir
 * de una semilla de 32 bits: imprescindible para mundos procedurales y para
 * que el motor sea reproducible en todas las plataformas.
 */
#ifndef MW_NOISE_H
#define MW_NOISE_H

#include "mw_fixed.h"

/* Hash entero 2D determinista. */
u32 mw_hash2_u32(s32 x, s32 z, u32 seed);

/* Hash entero 3D determinista (para esferas sin costuras). */
u32 mw_hash3_u32(s32 x, s32 y, s32 z, u32 seed);

/* Ruido 2D en [0, 1] (16.16). Coordenadas en 16.16. */
fx mw_noise2(fx x, fx z, u32 seed);

/* Ruido 3D en [0, 1] (16.16). */
fx mw_noise3(fx x, fx y, fx z, u32 seed);

/* FBM (varias octavas) en [0, 1] (16.16). */
fx mw_fbm2(fx x, fx z, int octaves, u32 seed);
fx mw_fbm3(fx x, fx y, fx z, int octaves, u32 seed);

#endif /* MW_NOISE_H */
