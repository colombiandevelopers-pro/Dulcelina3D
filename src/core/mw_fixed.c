/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_fixed.c - Implementacion de punto fijo 16.16.
 */
#include "mw_fixed.h"
#include "mw_sintab.h"

/* ------------------------------------------------------------------------- */
/* Trigonometria: tabla Q15 de 4096 pasos generada offline.                  */
/* 8 KB en ROM, sin inicializacion en runtime y sin FPU.                     */
/* ------------------------------------------------------------------------- */
void fx_trig_init(void)
{
    /* La tabla es constante; se conserva la API para futuros backends
       que quieran inicializar tablas propias. */
}

fx fx_sin(s32 angle)
{
    return (fx)((s32)mw_sin_q15[angle & MW_ANGLE_MASK] << 1);
}

fx fx_cos(s32 angle)
{
    return fx_sin(angle + MW_QUARTER_TURN);
}

fx fx_angle_lerp(s32 from, s32 to, fx t)
{
    s32 delta = (to - from) & MW_ANGLE_MASK;
    if (delta > MW_HALF_TURN)
        delta -= MW_TURN;
    return from + fx_mul(delta, t);
}

/* ------------------------------------------------------------------------- */
/* Raiz cuadrada entera (metodo de resta binaria).                           */
/* ------------------------------------------------------------------------- */
static u64 isqrt_u64(u64 n)
{
    u64 res = 0;
    u64 bit = (u64)1 << 62;

    while (bit > n)
        bit >>= 2;

    while (bit != 0) {
        if (n >= res + bit) {
            n -= res + bit;
            res = (res >> 1) + bit;
        } else {
            res >>= 1;
        }
        bit >>= 2;
    }
    return res;
}

fx fx_sqrt(fx v)
{
    u64 res;

    if (v <= 0)
        return 0;

    res = isqrt_u64(((u64)(u32)v) << 16);
    if (res > (u64)FX_MAX)
        return FX_MAX;
    return (fx)res;
}

fx fx_sqrt_d2(s64 d2)
{
    u64 u, res;

    if (d2 <= 0)
        return 0;
    u = (u64)d2;
    /*
     * Para d2 < 2^48, (d2 << 16) cabe en u64 y el resultado es identico
     * bit a bit al de fx_sqrt((fx)d2) cuando este no desbordaba. Ese rango
     * cubre longitudes de hasta ~150.000 unidades. Si se supera, se calcula
     * con 8 bits menos de fraccion (saturado a FX_MAX de todos modos).
     */
    if (u <= (0xFFFFFFFFFFFFFFFFull >> 16))
        res = isqrt_u64(u << 16);
    else
        res = isqrt_u64(u) << 8;
    if (res > (u64)FX_MAX)
        return FX_MAX;
    return (fx)res;
}

/* ------------------------------------------------------------------------- */
/* Distancias                                                                */
/* ------------------------------------------------------------------------- */
s64 fx_dist2d_sq(fx ax, fx az, fx bx, fx bz)
{
    s64 dx = (s64)ax - (s64)bx;
    s64 dz = (s64)az - (s64)bz;
    /* Normalizar de 16.16 a 32.16 antes de elevar para no desbordar. */
    return ((dx * dx) >> 16) + ((dz * dz) >> 16);
}

fx fx_dist2d(fx ax, fx az, fx bx, fx bz)
{
    return fx_sqrt_d2(fx_dist2d_sq(ax, az, bx, bz));
}

fx fx_dist3d(fx ax, fx ay, fx az, fx bx, fx by, fx bz)
{
    s64 dx = (s64)ax - (s64)bx;
    s64 dy = (s64)ay - (s64)by;
    s64 dz = (s64)az - (s64)bz;
    s64 d2 = ((dx * dx) >> 16) + ((dy * dy) >> 16) + ((dz * dz) >> 16);
    return fx_sqrt_d2(d2);
}
