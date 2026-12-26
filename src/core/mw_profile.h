/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_profile.h - Contadores y tiempos por subsistema (F0 del plan de mejoras).
 *
 * Sin dependencias de plataforma: core solo usa <time.h> como reloj por
 * defecto. Una plataforma puede aportar un reloj mas preciso con
 * mw_profile_set_tick_fn() (por ejemplo QPC en Win32 o uclock en DOS).
 *
 * Los contadores son siempre baratos (sumas de enteros). El render los usa
 * para medir spans y pixeles sombreados/escritos, que es lo que hace falta
 * para saber donde se va el tiempo antes de optimizar.
 */
#ifndef MW_PROFILE_H
#define MW_PROFILE_H

#include "mw_types.h"

typedef enum {
    MW_PROF_FRAME = 0,
    MW_PROF_SIM,
    MW_PROF_RENDER,
    MW_PROF_STREAM,
    MW_PROF_AUDIO,
    MW_PROF_UI,
    MW_PROF_COUNT
} mw_profile_subsystem;

typedef struct {
    u64 frames;

    /* Tiempo en ticks del reloj configurado, acumulado y del ultimo frame. */
    u64 ticks_total[MW_PROF_COUNT];
    u32 ticks_last[MW_PROF_COUNT];
    u32 ticks_per_sec;
    u32 ms_last;
    u32 ms_avg;

    /* Contadores de render (se acumulan hasta el siguiente reset). */
    u64 triangles;
    u64 draw_calls;
    u64 spans;           /* scanlines con span no vacio          */
    u64 pixels_shaded;   /* pixeles recorridos por el bucle       */
    u64 pixels_ztested;  /* pixeles que llegan al test de z       */
    u64 pixels_zrejected;/* pixeles descartados por el z-buffer   */
    u64 pixels_texels;   /* fetches reales de textura (tras z)    */
    u64 pixels_written;  /* pixeles que pasan el z-test y escriben */
    u64 mip_samples[4];  /* spans por nivel de mipmap             */
} mw_profile_stats;

/* Reloj de la plataforma: devuelve ticks monotonos (se admite wrap). */
typedef u32 (*mw_profile_tick_fn)(void);

void mw_profile_reset(void);
void mw_profile_set_tick_fn(mw_profile_tick_fn fn);
void mw_profile_set_ticks_per_sec(u32 ticks_per_sec);
u32  mw_profile_ticks(void);

void mw_profile_begin_frame(void);
void mw_profile_end_frame(void);
void mw_profile_begin(mw_profile_subsystem sys);
void mw_profile_end(mw_profile_subsystem sys);

/* Vista mutable de los contadores para instrumentar sin llamadas extra. */
extern mw_profile_stats mw_profile_global;

mw_profile_stats *mw_profile_counters(void);
void mw_profile_snapshot(mw_profile_stats *out);

#ifndef MW_ENABLE_PROFILE
#  if defined(NDEBUG)
#    define MW_ENABLE_PROFILE 0
#  else
#    define MW_ENABLE_PROFILE 1
#  endif
#endif

#if MW_ENABLE_PROFILE
#  define MW_PROF_ADD(field, n) (mw_profile_global.field += (u64)(n))
#else
#  define MW_PROF_ADD(field, n) ((void)0)
#endif

#endif /* MW_PROFILE_H */
