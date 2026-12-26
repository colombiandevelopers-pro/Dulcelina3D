/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * main_3ds.c - Bring-up de Nintendo 3DS (ARM11 MPCore, libctru).
 *
 * Compila todo el nucleo en ARMv6K con arm-none-eabi-gcc.
 * Definiendo MW_3DS_USE_LIBCTRU=1 se conecta el volcado de mw_fb (320x200 8bpp)
 * a la pantalla superior (400x240 BGR8 rotada 90 grados) y lectura HID.
 */
#include "mw_app.h"
#include "mw_render.h"
#include "mw_palette.h"
#include "mw_input.h"
#include "mw_fixed.h"
#include "mw_audio.h"

#include <string.h>

#if defined(MW_3DS_USE_LIBCTRU) && MW_3DS_USE_LIBCTRU
#  include <3ds.h>
#  if defined(MW_3DS_USE_C3D) && MW_3DS_USE_C3D
#    include "mw_3ds_c3d.h"
#  endif

static u32 g_prev_held;
#  if !(defined(MW_3DS_USE_C3D) && MW_3DS_USE_C3D)
static u8  g_pal_bgr[256][3];

static void ctr_pal_build(void)
{
    int i;
    for (i = 0; i < 256; ++i) {
        u32 c = mw_pal_rgb[i];
        g_pal_bgr[i][0] = (u8)(c & 0xFFu);
        g_pal_bgr[i][1] = (u8)((c >> 8) & 0xFFu);
        g_pal_bgr[i][2] = (u8)((c >> 16) & 0xFFu);
    }
}

static void ctr_present(void)
{
    u8 *fb = gfxGetFramebuffer(GFX_TOP, GFX_LEFT, NULL, NULL);
    int tx, ty, x, y;
    int xoff = (400 - MW_SCREEN_W) / 2;
    int yoff = (240 - MW_SCREEN_H) / 2;

    /* Rotacion por bloques 8x8 con LUT BGR para mejorar localidad de cache L1. */
    for (ty = 0; ty < MW_SCREEN_H; ty += 8) {
        int yend = (ty + 8 < MW_SCREEN_H) ? (ty + 8) : MW_SCREEN_H;
        for (tx = 0; tx < MW_SCREEN_W; tx += 8) {
            int xend = (tx + 8 < MW_SCREEN_W) ? (tx + 8) : MW_SCREEN_W;
            for (y = ty; y < yend; ++y) {
                const u8 *src = mw_fb + y * MW_SCREEN_W;
                int dy = 239 - (y + yoff);
                for (x = tx; x < xend; ++x) {
                    const u8 *rgb = g_pal_bgr[src[x]];
                    u8 *p = fb + (((x + xoff) * 240 + dy) * 3);
                    p[0] = rgb[0];
                    p[1] = rgb[1];
                    p[2] = rgb[2];
                }
            }
        }
    }
    gfxFlushBuffers();
    gfxSwapBuffers();
    gspWaitForVBlank();
}
#  endif

static void ctr_input_read(mw_input *in)
{
    u32 keys;
    u32 held = 0;

    hidScanInput();
    keys = hidKeysHeld();
    if (keys & KEY_UP)    held |= (u32)1 << MW_ACT_FORWARD;
    if (keys & KEY_DOWN)  held |= (u32)1 << MW_ACT_BACK;
    if (keys & KEY_LEFT)  held |= (u32)1 << MW_ACT_TURN_L;
    if (keys & KEY_RIGHT) held |= (u32)1 << MW_ACT_TURN_R;
    if (keys & KEY_A)     held |= (u32)1 << MW_ACT_JUMP;
    if (keys & KEY_B)     held |= (u32)1 << MW_ACT_INTERACT;
    if (keys & KEY_L)     held |= (u32)1 << MW_ACT_LEFT;
    if (keys & KEY_R)     held |= (u32)1 << MW_ACT_RIGHT;
    if (keys & KEY_START) held |= (u32)1 << MW_ACT_TOGGLE_SCENE;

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

#if defined(MW_3DS_USE_LIBCTRU) && MW_3DS_USE_LIBCTRU
    gfxInitDefault();
    gfxSetDoubleBuffering(GFX_TOP, true);
#endif
    mw_audio_init(audio_noop);
    if (!mw_app_init())
        return 1;
#if defined(MW_3DS_USE_C3D) && MW_3DS_USE_C3D
    if (mw_3ds_c3d_init())
        mw_3ds_c3d_register();
#endif
    mw_app_set_scene(0);

#if defined(MW_3DS_USE_LIBCTRU) && MW_3DS_USE_LIBCTRU
#  if !(defined(MW_3DS_USE_C3D) && MW_3DS_USE_C3D)
    ctr_pal_build();
#  endif
#endif

    memset(&in, 0, sizeof(in));

#if defined(MW_3DS_USE_LIBCTRU) && MW_3DS_USE_LIBCTRU
    while (aptMainLoop()) {
        ctr_input_read(&in);
        mw_app_frame(&in, FX_ONE / 60, tick);
#  if defined(MW_3DS_USE_C3D) && MW_3DS_USE_C3D
        mw_3ds_c3d_begin_frame();
        mw_app_render();
        mw_3ds_c3d_draw_hud();
        mw_3ds_c3d_end_frame();
#  else
        mw_app_render();
        ctr_present();
#  endif
        tick += 16;
    }
#  if defined(MW_3DS_USE_C3D) && MW_3DS_USE_C3D
    mw_3ds_c3d_shutdown();
#  endif
    gfxExit();
#else
    for (;;) {
        mw_app_frame(&in, FX_ONE / 60, tick);
        mw_app_render();
        tick += 16;
    }
#endif

    return 0;
}
