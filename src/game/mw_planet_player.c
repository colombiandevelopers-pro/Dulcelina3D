/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_planet_player.c - Movimiento esferico en punto fijo.
 */
#include "mw_planet_player.h"
#include "mw_config.h"

/* Altura de apoyo: terreno, o superficie del mar si el terreno queda debajo. */
static fx surface_height(const mw_planet *planet, mw_vec3 dir)
{
    fx r = mw_planet_radius_at(planet, dir);
    fx sea = planet->radius + planet->sea;

    return (r < sea) ? sea : r;
}

static mw_vec3 tangent_from(mw_vec3 up)
{
    mw_vec3 ref = mw_vec3_make(0, 0, FX_ONE);
    mw_vec3 t = mw_vec3_cross(up, ref);

    if (mw_vec3_length(t) < FX(0.1))
        t = mw_vec3_cross(up, mw_vec3_make(FX_ONE, 0, 0));
    return mw_vec3_normalize(t);
}

void mw_planet_player_place(mw_planet_player *p, const mw_planet *planet,
                            mw_vec3 dir, mw_vec3 heading)
{
    p->up = mw_vec3_normalize(dir);
    p->pos = mw_planet_surface(planet, p->up);
    p->home = p->pos;

    p->heading = mw_vec3_sub(heading,
                    mw_vec3_scale(p->up, mw_vec3_dot(heading, p->up)));
    if (mw_vec3_length(p->heading) < FX(0.1))
        p->heading = tangent_from(p->up);
    p->heading = mw_vec3_normalize(p->heading);

    p->jump = 0;
    p->vy = 0;
    p->traveled = 0;
    p->laps = 0;
    p->lap_flash = 0;
    p->on_ground = 1;
}

void mw_planet_player_spawn(mw_planet_player *p, const mw_planet *planet)
{
    mw_planet_player_place(p, planet, planet->spawn_dir,
                           tangent_from(planet->spawn_dir));
}

fx mw_planet_player_circumference(const mw_planet *planet)
{
    return fx_mul(FX(6.2831853), planet->radius);
}

fx mw_planet_player_home_distance(const mw_planet_player *p)
{
    return mw_vec3_length(mw_vec3_sub(p->pos, p->home));
}

void mw_planet_player_update(mw_planet_player *p, const mw_planet *planet,
                             const mw_input *in, fx dt)
{
    fx fwd = 0, str = 0;
    fx speed, step, turn;
    mw_vec3 right, delta;

    /* Girar alrededor de la normal local. */
    turn = fx_to_int(fx_mul(FX(MW_TURN_SPEED), dt));
    if (in->held & ((u32)1 << MW_ACT_TURN_L)) {
        fx s = fx_sin(-turn), c = fx_cos(-turn);
        right = mw_vec3_normalize(mw_vec3_cross(p->up, p->heading));
        p->heading = mw_vec3_normalize(
            mw_vec3_add(mw_vec3_scale(p->heading, c),
                        mw_vec3_scale(right, s)));
    }
    if (in->held & ((u32)1 << MW_ACT_TURN_R)) {
        fx s = fx_sin(turn), c = fx_cos(turn);
        right = mw_vec3_normalize(mw_vec3_cross(p->up, p->heading));
        p->heading = mw_vec3_normalize(
            mw_vec3_add(mw_vec3_scale(p->heading, c),
                        mw_vec3_scale(right, s)));
    }

    if (in->held & ((u32)1 << MW_ACT_FORWARD)) fwd += FX_ONE;
    if (in->held & ((u32)1 << MW_ACT_BACK))    fwd -= FX_ONE;
    if (in->held & ((u32)1 << MW_ACT_RIGHT))   str += FX_ONE;
    if (in->held & ((u32)1 << MW_ACT_LEFT))    str -= FX_ONE;

    speed = (in->held & ((u32)1 << MW_ACT_RUN)) ? MW_RUN_SPEED : MW_WALK_SPEED;
    step = fx_mul(speed, dt);
    if (fwd != 0 && str != 0)
        step = fx_mul(step, FX(0.7071));

    right = mw_vec3_normalize(mw_vec3_cross(p->up, p->heading));
    delta = mw_vec3_add(mw_vec3_scale(p->heading, fx_mul(fwd, step)),
                        mw_vec3_scale(right, fx_mul(str, step)));

    {
        fx moved = mw_vec3_length(delta);
        if (moved > 0) {
            mw_vec3 np = mw_vec3_add(p->pos, delta);
            mw_vec3 nd = mw_vec3_normalize(mw_vec3_sub(np, planet->center));
            fx d;

            p->traveled += moved;
            p->up = nd;

            /* Transporte paralelo de la direccion de avance. */
            d = mw_vec3_dot(p->heading, nd);
            p->heading = mw_vec3_sub(p->heading, mw_vec3_scale(nd, d));
            if (mw_vec3_length(p->heading) < FX(0.1))
                p->heading = tangent_from(nd);
            p->heading = mw_vec3_normalize(p->heading);

            p->pos = mw_vec3_add(planet->center,
                        mw_vec3_scale(nd,
                            surface_height(planet, nd) + p->jump));
        }
    }

    /* Salto radial. */
    if ((in->pressed & ((u32)1 << MW_ACT_JUMP)) && p->on_ground) {
        p->vy = MW_JUMP_SPEED;
        p->on_ground = 0;
    }
    if (!p->on_ground) {
        p->jump += fx_mul(p->vy, dt);
        p->vy -= fx_mul(MW_GRAVITY, dt);
        if (p->jump <= 0) {
            p->jump = 0;
            p->vy = 0;
            p->on_ground = 1;
        }
    }

    /* Reanclar a la superficie (altura de terreno + salto). */
    {
        mw_vec3 nd = mw_vec3_normalize(mw_vec3_sub(p->pos, planet->center));
        p->up = nd;
        p->pos = mw_vec3_add(planet->center,
                    mw_vec3_scale(nd,
                        surface_height(planet, nd) + p->jump));
    }

    /* Vueltas completas por distancia recorrida. */
    {
        fx circ = mw_planet_player_circumference(planet);
        while (p->traveled + FX(0.5) >=
               fx_mul(circ, fx_from_int((s32)p->laps + 1))) {
            p->laps++;
            p->lap_flash = 150;
        }
    }

    if (p->lap_flash > 0)
        p->lap_flash--;
}
