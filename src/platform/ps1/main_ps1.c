/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * main_ps1.c - Bring-up de PlayStation 1 con PSn00bSDK.
 *
 * Primera etapa de F3: el motor renderiza por software en mw_fb (320x200,
 * 8bpp indexado) y la plataforma sube el framebuffer a VRAM como imagen
 * 15bpp, con doble buffer. El backend GPU con ordering table (sin z-buffer)
 * es el paso siguiente; esta etapa valida toolchain, memoria, input, bucle
 * de juego y presentacion en hardware real/emulador.
 */
#include "mw_app.h"
#include "mw_render.h"
#include "mw_palette.h"
#include "mw_input.h"
#include "mw_fixed.h"
#include "mw_audio.h"
#include "mw_file.h"
#include "mw_file_ps1.h"
#include "mw_ps1_ot.h"
#include "mw_ps1_gpu.h"
#include "mw_audio_ps1.h"
#include "mw_texture.h"

#include <psxetc.h>
#include <psxgpu.h>
#include <psxapi.h>
#include <psxpad.h>

#include <stdio.h>
#include <string.h>

#define PS1_SCREEN_W 320
#define PS1_SCREEN_H 200

#if defined(MW_PS1_USE_GPU) && MW_PS1_USE_GPU
static mw_ps1_ot g_ot;
static DRAWENV g_draw_env[2];
static int g_buf_idx = 0;
#else
static u16 g_pixbuf[MW_FB_PIXELS];
static int g_draw = 0;
#endif
static DISPENV g_disp[2];
static RECT g_rect[2];
static u8 g_pad[2][34];
static u32 g_prev_held;

extern void ChangeClearPAD(int value);

static void video_init(void)
{
    int i;

    ResetGraph(0);

    for (i = 0; i < 2; ++i) {
        SetDefDispEnv(&g_disp[i], 0, (short)(i * PS1_SCREEN_H),
                      PS1_SCREEN_W, PS1_SCREEN_H);
#if defined(MW_PS1_USE_GPU) && MW_PS1_USE_GPU
        SetDefDrawEnv(&g_draw_env[i], 0, (short)((i ^ 1) * PS1_SCREEN_H),
                      PS1_SCREEN_W, PS1_SCREEN_H);
        g_draw_env[i].isbg = 1;
        setRGB0(&g_draw_env[i], 32, 64, 112);
#endif
        g_rect[i].x = 0;
        g_rect[i].y = (short)(i * PS1_SCREEN_H);
        g_rect[i].w = PS1_SCREEN_W;
        g_rect[i].h = PS1_SCREEN_H;
    }

    PutDispEnv(&g_disp[0]);
#if defined(MW_PS1_USE_GPU) && MW_PS1_USE_GPU
    PutDrawEnv(&g_draw_env[0]);
#endif
    SetDispMask(1);
}

/* Hito de arranque visible: pinta la pantalla de un color solido. */
static void show_color(u16 c)
{
#if defined(MW_PS1_USE_GPU) && MW_PS1_USE_GPU
    (void)c;
#else
    int i;

    for (i = 0; i < MW_FB_PIXELS; ++i)
        g_pixbuf[i] = c;
    DrawSync(0);
    LoadImage(&g_rect[0], (u32 *)g_pixbuf);
    DrawSync(0);
    PutDispEnv(&g_disp[0]);
#endif
}

#if !defined(MW_PS1_USE_GPU) || !MW_PS1_USE_GPU
static void present(void)
{
    int i;

    for (i = 0; i < MW_FB_PIXELS; ++i) {
        u32 c = mw_pal_rgb[mw_fb[i]];
        u16 r = (u16)((c >> 16) & 0xFF);
        u16 g = (u16)((c >> 8) & 0xFF);
        u16 b = (u16)(c & 0xFF);
        g_pixbuf[i] = (u16)(((b >> 3) << 10) | ((g >> 3) << 5) | (r >> 3));
    }

    DrawSync(0);
    LoadImage(&g_rect[g_draw], (u32 *)g_pixbuf);
    DrawSync(0);
    PutDispEnv(&g_disp[g_draw]);
    g_draw ^= 1;
}
#endif

