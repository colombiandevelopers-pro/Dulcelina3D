/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_stream.h - Mundo grande con carga por streaming (estilo Daggerfall).
 *
 * El terreno es procedural e "infinito": no se guarda un mapa completo. La
 * posicion de simulacion/render usa fx 16.16 local (para conservar precision y
 * velocidad), mientras que la posicion global se guarda en 64 bits:
 *
 *     mundo global (mw_worldpos, 16.16 s64)  <-->  local (fx 16.16)
 *
 * Al alejarse del origen, el juego rebasea el origen por chunks completos
 * (mw_stream_rebase). El ruido de terreno se evalua con coordenadas s64, de
 * modo que el mundo es continuo aunque se viaje millones de unidades.
 *
 * Alrededor del jugador se mantiene una ventana de chunks de 32x32 celdas en
 * una cache fija con desalojo LRU, mas un anillo de prefetch. Al salir de la
 * ventana, un chunk se descarga; al volver, se regenera de forma determinista.
 *
 * Estado persistente por chunk:
 *   - visitas y balizas colocadas por el jugador,
 *   - mascara de cofres/objetos recogidos,
 *   - mascara de NPCs con los que ya se ha hablado.
 * Ese estado, la semilla y la posicion global del jugador se serializan en un
 * archivo versionado (mw_stream_save/load) con CRC.
 */
#ifndef MW_STREAM_H
#define MW_STREAM_H

#include "mw_fixed.h"
#include "mw_config.h"
#include "mw_platform.h"
#include "mw_render.h"
#include "mw_terrain.h"

#define MW_STREAM_CHUNK_CELLS 32
#define MW_STREAM_CHUNK_UNITS (MW_STREAM_CHUNK_CELLS * MW_CELL_UNITS)  /* 64 u */
#define MW_STREAM_CHUNK_SHIFT 22  /* 64 unidades en 16.16 = 2^22 */
#define MW_STREAM_CELL_SHIFT  17  /*  2 unidades en 16.16 = 2^17 */
#define MW_STREAM_CHUNK_FIXED ((s64)(MW_STREAM_CHUNK_UNITS << 16))

/* Comprobacion en compilacion: los shifts deben corresponder con los tamanos. */
typedef char mw_stream_chunk_shift_check[
    ((MW_STREAM_CHUNK_UNITS << 16) == (1 << MW_STREAM_CHUNK_SHIFT)) ? 1 : -1];
typedef char mw_stream_cell_shift_check[
    ((MW_CELL_UNITS << 16) == (1 << MW_STREAM_CELL_SHIFT)) ? 1 : -1];

#define MW_STREAM_MARKS   4    /* balizas persistentes por chunk           */

#if MW_PLATFORM_LOW_MEM || MW_PLATFORM_MID_MEM
#  define MW_STREAM_SLOTS        9
#  define MW_STREAM_RADIUS       1
#  define MW_STREAM_LOAD_BUDGET  1
#  define MW_STREAM_RECORDS      256
#  define MW_STREAM_FOG_START    (26 << 16)
#  define MW_STREAM_FOG_END      (58 << 16)
#  define MW_STREAM_LOD_DIST     (30 << 16)
#  define MW_STREAM_PROPS        12
#else
#  define MW_STREAM_SLOTS        36
#  define MW_STREAM_RADIUS       2
#  define MW_STREAM_LOAD_BUDGET  4
#  define MW_STREAM_RECORDS      1024
#  define MW_STREAM_FOG_START    (30 << 16)
#  define MW_STREAM_FOG_END      (80 << 16)
#  define MW_STREAM_LOD_DIST     (40 << 16)
#  define MW_STREAM_PROPS        32
#endif

#define MW_STREAM_ITEMS   4    /* cofres/objetos deterministicos por chunk */
#define MW_STREAM_NPCS    3    /* NPCs deterministicos por chunk           */
#define MW_STREAM_ENEMIES 3    /* enemigos deterministicos por chunk       */
#define MW_STREAM_REACH   (3 << 16)   /* alcance de interaccion (3 u)      */

/* Posicion global en punto fijo 16.16 de 64 bits. */
typedef struct {
    s64 x, z;
} mw_worldpos;

typedef struct {
    u8  type;     /* 0 arbol, 1 roca, 2 arbusto */
    u8  shade;
    u16 scale;    /* 8.8 */
    u16 lx, lz;   /* posicion local del chunk en 8.8 (0..64) */
} mw_stream_prop;

