/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_system.c - Sistema de planetas y rebase del origen.
 */
#include "mw_system.h"
#include "mw_platform.h"

#include <string.h>

static void place_bodies(mw_system *s)
{
    const mw_vec3 base = s->rel[s->active];
    int i;

    for (i = 0; i < MW_SYSTEM_PLANETS; ++i) {
        s->planets[i].center = mw_vec3_sub(s->rel[i], base);
    }
}

void mw_system_init(mw_system *s)
{
    int i;

#if MW_PLATFORM_LOW_MEM || MW_PLATFORM_MID_MEM
    static const fx radii[MW_SYSTEM_PLANETS] = {FX(30), FX(24), FX(34)};
#else
    static const fx radii[MW_SYSTEM_PLANETS] = {FX(120), FX(90), FX(150)};
#endif
    static const u32 seeds[MW_SYSTEM_PLANETS] = {20261212u, 4242u, 9001u};

    memset(s, 0, sizeof(*s));

    s->rel[0] = mw_vec3_make(0, 0, 0);
#if MW_PLATFORM_LOW_MEM || MW_PLATFORM_MID_MEM
    s->rel[1] = mw_vec3_make(FX(169), FX(-135), FX(-24));
    s->rel[2] = mw_vec3_make(FX(-140), FX(50), FX(110));
#else
    s->rel[1] = mw_vec3_make(FX(676), FX(-540), FX(-96));
    s->rel[2] = mw_vec3_make(FX(-560), FX(200), FX(440));
#endif

    for (i = 0; i < MW_SYSTEM_PLANETS; ++i) {
        mw_planet_init(&s->planets[i], radii[i], seeds[i]);
        s->planets[i].body_id = (u8)i;
    }

    s->active = 0;
    s->rebases = 0;
    place_bodies(s);
    mw_planet_cache_clear();
}

void mw_system_set_active(mw_system *s, int index)
{
    if (index < 0 || index >= MW_SYSTEM_PLANETS)
        return;
    if (index == s->active)
        return;

    s->active = index;
    s->rebases++;
    place_bodies(s);
    mw_planet_cache_clear();
}

mw_planet *mw_system_active(mw_system *s)
{
    return &s->planets[s->active];
}

const mw_planet *mw_system_active_const(const mw_system *s)
{
    return &s->planets[s->active];
}

void mw_system_render(const mw_system *s, const mw_camera *cam)
{
    int i;

    for (i = 0; i < MW_SYSTEM_PLANETS; ++i)
        mw_planet_render(&s->planets[i], cam);
}

