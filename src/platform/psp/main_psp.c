/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * main_psp.c - Bring-up de PlayStation Portable (MIPS Allegrex, pspdev).
 *
 * Compila todo el nucleo en perfil low-mem con psp-gcc.
 * Definiendo MW_PSP_USE_PSPSDK=1 se conecta el volcado de mw_fb (320x200 8bpp)
 * centrado en el framebuffer de 480x272 (stride 512, ABGR8888) y lectura SceCtrl.
 */
#include "mw_app.h"
#include "mw_render.h"
#include "mw_palette.h"
#include "mw_input.h"
#include "mw_fixed.h"
#include "mw_audio.h"

#include <string.h>

#if defined(MW_PSP_USE_PSPSDK) && MW_PSP_USE_PSPSDK
#  include <pspkernel.h>
#  include <pspdisplay.h>
#  include <pspctrl.h>
#  ifndef MW_PSP_USE_GU
#    define MW_PSP_USE_GU 1
#  endif
#  if MW_PSP_USE_GU
#    include "mw_psp_gu.h"
#  endif

PSP_MODULE_INFO("Dulcelina3D", 0, 1, 0);
PSP_MAIN_THREAD_ATTR(THREAD_ATTR_USER | THREAD_ATTR_VFPU);

static u32 g_pal_abgr[256];
static u32 g_prev_held;
static u32 __attribute__((aligned(16))) g_psp_fb[512 * 272];

static void psp_pal_build(void)
{
    int i;
    for (i = 0; i < 256; ++i) {
        u32 c = mw_pal_rgb[i];
        u32 r = (c >> 16) & 0xFFu;
        u32 g = (c >> 8) & 0xFFu;
        u32 b = c & 0xFFu;
        g_pal_abgr[i] = 0xFF000000u | (b << 16) | (g << 8) | r;
    }
}

static void psp_present(void)
{
    int y, x;
    int xoff = (480 - MW_SCREEN_W) / 2;
    int yoff = (272 - MW_SCREEN_H) / 2;

    for (y = 0; y < MW_SCREEN_H; ++y) {
        const u8 *src = mw_fb + y * MW_SCREEN_W;
        u32 *row = g_psp_fb + (y + yoff) * 512 + xoff;
        for (x = 0; x < MW_SCREEN_W; ++x)
            row[x] = g_pal_abgr[src[x]];
    }
    sceKernelDcacheWritebackRange(g_psp_fb, sizeof(g_psp_fb));
    sceDisplayWaitVblankStart();
    sceDisplaySetFrameBuf(g_psp_fb, 512, PSP_DISPLAY_PIXEL_FORMAT_8888,
                          PSP_DISPLAY_SETBUF_NEXTFRAME);
}

static void psp_input_read(mw_input *in)
{
    SceCtrlData pad;
    u32 held = 0;

    sceCtrlReadBufferPositive(&pad, 1);
    if (pad.Buttons & PSP_CTRL_UP)       held |= (u32)1 << MW_ACT_FORWARD;
    if (pad.Buttons & PSP_CTRL_DOWN)     held |= (u32)1 << MW_ACT_BACK;
    if (pad.Buttons & PSP_CTRL_LEFT)     held |= (u32)1 << MW_ACT_TURN_L;
    if (pad.Buttons & PSP_CTRL_RIGHT)    held |= (u32)1 << MW_ACT_TURN_R;
    if (pad.Buttons & PSP_CTRL_CROSS)    held |= (u32)1 << MW_ACT_JUMP;
    if (pad.Buttons & PSP_CTRL_CIRCLE)   held |= (u32)1 << MW_ACT_INTERACT;
    if (pad.Buttons & PSP_CTRL_LTRIGGER) held |= (u32)1 << MW_ACT_LEFT;
    if (pad.Buttons & PSP_CTRL_RTRIGGER) held |= (u32)1 << MW_ACT_RIGHT;
    if (pad.Buttons & PSP_CTRL_START)    held |= (u32)1 << MW_ACT_TOGGLE_SCENE;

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

    mw_audio_init(audio_noop);
    if (!mw_app_init())
        return 1;
    mw_app_set_scene(0);

#if defined(MW_PSP_USE_PSPSDK) && MW_PSP_USE_PSPSDK
#  if MW_PSP_USE_GU
    mw_psp_gu_init();
    mw_psp_gu_register();
#  else
    sceDisplaySetMode(0, 480, 272);
    psp_pal_build();
#  endif
    sceCtrlSetSamplingCycle(0);
    sceCtrlSetSamplingMode(PSP_CTRL_MODE_ANALOG);
#endif

    memset(&in, 0, sizeof(in));

    for (;;) {
#if defined(MW_PSP_USE_PSPSDK) && MW_PSP_USE_PSPSDK
        psp_input_read(&in);
#endif
        mw_app_frame(&in, FX_ONE / 60, tick);
        mw_app_render();
#if defined(MW_PSP_USE_PSPSDK) && MW_PSP_USE_PSPSDK
#  if MW_PSP_USE_GU
        mw_psp_gu_draw_hud();
        mw_psp_gu_present();
#  else
        psp_present();
#  endif
#endif
        tick += 16;
    }

    return 0;
}
