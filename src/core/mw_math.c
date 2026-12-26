/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_math.c - Implementacion de algebra lineal en punto fijo.
 */
#include "mw_math.h"

fx mw_vec3_length(mw_vec3 v)
{
    s64 d2 = 0;
    d2 += ((s64)v.x * v.x) >> 16;
    d2 += ((s64)v.y * v.y) >> 16;
    d2 += ((s64)v.z * v.z) >> 16;
    return fx_sqrt_d2(d2);
}

mw_vec3 mw_vec3_normalize(mw_vec3 v)
{
    fx len = mw_vec3_length(v);
    if (len <= 0)
        return mw_vec3_make(0, 0, 0);
    return mw_vec3_make(fx_div(v.x, len), fx_div(v.y, len), fx_div(v.z, len));
}

mw_vec3 mw_vec3_lerp(mw_vec3 a, mw_vec3 b, fx t)
{
    return mw_vec3_make(fx_lerp(a.x, b.x, t),
                        fx_lerp(a.y, b.y, t),
                        fx_lerp(a.z, b.z, t));
}

/* ------------------------------------------------------------------------- */
/* Matrices                                                                  */
/* ------------------------------------------------------------------------- */
void mw_mat4_identity(mw_mat4 *out)
{
    int i;
    for (i = 0; i < 16; ++i)
        out->m[i] = 0;
    out->m[0] = FX_ONE;
    out->m[5] = FX_ONE;
    out->m[10] = FX_ONE;
    out->m[15] = FX_ONE;
}

void mw_mat4_mul(mw_mat4 *out, const mw_mat4 *a, const mw_mat4 *b)
{
    mw_mat4 tmp;
    int c, r, k;
    for (c = 0; c < 4; ++c) {
        for (r = 0; r < 4; ++r) {
            s64 sum = 0;
            for (k = 0; k < 4; ++k)
                sum += ((s64)a->m[k * 4 + r] * b->m[c * 4 + k]) >> 16;
            tmp.m[c * 4 + r] = (fx)sum;
        }
    }
    *out = tmp;
}

void mw_mat4_translation(mw_mat4 *out, fx x, fx y, fx z)
{
    mw_mat4_identity(out);
    out->m[12] = x;
    out->m[13] = y;
    out->m[14] = z;
}

void mw_mat4_rotation_x(mw_mat4 *out, s32 angle)
{
    fx s = fx_sin(angle), c = fx_cos(angle);
    mw_mat4_identity(out);
    out->m[5] = c;  out->m[6] = s;
    out->m[9] = -s; out->m[10] = c;
}

void mw_mat4_rotation_y(mw_mat4 *out, s32 angle)
{
    fx s = fx_sin(angle), c = fx_cos(angle);
    mw_mat4_identity(out);
    out->m[0] = c;  out->m[2] = -s;
    out->m[8] = s;  out->m[10] = c;
}

void mw_mat4_rotation_z(mw_mat4 *out, s32 angle)
{
    fx s = fx_sin(angle), c = fx_cos(angle);
    mw_mat4_identity(out);
    out->m[0] = c;  out->m[1] = s;
    out->m[4] = -s; out->m[5] = c;
}

void mw_mat4_perspective(mw_mat4 *out, fx focal, fx aspect, fx znear, fx zfar)
{
    int i;
    for (i = 0; i < 16; ++i)
        out->m[i] = 0;
    out->m[0] = fx_div(focal, aspect);
    out->m[5] = focal;
    out->m[10] = fx_div(zfar + znear, zfar - znear);
    out->m[11] = -FX_ONE;
    out->m[14] = fx_div(fx_mul(2, fx_mul(zfar, znear)), zfar - znear);
}

mw_vec3 mw_mat4_transform_point(const mw_mat4 *m, mw_vec3 p)
{
    mw_vec3 r;
    r.x = (fx)((((s64)m->m[0] * p.x) + ((s64)m->m[4] * p.y) +
                ((s64)m->m[8] * p.z)) >> 16) + m->m[12];
    r.y = (fx)((((s64)m->m[1] * p.x) + ((s64)m->m[5] * p.y) +
                ((s64)m->m[9] * p.z)) >> 16) + m->m[13];
    r.z = (fx)((((s64)m->m[2] * p.x) + ((s64)m->m[6] * p.y) +
                ((s64)m->m[10] * p.z)) >> 16) + m->m[14];
    return r;
}

mw_vec3 mw_mat4_transform_dir(const mw_mat4 *m, mw_vec3 d)
{
    mw_vec3 r;
    r.x = (fx)((((s64)m->m[0] * d.x) + ((s64)m->m[4] * d.y) +
                ((s64)m->m[8] * d.z)) >> 16);
    r.y = (fx)((((s64)m->m[1] * d.x) + ((s64)m->m[5] * d.y) +
                ((s64)m->m[9] * d.z)) >> 16);
    r.z = (fx)((((s64)m->m[2] * d.x) + ((s64)m->m[6] * d.y) +
                ((s64)m->m[10] * d.z)) >> 16);
    return r;
}
