/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * main_dos.c - Capa de plataforma para MS-DOS (DJGPP, 386+).
 *
 * - VGA Mode 13h (320x200, 256 colores indexados) via BIOS/DPMI.
 * - Paleta de 6 bits programada en los registros DAC.
 * - Teclado por IRQ1 con stub en ensamblador (guardado de registros).
 * - Reloj con uclock().
 *
 * Compilacion normal:  MW3D.EXE        (interactivo)
 * Compilacion de test: MW3DSHOT.EXE    (-DMW_DOS_SHOT, escribe SHOT.PPM)
 */
#include <dpmi.h>
#include <go32.h>
#include <bios.h>
#include <sys/nearptr.h>
#include <time.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "mw_app.h"
#include "mw_render.h"
#include "mw_input.h"
#include "mw_palette.h"
#include "mw_fixed.h"
#include "mw_audio.h"

#ifdef MW_DOS_TRACE
static void trace(const char *msg)
{
    FILE *f = fopen("PROGRESS.TXT", "ab");
    if (f) {
        fprintf(f, "%s\n", msg);
        fclose(f);
    }
}
#else
#define trace(msg) ((void)0)
#endif

/* ------------------------------------------------------------------------- */
/* Puertos E/S (inline asm, sin libpc)                                       */
/* ------------------------------------------------------------------------- */
static void outb(unsigned short port, unsigned char v)
{
    __asm__ __volatile__("outb %0, %1" : : "a"(v), "Nd"(port));
}

static unsigned char inb(unsigned short port)
{
    unsigned char v;
    __asm__ __volatile__("inb %1, %0" : "=a"(v) : "Nd"(port));
    return v;
}

/* ------------------------------------------------------------------------- */
/* Audio: altavoz de PC (PIT canal 2). Los eventos del nucleo se convierten  */
/* en bips de duracion fija; no hay mezcla ni musica (eso necesita SB/AdLib).*/
/* ------------------------------------------------------------------------- */
static int g_speaker_frames;

static void speaker_on(unsigned freq)
{
    unsigned div;
    unsigned char ctl;

    if (freq < 40) freq = 40;
    if (freq > 4000) freq = 4000;
    div = 1193180u / freq;
    outb(0x43, 0xB6);              /* canal 2, modo 3 (onda cuadrada) */
    outb(0x42, (unsigned char)(div & 0xFF));
    outb(0x42, (unsigned char)((div >> 8) & 0xFF));
    ctl = inb(0x61);
    outb(0x61, (unsigned char)(ctl | 0x03));
}

static void speaker_off(void)
{
    outb(0x61, (unsigned char)(inb(0x61) & 0xFC));
}

static void mw_audio_dos_sink(int sfx)
{
    unsigned freq;
    int ms;

    switch (sfx) {
    case MW_SFX_STEP:   freq = 90;   ms = 30;  break;
    case MW_SFX_ATTACK: freq = 700;  ms = 50;  break;
    case MW_SFX_HIT:    freq = 190;  ms = 55;  break;
    case MW_SFX_HURT:   freq = 120;  ms = 90;  break;
    case MW_SFX_LOOT:   freq = 1250; ms = 80;  break;
    case MW_SFX_POTION: freq = 820;  ms = 100; break;
    case MW_SFX_DOOR:   freq = 70;   ms = 120; break;
    case MW_SFX_LEVEL:  freq = 1040; ms = 160; break;
    case MW_SFX_MAGIC:  freq = 1500; ms = 120; break;
    default:            freq = 440;  ms = 60;  break;
    }

    speaker_on(freq);
    g_speaker_frames = ms / 16;
    if (g_speaker_frames < 1)
        g_speaker_frames = 1;
}

static void mw_audio_dos_tick(void)
{
    if (g_speaker_frames <= 0)
        return;
    if (--g_speaker_frames == 0)
        speaker_off();
}

/* ------------------------------------------------------------------------- */
/* Video                                                                     */
/* ------------------------------------------------------------------------- */
static int g_video_ok = 0;
static int g_dos_vsync = 0;
static unsigned char *g_vga = 0;

static void set_video_mode(int mode)
{
    __dpmi_regs r;
    memset(&r, 0, sizeof(r));
    r.x.ax = (unsigned short)mode;
    __dpmi_int(0x10, &r);
}

static int video_init(void)
{
    set_video_mode(0x13);

    if (__djgpp_nearptr_enable() == 0)
        return 0;

    g_vga = (unsigned char *)(0xA0000 + __djgpp_conventional_base);

    outb(0x3C8, 0);
    {
        int i;
        for (i = 0; i < 256; ++i) {
            outb(0x3C9, mw_pal_vga[i][0]);
            outb(0x3C9, mw_pal_vga[i][1]);
            outb(0x3C9, mw_pal_vga[i][2]);
        }
    }

    g_video_ok = 1;
    return 1;
}