typedef struct {
    u16 lx, lz;   /* posicion local en 8.8 */
    u8  type;     /* 0 cofre, 1 reliquia */
    u8  shade;
} mw_stream_item;

typedef struct {
    u16 lx, lz;   /* posicion base local en 8.8 */
    u16 phase;    /* fase de paseo                          */
    u8  type;     /* 0..2 (variantes de aldeano)            */
    u8  flags;
} mw_stream_npc;

typedef struct {
    u16 lx, lz;   /* posicion base local en 8.8 */
    u16 phase;    /* fase de paseo                          */
    u8  type;     /* 0..3 (variante de salteador)           */
    u8  flags;
} mw_stream_enemy;

typedef struct {
    mw_cell cells[MW_STREAM_CHUNK_CELLS * MW_STREAM_CHUNK_CELLS];
    mw_stream_prop props[MW_STREAM_PROPS];
    mw_stream_item items[MW_STREAM_ITEMS];
    mw_stream_npc npcs[MW_STREAM_NPCS];
    mw_stream_enemy enemies[MW_STREAM_ENEMIES];
    u8 prop_count;
    u8 item_count;
    u8 npc_count;
    u8 enemy_count;
    u8 flags;
} mw_stream_chunk;

typedef struct {
    u16 x, z;     /* posicion local del chunk en 8.8 */
    u8  type;     /* tipo de baliza */
    u8  flags;
} mw_stream_mark;

/* Registro persistente por chunk (coordenadas globales de 64 bits). */
typedef struct {
    s64 cx, cz;          /* coordenadas globales de chunk */
    u32 visits;          /* veces que el chunk se ha cargado */
    u8  valid;
    u8  mark_count;
    u8  reserved[2];
    u32 item_mask;       /* bit i = objeto i ya recogido */
    u32 npc_mask;        /* bit i = NPC i ya visitado    */
    u32 enemy_mask;      /* bit i = enemigo i derrotado  */
    mw_stream_mark marks[MW_STREAM_MARKS];
    u8 pad[4];           /* explicito: 64 bytes en todas las plataformas */
} mw_stream_record;

typedef struct {
    s64 cx, cz;
    u32 stamp;           /* LRU */
    u8  valid;
    u8  pad0;
    s16 rec;             /* indice cacheado en records[] o -1; se valida
                          * con cx/cz antes de usarlo (puede quedar viejo) */
    mw_stream_chunk chunk;
} mw_stream_slot;

typedef struct {
    u32 seed;
    u32 stamp;
    u32 loads;           /* chunks generados desde el arranque */
    u32 unloads;         /* slots reutilizados (chunks descargados) */
    s64 base_cx, base_cz;       /* chunk global que corresponde a local (0,0) */
    s64 center_cx, center_cz;   /* chunk global bajo el jugador */
    s32 center_lx, center_lz;   /* chunk local bajo el jugador */

    mw_stream_slot slots[MW_STREAM_SLOTS];
    mw_stream_record records[MW_STREAM_RECORDS];
} mw_stream;

/* Estado local del jugador que acompana a la partida guardada. */
typedef struct {
    fx x, y, z;
    s32 yaw, pitch;
    u32 tick;
} mw_stream_pose;

MW_INLINE s32 mw_stream_chunk_coord(fx v) { return v >> MW_STREAM_CHUNK_SHIFT; }

MW_INLINE fx mw_stream_chunk_origin_x(s32 cx)
{
    return (fx)cx * (fx)(MW_STREAM_CHUNK_UNITS << 16);
}

MW_INLINE fx mw_stream_chunk_origin_z(s32 cz)
{
    return (fx)cz * (fx)(MW_STREAM_CHUNK_UNITS << 16);
}

/* Nueva partida: semilla nueva, sin registros ni chunks cargados. */
void mw_stream_init(mw_stream *s, u32 seed);

/* Genera/carga los chunks necesarios alrededor de (x,z) local, con prefetch
 * en el anillo siguiente. Es incremental (MW_STREAM_LOAD_BUDGET por llamada). */
void mw_stream_update(mw_stream *s, fx x, fx z);

/* Altura bilineal (16.16). Determinista aunque el chunk no este cargado. */
fx  mw_stream_height_at(const mw_stream *s, fx x, fx z);

