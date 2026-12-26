/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_stream.c - Terreno grande con streaming, coordenadas globales 64 bits,
 * entidades persistentes y guardado portable.
 *
 * Diseno:
 *   1. Coordenadas: la simulacion/render usa fx 16.16 local. La posicion
 *      global se compone con base_cx/base_cz (chunks de 64 u) y se guarda en
 *      s64. El ruido de terreno se evalua con s64, asi que el mundo es
 *      continuo aunque se rebasee el origen millones de unidades.
 *   2. Cache de MW_STREAM_SLOTS chunks con LRU. La ventana obligatoria nunca
 *      se desaloja; hay un anillo de prefetch para suavizar el movimiento.
 *   3. Generacion determinista con rejilla 33x33 compartida: sin costuras.
 *      Las alturas se cuantizan a 8.8 para que descargar/regenerar no cambie
 *      el terreno.
 *   4. Persistentes por chunk: visitas, balizas, objetos recogidos y NPCs
 *      visitados. Descargar un chunk no pierde nada.
 *   5. Guardado v2 little-endian, campo a campo, con CRC FNV-1a.
 *
 * Sin malloc. Todo el estado esta en la estructura mw_stream.
 */
#include "mw_stream.h"
#include "mw_texture.h"
#include "mw_file.h"

#include <string.h>

/* ------------------------------------------------------------------------- */
/* Formato de guardado v2                                                    */
/* ------------------------------------------------------------------------- */
#define MW_STREAM_SAVE_MAGIC   0x4D573353u   /* "MW3S" */
#define MW_STREAM_SAVE_VERSION 3
#define MW_STREAM_HEADER_SIZE  64
#define MW_STREAM_RECORD_SIZE  64
#define MW_STREAM_EXTRA_MAX    4096
#define MW_STREAM_COORD_LIMIT  ((s64)1 << 58)

/* La serializacion campo a campo debe coincidir con el tamano reservado. */
typedef char mw_stream_record_size_check[
    (sizeof(mw_stream_record) == MW_STREAM_RECORD_SIZE) ? 1 : -1];

/* ------------------------------------------------------------------------- */
/* Utilidades de 64 bits y serializacion little-endian                       */
/* ------------------------------------------------------------------------- */
static s64 stream_abs64(s64 v) { return v < 0 ? -v : v; }

static s64 stream_floor_div64(s64 a, s64 b)
{
    if (a >= 0)
        return a / b;
    return -((-a + b - 1) / b);
}

static u64 stream_mix64(u64 h)
{
    h ^= h >> 30;
    h *= 0xBF58476D1CE4E5B9ull;
    h ^= h >> 27;
    h *= 0x94D049BB133111EBull;
    h ^= h >> 31;
    return h;
}

static u32 stream_hash_wide(s64 x, s64 z, u32 seed)
{
    u64 h = ((u64)seed << 32) ^ 0x9E3779B97F4A7C15ull;

    h ^= (u64)x * 0xD6E8FEB86659FD93ull;
    h ^= (u64)z * 0xA24BAED4963EE407ull;
    return (u32)(stream_mix64(h) >> 32);
}

static void stream_put_u16(u8 *p, u16 v)
{
    p[0] = (u8)(v & 0xFF);
    p[1] = (u8)((v >> 8) & 0xFF);
}

static void stream_put_u32(u8 *p, u32 v)
{
    p[0] = (u8)(v & 0xFF);
    p[1] = (u8)((v >> 8) & 0xFF);
    p[2] = (u8)((v >> 16) & 0xFF);
    p[3] = (u8)((v >> 24) & 0xFF);
}

static void stream_put_u64(u8 *p, u64 v)
{
    stream_put_u32(p, (u32)(v & 0xFFFFFFFFu));
    stream_put_u32(p + 4, (u32)(v >> 32));
}

static u16 stream_get_u16(const u8 *p)
{
    return (u16)((u16)p[0] | ((u16)p[1] << 8));
}

static u32 stream_get_u32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) |
           ((u32)p[2] << 16) | ((u32)p[3] << 24);
}

static u64 stream_get_u64(const u8 *p)
{
    return (u64)stream_get_u32(p) |
           ((u64)stream_get_u32(p + 4) << 32);
}

/* ------------------------------------------------------------------------- */
/* Utilidades de chunks                                                      */
/* ------------------------------------------------------------------------- */
static fx stream_corner_h(const mw_stream_chunk *ch, int vx, int vz)
{
    /* h[0..3] se almacena en orden horario: (0,0),(1,0),(1,1),(0,1). */
    static const u8 cmap[4] = { 0, 1, 3, 2 };
    int cx = (vx < MW_STREAM_CHUNK_CELLS) ? vx : MW_STREAM_CHUNK_CELLS - 1;
    int cz = (vz < MW_STREAM_CHUNK_CELLS) ? vz : MW_STREAM_CHUNK_CELLS - 1;
    int corner = cmap[((vx > cx) ? 1 : 0) + ((vz > cz) ? 2 : 0)];

    return (fx)((s32)ch->cells[cz * MW_STREAM_CHUNK_CELLS + cx].h[corner] << 8);
}

static u8 stream_corner_light(const mw_stream_chunk *ch, int vx, int vz)
{
    static const u8 cmap[4] = { 0, 1, 3, 2 };
    int cx = (vx < MW_STREAM_CHUNK_CELLS) ? vx : MW_STREAM_CHUNK_CELLS - 1;
    int cz = (vz < MW_STREAM_CHUNK_CELLS) ? vz : MW_STREAM_CHUNK_CELLS - 1;
    int corner = cmap[((vx > cx) ? 1 : 0) + ((vz > cz) ? 2 : 0)];

    return ch->cells[cz * MW_STREAM_CHUNK_CELLS + cx].light[corner];
}

static const mw_stream_slot *stream_find_slot(const mw_stream *s,
                                              s64 cx, s64 cz)
{
    static const mw_stream *last_s;
    static s64 last_cx, last_cz;
    static int last_idx = -1;
    int i;

    if (s == last_s && cx == last_cx && cz == last_cz &&
        last_idx >= 0 && last_idx < MW_STREAM_SLOTS) {
        const mw_stream_slot *sl = &s->slots[last_idx];
        if (sl->valid && sl->cx == cx && sl->cz == cz)
            return sl;
    }

    for (i = 0; i < MW_STREAM_SLOTS; ++i) {
        const mw_stream_slot *sl = &s->slots[i];
        if (sl->valid && sl->cx == cx && sl->cz == cz) {
            last_s = s;
            last_cx = cx;
            last_cz = cz;
            last_idx = i;
            return sl;
        }
    }
    return MW_NULL;
}

static int stream_required(s64 cx, s64 cz, s64 ccx, s64 ccz)
{
    return stream_abs64(cx - ccx) <= MW_STREAM_RADIUS &&
           stream_abs64(cz - ccz) <= MW_STREAM_RADIUS;
}

/* Origen local de un chunk global. Solo es seguro para chunks cercanos a la
 * base; el render lo comprueba antes. */
static fx stream_local_origin_x(const mw_stream *s, s64 cx)
{
    return (fx)((cx - s->base_cx) * MW_STREAM_CHUNK_FIXED);
}

static fx stream_local_origin_z(const mw_stream *s, s64 cz)
{
    return (fx)((cz - s->base_cz) * MW_STREAM_CHUNK_FIXED);
}

/* ------------------------------------------------------------------------- */
/* Ruido con coordenadas globales de 64 bits                                 */
/* ------------------------------------------------------------------------- */
static fx stream_smoothstep(fx f)
{
    fx f2 = fx_mul(f, f);
    return fx_mul(f2, (fx)(3 * FX_ONE - 2 * f));
}

static fx stream_lattice_wide(s64 ix, s64 iz, u32 seed)
{
    return (fx)(stream_hash_wide(ix, iz, seed) >> 16);
}

static fx stream_noise_wide(s64 x, s64 z, u32 seed)
{
    s64 ix = x >> 16;
    s64 iz = z >> 16;
    fx fx_ = (fx)(x & 0xFFFF);
    fx fz_ = (fx)(z & 0xFFFF);
    fx sx = stream_smoothstep(fx_);
    fx sz = stream_smoothstep(fz_);
    fx v00 = stream_lattice_wide(ix,     iz,     seed);
    fx v10 = stream_lattice_wide(ix + 1, iz,     seed);
    fx v01 = stream_lattice_wide(ix,     iz + 1, seed);
    fx v11 = stream_lattice_wide(ix + 1, iz + 1, seed);
    fx a = fx_lerp(v00, v10, sx);
    fx b = fx_lerp(v01, v11, sx);

    return fx_lerp(a, b, sz);
}

static fx stream_fbm_wide(s64 x, s64 z, int octaves, u32 seed)
{
    fx total = 0;
    fx amplitude = FX_ONE;
    fx norm = 0;
    s64 frequency = 1;
    int i;

    if (octaves < 1)
        octaves = 1;
    if (octaves > 6)
        octaves = 6;

    for (i = 0; i < octaves; ++i) {
        total += fx_mul(stream_noise_wide(x * frequency, z * frequency,
                                          seed + (u32)i * 1013u),
                        amplitude);
        norm += amplitude;
        amplitude >>= 1;
        frequency <<= 1;
    }

    if (norm <= 0)
        return 0;
    return fx_div(total, norm);
}

fx mw_stream_sample_wide(s64 wx, s64 wz, u32 seed)
{
    fx n1, n2, macro, h;

    n1 = stream_fbm_wide(wx / 34, wz / 34, 4, seed);
    n2 = stream_noise_wide(wx / 9, wz / 9, seed ^ 0x9E3779B9u);
    macro = stream_fbm_wide(wx / 260, wz / 260, 3, seed ^ 0x85EBCA6Bu);

    h = fx_mul(n1 - FX(0.44), FX(36));
    h += fx_mul(n2 - FX_HALF, FX(4));
    h += fx_mul(macro - FX_HALF, FX(22));

    if (h > FX(54)) h = FX(54);
    if (h < FX(-26)) h = FX(-26);
    return h;
}

