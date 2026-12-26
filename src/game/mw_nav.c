/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_nav.c - A* sobre rejilla estatica con desempate determinista.
 */
#include "mw_nav.h"

#include <string.h>

static int nav_abs(int v)
{
    return v < 0 ? -v : v;
}

void mw_nav_init(mw_nav_grid *g)
{
    if (!g)
        return;
    memset(g, 0, sizeof(*g));
}

void mw_nav_set_blocked(mw_nav_grid *g, int x, int z, int blocked)
{
    if (!g || x < 0 || x >= MW_NAV_W || z < 0 || z >= MW_NAV_H)
        return;
    g->blocked[z * MW_NAV_W + x] = blocked ? 1 : 0;
}

int mw_nav_blocked(const mw_nav_grid *g, int x, int z)
{
    if (!g || x < 0 || x >= MW_NAV_W || z < 0 || z >= MW_NAV_H)
        return 1;
    return g->blocked[z * MW_NAV_W + x] != 0;
}

int mw_nav_find_path(mw_nav_grid *g, int sx, int sz, int tx, int tz,
                     u8 *out_x, u8 *out_z, int max_nodes)
{
    static const int dirs[4][2] = { {1, 0}, {-1, 0}, {0, 1}, {0, -1} };
    s16 open[MW_NAV_W * MW_NAV_H];
    int open_count = 0;
    int start, goal;
    int i;

    if (!g || !out_x || !out_z || max_nodes <= 0)
        return 0;
    if (sx < 0 || sx >= MW_NAV_W || sz < 0 || sz >= MW_NAV_H ||
        tx < 0 || tx >= MW_NAV_W || tz < 0 || tz >= MW_NAV_H)
        return 0;

    start = sz * MW_NAV_W + sx;
    goal = tz * MW_NAV_W + tx;
    if (g->blocked[start] || g->blocked[goal])
        return 0;

    g->tick++;
    if (g->tick == 0) {
        memset(g->seen, 0, sizeof(g->seen));
        memset(g->closed, 0, sizeof(g->closed));
        memset(g->open_stamp, 0, sizeof(g->open_stamp));
        g->tick = 1;
    }

    g->seen[start] = g->tick;
    g->cost[start] = 0;
    g->parent[start] = -1;
    g->open_stamp[start] = g->tick;
    open[open_count++] = (s16)start;

    while (open_count > 0) {
        int best = 0;
        int cur;
        int cx, cz;

        for (i = 1; i < open_count; ++i) {
            int a = open[i];
            int b = open[best];
            int ax = a % MW_NAV_W, az = a / MW_NAV_W;
            int bx = b % MW_NAV_W, bz = b / MW_NAV_W;
            s32 fa = g->cost[a] + nav_abs(ax - tx) + nav_abs(az - tz);
            s32 fb = g->cost[b] + nav_abs(bx - tx) + nav_abs(bz - tz);

            if (fa < fb || (fa == fb && a < b))
                best = i;
        }

        cur = open[best];
        open[best] = open[--open_count];
        g->open_stamp[cur] = 0;

        if (g->closed[cur] == g->tick)
            continue;
        g->closed[cur] = g->tick;

        if (cur == goal) {
            int path[MW_NAV_MAX_PATH];
            int n = 0;
            int node = goal;

            while (node >= 0 && n < MW_NAV_MAX_PATH) {
                path[n++] = node;
                node = g->parent[node];
            }
            if (node >= 0 || n > max_nodes)
                return 0;
            for (i = 0; i < n; ++i) {
                int q = path[n - 1 - i];
                out_x[i] = (u8)(q % MW_NAV_W);
                out_z[i] = (u8)(q / MW_NAV_W);
            }
            return n;
        }

        cx = cur % MW_NAV_W;
        cz = cur / MW_NAV_W;
        for (i = 0; i < 4; ++i) {
            int nx = cx + dirs[i][0];
            int nz = cz + dirs[i][1];
            int nb;
            s32 nc;

            if (nx < 0 || nx >= MW_NAV_W || nz < 0 || nz >= MW_NAV_H)
                continue;
            nb = nz * MW_NAV_W + nx;
            if (g->blocked[nb] || g->closed[nb] == g->tick)
                continue;

            nc = g->cost[cur] + 1;
            if (g->seen[nb] != g->tick || nc < g->cost[nb]) {
                g->seen[nb] = g->tick;
                g->cost[nb] = nc;
                g->parent[nb] = (s16)cur;
                if (g->open_stamp[nb] != g->tick) {
                    g->open_stamp[nb] = g->tick;
                    open[open_count++] = (s16)nb;
                }
            }
        }
    }

    return 0;
}
