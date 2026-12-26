/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_platform.h - Deteccion de plataforma y perfil de recursos.
 *
 * Las decisiones de memoria se toman por perfil, no por nombre de
 * compilador: MW_PLATFORM_LOW_MEM agrupa los objetivos de 2 MB (PS1) y
 * los PCs retro con poca RAM (MS-DOS).
 */
#ifndef MW_PLATFORM_H
#define MW_PLATFORM_H

#if defined(__DJGPP__)
#  define MW_PLATFORM_DOS 1
#elif defined(PSN00BSDK)
#  define MW_PLATFORM_PS1 1
#elif defined(MW_TARGET_N64) || defined(__N64__)
#  define MW_PLATFORM_N64 1
#elif defined(MW_TARGET_SATURN) || defined(__SATURN__)
#  define MW_PLATFORM_SATURN 1
#elif defined(MW_TARGET_DC) || defined(__DREAMCAST__)
#  define MW_PLATFORM_DREAMCAST 1
#elif defined(MW_TARGET_WASM) || defined(__EMSCRIPTEN__)
#  define MW_PLATFORM_WASM 1
#elif defined(MW_TARGET_GAMECUBE) || defined(__gamecube__)
#  define MW_PLATFORM_GAMECUBE 1
#elif defined(MW_TARGET_WII) || defined(__wii__)
#  define MW_PLATFORM_WII 1
#elif defined(MW_TARGET_NDS) || defined(__NDS__)
#  define MW_PLATFORM_NDS 1
#elif defined(MW_TARGET_3DS) || defined(__3DS__)
#  define MW_PLATFORM_3DS 1
#elif defined(MW_TARGET_SWITCH) || defined(__SWITCH__)
#  define MW_PLATFORM_SWITCH 1
#elif defined(MW_TARGET_PS2) || defined(_EE)
#  define MW_PLATFORM_PS2 1
#elif defined(MW_TARGET_PSP) || defined(__PSP__)
#  define MW_PLATFORM_PSP 1
#elif defined(MW_TARGET_VITA) || defined(__vita__)
#  define MW_PLATFORM_VITA 1
#elif defined(MW_TARGET_PS3) || defined(__lv2ppu__)
#  define MW_PLATFORM_PS3 1
#elif defined(MW_TARGET_ANDROID) || defined(__ANDROID__)
#  define MW_PLATFORM_ANDROID 1
#elif defined(MW_TARGET_GBA) || defined(__GBA__)
#  define MW_PLATFORM_GBA 1
#elif defined(MW_TARGET_PORTMASTER)
#  define MW_PLATFORM_PORTMASTER 1
#elif defined(_WIN32)
#  define MW_PLATFORM_WIN32 1
#else
#  define MW_PLATFORM_UNKNOWN 1
#endif

#ifndef MW_PLATFORM_DOS
#  define MW_PLATFORM_DOS 0
#endif
#ifndef MW_PLATFORM_PS1
#  define MW_PLATFORM_PS1 0
#endif
#ifndef MW_PLATFORM_N64
#  define MW_PLATFORM_N64 0
#endif
#ifndef MW_PLATFORM_SATURN
#  define MW_PLATFORM_SATURN 0
#endif
#ifndef MW_PLATFORM_DREAMCAST
#  define MW_PLATFORM_DREAMCAST 0
#endif
#ifndef MW_PLATFORM_WASM
#  define MW_PLATFORM_WASM 0
#endif
#ifndef MW_PLATFORM_GAMECUBE
#  define MW_PLATFORM_GAMECUBE 0
#endif
#ifndef MW_PLATFORM_WII
#  define MW_PLATFORM_WII 0
#endif
#ifndef MW_PLATFORM_NDS
#  define MW_PLATFORM_NDS 0
#endif
#ifndef MW_PLATFORM_3DS
#  define MW_PLATFORM_3DS 0
#endif
#ifndef MW_PLATFORM_SWITCH
#  define MW_PLATFORM_SWITCH 0
#endif
#ifndef MW_PLATFORM_PS2
#  define MW_PLATFORM_PS2 0
#endif
#ifndef MW_PLATFORM_PSP
#  define MW_PLATFORM_PSP 0
#endif
#ifndef MW_PLATFORM_VITA
#  define MW_PLATFORM_VITA 0
#endif
#ifndef MW_PLATFORM_PS3
#  define MW_PLATFORM_PS3 0
#endif
#ifndef MW_PLATFORM_ANDROID
#  define MW_PLATFORM_ANDROID 0
#endif
#ifndef MW_PLATFORM_GBA
#  define MW_PLATFORM_GBA 0
#endif
#ifndef MW_PLATFORM_PORTMASTER
#  define MW_PLATFORM_PORTMASTER 0
#endif
#ifndef MW_PLATFORM_WIN32
#  define MW_PLATFORM_WIN32 0
#endif
#ifndef MW_PLATFORM_UNKNOWN
#  define MW_PLATFORM_UNKNOWN 0
#endif

