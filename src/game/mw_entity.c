/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_entity.c - Render de entidades billboard con niebla.
 */
#include "mw_entity.h"

#include <string.h>

void mw_entity_pool_init(mw_entity_pool *pool)
{
    memset(pool, 0, sizeof(*pool));
}

int mw_entity_spawn(mw_entity_pool *pool, u8 type, u8 tex,
                    fx x, fx y, fx z, fx w, fx h, u8 shade)
{
    mw_entity *e;
    if (pool->count >= MW_MAX_ENTITIES)
        return -1;
    e = &pool->items[pool->count++];
    e->x = x; e->y = y; e->z = z;
    e->w = w; e->h = h;
    e->type = type;
    e->tex = tex;
    e->shade = shade;
    e->active = 1;
    return pool->count - 1;
}

static u8 fog_for(const mw_camera *cam, fx x, fx z)
{
    fx d = fx_dist2d(cam->x, cam->z, x, z);
    if (d <= MW_FOG_START)
        return 0;
    if (d >= MW_FOG_END)
        return 15;
    return (u8)fx_to_int(fx_mul(fx_div(d - MW_FOG_START,
                                       MW_FOG_END - MW_FOG_START), FX(15)));
}

void mw_entity_render(const mw_entity_pool *pool, const mw_camera *cam,
                      fx max_dist)
{
    int i;
    for (i = 0; i < pool->count; ++i) {
        const mw_entity *e = &pool->items[i];
        fx d;
        mw_vec3 v;
        u8 fog;

        if (!e->active || e->type == MW_ENT_NONE)
            continue;

        d = fx_dist2d(cam->x, cam->z, e->x, e->z);
        if (d > max_dist)
            continue;

        v = mw_camera_view(cam, e->x, e->y + e->h / 2, e->z);
        if (v.z < FX_ONE)
            continue;
        if (fx_abs(v.x) > v.z + (v.z >> 2) + e->w)
            continue;

        fog = fog_for(cam, e->x, e->z);
        mw_render_billboard(e->x, e->y, e->z, e->w, e->h,
                            e->tex, e->shade, fog);
    }
}
