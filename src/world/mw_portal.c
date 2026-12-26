/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_portal.c - Geometria de sectores y recorrido recursivo por portales.
 */
#include "mw_portal.h"
#include "mw_palette.h"

#include <string.h>

/* ------------------------------------------------------------------------- */
/* Utilidades de pared                                                       */
/* ------------------------------------------------------------------------- */
static fx wall_plane(const mw_sector *s, int wall)
{
    switch (wall) {
    case MW_WALL_NX: return s->minx;
    case MW_WALL_PX: return s->maxx;
    case MW_WALL_NZ: return s->minz;
    default:         return s->maxz;
    }
}

static fx wall_umin(const mw_sector *s, int wall)
{
    return (wall == MW_WALL_NX || wall == MW_WALL_PX) ? s->minz : s->minx;
}

static fx wall_umax(const mw_sector *s, int wall)
{
    return (wall == MW_WALL_NX || wall == MW_WALL_PX) ? s->maxz : s->maxx;
}

/* Construye un punto de mundo desde coordenadas locales de pared. */
static void wall_point(const mw_sector *s, int wall, fx u, fx v, mw_vertex *out)
{
    out->u = mw_tex_uv(u);
    out->v = mw_tex_uv(v);
    out->shade = 0;
    out->fog = 0;

    switch (wall) {
    case MW_WALL_NX:
        out->x = s->minx; out->y = v; out->z = u; break;
    case MW_WALL_PX:
        out->x = s->maxx; out->y = v; out->z = u; break;
    case MW_WALL_NZ:
        out->x = u; out->y = v; out->z = s->minz; break;
    default:
        out->x = u; out->y = v; out->z = s->maxz; break;
    }
}

static void emit_quad(mw_vertex *v, int tex, u8 shade)
{
    int i;
    for (i = 0; i < 4; ++i) {
        v[i].shade = shade;
        v[i].fog = 0;
    }
    mw_render_tri(&v[0], &v[1], &v[2], tex);
    mw_render_tri(&v[0], &v[2], &v[3], tex);
}

/* Emite un rectangulo de pared en coordenadas locales (u, v). */
static void emit_wall_rect(const mw_sector *s, int wall,
                           fx ua, fx va, fx ub, fx vb, u8 tex, u8 shade)
{
    mw_vertex v[4];
    if (ub <= ua || vb <= va)
        return;
    wall_point(s, wall, ua, va, &v[0]);
    wall_point(s, wall, ub, va, &v[1]);
    wall_point(s, wall, ub, vb, &v[2]);
    wall_point(s, wall, ua, vb, &v[3]);
    emit_quad(v, tex, shade);
}

/*
 * Subdivide las paredes en parches de 2x2 unidades. Es imprescindible con
 * mapeado afin: los poligonos grandes "nadarian" demasiado (wobble extremo).
 */
static void emit_wall_rect_sub(const mw_sector *s, int wall,
                               fx ua, fx va, fx ub, fx vb, u8 tex, u8 shade)
{
    const fx step = FX(2);
    fx u;

    if (ub <= ua || vb <= va)
        return;

    for (u = ua; u < ub; u += step) {
        fx un = u + step;
        fx v;
        if (un > ub) un = ub;
        for (v = va; v < vb; v += step) {
            fx vn = v + step;
            if (vn > vb) vn = vb;
            emit_wall_rect(s, wall, u, v, un, vn, tex, shade);
        }
    }
}

static u8 wall_shade(int wall)
{
    switch (wall) {
    case MW_WALL_NX: return 12;
    case MW_WALL_PX: return 15;
    case MW_WALL_NZ: return 13;
    default:         return 14;
    }
}

