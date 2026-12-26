/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_math.h - Algebra lineal 3D en punto fijo.
 *
 * Convencion: Y arriba, X derecha, Z hacia delante (mano derecha).
 * Las matrices son column-major (como OpenGL) para facilitar el port a
 * backends acelerados.
 */
#ifndef MW_MATH_H
#define MW_MATH_H

#include "mw_fixed.h"

typedef struct { fx x, z; } mw_vec2;
typedef struct { fx x, y, z; } mw_vec3;

/* Matriz 4x4 column-major: m[col*4 + row] */
typedef struct { fx m[16]; } mw_mat4;

/* ------------------------------------------------------------------------- */
/* Vectores                                                                  */
/* ------------------------------------------------------------------------- */
MW_INLINE mw_vec3 mw_vec3_make(fx x, fx y, fx z)
{
    mw_vec3 v; v.x = x; v.y = y; v.z = z; return v;
}

MW_INLINE mw_vec3 mw_vec3_add(mw_vec3 a, mw_vec3 b)
{
    return mw_vec3_make(a.x + b.x, a.y + b.y, a.z + b.z);
}

MW_INLINE mw_vec3 mw_vec3_sub(mw_vec3 a, mw_vec3 b)
{
    return mw_vec3_make(a.x - b.x, a.y - b.y, a.z - b.z);
}

MW_INLINE mw_vec3 mw_vec3_scale(mw_vec3 a, fx s)
{
    return mw_vec3_make(fx_mul(a.x, s), fx_mul(a.y, s), fx_mul(a.z, s));
}

MW_INLINE fx mw_vec3_dot(mw_vec3 a, mw_vec3 b)
{
    return (fx)((((s64)a.x * b.x) >> 16) +
                (((s64)a.y * b.y) >> 16) +
                (((s64)a.z * b.z) >> 16));
}

MW_INLINE mw_vec3 mw_vec3_cross(mw_vec3 a, mw_vec3 b)
{
    mw_vec3 r;
    r.x = (fx)((((s64)a.y * b.z) - ((s64)a.z * b.y)) >> 16);
    r.y = (fx)((((s64)a.z * b.x) - ((s64)a.x * b.z)) >> 16);
    r.z = (fx)((((s64)a.x * b.y) - ((s64)a.y * b.x)) >> 16);
    return r;
}

fx mw_vec3_length(mw_vec3 v);
mw_vec3 mw_vec3_normalize(mw_vec3 v);
mw_vec3 mw_vec3_lerp(mw_vec3 a, mw_vec3 b, fx t);

/* ------------------------------------------------------------------------- */
/* Matrices                                                                  */
/* ------------------------------------------------------------------------- */
void mw_mat4_identity(mw_mat4 *out);
void mw_mat4_mul(mw_mat4 *out, const mw_mat4 *a, const mw_mat4 *b);
void mw_mat4_translation(mw_mat4 *out, fx x, fx y, fx z);
void mw_mat4_rotation_x(mw_mat4 *out, s32 angle);
void mw_mat4_rotation_y(mw_mat4 *out, s32 angle);
void mw_mat4_rotation_z(mw_mat4 *out, s32 angle);
void mw_mat4_perspective(mw_mat4 *out, fx focal, fx aspect, fx znear, fx zfar);
mw_vec3 mw_mat4_transform_point(const mw_mat4 *m, mw_vec3 p);
mw_vec3 mw_mat4_transform_dir(const mw_mat4 *m, mw_vec3 d);

#endif /* MW_MATH_H */
