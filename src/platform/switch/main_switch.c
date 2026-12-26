/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * main_switch.c - Bring-up de Nintendo Switch (AArch64, libnx).
 *
 * Compila todo el nucleo en AArch64 con aarch64-none-elf-gcc.
 * Definiendo MW_SWITCH_USE_LIBNX=1 se conecta el volcado de mw_fb (320x200 8bpp)
 * escalado a 1280x720 RGBA8888 via Framebuffer de libnx y lectura PadState.
 */
#include "mw_app.h"
#include "mw_render.h"
#include "mw_palette.h"
#include "mw_input.h"
#include "mw_fixed.h"
#include "mw_audio.h"

#include <string.h>

#if defined(MW_SWITCH_USE_LIBNX) && MW_SWITCH_USE_LIBNX
#  include <switch.h>
#  if defined(MW_SWITCH_USE_DEKO3D) && MW_SWITCH_USE_DEKO3D
#    include "mw_switch_deko.h"
#  endif

static PadState    g_pad;
static u32         g_prev_held;
#  if !(defined(MW_SWITCH_USE_DEKO3D) && MW_SWITCH_USE_DEKO3D)
static Framebuffer g_fb;
static u32         g_pal_abgr[256];
static u16         g_sx_lut[1280];
static u16         g_sy_lut[720];

static void nx_pal_build(void)
{
    int i;
    for (i = 0; i < 256; ++i) {
        u32 c = mw_pal_rgb[i];
        u32 r = (c >> 16) & 0xFFu;
        u32 g = (c >> 8) & 0xFFu;
        u32 b = c & 0xFFu;
        g_pal_abgr[i] = 0xFF000000u | (b << 16) | (g << 8) | r;
    }
    for (i = 0; i < 1280; ++i)
        g_sx_lut[i] = (u16)((i * MW_SCREEN_W) / 1280);
    for (i = 0; i < 720; ++i)
        g_sy_lut[i] = (u16)((i * MW_SCREEN_H) / 720);
}

static void nx_present(void)
{
    u32 stride = 0;
    u32 *dst = (u32 *)framebufferBegin(&g_fb, &stride);
    u32 pitch = stride / 4;
    int y, x;

    /* LUT precalculada: elimina 921.600 divisiones por frame. */
    for (y = 0; y < 720; ++y) {
        const u8 *src = mw_fb + g_sy_lut[y] * MW_SCREEN_W;
        u32 *row = dst + y * (int)pitch;
        for (x = 0; x < 1280; ++x)
            row[x] = g_pal_abgr[src[g_sx_lut[x]]];
    }
    framebufferEnd(&g_fb);
}
#  endif

static void nx_input_read(mw_input *in)
{
    u64 btn;
    u32 held = 0;

    padUpdate(&g_pad);
    btn = padGetButtons(&g_pad);
    if (btn & HidNpadButton_Up)    held |= (u32)1 << MW_ACT_FORWARD;
    if (btn & HidNpadButton_Down)  held |= (u32)1 << MW_ACT_BACK;
    if (btn & HidNpadButton_Left)  held |= (u32)1 << MW_ACT_TURN_L;
    if (btn & HidNpadButton_Right) held |= (u32)1 << MW_ACT_TURN_R;
    if (btn & HidNpadButton_A)     held |= (u32)1 << MW_ACT_JUMP;
    if (btn & HidNpadButton_B)     held |= (u32)1 << MW_ACT_INTERACT;
    if (btn & HidNpadButton_L)     held |= (u32)1 << MW_ACT_LEFT;
    if (btn & HidNpadButton_R)     held |= (u32)1 << MW_ACT_RIGHT;
    if (btn & HidNpadButton_Plus)  held |= (u32)1 << MW_ACT_TOGGLE_SCENE;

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

#if defined(MW_SWITCH_USE_LIBNX) && MW_SWITCH_USE_LIBNX
    padConfigureInput(1, HidNpadStyleSet_NpadStandard);
    padInitializeDefault(&g_pad);
#  if defined(MW_SWITCH_USE_DEKO3D) && MW_SWITCH_USE_DEKO3D
    if (mw_switch_deko_init())
        mw_switch_deko_register();
#  else
    {
        NWindow *win = nwindowGetDefault();
        framebufferCreate(&g_fb, win, 1280, 720, PIXEL_FORMAT_RGBA_8888, 2);
        framebufferMakeLinear(&g_fb);
        nx_pal_build();
    }
#  endif
#endif

    memset(&in, 0, sizeof(in));

#if defined(MW_SWITCH_USE_LIBNX) && MW_SWITCH_USE_LIBNX
    while (appletMainLoop()) {
        nx_input_read(&in);
        mw_app_frame(&in, FX_ONE / 60, tick);
#  if defined(MW_SWITCH_USE_DEKO3D) && MW_SWITCH_USE_DEKO3D
        mw_switch_deko_begin_frame();
        mw_app_render();
        mw_switch_deko_draw_hud();
        mw_switch_deko_end_frame();
#  else
        mw_app_render();
        nx_present();
#  endif
        tick += 16;
    }
#  if defined(MW_SWITCH_USE_DEKO3D) && MW_SWITCH_USE_DEKO3D
    mw_switch_deko_shutdown();
#  else
    framebufferClose(&g_fb);
#  endif
#else
    for (;;) {
        mw_app_frame(&in, FX_ONE / 60, tick);
        mw_app_render();
        tick += 16;
    }
#endif

    return 0;
}
