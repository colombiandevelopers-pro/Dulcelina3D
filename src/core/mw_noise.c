/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_noise.c - Value noise entero.
 */
#include "mw_noise.h"

static u32 mix32(u32 h)
{
    h ^= h >> 16;
    h *= 0x7feb352dU;
    h ^= h >> 15;
    h *= 0x846ca68bU;
    h ^= h >> 16;
    return h;
}

u32 mw_hash2_u32(s32 x, s32 z, u32 seed)
{
    u32 h = seed;
    h ^= (u32)x * 0x9E3779B1U;
    h ^= (u32)z * 0x85EBCA77U;
    return mix32(h);
}

/* Valor pseudoaleatorio 0..65535 -> 16.16 en [0,1). */
static fx lattice_fx(s32 ix, s32 iz, u32 seed)
{
    return (fx)(mw_hash2_u32(ix, iz, seed) >> 16);
}

/* Suavizado cubico 3f^2 - 2f^3 en 16.16. */
static fx smoothstep(fx f)
{
    fx f2 = fx_mul(f, f);
    return fx_mul(f2, (fx)(3 * FX_ONE - 2 * f));
}

fx mw_noise2(fx x, fx z, u32 seed)
{
    s32 ix = x >> 16;
    s32 iz = z >> 16;
    fx fx_ = x & 0xFFFF;
    fx fz_ = z & 0xFFFF;
    fx sx = smoothstep(fx_);
    fx sz = smoothstep(fz_);

    fx v00 = lattice_fx(ix,     iz,     seed);
    fx v10 = lattice_fx(ix + 1, iz,     seed);
    fx v01 = lattice_fx(ix,     iz + 1, seed);
    fx v11 = lattice_fx(ix + 1, iz + 1, seed);

    fx a = fx_lerp(v00, v10, sx);
    fx b = fx_lerp(v01, v11, sx);
    return fx_lerp(a, b, sz);
}

fx mw_fbm2(fx x, fx z, int octaves, u32 seed)
{
    fx total = 0;
    fx amplitude = FX_ONE;
    fx frequency = FX_ONE;
    fx norm = 0;
    int i;

    if (octaves < 1)
        octaves = 1;
    if (octaves > 6)
        octaves = 6;

    for (i = 0; i < octaves; ++i) {
        total += fx_mul(mw_noise2(fx_mul(x, frequency),
                                  fx_mul(z, frequency),
                                  seed + (u32)i * 1013u),
                        amplitude);
        norm += amplitude;
        amplitude >>= 1;
        frequency <<= 1;
    }

    if (norm <= 0)
        return 0;
    return fx_div(total, norm);
}

/* ------------------------------------------------------------------------- */
/* Ruido 3D (planetas, nubes volumetricas, sondas)                           */
/* ------------------------------------------------------------------------- */
u32 mw_hash3_u32(s32 x, s32 y, s32 z, u32 seed)
{
    u32 h = seed;
    h ^= (u32)x * 0x9E3779B1U;
    h ^= (u32)y * 0x85EBCA77U;
    h ^= (u32)z * 0xC2B2AE3DU;
    return mix32(h);
}

static fx lattice_fx3(s32 ix, s32 iy, s32 iz, u32 seed)
{
    return (fx)(mw_hash3_u32(ix, iy, iz, seed) >> 16);
}

fx mw_noise3(fx x, fx y, fx z, u32 seed)
{
    s32 ix = x >> 16, iy = y >> 16, iz = z >> 16;
    fx fx_ = x & 0xFFFF, fy_ = y & 0xFFFF, fz_ = z & 0xFFFF;
    fx sx = smoothstep(fx_);
    fx sy = smoothstep(fy_);
    fx sz = smoothstep(fz_);

    fx v000 = lattice_fx3(ix,     iy,     iz,     seed);
    fx v100 = lattice_fx3(ix + 1, iy,     iz,     seed);
    fx v010 = lattice_fx3(ix,     iy + 1, iz,     seed);
    fx v110 = lattice_fx3(ix + 1, iy + 1, iz,     seed);
    fx v001 = lattice_fx3(ix,     iy,     iz + 1, seed);
    fx v101 = lattice_fx3(ix + 1, iy,     iz + 1, seed);
    fx v011 = lattice_fx3(ix,     iy + 1, iz + 1, seed);
    fx v111 = lattice_fx3(ix + 1, iy + 1, iz + 1, seed);

    fx a = fx_lerp(fx_lerp(v000, v100, sx), fx_lerp(v010, v110, sx), sy);
    fx b = fx_lerp(fx_lerp(v001, v101, sx), fx_lerp(v011, v111, sx), sy);
    return fx_lerp(a, b, sz);
}

fx mw_fbm3(fx x, fx y, fx z, int octaves, u32 seed)
{
    fx total = 0;
    fx amplitude = FX_ONE;
    fx frequency = FX_ONE;
    fx norm = 0;
    int i;

    if (octaves < 1)
        octaves = 1;
    if (octaves > 6)
        octaves = 6;

    for (i = 0; i < octaves; ++i) {
        total += fx_mul(mw_noise3(fx_mul(x, frequency),
                                  fx_mul(y, frequency),
                                  fx_mul(z, frequency),
                                  seed + (u32)i * 1013u),
                        amplitude);
        norm += amplitude;
        amplitude >>= 1;
        frequency <<= 1;
    }

    if (norm <= 0)
        return 0;
    return fx_div(total, norm);
}
