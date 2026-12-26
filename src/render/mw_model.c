/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_model.c - Carga y render de modelos MDL3 (formato binario propio).
 *
 * El bloque se valida una vez al cargar y luego se usa con casts directos.
 * No hay asignaciones dinamicas ni parseo en runtime.
 */
#include "mw_model.h"
#include "mw_render.h"
#include "mw_pack.h"
#include "mw_file.h"
#include "mw_endian.h"
#include "mw_platform.h"

/* Scratch para cachear vertices transformados por instancia (evita
 * recalcular la misma matriz 3x3 4-6 veces por vertice en mallas cerradas). */
#if MW_PLATFORM_TINY_MEM
#  define MW_MODEL_SCRATCH_VERTS 96
#elif MW_PLATFORM_LOW_MEM
#  define MW_MODEL_SCRATCH_VERTS 128
#elif MW_PLATFORM_MID_MEM
#  define MW_MODEL_SCRATCH_VERTS 384
#else
#  define MW_MODEL_SCRATCH_VERTS 1536
#endif

static mw_vec3 g_xform_scratch[MW_MODEL_SCRATCH_VERTS];

static const mw_model_asset *g_sphere_model;
static int g_sphere_frame = -1;
static fx g_sphere_radius;
static fx g_sphere_clen;

/* Backend opcional de instancing (se define al final del archivo). */
static mw_model_instances_fn g_instance_backend;
/* En perfiles low-mem/consola (DOS, PS1) activamos backface culling por
 * defecto ahora que los assets se generan con --fix-winding. */
static int g_backface_cull = MW_PLATFORM_LOW_MEM ? 1 : 0;

void mw_model_set_backface_cull(int enabled)
{
    g_backface_cull = enabled ? 1 : 0;
}

int mw_model_backface_cull_enabled(void)
{
    return g_backface_cull;
}

/* ------------------------------------------------------------------------- */
/* Validacion del bloque                                                     */
/* ------------------------------------------------------------------------- */
static int model_range(u32 off, u32 count, u32 elem, u32 size)
{
    u64 end;

    if ((off & 3u) != 0)
        return 0;
    end = (u64)off + (u64)count * (u64)elem;
    return end <= (u64)size;
}

