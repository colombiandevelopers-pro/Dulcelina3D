/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_particles.h - Pool estatico de particulas billboard (humo, lava, chispas).
 */
#ifndef MW_PARTICLES_H
#define MW_PARTICLES_H

#include "mw_render.h"
#include "mw_fixed.h"

#define MW_PARTICLE_MAX 192

void mw_particles_init(void);
void mw_particles_spawn_volcano(fx x, fx y, fx z, int count);
void mw_particles_update(fx dt);
void mw_particles_render(const mw_camera *cam);
int  mw_particles_count(void);

#endif
