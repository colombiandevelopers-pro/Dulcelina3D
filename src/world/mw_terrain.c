/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_terrain.c - Generacion procedural y render del mundo de celdas.
 */
#include "mw_terrain.h"
#include "mw_noise.h"
#include "mw_palette.h"
#include "mw_render.h"

#include <string.h>

/* ------------------------------------------------------------------------- */
/* Acceso a celdas                                                           */
/* ------------------------------------------------------------------------- */
static mw_cell *cell_at(mw_world *w, int cx, int cz)
{
    int ci, li;
    if (cx < 0 || cz < 0 || cx >= MW_WORLD_CELLS || cz >= MW_WORLD_CELLS)
        return MW_NULL;
    ci = (cz / MW_CHUNK_CELLS) * MW_CHUNKS_X + (cx / MW_CHUNK_CELLS);
    li = (cz % MW_CHUNK_CELLS) * MW_CHUNK_CELLS + (cx % MW_CHUNK_CELLS);
    return &w->chunks[ci].cells[li];
}

static const mw_cell *cell_at_const(const mw_world *w, int cx, int cz)
{
    return cell_at((mw_world *)w, cx, cz);
}

/* ------------------------------------------------------------------------- */
/* Generacion procedural                                                     */
/* ------------------------------------------------------------------------- */
fx mw_terrain_sample(fx wx, fx wz, u32 seed)
{
    fx dist = fx_dist2d(0, 0, wx, wz);
#if MW_PLATFORM_TINY_MEM
    fx radius = FX(MW_WORLD_HALF - 4);
    fx fade = FX(10);
#else
    fx radius = FX(84);
    fx fade = FX(26);
#endif
    fx mask = FX_ONE;
    fx n1, n2, h;

    if (dist >= radius)
        mask = 0;
    else if (dist > radius - fade)
        mask = fx_div(radius - dist, fade);

    n1 = mw_fbm2(fx_div(wx, FX(28)), fx_div(wz, FX(28)), 4, seed);
    n2 = mw_noise2(fx_div(wx, FX(9)), fx_div(wz, FX(9)), seed ^ 0x9E3779B9u);

    /* Continente: el ruido se centra bajo 0 para que haya mar alrededor. */
    h = fx_mul(n1 - FX(0.42), FX(32));
    h += fx_mul(n2 - FX_HALF, FX(3));
    h = fx_mul(h, mask);

    if (h > FX(38)) h = FX(38);
    if (h < FX(-24)) h = FX(-24);
    return h;
}

void mw_world_generate(mw_world *w, u32 seed)
{
    s16 top_row[MW_WORLD_CELLS + 1];
    s16 bot_row[MW_WORLD_CELLS + 1];
    int gx, cx, cz, c;

    memset(w, 0, sizeof(*w));
    w->seed = seed;

    /* Precalcula cada vertice de la rejilla una sola vez (4x menos trabajo
       y resultado bit-identico). */
    for (gx = 0; gx <= MW_WORLD_CELLS; ++gx) {
        fx wx = MW_WORLD_ORIGIN + (fx)(gx * (MW_CELL_UNITS << 16));
        fx wz = MW_WORLD_ORIGIN;
        top_row[gx] = (s16)(mw_terrain_sample(wx, wz, seed) >> 8);
    }

    for (cz = 0; cz < MW_WORLD_CELLS; ++cz) {
        fx wz = MW_WORLD_ORIGIN + (fx)((cz + 1) * (MW_CELL_UNITS << 16));
        for (gx = 0; gx <= MW_WORLD_CELLS; ++gx) {
            fx wx = MW_WORLD_ORIGIN + (fx)(gx * (MW_CELL_UNITS << 16));
            bot_row[gx] = (s16)(mw_terrain_sample(wx, wz, seed) >> 8);
        }

        for (cx = 0; cx < MW_WORLD_CELLS; ++cx) {
            mw_cell *cell = cell_at(w, cx, cz);
            int minh = 32000, maxh = -32000;
            int sum = 0;

            cell->h[0] = top_row[cx];
            cell->h[1] = top_row[cx + 1];
            cell->h[2] = bot_row[cx + 1];
            cell->h[3] = bot_row[cx];

            for (c = 0; c < 4; ++c) {
                if (cell->h[c] < minh) minh = cell->h[c];
                if (cell->h[c] > maxh) maxh = cell->h[c];
                sum += cell->h[c];
            }

            {
                int avg8 = sum / 4;
                int slope = (maxh - minh) >> 8;      /* unidades */
                fx avg = (fx)(avg8 << 8);
                int base;
                u8 tex;

                if (slope > 7)
                    tex = MW_TEX_ROCK;
                else if (avg < FX(1.4))
                    tex = MW_TEX_SAND;
                else if (avg < FX(11))
                    tex = MW_TEX_GRASS;
                else
                    tex = MW_TEX_ROCK;

                cell->tex = tex;
                cell->flags = (u8)(minh < 0 ? MW_CELL_WATER : 0);

                base = 15 - (slope > 8 ? 4 : slope / 2);
                for (c = 0; c < 4; ++c) {
                    int l = base;
                    if (cell->h[c] > avg8) l += 1;
                    else if (cell->h[c] < avg8) l -= 1;
                    if (l < 6) l = 6;
                    if (l > 15) l = 15;
                    cell->light[c] = (u8)l;
                }
            }

            w->chunks[(cz / MW_CHUNK_CELLS) * MW_CHUNKS_X +
                      (cx / MW_CHUNK_CELLS)].loaded = 1;
        }
        memcpy(top_row, bot_row, sizeof(top_row));
    }
}