/* Muestreo procedural local (base actual) y global (s64). */
fx  mw_stream_sample(fx x, fx z, u32 seed);
fx  mw_stream_sample_wide(s64 x, s64 z, u32 seed);

int mw_stream_is_water(const mw_stream *s, fx x, fx z);

/* Chunk residente o NULL. cx,cz son coordenadas GLOBALES de chunk. */
const mw_stream_chunk *mw_stream_chunk_at(const mw_stream *s, s64 cx, s64 cz);

/* Render del terreno, agua, props, objetos, NPCs y balizas. */
void mw_stream_render(const mw_stream *s, const mw_camera *cam, u32 tick);

/* Cache y estado. */
int mw_stream_loaded(const mw_stream *s);
u32 mw_stream_generated(const mw_stream *s);
u32 mw_stream_loads(const mw_stream *s);
u32 mw_stream_unloads(const mw_stream *s);
int mw_stream_visited(const mw_stream *s);
int mw_stream_mark_count(const mw_stream *s);
int mw_stream_collected_items(const mw_stream *s);

/* Coordenadas globales <-> locales y rebase de origen. */
s64 mw_stream_base_cx(const mw_stream *s);
s64 mw_stream_base_cz(const mw_stream *s);
s64 mw_stream_global_x(const mw_stream *s, fx local_x);
s64 mw_stream_global_z(const mw_stream *s, fx local_z);
mw_worldpos mw_stream_worldpos(const mw_stream *s, fx local_x, fx local_z);
void mw_stream_rebase(mw_stream *s, s64 base_cx, s64 base_cz);

/* Registros persistentes. cx,cz son globales. */
const mw_stream_record *mw_stream_record_find(const mw_stream *s,
                                              s64 cx, s64 cz);
int mw_stream_add_mark(mw_stream *s, fx x, fx z, u8 type);

/* Interaccion: devuelve 1 y el tipo+1 si habia algo al alcance. */
int mw_stream_collect_item(mw_stream *s, fx x, fx z);
int mw_stream_talk_npc(mw_stream *s, fx x, fx z);

/* Combate: ataca al enemigo mas cercano al alcance. Devuelve tipo+1 si
 * derrota a uno. enemy_threat cuenta enemigos vivos cerca del jugador. */
int mw_stream_attack(mw_stream *s, fx x, fx z);
int mw_stream_enemy_threat(const mw_stream *s, fx x, fx z);

/* Busca el enemigo vivo mas cercano en los chunks cargados (util para IA y
 * herramientas). Devuelve tipo+1 y su posicion local. */
int mw_stream_nearest_enemy(const mw_stream *s, fx x, fx z,
                            fx *out_x, fx *out_z);

/* Viaje rapido a la baliza mas cercana. Ajusta el origen y devuelve la
 * posicion local resultante. 0 si no hay balizas. */
int mw_stream_fast_travel(mw_stream *s, fx x, fx z,
                          fx *out_x, fx *out_z);

/* Tamano maximo del perfil compacto (1 bloque de memory card PS1 = 8 KB). */
#define MW_SAVE_COMPACT_MAX 8192u

/* Guardado/carga binarios versionados (little-endian, campo a campo). */
int mw_stream_save(const mw_stream *s, const mw_stream_pose *pose,
                   const char *path);
int mw_stream_load(mw_stream *s, mw_stream_pose *pose, const char *path);

/* Variante con bloque extra (estado RPG): se guarda tras los registros y
 * entra en el CRC. */
int mw_stream_save_ext(const mw_stream *s, const mw_stream_pose *pose,
                       const void *extra, u32 extra_size, const char *path);
int mw_stream_load_ext(mw_stream *s, mw_stream_pose *pose,
                       void *extra, u32 extra_cap, u32 *extra_size,
                       const char *path);

/* Perfil compacto en memoria (<= cap bytes, pensado para 8 KB de memory card
 * PS1). Solo guarda registros con cambios persistentes (balizas/items/NPCs/
 * enemigos) + bloque extra + CRC. Devuelve bytes escritos/leidos o 0. */
u32 mw_stream_save_mem(const mw_stream *s, const mw_stream_pose *pose,
                       const void *extra, u32 extra_size,
                       u8 *out_buf, u32 out_cap);
int mw_stream_load_mem(mw_stream *s, mw_stream_pose *pose,
                       void *extra, u32 extra_cap, u32 *extra_size,
                       const u8 *in_buf, u32 in_size);

#endif /* MW_STREAM_H */
