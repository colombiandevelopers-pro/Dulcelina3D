/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * main_gba.c - Bring-up de Game Boy Advance (ARM7TDMI, devkitARM / libtonc).
 *
 * Compila todo el nucleo en perfil low-mem con arm-none-eabi-gcc.
 * NOTA: GBA dispone de 256 KB EWRAM + 32 KB IWRAM, por lo que este port es
 * de bring-up/compilacion; ejecutar el mundo 3D completo exige reducir las
 * arenas de escenas y streaming o usar un modo ligero.
 */
#include "mw_app.h"
#include "mw_render.h"
#include "mw_palette.h"
#include "mw_input.h"
#include "mw_fixed.h"
#include "mw_audio.h"

#include <string.h>

#if defined(MW_GBA_USE_LIBTONC) && MW_GBA_USE_LIBTONC
#  include <tonc.h>

static u32 g_prev_held;

static void gba_pal_build(void)
{
    int i;
    for (i = 0; i < 256; ++i) {
        u32 c = mw_pal_rgb[i];
        u16 r = (u16)(((c >> 16) & 0xFFu) >> 3);
        u16 g = (u16)(((c >> 8) & 0xFFu) >> 3);
        u16 b = (u16)((c & 0xFFu) >> 3);
        pal_bg_mem[i] = RGB15(r, g, b);
    }
}

static void gba_present(void)
{
#if MW_SCREEN_W == 240 && MW_SCREEN_H == 160
    /* Copia directa 32 bits (4 pixeles por escritura, 0 divisiones). */
    const u32 *src = (const u32 *)mw_fb;
    u32 *dst = (u32 *)vid_mem;
    int i;

    for (i = 0; i < (240 * 160) / 4; ++i)
        dst[i] = src[i];
#else
    static u8 sx_lut[240];
    static u8 sy_lut[160];
    static int lut_ready;
    u16 *dst = (u16 *)vid_mem;
    int y, x;

    if (!lut_ready) {
        for (x = 0; x < 240; ++x)
            sx_lut[x] = (u8)((x * MW_SCREEN_W) / 240);
        for (y = 0; y < 160; ++y)
            sy_lut[y] = (u8)((y * MW_SCREEN_H) / 160);
        lut_ready = 1;
    }

    for (y = 0; y < 160; ++y) {
        const u8 *src = mw_fb + sy_lut[y] * MW_SCREEN_W;
        u16 *row = dst + y * 120;
        for (x = 0; x < 120; ++x) {
            row[x] = (u16)src[sx_lut[x * 2]] |
                     ((u16)src[sx_lut[x * 2 + 1]] << 8);
        }
    }
#endif
    VBlankIntrWait();
}

static void gba_input_read(mw_input *in)
{
    u32 keys;
    u32 held = 0;

    key_poll();
    keys = key_curr_state();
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

#if defined(MW_GBA_USE_LIBTONC) && MW_GBA_USE_LIBTONC
    {
        extern u8 __sbss_start__[];
        extern u8 __sbss_end__[];
        memset(__sbss_start__, 0, (size_t)(__sbss_end__ - __sbss_start__));
    }
#endif

    mw_audio_init(audio_noop);
    if (!mw_app_init())
        return 1;
    mw_app_set_scene(0);

#if defined(MW_GBA_USE_LIBTONC) && MW_GBA_USE_LIBTONC
    irq_init(NULL);
    irq_add(II_VBLANK, NULL);
    REG_DISPCNT = DCNT_MODE4 | DCNT_BG2;
    gba_pal_build();
#endif

    memset(&in, 0, sizeof(in));

    for (;;) {
#if defined(MW_GBA_USE_LIBTONC) && MW_GBA_USE_LIBTONC
        gba_input_read(&in);
#endif
        mw_app_frame(&in, FX_ONE / 60, tick);
        mw_app_render();
#if defined(MW_GBA_USE_LIBTONC) && MW_GBA_USE_LIBTONC
        gba_present();
#endif
        tick += 16;
    }

    return 0;
}
