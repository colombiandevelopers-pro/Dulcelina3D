/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_model.h - Cargador y dibujo de modelos MDL3 (binario crudo).
 *
 * DISEÑO (docs/modelos 3d soportados.txt):
 *   - El runtime NO lee .obj/.gltf/.md2/.md3/.iqm. Solo lee "modelo.bin".
 *   - El binario se carga con una sola lectura dentro de mw_arena y se
 *     interpreta con casts (cero copias, cero malloc en runtime).
 *   - Vertices int16, UV por triangulo en 1/16 de texel (12.4), keyframes
 *     por vertices e iluminacion horneada (0..15).
 *   - Todo esta alineado a 4 bytes para PS1/SH-2.
 *
 * El formato se genera offline con tools/mw_conv.py a partir de glTF 2.0,
 * Wavefront OBJ, Quake 2 MD2, Quake 3 MD3 o IQM.
 */
#ifndef MW_MODEL_H
#define MW_MODEL_H

#include "mw_types.h"
#include "mw_fixed.h"
#include "mw_math.h"
#include "mw_arena.h"

/*
 * "MDL3" en little-endian (bytes 4D 44 4C 33).
 *
 * El documento original definia 0x4D444C33, que en disco produce "3LDM".
 * El conversor escribe el valor correcto; mw_model_bind() tambien acepta el
 * valor antiguo para no romper herramientas que copiaron ese define.
 */
#define MW_MODEL_MAGIC          0x334C444Du  /* "MDL3" */
#define MW_MODEL_MAGIC_SWAPPED  0x4D444C33u  /* documento original */
#define MW_MODEL_VERSION        1u

#define MW_MODEL_HEADER_SIZE    56u
#define MW_MODEL_TRI_SIZE       20u
#define MW_MODEL_FRAME_SIZE     16u
#define MW_MODEL_VERT_SIZE      8u

/* Banderas de capacidades del modelo. */
enum {
    MW_MDL_FLAG_NONE      = 0,
    MW_MDL_FLAG_KEYFRAMES = 1 << 0, /* animacion por vertices (estilo MD2) */
    MW_MDL_FLAG_BONES     = 1 << 1, /* huesos declarados (bone_id por vertice) */
    MW_MDL_FLAG_COLORKEY  = 1 << 2  /* indice 0 de textura transparente */
};

/* flags por triangulo */
enum {
    MW_MDL_TRI_TWO_SIDED = 1 << 0,
    MW_MDL_TRI_NO_FOG    = 1 << 1,
    MW_MDL_TRI_TEX       = 1 << 2  /* pad = indice de textura explicito */
};

/*
 * Cabecera principal. 56 bytes, alineada a 4.
 *
 * NOTA: el documento original indicaba 48 bytes, pero sus propios campos
 * suman 56. Esta implementacion usa el tamano real (ver docs/FORMATOS_3D.md).
 */
typedef struct {
    u32 magic;               /* MW_MODEL_MAGIC */
    u16 version;             /* MW_MODEL_VERSION */
    u16 flags;               /* MW_MDL_FLAG_* */

    u16 num_verts;           /* vertices por frame */
    u16 num_tris;            /* triangulos totales */
    u16 num_frames;          /* >= 1 (1 = modelo estatico) */
    u16 num_bones;           /* 0 si no usa esqueleto */

    u8  tex_id;              /* textura o indice de CLUT */
    u8  pad0[3];             /* relleno explicito */

    /*
     * Paso de cuantizacion en 16.16 (X,Y,Z): pos_fx = q * scale.
     * Ejemplo: q=30556, scale=4 -> 122224 (1.865 unidades de mundo).
     * El conversor elige el paso minimo que mantiene |q| <= 32767.
     */
    s32 scale[3];
    /*
     * Pivote/centro del modelo en 16.16. Los vertices cuantizados son
     * relativos a este pivote; mw_model_draw() no lo suma (el origen local
     * de la instancia es pose.pos). Queda como metadato para herramientas.
     */
    s32 origin[3];

    u32 off_tris;            /* -> mw_mdl_tri[num_tris] */
    u32 off_frames;          /* -> mw_mdl_frame[num_frames] */
    u32 off_verts;           /* -> mw_mdl_vert[num_frames*num_verts] */
} mw_mdl_header;

/*
 * Triangulo. 20 bytes, alineado a 4.
 * Las UV viven por esquina para permitir costuras sin duplicar vertices.
 * Formato 12.4: valor 16 = 1 texel.
 */
typedef struct {
    u16 v[3];                /* indices 0..num_verts-1 */
    u8  flags;               /* 1 = doble cara, 2 = sin niebla, 4 = tex por tri */
    u8  pad;                 /* si flags & 4: indice de textura del triangulo */
    s16 u[3];                /* U en 1/16 texel */
    s16 v_tex[3];            /* V en 1/16 texel */
} mw_mdl_tri;

/* Keyframe: AABB del frame para culling rapido. 16 bytes. */
typedef struct {
    s16 bmin[3];
    s16 bmax[3];
    u32 first_vert;
} mw_mdl_frame;