int mw_model_swap_endian(void *file_buf, u32 file_size)
{
    mw_mdl_header *h;
    mw_mdl_tri *tris;
    mw_mdl_frame *frames;
    mw_mdl_vert *verts;
    u32 total_verts, i;
    int hdr_swapped_in;

    if (!file_buf || file_size < MW_MODEL_HEADER_SIZE)
        return 0;
    if (((uintptr_t)file_buf & 3u) != 0)
        return 0;

    h = (mw_mdl_header *)file_buf;
    if (h->magic == MW_MODEL_MAGIC_SWAPPED) {
        hdr_swapped_in = 1;
    } else if (h->magic == MW_MODEL_MAGIC) {
        hdr_swapped_in = 0;
    } else {
        return 0;
    }

    if (hdr_swapped_in) {
        h->magic      = mw_bswap32(h->magic);
        h->version    = mw_bswap16(h->version);
        h->flags      = mw_bswap16(h->flags);
        h->num_verts  = mw_bswap16(h->num_verts);
        h->num_tris   = mw_bswap16(h->num_tris);
        h->num_frames = mw_bswap16(h->num_frames);
        h->num_bones  = mw_bswap16(h->num_bones);
        for (i = 0; i < 3; ++i) {
            h->scale[i]  = (s32)mw_bswap32((u32)h->scale[i]);
            h->origin[i] = (s32)mw_bswap32((u32)h->origin[i]);
        }
        h->off_tris   = mw_bswap32(h->off_tris);
        h->off_frames = mw_bswap32(h->off_frames);
        h->off_verts  = mw_bswap32(h->off_verts);
    }

    if (h->version != MW_MODEL_VERSION ||
        h->num_verts == 0 || h->num_tris == 0 || h->num_frames == 0 ||
        h->off_tris < MW_MODEL_HEADER_SIZE ||
        h->off_frames < MW_MODEL_HEADER_SIZE ||
        h->off_verts < MW_MODEL_HEADER_SIZE ||
        !model_range(h->off_tris, h->num_tris, (u32)sizeof(mw_mdl_tri), file_size) ||
        !model_range(h->off_frames, h->num_frames, (u32)sizeof(mw_mdl_frame), file_size) ||
        (u64)h->num_frames * (u64)h->num_verts > 0xFFFFFFFFu) {
        return 0;
    }

    total_verts = (u32)h->num_frames * (u32)h->num_verts;
    if (!model_range(h->off_verts, total_verts, (u32)sizeof(mw_mdl_vert), file_size))
        return 0;

    tris = (mw_mdl_tri *)((u8 *)file_buf + h->off_tris);
    for (i = 0; i < h->num_tris; ++i) {
        int c;
        for (c = 0; c < 3; ++c) {
            tris[i].v[c]     = mw_bswap16(tris[i].v[c]);
            tris[i].u[c]     = (s16)mw_bswap16((u16)tris[i].u[c]);
            tris[i].v_tex[c] = (s16)mw_bswap16((u16)tris[i].v_tex[c]);
        }
    }

    frames = (mw_mdl_frame *)((u8 *)file_buf + h->off_frames);
    for (i = 0; i < h->num_frames; ++i) {
        int c;
        for (c = 0; c < 3; ++c) {
            frames[i].bmin[c] = (s16)mw_bswap16((u16)frames[i].bmin[c]);
            frames[i].bmax[c] = (s16)mw_bswap16((u16)frames[i].bmax[c]);
        }
        frames[i].first_vert = mw_bswap32(frames[i].first_vert);
    }

    verts = (mw_mdl_vert *)((u8 *)file_buf + h->off_verts);
    for (i = 0; i < total_verts; ++i) {
        verts[i].x = (s16)mw_bswap16((u16)verts[i].x);
        verts[i].y = (s16)mw_bswap16((u16)verts[i].y);
        verts[i].z = (s16)mw_bswap16((u16)verts[i].z);
    }

    if (!hdr_swapped_in) {
        h->magic      = mw_bswap32(h->magic);
        h->version    = mw_bswap16(h->version);
        h->flags      = mw_bswap16(h->flags);
        h->num_verts  = mw_bswap16(h->num_verts);
        h->num_tris   = mw_bswap16(h->num_tris);
        h->num_frames = mw_bswap16(h->num_frames);
        h->num_bones  = mw_bswap16(h->num_bones);
        for (i = 0; i < 3; ++i) {
            h->scale[i]  = (s32)mw_bswap32((u32)h->scale[i]);
            h->origin[i] = (s32)mw_bswap32((u32)h->origin[i]);
        }
        h->off_tris   = mw_bswap32(h->off_tris);
        h->off_frames = mw_bswap32(h->off_frames);
        h->off_verts  = mw_bswap32(h->off_verts);
    }

    return 1;
}

