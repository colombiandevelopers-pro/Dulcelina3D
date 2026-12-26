/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * main_n64.c - Nintendo 64 (libdragon, MIPS64 big-endian).
 *
 * Por defecto usa el backend 3D hardware nativo RDPQ (MW_N64_USE_RDPQ=1).
 * Compilando con -DMW_N64_USE_RDPQ=0 vuelve al rasterizador software 8bpp.
 */
#include "mw_app.h"
#include "mw_render.h"
#include "mw_palette.h"
#include "mw_input.h"
#include "mw_fixed.h"
#include "mw_audio.h"

#ifndef MW_N64_USE_RDPQ
#define MW_N64_USE_RDPQ 1
#endif

#if MW_N64_USE_RDPQ
#include "mw_n64_rdpq.h"
#endif

#include <libdragon.h>
#include <string.h>

#if !MW_N64_USE_RDPQ
static u16 g_pal5551[256];
#endif
static u32 g_prev_held;

static void audio_noop(int sfx)
{
    (void)sfx;
}

#if !MW_N64_USE_RDPQ
static void pal_build(void)
{
    int i;
    for (i = 0; i < 256; ++i) {
        u32 c = mw_pal_rgb[i];
        u16 r = (u16)(((c >> 16) & 0xFFu) >> 3);
        u16 g = (u16)(((c >> 8) & 0xFFu) >> 3);
        u16 b = (u16)((c & 0xFFu) >> 3);
        g_pal5551[i] = (u16)((r << 11) | (g << 6) | (b << 1) | 1u);
    }
}

static void present(surface_t *disp)
{
    u16 *dst = (u16 *)disp->buffer;
    int y, x;
    int yoff = (disp->height - MW_SCREEN_H) / 2;

    if (yoff < 0)
        yoff = 0;

    /* Escritura emparejada big-endian de 32 bits (2 pixeles RGBA5551). */
    for (y = 0; y < MW_SCREEN_H; ++y) {
        const u8 *src = mw_fb + y * MW_SCREEN_W;
        u32 *row = (u32 *)(dst + (y + yoff) * disp->width);
        for (x = 0; x < MW_SCREEN_W; x += 2) {
            u32 p0 = g_pal5551[src[x]];
            u32 p1 = g_pal5551[src[x + 1]];
            row[x >> 1] = (p0 << 16) | p1;
        }
    }
}
#endif

static void input_read(mw_input *in)
{
    joypad_buttons_t btn;
    u32 held = 0;

    joypad_poll();
    btn = joypad_get_buttons(JOYPAD_PORT_1);

    if (btn.d_up)      held |= (u32)1 << MW_ACT_FORWARD;
    if (btn.d_down)    held |= (u32)1 << MW_ACT_BACK;
    if (btn.d_left)    held |= (u32)1 << MW_ACT_TURN_L;
    if (btn.d_right)   held |= (u32)1 << MW_ACT_TURN_R;
    if (btn.c_up)      held |= (u32)1 << MW_ACT_LOOK_UP;
    if (btn.c_down)    held |= (u32)1 << MW_ACT_LOOK_DOWN;
    if (btn.c_left)    held |= (u32)1 << MW_ACT_LEFT;
    if (btn.c_right)   held |= (u32)1 << MW_ACT_RIGHT;
    if (btn.a)         held |= (u32)1 << MW_ACT_JUMP;
    if (btn.b)         held |= (u32)1 << MW_ACT_INTERACT;
    if (btn.l)         held |= (u32)1 << MW_ACT_RUN;
    if (btn.r)         held |= (u32)1 << MW_ACT_TOGGLE_FLIGHT;
    if (btn.z)         held |= (u32)1 << MW_ACT_CYCLE_PLANET;
    if (btn.start)     held |= (u32)1 << MW_ACT_TOGGLE_SCENE;

    in->held = held;
    in->pressed = held & ~g_prev_held;
    in->mouse_x = MW_SCREEN_W / 2;
    in->mouse_y = MW_SCREEN_H / 2;
    in->mouse_buttons = 0;
    in->mouse_clicked = 0;
    g_prev_held = held;
}

int main(void)
{
    mw_input in;
    u32 tick = 0;

    display_init(RESOLUTION_320x240, DEPTH_16_BPP, 2, GAMMA_NONE,
                 FILTERS_RESAMPLE);
    joypad_init();
    mw_audio_init(audio_noop);
#if !MW_N64_USE_RDPQ
    pal_build();
#endif

    if (!mw_app_init())
        return 1;
#if MW_N64_USE_RDPQ
    mw_n64_rdpq_init();
    mw_n64_rdpq_register();
#endif
    mw_app_set_scene(0);

    memset(&in, 0, sizeof(in));

    for (;;) {
        surface_t *disp = display_get();
        input_read(&in);
        mw_app_frame(&in, FX_ONE / 60, tick);
#if MW_N64_USE_RDPQ
        mw_n64_rdpq_begin_frame(disp);
        mw_app_render();
        mw_n64_rdpq_draw_hud();
        mw_n64_rdpq_end_frame();
#else
        mw_app_render();
        present(disp);
        display_show(disp);
#endif
        tick += 16;
    }

    return 0;
}
