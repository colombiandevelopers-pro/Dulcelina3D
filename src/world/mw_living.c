/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_living.c - Mundo vivo de escritorio.
 */
#include "mw_living.h"
#include "mw_texture.h"
#include "mw_palette.h"
#include "mw_particles.h"
#include "mw_fixed.h"
#include "mw_noise.h"

#include <string.h>

#define L_HOUSES 11
#define L_CARS   8
#define L_PEOPLE 12
#define L_BOATS  3
#define L_TREES  22

#define L_RING   40

/*
 * Convencion de orientacion:
 *   - mw_model_pose.yaw = 0 hace mirar el modelo hacia +Z (ring_point y
 *     draw_plane/draw_boats ya devuelven el yaw de avance en esa convencion).
 *   - trooper.mdl (MD2) y br_ambulance.mdl (MD3) son modelos de Quake y
 *     miran hacia +X local; hay que restarles 90 grados (MW_QUARTER_TURN)
 *     para que su frente coincida con la direccion de avance.
 */
#define L_YAW_FRONT_X (-MW_QUARTER_TURN)

#define L_SEA_X  FX(60)
#define L_SEA_Y  FX(-0.5)
#define L_VOLCANO_X FX(75)
#define L_VOLCANO_Z FX(-30)
#define L_VOLCANO_H FX(26)

typedef struct {
    fx x, z;
    s32 yaw;
    fx scale;
} lprop;

typedef struct {
    fx dist;
    fx speed;
    u8 kind;       /* 0 coche, 1 furgoneta */
} lcar;

typedef struct {
    fx dist;
    fx speed;
    int lane;
} lperson;

typedef struct {
    fx angle;
    fx radius;
    fx speed;
} lboat;

typedef struct {
    fx angle;
    fx speed;
    fx radius;
    fx height;
} lplane;

typedef struct {
    lprop houses[L_HOUSES];
    lcar cars[L_CARS];
    lperson people[L_PEOPLE];
    lboat boats[L_BOATS];
    lplane plane;
    lprop trees[L_TREES];
    u32 seed;
} living_world;

static living_world g_world;

static fx route_perim(void)
{
    return FX(8 * L_RING);
}

/* Devuelve posicion/yaw sobre el anillo cuadrado de lado 2*L_RING. */
static void ring_point(fx dist, fx inset, fx *x, fx *z, s32 *yaw)
{
    fx side = FX(2 * L_RING);
    fx d = dist;
    fx off = FX(L_RING) - inset;

    while (d < 0) d += side * 4;
    while (d >= side * 4) d -= side * 4;
    if (d < side) {
        *x = -off + d;
        *z = -off;
        *yaw = 1024;
    } else if (d < side * 2) {
        *x = off;
        *z = -off + (d - side);
        *yaw = 0;
    } else if (d < side * 3) {
        *x = off - (d - side * 2);
        *z = off;
        *yaw = 3072;
    } else {
        *x = -off;
        *z = off - (d - side * 3);
        *yaw = 2048;
    }
}

static u32 lrand(living_world *w)
{
    w->seed = w->seed * 1664525u + 1013904223u;
    return w->seed;
}

/* ------------------------------------------------------------------------- */
/* Geometria                                                                 */
/* ------------------------------------------------------------------------- */
static void quad(fx x0, fx z0, fx x1, fx z1, fx y,
                 fx u0, fx v0, fx u1, fx v1, int tex, u8 shade)
{
    mw_vertex a, b, c, d;

    a.x = x0; a.y = y; a.z = z0;
    b.x = x0; b.y = y; b.z = z1;
    c.x = x1; c.y = y; c.z = z1;
    d.x = x1; d.y = y; d.z = z0;
    a.u = u0; a.v = v0;
    b.u = u0; b.v = v1;
    c.u = u1; c.v = v1;
    d.u = u1; d.v = v0;
    a.shade = b.shade = c.shade = d.shade = shade;
    a.fog = b.fog = c.fog = d.fog = 0;

    mw_render_tri(&a, &b, &c, tex);
    mw_render_tri(&a, &c, &d, tex);
}