int mw_model_bind(mw_model_asset *out, const void *file_buf, u32 file_size)
{
    const mw_mdl_header *h;
    u32 total_verts;

    if (!out)
        return 0;

    out->hdr = MW_NULL;
    out->tris = MW_NULL;
    out->frames = MW_NULL;
    out->verts = MW_NULL;
    out->size = 0;

    if (!file_buf || file_size < MW_MODEL_HEADER_SIZE)
        return 0;
    if (((uintptr_t)file_buf & 3u) != 0)
        return 0;       /* PS1/SH-2: casts a uint32 exigen alineacion */

    h = (const mw_mdl_header *)file_buf;
    /*
     * MDL3 se consume cero-copia en el endianness del host. Un magic
     * byte-swapped significa que el asset es del otro endianness (por
     * ejemplo un modelo LE en N64 big-endian): se rechaza limpio y se
     * convierte offline. Ver mw_endian.h.
     */
    if (h->magic == MW_MODEL_MAGIC_SWAPPED)
        return 0;
    if (h->magic != MW_MODEL_MAGIC)
        return 0;
    if (h->version != MW_MODEL_VERSION)
        return 0;
    if (h->num_verts == 0 || h->num_tris == 0 || h->num_frames == 0)
        return 0;
    if (h->off_tris < MW_MODEL_HEADER_SIZE ||
        h->off_frames < MW_MODEL_HEADER_SIZE ||
        h->off_verts < MW_MODEL_HEADER_SIZE)
        return 0;

    if (!model_range(h->off_tris, h->num_tris,
                     (u32)sizeof(mw_mdl_tri), file_size))
        return 0;
    if (!model_range(h->off_frames, h->num_frames,
                     (u32)sizeof(mw_mdl_frame), file_size))
        return 0;

    if ((u64)h->num_frames * (u64)h->num_verts > 0xFFFFFFFFu)
        return 0;
    total_verts = (u32)h->num_frames * (u32)h->num_verts;
    if (!model_range(h->off_verts, total_verts,
                     (u32)sizeof(mw_mdl_vert), file_size))
        return 0;

    out->hdr = h;
    out->tris = (const mw_mdl_tri *)((const u8 *)file_buf + h->off_tris);
    out->frames = (const mw_mdl_frame *)((const u8 *)file_buf + h->off_frames);
    out->verts = (const mw_mdl_vert *)((const u8 *)file_buf + h->off_verts);
    out->size = file_size;
    return 1;
}

int mw_model_load_file(mw_model_asset *out, mw_arena *arena, const char *path)
{
    mw_file f;
    long size;
    void *mem;

    if (!out || !arena || !path)
        return 0;

    /* Un pack global tiene prioridad: evita abrir archivos sueltos en la
     * plataforma cuando el contenido ya esta empaquetado. */
    if (mw_pack_global()) {
        const mw_pack_entry *e = mw_pack_find_path(mw_pack_global(), path);
        if (e) {
            mem = mw_arena_alloc(arena, e->raw_size, 4);
            if (!mem)
                return 0;
            if (mw_pack_read(mw_pack_global(), e, mem, e->raw_size) !=
                e->raw_size)
                return 0;
            return mw_model_bind(out, mem, e->raw_size);
        }
    }

    if (!mw_file_open_read(&f, path))
        return 0;

    size = mw_file_size(&f);
    if (size <= 0 || (unsigned long)size > 0xFFFFFFFFu) {
        mw_file_close(&f);
        return 0;
    }
    if (!mw_file_seek(&f, 0)) {
        mw_file_close(&f);
        return 0;
    }

    mem = mw_arena_alloc(arena, (size_t)size, 4);
    if (!mem) {
        mw_file_close(&f);
        return 0;
    }
    if (mw_file_read(&f, mem, (size_t)size) != (size_t)size) {
        mw_file_close(&f);
        return 0;
    }
    mw_file_close(&f);

    /* En hosts big-endian (N64/Saturn/GC/Wii/PS3), convierte bloques LE
     * en sitio antes de validarlos cero-copia. */
    if ((u32)size >= MW_MODEL_HEADER_SIZE &&
        ((const mw_mdl_header *)mem)->magic == MW_MODEL_MAGIC_SWAPPED) {
        mw_model_swap_endian(mem, (u32)size);
    }

    return mw_model_bind(out, mem, (u32)size);
}

int mw_model_frame_count(const mw_model_asset *m)
{
    if (!m || !m->hdr)
        return 0;
    return (int)m->hdr->num_frames;
}

/* ------------------------------------------------------------------------- */
/* Transformacion de instancia                                               */
/* ------------------------------------------------------------------------- */
typedef struct {
    fx m[9];        /* fila 0, fila 1, fila 2 */
} model_rot;

