/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * main_ps3.c - Bring-up de PlayStation 3 (Cell PPU PowerPC64 big-endian, ps3dk).
 *
 * Compila todo el nucleo en PowerPC64 big-endian con powerpc64-ps3-elf-gcc.
 * Definiendo MW_PS3_USE_PSL1GHT=1 se puede enlazar con PSL1GHT (video RSX y
 * lectura de mando DualShock 3 mediante ioPad).
 */
#include "mw_app.h"
#include "mw_render.h"
#include "mw_palette.h"
#include "mw_input.h"
#include "mw_fixed.h"
#include "mw_audio.h"

#include <string.h>

#if defined(MW_PS3_USE_PSL1GHT) && MW_PS3_USE_PSL1GHT
#  include <io/pad.h>
static u32 g_prev_held;

static void ps3_input_read(mw_input *in)
{
    padInfo padinfo;
    padData paddata;
    u32 held = 0;

    ioPadGetInfo(&padinfo);
    if (padinfo.status[0]) {
        ioPadGetData(0, &paddata);
        if (paddata.BTN_UP)    held |= (u32)1 << MW_ACT_FORWARD;
        if (paddata.BTN_DOWN)  held |= (u32)1 << MW_ACT_BACK;
        if (paddata.BTN_LEFT)  held |= (u32)1 << MW_ACT_TURN_L;
        if (paddata.BTN_RIGHT) held |= (u32)1 << MW_ACT_TURN_R;
        if (paddata.BTN_CROSS) held |= (u32)1 << MW_ACT_JUMP;
        if (paddata.BTN_CIRCLE)held |= (u32)1 << MW_ACT_INTERACT;
        if (paddata.BTN_L1)    held |= (u32)1 << MW_ACT_LEFT;
        if (paddata.BTN_R1)    held |= (u32)1 << MW_ACT_RIGHT;
        if (paddata.BTN_START) held |= (u32)1 << MW_ACT_TOGGLE_SCENE;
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

#if defined(MW_PS3_USE_PSL1GHT) && MW_PS3_USE_PSL1GHT
    ioPadInit(7);
#endif
    mw_audio_init(audio_noop);
    if (!mw_app_init())
        return 1;
    mw_app_set_scene(0);

    memset(&in, 0, sizeof(in));

    for (;;) {
#if defined(MW_PS3_USE_PSL1GHT) && MW_PS3_USE_PSL1GHT
        ps3_input_read(&in);
#endif
        mw_app_frame(&in, FX_ONE / 60, tick);
        mw_app_render();
        tick += 16;
    }

    return 0;
}