static void wall_x(fx x, fx z0, fx z1, fx y0, fx y1, int tex, u8 shade)
{
    mw_vertex a, b, c, d;
    a.x = x; a.y = y0; a.z = z0;
    b.x = x; b.y = y1; b.z = z0;
    c.x = x; c.y = y1; c.z = z1;
    d.x = x; d.y = y0; d.z = z1;
    a.u = 0; a.v = 0; b.u = 0; b.v = 64;
    c.u = 64; c.v = 64; d.u = 64; d.v = 0;
    a.shade = b.shade = c.shade = d.shade = shade;
    a.fog = b.fog = c.fog = d.fog = 0;
    mw_render_tri(&a, &b, &c, tex);
    mw_render_tri(&a, &c, &d, tex);
}

static void draw_ground(void)
{
    const fx cell = FX(10);
    int ix, iz;

    for (iz = -10; iz < 10; ++iz) {
        for (ix = -10; ix < 6; ++ix) {
            fx x0 = (fx)ix * cell;
            fx z0 = (fx)iz * cell;
            fx x1 = x0 + cell;
            fx z1 = z0 + cell;
            fx u = FX((ix + 10) * 64);
            fx v = FX((iz + 10) * 64);
            u8 sh = (u8)(9 + ((ix + iz) & 1));
            if (x1 > L_SEA_X) x1 = L_SEA_X;
            if (x1 <= x0) continue;
            quad(x0, z0, x1, z1, 0, u, v, u + FX(64), v + FX(64),
                 MW_TEX_GRASS, sh);
        }
    }
}

static void draw_road_strip(int vertical, fx center, fx half, int tex)
{
    fx a = -FX(50), b = FX(50);
    fx u0 = 0, u1 = FX(50);
    if (!vertical) {
        quad(a, center - half, b, center + half, FX(0.02),
             u0, 0, u1, FX(4), tex, 12);
    } else {
        quad(center - half, a, center + half, b, FX(0.02),
             0, u0, FX(4), u1, tex, 12);
    }
}

static void draw_roads(void)
{
    fx half = FX(5);
    int i;

    draw_road_strip(0, FX(-L_RING), half, MW_TEX_ROAD);
    draw_road_strip(0, FX(L_RING), half, MW_TEX_ROAD);
    draw_road_strip(1, FX(-L_RING), half, MW_TEX_ROAD);
    draw_road_strip(1, FX(L_RING), half, MW_TEX_ROAD);

    /* Lineas discontinuas en el centro. */
    for (i = -48; i <= 48; i += 8) {
        fx c = FX(i);
        quad(c - FX(1.5), FX(-L_RING) - FX(0.2),
             c + FX(1.5), FX(-L_RING) + FX(0.2), FX(0.04),
             0, 0, FX(3), FX(0.4), MW_TEX_LANE, 15);
        quad(FX(-L_RING) - FX(0.2), c - FX(1.5),
             FX(-L_RING) + FX(0.2), c + FX(1.5), FX(0.04),
             0, 0, FX(0.4), FX(3), MW_TEX_LANE, 15);
    }

    /* Aceras interiores. */
    {
        fx in = FX(L_RING - 6);
        quad(-FX(50), in - FX(1), FX(50), in + FX(1), FX(0.06),
             0, 0, FX(64), FX(4), MW_TEX_FLOOR, 8);
        quad(-FX(50), -in - FX(1), FX(50), -in + FX(1), FX(0.06),
             0, 0, FX(64), FX(4), MW_TEX_FLOOR, 8);
        quad(in - FX(1), -FX(50), in + FX(1), FX(50), FX(0.06),
             0, 0, FX(4), FX(64), MW_TEX_FLOOR, 8);
        quad(-in - FX(1), -FX(50), -in + FX(1), FX(50), FX(0.06),
             0, 0, FX(4), FX(64), MW_TEX_FLOOR, 8);
    }
}

