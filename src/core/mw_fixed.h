/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_fixed.h - Aritmetica de punto fijo 16.16 (nucleo del motor).
 *
 * Reglas:
 *   - Ninguna operacion usa float. Todo son enteros de 32/64 bits.
 *   - Los productos intermedios se hacen en int64_t para evitar overflow.
 *   - fx_t representa "unidades * 65536".
 *
 * Angulos propios del motor: 4096 unidades por vuelta (12 bits).
 * La tabla seno es una Q15 de 4096 pasos generada offline (mw_sintab.h):
 * 8 KB en ROM, sin inicializacion en runtime y sin FPU.
 */
#ifndef MW_FIXED_H
#define MW_FIXED_H

#include "mw_types.h"

typedef int32_t fx_t;
typedef fx_t fx;

#define FX_SHIFT   16
#define FX_ONE     ((fx)1 << FX_SHIFT)          /* 1.0        */
#define FX_HALF    ((fx)1 << (FX_SHIFT - 1))    /* 0.5        */
#define FX_MAX     ((fx)0x7FFFFFFF)

#define FX(a)      ((fx)((a) * 65536))
#define FX_INT(a)  ((a) >> FX_SHIFT)

/* Angulos: una vuelta completa = 4096 unidades. */
#define MW_ANGLE_BITS  12
#define MW_TURN        (1 << MW_ANGLE_BITS)     /* 4096 */
#define MW_ANGLE_MASK  (MW_TURN - 1)
#define MW_HALF_TURN   (MW_TURN / 2)
#define MW_QUARTER_TURN (MW_TURN / 4)

/* ------------------------------------------------------------------------- */
/* Operaciones basicas                                                       */
/* ------------------------------------------------------------------------- */
MW_INLINE fx fx_from_int(s32 v) { return (fx)(v << FX_SHIFT); }
MW_INLINE s32 fx_to_int(fx v)   { return v >> FX_SHIFT; }

MW_INLINE fx fx_mul(fx a, fx b)
{
    /* Desplazamiento aritmetico >> 16: en ARM7TDMI/ARM9/R3000/SH-2 evita las
     * ~6 instrucciones de ajuste de signo que genera / 65536. */
    return (fx)(((s64)a * (s64)b) >> 16);
}

MW_INLINE fx fx_div(fx a, fx b)
{
    if (b == 0) return 0;
    return (fx)((((s64)a) << 16) / (s64)b);
}

MW_INLINE fx fx_abs(fx a) { return a < 0 ? -a : a; }

MW_INLINE fx fx_lerp(fx a, fx b, fx t)
{
    return a + fx_mul(b - a, t);
}

MW_INLINE fx fx_min(fx a, fx b) { return a < b ? a : b; }
MW_INLINE fx fx_max(fx a, fx b) { return a > b ? a : b; }

MW_INLINE fx fx_clamp(fx v, fx lo, fx hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

/* Redondeo a entero mas cercano (positivo y negativo, mitad hacia fuera). */
MW_INLINE s32 fx_round(fx v)
{
    if (v >= 0)
        return (s32)(((s64)v + FX_HALF) >> FX_SHIFT);
    return -(s32)(((-(s64)v) + FX_HALF) >> FX_SHIFT);
}

/* ------------------------------------------------------------------------- */
/* Raiz cuadrada                                                             */
/* ------------------------------------------------------------------------- */
fx fx_sqrt(fx v);

/*
 * Raiz cuadrada de un cuadrado ya expresado en 16.16 (s64).
 * fx_dist2d/3d y mw_vec3_length acumulan el cuadrado en 64 bits; esta funcion
 * evita truncarlo a fx (que desbordaba a partir de ~181 unidades).
 */
fx fx_sqrt_d2(s64 d2);

/* ------------------------------------------------------------------------- */
/* Trigonometria: tabla Q15 de 4096 entradas en ROM (mw_sintab.h).          */
/* ------------------------------------------------------------------------- */
void fx_trig_init(void);
fx fx_sin(s32 angle);
fx fx_cos(s32 angle);
MW_INLINE void fx_sincos(s32 angle, fx *s, fx *c)
{
    *s = fx_sin(angle);
    *c = fx_cos(angle);
}

/* Normaliza cualquier entero al rango [0, 4095]. */
MW_INLINE s32 fx_angle_norm(s32 a) { return a & MW_ANGLE_MASK; }

/* Interpolacion angular por el camino corto. */
fx fx_angle_lerp(s32 from, s32 to, fx t);

/* ------------------------------------------------------------------------- */
/* Utilidades int64 para distancias (evitan overflow al elevar al cuadrado) */
/* ------------------------------------------------------------------------- */
s64 fx_dist2d_sq(fx ax, fx az, fx bx, fx bz);
fx  fx_dist2d(fx ax, fx az, fx bx, fx bz);
fx  fx_dist3d(fx ax, fx ay, fx az, fx bx, fx by, fx bz);

#endif /* MW_FIXED_H */
