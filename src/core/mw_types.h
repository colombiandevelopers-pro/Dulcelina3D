/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_types.h - Tipos base portables.
 *
 * C99 estricto: solo stdint.h / stddef.h para que funcione identico en
 * DJGPP (MS-DOS), MinGW (Windows) y los SDK de consolas.
 */
#ifndef MW_TYPES_H
#define MW_TYPES_H

#include <stdint.h>
#include <stddef.h>

typedef uint8_t  u8;
typedef int8_t   s8;
typedef uint16_t u16;
typedef int16_t  s16;
typedef uint32_t u32;
typedef int32_t  s32;
typedef uint64_t u64;
typedef int64_t  s64;

#ifndef MW_INLINE
#  if defined(__GNUC__)
#    define MW_INLINE static inline __attribute__((unused))
#  else
#    define MW_INLINE static inline
#  endif
#endif

#ifndef MW_NULL
#  define MW_NULL ((void *)0)
#endif

#define MW_MIN(a, b) ((a) < (b) ? (a) : (b))
#define MW_MAX(a, b) ((a) > (b) ? (a) : (b))
#define MW_CLAMP(v, lo, hi) ((v) < (lo) ? (lo) : ((v) > (hi) ? (hi) : (v)))
#define MW_ARRAY_LEN(a) ((int)(sizeof(a) / sizeof((a)[0])))

#endif /* MW_TYPES_H */
