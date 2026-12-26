/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_dungeon.c - Generador modular de mazmorras por rejilla.
 */
#include "mw_dungeon.h"
#include "mw_texture.h"

#include <string.h>

#define DUN_ROOM_H   FX(4.5)
#define DUN_CORR_H   FX(3.2)
#define DUN_DOOR_H   FX(3.0)
#define DUN_DOOR_THICK FX(0.45)

static fx dun_cell_x(int idx)
{
    int col = idx % MW_DUNGEON_GRID;
    return (fx)col * MW_DUNGEON_SPACING + MW_DUNGEON_ROOM_MARGIN;
}

static fx dun_cell_z(int idx)
{
    int row = idx / MW_DUNGEON_GRID;
    return (fx)row * MW_DUNGEON_SPACING + MW_DUNGEON_ROOM_MARGIN;
}

static int dun_add_sector(mw_dungeon *d, fx x0, fx z0, fx x1, fx z1,
                          fx y1, u8 floor_tex, u8 ceil_tex, u8 wall_tex)
{
    mw_sector *s;
    int i;

    if (d->pw.sector_count >= MW_MAX_SECTORS)
        return -1;
    s = &d->pw.sectors[d->pw.sector_count];
    memset(s, 0, sizeof(*s));
    s->minx = x0;
    s->miny = 0;
    s->minz = z0;
    s->maxx = x1;
    s->maxy = y1;
    s->maxz = z1;
    s->tex_floor = floor_tex;
    s->tex_ceil = ceil_tex;
    for (i = 0; i < 4; ++i) {
        s->tex_wall[i] = wall_tex;
        s->portal[i] = -1;
    }
    return d->pw.sector_count++;
}

static int dun_add_portal(mw_dungeon *d, int a, int b,
                          int wall_a, int wall_b,
                          fx u0, fx u1, fx v1)
{
    mw_portal *p;
    int idx;

    if (d->pw.portal_count >= MW_MAX_PORTALS)
        return -1;
    idx = d->pw.portal_count++;
    p = &d->pw.portals[idx];
    p->a = (u8)a;
    p->b = (u8)b;
    p->wall_a = (u8)wall_a;
    p->wall_b = (u8)wall_b;
    p->u0 = u0;
    p->u1 = u1;
    p->v0 = 0;
    p->v1 = v1;
    d->pw.sectors[a].portal[wall_a] = (s8)idx;
    d->pw.sectors[b].portal[wall_b] = (s8)idx;
    return idx;
}

static void dun_add_rect(mw_dungeon *d, fx x0, fx z0, fx x1, fx z1)
{
    if (d->rect_count >= MW_DUNGEON_RECTS)
        return;
    d->rects[d->rect_count].x0 = x0;
    d->rects[d->rect_count].z0 = z0;
    d->rects[d->rect_count].x1 = x1;
    d->rects[d->rect_count].z1 = z1;
    d->rect_count++;
}

static void dun_add_door(mw_dungeon *d, fx x, fx z, int axis, fx half)
{
    mw_dungeon_door *door;

    if (d->door_count >= MW_DUNGEON_DOORS)
        return;
    door = &d->doors[d->door_count++];
    door->x = x;
    door->z = z;
    door->half = half;
    door->axis = (u8)axis;
    door->locked = 1;
    door->open = 0;
}