/*
 * Perfiles escalonados de memoria:
 *   TINY : <= 288 KB totales (GBA: 256 KB EWRAM + 32 KB IWRAM).
 *   LOW  : 1-2 MB RAM (PS1, Sega Saturn, MS-DOS) y TINY.
 *   MID  : 4-16 MB RAM (N64, Nintendo DS, Dreamcast).
 *   FULL : >= 24 MB RAM (GameCube, Wii, PS2, PSP, 3DS, Vita, Switch, PS3, PC).
 */
#define MW_PLATFORM_TINY_MEM (MW_PLATFORM_GBA)

/* En GBA, .bss cae en IWRAM (32 KB); .sbss va a EWRAM (256 KB). */
#ifndef MW_EWRAM_BSS
#  if MW_PLATFORM_GBA && defined(MW_GBA_USE_LIBTONC) && MW_GBA_USE_LIBTONC
#    define MW_EWRAM_BSS __attribute__((section(".sbss")))
#  else
#    define MW_EWRAM_BSS
#  endif
#endif

#define MW_PLATFORM_LOW_MEM \
    (MW_PLATFORM_TINY_MEM || MW_PLATFORM_DOS || MW_PLATFORM_PS1 || \
     MW_PLATFORM_SATURN)

#define MW_PLATFORM_MID_MEM \
    (MW_PLATFORM_N64 || MW_PLATFORM_NDS || MW_PLATFORM_DREAMCAST)

/* Activacion de escenas/recursos pesados segun perfil (sobreescribible). */
#ifndef MW_ENABLE_SCENE_LIVING
#  define MW_ENABLE_SCENE_LIVING (!MW_PLATFORM_LOW_MEM)
#endif
#ifndef MW_ENABLE_SCENE_STREAM
#  define MW_ENABLE_SCENE_STREAM (!MW_PLATFORM_LOW_MEM)
#endif
#ifndef MW_ENABLE_SCENE_ARCHI
#  define MW_ENABLE_SCENE_ARCHI (!MW_PLATFORM_LOW_MEM)
#endif
#ifndef MW_ENABLE_EXTRA_TEX
#  define MW_ENABLE_EXTRA_TEX (MW_ENABLE_SCENE_LIVING || MW_ENABLE_SCENE_STREAM || \
                               MW_ENABLE_SCENE_ARCHI)
#endif
#ifndef MW_ENABLE_WEATHER
#  define MW_ENABLE_WEATHER MW_ENABLE_EXTRA_TEX
#endif

/* Objetivos freestanding sin stdio de libc por defecto. */
#define MW_PLATFORM_NO_STDIO \
    (MW_PLATFORM_PS1 || MW_PLATFORM_N64 || MW_PLATFORM_SATURN || MW_PLATFORM_DREAMCAST || \
     MW_PLATFORM_GAMECUBE || MW_PLATFORM_WII || MW_PLATFORM_NDS || MW_PLATFORM_3DS || \
     MW_PLATFORM_SWITCH || MW_PLATFORM_PS2 || MW_PLATFORM_PSP || MW_PLATFORM_VITA || \
     MW_PLATFORM_PS3 || MW_PLATFORM_GBA)

/* Objetivos freestanding sin clock() de libc por defecto. */
#define MW_PLATFORM_NO_CLOCK \
    (MW_PLATFORM_PS1 || MW_PLATFORM_SATURN || MW_PLATFORM_DREAMCAST || \
     MW_PLATFORM_GAMECUBE || MW_PLATFORM_WII || MW_PLATFORM_NDS || MW_PLATFORM_3DS || \
     MW_PLATFORM_SWITCH || MW_PLATFORM_PS2 || MW_PLATFORM_PSP || MW_PLATFORM_VITA || \
     MW_PLATFORM_PS3 || MW_PLATFORM_GBA)

#endif /* MW_PLATFORM_H */