static void video_shutdown(void)
{
    if (g_video_ok)
        set_video_mode(0x03);
    __djgpp_nearptr_disable();
    g_video_ok = 0;
}

static void video_present(void)
{
    if (!g_video_ok)
        return;
    if (g_dos_vsync) {
        while (inb(0x3DA) & 0x08) {}
        while (!(inb(0x3DA) & 0x08)) {}
    }
    /* Copia en dwords de 32 bits (4x menos ciclos de bus que byte a byte). */
    {
        const u32 *src = (const u32 *)mw_fb;
        u32 *dst = (u32 *)g_vga;
        int i;
        for (i = 0; i < MW_FB_PIXELS / 4; ++i)
            dst[i] = src[i];
    }
}

/* ------------------------------------------------------------------------- */
/* Teclado: sondeo de la BIOS (sin hooks de IRQ, robusto en DOSBox/real)     */
/* ------------------------------------------------------------------------- */
static u8 g_keys[MW_KEY_COUNT];
static u32 g_key_hold[MW_KEY_COUNT];

static void keyboard_poll(void)
{
    int i;

    for (i = 0; i < MW_KEY_COUNT; ++i) {
        if (g_key_hold[i] > 0) {
            g_key_hold[i]--;
            g_keys[i] = 1;
        } else {
            g_keys[i] = 0;
        }
    }

    /* Modificadores. */
    g_keys[MW_KEY_SHIFT] = (u8)((bioskey(2) & 0x03) ? 1 : 0);

    while (bioskey(1)) {
        int k = bioskey(0);
        int key = -1;

        if ((k & 0xFF) == 0) {
            switch ((k >> 8) & 0xFF) {
            case 0x48: key = MW_KEY_UP; break;
            case 0x50: key = MW_KEY_DOWN; break;
            case 0x4B: key = MW_KEY_LEFT; break;
            case 0x4D: key = MW_KEY_RIGHT; break;
            case 0x3B: key = MW_KEY_F1; break;
            case 0x3F: key = MW_KEY_F5; break;
            case 0x43: key = MW_KEY_F9; break;
            default: break;
            }
        } else {
            switch (k & 0xFF) {
            case 'w': case 'W': key = MW_KEY_W; break;
            case 'a': case 'A': key = MW_KEY_A; break;
            case 's': case 'S': key = MW_KEY_S; break;
            case 'd': case 'D': key = MW_KEY_D; break;
            case 'q': case 'Q': key = MW_KEY_Q; break;
            case 'e': case 'E': key = MW_KEY_E; break;
            case 'r': case 'R': key = MW_KEY_R; break;
            case 'f': case 'F': key = MW_KEY_F; break;
            case 'g': case 'G': key = MW_KEY_G; break;
            case 'm': case 'M': key = MW_KEY_M; break;
            case 'h': case 'H': key = MW_KEY_H; break;
            case 't': case 'T': key = MW_KEY_T; break;
            case 'i': case 'I': key = MW_KEY_I; break;
            case 'u': case 'U': key = MW_KEY_U; break;
            case '1':           key = MW_KEY_1; break;
            case '2':           key = MW_KEY_2; break;
            case '3':           key = MW_KEY_3; break;
            case 'j': case 'J': key = MW_KEY_J; break;
            case 'n': case 'N': key = MW_KEY_N; break;
            case ' ':           key = MW_KEY_SPACE; break;
            case 27:            key = MW_KEY_ESC; break;
            case 9:             key = MW_KEY_TAB; break;
            default: break;
            }
        }

        if (key >= 0) {
            g_keys[key] = 1;
            g_key_hold[key] = 6;   /* ~100 ms: cubre el typematic de la BIOS */
        }
    }
}

static void keyboard_install(void)
{
    int i;
    for (i = 0; i < MW_KEY_COUNT; ++i) {
        g_keys[i] = 0;
        g_key_hold[i] = 0;
    }
    /* La BIOS ya mantiene su propio buffer de teclado. */
}

static void keyboard_restore(void)
{
}

