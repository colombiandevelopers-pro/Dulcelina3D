/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_config.h - Configuracion global del motor3D (MW3D)
 *
 * Todas las decisiones de resolucion/limites viven aqui para que el mismo
 * nucleo compile en MS-DOS (VGA 320x200) y en escritorio Windows.
 *
 * C99 puro. Sin dependencias del sistema.
 */
#ifndef MW_CONFIG_H
#define MW_CONFIG_H

#include "mw_platform.h"

/* ------------------------------------------------------------------------- */
/* Video                                                                     */
/* ------------------------------------------------------------------------- */
#if MW_PLATFORM_TINY_MEM
#  define MW_SCREEN_W      240
#  define MW_SCREEN_H      160
#  define MW_FOCAL         96
#else
#  define MW_SCREEN_W      320
#  define MW_SCREEN_H      200
#  define MW_FOCAL         128
#endif
#define MW_FB_PIXELS       (MW_SCREEN_W * MW_SCREEN_H)

/* Escalado de la ventana de escritorio (Entero, para pixeles nitidos). */
#define MW_WIN_SCALE       3

/* ------------------------------------------------------------------------- */
/* Mundo de celdas (terreno)                                                 */
/* ------------------------------------------------------------------------- */
#define MW_CELL_SIZE       (2 << 16)   /* 2 unidades (16.16) por celda  */
#if MW_PLATFORM_TINY_MEM
#  define MW_CHUNK_CELLS   16          /* celdas por lado de chunk      */
#  define MW_CHUNKS_X      2
#  define MW_CHUNKS_Z      2
#  define MW_RENDER_RADIUS 14
#else
#  define MW_CHUNK_CELLS   32          /* celdas por lado de chunk      */
#  define MW_CHUNKS_X      3
#  define MW_CHUNKS_Z      3
#  define MW_RENDER_RADIUS 26          /* celdas alrededor de la camara */
#endif
#define MW_WORLD_CELLS     (MW_CHUNK_CELLS * MW_CHUNKS_X)

/* Altura del mar en unidades de mundo (16.16). */
#define MW_SEA_LEVEL       0

#define MW_FOG_START       (24 << 16)
#define MW_FOG_END         (54 << 16)

/* ------------------------------------------------------------------------- */
/* Limites del motor (memoria estatica, sin malloc en runtime)              */
/* ------------------------------------------------------------------------- */
#if MW_PLATFORM_TINY_MEM
#  define MW_MAX_ENTITIES     48
#  define MW_MAX_SECTORS      12
#  define MW_MAX_PORTALS      24
#  define MW_MAX_SECTOR_QUADS 16
#  define MW_REGION_MAX       16
#  define MW_MAX_VIEW_POLY    10
#  define MW_PORTAL_DEPTH     6
#else
#  define MW_MAX_ENTITIES     256
#  define MW_MAX_SECTORS      48
#  define MW_MAX_PORTALS      96
#  define MW_MAX_SECTOR_QUADS 48
#  define MW_REGION_MAX       32
#  define MW_MAX_VIEW_POLY    12
#  define MW_PORTAL_DEPTH     12
#endif
#define MW_POLY_TMP        (MW_REGION_MAX * 2 + 8)
#define MW_SCREEN_POLY_MAX (MW_MAX_VIEW_POLY + MW_REGION_MAX + 4)

/* Velocidades de juego (unidades/segundo, 16.16). */
#define MW_WALK_SPEED      (4 << 16)
#define MW_RUN_SPEED       (7 << 16)
#define MW_TURN_SPEED      1400         /* unidades de angulo / segundo */
#define MW_LOOK_SPEED      900
#define MW_EYE_HEIGHT      111411              /* 1.7 unidades en 16.16 */
#define MW_GRAVITY         (24 << 16)
#define MW_JUMP_SPEED      (7 << 16)
#define MW_FLY_SPEED       (5 << 16)

#endif /* MW_CONFIG_H */