static void model_rot_build(model_rot *r, s32 yaw, s32 pitch, s32 roll)
{
    fx cy = fx_cos(yaw);
    fx sy = fx_sin(yaw);
    fx cp = fx_cos(pitch);
    fx sp = fx_sin(pitch);
    fx cr = fx_cos(roll);
    fx sr = fx_sin(roll);

    /* R = Ry(yaw) * Rx(pitch) * Rz(roll). */
    fx r00 = cr;
    fx r01 = -sr;
    fx r02 = 0;

    fx r10 = fx_mul(cp, sr);
    fx r11 = fx_mul(cp, cr);
    fx r12 = -sp;

    fx r20 = fx_mul(sp, sr);
    fx r21 = fx_mul(sp, cr);
    fx r22 = cp;

    r->m[0] = fx_mul(cy, r00) + fx_mul(sy, r20);
    r->m[1] = fx_mul(cy, r01) + fx_mul(sy, r21);
    r->m[2] = fx_mul(cy, r02) + fx_mul(sy, r22);

    r->m[3] = r10;
    r->m[4] = r11;
    r->m[5] = r12;

    r->m[6] = -fx_mul(sy, r00) + fx_mul(cy, r20);
    r->m[7] = -fx_mul(sy, r01) + fx_mul(cy, r21);
    r->m[8] = -fx_mul(sy, r02) + fx_mul(cy, r22);
}

static mw_vec3 model_point(const mw_mdl_vert *v, const model_rot *r,
                           const mw_model_pose *pose,
                           fx step_x, fx step_y, fx step_z)
{
    /*
     * Los vertices se guardan relativos al pivote (hdr->origin), que es el
     * origen local de la instancia. h->scale[] es el paso 16.16 por unidad
     * cuantizada (valores muy pequenos: 1, 2, 5...). La escala de la pose se
     * aplica DESPUES de q*step: multiplicar antes los pasos por pose.scale
     * truncaba a 0/1 (la ambulancia con scale 0.55 se aplanaba e incluso
     * desaparecia). hdr->origin queda como metadato para herramientas.
     */
    fx mx = (fx)((s64)v->x * step_x);
    fx my = (fx)((s64)v->y * step_y);
    fx mz = (fx)((s64)v->z * step_z);
    fx lx = fx_mul(mx, pose->scale);
    fx ly = fx_mul(my, pose->scale);
    fx lz = fx_mul(mz, pose->scale);

    return mw_vec3_make(
        pose->pos.x + fx_mul(r->m[0], lx) + fx_mul(r->m[1], ly) +
                     fx_mul(r->m[2], lz),
        pose->pos.y + fx_mul(r->m[3], lx) + fx_mul(r->m[4], ly) +
                     fx_mul(r->m[5], lz),
        pose->pos.z + fx_mul(r->m[6], lx) + fx_mul(r->m[7], ly) +
                     fx_mul(r->m[8], lz));
}

static u8 model_shade(u8 light, u8 global)
{
    int l = light;
    int s;
    if (l > 15) l = 15;
    s = (l * (int)global + 7) / 15;
    if (s < 0) s = 0;
    if (s > 15) s = 15;
    return (u8)s;
}