/* ------------------------------------------------------------------------- */
/* Geometria del sector                                                      */
/* ------------------------------------------------------------------------- */
static void emit_floor_ceiling(const mw_sector *s)
{
    const fx step = FX(2);
    fx x, z;

    for (x = s->minx; x < s->maxx; x += step) {
        fx x2 = x + step;
        if (x2 > s->maxx) x2 = s->maxx;
        for (z = s->minz; z < s->maxz; z += step) {
            fx z2 = z + step;
            mw_vertex v[4];

            if (z2 > s->maxz) z2 = s->maxz;

            v[0].x = x;  v[0].y = s->miny; v[0].z = z;
            v[1].x = x2; v[1].y = s->miny; v[1].z = z;
            v[2].x = x2; v[2].y = s->miny; v[2].z = z2;
            v[3].x = x;  v[3].y = s->miny; v[3].z = z2;
            v[0].u = mw_tex_uv(x);  v[0].v = mw_tex_uv(z);
            v[1].u = mw_tex_uv(x2); v[1].v = mw_tex_uv(z);
            v[2].u = mw_tex_uv(x2); v[2].v = mw_tex_uv(z2);
            v[3].u = mw_tex_uv(x);  v[3].v = mw_tex_uv(z2);
            emit_quad(v, s->tex_floor, 14);

            v[0].y = v[1].y = v[2].y = v[3].y = s->maxy;
            emit_quad(v, s->tex_ceil, 11);
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Mundo de demostracion                                                     */
/* ------------------------------------------------------------------------- */
static int add_sector(mw_portal_world *pw, fx minx, fx miny, fx minz,
                      fx maxx, fx maxy, fx maxz,
                      u8 floor_tex, u8 ceil_tex, u8 wall_tex)
{
    mw_sector *s;
    int i;

    if (pw->sector_count >= MW_MAX_SECTORS)
        return -1;

    s = &pw->sectors[pw->sector_count];
    memset(s, 0, sizeof(*s));
    s->minx = minx; s->miny = miny; s->minz = minz;
    s->maxx = maxx; s->maxy = maxy; s->maxz = maxz;
    s->tex_floor = floor_tex;
    s->tex_ceil = ceil_tex;
    for (i = 0; i < 4; ++i) {
        s->tex_wall[i] = wall_tex;
        s->portal[i] = -1;
    }
    return pw->sector_count++;
}

static int add_portal(mw_portal_world *pw, int a, int b,
                      int wall_a, int wall_b,
                      fx u0, fx u1, fx v0, fx v1)
{
    mw_portal *p;
    int idx;

    if (pw->portal_count >= MW_MAX_PORTALS)
        return -1;

    idx = pw->portal_count++;
    p = &pw->portals[idx];
    p->a = (u8)a;
    p->b = (u8)b;
    p->wall_a = (u8)wall_a;
    p->wall_b = (u8)wall_b;
    p->u0 = u0; p->u1 = u1;
    p->v0 = v0; p->v1 = v1;

    pw->sectors[a].portal[wall_a] = (s8)idx;
    pw->sectors[b].portal[wall_b] = (s8)idx;
    return idx;
}

void mw_portal_world_init(mw_portal_world *pw)
{
    memset(pw, 0, sizeof(*pw));
}

void mw_portal_world_build_demo(mw_portal_world *pw)
{
    int a, b, c;

    mw_portal_world_init(pw);

    /* Sala A: -10..0 x 0..5 x -6..6 */
    a = add_sector(pw, FX(-10), 0, FX(-6), 0, FX(5), FX(6),
                   MW_TEX_FLOOR, MW_TEX_CEIL, MW_TEX_WALL_A);
    /* Sala B: 0..10 x 0..5 x -6..6 */
    b = add_sector(pw, 0, 0, FX(-6), FX(10), FX(5), FX(6),
                   MW_TEX_FLOOR, MW_TEX_CEIL, MW_TEX_WALL_B);
    /* Sala C: 0..10 x 0..5 x 6..18 */
    c = add_sector(pw, 0, 0, FX(6), FX(10), FX(5), FX(18),
                   MW_TEX_FLOOR, MW_TEX_CEIL, MW_TEX_WALL_A);

    /* Portal A(+X) <-> B(-X): apertura z=-2..2, y=0..3.5 */
    add_portal(pw, a, b, MW_WALL_PX, MW_WALL_NX,
               FX(-2), FX(2), 0, (fx)(7 << 15));
    /* Portal B(+Z) <-> C(-Z): apertura x=3..7, y=0..3.5 */
    add_portal(pw, b, c, MW_WALL_PZ, MW_WALL_NZ,
               FX(3), FX(7), 0, (fx)(7 << 15));
}

/* ------------------------------------------------------------------------- */
/* Render recursivo                                                          */
/* ------------------------------------------------------------------------- */
static int portal_facing(const mw_sector *s, int wall, const mw_camera *cam)
{
    fx plane = wall_plane(s, wall);
    switch (wall) {
    case MW_WALL_NX: return cam->x > plane;
    case MW_WALL_PX: return cam->x < plane;
    case MW_WALL_NZ: return cam->z > plane;
    default:         return cam->z < plane;
    }
}

/* Rellena los 4 vertices del portal en el lado del sector s. */
static void portal_quad(const mw_sector *s, int wall, const mw_portal *p,
                        mw_vertex pts[4])
{
    wall_point(s, wall, p->u0, p->v0, &pts[0]);
    wall_point(s, wall, p->u1, p->v0, &pts[1]);
    wall_point(s, wall, p->u1, p->v1, &pts[2]);
    wall_point(s, wall, p->u0, p->v1, &pts[3]);
}

static void sector_geometry(const mw_portal_world *pw, int sid)
{
    const mw_sector *s = &pw->sectors[sid];
    int wall;

    emit_floor_ceiling(s);

    for (wall = 0; wall < 4; ++wall) {
        fx umin = wall_umin(s, wall);
        fx umax = wall_umax(s, wall);
        fx vmin = s->miny;
        fx vmax = s->maxy;
        u8 shade = wall_shade(wall);
        u8 tex = s->tex_wall[wall];
        int pidx = s->portal[wall];

        if (pidx >= 0) {
            const mw_portal *p = &pw->portals[pidx];
            fx pu0 = p->u0, pu1 = p->u1;
            fx pv0 = p->v0, pv1 = p->v1;

            if (pu0 < umin) pu0 = umin;
            if (pu1 > umax) pu1 = umax;
            if (pv0 < vmin) pv0 = vmin;
            if (pv1 > vmax) pv1 = vmax;

            /* Izquierda, derecha, abajo, arriba del agujero. */
            emit_wall_rect_sub(s, wall, umin, vmin, pu0, vmax, tex, shade);
            emit_wall_rect_sub(s, wall, pu1, vmin, umax, vmax, tex, shade);
            emit_wall_rect_sub(s, wall, pu0, vmin, pu1, pv0, tex, shade);
            emit_wall_rect_sub(s, wall, pu0, pv1, pu1, vmax, tex, shade);
        } else {
            emit_wall_rect_sub(s, wall, umin, vmin, umax, vmax, tex, shade);
        }
    }
}

static void render_sector(const mw_portal_world *pw, int sid,
                          const mw_region *region, const mw_camera *cam,
                          int depth, u8 *visited, int visited_n)
{
    const mw_sector *s;
    int wall;
    int i;

    if (sid < 0 || sid >= pw->sector_count)
        return;
    if (depth > MW_PORTAL_DEPTH)
        return;

    s = &pw->sectors[sid];
    if (depth > 0) {
        fx cx = (s->minx + s->maxx) / 2;
        fx cy = (s->miny + s->maxy) / 2;
        fx cz = (s->minz + s->maxz) / 2;
        fx rx = (s->maxx - s->minx) / 2;
        fx ry = (s->maxy - s->miny) / 2;
        fx rz = (s->maxz - s->minz) / 2;
        fx rad = rx + ry + rz;
        if (!mw_render_sphere_visible(cx, cy, cz, rad, 0))
            return;
    }
    mw_render_set_region(region);
    sector_geometry(pw, sid);

    if (depth >= MW_PORTAL_DEPTH)
        return;

    for (wall = 0; wall < 4; ++wall) {
        int pidx = s->portal[wall];
        const mw_portal *p;
        int other;
        int dup = 0;
        mw_vertex pts[4];
        mw_region child;

        if (pidx < 0)
            continue;
        p = &pw->portals[pidx];
        other = (p->a == sid) ? p->b : p->a;

        for (i = 0; i < visited_n; ++i) {
            if (visited[i] == (u8)other) {
                dup = 1;
                break;
            }
        }
        if (dup)
            continue;
        if (!portal_facing(s, wall, cam))
            continue;

        portal_quad(s, wall, p, pts);
        if (!mw_render_project_region(cam, pts, 4, region, &child))
            continue;

        visited[visited_n] = (u8)sid;
        render_sector(pw, other, &child, cam, depth + 1,
                      visited, visited_n + 1);
    }

    mw_render_set_region(region);
}

void mw_portal_world_render(const mw_portal_world *pw, const mw_camera *cam)
{
    mw_region screen;
    u8 visited[MW_PORTAL_DEPTH + 1];
    int start;

    if (pw->sector_count <= 0)
        return;

    start = mw_portal_find_sector(pw, cam->x, cam->y, cam->z);
    if (start < 0)
        start = 0;

    mw_region_screen(&screen);
    visited[0] = (u8)start;
    render_sector(pw, start, &screen, cam, 0, visited, 1);
}

int mw_portal_find_sector(const mw_portal_world *pw, fx x, fx y, fx z)
{
    int i;
    for (i = 0; i < pw->sector_count; ++i) {
        const mw_sector *s = &pw->sectors[i];
        if (x >= s->minx && x <= s->maxx &&
            y >= s->miny && y <= s->maxy &&
            z >= s->minz && z <= s->maxz)
            return i;
    }
    return -1;
}
