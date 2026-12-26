/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_texture.h - Texturas procedurales de 8 bits (estilo PS1/DOS).
 *
 * Se generan al arrancar y viven en buffers estaticos. Nunca se cargan
 * archivos en runtime: cero dependencias y cero fragmentacion.
 */
#ifndef MW_TEXTURE_H
#define MW_TEXTURE_H

#include "mw_types.h"
#include "mw_fixed.h"

/* Escala de textura: 32 texeles por unidad de mundo. */
#define MW_TEXELS_PER_UNIT 32
MW_INLINE fx mw_tex_uv(fx world)
{
    return world << 5;
}

#define MW_TEX_MIP_LEVELS 4

typedef struct {
    u8 *pixels;
    u16 w;
    u16 h;
    u16 wmask;
    u16 hmask;
    u8  masked;    /* 1: el indice 0 es transparente (billboards) */
    u8  transparent; /* 1: se mezcla por dithering (agua) */
    u8  external;  /* 1: cargada desde un .mwtex (no procedural) */
    u32 generation;/* cambia cuando se recarga; el backend GL re-sube */

    /* Cadena de mipmaps (nivel 0 = pixels). En perfiles de poca memoria
     * queda en 1 nivel. */
    u8 *mip[MW_TEX_MIP_LEVELS];
    u16 mip_w[MW_TEX_MIP_LEVELS];
    u16 mip_h[MW_TEX_MIP_LEVELS];
    u8  mip_count;
} mw_texture;

enum {
    /* Texturas procedurales (se generan al arrancar). */
    MW_TEX_GRASS = 0,
    MW_TEX_SAND,
    MW_TEX_ROCK,
    MW_TEX_WATER,
    MW_TEX_WALL_A,
    MW_TEX_WALL_B,
    MW_TEX_CEIL,
    MW_TEX_FLOOR,
    MW_TEX_TREE,
    MW_TEX_SNOW,
    MW_TEX_BEACON,
    MW_TEX_MODEL,
    MW_TEX_COUNT,               /* 12 procedurales */

    /* Texturas externas de modelos (assets .mwtex). */
    MW_TEX_TROOPER = MW_TEX_COUNT,
    MW_TEX_AMBULANCE_FLASHERS,
    MW_TEX_AMBULANCE_TIRES,
    MW_TEX_AMBULANCE_BODY2,
    MW_TEX_AMBULANCE_BODY1,
    MW_TEX_AMBULANCE_WINDOWS,
    MW_TEX_EXT_COUNT,

    /* Texturas procedurales de efectos (no desplazan los slots externos). */
    MW_TEX_ROAD = MW_TEX_EXT_COUNT,
    MW_TEX_LANE,
    MW_TEX_SMOKE,
    MW_TEX_LAVA,
    MW_TEX_CHEST,
    MW_TEX_NPC,
    MW_TEX_BOULDER,
    MW_TEX_ENEMY,
    MW_TEX_TRAP,
    MW_TEX_DOOR,
    MW_TEX_KEY,
    MW_TEX_STAIRS,
    MW_TEX_RAIN,
    MW_TEX_SNOWFLAKE,
    MW_TEX_FISH,        /* fauna del planeta cubo-esfera */
    MW_TEX_BIRD,
    MW_TEX_CRITTER,
    MW_TEX_COUNT_ALL
};

/* Ranuras totales: procedurales + modelos externos + margen para assets. */
#define MW_MAX_TEXTURES 36

extern mw_texture mw_textures[MW_MAX_TEXTURES];

void mw_textures_init(void);

/*
 * Carga un .mwtex (indice 8bpp + cabecera) en una ranura. El buffer queda
 * en un pool estatico. Solo se compila en escritorio (no en MS-DOS).
 * Devuelve 1 si se cargo.
 */
int mw_texture_load_mwtex(int slot, const char *path);

/* 1 si la ranura tiene pixeles validos. */
int mw_texture_ready(int slot);

#endif /* MW_TEXTURE_H */