void mw_model_bounds(const mw_model_asset *m, int frame, fx extra_scale,
                     mw_vec3 *out_min, mw_vec3 *out_max)
{
    const mw_mdl_header *h;
    const mw_mdl_frame *fr;
    fx sx, sy, sz;
    int i;

    if (out_min) *out_min = mw_vec3_make(0, 0, 0);
    if (out_max) *out_max = mw_vec3_make(0, 0, 0);
    if (!m || !m->hdr)
        return;

    h = m->hdr;
    if (frame < 0) frame = 0;
    if (frame >= (int)h->num_frames) frame = (int)h->num_frames - 1;
    fr = &m->frames[frame];

    if (extra_scale <= 0)
        extra_scale = FX_ONE;
    sx = h->scale[0];
    sy = h->scale[1];
    sz = h->scale[2];

    for (i = 0; i < 3; ++i) {
        fx a = (i == 0) ? sx : (i == 1) ? sy : sz;
        /* Igual que model_point: primero q*step y luego la escala extra. */
        fx v0 = fx_mul((fx)((s64)fr->bmin[i] * a), extra_scale);
        fx v1 = fx_mul((fx)((s64)fr->bmax[i] * a), extra_scale);
        if (v0 > v1) { fx t = v0; v0 = v1; v1 = t; }
        if (out_min) {
            if (i == 0) out_min->x = v0;
            else if (i == 1) out_min->y = v0;
            else out_min->z = v0;
        }
        if (out_max) {
            if (i == 0) out_max->x = v1;
            else if (i == 1) out_max->y = v1;
            else out_max->z = v1;
        }
    }
}

static int model_draw_rot(const mw_model_asset *m, int frame,
                          const mw_model_pose *pose, const model_rot *rot,
                          u8 shade, u8 fog, int texture)
{
    const mw_mdl_header *h;
    const mw_mdl_frame *fr;
    const mw_mdl_vert *vb;
    mw_model_pose p;
    fx sx, sy, sz;
    u32 first, total_verts;
    int tex;
    int emitted = 0;
    int t;

    h = m->hdr;
    if (frame < 0) frame = 0;
    if (frame >= (int)h->num_frames) frame = (int)h->num_frames - 1;

    fr = &m->frames[frame];
    total_verts = (u32)h->num_frames * (u32)h->num_verts;
    first = fr->first_vert;
    if (first >= total_verts || first + (u32)h->num_verts > total_verts)
        first = (u32)frame * (u32)h->num_verts;
    vb = m->verts + first;

    p = *pose;
    if (p.scale <= 0)
        p.scale = FX_ONE;

    /* Pasos en bruto: model_point aplica p.scale tras q*step. */
    sx = h->scale[0];
    sy = h->scale[1];
    sz = h->scale[2];

    tex = (texture < 0) ? (int)h->tex_id : texture;

    /* Transformar cada vertice unico una sola vez si cabe en el scratch. */
    {
        model_rot srot = *rot;
        int use_scratch = (h->num_verts <= MW_MODEL_SCRATCH_VERTS);
        const mw_camera *cam = g_backface_cull ? mw_render_camera() : MW_NULL;
        u32 vi;

        if (p.scale != FX_ONE) {
            int mi;
            for (mi = 0; mi < 9; ++mi)
                srot.m[mi] = fx_mul(srot.m[mi], p.scale);
        }

        if (use_scratch) {
            for (vi = 0; vi < h->num_verts; ++vi) {
                const mw_mdl_vert *v = &vb[vi];
                fx mx = (fx)((s64)v->x * sx);
                fx my = (fx)((s64)v->y * sy);
                fx mz = (fx)((s64)v->z * sz);
                g_xform_scratch[vi].x = p.pos.x + fx_mul(srot.m[0], mx) +
                                        fx_mul(srot.m[1], my) + fx_mul(srot.m[2], mz);
                g_xform_scratch[vi].y = p.pos.y + fx_mul(srot.m[3], mx) +
                                        fx_mul(srot.m[4], my) + fx_mul(srot.m[5], mz);
                g_xform_scratch[vi].z = p.pos.z + fx_mul(srot.m[6], mx) +
                                        fx_mul(srot.m[7], my) + fx_mul(srot.m[8], mz);
            }
        }

        for (t = 0; t < (int)h->num_tris; ++t) {
            const mw_mdl_tri *tri = &m->tris[t];
            mw_vec3 p0, p1, p2;
            mw_vertex a, b, c;
            u32 i0 = tri->v[0];
            u32 i1 = tri->v[1];
            u32 i2 = tri->v[2];
            int tri_tex = tex;

            if (i0 >= h->num_verts || i1 >= h->num_verts || i2 >= h->num_verts)
                continue;

            if ((tri->flags & MW_MDL_TRI_TEX) && tri->pad < MW_MAX_TEXTURES)
                tri_tex = (int)tri->pad;

            if (use_scratch) {
                p0 = g_xform_scratch[i0];
                p1 = g_xform_scratch[i1];
                p2 = g_xform_scratch[i2];
            } else {
                p0 = model_point(&vb[i0], rot, &p, sx, sy, sz);
                p1 = model_point(&vb[i1], rot, &p, sx, sy, sz);
                p2 = model_point(&vb[i2], rot, &p, sx, sy, sz);
            }

            if (g_backface_cull && !(tri->flags & MW_MDL_TRI_TWO_SIDED)) {
                s64 e1x = (s64)(p1.x - p0.x), e1y = (s64)(p1.y - p0.y), e1z = (s64)(p1.z - p0.z);
                s64 e2x = (s64)(p2.x - p0.x), e2y = (s64)(p2.y - p0.y), e2z = (s64)(p2.z - p0.z);
                s64 nx = (e1y * e2z - e1z * e2y) >> 16;
                s64 ny = (e1z * e2x - e1x * e2z) >> 16;
                s64 nz = (e1x * e2y - e1y * e2x) >> 16;
                s64 vx = (s64)(cam->x - p0.x);
                s64 vy = (s64)(cam->y - p0.y);
                s64 vz = (s64)(cam->z - p0.z);
                if (nx * vx + ny * vy + nz * vz <= 0)
                    continue;
            }

            a.x = p0.x; a.y = p0.y; a.z = p0.z;
            b.x = p1.x; b.y = p1.y; b.z = p1.z;
            c.x = p2.x; c.y = p2.y; c.z = p2.z;

            /* 12.4 texeles -> 16.16 texeles. */
            a.u = (fx)((s32)tri->u[0] << 12);
            a.v = (fx)((s32)tri->v_tex[0] << 12);
            b.u = (fx)((s32)tri->u[1] << 12);
            b.v = (fx)((s32)tri->v_tex[1] << 12);
            c.u = (fx)((s32)tri->u[2] << 12);
            c.v = (fx)((s32)tri->v_tex[2] << 12);

            a.shade = model_shade(vb[i0].light, shade);
            b.shade = model_shade(vb[i1].light, shade);
            c.shade = model_shade(vb[i2].light, shade);
            a.fog = fog;
            b.fog = fog;
            c.fog = fog;

            mw_render_tri(&a, &b, &c, tri_tex);
            ++emitted;
        }
    }

    return emitted;
}

