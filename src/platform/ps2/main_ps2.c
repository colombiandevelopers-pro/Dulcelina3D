/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * main_ps2.c - Bring-up de PlayStation 2 (EE MIPS64 R5900, ps2dev/ps2sdk).
 *
 * Compila todo el nucleo en MIPS64 little-endian con mips64r5900el-ps2-elf-gcc.
 * Definiendo MW_PS2_USE_PS2SDK=1 se enlaza el bucle de presentacion hacia
 * GS/gsKit (320x240 RGBA) y lectura de mando con libpad.
 */
#include "mw_app.h"
#include "mw_render.h"
#include "mw_palette.h"
#include "mw_input.h"
#include "mw_fixed.h"
#include "mw_audio.h"

#include <string.h>

#if defined(MW_PS2_USE_PS2SDK) && MW_PS2_USE_PS2SDK
#  ifndef MW_PS2_USE_GS3D
#    define MW_PS2_USE_GS3D 1
#  endif
#  if MW_PS2_USE_GS3D
#    include "mw_ps2_gs.h"
#  endif
/* Evita conflicto de typedef u32/s32 entre mw_types.h y tamtypes.h. */
#  define u32 ps2_u32
#  define s32 ps2_s32
#  define u64 ps2_u64
#  define s64 ps2_s64
#  include <kernel.h>
#  include <tamtypes.h>
#  include <libpad.h>
#  include <gsKit.h>
#  include <dmaKit.h>
#  undef u32
#  undef s32
#  undef u64
#  undef s64

static GSGLOBAL *g_gs;
static GSTEXTURE g_tex;
/* PS2 GS exige texturas de ancho/alto potencia de 2 (512x256).
 * Usar GS_PSM_T8 (8bpp + CLUT CSM1 de 256 entradas) reduce DMA/VRAM 4x
 * (128 KB en lugar de 512 KB) y elimina la expansion RGBA por CPU. */
#define PS2_TEX_W 512
#define PS2_TEX_H 256
static u8  g_idx[PS2_TEX_W * PS2_TEX_H] __attribute__((aligned(64)));
static u32 g_pal_clut[256] __attribute__((aligned(64)));
static u32 g_prev_held;

static void ps2_pal_build(void)
{
    int i;
    for (i = 0; i < 256; ++i) {
        u32 c = mw_pal_rgb[i];
        u32 r = (c >> 16) & 0xFFu;
        u32 g = (c >> 8) & 0xFFu;
        u32 b = c & 0xFFu;
        /* Swizzle CSM1 de PS2 GS: intercambia bloques 8..15 y 16..23. */
        int swz = (i & 0xE7) | ((i & 0x08) << 1) | ((i & 0x10) >> 1);
        g_pal_clut[swz] = 0x80000000u | (b << 16) | (g << 8) | r;
    }
}

static void ps2_present(void)
{
    int y;
    for (y = 0; y < MW_SCREEN_H; ++y)
        memcpy(g_idx + y * PS2_TEX_W, mw_fb + y * MW_SCREEN_W, MW_SCREEN_W);
    FlushCache(0);
    g_tex.Mem = (ps2_u32 *)g_idx;
    g_tex.Clut = (ps2_u32 *)g_pal_clut;
    gsKit_texture_upload(g_gs, &g_tex);
    gsKit_clear(g_gs, GS_SETREG_RGBAQ(0x00, 0x00, 0x00, 0x80, 0x00));
    gsKit_prim_sprite_texture(g_gs, &g_tex,
                              0.0f, 0.0f, 0.0f, 0.0f,
                              (float)g_gs->Width, (float)g_gs->Height,
                              (float)MW_SCREEN_W, (float)MW_SCREEN_H,
                              1, GS_SETREG_RGBAQ(0x80, 0x80, 0x80, 0x80, 0x00));
    gsKit_queue_exec(g_gs);
    gsKit_sync_flip(g_gs);
}

static void ps2_input_read(mw_input *in)
{
    struct padButtonStatus buttons;
    u32 held = 0;

    if (padRead(0, 0, &buttons) != 0) {
        u32 paddata = 0xFFFFu ^ buttons.btns;
        if (paddata & PAD_UP)    held |= (u32)1 << MW_ACT_FORWARD;
        if (paddata & PAD_DOWN)  held |= (u32)1 << MW_ACT_BACK;
        if (paddata & PAD_LEFT)  held |= (u32)1 << MW_ACT_TURN_L;
        if (paddata & PAD_RIGHT) held |= (u32)1 << MW_ACT_TURN_R;
        if (paddata & PAD_CROSS) held |= (u32)1 << MW_ACT_JUMP;
        if (paddata & PAD_CIRCLE)held |= (u32)1 << MW_ACT_INTERACT;
        if (paddata & PAD_L1)    held |= (u32)1 << MW_ACT_LEFT;
        if (paddata & PAD_R1)    held |= (u32)1 << MW_ACT_RIGHT;
        if (paddata & PAD_START) held |= (u32)1 << MW_ACT_TOGGLE_SCENE;
    }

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

    mw_audio_init(audio_noop);
    if (!mw_app_init())
        return 1;
    mw_app_set_scene(0);

#if defined(MW_PS2_USE_PS2SDK) && MW_PS2_USE_PS2SDK
#  if MW_PS2_USE_GS3D
    mw_ps2_gs_init();
    mw_ps2_gs_register();
#  else
    dmaKit_init(D_CTRL_RELE_OFF, D_CTRL_MFD_OFF, D_CTRL_STS_UNSPEC,
                D_CTRL_STD_OFF, D_CTRL_RCYC_8, 1 << DMA_CHANNEL_GIF);
    dmaKit_chan_init(DMA_CHANNEL_GIF);
    g_gs = gsKit_init_global();
    g_gs->PSM = GS_PSM_CT32;
    g_gs->PSMZ = GS_PSMZ_16S;
    gsKit_init_screen(g_gs);
    memset(&g_tex, 0, sizeof(g_tex));
    g_tex.Width = PS2_TEX_W;
    g_tex.Height = PS2_TEX_H;
    g_tex.PSM = GS_PSM_T8;
    g_tex.ClutPSM = GS_PSM_CT32;
    g_tex.ClutStorageMode = GS_CLUT_STORAGE_CSM1;
    g_tex.Filter = GS_FILTER_NEAREST;
    g_tex.Vram = gsKit_vram_alloc(g_gs, gsKit_texture_size(PS2_TEX_W, PS2_TEX_H, GS_PSM_T8), GSKIT_ALLOC_USERBUFFER);
    g_tex.VramClut = gsKit_vram_alloc(g_gs, gsKit_texture_size(16, 16, GS_PSM_CT32), GSKIT_ALLOC_USERBUFFER);
    ps2_pal_build();
#  endif
#endif

    memset(&in, 0, sizeof(in));

    for (;;) {
#if defined(MW_PS2_USE_PS2SDK) && MW_PS2_USE_PS2SDK
        ps2_input_read(&in);
#endif
        mw_app_frame(&in, FX_ONE / 60, tick);
        mw_app_render();
#if defined(MW_PS2_USE_PS2SDK) && MW_PS2_USE_PS2SDK
#  if MW_PS2_USE_GS3D
        mw_ps2_gs_draw_hud();
        mw_ps2_gs_present();
#  else
        ps2_present();
#  endif
#endif
        tick += 16;
    }

    return 0;
}