void mw_dungeon_build(mw_dungeon *d, u32 seed)
{
    int active[MW_DUNGEON_GRID * MW_DUNGEON_GRID];
    int room_sector[MW_DUNGEON_GRID * MW_DUNGEON_GRID];
    struct { u8 a, b; } edges[16];
    int edge_count = 0;
    int start = 4;
    int desired, count, tries;
    int treasure = -1;
    int key_room = -1;
    u32 s = seed * 1664525u + 1013904223u;
    int i;

    memset(d, 0, sizeof(*d));
    mw_portal_world_init(&d->pw);
    memset(active, 0, sizeof(active));
    memset(room_sector, 0xFF, sizeof(room_sector));

    desired = 5 + (int)(seed % 3);
    count = 1;
    active[start] = 1;
    tries = 0;
    while (count < desired && tries < 200) {
        int list[MW_DUNGEON_GRID * MW_DUNGEON_GRID];
        int n = 0, pick, dir, nx, ny, ni;

        ++tries;
        for (i = 0; i < 9; ++i)
            if (active[i])
                list[n++] = i;
        if (n == 0)
            break;
        s = s * 1664525u + 1013904223u;
        pick = list[(s >> 16) % (u32)n];
        s = s * 1664525u + 1013904223u;
        dir = (int)((s >> 16) & 3);
        nx = (pick % MW_DUNGEON_GRID) + ((dir == 0) ? 1 : (dir == 1) ? -1 : 0);
        ny = (pick / MW_DUNGEON_GRID) + ((dir == 2) ? 1 : (dir == 3) ? -1 : 0);
        if (nx < 0 || nx >= MW_DUNGEON_GRID ||
            ny < 0 || ny >= MW_DUNGEON_GRID)
            continue;
        ni = ny * MW_DUNGEON_GRID + nx;
        if (active[ni] || edge_count >= 16)
            continue;
        active[ni] = 1;
        edges[edge_count].a = (u8)pick;
        edges[edge_count].b = (u8)ni;
        edge_count++;
        count++;
    }

    /* Elegir una sala hoja (grado 1) como camara del tesoro y otra sala
     * accesible para la llave. Asi la puerta bloquea de verdad la rama. */
    {
        int degree[MW_DUNGEON_GRID * MW_DUNGEON_GRID];
        int best = -1, best_d = -1;

        memset(degree, 0, sizeof(degree));
        for (i = 0; i < edge_count; ++i) {
            degree[edges[i].a]++;
            degree[edges[i].b]++;
        }
        for (i = 0; i < 9; ++i) {
            int dx, dz, dist;

            if (!active[i] || i == start)
                continue;
            dx = (i % MW_DUNGEON_GRID) - (start % MW_DUNGEON_GRID);
            dz = (i / MW_DUNGEON_GRID) - (start / MW_DUNGEON_GRID);
            dist = (dx < 0 ? -dx : dx) + (dz < 0 ? -dz : dz);
            if (degree[i] == 1) {
                treasure = i;
                break;
            }
            if (dist > best_d) {
                best_d = dist;
                best = i;
            }
        }
        if (treasure < 0)
            treasure = best;
        for (i = 0; i < 9; ++i) {
            if (active[i] && i != start && i != treasure) {
                key_room = i;
                break;
            }
        }
        if (key_room < 0)
            key_room = start;
    }

    /* Salas. */
    for (i = 0; i < 9; ++i) {
        if (!active[i])
            continue;
        room_sector[i] = dun_add_sector(d, dun_cell_x(i), dun_cell_z(i),
                                        dun_cell_x(i) + MW_DUNGEON_ROOM_SIZE,
                                        dun_cell_z(i) + MW_DUNGEON_ROOM_SIZE,
                                        DUN_ROOM_H, MW_TEX_FLOOR,
                                        MW_TEX_CEIL,
                                        (i & 1) ? MW_TEX_WALL_A
                                                : MW_TEX_WALL_B);
        if (room_sector[i] < 0)
            continue;
        d->room_count++;
        dun_add_rect(d, dun_cell_x(i), dun_cell_z(i),
                     dun_cell_x(i) + MW_DUNGEON_ROOM_SIZE,
                     dun_cell_z(i) + MW_DUNGEON_ROOM_SIZE);
    }

    /* Pasillos y portales. */
    for (i = 0; i < edge_count; ++i) {
        int a = edges[i].a;
        int b = edges[i].b;
        int same_row = (a / MW_DUNGEON_GRID) == (b / MW_DUNGEON_GRID);
        int sa = room_sector[a];
        int sb = room_sector[b];
        int sc;

        if (sa < 0 || sb < 0)
            continue;

        if (same_row) {
            int left = (a < b) ? a : b;
            int right = (a < b) ? b : a;
            fx cx0 = dun_cell_x(left) + MW_DUNGEON_ROOM_SIZE;
            fx cx1 = dun_cell_x(right);
            fx cz = dun_cell_z(left) + MW_DUNGEON_ROOM_SIZE / 2;
            fx z0 = cz - MW_DUNGEON_CORRIDOR_HALF;
            fx z1 = cz + MW_DUNGEON_CORRIDOR_HALF;
            int sl = room_sector[left];
            int sr = room_sector[right];

            sc = dun_add_sector(d, cx0, z0, cx1, z1, DUN_CORR_H,
                                MW_TEX_FLOOR, MW_TEX_CEIL, MW_TEX_WALL_B);
            if (sc < 0)
                continue;
            dun_add_portal(d, sl, sc, MW_WALL_PX, MW_WALL_NX,
                           z0, z1, DUN_DOOR_H);
            dun_add_portal(d, sc, sr, MW_WALL_PX, MW_WALL_NX,
                           z0, z1, DUN_DOOR_H);
            dun_add_rect(d, cx0, z0, cx1, z1);
            if (left == treasure || right == treasure) {
                int left_side = (left == treasure);
                fx dx = left_side ? cx0 + FX(0.9) : cx1 - FX(0.9);
                dun_add_door(d, dx, cz, 0,
                             MW_DUNGEON_CORRIDOR_HALF + FX(0.15));
            }
        } else {
            int top = (a < b) ? a : b;
            int bottom = (a < b) ? b : a;
            fx cz0 = dun_cell_z(top) + MW_DUNGEON_ROOM_SIZE;
            fx cz1 = dun_cell_z(bottom);
            fx cx = dun_cell_x(top) + MW_DUNGEON_ROOM_SIZE / 2;
            fx x0 = cx - MW_DUNGEON_CORRIDOR_HALF;
            fx x1 = cx + MW_DUNGEON_CORRIDOR_HALF;
            int st = room_sector[top];
            int sb2 = room_sector[bottom];

            sc = dun_add_sector(d, x0, cz0, x1, cz1, DUN_CORR_H,
                                MW_TEX_FLOOR, MW_TEX_CEIL, MW_TEX_WALL_A);
            if (sc < 0)
                continue;
            dun_add_portal(d, st, sc, MW_WALL_PZ, MW_WALL_NZ,
                           x0, x1, DUN_DOOR_H);
            dun_add_portal(d, sc, sb2, MW_WALL_PZ, MW_WALL_NZ,
                           x0, x1, DUN_DOOR_H);
            dun_add_rect(d, x0, cz0, x1, cz1);
            if (top == treasure || bottom == treasure) {
                int top_side = (top == treasure);
                fx dz = top_side ? cz0 + FX(0.9) : cz1 - FX(0.9);
                dun_add_door(d, cx, dz, 1,
                             MW_DUNGEON_CORRIDOR_HALF + FX(0.15));
            }
        }
    }

    /* Entrada y salida en la sala central. */
    {
        fx cx = dun_cell_x(start) + MW_DUNGEON_ROOM_SIZE / 2;
        fx cz = dun_cell_z(start) + MW_DUNGEON_ROOM_SIZE / 2;
        d->start_x = cx;
        d->start_z = cz;
        d->exit_x = cx;
        d->exit_z = dun_cell_z(start) + FX(0.9);
    }

    /* Jefe en la camara del tesoro, detras de la puerta cerrada. */
    d->treasure_room = treasure;
    if (treasure >= 0) {
        d->boss.x = dun_cell_x(treasure) + MW_DUNGEON_ROOM_SIZE / 2;
        d->boss.z = dun_cell_z(treasure) + MW_DUNGEON_ROOM_SIZE / 2;
        d->boss.hp_max = 36 + (s32)(seed % 13);
        d->boss.hp = d->boss.hp_max;
        d->boss.phase = (u16)((seed * 977u) & (MW_TURN - 1));
        d->boss.alive = 1;
    }

    /* Escalera a otra planta, en una sala accesible distinta de la entrada. */
    if (key_room >= 0) {
        d->stair_x = dun_cell_x(key_room) + MW_DUNGEON_ROOM_SIZE / 2 -
                     FX(3.5);
        d->stair_z = dun_cell_z(key_room) + MW_DUNGEON_ROOM_SIZE / 2;
        if (!mw_dungeon_walkable(d, d->stair_x, d->stair_z)) {
            d->stair_x = dun_cell_x(key_room) + MW_DUNGEON_ROOM_SIZE / 2;
            d->stair_z = dun_cell_z(key_room) + MW_DUNGEON_ROOM_SIZE / 2;
        }
        d->has_stair = 1;
    }

    /* Llave y trampas. La llave queda en una sala accesible distinta de la
     * camara del tesoro; las trampas se reparten por las demas salas. */
    d->key_count = 0;
    d->trap_count = 0;
    if (key_room >= 0 && d->key_count < MW_DUNGEON_KEYS) {
        fx kx = dun_cell_x(key_room) + MW_DUNGEON_ROOM_SIZE / 2 - FX(3.5);
        fx kz = dun_cell_z(key_room) + MW_DUNGEON_ROOM_SIZE / 2;
        if (!mw_dungeon_walkable(d, kx, kz)) {
            kx = dun_cell_x(key_room) + MW_DUNGEON_ROOM_SIZE / 2;
            kz = dun_cell_z(key_room) + MW_DUNGEON_ROOM_SIZE / 2;
        }
        d->keys[d->key_count].x = kx;
        d->keys[d->key_count].z = kz;
        d->keys[d->key_count].taken = 0;
        d->key_count++;
    }
    for (i = 0; i < 9; ++i) {
        fx rc_x, rc_z;
        int slot;

        if (!active[i] || i == start || d->trap_count >= MW_DUNGEON_TRAPS)
            continue;
        rc_x = dun_cell_x(i) + MW_DUNGEON_ROOM_SIZE / 2;
        rc_z = dun_cell_z(i) + MW_DUNGEON_ROOM_SIZE / 2;
        slot = i & 3;
        d->traps[d->trap_count].x = rc_x + ((slot & 1) ? FX(3.2) : FX(-3.2));
        d->traps[d->trap_count].z = rc_z + ((slot & 2) ? FX(3.2) : FX(-3.2));
        d->traps[d->trap_count].radius = FX(1.1);
        d->traps[d->trap_count].armed = 1;
        d->traps[d->trap_count].damage = (u8)(6 + (i & 1) * 4);
        d->trap_count++;
    }

    /* Cofres y enemigos en las salas que no son la de entrada. */
    d->chest_count = 0;
    d->enemy_count = 0;
    for (i = 0; i < 9; ++i) {
        fx rc_x, rc_z;

        if (!active[i] || i == start)
            continue;
        rc_x = dun_cell_x(i) + MW_DUNGEON_ROOM_SIZE / 2;
        rc_z = dun_cell_z(i) + MW_DUNGEON_ROOM_SIZE / 2;

        if (d->chest_count < MW_DUNGEON_CHESTS) {
            d->chest_x[d->chest_count] = rc_x;
            d->chest_z[d->chest_count] = rc_z;
            d->chest_looted[d->chest_count] = 0;
            d->chest_count++;
        }
        if (d->enemy_count < MW_DUNGEON_ENEMIES) {
            mw_dungeon_enemy *en = &d->enemies[d->enemy_count++];
            en->x = rc_x + ((i & 1) ? FX(2.5) : FX(-2.5));
            en->z = rc_z + ((i & 2) ? FX(2.5) : FX(-2.5));
            en->phase = (u16)((seed + (u32)i * 977u) & (MW_TURN - 1));
            en->type = (u8)((seed >> (i & 7)) & 3);
            en->alive = 1;
            en->wp_x = -1;
            en->wp_z = -1;
        }
    }

    d->built = 1;
}

