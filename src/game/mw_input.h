/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_input.h - Entrada abstracta por acciones.
 *
 * Los backends solo rellenan mw_keys[] con los indices MW_KEY_*.
 * El juego trabaja con acciones (MW_ACT_*), lo que permite portar los
 * controles a PS1/Dreamcast/N64 sin tocar la logica.
 */
#ifndef MW_INPUT_H
#define MW_INPUT_H

#include "mw_types.h"

enum {
    MW_KEY_W = 0,
    MW_KEY_A,
    MW_KEY_S,
    MW_KEY_D,
    MW_KEY_Q,
    MW_KEY_E,
    MW_KEY_UP,
    MW_KEY_DOWN,
    MW_KEY_LEFT,
    MW_KEY_RIGHT,
    MW_KEY_SPACE,
    MW_KEY_SHIFT,
    MW_KEY_TAB,
    MW_KEY_ESC,
    MW_KEY_F1,
    MW_KEY_R,
    MW_KEY_F,
    MW_KEY_G,
    MW_KEY_M,
    MW_KEY_F5,
    MW_KEY_F9,
    MW_KEY_H,
    MW_KEY_T,
    MW_KEY_I,
    MW_KEY_U,
    MW_KEY_1,
    MW_KEY_2,
    MW_KEY_3,
    MW_KEY_J,
    MW_KEY_N,
    MW_KEY_COUNT
};

enum {
    MW_ACT_FORWARD = 0,
    MW_ACT_BACK,
    MW_ACT_LEFT,
    MW_ACT_RIGHT,
    MW_ACT_TURN_L,
    MW_ACT_TURN_R,
    MW_ACT_LOOK_UP,
    MW_ACT_LOOK_DOWN,
    MW_ACT_UP,
    MW_ACT_DOWN,
    MW_ACT_JUMP,
    MW_ACT_RUN,
    MW_ACT_TOGGLE_SCENE,
    MW_ACT_QUIT,
    MW_ACT_DEBUG,
    MW_ACT_CYCLE_PLANET,
    MW_ACT_TOGGLE_FLIGHT,
    MW_ACT_MARK,
    MW_ACT_MAP,
    MW_ACT_SAVE,
    MW_ACT_LOAD,
    MW_ACT_INTERACT,
    MW_ACT_TRAVEL,
    MW_ACT_INVENTORY,
    MW_ACT_USE,
    MW_ACT_OPT1,
    MW_ACT_OPT2,
    MW_ACT_OPT3,
    MW_ACT_JOURNAL,
    MW_ACT_MUTE,
    MW_ACT_COUNT
};

typedef struct {
    u32 held;      /* acciones mantenidas  */
    u32 pressed;   /* acciones recien pulsadas */
    s16 mouse_x;   /* 0..319 en pixeles del framebuffer */
    s16 mouse_y;   /* 0..199 */
    u8  mouse_buttons;  /* bit 0 = izquierdo, bit 1 = derecho */
    u8  mouse_clicked;  /* botones pulsados este frame */
} mw_input;

/* keys[] tiene MW_KEY_COUNT entradas (0/1). */
void mw_input_update(mw_input *in, const u8 *keys);

/* Actualiza teclado y raton (x/y en coordenadas del framebuffer). */
void mw_input_update_mouse(mw_input *in, const u8 *keys,
                           int mouse_x, int mouse_y, u8 buttons);

#endif /* MW_INPUT_H */
