/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_app_map.c - Automapa de chunks alrededor del jugador (estilo Daggerfall).
 */
#include "mw_app_map.h"
#include "mw_render.h"
#include "mw_font.h"
#include "mw_palette.h"
#include "mw_config.h"

#include <stdio.h>

void mw_app_map_draw(const mw_stream *stream, fx wx, fx wz,
                     int town_ready, const mw_town *town)
{
    const int gw = 17, gh = 11, cell = 8;
    const int px = (MW_SCREEN_W - gw * cell) / 2;   /* 92 */
    const int py = 66;
    s32 ccx = mw_stream_chunk_coord(wx);
    s32 ccz = mw_stream_chunk_coord(wz);
    s64 gccx = mw_stream_base_cx(stream) + ccx;
    s64 gccz = mw_stream_base_cz(stream) + ccz;
    char buf[80];
    int x, y;

    /* Panel y borde. */
    mw_fb_rect(px - 6, py - 16, gw * cell + 12, gh * cell + 28, 0);
    mw_fb_rect(px - 6, py - 16, gw * cell + 12, 1, MW_PAL_GRAY(11));
    mw_fb_rect(px - 6, py + gh * cell + 11, gw * cell + 12, 1,
               MW_PAL_GRAY(11));
    mw_fb_rect(px - 6, py - 16, 1, gh * cell + 28, MW_PAL_GRAY(11));
    mw_fb_rect(px + gw * cell + 5, py - 16, 1, gh * cell + 28,
               MW_PAL_GRAY(11));

    snprintf(buf, sizeof(buf), "MAPA  CHUNK %ld,%ld",
             (long)gccx, (long)gccz);
    mw_font_draw(px - 4, py - 13, buf, MW_PAL_WHITE);

    for (y = 0; y < gh; ++y) {
        for (x = 0; x < gw; ++x) {
            s64 cx = gccx + (x - gw / 2);
            s64 cz = gccz + (y - gh / 2);
            const mw_stream_record *rec =
                mw_stream_record_find(stream, cx, cz);
            int mx = px + x * cell;
            int my = py + y * cell;

            if (rec && rec->valid) {
                int sh = 5 + (int)(rec->visits < 5 ? rec->visits : 5);
                mw_fb_rect(mx + 1, my + 1, cell - 2, cell - 2,
                           MW_PAL_GRAY((u8)sh));
                if (rec->mark_count > 0)
                    mw_fb_rect(mx + 2, my + 2, cell - 4, cell - 4,
                               MW_PAL_RAMP(MW_HUE_ORANGE, 12));
                if (rec->item_mask || rec->npc_mask)
                    mw_fb_rect(mx + cell - 4, my + 2, 2, 2,
                               MW_PAL_RAMP(MW_HUE_TEAL, 13));
            } else {
                mw_fb_rect(mx + 3, my + 3, 2, 2, MW_PAL_GRAY(3));
            }
        }
    }

    /* Chunk actual: marco blanco. */
    {
        int mx = px + (gw / 2) * cell;
        int my = py + (gh / 2) * cell;
        mw_fb_rect(mx, my, cell, 1, MW_PAL_WHITE);
        mw_fb_rect(mx, my + cell - 1, cell, 1, MW_PAL_WHITE);
        mw_fb_rect(mx, my, 1, cell, MW_PAL_WHITE);
        mw_fb_rect(mx + cell - 1, my, 1, cell, MW_PAL_WHITE);
    }

    /* Poblado: marcador en el chunk de la plaza. */
    if (town_ready && town) {
        s64 tcx = town->center.x >> MW_STREAM_CHUNK_SHIFT;
        s64 tcz = town->center.z >> MW_STREAM_CHUNK_SHIFT;
        s64 dx = tcx - gccx;
        s64 dz = tcz - gccz;
        if (dx >= -gw / 2 && dx <= gw / 2 &&
            dz >= -gh / 2 && dz <= gh / 2) {
            int mx = px + (int)(dx + gw / 2) * cell;
            int my = py + (int)(dz + gh / 2) * cell;
            mw_fb_rect(mx + 2, my + 2, cell - 4, cell - 4,
                       MW_PAL_RAMP(MW_HUE_SAND, 14));
        }
    }

    /* Posicion del jugador dentro de su chunk. */
    {
        fx ox = mw_stream_chunk_origin_x(ccx);
        fx oz = mw_stream_chunk_origin_z(ccz);
        int lx = (int)((wx - ox) >> 16);
        int lz = (int)((wz - oz) >> 16);
        int mx, my;

        if (lx < 0) lx = 0;
        if (lx > 63) lx = 63;
        if (lz < 0) lz = 0;
        if (lz > 63) lz = 63;

        mx = px + (gw / 2) * cell + (lx * cell) / 64;
        my = py + (gh / 2) * cell + (lz * cell) / 64;
        mw_fb_rect(mx - 1, my - 1, 3, 3, MW_PAL_WHITE);
    }

    snprintf(buf, sizeof(buf), "VISITADOS %d  BALIZAS %d  OBJETOS %d",
             mw_stream_visited(stream), mw_stream_mark_count(stream),
             mw_stream_collected_items(stream));
    mw_font_draw(px - 4, py + gh * cell + 4, buf, MW_PAL_GRAY(13));
}
