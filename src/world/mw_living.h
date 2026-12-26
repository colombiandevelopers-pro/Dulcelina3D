/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_living.h - Mundo vivo de escritorio: pueblo, carreteras, mar, coches,
 * personas, aviones, barcos y un volcan con particulas.
 *
 * Las entidades se dibujan con modelos MDL3. En hardware se puede usar el
 * backend de instancing (mw_model_draw_instances); en software cae al dibujo
 * por modelo.
 */
#ifndef MW_LIVING_H
#define MW_LIVING_H

#include "mw_render.h"
#include "mw_model.h"

typedef struct {
    mw_model_asset *house;
    mw_model_asset *car;
    mw_model_asset *van;
    mw_model_asset *person;
    mw_model_asset *plane;
    mw_model_asset *boat;

    fx time;
    fx spawn_timer;
    fx sea_level;
    int ready;
} mw_living;

void mw_living_init(mw_living *l);
void mw_living_update(mw_living *l, fx dt);
void mw_living_render(mw_living *l, const mw_camera *cam);
int  mw_living_underwater(const mw_living *l, const mw_camera *cam);
fx   mw_living_sea_level(const mw_living *l);

#endif