static void input_read(mw_input *in)
{
    PADTYPE *pad = (PADTYPE *)g_pad[0];
    u16 btn = 0xFFFF;
    u32 held = 0;

    if (pad->stat == 0)
        btn = pad->btn;

    if (!(btn & PAD_UP))       held |= (u32)1 << MW_ACT_LOOK_UP;
    if (!(btn & PAD_DOWN))     held |= (u32)1 << MW_ACT_LOOK_DOWN;
    if (!(btn & PAD_LEFT))     held |= (u32)1 << MW_ACT_TURN_L;
    if (!(btn & PAD_RIGHT))    held |= (u32)1 << MW_ACT_TURN_R;
    if (!(btn & PAD_CROSS))    held |= (u32)1 << MW_ACT_FORWARD;
    if (!(btn & PAD_SQUARE))   held |= (u32)1 << MW_ACT_BACK;
    if (!(btn & PAD_L1))       held |= (u32)1 << MW_ACT_LEFT;
    if (!(btn & PAD_R1))       held |= (u32)1 << MW_ACT_RIGHT;
    if (!(btn & PAD_CIRCLE))   held |= (u32)1 << MW_ACT_JUMP;
    if (!(btn & PAD_TRIANGLE)) held |= (u32)1 << MW_ACT_INTERACT;
    if (!(btn & PAD_L2))       held |= (u32)1 << MW_ACT_RUN;
    if (!(btn & PAD_R2))       held |= (u32)1 << MW_ACT_TOGGLE_FLIGHT;
    if (!(btn & PAD_SELECT))   held |= (u32)1 << MW_ACT_CYCLE_PLANET;
    if (!(btn & PAD_START))    held |= (u32)1 << MW_ACT_TOGGLE_SCENE;
    if (!(btn & PAD_R3))       held |= (u32)1 << MW_ACT_INVENTORY;

    in->held = held;
    in->pressed = held & ~g_prev_held;
    in->mouse_x = PS1_SCREEN_W / 2;
    in->mouse_y = PS1_SCREEN_H / 2;
    in->mouse_buttons = 0;
    in->mouse_clicked = 0;
    g_prev_held = held;
}

int main(int argc, const char **argv)
{
    mw_input in;
    u32 tick = 0;

    (void)argc;
    (void)argv;

    video_init();
    show_color(0x001F);     /* rojo: video listo */

    InitPAD(g_pad[0], 34, g_pad[1], 34);
    StartPAD();
    ChangeClearPAD(0);
    show_color(0x03FF);     /* amarillo: pad listo */

    mw_audio_ps1_init();
    mw_audio_init(mw_audio_ps1_play);
    mw_file_set_backend(&mw_file_ps1_backend);
#if defined(MW_PS1_USE_GPU) && MW_PS1_USE_GPU
    mw_ps1_ot_init(&g_ot);
    mw_ps1_gpu_register(&g_ot);
    mw_ps1_gpu_init_gte();
#endif

    if (!mw_app_init())
        return 1;
#if defined(MW_PS1_USE_GPU) && MW_PS1_USE_GPU
    /* Sube la paleta 8bpp y las texturas base a VRAM (64x64 8bpp = 32x64 hw). */
    mw_ps1_gpu_upload_clut_palette(0, 480);
    mw_ps1_gpu_upload_texture(MW_TEX_GRASS,  320, 0);
    mw_ps1_gpu_upload_texture(MW_TEX_SAND,   352, 0);
    mw_ps1_gpu_upload_texture(MW_TEX_ROCK,   384, 0);
    mw_ps1_gpu_upload_texture(MW_TEX_WATER,  416, 0);
    mw_ps1_gpu_upload_texture(MW_TEX_WALL_A, 320, 64);
    mw_ps1_gpu_upload_texture(MW_TEX_WALL_B, 352, 64);
    mw_ps1_gpu_upload_texture(MW_TEX_FLOOR,  384, 64);
    mw_ps1_gpu_upload_texture(MW_TEX_CEIL,   416, 64);
#endif
    mw_app_set_scene(0);
    show_color(0x03E0);     /* verde: app lista */

    memset(&in, 0, sizeof(in));

    for (;;) {
        input_read(&in);
        mw_app_frame(&in, FX_ONE / 60, tick);
        mw_app_render();
#if defined(MW_PS1_USE_GPU) && MW_PS1_USE_GPU
        /* Espera al DMA anterior, intercambia envs y envia el frame nuevo
         * sin bloquear despues: CPU del frame N+1 solapa con GPU DMA N. */
        DrawSync(0);
        VSync(0);
        PutDispEnv(&g_disp[g_buf_idx]);
        PutDrawEnv(&g_draw_env[g_buf_idx]);
        mw_ps1_gpu_flush();
        mw_ps1_ot_swap(&g_ot);
        g_buf_idx ^= 1;
#else
        VSync(0);
        present();
#endif
        tick += 16;

        if ((tick & 0x3FF) == 0)
            printf("PS1: frame %u\n", (unsigned)tick);

        if (mw_app_wants_quit())
            break;
    }

    return 0;
}
