/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_particles.c - Particulas sin malloc: humo/lava de un volcan.
 *
 * Se actualizan en punto fijo y se dibujan con mw_render_billboard, por lo
 * que funcionan igual en software, OpenGL y MS-DOS.
 */
#include "mw_particles.h"
#include "mw_texture.h"
#include "mw_palette.h"
#include "mw_noise.h"

typedef struct {
    fx x, y, z;
    fx vx, vy, vz;
    fx life;
    fx max_life;
    fx size;
    u8 kind;          /* 0 = humo, 1 = lava */
} mw_particle;

static MW_EWRAM_BSS mw_particle g_parts[MW_PARTICLE_MAX];
static int g_count;
static u32 g_seed = 0x51A9C3E7u;

static fx rnd(void)
{
    g_seed = g_seed * 1664525u + 1013904223u;
    return (fx)(g_seed & 0xFFFF);
}

static void spawn_one(fx x, fx y, fx z, int lava)
{
    mw_particle *p;
    int i;

    if (g_count >= MW_PARTICLE_MAX)
        return;
    /* Reutiliza el slot mas antiguo si hace falta. */
    i = g_count++;
    p = &g_parts[i];
    p->x = x + fx_mul(rnd() - FX(0.5), FX(0.6));
    p->y = y;
    p->z = z + fx_mul(rnd() - FX(0.5), FX(0.6));
    p->vx = fx_mul(rnd() - FX(0.5), FX(2.2));
    p->vz = fx_mul(rnd() - FX(0.5), FX(2.2));
    if (lava) {
        p->vy = FX(5.5) + fx_mul(rnd(), FX(5.0));
        p->max_life = FX(2.0) + fx_mul(rnd(), FX(1.8));
        p->size = FX(0.35) + fx_mul(rnd(), FX(0.5));
        p->kind = 1;
    } else {
        p->vy = FX(1.4) + fx_mul(rnd(), FX(2.8));
        p->max_life = FX(3.2) + fx_mul(rnd(), FX(3.5));
        p->size = FX(1.2) + fx_mul(rnd(), FX(2.4));
        p->kind = 0;
    }
    p->life = p->max_life;
}

void mw_particles_init(void)
{
    g_count = 0;
    g_seed = 0x51A9C3E7u;
}

void mw_particles_spawn_volcano(fx x, fx y, fx z, int count)
{
    int i;
    for (i = 0; i < count; ++i)
        spawn_one(x, y, z, (i & 3) == 0);
}

void mw_particles_update(fx dt)
{
    int i = 0;

    if (dt <= 0)
        return;
    while (i < g_count) {
        mw_particle *p = &g_parts[i];
        p->life -= dt;
        if (p->life <= 0) {
            g_parts[i] = g_parts[--g_count];
            continue;
        }
        p->x += fx_mul(p->vx, dt);
        p->y += fx_mul(p->vy, dt);
        p->z += fx_mul(p->vz, dt);
        if (p->kind == 1) {
            p->vy -= fx_mul(FX(9.8), dt);
        } else {
            p->vx = fx_mul(p->vx, FX(0.995));
            p->vz = fx_mul(p->vz, FX(0.995));
            p->size += fx_mul(FX(0.7), dt);
        }
        ++i;
    }
}

void mw_particles_render(const mw_camera *cam)
{
    int i;

    (void)cam;
    for (i = 0; i < g_count; ++i) {
        const mw_particle *p = &g_parts[i];
        fx t = fx_div(p->life, p->max_life);
        fx size = p->size;
        u8 shade;
        int tex;

        if (p->kind == 1) {
            tex = MW_TEX_LAVA;
            shade = (u8)(8 + (int)(t * 7));
            size = fx_mul(size, FX(0.6) + fx_mul(t, FX(0.4)));
        } else {
            tex = MW_TEX_SMOKE;
            shade = (u8)(5 + (int)(t * 6));
        }
        mw_render_billboard(p->x, p->y - size / 2, p->z, size, size,
                            tex, shade, 0);
    }
}

int mw_particles_count(void)
{
    return g_count;
}
