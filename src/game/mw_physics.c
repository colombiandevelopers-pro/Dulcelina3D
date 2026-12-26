/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_physics.c - Movimiento del jugador en punto fijo.
 *
 * La altura del terreno se consulta mediante un callback, de modo que el
 * mismo controlador sirve para el mundo fijo y para el mundo con streaming.
 */
#include "mw_physics.h"
#include "mw_config.h"

typedef struct {
    const mw_world *world;
} world_ground_ctx;

static fx world_ground(void *ctx, fx x, fx z)
{
    world_ground_ctx *c = (world_ground_ctx *)ctx;
    return mw_world_height_at(c->world, x, z);
}

void mw_player_spawn_ground(mw_player *p, mw_ground_fn ground, void *ctx,
                            fx x, fx z)
{
    p->x = x;
    p->z = z;
    p->y = ground(ctx, x, z);
    if (p->y < MW_SEA_LEVEL)
        p->y = MW_SEA_LEVEL;
    p->vy = 0;
    p->on_ground = 1;
    p->airborne = 0;
}

void mw_player_spawn(mw_player *p, const mw_world *w, fx x, fx z)
{
    world_ground_ctx ctx;

    ctx.world = w;
    mw_player_spawn_ground(p, world_ground, &ctx, x, z);
}

void mw_player_update_ground(mw_player *p, const mw_input *in, s32 yaw,
                             fx dt, mw_ground_fn ground, void *ctx)
{
    fx fwd = 0, str = 0;
    fx sy, cy, speed, step;
    fx nx, nz, g, ng;

    if (in->held & ((u32)1 << MW_ACT_FORWARD)) fwd += FX_ONE;
    if (in->held & ((u32)1 << MW_ACT_BACK))    fwd -= FX_ONE;
    if (in->held & ((u32)1 << MW_ACT_RIGHT))   str += FX_ONE;
    if (in->held & ((u32)1 << MW_ACT_LEFT))    str -= FX_ONE;

    speed = (in->held & ((u32)1 << MW_ACT_RUN)) ? MW_RUN_SPEED
                                                : MW_WALK_SPEED;
    step = fx_mul(speed, dt);

    if (fwd != 0 && str != 0)
        step = fx_mul(step, FX(0.7071));

    sy = fx_sin(yaw);
    cy = fx_cos(yaw);

    nx = p->x + fx_mul(step, fx_mul(sy, fwd) + fx_mul(cy, str));
    nz = p->z + fx_mul(step, fx_mul(cy, fwd) - fx_mul(sy, str));

    g = ground(ctx, p->x, p->z);
    ng = ground(ctx, nx, nz);

    /* Bloquear el paso a agua profunda / borde del mundo. */
    if (!(ng < MW_SEA_LEVEL - FX(0.4) &&
          g >= MW_SEA_LEVEL - FX(0.4))) {
        p->x = nx;
        p->z = nz;
        g = ng;
    }

    if ((in->pressed & ((u32)1 << MW_ACT_JUMP)) && p->on_ground) {
        p->vy = MW_JUMP_SPEED;
        p->airborne = 1;
        p->on_ground = 0;
    }

    if (p->airborne) {
        p->vy -= fx_mul(MW_GRAVITY, dt);
        p->y += fx_mul(p->vy, dt);
        if (p->y <= g) {
            p->y = g;
            p->vy = 0;
            p->airborne = 0;
            p->on_ground = 1;
        } else {
            p->on_ground = 0;
        }
    } else {
        p->y = g;
        p->vy = 0;
        p->on_ground = 1;
    }
}

void mw_player_update(mw_player *p, const mw_input *in, s32 yaw,
                      fx dt, const mw_world *w)
{
    world_ground_ctx ctx;

    ctx.world = w;
    mw_player_update_ground(p, in, yaw, dt, world_ground, &ctx);
}