void mw_dungeon_render(const mw_dungeon *d, const mw_camera *cam, u32 tick)
{
    int i;

    if (!d->built)
        return;
    mw_portal_world_render(&d->pw, cam);
    mw_render_set_region(MW_NULL);

    for (i = 0; i < d->trap_count; ++i) {
        if (d->traps[i].armed)
            mw_render_billboard(d->traps[i].x, 0, d->traps[i].z,
                                FX(1.7), FX(0.55), MW_TEX_TRAP, 10, 0);
    }
    for (i = 0; i < d->key_count; ++i) {
        if (!d->keys[i].taken)
            mw_render_billboard(d->keys[i].x, 0, d->keys[i].z,
                                FX(0.8), FX(1.1), MW_TEX_KEY, 14, 0);
    }
    for (i = 0; i < d->door_count; ++i) {
        const mw_dungeon_door *dr = &d->doors[i];
        fx slide;

        if (dr->anim >= FX_ONE)
            continue;
        slide = fx_mul(dr->anim, dr->half * 2);
        if (dr->axis == 0)
            mw_render_billboard(dr->x, 0, dr->z + slide,
                                FX(2.5), FX(2.9), MW_TEX_DOOR, 12, 0);
        else
            mw_render_billboard(dr->x + slide, 0, dr->z,
                                FX(2.5), FX(2.9), MW_TEX_DOOR, 12, 0);
    }

    for (i = 0; i < d->chest_count; ++i) {
        if (d->chest_looted[i])
            continue;
        mw_render_billboard(d->chest_x[i], 0, d->chest_z[i],
                            FX(0.9), FX(0.8), MW_TEX_CHEST, 13, 0);
    }
    for (i = 0; i < d->enemy_count; ++i) {
        const mw_dungeon_enemy *en = &d->enemies[i];
        fx ex, ez;

        if (!en->alive)
            continue;
        ex = en->x + fx_mul(fx_sin((s32)(tick * 2u + en->phase)), FX(1.2));
        ez = en->z + fx_mul(fx_cos((s32)(tick * 2u + en->phase)), FX(1.2));
        mw_render_billboard(ex, 0, ez, FX(1.6), FX(2.0),
                            MW_TEX_ENEMY, (u8)(7 + (en->type & 3)), 0);
    }
    if (d->boss.alive) {
        fx bx = d->boss.x +
                fx_mul(fx_sin((s32)(tick + d->boss.phase)), FX(0.8));
        fx bz = d->boss.z +
                fx_mul(fx_cos((s32)(tick + d->boss.phase)), FX(0.8));
        mw_render_billboard(bx, 0, bz, FX(2.4), FX(3.2),
                            MW_TEX_ENEMY, 13, 0);
    }
    if (d->has_stair)
        mw_render_billboard(d->stair_x, 0, d->stair_z,
                            FX(2.2), FX(2.8), MW_TEX_STAIRS, 11, 0);
    mw_render_billboard(d->exit_x, 0, d->exit_z,
                        FX(1.8), FX(2.6), MW_TEX_WALL_B, 8, 0);
}