fx mw_stream_sample(fx wx, fx wz, u32 seed)
{
    return mw_stream_sample_wide((s64)wx, (s64)wz, seed);
}

/* ------------------------------------------------------------------------- */
/* Generacion de un chunk                                                    */
/* ------------------------------------------------------------------------- */
static void stream_pick_material(mw_cell *cell, int avg8, int slope)
{
    if (slope > 8)
        cell->tex = MW_TEX_ROCK;
    else if (avg8 < (int)(FX(0.8) >> 8))
        cell->tex = MW_TEX_SAND;
    else if (avg8 < (int)(FX(9) >> 8))
        cell->tex = MW_TEX_GRASS;
    else if (avg8 < (int)(FX(26) >> 8))
        cell->tex = MW_TEX_ROCK;
    else
        cell->tex = MW_TEX_SNOW;
}

/* Punto aleatorio deterministico dentro del chunk, en 8.8 local. */
static int stream_rand_point(u32 *state, int *lx, int *lz)
{
    *state = *state * 1664525u + 1013904223u;
    *lx = (int)((*state >> 9) & 0x3FFFu);
    *state = *state * 1664525u + 1013904223u;
    *lz = (int)((*state >> 9) & 0x3FFFu);
    return 0;
}

static const mw_cell *stream_cell_for_local(const mw_stream_chunk *ch,
                                            int lx, int lz)
{
    return &ch->cells[(lz >> 9) * MW_STREAM_CHUNK_CELLS + (lx >> 9)];
}

static void stream_gen_props(mw_stream *s, mw_stream_chunk *ch,
                             s64 cx, s64 cz)
{
    u32 h = stream_hash_wide(cx, cz, s->seed ^ 0xA5A5F00Du);
    int i;

    ch->prop_count = 0;

    for (i = 0; i < MW_STREAM_PROPS; ++i) {
        mw_stream_prop *p;
        const mw_cell *c;
        u32 r;
        int lx, lz, avg8;

        stream_rand_point(&h, &lx, &lz);
        r = h;
        c = stream_cell_for_local(ch, lx, lz);

        if (c->flags & MW_CELL_WATER)
            continue;

        avg8 = ((int)c->h[0] + c->h[1] + c->h[2] + c->h[3]) / 4;
        if (avg8 < (int)(FX(2) >> 8))
            continue;

        if (c->tex == MW_TEX_ROCK || c->tex == MW_TEX_SNOW) {
            if ((r & 1) != 0)
                continue;
            p = &ch->props[ch->prop_count];
            p->type = 1;
        } else if (c->tex == MW_TEX_SAND) {
            continue;
        } else {
            p = &ch->props[ch->prop_count];
            p->type = (u8)(((r & 7) == 0) ? 2 : 0);
        }

        p->shade = (u8)(9 + ((r >> 8) & 3));
        p->scale = (u16)(192 + ((r >> 16) & 0x7F));
        p->lx = (u16)lx;
        p->lz = (u16)lz;
        ch->prop_count++;
    }
}

static void stream_gen_entities(mw_stream *s, mw_stream_chunk *ch,
                                s64 cx, s64 cz)
{
    u32 h = stream_hash_wide(cx, cz, s->seed ^ 0x51A7C0DEu);
    int i;

    ch->item_count = 0;
    ch->npc_count = 0;
    ch->enemy_count = 0;

    /* Cofres/objetos: escasos pero persistentes. */
    for (i = 0; i < 10 && ch->item_count < MW_STREAM_ITEMS; ++i) {
        mw_stream_item *it;
        const mw_cell *c;
        u32 r;
        int lx, lz, avg8;

        stream_rand_point(&h, &lx, &lz);
        r = h;
        c = stream_cell_for_local(ch, lx, lz);

        if (c->flags & MW_CELL_WATER)
            continue;
        avg8 = ((int)c->h[0] + c->h[1] + c->h[2] + c->h[3]) / 4;
        if (avg8 < (int)(FX(2) >> 8))
            continue;
        if ((r & 3) != 0)
            continue;

        it = &ch->items[ch->item_count++];
        it->lx = (u16)lx;
        it->lz = (u16)lz;
        {
            u32 roll = (r >> 12) & 15;
            it->type = (u8)(roll < 8 ? 0 : (roll < 12 ? 1 :
                                            (roll < 14 ? 2 : 3)));
        }
        it->shade = (u8)(12 + ((r >> 8) & 3));
    }

    /* NPCs: pasean alrededor de su posicion base. */
    for (i = 0; i < 8 && ch->npc_count < MW_STREAM_NPCS; ++i) {
        mw_stream_npc *npc;
        const mw_cell *c;
        u32 r;
        int lx, lz, avg8;

        stream_rand_point(&h, &lx, &lz);
        r = h;
        c = stream_cell_for_local(ch, lx, lz);

        if (c->flags & MW_CELL_WATER)
            continue;
        avg8 = ((int)c->h[0] + c->h[1] + c->h[2] + c->h[3]) / 4;
        if (avg8 < (int)(FX(2) >> 8))
            continue;
        if ((r & 3) == 0)
            continue;

        npc = &ch->npcs[ch->npc_count++];
        npc->lx = (u16)lx;
        npc->lz = (u16)lz;
        npc->phase = (u16)((r >> 4) & (MW_TURN - 1));
        npc->type = (u8)((r >> 20) & 3);
        npc->flags = 0;
    }

    /* Salteadores: escasos, persistentes y con paseo corto. */
    for (i = 0; i < 10 && ch->enemy_count < MW_STREAM_ENEMIES; ++i) {
        mw_stream_enemy *en;
        const mw_cell *c;
        u32 r;
        int lx, lz, avg8;

        stream_rand_point(&h, &lx, &lz);
        r = h;
        c = stream_cell_for_local(ch, lx, lz);

        if (c->flags & MW_CELL_WATER)
            continue;
        avg8 = ((int)c->h[0] + c->h[1] + c->h[2] + c->h[3]) / 4;
        if (avg8 < (int)(FX(2) >> 8))
            continue;
        if ((r & 7) != 0)
            continue;

        en = &ch->enemies[ch->enemy_count++];
        en->lx = (u16)lx;
        en->lz = (u16)lz;
        en->phase = (u16)((r >> 4) & (MW_TURN - 1));
        en->type = (u8)((r >> 20) & 3);
        en->flags = 0;
    }
}

static void stream_generate(mw_stream *s, mw_stream_chunk *ch,
                            s64 cx, s64 cz)
{
    fx hg[MW_STREAM_CHUNK_CELLS + 1][MW_STREAM_CHUNK_CELLS + 1];
    s64 ox = cx * MW_STREAM_CHUNK_FIXED;
    s64 oz = cz * MW_STREAM_CHUNK_FIXED;
    const s64 cellw = (s64)(MW_CELL_UNITS << 16);
    int ix, iz;

    for (iz = 0; iz <= MW_STREAM_CHUNK_CELLS; ++iz) {
        for (ix = 0; ix <= MW_STREAM_CHUNK_CELLS; ++ix) {
            hg[iz][ix] = mw_stream_sample_wide(ox + (s64)ix * cellw,
                                               oz + (s64)iz * cellw,
                                               s->seed);
        }
    }

    for (iz = 0; iz < MW_STREAM_CHUNK_CELLS; ++iz) {
        for (ix = 0; ix < MW_STREAM_CHUNK_CELLS; ++ix) {
            mw_cell *c = &ch->cells[iz * MW_STREAM_CHUNK_CELLS + ix];
            fx h00 = hg[iz][ix];
            fx h10 = hg[iz][ix + 1];
            fx h01 = hg[iz + 1][ix];
            fx h11 = hg[iz + 1][ix + 1];
            int hv[4];
            int minv, maxv, sum, k, avg8, slope;

            c->h[0] = (s16)(h00 >> 8);
            c->h[1] = (s16)(h10 >> 8);
            c->h[2] = (s16)(h11 >> 8);
            c->h[3] = (s16)(h01 >> 8);

            minv = 32000;
            maxv = -32000;
            sum = 0;
            for (k = 0; k < 4; ++k) {
                hv[k] = c->h[k];
                if (hv[k] < minv) minv = hv[k];
                if (hv[k] > maxv) maxv = hv[k];
                sum += hv[k];
            }
            avg8 = sum / 4;
            slope = (maxv - minv) >> 8;

            stream_pick_material(c, avg8, slope);
            c->flags = (u8)(minv < 0 ? MW_CELL_WATER : 0);

            {
                int base = 15 - (slope > 8 ? 4 : slope / 2);
                for (k = 0; k < 4; ++k) {
                    int l = base;
                    if (hv[k] > avg8) l += 1;
                    else if (hv[k] < avg8) l -= 1;
                    if (l < 6) l = 6;
                    if (l > 15) l = 15;
                    c->light[k] = (u8)l;
                }
            }
        }
    }

    stream_gen_props(s, ch, cx, cz);
    stream_gen_entities(s, ch, cx, cz);
    ch->flags = 1;
}

/* ------------------------------------------------------------------------- */
/* Registros persistentes                                                    */
/* ------------------------------------------------------------------------- */
static mw_stream_record *stream_record_mut(mw_stream *s, s64 cx, s64 cz)
{
    int i;

    for (i = 0; i < MW_STREAM_RECORDS; ++i) {
        mw_stream_record *r = &s->records[i];
        if (r->valid && r->cx == cx && r->cz == cz)
            return r;
    }
    return MW_NULL;
}

const mw_stream_record *mw_stream_record_find(const mw_stream *s,
                                              s64 cx, s64 cz)
{
    return stream_record_mut((mw_stream *)s, cx, cz);
}