static void draw_sea(fx time)
{
    const fx cell = FX(12);
    int ix, iz;
    fx scroll = fx_mul(time, FX(12));

    for (iz = -8; iz < 8; ++iz) {
        for (ix = 5; ix < 11; ++ix) {
            fx x0 = (fx)ix * cell;
            fx z0 = (fx)iz * cell;
            fx x1 = x0 + cell;
            fx z1 = z0 + cell;
            fx u0 = FX(ix * 64) + scroll;
            fx v0 = FX(iz * 64) + fx_mul(scroll, FX(0.6));
            u8 sh = (u8)(9 + ((ix + iz + (int)(time >> 16)) & 1));
            quad(x0, z0, x1, z1, L_SEA_Y, u0, v0, u0 + FX(64), v0 + FX(64),
                 MW_TEX_WATER, sh);
        }
    }
    wall_x(L_SEA_X, -FX(100), FX(100), L_SEA_Y, 0, MW_TEX_ROCK, 6);
}

static void draw_volcano(void)
{
    const fx cx = L_VOLCANO_X, cz = L_VOLCANO_Z, base = L_SEA_Y;
    const fx r = FX(14), h = L_VOLCANO_H;
    const int seg = 14;
    int i;

    for (i = 0; i < seg; ++i) {
        fx a0 = fx_div(fx_from_int(i * 4096), fx_from_int(seg));
        fx a1 = fx_div(fx_from_int((i + 1) * 4096), fx_from_int(seg));
        mw_vertex a, b, c;
        a.x = cx + fx_mul(fx_sin(a0), r);
        a.y = base;
        a.z = cz + fx_mul(fx_cos(a0), r);
        b.x = cx + fx_mul(fx_sin(a1), r);
        b.y = base;
        b.z = cz + fx_mul(fx_cos(a1), r);
        c.x = cx; c.y = base + h; c.z = cz;
        a.u = 0; a.v = 0; b.u = 64; b.v = 0; c.u = 32; c.v = 64;
        a.shade = b.shade = c.shade = (u8)(7 + (i & 3));
        a.fog = b.fog = c.fog = 0;
        mw_render_tri(&a, &b, &c, MW_TEX_ROCK);
    }
    /* Crater de lava. */
    quad(cx - FX(3), cz - FX(3), cx + FX(3), cz + FX(3), base + h - FX(0.2),
         0, 0, FX(3), FX(3), MW_TEX_LAVA, 15);
}

static void draw_trees(void)
{
    int i;
    for (i = 0; i < L_TREES; ++i) {
        const lprop *t = &g_world.trees[i];
        mw_render_billboard(t->x, 0, t->z, FX(3.2), FX(6.0),
                            MW_TEX_TREE, (u8)(9 + (i & 3)), 0);
    }
}

/* ------------------------------------------------------------------------- */
/* Entidades                                                                 */
/* ------------------------------------------------------------------------- */
static int person_frame(fx time, int frames)
{
    int f;
    if (frames <= 1)
        return 0;
    f = fx_to_int(fx_mul(time, FX(8)));
    return f % frames;
}

static void make_instance(mw_model_asset *m, fx x, fx y, fx z, s32 yaw,
                          s32 roll, fx scale, mw_model_instance *out)
{
    mw_vec3 mn, mx;

    if (!m || !m->hdr)
        return;
    mw_model_bounds(m, 0, FX_ONE, &mn, &mx);
    out->pos.x = x - fx_mul((mn.x + mx.x) / 2, scale);
    out->pos.y = y - fx_mul(mn.y, scale);
    out->pos.z = z - fx_mul((mn.z + mx.z) / 2, scale);
    out->yaw = fx_angle_norm(yaw);
    out->pitch = 0;
    out->roll = fx_angle_norm(roll);
    out->scale = scale;
}

static void draw_houses(mw_living *l)
{
    mw_model_instance inst[L_HOUSES];
    int i;

    if (!l->house)
        return;
    for (i = 0; i < L_HOUSES; ++i) {
        const lprop *h = &g_world.houses[i];
        make_instance(l->house, h->x, 0, h->z, h->yaw, 0, h->scale, &inst[i]);
    }
    mw_model_draw_instances(l->house, 0, inst, L_HOUSES, 15, -1);
}

