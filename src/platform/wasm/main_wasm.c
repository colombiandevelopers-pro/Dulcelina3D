/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * main_wasm.c - Bring-up de WebAssembly (Emscripten + SDL2).
 *
 * Compila todo el nucleo a WebAssembly con emcc. Definiendo MW_WASM_USE_SDL2=1
 * se conecta el volcado de mw_fb (320x200 8bpp -> RGBA8888) a un canvas SDL2
 * y la lectura de teclado mediante el bucle de emscripten_set_main_loop().
 */
#include "mw_app.h"
#include "mw_render.h"
#include "mw_palette.h"
#include "mw_input.h"
#include "mw_fixed.h"
#include "mw_audio.h"

#include <string.h>

#if defined(MW_WASM_USE_SDL2) && MW_WASM_USE_SDL2
#  include <SDL2/SDL.h>
#  include <emscripten.h>

static SDL_Window   *g_win;
static SDL_Renderer *g_ren;
static SDL_Texture  *g_tex;
static u32           g_pal_rgba[256];
static u32           g_rgba[MW_FB_PIXELS];
static u32           g_prev_held;
static u32           g_tick;

static void wasm_pal_build(void)
{
    int i;
    for (i = 0; i < 256; ++i) {
        u32 c = mw_pal_rgb[i];
        g_pal_rgba[i] = 0xFF000000u | (c & 0x00FFFFFFu);
    }
}

static void wasm_input_read(mw_input *in)
{
    SDL_Event ev;
    const Uint8 *ks;
    u32 held = 0;

    while (SDL_PollEvent(&ev)) {
        (void)ev;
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
    if (ks[SDL_SCANCODE_F])                           held |= (u32)1 << MW_ACT_TOGGLE_FLIGHT;
    if (ks[SDL_SCANCODE_R])                           held |= (u32)1 << MW_ACT_CYCLE_PLANET;
    if (ks[SDL_SCANCODE_TAB])                         held |= (u32)1 << MW_ACT_TOGGLE_SCENE;

    in->held = held;
    in->pressed = held & ~g_prev_held;
    g_prev_held = held;
}

static void wasm_present(void)
{
    int i;
    for (i = 0; i < MW_FB_PIXELS; ++i)
        g_rgba[i] = g_pal_rgba[mw_fb[i]];
    SDL_UpdateTexture(g_tex, NULL, g_rgba, MW_SCREEN_W * (int)sizeof(u32));
    SDL_RenderClear(g_ren);
    SDL_RenderCopy(g_ren, g_tex, NULL, NULL);
    SDL_RenderPresent(g_ren);
}

static void wasm_frame(void)
{
    mw_input in;
    memset(&in, 0, sizeof(in));
    wasm_input_read(&in);
    mw_app_frame(&in, FX_ONE / 60, g_tick);
    mw_app_render();
    wasm_present();
    g_tick += 16;
}
#endif

static void audio_noop(int sfx)
{
    (void)sfx;
}

int main(void)
{
    mw_audio_init(audio_noop);
    if (!mw_app_init())
        return 1;
    mw_app_set_scene(0);

#if defined(MW_WASM_USE_SDL2) && MW_WASM_USE_SDL2
    SDL_Init(SDL_INIT_VIDEO);
    g_win = SDL_CreateWindow("Dulcelina 3D",
                             SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
                             MW_SCREEN_W * 2, MW_SCREEN_H * 2, 0);
    g_ren = SDL_CreateRenderer(g_win, -1, SDL_RENDERER_ACCELERATED);
    g_tex = SDL_CreateTexture(g_ren, SDL_PIXELFORMAT_ARGB8888,
                              SDL_TEXTUREACCESS_STREAMING,
                              MW_SCREEN_W, MW_SCREEN_H);
    wasm_pal_build();
    emscripten_set_main_loop(wasm_frame, 60, 1);
#else
    {
        mw_input in;
        u32 tick = 0;
        memset(&in, 0, sizeof(in));
        mw_app_frame(&in, FX_ONE / 60, tick);
        mw_app_render();
    }
#endif

    return 0;
}
