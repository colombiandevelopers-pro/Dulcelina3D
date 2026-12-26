/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_interior.c - Habitación interior con portal y mercader.
 */
#include "mw_interior.h"
#include "mw_texture.h"

#include <string.h>

void mw_interior_build(mw_interior *in, int kind)
{
    mw_sector *s;
    int i;

    memset(in, 0, sizeof(*in));
    in->kind = kind;
    in->merchant_x = 0;
    in->merchant_z = FX(-2.5);
    in->exit_x = 0;
    in->exit_z = FX(5.2);

    mw_portal_world_init(&in->pw);
    in->pw.sector_count = 1;
    s = &in->pw.sectors[0];
    s->minx = MW_INTERIOR_MINX;
    s->miny = MW_INTERIOR_FLOOR;
    s->minz = MW_INTERIOR_MINZ;
    s->maxx = MW_INTERIOR_MAXX;
    s->maxy = FX(4.5);
    s->maxz = MW_INTERIOR_MAXZ;
    s->tex_floor = MW_TEX_FLOOR;
    s->tex_ceil = MW_TEX_CEIL;
    s->tex_wall[MW_WALL_NX] = MW_TEX_WALL_A;
    s->tex_wall[MW_WALL_PX] = MW_TEX_WALL_A;
    s->tex_wall[MW_WALL_NZ] = MW_TEX_WALL_B;
    s->tex_wall[MW_WALL_PZ] = MW_TEX_WALL_B;
    for (i = 0; i < 4; ++i)
        s->portal[i] = -1;

    in->built = 1;
}

void mw_interior_render(const mw_interior *in, const mw_camera *cam)
{
    if (!in->built)
        return;

    mw_portal_world_render(&in->pw, cam);
    mw_render_set_region(MW_NULL);
    mw_render_billboard(in->merchant_x, 0, in->merchant_z,
                        FX(1.8), FX(2.0), MW_TEX_NPC, 12, 0);
    mw_render_billboard(in->exit_x, 0, in->exit_z,
                        FX(1.8), FX(2.6), MW_TEX_WALL_B, 10, 0);
}

int mw_interior_near_merchant(const mw_interior *in, fx x, fx z)
{
    return fx_dist2d(x, z, in->merchant_x, in->merchant_z) < FX(2.5);
}

int mw_interior_near_exit(const mw_interior *in, fx x, fx z)
{
    return fx_dist2d(x, z, in->exit_x, in->exit_z) < FX(2.5);
}
