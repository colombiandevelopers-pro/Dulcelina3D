/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * main_portmaster.c - Bring-up de PortMaster (AArch64 Linux, SDL2).
 *
 * Compila todo el nucleo en AArch64 Linux usando SDL2 para presentar mw_fb
 * (320x200 8bpp -> RGBA8888) y leer teclado/gamepad.
 */
#include "mw_app.h"
#include "mw_render.h"
#include "mw_palette.h"
#include "mw_input.h"
#include "mw_fixed.h"
#include "mw_audio.h"

#include <string.h>

#if defined(MW_PM_USE_SDL2) && MW_PM_USE_SDL2
#  include <SDL2/SDL.h>

static u32 g_pal_argb[256];
static u32 g_argb[MW_FB_PIXELS];
static u32 g_prev_held;

static void pm_pal_build(void)
{
    int i;
    for (i = 0; i < 256; ++i)
        g_pal_argb[i] = 0xFF000000u | (mw_pal_rgb[i] & 0x00FFFFFFu);
}

static int pm_input_read(mw_input *in)
{
    SDL_Event ev;
    const Uint8 *ks;
    u32 held = 0;

    while (SDL_PollEvent(&ev)) {
        if (ev.type == SDL_QUIT)
            return 0;
    }

    ks = SDL_GetKeyboardState(NULL);
    if (ks[SDL_SCANCODE_W] || ks[SDL_SCANCODE_UP])    held |= (u32)1 << MW_ACT_FORWARD;
    if (ks[SDL_SCANCODE_S] || ks[SDL_SCANCODE_DOWN])  held |= (u32)1 << MW_ACT_BACK;
    if (ks[SDL_SCANCODE_A])                           held |= (u32)1 << MW_ACT_LEFT;
    if (ks[SDL_SCANCODE_D])                           held |= (u32)1 << MW_ACT_RIGHT;
    if (ks[SDL_SCANCODE_LEFT])                        held |= (u32)1 << MW_ACT_TURN_L;
    if (ks[SDL_SCANCODE_RIGHT])                       held |= (u32)1 << MW_ACT_TURN_R;
    if (ks[SDL_SCANCODE_SPACE])                       held |= (u32)1 << MW_ACT_JUMP;
    if (ks[SDL_SCANCODE_LSHIFT])                      held |= (u32)1 << MW_ACT_RUN;
    if (ks[SDL_SCANCODE_H] || ks[SDL_SCANCODE_E])     held |= (u32)1 << MW_ACT_INTERACT;
    if (ks[SDL_SCANCODE_TAB])                         held |= (u32)1 << MW_ACT_TOGGLE_SCENE;

    in->held = held;
    in->pressed = held & ~g_prev_held;
    g_prev_held = held;
    return 1;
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
    memset(&in, 0, sizeof(in));

#if defined(MW_PM_USE_SDL2) && MW_PM_USE_SDL2
    SDL_Init(SDL_INIT_VIDEO | SDL_INIT_GAMECONTROLLER);
    SDL_Window *win = SDL_CreateWindow("Dulcelina 3D",
                                       SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                                       640, 480, SDL_WINDOW_FULLSCREEN_DESKTOP);
    SDL_Renderer *ren = SDL_CreateRenderer(win, -1, SDL_RENDERER_ACCELERATED);
    SDL_Texture *tex = SDL_CreateTexture(ren, SDL_PIXELFORMAT_ARGB8888,
                                         SDL_TEXTUREACCESS_STREAMING,
                                         MW_SCREEN_W, MW_SCREEN_H);
    pm_pal_build();
    while (pm_input_read(&in)) {
        int i;
        mw_app_frame(&in, FX_ONE / 60, tick);
        mw_app_render();
        for (i = 0; i < MW_FB_PIXELS; ++i)
            g_argb[i] = g_pal_argb[mw_fb[i]];
        SDL_UpdateTexture(tex, NULL, g_argb, MW_SCREEN_W * (int)sizeof(u32));
        SDL_RenderClear(ren);
        SDL_RenderCopy(ren, tex, NULL, NULL);
        SDL_RenderPresent(ren);
        tick += 16;
    }
    SDL_DestroyTexture(tex);
    SDL_DestroyRenderer(ren);
    SDL_DestroyWindow(win);
    SDL_Quit();
#else
    for (;;) {
        mw_app_frame(&in, FX_ONE / 60, tick);
        mw_app_render();
        tick += 16;
    }
#endif

    return 0;
}
