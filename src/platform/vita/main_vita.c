/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * main_vita.c - Bring-up de PlayStation Vita (ARMv7-A Cortex-A9, VitaSDK).
 *
 * Compila todo el nucleo en ARMv7-A con arm-vita-eabi-gcc.
 * Definiendo MW_VITA_USE_VITASDK=1 se conecta el volcado de mw_fb (320x200 8bpp)
 * escalado al framebuffer de 960x544 ABGR8888 via SceDisplay y lectura SceCtrl.
 */
#include "mw_app.h"
#include "mw_render.h"
#include "mw_palette.h"
#include "mw_input.h"
#include "mw_fixed.h"
#include "mw_audio.h"

#include <string.h>

#if defined(MW_VITA_USE_VITASDK) && MW_VITA_USE_VITASDK
#  include <psp2/display.h>
#  include <psp2/ctrl.h>
#  include <psp2/kernel/sysmem.h>
#  include <psp2/kernel/processmgr.h>

static SceUID g_fb_uid;
static u32   *g_fb_base;
static u32    g_pal_abgr[256];
static u16    g_sx_lut[960];
static u16    g_sy_lut[544];
static u32    g_prev_held;

static void vita_pal_build(void)
{
    int i;
    for (i = 0; i < 256; ++i) {
        u32 c = mw_pal_rgb[i];
        u32 r = (c >> 16) & 0xFFu;
        u32 g = (c >> 8) & 0xFFu;
        u32 b = c & 0xFFu;
        g_pal_abgr[i] = 0xFF000000u | (b << 16) | (g << 8) | r;
    }
    for (i = 0; i < 960; ++i)
        g_sx_lut[i] = (u16)((i * MW_SCREEN_W) / 960);
    for (i = 0; i < 544; ++i)
        g_sy_lut[i] = (u16)((i * MW_SCREEN_H) / 544);
}

static void vita_present(void)
{
    SceDisplayFrameBuf fb;
    int y, x;

    /* LUT precalculada: elimina 522.240 divisiones por frame. */
    for (y = 0; y < 544; ++y) {
        const u8 *src = mw_fb + g_sy_lut[y] * MW_SCREEN_W;
        u32 *row = g_fb_base + y * 960;
        for (x = 0; x < 960; ++x)
            row[x] = g_pal_abgr[src[g_sx_lut[x]]];
    }

    memset(&fb, 0, sizeof(fb));
    fb.size = sizeof(fb);
    fb.base = g_fb_base;
    fb.pitch = 960;
    fb.pixelformat = SCE_DISPLAY_PIXELFORMAT_A8B8G8R8;
    fb.width = 960;
    fb.height = 544;
    sceDisplaySetFrameBuf(&fb, SCE_DISPLAY_SETBUF_NEXTFRAME);
    sceDisplayWaitVblankStart();
}

static void vita_input_read(mw_input *in)
{
    SceCtrlData pad;
    u32 held = 0;

    sceCtrlPeekBufferPositive(0, &pad, 1);
    if (pad.buttons & SCE_CTRL_UP)       held |= (u32)1 << MW_ACT_FORWARD;
    if (pad.buttons & SCE_CTRL_DOWN)     held |= (u32)1 << MW_ACT_BACK;
    if (pad.buttons & SCE_CTRL_LEFT)     held |= (u32)1 << MW_ACT_TURN_L;
    if (pad.buttons & SCE_CTRL_RIGHT)    held |= (u32)1 << MW_ACT_TURN_R;
    if (pad.buttons & SCE_CTRL_CROSS)    held |= (u32)1 << MW_ACT_JUMP;
    if (pad.buttons & SCE_CTRL_CIRCLE)   held |= (u32)1 << MW_ACT_INTERACT;
    if (pad.buttons & SCE_CTRL_LTRIGGER) held |= (u32)1 << MW_ACT_LEFT;
    if (pad.buttons & SCE_CTRL_RTRIGGER) held |= (u32)1 << MW_ACT_RIGHT;
    if (pad.buttons & SCE_CTRL_START)    held |= (u32)1 << MW_ACT_TOGGLE_SCENE;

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

#if defined(MW_VITA_USE_VITASDK) && MW_VITA_USE_VITASDK
    g_fb_uid = sceKernelAllocMemBlock("fb", SCE_KERNEL_MEMBLOCK_TYPE_USER_CDRAM_RW,
                                      2 * 1024 * 1024, NULL);
    sceKernelGetMemBlockBase(g_fb_uid, (void **)&g_fb_base);
    sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG);
    vita_pal_build();
#endif

    memset(&in, 0, sizeof(in));

    for (;;) {
#if defined(MW_VITA_USE_VITASDK) && MW_VITA_USE_VITASDK
        vita_input_read(&in);
#endif
        mw_app_frame(&in, FX_ONE / 60, tick);
        mw_app_render();
#if defined(MW_VITA_USE_VITASDK) && MW_VITA_USE_VITASDK
        vita_present();
#endif
        tick += 16;
    }

    return 0;
}