static mw_stream_record *stream_record_touch(mw_stream *s, s64 cx, s64 cz)
{
    mw_stream_record *r = stream_record_mut(s, cx, cz);
    int i, victim = -1;
    u32 lowest = 0xFFFFFFFFu;

    if (r) {
        if (r->visits < 0xFFFFFFFFu)
            r->visits++;
        return r;
    }

    for (i = 0; i < MW_STREAM_RECORDS; ++i) {
        if (!s->records[i].valid) {
            r = &s->records[i];
            memset(r, 0, sizeof(*r));
            r->cx = cx;
            r->cz = cz;
            r->visits = 1;
            r->valid = 1;
            return r;
        }
    }

    for (i = 0; i < MW_STREAM_RECORDS; ++i) {
        mw_stream_record *c = &s->records[i];
        if (c->mark_count == 0 && c->item_mask == 0 &&
            c->npc_mask == 0 && c->enemy_mask == 0 &&
            c->visits < lowest) {
            lowest = c->visits;
            victim = i;
        }
    }
    if (victim < 0)
        return MW_NULL;

    r = &s->records[victim];
    memset(r, 0, sizeof(*r));
    r->cx = cx;
    r->cz = cz;
    r->visits = 1;
    r->valid = 1;
    return r;
}

/* Registro de un slot usando su indice cacheado. El indice puede quedar viejo
 * (registro desalojado o partida cargada); en ese caso se busca de forma
 * lineal. mw_stream_update refresca los indices una vez por frame, asi que en
 * regimen normal el render y las consultas no recorren records[]. */
static mw_stream_record *stream_slot_record_cached(const mw_stream *s,
                                                   const mw_stream_slot *sl)
{
    int i = sl->rec;

    if (i >= 0 && i < MW_STREAM_RECORDS) {
        const mw_stream_record *r = &s->records[i];
        if (r->valid && r->cx == sl->cx && r->cz == sl->cz)
            return (mw_stream_record *)r;
    }
    return MW_NULL;
}

static const mw_stream_record *stream_slot_record(const mw_stream *s,
                                                  const mw_stream_slot *sl)
{
    const mw_stream_record *r = stream_slot_record_cached(s, sl);
    return r ? r : mw_stream_record_find(s, sl->cx, sl->cz);
}

static void stream_slot_set_record(mw_stream *s, mw_stream_slot *sl,
                                   const mw_stream_record *r)
{
    sl->rec = r ? (s16)(r - s->records) : (s16)-1;
}

typedef char mw_stream_rec_index_check[(MW_STREAM_RECORDS <= 32767) ? 1 : -1];

s64 mw_stream_base_cx(const mw_stream *s) { return s->base_cx; }
s64 mw_stream_base_cz(const mw_stream *s) { return s->base_cz; }

s64 mw_stream_global_x(const mw_stream *s, fx local_x)
{
    return s->base_cx * MW_STREAM_CHUNK_FIXED + (s64)local_x;
}

s64 mw_stream_global_z(const mw_stream *s, fx local_z)
{
    return s->base_cz * MW_STREAM_CHUNK_FIXED + (s64)local_z;
}

mw_worldpos mw_stream_worldpos(const mw_stream *s, fx local_x, fx local_z)
{
    mw_worldpos w;
    w.x = mw_stream_global_x(s, local_x);
    w.z = mw_stream_global_z(s, local_z);
    return w;
}

void mw_stream_rebase(mw_stream *s, s64 base_cx, s64 base_cz)
{
    s->base_cx = base_cx;
    s->base_cz = base_cz;
    s->center_cx = base_cx;
    s->center_cz = base_cz;
    s->center_lx = 0;
    s->center_lz = 0;
}