static void draw_cars(mw_living *l)
{
    mw_model_instance cars[L_CARS], vans[L_CARS];
    int i, nc = 0, nv = 0;

    for (i = 0; i < L_CARS; ++i) {
        const lcar *c = &g_world.cars[i];
        fx x, z;
        s32 yaw;
        ring_point(c->dist, FX(0), &x, &z, &yaw);
        if (c->kind) {
            /* El MDL3 de la ambulancia mide ~1,4 x 0,74 x 0,58 u; con 2,6
             * queda a escala de coche (~3,6 u de largo) y del trooper. El
             * 0,55 anterior la dejaba en 0,77 u (un coche de juguete). */
            make_instance(l->van, x, 0, z, yaw + L_YAW_FRONT_X, 0, FX(2.6),
                          &vans[nv]);
            ++nv;
        } else {
            make_instance(l->car, x, 0, z, yaw, 0, FX(0.9), &cars[nc]);
            ++nc;
        }
    }
    if (nc) mw_model_draw_instances(l->car, 0, cars, nc, 15, -1);
    if (nv) mw_model_draw_instances(l->van, 0, vans, nv, 15, -1);
}

static void draw_people(mw_living *l)
{
    mw_model_instance inst[L_PEOPLE];
    int i;
    int frames = mw_model_frame_count(l->person);
    int frame = person_frame(l->time, frames);

    if (!l->person)
        return;
    for (i = 0; i < L_PEOPLE; ++i) {
        const lperson *p = &g_world.people[i];
        fx x, z;
        s32 yaw;
        ring_point(p->dist, FX(6), &x, &z, &yaw);
        make_instance(l->person, x, 0, z, yaw + L_YAW_FRONT_X, 0, FX(1.05),
                      &inst[i]);
    }
    mw_model_draw_instances(l->person, frames > 0 ? frame : 0, inst,
                            L_PEOPLE, 15, -1);
}

static void draw_boats(mw_living *l)
{
    mw_model_instance inst[L_BOATS];
    int i;

    if (!l->boat)
        return;
    for (i = 0; i < L_BOATS; ++i) {
        const lboat *b = &g_world.boats[i];
        fx x = FX(95) + fx_mul(fx_sin(b->angle), b->radius);
        fx z = FX(0) + fx_mul(fx_cos(b->angle), b->radius);
        fx bob = fx_mul(fx_sin(b->angle * 2), FX(0.25));
        make_instance(l->boat, x, L_SEA_Y + bob, z,
                      b->angle + 1024, 0, FX(1.2), &inst[i]);
    }
    mw_model_draw_instances(l->boat, 0, inst, L_BOATS, 15, -1);
}

static void draw_plane(mw_living *l)
{
    const lplane *p = &g_world.plane;
    fx x = fx_mul(fx_sin(p->angle), p->radius);
    fx z = fx_mul(fx_cos(p->angle), p->radius);
    fx roll = fx_mul(fx_sin(p->angle * 3), FX(180));
    mw_model_pose pose;

    if (!l->plane || !l->plane->hdr)
        return;
    pose.pos.x = x;
    pose.pos.y = p->height;
    pose.pos.z = z;
    pose.yaw = fx_angle_norm(p->angle + 1024);
    pose.pitch = 0;
    pose.roll = fx_to_int(roll);
    pose.scale = FX(1.0);
    mw_model_draw(l->plane, 0, &pose, 15, 0, -1);
}