fx mw_world_vertex_height(const mw_world *w, int gx, int gz)
{
    int cx, cz, corner;
    const mw_cell *cell;

    if (gx < 0) gx = 0;
    if (gz < 0) gz = 0;
    if (gx > MW_WORLD_CELLS) gx = MW_WORLD_CELLS;
    if (gz > MW_WORLD_CELLS) gz = MW_WORLD_CELLS;

    cx = (gx < MW_WORLD_CELLS) ? gx : MW_WORLD_CELLS - 1;
    cz = (gz < MW_WORLD_CELLS) ? gz : MW_WORLD_CELLS - 1;
    corner = ((gx > cx) ? 1 : 0) + ((gz > cz) ? 2 : 0);

    cell = cell_at_const(w, cx, cz);
    if (!cell)
        return 0;
    return (fx)((s32)cell->h[corner] << 8);
}

fx mw_world_height_at(const mw_world *w, fx x, fx z)
{
    fx lx, lz;
    int cx, cz;
    const mw_cell *cell;
    fx h00, h10, h01, h11, a, b;

    cx = (int)((x - MW_WORLD_ORIGIN) >> 17);
    cz = (int)((z - MW_WORLD_ORIGIN) >> 17);

    if (cx < 0 || cz < 0 || cx >= MW_WORLD_CELLS || cz >= MW_WORLD_CELLS)
        return FX(-6);

    lx = (fx)(((x - MW_WORLD_ORIGIN) & (fx)((MW_CELL_UNITS << 16) - 1)) >> 1);
    lz = (fx)(((z - MW_WORLD_ORIGIN) & (fx)((MW_CELL_UNITS << 16) - 1)) >> 1);

    cell = cell_at_const(w, cx, cz);
    if (!cell)
        return FX(-6);

    h00 = (fx)((s32)cell->h[0] << 8);
    h10 = (fx)((s32)cell->h[1] << 8);
    h01 = (fx)((s32)cell->h[3] << 8);
    h11 = (fx)((s32)cell->h[2] << 8);

    a = fx_lerp(h00, h10, lx);
    b = fx_lerp(h01, h11, lx);
    return fx_lerp(a, b, lz);
}

int mw_world_is_water(const mw_world *w, fx x, fx z)
{
    return mw_world_height_at(w, x, z) < MW_SEA_LEVEL;
}

/* ------------------------------------------------------------------------- */
/* Render                                                                    */
/* ------------------------------------------------------------------------- */
static u8 fog_from_dist(fx d)
{
    fx t;
    int f;

    if (d <= MW_FOG_START)
        return 0;
    if (d >= MW_FOG_END)
        return 15;

    t = fx_div(d - MW_FOG_START, MW_FOG_END - MW_FOG_START);
    /* Curva cuadratica: despeja el primer plano y concentra la niebla
       en el horizonte (ademas de ocultar el borde de los chunks). */
    t = fx_mul(t, t);
    f = fx_to_int(fx_mul(t, FX(15)));
    if (f < 0) f = 0;
    if (f > 15) f = 15;
    return (u8)f;
}

static void emit_quad(mw_vertex *v, int tex)
{
    mw_render_tri(&v[0], &v[1], &v[2], tex);
    mw_render_tri(&v[0], &v[2], &v[3], tex);
}

