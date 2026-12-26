/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * main_nds.c - Port mejorado de Nintendo DS (ARM946E-S, libnds + calico).
 *
 * - Pantalla superior (MAIN): MODE_5_2D BgType_Bmp16 (512x256) con escalado
 *   afin por hardware 320x200 -> 256x192 y copia emparejada de 32 bits.
 * - Pantalla inferior (SUB): consola de controles y estado de Dulcelina 3D.
 * - Controles completos: D-Pad, L/R (strafe), A (saltar), B (interactuar),
 *   X/Y (mirar arriba/abajo), SELECT (vuelo libre), START (cambiar escena).
 * - Sincronizacion por sondeo de REG_VCOUNT para evitar el cuelgue de
 *   IRQ_VBLANK en calico 1.2.0.
 */
#include "mw_app.h"
#include "mw_render.h"
#include "mw_palette.h"
#include "mw_input.h"
#include "mw_fixed.h"
#include "mw_audio.h"

#include <stdio.h>
#include <string.h>

#if defined(MW_NDS_USE_LIBNDS) && MW_NDS_USE_LIBNDS
#  include <nds.h>
#  include <calico/nds/irq.h>
#  include <calico/arm/cache.h>
#  ifndef MW_NDS_USE_GX
#    define MW_NDS_USE_GX 1
#  endif
#  if MW_NDS_USE_GX
#    include "mw_nds_gx.h"
#  endif

/* Evita colision de stack con DTCM IRQ/SVC en calico ds9-legacy. */
u32 __stacksize__ = 0x8000;

static u16          g_pal555[256];
static u32          g_prev_held;
static u16         *g_screen;
static int          g_bg3;
static u32          g_frame_count;
static PrintConsole g_sub_con;

static void nds_pal_build(void)
{
    int i;
    for (i = 0; i < 256; ++i) {
        u32 c = mw_pal_rgb[i];
        u16 r = (u16)(((c >> 16) & 0xFFu) >> 3);
        u16 g = (u16)(((c >> 8) & 0xFFu) >> 3);
        u16 b = (u16)((c & 0xFFu) >> 3);
        g_pal555[i] = (u16)(RGB15(r, g, b) | BIT(15));
    }
}

static void nds_wait_vblank_poll(void)
{
    while (REG_VCOUNT >= 192) {}
    while (REG_VCOUNT < 192) {}
}

static void nds_present(void)
{
    int y, x;
    if (!g_screen)
        return;

    /* Escritura emparejada de 32 bits (2 pixeles por instruccion). */
    for (y = 0; y < MW_SCREEN_H; ++y) {
        const u8 *src = mw_fb + y * MW_SCREEN_W;
        u32 *row = (u32 *)(g_screen + y * 512);
        for (x = 0; x < MW_SCREEN_W; x += 2) {
            u32 p0 = g_pal555[src[x]];
            u32 p1 = g_pal555[src[x + 1]];
            row[x >> 1] = p0 | (p1 << 16);
        }
    }
    armDCacheFlush(g_screen, 512 * MW_SCREEN_H * 2);
    nds_wait_vblank_poll();
}

static void nds_sub_console_init(void)
{
    videoSetModeSub(MODE_0_2D);
    vramSetBankC(VRAM_C_SUB_BG);
    consoleInit(&g_sub_con, 3, BgType_Text4bpp, BgSize_T_256x256, 31, 0, false, true);
    consoleSelect(&g_sub_con);
    iprintf("\x1b[2J");
    iprintf("\x1b[1;1H=== DULCELINA 3D (NDS) ===");
    iprintf("\x1b[3;1HSoftware 320x200 8bpp");
    iprintf("\x1b[4;1HARM946E-S / libnds + calico");
    iprintf("\x1b[6;1H--- CONTROLES ---");
    iprintf("\x1b[8;1H  D-Pad  : Mover / Girar");
    iprintf("\x1b[9;1H  L / R  : Strafe Izq/Der");
    iprintf("\x1b[10;1H  A      : Saltar");
    iprintf("\x1b[11;1H  B      : Interactuar");
    iprintf("\x1b[12;1H  X / Y  : Mirar Arriba/Abajo");
    iprintf("\x1b[13;1H  SELECT : Vuelo libre");
    iprintf("\x1b[14;1H  START  : Cambiar escena");
    iprintf("\x1b[17;1HFrame: 0");
    iprintf("\x1b[20;1H(c) 2026 Colombian Developers");
}