/* Vertice cuantizado. 8 bytes. */
typedef struct {
    s16 x, y, z;
    u8  light;               /* iluminacion horneada 0..15 */
    u8  bone_id;             /* hueso rigido (armas/partes) */
} mw_mdl_vert;

/* Comprobaciones de layout en tiempo de compilacion (C99). */
typedef char mw_mdl_header_size_check[
    (sizeof(mw_mdl_header) == MW_MODEL_HEADER_SIZE) ? 1 : -1];
typedef char mw_mdl_tri_size_check[
    (sizeof(mw_mdl_tri) == MW_MODEL_TRI_SIZE) ? 1 : -1];
typedef char mw_mdl_frame_size_check[
    (sizeof(mw_mdl_frame) == MW_MODEL_FRAME_SIZE) ? 1 : -1];
typedef char mw_mdl_vert_size_check[
    (sizeof(mw_mdl_vert) == MW_MODEL_VERT_SIZE) ? 1 : -1];

/* Vista en memoria sobre el bloque cargado en mw_arena. */
typedef struct {
    const mw_mdl_header *hdr;
    const mw_mdl_tri    *tris;
    const mw_mdl_frame  *frames;
    const mw_mdl_vert   *verts;
    u32 size;
} mw_model_asset;

/* Instancia: posicion, orientacion y escala global (16.16). */
typedef struct {
    mw_vec3 pos;
    s32 yaw;                 /* 0..4095 (0 = +Z) */
    s32 pitch;               /* -2048..2048 */
    s32 roll;                /* 0..4095 */
    fx  scale;               /* 1.0 = FX_ONE; 0 se interpreta como 1.0 */
} mw_model_pose;

/*
 * Convierte un bloque MDL3 en sitio entre little-endian y big-endian.
 * Util en hosts big-endian (ej. N64) si se carga un asset little-endian.
 * file_buf debe estar alineado a 4 bytes. Devuelve 1 si el bloque era valido.
 */
int mw_model_swap_endian(void *file_buf, u32 file_size);

/*
 * Valida y enlaza el bloque binario. No copia memoria.
 * file_buf debe estar alineado a 4 bytes (mw_arena_alloc(...,4) lo garantiza).
 */
int mw_model_bind(mw_model_asset *out, const void *file_buf, u32 file_size);

/*
 * Lee un .mdl dentro de la arena (una sola lectura) y lo enlaza.
 * Devuelve 1 si todo fue bien. El buffer queda vivo en la arena.
 */
int mw_model_load_file(mw_model_asset *out, mw_arena *arena, const char *path);

int mw_model_frame_count(const mw_model_asset *m);

/*
 * AABB del frame con escala aplicada, relativo al pivote (sin rotar).
 * Sirve para apoyar el modelo en el suelo o para culling.
 */
void mw_model_bounds(const mw_model_asset *m, int frame, fx extra_scale,
                     mw_vec3 *out_min, mw_vec3 *out_max);

/*
 * Dibuja un frame con mw_render_tri. texture < 0 usa hdr->tex_id.
 * shade combina con la iluminacion horneada de cada vertice.
 * Devuelve el numero de triangulos emitidos.
 */
int mw_model_draw(const mw_model_asset *m, int frame, const mw_model_pose *pose,
                  u8 shade, u8 fog, int texture);

/*
 * Dibuja un frame orientado por una base explicita: up = eje +Y local,
 * fwd = eje +Z local (se ortonormaliza y se conserva la mano derecha).
 * Necesario sobre superficies esfericas (planetas) o paredes, donde la
 * "vertical" no es el eje Y del mundo.
 */
int mw_model_draw_basis(const mw_model_asset *m, int frame, mw_vec3 pos,
                        mw_vec3 up, mw_vec3 fwd, fx scale,
                        u8 shade, u8 fog, int texture);

/* ------------------------------------------------------------------------- */
/* Instancing (mallas y animaciones)                                         */
/* ------------------------------------------------------------------------- */
typedef struct {
    mw_vec3 pos;
    s32 yaw;
    s32 pitch;
    s32 roll;
    fx  scale;
} mw_model_instance;

/*
 * Backend opcional de hardware. Si no hay backend, se dibuja cada instancia
 * con mw_model_draw (mismo resultado, sin aceleracion).
 */
typedef int (*mw_model_instances_fn)(const mw_model_asset *m, int frame,
                                     const mw_model_instance *inst, int count,
                                     u8 shade, int texture);

void mw_model_set_instance_backend(mw_model_instances_fn fn);
int  mw_model_instancing_enabled(void);

/* Backface culling opcional para modelos con winding normalizado
 * (`mw_conv.py --fix-winding`). Por defecto 0 (desactivado). Los triangulos
 * marcados con MW_MDL_TRI_TWO_SIDED nunca se descartan. */
void mw_model_set_backface_cull(int enabled);
int  mw_model_backface_cull_enabled(void);

int mw_model_draw_instances(const mw_model_asset *m, int frame,
                            const mw_model_instance *inst, int count,
                            u8 shade, int texture);

#endif /* MW_MODEL_H */