/* ------------------------------------------------------------------------- */
/* API                                                                       */
/* ------------------------------------------------------------------------- */
void mw_living_init(mw_living *l)
{
    int i;

    memset(l, 0, sizeof(*l));
    memset(&g_world, 0, sizeof(g_world));
    g_world.seed = 0xC0FFEEu;
    l->sea_level = L_SEA_Y;
    l->ready = 0;
    mw_particles_init();

    {
        static const fx hx[L_HOUSES] = {
            FX(-30), FX(0), FX(30), FX(-30), FX(0), FX(30),
            FX(-50), FX(-50), FX(-50), FX(50), FX(50)
        };
        static const fx hz[L_HOUSES] = {
            FX(-50), FX(-50), FX(-50), FX(50), FX(50), FX(50),
            FX(-30), FX(0), FX(30), FX(-30), FX(0)
        };
        static const s32 hy[L_HOUSES] = {
            0, 0, 0, 2048, 2048, 2048, 1024, 1024, 1024, 3072, 3072
        };
        for (i = 0; i < L_HOUSES; ++i) {
            lprop *h = &g_world.houses[i];
            h->x = hx[i];
            h->z = hz[i];
            h->yaw = hy[i];
            h->scale = FX(0.8);
        }
    }

    for (i = 0; i < L_CARS; ++i) {
        g_world.cars[i].dist = FX(i * 40);
        g_world.cars[i].speed = FX(9) + fx_from_int(i & 3);
        g_world.cars[i].kind = (u8)(i == 2 || i == 6);
    }

    for (i = 0; i < L_PEOPLE; ++i) {
        g_world.people[i].dist = FX(i * 21);
        g_world.people[i].speed = FX(1.2) + fx_from_int(i & 3) / 2;
    }

    for (i = 0; i < L_BOATS; ++i) {
        g_world.boats[i].angle = fx_from_int(i * 1365);
        g_world.boats[i].radius = FX(20 + i * 8);
        g_world.boats[i].speed = FX(90) + fx_from_int(i * 20);
    }

    g_world.plane.angle = 0;
    g_world.plane.speed = FX(140);
    g_world.plane.radius = FX(62);
    g_world.plane.height = FX(26);

    for (i = 0; i < L_TREES; ++i) {
        u32 r = lrand(&g_world);
        fx x = FX(-70) + fx_mul((fx)(r & 0xFFFF), FX(120));
        fx z = FX(-70) + fx_mul((fx)((r >> 16) & 0xFFFF), FX(120));
        /* Fuera de las cuatro carreteras (bandas de +-40 con semiancho 5). */
        if (x > FX(-50) && x < FX(-30)) x += FX(26);
        else if (x > FX(30) && x < FX(50)) x -= FX(26);
        if (z > FX(-50) && z < FX(-30)) z += FX(26);
        else if (z > FX(30) && z < FX(50)) z -= FX(26);
        if (x > L_SEA_X - FX(8)) x = L_SEA_X - FX(8);
        g_world.trees[i].x = x;
        g_world.trees[i].z = z;
    }
}

void mw_living_update(mw_living *l, fx dt)
{
    int i;

    if (dt <= 0)
        return;
    l->time += dt;
    l->spawn_timer += dt;
    if (l->spawn_timer > FX(0.12)) {
        l->spawn_timer = 0;
        mw_particles_spawn_volcano(L_VOLCANO_X, L_VOLCANO_H - FX(1), L_VOLCANO_Z, 3);
    }
    mw_particles_update(dt);

    for (i = 0; i < L_CARS; ++i) {
        g_world.cars[i].dist += fx_mul(g_world.cars[i].speed, dt);
        if (g_world.cars[i].dist > route_perim())
            g_world.cars[i].dist -= route_perim();
    }
    for (i = 0; i < L_PEOPLE; ++i) {
        g_world.people[i].dist += fx_mul(g_world.people[i].speed, dt);
        if (g_world.people[i].dist > route_perim())
            g_world.people[i].dist -= route_perim();
    }
    for (i = 0; i < L_BOATS; ++i) {
        g_world.boats[i].angle = fx_angle_norm(
            g_world.boats[i].angle + fx_to_int(fx_mul(g_world.boats[i].speed, dt)));
    }
    g_world.plane.angle = fx_angle_norm(
        g_world.plane.angle + fx_to_int(fx_mul(g_world.plane.speed, dt)));
}

void mw_living_render(mw_living *l, const mw_camera *cam)
{
    (void)cam;
    if (!l->ready)
        return;

    draw_ground();
    draw_sea(l->time);
    draw_roads();
    draw_volcano();
    draw_trees();
    draw_houses(l);
    draw_cars(l);
    draw_people(l);
    draw_boats(l);
    draw_plane(l);
    mw_particles_render(cam);
}

int mw_living_underwater(const mw_living *l, const mw_camera *cam)
{
    return l->ready && cam->y < l->sea_level;
}

fx mw_living_sea_level(const mw_living *l)
{
    return l->sea_level;
}