void mw_terrain_render(const mw_world *w, const mw_camera *cam, u32 tick)
{
    int ccx = (int)((cam->x - MW_WORLD_ORIGIN) >> 17);
    int ccz = (int)((cam->z - MW_WORLD_ORIGIN) >> 17);
    int cx, cz;
    fx water_u = (fx)(((tick / 45) & 63) << 16);
    fx water_v = (fx)(((tick / 70) & 63) << 16);

    for (cz = ccz - MW_RENDER_RADIUS; cz <= ccz + MW_RENDER_RADIUS; ++cz) {
        for (cx = ccx - MW_RENDER_RADIUS; cx <= ccx + MW_RENDER_RADIUS; ++cx) {
            const mw_cell *cell;
            fx wx0, wz0, wx1, wz1;
            fx cxw, czw;
            fx dist, fog;
            mw_vec3 view;
            fx h[4];
            int c;
            int minh, maxh, avg8;
            int shade[4];
            mw_vertex v[4];

            if (cx < 0 || cz < 0 || cx >= MW_WORLD_CELLS || cz >= MW_WORLD_CELLS)
                continue;

            wx0 = MW_WORLD_ORIGIN + (fx)(cx * (MW_CELL_UNITS << 16));
            wz0 = MW_WORLD_ORIGIN + (fx)(cz * (MW_CELL_UNITS << 16));
            wx1 = wx0 + (MW_CELL_UNITS << 16);
            wz1 = wz0 + (MW_CELL_UNITS << 16);

            cxw = wx0 + (MW_CELL_UNITS << 15);
            czw = wz0 + (MW_CELL_UNITS << 15);

            cell = cell_at_const(w, cx, cz);
            if (!cell)
                continue;

            /* Culling: frustum + distancia de niebla (compara d^2 antes de sqrt). */
            {
                s64 d2 = fx_dist2d_sq(cam->x, cam->z, cxw, czw);
                s64 lim = (s64)(MW_FOG_END + FX(4));
                if (d2 > ((lim * lim) >> 16))
                    continue;
                dist = fx_sqrt_d2(d2);
            }

            view = mw_camera_view(cam, cxw, (fx)((s32)cell->h[0] << 8), czw);
            if (view.z < FX_ONE)
                continue;
            {
                fx side = view.z + (view.z >> 2);       /* 1.25 z */
                fx vert = (fx)(((s64)view.z * 100) / 128);
                if (fx_abs(view.x) > side + FX(4))
                    continue;
                if (fx_abs(view.y) > vert + FX(14))
                    continue;
            }

            minh = 32000;
            maxh = -32000;
            avg8 = 0;
            for (c = 0; c < 4; ++c) {
                h[c] = (fx)((s32)cell->h[c] << 8);
                if (cell->h[c] < minh) minh = cell->h[c];
                if (cell->h[c] > maxh) maxh = cell->h[c];
                avg8 += cell->h[c];
            }
            avg8 /= 4;

            fog = fog_from_dist(dist);

            {
                int slope = (maxh - minh) >> 8;
                int base = 15 - (slope > 8 ? 4 : slope / 2);
                for (c = 0; c < 4; ++c) {
                    int s = base;
                    if (cell->h[c] > avg8) s += 1;
                    else if (cell->h[c] < avg8) s -= 1;
                    if (s < 5) s = 5;
                    if (s > 15) s = 15;
                    shade[c] = s;
                }
            }

            /* Terreno (2 triangulos por celda). */
            {
                fx u0 = mw_tex_uv(wx0);
                fx u1 = mw_tex_uv(wx1);
                fx v0 = mw_tex_uv(wz0);
                fx v1 = mw_tex_uv(wz1);

                v[0].x = wx0; v[0].y = h[0]; v[0].z = wz0; v[0].u = u0; v[0].v = v0;
                v[1].x = wx1; v[1].y = h[1]; v[1].z = wz0; v[1].u = u1; v[1].v = v0;
                v[2].x = wx1; v[2].y = h[2]; v[2].z = wz1; v[2].u = u1; v[2].v = v1;
                v[3].x = wx0; v[3].y = h[3]; v[3].z = wz1; v[3].u = u0; v[3].v = v1;

                for (c = 0; c < 4; ++c) {
                    v[c].shade = (u8)shade[c];
                    v[c].fog = fog;
                }

                emit_quad(v, cell->tex);
            }

            /* Mar: plano en y = 0 con UV animadas. */
            if (minh < 0) {
                fx sea = MW_SEA_LEVEL;
                fx u0 = mw_tex_uv(wx0) + water_u;
                fx u1 = mw_tex_uv(wx1) + water_u;
                fx v0 = mw_tex_uv(wz0) + water_v;
                fx v1 = mw_tex_uv(wz1) + water_v;

                v[0].x = wx0; v[0].y = sea; v[0].z = wz0; v[0].u = u0; v[0].v = v0;
                v[1].x = wx1; v[1].y = sea; v[1].z = wz0; v[1].u = u1; v[1].v = v0;
                v[2].x = wx1; v[2].y = sea; v[2].z = wz1; v[2].u = u1; v[2].v = v1;
                v[3].x = wx0; v[3].y = sea; v[3].z = wz1; v[3].u = u0; v[3].v = v1;

                for (c = 0; c < 4; ++c) {
                    v[c].shade = 12;
                    v[c].fog = fog;
                }

                emit_quad(v, MW_TEX_WATER);
            }
        }
    }
}
