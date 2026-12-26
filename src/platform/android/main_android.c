/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * main_android.c - Bring-up de Android (AArch64, Android NDK NativeActivity).
 *
 * Compila todo el nucleo en ARM64 Android con aarch64-linux-android24-clang.
 * Definiendo MW_ANDROID_USE_NDK=1 se conecta el volcado de mw_fb (320x200 8bpp)
 * a ANativeWindow (RGBA_8888) y entrada de eventos via android_native_app_glue.
 */
#include "mw_app.h"
#include "mw_render.h"
#include "mw_palette.h"
#include "mw_input.h"
#include "mw_fixed.h"
#include "mw_audio.h"

#include <string.h>

#if defined(MW_ANDROID_USE_NDK) && MW_ANDROID_USE_NDK
#  include <android/native_window.h>

static u32 g_pal_abgr[256];

static void android_pal_build(void)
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

void mw_android_present(ANativeWindow *win)
{
    ANativeWindow_Buffer buf;
    int y, x;

    if (!win)
        return;
    if (ANativeWindow_lock(win, &buf, NULL) != 0)
        return;
    if (buf.bits && buf.width > 0 && buf.height > 0) {
        u32 *dst = (u32 *)buf.bits;
        for (y = 0; y < buf.height; ++y) {
            int sy = (y * MW_SCREEN_H) / buf.height;
            const u8 *src = mw_fb + sy * MW_SCREEN_W;
            u32 *row = dst + y * buf.stride;
            for (x = 0; x < buf.width; ++x) {
                int sx = (x * MW_SCREEN_W) / buf.width;
                row[x] = g_pal_abgr[src[sx]];
            }
        }
    }
    ANativeWindow_unlockAndPost(win);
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

#if defined(MW_ANDROID_USE_NDK) && MW_ANDROID_USE_NDK
    android_pal_build();
#endif

    memset(&in, 0, sizeof(in));

    for (;;) {
        mw_app_frame(&in, FX_ONE / 60, tick);
        mw_app_render();
        tick += 16;
    }

    return 0;
}
