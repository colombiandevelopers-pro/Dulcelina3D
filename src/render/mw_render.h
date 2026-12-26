/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_render.h - HAL de renderizado + rasterizador por software.
 *
 * El nucleo del motor solo habla con esta interfaz: triangulos texturizados
 * con sombreado Gouraud (por vertice) y niebla por dithering, billboards y
 * regiones de recorte convexas (necesarias para el renderizado por portales).
 *
 * Backends:
 *   - SW (este archivo): framebuffer indexado de 8 bits 320x200.
 *     Corre identico en MS-DOS (VGA Mode 13h) y en Windows (blit escalado).
 *   - HW: OpenGL 1.1 en escritorio mediante mw_render_set_backend().
 *   - Futuro: PS1 (OT), Dreamcast (PowerVR/GLdc), N64, etc.
 */
#ifndef MW_RENDER_H
#define MW_RENDER_H

#include "mw_types.h"
#include "mw_fixed.h"
#include "mw_math.h"
#include "mw_config.h"
#include "mw_texture.h"

typedef struct {
    fx x, y, z;       /* mundo, 16.16                          */
    fx u, v;          /* coordenadas de textura en pixeles     */
    u8 shade;         /* 0..15 (Gouraud por vertice)           */
    u8 fog;           /* 0..15 (0 = sin niebla)                */
} mw_vertex;

typedef struct {
    fx x, y, z;
    s32 yaw;          /* angulo 0..4095 (0 = mirar a +Z)        */
    s32 pitch;        /* -2048..2048, positivo = mirar arriba   */
    fx focal;
    /* Base explicita (planetas esfericos, naves, camaras libres). */
    mw_vec3 right, up, fwd;
    u8 custom;        /* 1 = usar right/up/fwd en vez de yaw/pitch */
    u8 space;         /* 1 = cielo estrellado + sol                */
} mw_camera;

typedef struct {
    int n;
    fx x[MW_REGION_MAX];
    fx y[MW_REGION_MAX];
    int minx, miny, maxx, maxy;   /* bbox en pixeles, inclusive */
    u8 fullscreen;
} mw_region;

typedef struct {
    u32 triangles;
    u32 portals;
    u32 draw_calls;
} mw_render_stats;

/* Indice del framebuffer reservado para "transparente" en el overlay HUD
 * cuando se usa un backend de hardware. Las texturas/HUD nunca lo usan. */
#define MW_HUD_TRANSPARENT 255

/* Capacidades del backend activo (adaptacion automatica de la plataforma). */
enum {
    MW_CAP_HARDWARE      = 1u << 0,
    MW_CAP_SHADERS       = 1u << 1,
    MW_CAP_INSTANCING    = 1u << 2,
    MW_CAP_WATER_SHADER  = 1u << 3,
    MW_CAP_UNDERWATER    = 1u << 4
};

u32  mw_render_caps(void);
void mw_render_set_caps(u32 caps);
const char *mw_render_backend_name(void);
void mw_render_set_backend_name(const char *name);

/*
 * Backend de hardware opcional (OpenGL en escritorio). El nucleo sigue
 * haciendo el mundo, el recorte logico y las estadisticas; el backend solo
 * recibe primitivas ya listas. Si no se registra ninguno, se usa el
 * rasterizador por software.
 */
typedef struct mw_render_backend {
    void (*begin)(const mw_camera *cam);
    void (*set_region)(const mw_region *r);
    void (*tri)(const mw_vertex *a, const mw_vertex *b, const mw_vertex *c,
                int texture, const mw_region *region);
    void (*billboard)(fx x, fx y, fx z, fx w, fx h,
                      int texture, u8 shade, u8 fog, const mw_region *region);
    void (*end)(void);
} mw_render_backend;

void mw_render_set_backend(const mw_render_backend *backend);
int  mw_render_hardware(void);

/* Nivel de luz global 0..15 (ciclo dia/noche). 15 = sin cambio. */
void mw_render_set_light(int level);
int  mw_render_light(void);

/* Color de niebla (indice de paleta). 0 = automatico (cielo/espacio).
 * Lo usan por igual el rasterizador software y el backend OpenGL. */
void mw_render_set_fog_color(u8 index);
u8   mw_render_fog_color(void);

/* Contexto de escena para desacoplar backends de hardware de mw_app. */
void mw_render_set_env(int scene, int underwater, u32 tick);
int  mw_render_env_scene(void);
int  mw_render_env_underwater(void);
u32  mw_render_env_tick(void);