/* ------------------------------------------------------------------------- */
/* Captura PPM                                                               */
/* ------------------------------------------------------------------------- */
static int write_ppm(const char *path)
{
    FILE *f = fopen(path, "wb");
    int i;
    if (!f)
        return 0;
    fprintf(f, "P6\n%d %d\n255\n", MW_SCREEN_W, MW_SCREEN_H);
    for (i = 0; i < MW_FB_PIXELS; ++i) {
        u32 c = mw_pal_rgb[mw_fb[i]];
        unsigned char rgb[3];
        rgb[0] = (unsigned char)((c >> 16) & 0xFF);
        rgb[1] = (unsigned char)((c >> 8) & 0xFF);
        rgb[2] = (unsigned char)(c & 0xFF);
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Main                                                                      */
/* ------------------------------------------------------------------------- */
int main(int argc, char **argv)
{
    mw_input in;
    int scene = 0;
    int frames = 0;
    int shot = 0;
    int freecam = 0;
    int flight = 0;
    int hold_up = 0;
    int hold_down = 0;
    const char *model_path = 0;
    const char *shot_file = "SHOT.PPM";
    int i;
    u64 last, now;

    trace("main enter");

    memset(&in, 0, sizeof(in));

#ifdef MW_DOS_SHOT
    shot = 1;
#endif

    for (i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "-scene") && i + 1 < argc) {
            scene = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "-frames") && i + 1 < argc) {
            frames = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "-model") && i + 1 < argc) {
            model_path = argv[++i];
        } else if (!strcmp(argv[i], "-shot") && i + 1 < argc) {
            shot = 1;
            shot_file = argv[++i];
        } else if (!strcmp(argv[i], "-free")) {
            freecam = 1;
        } else if (!strcmp(argv[i], "-flight")) {
            flight = 1;
        } else if (!strcmp(argv[i], "-up")) {
            hold_up = 1;
        } else if (!strcmp(argv[i], "-down")) {
            hold_down = 1;
        } else if (!strcmp(argv[i], "-vsync")) {
            g_dos_vsync = 1;
        }
    }

    if (shot)
        freecam = 1;

    if (!mw_app_init()) {
        printf("MOTOR3D: fallo de inicializacion\n");
        return 1;
    }
    trace("app_init ok");

    mw_app_set_scene(scene);
    if (model_path && !mw_app_load_model(model_path))
        printf("MOTOR3D: no pude cargar modelo %s\n", model_path);
    if (freecam) {
        if (scene == 0)
            mw_app_teleport(FX(0), FX(14), FX(46), 2048, -220);
        else if (scene == 3)
            mw_app_teleport(0, FX(2.2), FX(-5), 0, -50);
        else
            mw_app_teleport(FX(-7), FX(2), 0, 1024, 0);
    }
    if (flight && scene == 2)
        mw_app_enter_flight();

    if (!video_init()) {
        printf("MOTOR3D: no se pudo activar VGA mode 13h\n");
        return 1;
    }
    trace("video ok");

#ifndef MW_NO_KB
    keyboard_install();
#endif

    if (shot) {
        if (frames <= 0)
            frames = 10;
        trace("shot: start");
        for (i = 0; i < frames; ++i) {
            memset(&in, 0, sizeof(in));
            if (hold_up)
                in.held |= (u32)1 << MW_ACT_UP;
            if (hold_down)
                in.held |= (u32)1 << MW_ACT_LOOK_DOWN;
            mw_app_frame(&in, FX_ONE / 60, (u32)(i * 16));
        }
        trace("shot: frames done");
        mw_app_render();
        trace("shot: rendered");
        video_shutdown();
        trace("shot: video off");
        keyboard_restore();
        if (write_ppm(shot_file))
            printf("MOTOR3D: %s (%dx%d, tris=%lu portales=%lu)\n",
                   shot_file, MW_SCREEN_W, MW_SCREEN_H,
                   (unsigned long)mw_stats.triangles,
                   (unsigned long)mw_stats.portals);
        else
            printf("MOTOR3D: no pude escribir %s\n", shot_file);
        trace("shot: written");
        return 0;
    }

    last = 0;
    trace("entering loop");
    mw_audio_init(mw_audio_dos_sink);
    while (!mw_app_wants_quit()) {
        u64 dt_us;
        fx dt;
        u32 tick;
        static u32 frame_count;

        now = uclock();
        if (last == 0) {
            last = now;
            __dpmi_yield();
            continue;
        }
        if (now - last < (u64)(UCLOCKS_PER_SEC / 60)) {
            __dpmi_yield();
            continue;
        }
        dt_us = (u64)((now - last) * 1000000 / UCLOCKS_PER_SEC);
        last = now;
        if (dt_us > 200000)
            dt_us = 200000;

        dt = (fx)((dt_us << 16) / 1000000);
        tick = (u32)((now * 1000) / UCLOCKS_PER_SEC);

#ifndef MW_NO_KB
        keyboard_poll();
#endif
        mw_input_update(&in, g_keys);
        mw_app_frame(&in, dt, tick);
        mw_audio_dos_tick();
        mw_app_render();
        video_present();

        frame_count++;
        if (frame_count == 1) trace("frame 1");
        if (frame_count == 60) trace("frame 60");
        if (frame_count == 600) trace("frame 600");
    }
    trace("normal exit");

    speaker_off();
    mw_audio_shutdown();
    video_shutdown();
    keyboard_restore();
    return 0;
}
