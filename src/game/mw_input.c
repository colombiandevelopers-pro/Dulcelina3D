/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_input.c - Mapeo teclas -> acciones.
 */
#include "mw_input.h"
#include "mw_config.h"

#include <string.h>

static u8 g_prev[MW_KEY_COUNT];
static u8 g_prev_buttons;

static void set_action(mw_input *in, int act, int down, int prev)
{
    u32 bit = (u32)1 << act;
    if (down)
        in->held |= bit;
    if (down && !prev)
        in->pressed |= bit;
}

static const u8 k_key_to_action[MW_KEY_COUNT] = {
    MW_ACT_FORWARD,     /* W     */
    MW_ACT_LEFT,        /* A     */
    MW_ACT_BACK,        /* S     */
    MW_ACT_RIGHT,       /* D     */
    MW_ACT_UP,          /* Q     */
    MW_ACT_DOWN,        /* E     */
    MW_ACT_LOOK_UP,     /* UP    */
    MW_ACT_LOOK_DOWN,   /* DOWN  */
    MW_ACT_TURN_L,      /* LEFT  */
    MW_ACT_TURN_R,      /* RIGHT */
    MW_ACT_JUMP,        /* SPACE */
    MW_ACT_RUN,         /* SHIFT */
    MW_ACT_TOGGLE_SCENE,/* TAB   */
    MW_ACT_QUIT,        /* ESC   */
    MW_ACT_DEBUG,       /* F1    */
    MW_ACT_CYCLE_PLANET,/* R     */
    MW_ACT_TOGGLE_FLIGHT,/* F    */
    MW_ACT_MARK,        /* G     */
    MW_ACT_MAP,         /* M     */
    MW_ACT_SAVE,        /* F5    */
    MW_ACT_LOAD,        /* F9    */
    MW_ACT_INTERACT,    /* H     */
    MW_ACT_TRAVEL,      /* T     */
    MW_ACT_INVENTORY,   /* I     */
    MW_ACT_USE,         /* U     */
    MW_ACT_OPT1,        /* 1     */
    MW_ACT_OPT2,        /* 2     */
    MW_ACT_OPT3,        /* 3     */
    MW_ACT_JOURNAL,     /* J     */
    MW_ACT_MUTE         /* N     */
};

void mw_input_update_mouse(mw_input *in, const u8 *keys,
                           int mouse_x, int mouse_y, u8 buttons)
{
    int i;

    in->held = 0;
    in->pressed = 0;

    for (i = 0; i < MW_KEY_COUNT; ++i)
        set_action(in, k_key_to_action[i], keys[i] != 0, g_prev[i] != 0);

    memcpy(g_prev, keys, sizeof(g_prev));

    if (mouse_x < 0) mouse_x = 0;
    if (mouse_y < 0) mouse_y = 0;
    if (mouse_x > MW_SCREEN_W - 1) mouse_x = MW_SCREEN_W - 1;
    if (mouse_y > MW_SCREEN_H - 1) mouse_y = MW_SCREEN_H - 1;
    in->mouse_x = (s16)mouse_x;
    in->mouse_y = (s16)mouse_y;
    in->mouse_buttons = buttons;
    in->mouse_clicked = (u8)(buttons & ~g_prev_buttons);
    g_prev_buttons = buttons;
}

void mw_input_update(mw_input *in, const u8 *keys)
{
    mw_input_update_mouse(in, keys, 0, 0, 0);
}