int mw_stream_add_mark(mw_stream *s, fx x, fx z, u8 type)
{
    s32 lcx = mw_stream_chunk_coord(x);
    s32 lcz = mw_stream_chunk_coord(z);
    s64 cx = s->base_cx + lcx;
    s64 cz = s->base_cz + lcz;
    fx ox = mw_stream_chunk_origin_x(lcx);
    fx oz = mw_stream_chunk_origin_z(lcz);
    u32 lx = (u32)((x - ox) >> 8);
    u32 lz = (u32)((z - oz) >> 8);
    mw_stream_record *r;

    if (lx >= (MW_STREAM_CHUNK_UNITS << 8) ||
        lz >= (MW_STREAM_CHUNK_UNITS << 8))
        return 0;

    r = stream_record_touch(s, cx, cz);
    if (!r || r->mark_count >= MW_STREAM_MARKS)
        return 0;

    r->marks[r->mark_count].x = (u16)lx;
    r->marks[r->mark_count].z = (u16)lz;
    r->marks[r->mark_count].type = type;
    r->marks[r->mark_count].flags = 0;
    r->mark_count++;
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Cache de chunks                                                           */
/* ------------------------------------------------------------------------- */
static mw_stream_slot *stream_slot_alloc(mw_stream *s, s64 ccx, s64 ccz)
{
    int i, victim = -1;
    u32 oldest = 0xFFFFFFFFu;

    for (i = 0; i < MW_STREAM_SLOTS; ++i) {
        if (!s->slots[i].valid)
            return &s->slots[i];
    }

    for (i = 0; i < MW_STREAM_SLOTS; ++i) {
        mw_stream_slot *sl = &s->slots[i];
        if (stream_required(sl->cx, sl->cz, ccx, ccz))
            continue;
        if (sl->stamp < oldest) {
            oldest = sl->stamp;
            victim = i;
        }
    }
    if (victim < 0)
        return MW_NULL;

    s->unloads++;
    return &s->slots[victim];
}

void mw_stream_init(mw_stream *s, u32 seed)
{
    memset(s, 0, sizeof(*s));
    s->seed = seed;
    s->stamp = 1;
}

static void stream_load_ring(mw_stream *s, s64 ccx, s64 ccz, int r,
                             int *budget)
{
    int dx, dz;

    if (r <= 0) {
        mw_stream_slot *sl = (mw_stream_slot *)stream_find_slot(s, ccx, ccz);
        if (sl) {
            sl->stamp = s->stamp;
            return;
        }
        if (*budget <= 0)
            return;
        sl = stream_slot_alloc(s, ccx, ccz);
        if (!sl)
            return;
        stream_generate(s, &sl->chunk, ccx, ccz);
        sl->cx = ccx;
        sl->cz = ccz;
        sl->stamp = s->stamp;
        sl->valid = 1;
        s->loads++;
        (*budget)--;
        stream_slot_set_record(s, sl, stream_record_touch(s, ccx, ccz));
        return;
    }

    for (dz = -r; dz <= r; ++dz) {
        for (dx = -r; dx <= r; ++dx) {
            s64 cx, cz;
            mw_stream_slot *sl;

            if (stream_abs64(dx) != r && stream_abs64(dz) != r)
                continue;

            cx = ccx + dx;
            cz = ccz + dz;

            sl = (mw_stream_slot *)stream_find_slot(s, cx, cz);
            if (sl) {
                sl->stamp = s->stamp;
                continue;
            }
            if (*budget <= 0)
                continue;

            sl = stream_slot_alloc(s, ccx, ccz);
            if (!sl)
                continue;

            stream_generate(s, &sl->chunk, cx, cz);
            sl->cx = cx;
            sl->cz = cz;
            sl->stamp = s->stamp;
            sl->valid = 1;
            s->loads++;
            (*budget)--;
            stream_slot_set_record(s, sl, stream_record_touch(s, cx, cz));
        }
    }
}

void mw_stream_update(mw_stream *s, fx x, fx z)
{
    s32 lcx = mw_stream_chunk_coord(x);
    s32 lcz = mw_stream_chunk_coord(z);
    s64 ccx = s->base_cx + lcx;
    s64 ccz = s->base_cz + lcz;
    int r;
    int budget = MW_STREAM_LOAD_BUDGET;

    s->center_cx = ccx;
    s->center_cz = ccz;
    s->center_lx = lcx;
    s->center_lz = lcz;

    s->stamp++;
    if (s->stamp == 0)
        s->stamp = 1;

    for (r = 0; r <= MW_STREAM_RADIUS; ++r)
        stream_load_ring(s, ccx, ccz, r, &budget);

    /* Refresca indices de registro viejos (desalojo o carga de partida). */
    {
        int i;
        for (i = 0; i < MW_STREAM_SLOTS; ++i) {
            mw_stream_slot *sl = &s->slots[i];
            if (sl->valid && !stream_slot_record_cached(s, sl))
                stream_slot_set_record(
                    s, sl, mw_stream_record_find(s, sl->cx, sl->cz));
        }
    }

    /* Prefetch del anillo siguiente cuando quedan huecos libres. No se
     * fuerza si la cache esta llena: evita recargar en bucle los mismos
     * chunks de prefetch. */
    if (budget > 0 && mw_stream_loaded(s) < MW_STREAM_SLOTS)
        stream_load_ring(s, ccx, ccz, MW_STREAM_RADIUS + 1, &budget);
}

/* ------------------------------------------------------------------------- */
/* Consultas de altura                                                       */
/* ------------------------------------------------------------------------- */
fx mw_stream_height_at(const mw_stream *s, fx x, fx z)
{
    s32 gx = x >> MW_STREAM_CELL_SHIFT;
    s32 gz = z >> MW_STREAM_CELL_SHIFT;
    s32 lcx = gx >> 5;
    s32 lcz = gz >> 5;
    int lx = (int)(gx & 31);
    int lz = (int)(gz & 31);
    const mw_stream_slot *sl;
    fx tx = (fx)((x & (fx)((MW_CELL_UNITS << 16) - 1)) >> 1);
    fx tz = (fx)((z & (fx)((MW_CELL_UNITS << 16) - 1)) >> 1);
    fx h00, h10, h01, h11, a, b;

    sl = stream_find_slot(s, s->base_cx + lcx, s->base_cz + lcz);
    if (sl) {
        const mw_cell *c = &sl->chunk.cells[lz * MW_STREAM_CHUNK_CELLS + lx];
        h00 = (fx)((s32)c->h[0] << 8);
        h10 = (fx)((s32)c->h[1] << 8);
        h01 = (fx)((s32)c->h[3] << 8);
        h11 = (fx)((s32)c->h[2] << 8);
    } else {
        const s64 cellw = (s64)(MW_CELL_UNITS << 16);
        s64 base_x = s->base_cx * MW_STREAM_CHUNK_FIXED;
        s64 base_z = s->base_cz * MW_STREAM_CHUNK_FIXED;
        s64 wx0 = base_x + (s64)gx * cellw;
        s64 wz0 = base_z + (s64)gz * cellw;
        s64 wx1 = wx0 + cellw;
        s64 wz1 = wz0 + cellw;

        /* Misma cuantizacion 8.8 que las celdas cargadas. */
        h00 = (fx)((mw_stream_sample_wide(wx0, wz0, s->seed) >> 8) << 8);
        h10 = (fx)((mw_stream_sample_wide(wx1, wz0, s->seed) >> 8) << 8);
        h01 = (fx)((mw_stream_sample_wide(wx0, wz1, s->seed) >> 8) << 8);
        h11 = (fx)((mw_stream_sample_wide(wx1, wz1, s->seed) >> 8) << 8);
    }

    a = fx_lerp(h00, h10, tx);
    b = fx_lerp(h01, h11, tx);
    return fx_lerp(a, b, tz);
}

int mw_stream_is_water(const mw_stream *s, fx x, fx z)
{
    return mw_stream_height_at(s, x, z) < MW_SEA_LEVEL;
}

const mw_stream_chunk *mw_stream_chunk_at(const mw_stream *s, s64 cx, s64 cz)
{
    const mw_stream_slot *sl = stream_find_slot(s, cx, cz);
    return sl ? &sl->chunk : MW_NULL;
}

int mw_stream_loaded(const mw_stream *s)
{
    int i, n = 0;
    for (i = 0; i < MW_STREAM_SLOTS; ++i)
        if (s->slots[i].valid)
            n++;
    return n;
}

u32 mw_stream_generated(const mw_stream *s) { return s->loads; }
u32 mw_stream_loads(const mw_stream *s)     { return s->loads; }
u32 mw_stream_unloads(const mw_stream *s)   { return s->unloads; }

int mw_stream_visited(const mw_stream *s)
{
    int i, n = 0;
    for (i = 0; i < MW_STREAM_RECORDS; ++i)
        if (s->records[i].valid)
            n++;
    return n;
}

int mw_stream_mark_count(const mw_stream *s)
{
    int i, n = 0;
    for (i = 0; i < MW_STREAM_RECORDS; ++i) {
        if (s->records[i].valid)
            n += s->records[i].mark_count;
    }
    return n;
}

int mw_stream_collected_items(const mw_stream *s)
{
    int i, n = 0;
    for (i = 0; i < MW_STREAM_RECORDS; ++i) {
        u32 mask;
        if (!s->records[i].valid)
            continue;
        mask = s->records[i].item_mask;
        while (mask) {
            n += (int)(mask & 1u);
            mask >>= 1;
        }
    }
    return n;
}

/* ------------------------------------------------------------------------- */
/* Interaccion y viaje rapido                                                */
/* ------------------------------------------------------------------------- */
static int stream_chunk_near_player(const mw_stream *s, const mw_stream_slot *sl,
                                    fx x, fx z)
{
    s64 pcx = s->base_cx + mw_stream_chunk_coord(x);
    s64 pcz = s->base_cz + mw_stream_chunk_coord(z);

    return stream_abs64(sl->cx - pcx) <= 1 &&
           stream_abs64(sl->cz - pcz) <= 1;
}

int mw_stream_collect_item(mw_stream *s, fx x, fx z)
{
    const mw_stream_slot *best_slot = MW_NULL;
    int best_i = -1;
    fx best_d = MW_STREAM_REACH;
    int i, j;

    for (i = 0; i < MW_STREAM_SLOTS; ++i) {
        const mw_stream_slot *sl = &s->slots[i];
        const mw_stream_record *rec;
        fx ox, oz;

        if (!sl->valid || !stream_chunk_near_player(s, sl, x, z))
            continue;
        ox = stream_local_origin_x(s, sl->cx);
        oz = stream_local_origin_z(s, sl->cz);
        rec = stream_slot_record(s, sl);

        for (j = 0; j < sl->chunk.item_count; ++j) {
            fx ix, iz, d;
            if (rec && (rec->item_mask & ((u32)1 << j)))
                continue;
            ix = ox + (fx)((u32)sl->chunk.items[j].lx << 8);
            iz = oz + (fx)((u32)sl->chunk.items[j].lz << 8);
            d = fx_dist2d(x, z, ix, iz);
            if (d < best_d) {
                best_d = d;
                best_slot = sl;
                best_i = j;
            }
        }
    }

    if (best_slot && best_i >= 0) {
        mw_stream_record *rec = stream_record_touch(s, best_slot->cx,
                                                    best_slot->cz);
        int type;
        if (!rec)
            return 0;
        rec->item_mask |= (u32)1 << best_i;
        type = best_slot->chunk.items[best_i].type;
        return type + 1;
    }
    return 0;
}

int mw_stream_talk_npc(mw_stream *s, fx x, fx z)
{
    const mw_stream_slot *best_slot = MW_NULL;
    int best_i = -1;
    fx best_d = MW_STREAM_REACH + FX(1);
    int i, j;

    for (i = 0; i < MW_STREAM_SLOTS; ++i) {
        const mw_stream_slot *sl = &s->slots[i];
        fx ox, oz;

        if (!sl->valid || !stream_chunk_near_player(s, sl, x, z))
            continue;
        ox = stream_local_origin_x(s, sl->cx);
        oz = stream_local_origin_z(s, sl->cz);

        for (j = 0; j < sl->chunk.npc_count; ++j) {
            fx nx = ox + (fx)((u32)sl->chunk.npcs[j].lx << 8);
            fx nz = oz + (fx)((u32)sl->chunk.npcs[j].lz << 8);
            fx d = fx_dist2d(x, z, nx, nz);
            if (d < best_d) {
                best_d = d;
                best_slot = sl;
                best_i = j;
            }
        }
    }

    if (best_slot && best_i >= 0) {
        mw_stream_record *rec = stream_record_touch(s, best_slot->cx,
                                                    best_slot->cz);
        int type;
        if (!rec)
            return 0;
        rec->npc_mask |= (u32)1 << best_i;
        type = best_slot->chunk.npcs[best_i].type;
        return type + 1;
    }
    return 0;
}

int mw_stream_enemy_threat(const mw_stream *s, fx x, fx z)
{
    int count = 0;
    int i, j;

    for (i = 0; i < MW_STREAM_SLOTS; ++i) {
        const mw_stream_slot *sl = &s->slots[i];
        const mw_stream_record *rec;
        fx ox, oz;

        if (!sl->valid || !stream_chunk_near_player(s, sl, x, z))
            continue;
        rec = stream_slot_record(s, sl);
        ox = stream_local_origin_x(s, sl->cx);
        oz = stream_local_origin_z(s, sl->cz);

        for (j = 0; j < sl->chunk.enemy_count; ++j) {
            fx ex, ez, d;
            if (rec && (rec->enemy_mask & ((u32)1 << j)))
                continue;
            ex = ox + (fx)((u32)sl->chunk.enemies[j].lx << 8);
            ez = oz + (fx)((u32)sl->chunk.enemies[j].lz << 8);
            d = fx_dist2d(x, z, ex, ez);
            if (d < FX(2.5))
                count++;
        }
    }
    return count;
}

int mw_stream_attack(mw_stream *s, fx x, fx z)
{
    const mw_stream_slot *best_slot = MW_NULL;
    int best_i = -1;
    fx best_d = MW_STREAM_REACH;
    int i, j;

    for (i = 0; i < MW_STREAM_SLOTS; ++i) {
        const mw_stream_slot *sl = &s->slots[i];
        const mw_stream_record *rec;
        fx ox, oz;

        if (!sl->valid || !stream_chunk_near_player(s, sl, x, z))
            continue;
        rec = stream_slot_record(s, sl);
        ox = stream_local_origin_x(s, sl->cx);
        oz = stream_local_origin_z(s, sl->cz);

        for (j = 0; j < sl->chunk.enemy_count; ++j) {
            fx ex, ez, d;
            if (rec && (rec->enemy_mask & ((u32)1 << j)))
                continue;
            ex = ox + (fx)((u32)sl->chunk.enemies[j].lx << 8);
            ez = oz + (fx)((u32)sl->chunk.enemies[j].lz << 8);
            d = fx_dist2d(x, z, ex, ez);
            if (d < best_d) {
                best_d = d;
                best_slot = sl;
                best_i = j;
            }
        }
    }

    if (best_slot && best_i >= 0) {
        mw_stream_record *rec = stream_record_touch(s, best_slot->cx,
                                                    best_slot->cz);
        int type;
        if (!rec)
            return 0;
        rec->enemy_mask |= (u32)1 << best_i;
        type = best_slot->chunk.enemies[best_i].type;
        return type + 1;
    }
    return 0;
}

int mw_stream_nearest_enemy(const mw_stream *s, fx x, fx z,
                            fx *out_x, fx *out_z)
{
    const mw_stream_slot *best_slot = MW_NULL;
    int best_i = -1;
    fx best_d = (fx)0x7FFFFFFF;
    int i, j;

    for (i = 0; i < MW_STREAM_SLOTS; ++i) {
        const mw_stream_slot *sl = &s->slots[i];
        const mw_stream_record *rec;
        fx ox, oz;

        if (!sl->valid)
            continue;
        if (stream_abs64(sl->cx - s->base_cx) > MW_STREAM_RADIUS + 1 ||
            stream_abs64(sl->cz - s->base_cz) > MW_STREAM_RADIUS + 1)
            continue;
        rec = stream_slot_record(s, sl);
        ox = stream_local_origin_x(s, sl->cx);
        oz = stream_local_origin_z(s, sl->cz);

        for (j = 0; j < sl->chunk.enemy_count; ++j) {
            fx ex, ez, d;
            if (rec && (rec->enemy_mask & ((u32)1 << j)))
                continue;
            ex = ox + (fx)((u32)sl->chunk.enemies[j].lx << 8);
            ez = oz + (fx)((u32)sl->chunk.enemies[j].lz << 8);
            d = fx_dist2d(x, z, ex, ez);
            if (d < best_d) {
                best_d = d;
                best_slot = sl;
                best_i = j;
            }
        }
    }

    if (best_slot && best_i >= 0) {
        if (out_x)
            *out_x = stream_local_origin_x(s, best_slot->cx) +
                     (fx)((u32)best_slot->chunk.enemies[best_i].lx << 8);
        if (out_z)
            *out_z = stream_local_origin_z(s, best_slot->cz) +
                     (fx)((u32)best_slot->chunk.enemies[best_i].lz << 8);
        return best_slot->chunk.enemies[best_i].type + 1;
    }
    return 0;
}

int mw_stream_fast_travel(mw_stream *s, fx x, fx z, fx *out_x, fx *out_z)
{
    s64 px = mw_stream_global_x(s, x);
    s64 pz = mw_stream_global_z(s, z);
    s64 best_d = (s64)0x7FFFFFFFFFFFFFFFll;
    s64 best_x = 0, best_z = 0;
    int found = 0;
    int i, j;

    for (i = 0; i < MW_STREAM_RECORDS; ++i) {
        const mw_stream_record *r = &s->records[i];
        if (!r->valid)
            continue;
        for (j = 0; j < r->mark_count; ++j) {
            s64 gx = r->cx * MW_STREAM_CHUNK_FIXED +
                     (s64)((u32)r->marks[j].x << 8);
            s64 gz = r->cz * MW_STREAM_CHUNK_FIXED +
                     (s64)((u32)r->marks[j].z << 8);
            s64 dx = gx - px;
            s64 dz = gz - pz;
            s64 d = stream_abs64(dx) + stream_abs64(dz);

            if (d < best_d) {
                best_d = d;
                best_x = gx;
                best_z = gz;
                found = 1;
            }
        }
    }

    if (!found)
        return 0;

    s->base_cx = stream_floor_div64(best_x, MW_STREAM_CHUNK_FIXED);
    s->base_cz = stream_floor_div64(best_z, MW_STREAM_CHUNK_FIXED);
    *out_x = (fx)(best_x - s->base_cx * MW_STREAM_CHUNK_FIXED);
    *out_z = (fx)(best_z - s->base_cz * MW_STREAM_CHUNK_FIXED);
    s->center_cx = s->base_cx + mw_stream_chunk_coord(*out_x);
    s->center_cz = s->base_cz + mw_stream_chunk_coord(*out_z);
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Render                                                                    */
/* ------------------------------------------------------------------------- */
static u8 stream_fog(fx d)
{
    fx t;
    int f;

    if (d <= MW_STREAM_FOG_START)
        return 0;
    if (d >= MW_STREAM_FOG_END)
        return 15;

    t = fx_div(d - MW_STREAM_FOG_START, MW_STREAM_FOG_END - MW_STREAM_FOG_START);
    t = fx_mul(t, t);
    f = fx_to_int(fx_mul(t, FX(15)));
    if (f < 0) f = 0;
    if (f > 15) f = 15;
    return (u8)f;
}

static void stream_emit_quad(mw_vertex *v, int tex)
{
    mw_render_tri(&v[0], &v[1], &v[2], tex);
    mw_render_tri(&v[0], &v[2], &v[3], tex);
}

static int stream_block_water(const mw_stream_chunk *ch, int lx, int lz,
                              int step)
{
    int i, j;

    for (j = 0; j < step; ++j) {
        for (i = 0; i < step; ++i) {
            int x = lx + i, z = lz + j;
            if (x >= MW_STREAM_CHUNK_CELLS || z >= MW_STREAM_CHUNK_CELLS)
                continue;
            if (ch->cells[z * MW_STREAM_CHUNK_CELLS + x].flags & MW_CELL_WATER)
                return 1;
        }
    }
    return 0;
}

/* Faldon vertical en los bordes de chunks con LOD grueso: tapa las grietas
 * entre un chunk lejano (step=2) y uno cercano (step=1). */
static void stream_emit_skirts(const mw_stream_chunk *ch,
                               const mw_camera *cam, fx ox, fx oz)
{
    const fx cellw = (fx)(MW_CELL_UNITS << 16);
    const fx skirt = FX(2.5);
    int i;

    for (i = 0; i < MW_STREAM_CHUNK_CELLS; i += 2) {
        fx x0 = ox + (fx)i * cellw;
        fx x1 = ox + (fx)(i + 2) * cellw;
        fx z0 = oz;
        fx z1 = oz + FX(MW_STREAM_CHUNK_UNITS);
        fx h00 = stream_corner_h(ch, i, 0);
        fx h10 = stream_corner_h(ch, i + 2, 0);
        fx h01 = stream_corner_h(ch, i, MW_STREAM_CHUNK_CELLS);
        fx h11 = stream_corner_h(ch, i + 2, MW_STREAM_CHUNK_CELLS);
        mw_vertex v[4];
        int tex0 = ch->cells[i].tex;
        int tex1 = ch->cells[(MW_STREAM_CHUNK_CELLS - 1) *
                             MW_STREAM_CHUNK_CELLS + i].tex;
        fx d0 = fx_dist2d(cam->x, cam->z, (x0 + x1) / 2, z0);
        fx d1 = fx_dist2d(cam->x, cam->z, (x0 + x1) / 2, z1);
        int k;

        /* Borde norte. */
        v[0].x = x0; v[0].y = h00; v[0].z = z0; v[0].u = 0; v[0].v = 0;
        v[1].x = x1; v[1].y = h10; v[1].z = z0; v[1].u = 0; v[1].v = 0;
        v[2].x = x1; v[2].y = h10 - skirt; v[2].z = z0; v[2].u = 0; v[2].v = 0;
        v[3].x = x0; v[3].y = h00 - skirt; v[3].z = z0; v[3].u = 0; v[3].v = 0;
        for (k = 0; k < 4; ++k) { v[k].shade = 7; v[k].fog = stream_fog(d0); }
        stream_emit_quad(v, tex0);

        /* Borde sur. */
        v[0].x = x0; v[0].y = h01; v[0].z = z1;
        v[1].x = x1; v[1].y = h11; v[1].z = z1;
        v[2].x = x1; v[2].y = h11 - skirt; v[2].z = z1;
        v[3].x = x0; v[3].y = h01 - skirt; v[3].z = z1;
        for (k = 0; k < 4; ++k) {
            v[k].u = 0; v[k].v = 0;
            v[k].shade = 7; v[k].fog = stream_fog(d1);
        }
        stream_emit_quad(v, tex1);
    }

    for (i = 0; i < MW_STREAM_CHUNK_CELLS; i += 2) {
        fx z0 = oz + (fx)i * cellw;
        fx z1 = oz + (fx)(i + 2) * cellw;
        fx x0 = ox;
        fx x1 = ox + FX(MW_STREAM_CHUNK_UNITS);
        fx h00 = stream_corner_h(ch, 0, i);
        fx h01 = stream_corner_h(ch, 0, i + 2);
        fx h10 = stream_corner_h(ch, MW_STREAM_CHUNK_CELLS, i);
        fx h11 = stream_corner_h(ch, MW_STREAM_CHUNK_CELLS, i + 2);
        mw_vertex v[4];
        int tex0 = ch->cells[i * MW_STREAM_CHUNK_CELLS].tex;
        int tex1 = ch->cells[i * MW_STREAM_CHUNK_CELLS +
                             MW_STREAM_CHUNK_CELLS - 1].tex;
        fx d0 = fx_dist2d(cam->x, cam->z, x0, (z0 + z1) / 2);
        fx d1 = fx_dist2d(cam->x, cam->z, x1, (z0 + z1) / 2);
        int k;

        /* Borde oeste. */
        v[0].x = x0; v[0].y = h00; v[0].z = z0;
        v[1].x = x0; v[1].y = h01; v[1].z = z1;
        v[2].x = x0; v[2].y = h01 - skirt; v[2].z = z1;
        v[3].x = x0; v[3].y = h00 - skirt; v[3].z = z0;
        for (k = 0; k < 4; ++k) {
            v[k].u = 0; v[k].v = 0;
            v[k].shade = 7; v[k].fog = stream_fog(d0);
        }
        stream_emit_quad(v, tex0);

        /* Borde este. */
        v[0].x = x1; v[0].y = h10; v[0].z = z0;
        v[1].x = x1; v[1].y = h11; v[1].z = z1;
        v[2].x = x1; v[2].y = h11 - skirt; v[2].z = z1;
        v[3].x = x1; v[3].y = h10 - skirt; v[3].z = z0;
        for (k = 0; k < 4; ++k) {
            v[k].u = 0; v[k].v = 0;
            v[k].shade = 7; v[k].fog = stream_fog(d1);
        }
        stream_emit_quad(v, tex1);
    }
}

static void stream_render_chunk(const mw_stream *s, const mw_stream_chunk *ch,
                                const mw_stream_record *chunk_rec,
                                s64 gcx, s64 gcz,
                                const mw_camera *cam, fx ox, fx oz,
                                int step, u32 tick, fx water_u, fx water_v)
{
    const fx cellw = (fx)(MW_CELL_UNITS << 16);
    int lx, lz;

    for (lz = 0; lz < MW_STREAM_CHUNK_CELLS; lz += step) {
        for (lx = 0; lx < MW_STREAM_CHUNK_CELLS; lx += step) {
            const mw_cell *c = &ch->cells[lz * MW_STREAM_CHUNK_CELLS + lx];
            fx wx0 = ox + (fx)lx * cellw;
            fx wz0 = oz + (fx)lz * cellw;
            fx wx1 = wx0 + (fx)step * cellw;
            fx wz1 = wz0 + (fx)step * cellw;
            fx cxw = (wx0 + wx1) / 2;
            fx czw = (wz0 + wz1) / 2;
            fx h00, h10, h11, h01;
            fx dist, fog, ymid;
            mw_vec3 view;
            mw_vertex v[4];
            int k;
            int cull;
            u8 sh[4];

            dist = fx_dist2d(cam->x, cam->z, cxw, czw);
            if (dist > MW_STREAM_FOG_END + FX(4))
                continue;

            h00 = stream_corner_h(ch, lx, lz);
            h10 = stream_corner_h(ch, lx + step, lz);
            h11 = stream_corner_h(ch, lx + step, lz + step);
            h01 = stream_corner_h(ch, lx, lz + step);
            ymid = (h00 + h11) / 2;

            view = mw_camera_view(cam, cxw, ymid, czw);
            cull = (view.z < FX_ONE);
            if (!cull) {
                fx side = view.z + (view.z >> 2);
                fx vert = (fx)(((s64)view.z * 100) / 128);
                if (fx_abs(view.x) > side + (fx)step * cellw)
                    cull = 1;
                if (fx_abs(view.y) > vert + FX(14))
                    cull = 1;
            }
            if (cull)
                continue;

            fog = stream_fog(dist);

            sh[0] = stream_corner_light(ch, lx, lz);
            sh[1] = stream_corner_light(ch, lx + step, lz);
            sh[2] = stream_corner_light(ch, lx + step, lz + step);
            sh[3] = stream_corner_light(ch, lx, lz + step);

            {
                fx u0 = mw_tex_uv(wx0);
                fx u1 = mw_tex_uv(wx1);
                fx v0 = mw_tex_uv(wz0);
                fx v1 = mw_tex_uv(wz1);

                v[0].x = wx0; v[0].y = h00; v[0].z = wz0; v[0].u = u0; v[0].v = v0;
                v[1].x = wx1; v[1].y = h10; v[1].z = wz0; v[1].u = u1; v[1].v = v0;
                v[2].x = wx1; v[2].y = h11; v[2].z = wz1; v[2].u = u1; v[2].v = v1;
                v[3].x = wx0; v[3].y = h01; v[3].z = wz1; v[3].u = u0; v[3].v = v1;

                for (k = 0; k < 4; ++k) {
                    v[k].shade = sh[k];
                    v[k].fog = fog;
                }
                stream_emit_quad(v, c->tex);
            }

            if (stream_block_water(ch, lx, lz, step)) {
                fx sea = MW_SEA_LEVEL;
                fx u0 = mw_tex_uv(wx0) + water_u;
                fx u1 = mw_tex_uv(wx1) + water_u;
                fx v0 = mw_tex_uv(wz0) + water_v;
                fx v1 = mw_tex_uv(wz1) + water_v;

                v[0].x = wx0; v[0].y = sea; v[0].z = wz0; v[0].u = u0; v[0].v = v0;
                v[1].x = wx1; v[1].y = sea; v[1].z = wz0; v[1].u = u1; v[1].v = v0;
                v[2].x = wx1; v[2].y = sea; v[2].z = wz1; v[2].u = u1; v[2].v = v1;
                v[3].x = wx0; v[3].y = sea; v[3].z = wz1; v[3].u = u0; v[3].v = v1;

                for (k = 0; k < 4; ++k) {
                    v[k].shade = 12;
                    v[k].fog = fog;
                }
                stream_emit_quad(v, MW_TEX_WATER);
            }
        }
    }

    if (step > 1)
        stream_emit_skirts(ch, cam, ox, oz);

    /* Props deterministicos del chunk (arboles, rocas, arbustos). */
    {
        int i;
        for (i = 0; i < ch->prop_count; ++i) {
            const mw_stream_prop *p = &ch->props[i];
            fx px = ox + (fx)((u32)p->lx << 8);
            fx pz = oz + (fx)((u32)p->lz << 8);
            fx py, d, sc;
            fx w, h;
            int tex;

            d = fx_dist2d(cam->x, cam->z, px, pz);
            if (d > MW_STREAM_FOG_END)
                continue;

            py = mw_stream_height_at(s, px, pz);
            sc = (fx)((s32)p->scale << 8);
            if (p->type == 1) {
                tex = MW_TEX_BOULDER;
                w = fx_mul(FX(1.6), sc);
                h = fx_mul(FX(1.0), sc);
            } else if (p->type == 2) {
                tex = MW_TEX_TREE;
                w = fx_mul(FX(1.3), sc);
                h = fx_mul(FX(1.7), sc);
            } else {
                tex = MW_TEX_TREE;
                w = fx_mul(FX(2.1), sc);
                h = fx_mul(FX(4.4), sc);
            }

            mw_render_billboard(px, py, pz, w, h, tex, p->shade,
                                stream_fog(d));
        }
    }

    /* Objetos persistentes: los recogidos no se vuelven a dibujar. */
    {
        const mw_stream_record *rec = chunk_rec;
        int i;

        for (i = 0; i < ch->item_count; ++i) {
            const mw_stream_item *it = &ch->items[i];
            fx px, pz, py, d;
            int tex, w, h;

            if (rec && (rec->item_mask & ((u32)1 << i)))
                continue;
            px = ox + (fx)((u32)it->lx << 8);
            pz = oz + (fx)((u32)it->lz << 8);
            d = fx_dist2d(cam->x, cam->z, px, pz);
            if (d > MW_STREAM_FOG_END || d < FX(1.2))
                continue;
            py = mw_stream_height_at(s, px, pz);
            tex = MW_TEX_CHEST;
            w = FX(0.9);
            h = FX(0.8);
            if (it->type == 1) {
                w = FX(0.6);
                h = FX(1.1);
            }
            mw_render_billboard(px, py, pz, w, h, tex,
                                it->shade, stream_fog(d));
        }

        for (i = 0; i < ch->npc_count; ++i) {
            const mw_stream_npc *npc = &ch->npcs[i];
            fx bx = ox + (fx)((u32)npc->lx << 8);
            fx bz = oz + (fx)((u32)npc->lz << 8);
            s32 a = (s32)(tick * 3u + npc->phase);
            fx px = bx + fx_mul(fx_sin(a), FX(2.2));
            fx pz = bz + fx_mul(fx_cos(a), FX(2.2));
            fx py, d;
            u8 shade = (u8)(10 + (npc->type & 3));

            if (rec && (rec->npc_mask & ((u32)1 << i)))
                shade = 14;
            d = fx_dist2d(cam->x, cam->z, px, pz);
            if (d > MW_STREAM_FOG_END || d < FX(2.5))
                continue;
            py = mw_stream_height_at(s, px, pz);
            if (py < FX(0.5)) {
                px = bx;
                pz = bz;
                py = mw_stream_height_at(s, px, pz);
            }
            mw_render_billboard(px, py, pz, FX(1.8), FX(1.9),
                                MW_TEX_NPC, shade, stream_fog(d));
        }

        for (i = 0; i < ch->enemy_count; ++i) {
            const mw_stream_enemy *en = &ch->enemies[i];
            fx bx = ox + (fx)((u32)en->lx << 8);
            fx bz = oz + (fx)((u32)en->lz << 8);
            s32 a = (s32)(tick * 2u + en->phase);
            fx px = bx + fx_mul(fx_sin(a), FX(3.0));
            fx pz = bz + fx_mul(fx_cos(a), FX(3.0));
            fx py, d;
            u8 shade = (u8)(7 + (en->type & 3));

            if (rec && (rec->enemy_mask & ((u32)1 << i)))
                continue;
            d = fx_dist2d(cam->x, cam->z, px, pz);
            if (d > MW_STREAM_FOG_END)
                continue;
            py = mw_stream_height_at(s, px, pz);
            if (py < FX(0.5)) {
                px = bx;
                pz = bz;
                py = mw_stream_height_at(s, px, pz);
            }
            mw_render_billboard(px, py, pz, FX(1.8), FX(2.0),
                                MW_TEX_ENEMY, shade, stream_fog(d));
        }
    }
}

static void stream_render_marks(const mw_stream *s, const mw_camera *cam)
{
    int i, j;

    for (i = 0; i < MW_STREAM_RECORDS; ++i) {
        const mw_stream_record *r = &s->records[i];
        fx ox, oz;

        if (!r->valid || r->mark_count == 0)
            continue;
        if (stream_abs64(r->cx - s->center_cx) > MW_STREAM_RADIUS ||
            stream_abs64(r->cz - s->center_cz) > MW_STREAM_RADIUS)
            continue;

        ox = stream_local_origin_x(s, r->cx);
        oz = stream_local_origin_z(s, r->cz);

        for (j = 0; j < r->mark_count; ++j) {
            fx px = ox + (fx)((u32)r->marks[j].x << 8);
            fx pz = oz + (fx)((u32)r->marks[j].z << 8);
            fx py, d;

            d = fx_dist2d(cam->x, cam->z, px, pz);
            if (d > MW_STREAM_FOG_END)
                continue;
            py = mw_stream_height_at(s, px, pz);
            mw_render_billboard(px, py, pz, FX(1.4), FX(3.4),
                                MW_TEX_BEACON, 15, stream_fog(d));
        }
    }
}

/*
 * Anillo de horizonte lejano: en el borde de la niebla se muestrea el terreno
 * global y se dibuja una banda vertical. Queda totalmente nevada (fog 15), de
 * modo que tapa el borde del mundo con el color de la niebla y no compite con
 * los chunks cercanos (que se dibujan despues y pasan el z-test).
 */
#define MW_HORIZON_SEGS 48

static void stream_render_horizon(const mw_stream *s, const mw_camera *cam)
{
    const fx radius = MW_STREAM_FOG_END;
    const fx bottom = MW_SEA_LEVEL - FX(24);
    int i;

    for (i = 0; i < MW_HORIZON_SEGS; ++i) {
        s32 a0 = (s32)((u32)i * (u32)MW_TURN / MW_HORIZON_SEGS);
        s32 a1 = (s32)((u32)(i + 1) * (u32)MW_TURN / MW_HORIZON_SEGS);
        fx lx0 = cam->x + fx_mul(fx_sin(a0), radius);
        fx lz0 = cam->z + fx_mul(fx_cos(a0), radius);
        fx lx1 = cam->x + fx_mul(fx_sin(a1), radius);
        fx lz1 = cam->z + fx_mul(fx_cos(a1), radius);
        fx h0 = mw_stream_sample_wide(mw_stream_global_x(s, lx0),
                                      mw_stream_global_z(s, lz0), s->seed);
        fx h1 = mw_stream_sample_wide(mw_stream_global_x(s, lx1),
                                      mw_stream_global_z(s, lz1), s->seed);
        fx y0 = (h0 < bottom) ? bottom : h0;
        fx y1 = (h1 < bottom) ? bottom : h1;
        mw_vertex v[4];
        int k;

        v[0].x = lx0; v[0].y = bottom; v[0].z = lz0; v[0].u = 0;     v[0].v = 0;
        v[1].x = lx1; v[1].y = bottom; v[1].z = lz1; v[1].u = FX(1); v[1].v = 0;
        v[2].x = lx1; v[2].y = y1;     v[2].z = lz1; v[2].u = FX(1); v[2].v = FX(1);
        v[3].x = lx0; v[3].y = y0;     v[3].z = lz0; v[3].u = 0;     v[3].v = FX(1);

        for (k = 0; k < 4; ++k) {
            v[k].shade = 8;
            v[k].fog = 15;
        }
        mw_render_tri(&v[0], &v[1], &v[2], MW_TEX_ROCK);
        mw_render_tri(&v[0], &v[2], &v[3], MW_TEX_ROCK);
    }
}

void mw_stream_render(const mw_stream *s, const mw_camera *cam, u32 tick)
{
    fx water_u = (fx)(((tick / 45) & 63) << 16);
    fx water_v = (fx)(((tick / 70) & 63) << 16);
    int i;

    stream_render_horizon(s, cam);

    for (i = 0; i < MW_STREAM_SLOTS; ++i) {
        const mw_stream_slot *sl = &s->slots[i];
        fx ox, oz, cxw, czw, d;
        mw_vec3 view;
        int step;

        if (!sl->valid)
            continue;

        /* Slots viejos de un origen anterior: se ignoran hasta que el LRU los
         * reutilice. Evita desbordar fx al calcular su origen local. */
        if (stream_abs64(sl->cx - s->base_cx) > MW_STREAM_RADIUS + 1 ||
            stream_abs64(sl->cz - s->base_cz) > MW_STREAM_RADIUS + 1)
            continue;

        ox = stream_local_origin_x(s, sl->cx);
        oz = stream_local_origin_z(s, sl->cz);
        cxw = ox + FX(MW_STREAM_CHUNK_UNITS / 2);
        czw = oz + FX(MW_STREAM_CHUNK_UNITS / 2);
        d = fx_dist2d(cam->x, cam->z, cxw, czw);

        if (d - FX(46) > MW_STREAM_FOG_END)
            continue;

        view = mw_camera_view(cam, cxw, FX(8), czw);
        if (view.z + FX(50) < FX_ONE)
            continue;
        if (fx_abs(view.x) - FX(48) > view.z + (view.z >> 2) + FX(48))
            continue;
        if (fx_abs(view.y) - FX(52) > fx_mul(view.z, FX(0.78)) + FX(52))
            continue;

        step = (d > MW_STREAM_LOD_DIST) ? 2 : 1;
        stream_render_chunk(s, &sl->chunk, stream_slot_record(s, sl),
                            sl->cx, sl->cz, cam, ox, oz,
                            step, tick, water_u, water_v);
    }

    stream_render_marks(s, cam);
}

/* ------------------------------------------------------------------------- */
/* Guardado / carga v3                                                       */
/* ------------------------------------------------------------------------- */
static void stream_put_header(u8 *p, u32 seed, u32 tick, fx y,
                              s32 yaw, s32 pitch, s64 gx, s64 gz,
                              u32 count, u32 extra_size, u32 payload_crc)
{
    memset(p, 0, MW_STREAM_HEADER_SIZE);
    stream_put_u32(p + 0, MW_STREAM_SAVE_MAGIC);
    stream_put_u16(p + 4, MW_STREAM_SAVE_VERSION);
    stream_put_u16(p + 6, MW_STREAM_HEADER_SIZE);
    stream_put_u32(p + 8, MW_STREAM_RECORD_SIZE);
    stream_put_u32(p + 12, seed);
    stream_put_u32(p + 16, tick);
    stream_put_u32(p + 20, (u32)y);
    stream_put_u32(p + 24, (u32)yaw);
    stream_put_u32(p + 28, (u32)pitch);
    stream_put_u64(p + 32, (u64)gx);
    stream_put_u64(p + 40, (u64)gz);
    stream_put_u32(p + 48, count);
    stream_put_u32(p + 52, count * MW_STREAM_RECORD_SIZE + extra_size);
    stream_put_u32(p + 56, payload_crc);
    stream_put_u32(p + 60, extra_size);
}

static void stream_put_record(u8 *p, const mw_stream_record *r)
{
    int i;

    memset(p, 0, MW_STREAM_RECORD_SIZE);
    stream_put_u64(p + 0, (u64)r->cx);
    stream_put_u64(p + 8, (u64)r->cz);
    stream_put_u32(p + 16, r->visits);
    p[20] = r->valid;
    p[21] = r->mark_count;
    stream_put_u16(p + 22, 0);
    stream_put_u32(p + 24, r->item_mask);
    stream_put_u32(p + 28, r->npc_mask);
    stream_put_u32(p + 32, r->enemy_mask);
    for (i = 0; i < MW_STREAM_MARKS; ++i) {
        int o = 36 + i * 6;
        stream_put_u16(p + o, r->marks[i].x);
        stream_put_u16(p + o + 2, r->marks[i].z);
        p[o + 4] = r->marks[i].type;
        p[o + 5] = r->marks[i].flags;
    }
}

static int stream_get_record(const u8 *p, mw_stream_record *r)
{
    int i;

    memset(r, 0, sizeof(*r));
    r->cx = (s64)stream_get_u64(p + 0);
    r->cz = (s64)stream_get_u64(p + 8);
    r->visits = stream_get_u32(p + 16);
    r->valid = p[20];
    r->mark_count = p[21];
    r->item_mask = stream_get_u32(p + 24);
    r->npc_mask = stream_get_u32(p + 28);
    r->enemy_mask = stream_get_u32(p + 32);
    for (i = 0; i < MW_STREAM_MARKS; ++i) {
        int o = 36 + i * 6;
        r->marks[i].x = stream_get_u16(p + o);
        r->marks[i].z = stream_get_u16(p + o + 2);
        r->marks[i].type = p[o + 4];
        r->marks[i].flags = p[o + 5];
    }

    if (!r->valid || r->mark_count > MW_STREAM_MARKS)
        return 0;
    if (r->cx < -MW_STREAM_COORD_LIMIT || r->cx > MW_STREAM_COORD_LIMIT ||
        r->cz < -MW_STREAM_COORD_LIMIT || r->cz > MW_STREAM_COORD_LIMIT)
        return 0;
    for (i = 0; i < r->mark_count; ++i) {
        if (r->marks[i].x >= (MW_STREAM_CHUNK_UNITS << 8) ||
            r->marks[i].z >= (MW_STREAM_CHUNK_UNITS << 8))
            return 0;
    }
    if (r->visits == 0)
        r->visits = 1;
    return 1;
}

static u32 stream_crc_update(u32 h, const u8 *data, size_t size)
{
    size_t i;
    for (i = 0; i < size; ++i) {
        h ^= data[i];
        h *= 16777619u;
    }
    return h;
}

int mw_stream_save_ext(const mw_stream *s, const mw_stream_pose *pose,
                       const void *extra, u32 extra_size, const char *path)
{
    u8 header[MW_STREAM_HEADER_SIZE];
    u8 rec[MW_STREAM_RECORD_SIZE];
    mw_file f;
    int i;
    u32 count = 0;
    u32 crc = 2166136261u;
    s64 gx, gz;

    if (!s || !pose || !path || extra_size > MW_STREAM_EXTRA_MAX)
        return 0;
    if (extra_size > 0 && !extra)
        return 0;

    for (i = 0; i < MW_STREAM_RECORDS; ++i)
        if (s->records[i].valid)
            count++;

    for (i = 0; i < MW_STREAM_RECORDS; ++i) {
        if (!s->records[i].valid)
            continue;
        stream_put_record(rec, &s->records[i]);
        crc = stream_crc_update(crc, rec, sizeof(rec));
    }
    if (extra_size > 0)
        crc = stream_crc_update(crc, (const u8 *)extra, extra_size);

    gx = mw_stream_global_x(s, pose->x);
    gz = mw_stream_global_z(s, pose->z);
    stream_put_header(header, s->seed, pose->tick, pose->y,
                      pose->yaw, pose->pitch, gx, gz, count, extra_size, crc);

    if (!mw_file_open_write(&f, path))
        return 0;
    if (mw_file_write(&f, header, sizeof(header)) != sizeof(header)) {
        mw_file_close(&f);
        return 0;
    }
    for (i = 0; i < MW_STREAM_RECORDS; ++i) {
        if (!s->records[i].valid)
            continue;
        stream_put_record(rec, &s->records[i]);
        if (mw_file_write(&f, rec, sizeof(rec)) != sizeof(rec)) {
            mw_file_close(&f);
            return 0;
        }
    }
    if (extra_size > 0) {
        if (mw_file_write(&f, extra, extra_size) != extra_size) {
            mw_file_close(&f);
            return 0;
        }
    }
    mw_file_close(&f);
    return 1;
}

int mw_stream_save(const mw_stream *s, const mw_stream_pose *pose,
                   const char *path)
{
    return mw_stream_save_ext(s, pose, MW_NULL, 0, path);
}

/* Buffer temporal compartido entre mw_stream_load_ext y mw_stream_load_mem
 * (evita duplicar 16 KB / 64 KB de BSS). */
static MW_EWRAM_BSS mw_stream_record g_stream_load_buf[MW_STREAM_RECORDS];

int mw_stream_load_ext(mw_stream *s, mw_stream_pose *pose,
                       void *extra, u32 extra_cap, u32 *extra_size,
                       const char *path)
{
    u8 header[MW_STREAM_HEADER_SIZE];
    u8 rec[MW_STREAM_RECORD_SIZE];
    mw_file f;
    u32 version, header_size, record_size, seed, tick, count, payload;
    u32 crc_header, crc = 2166136261u;
    u32 ext_size = 0;
    u32 i;
    s32 yaw, pitch;
    fx y;
    s64 gx, gz;

    if (extra_size)
        *extra_size = 0;
    if (!s || !pose || !path)
        return 0;

    if (!mw_file_open_read(&f, path))
        return 0;
    if (mw_file_read(&f, header, sizeof(header)) != sizeof(header)) {
        mw_file_close(&f);
        return 0;
    }
    if (stream_get_u32(header + 0) != MW_STREAM_SAVE_MAGIC) {
        mw_file_close(&f);
        return 0;
    }
    version = stream_get_u16(header + 4);
    header_size = stream_get_u16(header + 6);
    record_size = stream_get_u32(header + 8);
    seed = stream_get_u32(header + 12);
    tick = stream_get_u32(header + 16);
    y = (fx)stream_get_u32(header + 20);
    yaw = (s32)stream_get_u32(header + 24);
    pitch = (s32)stream_get_u32(header + 28);
    gx = (s64)stream_get_u64(header + 32);
    gz = (s64)stream_get_u64(header + 40);
    count = stream_get_u32(header + 48);
    payload = stream_get_u32(header + 52);
    crc_header = stream_get_u32(header + 56);
    ext_size = stream_get_u32(header + 60);

    if (version != MW_STREAM_SAVE_VERSION ||
        header_size != MW_STREAM_HEADER_SIZE ||
        record_size != MW_STREAM_RECORD_SIZE ||
        count > MW_STREAM_RECORDS ||
        ext_size > MW_STREAM_EXTRA_MAX ||
        payload != count * MW_STREAM_RECORD_SIZE + ext_size ||
        gx < -MW_STREAM_COORD_LIMIT || gx > MW_STREAM_COORD_LIMIT ||
        gz < -MW_STREAM_COORD_LIMIT || gz > MW_STREAM_COORD_LIMIT ||
        (ext_size > 0 && (!extra || extra_cap < ext_size))) {
        mw_file_close(&f);
        return 0;
    }

    memset(g_stream_load_buf, 0, sizeof(g_stream_load_buf));
    for (i = 0; i < count; ++i) {
        if (mw_file_read(&f, rec, sizeof(rec)) != sizeof(rec)) {
            mw_file_close(&f);
            return 0;
        }
        crc = stream_crc_update(crc, rec, sizeof(rec));
        if (!stream_get_record(rec, &g_stream_load_buf[i])) {
            mw_file_close(&f);
            return 0;
        }
    }
    if (ext_size > 0) {
        if (mw_file_read(&f, extra, ext_size) != ext_size) {
            mw_file_close(&f);
            return 0;
        }
        crc = stream_crc_update(crc, (const u8 *)extra, ext_size);
    }
    mw_file_close(&f);

    if (crc != crc_header)
        return 0;

    memset(s, 0, sizeof(*s));
    s->seed = seed;
    s->stamp = 1;
    s->base_cx = stream_floor_div64(gx, MW_STREAM_CHUNK_FIXED);
    s->base_cz = stream_floor_div64(gz, MW_STREAM_CHUNK_FIXED);
    s->center_cx = s->base_cx;
    s->center_cz = s->base_cz;
    memcpy(s->records, g_stream_load_buf, sizeof(g_stream_load_buf));

    pose->x = (fx)(gx - s->base_cx * MW_STREAM_CHUNK_FIXED);
    pose->y = y;
    pose->z = (fx)(gz - s->base_cz * MW_STREAM_CHUNK_FIXED);
    pose->yaw = yaw;
    pose->pitch = pitch;
    pose->tick = tick;

    s->center_cx = s->base_cx + mw_stream_chunk_coord(pose->x);
    s->center_cz = s->base_cz + mw_stream_chunk_coord(pose->z);
    if (extra_size)
        *extra_size = ext_size;
    return 1;
}

int mw_stream_load(mw_stream *s, mw_stream_pose *pose, const char *path)
{
    return mw_stream_load_ext(s, pose, MW_NULL, 0, MW_NULL, path);
}

static int stream_record_dirty(const mw_stream_record *r)
{
    return r->valid && (r->mark_count > 0 || r->item_mask != 0 ||
                        r->npc_mask != 0 || r->enemy_mask != 0);
}

u32 mw_stream_save_mem(const mw_stream *s, const mw_stream_pose *pose,
                       const void *extra, u32 extra_size,
                       u8 *out_buf, u32 out_cap)
{
    u8 rec[MW_STREAM_RECORD_SIZE];
    int i;
    u32 count = 0;
    u32 total;
    u32 off = MW_STREAM_HEADER_SIZE;
    u32 crc = 2166136261u;
    s64 gx, gz;

    if (!s || !pose || !out_buf || out_cap < MW_STREAM_HEADER_SIZE)
        return 0;
    if (extra_size > MW_STREAM_EXTRA_MAX)
        return 0;
    if (extra_size > 0 && !extra)
        return 0;

    for (i = 0; i < MW_STREAM_RECORDS; ++i) {
        if (stream_record_dirty(&s->records[i]))
            count++;
    }

    if ((u64)MW_STREAM_HEADER_SIZE + (u64)count * MW_STREAM_RECORD_SIZE +
        (u64)extra_size > (u64)out_cap)
        return 0;

    for (i = 0; i < MW_STREAM_RECORDS; ++i) {
        if (!stream_record_dirty(&s->records[i]))
            continue;
        stream_put_record(rec, &s->records[i]);
        memcpy(out_buf + off, rec, MW_STREAM_RECORD_SIZE);
        crc = stream_crc_update(crc, rec, MW_STREAM_RECORD_SIZE);
        off += MW_STREAM_RECORD_SIZE;
    }
    if (extra_size > 0) {
        memcpy(out_buf + off, extra, extra_size);
        crc = stream_crc_update(crc, (const u8 *)extra, extra_size);
        off += extra_size;
    }

    gx = mw_stream_global_x(s, pose->x);
    gz = mw_stream_global_z(s, pose->z);
    stream_put_header(out_buf, s->seed, pose->tick, pose->y,
                      pose->yaw, pose->pitch, gx, gz, count, extra_size, crc);
    total = off;
    return total;
}

int mw_stream_load_mem(mw_stream *s, mw_stream_pose *pose,
                       void *extra, u32 extra_cap, u32 *extra_size,
                       const u8 *in_buf, u32 in_size)
{
    u16 version, header_size;
    u32 rec_size, seed, tick, count, payload_size, payload_crc, xsize;
    fx y;
    s32 yaw, pitch;
    s64 gx, gz, base_cx, base_cz;
    u32 crc = 2166136261u;
    u32 off;
    u32 i;

    if (extra_size)
        *extra_size = 0;
    if (!s || !pose || !in_buf || in_size < MW_STREAM_HEADER_SIZE)
        return 0;
    if (stream_get_u32(in_buf + 0) != MW_STREAM_SAVE_MAGIC)
        return 0;

    version = stream_get_u16(in_buf + 4);
    header_size = stream_get_u16(in_buf + 6);
    rec_size = stream_get_u32(in_buf + 8);
    seed = stream_get_u32(in_buf + 12);
    tick = stream_get_u32(in_buf + 16);
    y = (fx)stream_get_u32(in_buf + 20);
    yaw = (s32)stream_get_u32(in_buf + 24);
    pitch = (s32)stream_get_u32(in_buf + 28);
    gx = (s64)stream_get_u64(in_buf + 32);
    gz = (s64)stream_get_u64(in_buf + 40);
    count = stream_get_u32(in_buf + 48);
    payload_size = stream_get_u32(in_buf + 52);
    payload_crc = stream_get_u32(in_buf + 56);
    xsize = stream_get_u32(in_buf + 60);

    if (version != MW_STREAM_SAVE_VERSION ||
        header_size != MW_STREAM_HEADER_SIZE ||
        rec_size != MW_STREAM_RECORD_SIZE ||
        count > MW_STREAM_RECORDS ||
        xsize > MW_STREAM_EXTRA_MAX)
        return 0;
    if (payload_size != count * MW_STREAM_RECORD_SIZE + xsize)
        return 0;
    if (header_size + payload_size > in_size)
        return 0;
    if (xsize > 0 && (!extra || xsize > extra_cap))
        return 0;

    off = MW_STREAM_HEADER_SIZE;
    for (i = 0; i < count; ++i) {
        if (!stream_get_record(in_buf + off, &g_stream_load_buf[i]))
            return 0;
        crc = stream_crc_update(crc, in_buf + off, MW_STREAM_RECORD_SIZE);
        off += MW_STREAM_RECORD_SIZE;
    }
    if (xsize > 0)
        crc = stream_crc_update(crc, in_buf + off, xsize);
    if (crc != payload_crc)
        return 0;

    mw_stream_init(s, seed);
    for (i = 0; i < count; ++i)
        s->records[i] = g_stream_load_buf[i];

    base_cx = stream_floor_div64(gx, MW_STREAM_CHUNK_FIXED);
    base_cz = stream_floor_div64(gz, MW_STREAM_CHUNK_FIXED);
    s->base_cx = base_cx;
    s->base_cz = base_cz;
    pose->x = (fx)(gx - base_cx * MW_STREAM_CHUNK_FIXED);
    pose->z = (fx)(gz - base_cz * MW_STREAM_CHUNK_FIXED);
    pose->y = y;
    pose->yaw = yaw;
    pose->pitch = pitch;
    pose->tick = tick;

    if (xsize > 0) {
        memcpy(extra, in_buf + off, xsize);
        if (extra_size)
            *extra_size = xsize;
    }
    return 1;
}