/*
 * Esfera envolvente local (centro y radio) del frame. El centro puede estar
 * desplazado del pivote (el conversor centra el AABB, pero otros assets no),
 * por eso el culling desde pose.pos usa radio + |centro|.
 */
static void model_sphere(const mw_model_asset *m, int frame,
                         fx *radius, fx *center_len)
{
    mw_vec3 mn, mx, c, ext;

    if (g_sphere_model == m && g_sphere_frame == frame) {
        *radius = g_sphere_radius;
        *center_len = g_sphere_clen;
        return;
    }

    mw_model_bounds(m, frame, FX_ONE, &mn, &mx);
    c = mw_vec3_scale(mw_vec3_add(mn, mx), FX_ONE / 2);
    ext = mw_vec3_sub(mx, c);
    *radius = mw_vec3_length(ext);
    *center_len = mw_vec3_length(c);
    g_sphere_model = m;
    g_sphere_frame = frame;
    g_sphere_radius = *radius;
    g_sphere_clen = *center_len;
}

static int model_draw_pose(const mw_model_asset *m, int frame,
                           const mw_model_pose *pose, u8 shade, u8 fog,
                           int texture)
{
    model_rot rot;

    model_rot_build(&rot, fx_angle_norm(pose->yaw),
                    fx_angle_norm(pose->pitch), fx_angle_norm(pose->roll));
    return model_draw_rot(m, frame, pose, &rot, shade, fog, texture);
}