static void nds_sub_console_update(void)
{
    if ((g_frame_count & 15u) == 0) {
        iprintf("\x1b[17;8H%-10lu", (unsigned long)g_frame_count);
    }
}

static void nds_input_read(mw_input *in)
{
    u32 keys;
    u32 held = 0;

    scanKeys();
    keys = keysHeld();
    if (keys & KEY_UP)     held |= (u32)1 << MW_ACT_FORWARD;
    if (keys & KEY_DOWN)   held |= (u32)1 << MW_ACT_BACK;
    if (keys & KEY_LEFT)   held |= (u32)1 << MW_ACT_TURN_L;
    if (keys & KEY_RIGHT)  held |= (u32)1 << MW_ACT_TURN_R;
    if (keys & KEY_L)      held |= (u32)1 << MW_ACT_LEFT;
    if (keys & KEY_R)      held |= (u32)1 << MW_ACT_RIGHT;
    if (keys & KEY_A)      held |= (u32)1 << MW_ACT_JUMP;
    if (keys & KEY_B)      held |= (u32)1 << MW_ACT_INTERACT;
    if (keys & KEY_X)      held |= (u32)1 << MW_ACT_LOOK_UP;
    if (keys & KEY_Y)      held |= (u32)1 << MW_ACT_LOOK_DOWN;
    if (keys & KEY_SELECT) held |= (u32)1 << MW_ACT_TOGGLE_FLIGHT;
    if (keys & KEY_START)  held |= (u32)1 << MW_ACT_TOGGLE_SCENE;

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

#if defined(MW_NDS_USE_LIBNDS) && MW_NDS_USE_LIBNDS
    irqDisable(IRQ_VBLANK);
#  if MW_NDS_USE_GX
    mw_nds_gx_init();
#  else
    videoSetMode(MODE_5_2D);
    BG_PALETTE[0] = 0;
    vramSetBankA(VRAM_A_MAIN_BG_0x06000000);
    vramSetBankB(VRAM_B_MAIN_BG_0x06020000);
    g_bg3 = bgInit(3, BgType_Bmp16, BgSize_B16_512x256, 0, 0);
    bgSetCenter(g_bg3, 0, 0);
    bgSetScroll(g_bg3, 0, 0);
    /* Escala exacta 320x200 -> 256x192 (320/256=0x140, 200/192=0x10B). */
    bgSetScale(g_bg3, 0x140, 0x10B);
    bgUpdate();
    g_screen = bgGetGfxPtr(g_bg3);
    memset(g_screen, 0, 512 * 256 * 2);
#  endif
    nds_sub_console_init();
#endif
    mw_audio_init(audio_noop);
    if (!mw_app_init())
        return 1;
#if defined(MW_NDS_USE_LIBNDS) && MW_NDS_USE_LIBNDS && MW_NDS_USE_GX
    mw_nds_gx_register();
#endif
    mw_app_set_scene(0);

#if defined(MW_NDS_USE_LIBNDS) && MW_NDS_USE_LIBNDS && !MW_NDS_USE_GX
    nds_pal_build();
#endif

    memset(&in, 0, sizeof(in));

    for (;;) {
#if defined(MW_NDS_USE_LIBNDS) && MW_NDS_USE_LIBNDS
        nds_input_read(&in);
#endif
        mw_app_frame(&in, FX_ONE / 60, tick);
        mw_app_render();
#if defined(MW_NDS_USE_LIBNDS) && MW_NDS_USE_LIBNDS
#  if MW_NDS_USE_GX
        mw_nds_gx_draw_hud();
        mw_nds_gx_end_frame();
        nds_wait_vblank_poll();
#  else
        nds_present();
#  endif
        g_frame_count++;
        nds_sub_console_update();
#endif
        tick += 16;
    }

    return 0;
}
