/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_terrain.h - Mundo de celdas con 4 alturas (rampas) y chunks.
 *
 * Cada celda guarda 4 alturas de vertice (esquinas) en punto fijo 8.8.
 * Eso permite rampas suaves, colinas y terrenos naturales sin BSP.
 * El mundo se divide en chunks de 32x32 celdas para poder hacer streaming.
 *
 * El mar es un plano en y=0; las celdas cuyo vertice mas bajo queda por
 * debajo generan quads de agua animados por UV (tecnica retro).
 */
#ifndef MW_TERRAIN_H
#define MW_TERRAIN_H

#include "mw_fixed.h"
#include "mw_config.h"
#include "mw_render.h"

#define MW_CELL_UNITS   2
#define MW_WORLD_UNITS  (MW_WORLD_CELLS * MW_CELL_UNITS)      /* 192 */
#define MW_WORLD_HALF   (MW_WORLD_UNITS / 2)                  /* 96  */
#define MW_WORLD_ORIGIN ((fx)(-(MW_WORLD_HALF << 16)))
#define MW_CHUNK_COUNT  (MW_CHUNKS_X * MW_CHUNKS_Z)

typedef struct {
    s16 h[4];       /* alturas de vertice, 8.8 unidades */
    u8  tex;        /* textura base                     */
    u8  flags;      /* MW_CELL_WATER, ...               */
    u8  light[4];   /* luz horneada por vertice         */
} mw_cell;

/* Presupuesto de memoria: la celda debe caber en 16 bytes (hoy son 14). */
typedef char mw_cell_size_budget[(sizeof(mw_cell) <= 16) ? 1 : -1];

#define MW_CELL_WATER 0x01
#define MW_CELL_SOLID 0x02

typedef struct {
    mw_cell cells[MW_CHUNK_CELLS * MW_CHUNK_CELLS];
    u8 loaded;
} mw_chunk;

typedef struct {
    mw_chunk chunks[MW_CHUNK_COUNT];
    u32 seed;
} mw_world;

void mw_world_generate(mw_world *w, u32 seed);

/* Altura del terreno en un punto de mundo (bilineal), 16.16. */
fx mw_world_height_at(const mw_world *w, fx x, fx z);

/* Muestreo procedural puro (usado para generar y para props). */
fx mw_terrain_sample(fx wx, fx wz, u32 seed);

/* Altura de un vertice global de la rejilla (gx,gz en 0..96). */
fx mw_world_vertex_height(const mw_world *w, int gx, int gz);

/* Render del terreno + mar con la camara actual. */
void mw_terrain_render(const mw_world *w, const mw_camera *cam, u32 tick);

/* Bandera de agua (para fisicas). */
int mw_world_is_water(const mw_world *w, fx x, fx z);

#endif /* MW_TERRAIN_H */
