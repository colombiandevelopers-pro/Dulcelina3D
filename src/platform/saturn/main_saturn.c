/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * main_saturn.c - Bring-up de Sega Saturn (SH-2 big-endian, libyaul).
 *
 * Compila todo el nucleo en perfil low-mem (2 MB RAM) con sh2eb-elf-gcc.
 * Definiendo MW_SATURN_USE_YAUL=1 se conecta el volcado de paleta/framebuffer
 * a VDP2/NBG0 y lectura de pad digital SMPC mediante libyaul.
 */
#include "mw_app.h"
#include "mw_render.h"
#include "mw_palette.h"
#include "mw_input.h"
#include "mw_fixed.h"
#include "mw_audio.h"

#include <string.h>

#if defined(MW_SATURN_USE_YAUL) && MW_SATURN_USE_YAUL
#  include <yaul.h>
static smpc_peripheral_digital_t g_pad;
static u32 g_prev_held;

static void saturn_video_init(void)
{
    vdp2_scrn_bitmap_format_t fmt;
    int i;

    vdp2_tvmd_display_res_set(VDP2_TVMD_INTERLACE_NONE,
                              VDP2_TVMD_HORZ_NORMAL_A,
                              VDP2_TVMD_VERT_224);
    vdp2_scrn_back_color_set(VDP2_VRAM_ADDR(3, 0x01FFFE), RGB1555(1, 0, 0, 0));

    memset(&fmt, 0, sizeof(fmt));
    fmt.scroll_screen = VDP2_SCRN_NBG0;
    fmt.ccc = VDP2_SCRN_CCC_PALETTE_256;
    fmt.bitmap_size = VDP2_SCRN_BITMAP_SIZE_512X256;
    fmt.palette_base = VDP2_CRAM_ADDR(0);
    fmt.bitmap_base = VDP2_VRAM_ADDR(0, 0);
    vdp2_scrn_bitmap_format_set(&fmt);
    vdp2_scrn_priority_set(VDP2_SCRN_NBG0, 5);
    vdp2_scrn_display_set(VDP2_SCRN_NBG0);

    for (i = 0; i < 256; ++i) {
        u32 c = mw_pal_rgb[i];
        u8 r = (u8)(((c >> 16) & 0xFFu) >> 3);
        u8 g = (u8)(((c >> 8) & 0xFFu) >> 3);
        u8 b = (u8)((c & 0xFFu) >> 3);
        ((volatile rgb1555_t *)VDP2_CRAM_ADDR(0))[i] = RGB1555(1, r, g, b);
    }
    vdp2_sync();
    vdp2_sync_wait();
}

static void saturn_present(void)
{
    volatile u32 *vram = (volatile u32 *)VDP2_VRAM_ADDR(0, 0);
    int y, x;

    /* Copia alineada de 32 bits (4 pixeles indexados por escritura). */
    for (y = 0; y < MW_SCREEN_H; ++y) {
        const u32 *src = (const u32 *)(mw_fb + y * MW_SCREEN_W);
        volatile u32 *row = vram + y * (512 / 4);
        for (x = 0; x < MW_SCREEN_W / 4; ++x)
            row[x] = src[x];
    }
}

static void saturn_input_read(mw_input *in)
{
    u32 held = 0;

    smpc_peripheral_process();
    smpc_peripheral_digital_port(1, &g_pad);

    if (g_pad.held.button.up)    held |= (u32)1 << MW_ACT_FORWARD;
    if (g_pad.held.button.down)  held |= (u32)1 << MW_ACT_BACK;
    if (g_pad.held.button.left)  held |= (u32)1 << MW_ACT_TURN_L;
    if (g_pad.held.button.right) held |= (u32)1 << MW_ACT_TURN_R;
    if (g_pad.held.button.a)     held |= (u32)1 << MW_ACT_JUMP;
    if (g_pad.held.button.b)     held |= (u32)1 << MW_ACT_INTERACT;
    if (g_pad.held.button.l)     held |= (u32)1 << MW_ACT_LEFT;
    if (g_pad.held.button.r)     held |= (u32)1 << MW_ACT_RIGHT;
    if (g_pad.held.button.start) held |= (u32)1 << MW_ACT_TOGGLE_SCENE;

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

#if defined(MW_SATURN_USE_YAUL) && MW_SATURN_USE_YAUL
    saturn_video_init();
#endif
    mw_audio_init(audio_noop);
    if (!mw_app_init())
        return 1;
    mw_app_set_scene(0);

    memset(&in, 0, sizeof(in));

    for (;;) {
#if defined(MW_SATURN_USE_YAUL) && MW_SATURN_USE_YAUL
        saturn_input_read(&in);
#endif
        mw_app_frame(&in, FX_ONE / 60, tick);
        mw_app_render();
#if defined(MW_SATURN_USE_YAUL) && MW_SATURN_USE_YAUL
        saturn_present();
        vdp2_tvmd_vblank_in_wait();
        vdp2_tvmd_vblank_out_wait();
#endif
        tick += 16;
    }

    return 0;
}
