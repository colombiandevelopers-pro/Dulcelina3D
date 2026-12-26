/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * main_gamecube.c - Bring-up de Nintendo GameCube (PowerPC 750CXe, libogc).
 *
 * Compila todo el nucleo en PowerPC big-endian con powerpc-eabi-gcc.
 * Definiendo MW_GC_USE_LIBOGC=1 se conecta el volcado de mw_fb (320x200 8bpp)
 * al framebuffer XFB YUY2 de libogc y la lectura de mando GameCube (PAD).
 */
#include "mw_app.h"
#include "mw_render.h"
#include "mw_palette.h"
#include "mw_input.h"
#include "mw_fixed.h"
#include "mw_audio.h"

#include <string.h>

#if defined(MW_GC_USE_LIBOGC) && MW_GC_USE_LIBOGC
#  include <gccore.h>
#  include <ogc/cache.h>
#  ifndef MW_GC_USE_GX
#    define MW_GC_USE_GX 1
#  endif
#  if MW_GC_USE_GX
#    include "../gx/mw_gx_render.h"
#  endif

static void *g_xfb[2];
static u32   g_fb_idx;
static GXRModeObj *g_rmode;
static u32   g_prev_held;

static u8 g_pal_y[256];
static s16 g_pal_u[256];
static s16 g_pal_v[256];

static void gc_pal_build(void)
{
    int i;
    for (i = 0; i < 256; ++i) {
        u32 c = mw_pal_rgb[i];
        int r = (int)((c >> 16) & 0xFFu);
        int g = (int)((c >> 8) & 0xFFu);
        int b = (int)(c & 0xFFu);
        int y = (299 * r + 587 * g + 114 * b) / 1000;
        int u = (-169 * r - 331 * g + 500 * b) / 1000;
        int v = (500 * r - 419 * g - 81 * b) / 1000;
        if (y < 16) y = 16; else if (y > 235) y = 235;
        g_pal_y[i] = (u8)y;
        g_pal_u[i] = (s16)u;
        g_pal_v[i] = (s16)v;
    }
}

static void gc_present(void)
{
    u32 *dst = (u32 *)g_xfb[g_fb_idx];
    int y, x;
    int yoff = (g_rmode->xfbHeight - MW_SCREEN_H) / 2;
    if (yoff < 0) yoff = 0;

    /* LUT precalculada: elimina ~128.000 divisiones /1000 por frame. */
    for (y = 0; y < MW_SCREEN_H; ++y) {
        const u8 *src = mw_fb + y * MW_SCREEN_W;
        u32 *row = dst + (y + yoff) * (g_rmode->fbWidth / 2);
        for (x = 0; x < MW_SCREEN_W; x += 2) {
            u8 i0 = src[x];
            u8 i1 = src[x + 1];
            int u = ((g_pal_u[i0] + g_pal_u[i1]) >> 1) + 128;
            int v = ((g_pal_v[i0] + g_pal_v[i1]) >> 1) + 128;
            if (u < 16) u = 16; else if (u > 240) u = 240;
            if (v < 16) v = 16; else if (v > 240) v = 240;
            row[x >> 1] = ((u32)g_pal_y[i0] << 24) | ((u32)u << 16) |
                          ((u32)g_pal_y[i1] << 8) | (u32)v;
        }
    }
    DCFlushRange(g_xfb[g_fb_idx],
                 (u32)g_rmode->fbWidth * (u32)g_rmode->xfbHeight * 2u);
    VIDEO_SetNextFramebuffer(g_xfb[g_fb_idx]);
    VIDEO_Flush();
    VIDEO_WaitVSync();
    g_fb_idx ^= 1u;
}

static void gc_input_read(mw_input *in)
{
    u16 btn;
    u32 held = 0;

    PAD_ScanPads();
    btn = PAD_ButtonsHeld(0);
    if (btn & PAD_BUTTON_UP)    held |= (u32)1 << MW_ACT_FORWARD;
    if (btn & PAD_BUTTON_DOWN)  held |= (u32)1 << MW_ACT_BACK;
    if (btn & PAD_BUTTON_LEFT)  held |= (u32)1 << MW_ACT_TURN_L;
    if (btn & PAD_BUTTON_RIGHT) held |= (u32)1 << MW_ACT_TURN_R;
    if (btn & PAD_BUTTON_A)     held |= (u32)1 << MW_ACT_JUMP;
    if (btn & PAD_BUTTON_B)     held |= (u32)1 << MW_ACT_INTERACT;
    if (btn & PAD_TRIGGER_L)    held |= (u32)1 << MW_ACT_LEFT;
    if (btn & PAD_TRIGGER_R)    held |= (u32)1 << MW_ACT_RIGHT;
    if (btn & PAD_BUTTON_START) held |= (u32)1 << MW_ACT_TOGGLE_SCENE;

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

#if defined(MW_GC_USE_LIBOGC) && MW_GC_USE_LIBOGC
    VIDEO_Init();
    PAD_Init();
    g_rmode = VIDEO_GetPreferredMode(NULL);
    g_xfb[0] = SYS_AllocateFramebuffer(g_rmode);
    g_xfb[1] = SYS_AllocateFramebuffer(g_rmode);
    VIDEO_Configure(g_rmode);
    VIDEO_SetNextFramebuffer(g_xfb[0]);
    VIDEO_SetBlack(FALSE);
    VIDEO_Flush();
    VIDEO_WaitVSync();
#  if MW_GC_USE_GX
    mw_gx_init(g_rmode);
#  endif
#endif
    mw_audio_init(audio_noop);
    if (!mw_app_init())
        return 1;
#if defined(MW_GC_USE_LIBOGC) && MW_GC_USE_LIBOGC && MW_GC_USE_GX
    mw_gx_register("GC_GX_3D");
#endif
    mw_app_set_scene(0);

#if defined(MW_GC_USE_LIBOGC) && MW_GC_USE_LIBOGC && !MW_GC_USE_GX
    gc_pal_build();
#endif

    memset(&in, 0, sizeof(in));

    for (;;) {
#if defined(MW_GC_USE_LIBOGC) && MW_GC_USE_LIBOGC
        gc_input_read(&in);
#endif
        mw_app_frame(&in, FX_ONE / 60, tick);
        mw_app_render();
#if defined(MW_GC_USE_LIBOGC) && MW_GC_USE_LIBOGC
#  if MW_GC_USE_GX
        mw_gx_draw_hud();
        mw_gx_present(g_xfb[g_fb_idx]);
        g_fb_idx ^= 1u;
#  else
        gc_present();
#  endif
#endif
        tick += 16;
    }

    return 0;
}