/* Luces puntuales por vertice (se limpian en cada mw_render_begin). */
#define MW_MAX_LIGHTS 4
void mw_render_add_light(fx x, fx y, fx z, fx radius, int intensity);
void mw_render_clear_lights(void);
int  mw_render_light_count(void);

#ifndef MW_USE_ZBUF
#  if defined(MW_PS1_USE_GPU) && MW_PS1_USE_GPU
#    define MW_USE_ZBUF 0
#  else
#    define MW_USE_ZBUF 1
#  endif
#endif

extern u8  mw_fb[MW_FB_PIXELS];       /* framebuffer indexado 8bpp */
#if MW_USE_ZBUF
extern u16 mw_zbuf[MW_FB_PIXELS];     /* 1/z (0 = vacio)           */
#endif
extern mw_render_stats mw_stats;
extern mw_vec3 mw_sun_dir;            /* direccion del sol (16.16) */

void mw_render_init(void);

/* Fija una base de camara explicita (planeta/nave). */
void mw_camera_set_basis(mw_camera *cam, mw_vec3 pos, mw_vec3 fwd, mw_vec3 up);

/* Prepara el frame: fija camara, limpia framebuffer/z-buffer y pinta cielo. */
void mw_render_begin(const mw_camera *cam);

/* Transparentes diferidos (solo rasterizador software). Con defer activo,
 * los triangulos de texturas transparentes (agua) se guardan y se dibujan en
 * mw_render_end(), despues de la geometria opaca, como hace OpenGL. Sin
 * mw_render_end() el frame siguiente los descarta. Desactivado por defecto:
 * mw_app lo activa; las llamadas directas (tests, editor) no cambian. */
void mw_render_set_defer(int on);
void mw_render_end(void);
/* Triangulos que no cupieron en la cola (se dibujaron en el acto). */
u32  mw_render_defer_overflow(void);

/* Region de recorte actual (por defecto, pantalla completa). */
void mw_render_set_region(const mw_region *r);
const mw_region *mw_render_get_region(void);

/* Camara activa del frame actual (fijada en mw_render_begin). */
const mw_camera *mw_render_camera(void);

/* Transforma un punto de mundo a espacio de camara. */
mw_vec3 mw_camera_view(const mw_camera *cam, fx x, fx y, fx z);

/*
 * Culling conservador de una esfera de mundo contra el frustum de la camara
 * actual. Devuelve 0 solo si la esfera queda completamente fuera (detras del
 * near, fuera de los planos laterales o mas lejos que max_dist; max_dist <= 0
 * desactiva el limite de distancia). Pensado para saltar instancias de modelo
 * antes de transformar sus vertices; nunca descarta geometria visible.
 */
int mw_render_sphere_visible(fx x, fx y, fx z, fx radius, fx max_dist);

/* Dibuja un triangulo de mundo (se recorta a la region actual). */
void mw_render_tri(const mw_vertex *a, const mw_vertex *b,
                   const mw_vertex *c, int texture);
void mw_render_quad(const mw_vertex *a, const mw_vertex *b,
                    const mw_vertex *c, const mw_vertex *d, int texture);

/* Billboard vertical (arbol, particula). y = base inferior. */
void mw_render_billboard(fx x, fx y, fx z, fx w, fx h,
                         int texture, u8 shade, u8 fog);

/* ------------------------------------------------------------------------- */
/* Regiones convexas en pantalla (para portales)                             */
/* ------------------------------------------------------------------------- */
void mw_region_screen(mw_region *r);
int  mw_region_intersect(mw_region *out, const mw_region *a,
                         const mw_region *b);
void mw_region_bbox(mw_region *r);

/*
 * Proyecta un poligono de mundo (portal) al espacio de pantalla y lo
 * intersecta con la region base. Devuelve 0 si no aporta area visible.
 * No usa floats.
 */
int mw_render_project_region(const mw_camera *cam, const mw_vertex *pts,
                             int n, const mw_region *base, mw_region *out);

/* ------------------------------------------------------------------------- */
/* Texto y utilidades de framebuffer                                         */
/* ------------------------------------------------------------------------- */
void mw_fb_clear(u8 color);
void mw_fb_pixel(int x, int y, u8 color);
void mw_fb_rect(int x, int y, int w, int h, u8 color);

#endif /* MW_RENDER_H */
