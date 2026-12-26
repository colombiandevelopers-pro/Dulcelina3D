/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_system.h - Sistema de varios mini planetas con origen flotante.
 *
 * El planeta activo (donde camina el jugador) se mantiene siempre en el
 * origen (0,0,0); los demas se colocan por su posicion relativa. Al cambiar
 * de planeta activo se "rebasea" el universo: todos los cuerpos se desplazan
 * para que el nuevo activo quede en el origen. Asi las coordenadas locales
 * se mantienen pequenas aunque el sistema crezca.
 *
 * La cache de parches es compartida y esta indexada por cuerpo.
 */
#ifndef MW_SYSTEM_H
#define MW_SYSTEM_H

#include "mw_planet.h"

#define MW_SYSTEM_PLANETS 3

typedef struct {
    mw_planet planets[MW_SYSTEM_PLANETS];
    mw_vec3 rel[MW_SYSTEM_PLANETS];   /* posiciones relativas en el sistema */
    int active;
    int rebases;
} mw_system;

void mw_system_init(mw_system *s);
void mw_system_set_active(mw_system *s, int index);
void mw_system_render(const mw_system *s, const mw_camera *cam);

mw_planet *mw_system_active(mw_system *s);
const mw_planet *mw_system_active_const(const mw_system *s);

#endif /* MW_SYSTEM_H */