int mw_dungeon_walkable(const mw_dungeon *d, fx x, fx z)
{
    int i;

    for (i = 0; i < d->door_count; ++i) {
        const mw_dungeon_door *door = &d->doors[i];
        fx dx = x - door->x;
        fx dz = z - door->z;

        if (dx < 0) dx = -dx;
        if (dz < 0) dz = -dz;
        if (door->open)
            continue;
        if (door->axis == 0) {
            if (dx <= DUN_DOOR_THICK && dz <= door->half)
                return 0;
        } else {
            if (dz <= DUN_DOOR_THICK && dx <= door->half)
                return 0;
        }
    }

    for (i = 0; i < d->rect_count; ++i) {
        const mw_dungeon_rect *r = &d->rects[i];
        if (x >= r->x0 && x <= r->x1 && z >= r->z0 && z <= r->z1)
            return 1;
    }
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Navegacion de enemigos                                                    */
/* ------------------------------------------------------------------------- */
#define DUN_NAV_CELL   FX(1.5)
#define DUN_NAV_ORIGIN FX(-24)

static int dun_nav_coord(fx v)
{
    return fx_to_int(fx_div(v - DUN_NAV_ORIGIN, DUN_NAV_CELL));
}

static fx dun_nav_center(int c)
{
    return DUN_NAV_ORIGIN + fx_mul(FX(c) + FX_HALF, DUN_NAV_CELL);
}

static void dun_nav_build(mw_dungeon *d)
{
    int gx, gz;

    mw_nav_init(&d->nav);
    for (gz = 0; gz < MW_NAV_H; ++gz) {
        for (gx = 0; gx < MW_NAV_W; ++gx) {
            if (!mw_dungeon_walkable(d, dun_nav_center(gx), dun_nav_center(gz)))
                mw_nav_set_blocked(&d->nav, gx, gz, 1);
        }
    }
    d->nav_ready = 1;
}

void mw_dungeon_update_enemies(mw_dungeon *d, fx px, fx pz, fx dt)
{
    int i;
    int pcx, pcz;
    fx step;

    if (!d || !d->built)
        return;

    pcx = dun_nav_coord(px);
    pcz = dun_nav_coord(pz);
    d->nav_frame++;

    if (!d->nav_ready || pcx != d->nav_cx || pcz != d->nav_cz ||
        (d->nav_frame % 60) == 0) {
        dun_nav_build(d);
        d->nav_cx = (s16)pcx;
        d->nav_cz = (s16)pcz;
    }

    step = fx_mul(FX(1.5), dt);
    if (step <= 0)
        return;

    for (i = 0; i < d->enemy_count; ++i) {
        mw_dungeon_enemy *e = &d->enemies[i];
        fx dist;
        fx tx, tz, mdx, mdz, mv;

        if (!e->alive)
            continue;
        dist = fx_dist2d(e->x, e->z, px, pz);
        if (dist > FX(20) || dist < FX(1.6))
            continue;

        if (e->wp_x < 0 || ((d->nav_frame + (u16)i) % 30) == 0) {
            u8 wx[MW_NAV_MAX_PATH], wz[MW_NAV_MAX_PATH];
            int ecx = dun_nav_coord(e->x);
            int ecz = dun_nav_coord(e->z);
            int n = mw_nav_find_path(&d->nav, ecx, ecz, pcx, pcz,
                                     wx, wz, MW_NAV_MAX_PATH);
            if (n > 1) {
                e->wp_x = wx[1];
                e->wp_z = wz[1];
            } else {
                e->wp_x = -1;
                e->wp_z = -1;
            }
        }

        if (e->wp_x >= 0) {
            tx = dun_nav_center(e->wp_x);
            tz = dun_nav_center(e->wp_z);
        } else {
            tx = px;
            tz = pz;
        }

        mdx = tx - e->x;
        mdz = tz - e->z;
        if (mdx != 0) {
            mv = (mdx > 0) ? step : -step;
            if ((mdx > 0 && mv > mdx) || (mdx < 0 && mv < mdx))
                mv = mdx;
            if (mw_dungeon_walkable(d, e->x + mv, e->z))
                e->x += mv;
            else {
                e->wp_x = -1;
                e->wp_z = -1;
            }
        } else if (mdz != 0) {
            mv = (mdz > 0) ? step : -step;
            if ((mdz > 0 && mv > mdz) || (mdz < 0 && mv < mdz))
                mv = mdz;
            if (mw_dungeon_walkable(d, e->x, e->z + mv))
                e->z += mv;
            else {
                e->wp_x = -1;
                e->wp_z = -1;
            }
        } else {
            e->wp_x = -1;
            e->wp_z = -1;
        }
    }
}

int mw_dungeon_near_exit(const mw_dungeon *d, fx x, fx z)
{
    return fx_dist2d(x, z, d->exit_x, d->exit_z) < FX(2.5);
}

int mw_dungeon_near_stair(const mw_dungeon *d, fx x, fx z)
{
    if (!d->has_stair)
        return 0;
    return fx_dist2d(x, z, d->stair_x, d->stair_z) < FX(2.5);
}

int mw_dungeon_chest_near(const mw_dungeon *d, fx x, fx z)
{
    int i;

    for (i = 0; i < d->chest_count; ++i) {
        if (d->chest_looted[i])
            continue;
        if (fx_dist2d(x, z, d->chest_x[i], d->chest_z[i]) < FX(2.5))
            return i;
    }
    return -1;
}

void mw_dungeon_loot_chest(mw_dungeon *d, int index)
{
    if (index >= 0 && index < d->chest_count)
        d->chest_looted[index] = 1;
}

int mw_dungeon_door_near(const mw_dungeon *d, fx x, fx z)
{
    int i;

    for (i = 0; i < d->door_count; ++i) {
        const mw_dungeon_door *door = &d->doors[i];
        if (door->open)
            continue;
        if (fx_dist2d(x, z, door->x, door->z) < FX(2.4))
            return i;
    }
    return -1;
}

void mw_dungeon_update_doors(mw_dungeon *d, fx dt)
{
    int i;
    fx step;

    if (!d)
        return;
    step = fx_mul(FX(2), dt);    /* animacion de ~0,5 s */
    for (i = 0; i < d->door_count; ++i) {
        mw_dungeon_door *dr = &d->doors[i];
        if (dr->open && dr->anim < FX_ONE) {
            dr->anim += step;
            if (dr->anim > FX_ONE)
                dr->anim = FX_ONE;
        }
    }
}

int mw_dungeon_unlock_door(mw_dungeon *d, int index)
{
    if (index < 0 || index >= d->door_count)
        return 0;
    if (d->doors[index].open)
        return 0;
    d->doors[index].open = 1;
    d->doors[index].locked = 0;
    return 1;
}

int mw_dungeon_key_near(const mw_dungeon *d, fx x, fx z)
{
    int i;

    for (i = 0; i < d->key_count; ++i) {
        if (d->keys[i].taken)
            continue;
        if (fx_dist2d(x, z, d->keys[i].x, d->keys[i].z) < FX(2.2))
            return i;
    }
    return -1;
}

int mw_dungeon_take_key(mw_dungeon *d, int index)
{
    if (index < 0 || index >= d->key_count)
        return 0;
    if (d->keys[index].taken)
        return 0;
    d->keys[index].taken = 1;
    return 1;
}

int mw_dungeon_trap_check(mw_dungeon *d, fx x, fx z)
{
    int i;

    for (i = 0; i < d->trap_count; ++i) {
        mw_dungeon_trap *trap = &d->traps[i];
        if (!trap->armed)
            continue;
        if (fx_dist2d(x, z, trap->x, trap->z) < trap->radius) {
            trap->armed = 0;
            return trap->damage;
        }
    }
    return 0;
}

int mw_dungeon_threat(const mw_dungeon *d, fx x, fx z)
{
    int i, n = 0;

    for (i = 0; i < d->enemy_count; ++i) {
        const mw_dungeon_enemy *en = &d->enemies[i];
        if (en->alive && fx_dist2d(x, z, en->x, en->z) < FX(2.5))
            n++;
    }
    if (d->boss.alive && fx_dist2d(x, z, d->boss.x, d->boss.z) < FX(3.2))
        n += 2;
    return n;
}

int mw_dungeon_attack(mw_dungeon *d, fx x, fx z)
{
    int i, best = -1;
    fx best_d = FX(3);

    for (i = 0; i < d->enemy_count; ++i) {
        const mw_dungeon_enemy *en = &d->enemies[i];
        fx dd;
        if (!en->alive)
            continue;
        dd = fx_dist2d(x, z, en->x, en->z);
        if (dd < best_d) {
            best_d = dd;
            best = i;
        }
    }
    if (best < 0)
        return 0;
    d->enemies[best].alive = 0;
    return d->enemies[best].type + 1;
}

int mw_dungeon_boss_near(const mw_dungeon *d, fx x, fx z)
{
    if (!d->boss.alive)
        return 0;
    return fx_dist2d(x, z, d->boss.x, d->boss.z) < FX(3.4);
}

int mw_dungeon_boss_hit(mw_dungeon *d, int damage)
{
    if (!d->boss.alive || damage <= 0)
        return 0;
    d->boss.hp -= damage;
    if (d->boss.hp > 0)
        return 0;
    d->boss.hp = 0;
    d->boss.alive = 0;
    return 1;
}

int mw_dungeon_boss_alive(const mw_dungeon *d)
{
    return d->boss.alive != 0;
}

u32 mw_dungeon_serialize(const mw_dungeon *d, u8 *buf, u32 cap)
{
    int i;

    if (!buf || cap < MW_DUNGEON_SERIAL_SIZE ||
        d->chest_count > MW_DUNGEON_CHESTS ||
        d->enemy_count > MW_DUNGEON_ENEMIES ||
        d->door_count > MW_DUNGEON_DOORS ||
        d->key_count > MW_DUNGEON_KEYS ||
        d->trap_count > MW_DUNGEON_TRAPS)
        return 0;
    memset(buf, 0, MW_DUNGEON_SERIAL_SIZE);
    buf[0] = 0x44;                 /* 'D' */
    buf[1] = 2;
    buf[2] = (u8)d->chest_count;
    buf[3] = (u8)d->enemy_count;
    buf[4] = (u8)d->door_count;
    buf[5] = (u8)d->key_count;
    buf[6] = (u8)d->trap_count;
    for (i = 0; i < d->chest_count; ++i)
        buf[8 + i] = d->chest_looted[i];
    for (i = 0; i < d->enemy_count; ++i)
        buf[16 + i] = d->enemies[i].alive;
    for (i = 0; i < d->door_count; ++i)
        buf[28 + i] = d->doors[i].open;
    for (i = 0; i < d->key_count; ++i)
        buf[32 + i] = d->keys[i].taken;
    for (i = 0; i < d->trap_count; ++i)
        buf[36 + i] = d->traps[i].armed;
    buf[44] = (u8)(d->boss.hp < 0 ? 0 :
                   (d->boss.hp > 255 ? 255 : d->boss.hp));
    buf[45] = (u8)(d->boss.hp_max < 0 ? 0 :
                   (d->boss.hp_max > 255 ? 255 : d->boss.hp_max));
    buf[46] = d->boss.alive ? 1 : 0;
    return MW_DUNGEON_SERIAL_SIZE;
}

int mw_dungeon_deserialize(mw_dungeon *d, const u8 *buf, u32 size)
{
    int i;

    if (!buf || !d->built || buf[0] != 0x44)
        return 0;

    /* Version 1: solo cofres y enemigos (24 bytes). El resto se reconstruye
     * con el layout determinista. */
    if (size == 24 && buf[1] == 1) {
        if (buf[2] != d->chest_count || buf[3] != d->enemy_count)
            return 0;
        for (i = 0; i < d->chest_count; ++i)
            d->chest_looted[i] = buf[4 + i] ? 1 : 0;
        for (i = 0; i < d->enemy_count; ++i)
            d->enemies[i].alive = buf[12 + i] ? 1 : 0;
        for (i = 0; i < d->door_count; ++i) {
            d->doors[i].open = 0;
            d->doors[i].locked = 1;
        }
        for (i = 0; i < d->key_count; ++i)
            d->keys[i].taken = 0;
        for (i = 0; i < d->trap_count; ++i)
            d->traps[i].armed = 1;
        d->boss.hp = d->boss.hp_max;
        d->boss.alive = 1;
        return 1;
    }

    if (size != MW_DUNGEON_SERIAL_SIZE || buf[1] != 2)
        return 0;
    if (buf[2] != d->chest_count || buf[3] != d->enemy_count ||
        buf[4] != d->door_count || buf[5] != d->key_count ||
        buf[6] != d->trap_count)
        return 0;
    for (i = 0; i < d->chest_count; ++i)
        d->chest_looted[i] = buf[8 + i] ? 1 : 0;
    for (i = 0; i < d->enemy_count; ++i)
        d->enemies[i].alive = buf[16 + i] ? 1 : 0;
    for (i = 0; i < d->door_count; ++i) {
        d->doors[i].open = buf[28 + i] ? 1 : 0;
        d->doors[i].locked = d->doors[i].open ? 0 : 1;
        d->doors[i].anim = d->doors[i].open ? FX_ONE : 0;
    }
    for (i = 0; i < d->key_count; ++i)
        d->keys[i].taken = buf[32 + i] ? 1 : 0;
    for (i = 0; i < d->trap_count; ++i)
        d->traps[i].armed = buf[36 + i] ? 1 : 0;
    d->boss.hp_max = buf[45];
    if (d->boss.hp_max < 1)
        d->boss.hp_max = 60;
    d->boss.hp = buf[44];
    if (d->boss.hp > d->boss.hp_max)
        d->boss.hp = d->boss.hp_max;
    d->boss.alive = (u8)(buf[46] && d->boss.hp > 0);
    return 1;
}
