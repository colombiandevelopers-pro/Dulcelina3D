/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * main_dc.c - Bring-up de Sega Dreamcast (SH-4 little-endian, KallistiOS).
 *
 * Compila todo el nucleo en SH-4 con sh-elf-gcc. Definiendo MW_DC_USE_KOS=1
 * se conecta el volcado de mw_fb (8bpp -> RGB565) al framebuffer de video
 * (320x240) y la lectura de mando Maple mediante KallistiOS.
 */
#include "mw_app.h"
#include "mw_render.h"
#include "mw_palette.h"
#include "mw_input.h"
#include "mw_fixed.h"
#include "mw_audio.h"

#include <string.h>

#if defined(MW_DC_USE_KOS) && MW_DC_USE_KOS
#  include <kos.h>
#  include "mw_dc_pvr.h"
static u32 g_prev_held;

static void dc_input_read(mw_input *in)
{
    maple_device_t *dev = maple_enum_type(0, MAPLE_FUNC_CONTROLLER);
    u32 held = 0;

    if (dev) {
        cont_state_t *st = (cont_state_t *)maple_dev_status(dev);
        if (st) {
            if (st->buttons & CONT_DPAD_UP)    held |= (u32)1 << MW_ACT_FORWARD;
            if (st->buttons & CONT_DPAD_DOWN)  held |= (u32)1 << MW_ACT_BACK;
            if (st->buttons & CONT_DPAD_LEFT)  held |= (u32)1 << MW_ACT_TURN_L;
            if (st->buttons & CONT_DPAD_RIGHT) held |= (u32)1 << MW_ACT_TURN_R;
            if (st->buttons & CONT_A)          held |= (u32)1 << MW_ACT_JUMP;
            if (st->buttons & CONT_B)          held |= (u32)1 << MW_ACT_INTERACT;
            if (st->ltrig > 64)                held |= (u32)1 << MW_ACT_LEFT;
            if (st->rtrig > 64)                held |= (u32)1 << MW_ACT_RIGHT;
            if (st->buttons & CONT_START)      held |= (u32)1 << MW_ACT_TOGGLE_SCENE;
        }
    }

    in->held = held;
    in->pressed = held & ~g_prev_held;
    g_prev_held = held;
}
#endif

static void audio_noop(int sfx)
{
    (void)sfx;
}

int main(void)
{
    mw_input in;
    u32 tick = 0;

#if defined(MW_DC_USE_KOS) && MW_DC_USE_KOS
    vid_set_mode(DM_640x480, PM_RGB565);
#endif
    mw_audio_init(audio_noop);
    if (!mw_app_init())
        return 1;
#if defined(MW_DC_USE_KOS) && MW_DC_USE_KOS
    if (mw_dc_pvr_init())
        mw_dc_pvr_register();
#endif
    mw_app_set_scene(0);

    memset(&in, 0, sizeof(in));

    for (;;) {
#if defined(MW_DC_USE_KOS) && MW_DC_USE_KOS
        dc_input_read(&in);
#endif
        mw_app_frame(&in, FX_ONE / 60, tick);
        mw_app_render();
#if defined(MW_DC_USE_KOS) && MW_DC_USE_KOS
        mw_dc_pvr_draw_hud();
#endif
        tick += 16;
    }

    return 0;
}