int mw_model_draw(const mw_model_asset *m, int frame, const mw_model_pose *pose,
                  u8 shade, u8 fog, int texture)
{
    fx radius, center_len, scale;

    if (!m || !m->hdr || !pose)
        return 0;

    /* Culling de instancia completa (solo software; GL usa su backend). */
    if (!g_instance_backend) {
        scale = (pose->scale > 0) ? pose->scale : FX_ONE;
        model_sphere(m, frame, &radius, &center_len);
        if (!mw_render_sphere_visible(pose->pos.x, pose->pos.y, pose->pos.z,
                                      fx_mul(radius + center_len, scale), 0))
            return 0;
    }
    return model_draw_pose(m, frame, pose, shade, fog, texture);
}

int mw_model_draw_basis(const mw_model_asset *m, int frame, mw_vec3 pos,
                        mw_vec3 up, mw_vec3 fwd, fx scale,
                        u8 shade, u8 fog, int texture)
{
    mw_model_pose pose;
    model_rot rot;
    mw_vec3 u, f, r;

    if (!m || !m->hdr)
        return 0;

    if (mw_vec3_length(up) < FX(0.001))
        return 0;
    u = mw_vec3_normalize(up);
    f = mw_vec3_sub(fwd, mw_vec3_scale(u, mw_vec3_dot(fwd, u)));
    if (mw_vec3_length(f) < FX(0.001)) {
        f = mw_vec3_cross(u, mw_vec3_make(0, 0, FX_ONE));
        if (mw_vec3_length(f) < FX(0.001))
            f = mw_vec3_cross(u, mw_vec3_make(FX_ONE, 0, 0));
    }
    f = mw_vec3_normalize(f);
    r = mw_vec3_normalize(mw_vec3_cross(u, f));

    pose.pos = pos;
    pose.yaw = 0;
    pose.pitch = 0;
    pose.roll = 0;
    pose.scale = scale;

    /* Columnas: X local -> right, Y local -> up, Z local -> fwd. */
    rot.m[0] = r.x; rot.m[1] = u.x; rot.m[2] = f.x;
    rot.m[3] = r.y; rot.m[4] = u.y; rot.m[5] = f.y;
    rot.m[6] = r.z; rot.m[7] = u.z; rot.m[8] = f.z;

    return model_draw_rot(m, frame, &pose, &rot, shade, fog, texture);
}

/* ------------------------------------------------------------------------- */
/* Instancing                                                                */
/* ------------------------------------------------------------------------- */
void mw_model_set_instance_backend(mw_model_instances_fn fn)
{
    g_instance_backend = fn;
}

int mw_model_instancing_enabled(void)
{
    return g_instance_backend != MW_NULL;
}

int mw_model_draw_instances(const mw_model_asset *m, int frame,
                            const mw_model_instance *inst, int count,
                            u8 shade, int texture)
{
    fx radius, center_len, bound;
    int i;

    if (!m || !inst || count <= 0 || !m->hdr)
        return 0;

    if (g_instance_backend)
        return g_instance_backend(m, frame, inst, count, shade, texture);

    model_sphere(m, frame, &radius, &center_len);
    bound = radius + center_len;

    for (i = 0; i < count; ++i) {
        mw_model_pose pose;
        fx scale = (inst[i].scale > 0) ? inst[i].scale : FX_ONE;

        /* Las instancias fuera del frustum no transforman ni un vertice. */
        if (!mw_render_sphere_visible(inst[i].pos.x, inst[i].pos.y,
                                      inst[i].pos.z, fx_mul(bound, scale), 0))
            continue;
        pose.pos = inst[i].pos;
        pose.yaw = inst[i].yaw;
        pose.pitch = inst[i].pitch;
        pose.roll = inst[i].roll;
        pose.scale = inst[i].scale;
        model_draw_pose(m, frame, &pose, shade, 0, texture);
    }
    return count;
}
