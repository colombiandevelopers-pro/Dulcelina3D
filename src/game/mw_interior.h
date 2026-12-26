/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_interior.h - Interiores simples construidos con sectores/portales.
 *
 * De momento hay una plantilla de habitación (casa/posada) con un mercader y
 * una puerta de salida. El render usa mw_portal_world_render, así que hereda
 * el recorte por portales y la iluminación del motor.
 */
#ifndef MW_INTERIOR_H
#define MW_INTERIOR_H

#include "mw_portal.h"

#define MW_INTERIOR_MINX  (-FX(8))
#define MW_INTERIOR_MAXX  ( FX(8))
#define MW_INTERIOR_MINZ  (-FX(6))
#define MW_INTERIOR_MAXZ  ( FX(6))
#define MW_INTERIOR_FLOOR 0

typedef struct {
    mw_portal_world pw;
    fx merchant_x, merchant_z;
    fx exit_x, exit_z;
    int kind;          /* 0 casa, 1 posada */
    u8 built;
} mw_interior;

void mw_interior_build(mw_interior *in, int kind);
void mw_interior_render(const mw_interior *in, const mw_camera *cam);

int mw_interior_near_merchant(const mw_interior *in, fx x, fx z);
int mw_interior_near_exit(const mw_interior *in, fx x, fx z);

#endif /* MW_INTERIOR_H */
