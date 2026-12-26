/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_archi.h - Planeta cubo-esfera de 6 islas conectadas (especificacion v2.1).
 *
 * Arquitectura hibrida pensada para consolas de 32/64 bits y para el
 * rasterizador por software de MOTOR3D:
 *
 *   - Plano logico 2D por cara (face, u, v, h): 6 caras x 64x64 celdas.
 *     Cada celda ocupa 2 bytes (altura u8 + bioma/flags u8): 48 KB en RAM
 *     permanente con todo el planeta generado (sin lectura de CD ni
 *     regeneracion de topologia al caminar).
 *   - Topologia por LUT estatica de 24 entradas (6 caras x 4 bordes): al
 *     cruzar una arista se transforman (u,v) y la cara al instante, sin
 *     trigonometria ni matrices. El jugador puede dar la vuelta al planeta.
 *   - Proyeccion equiangular (LUT 1D de 65 entradas fix16 = 260 B) para que
 *     las celdas tengan area casi uniforme (~1.1x) en toda la esfera.
 *   - Ruido 3D trilineal sobre tabla envolvente de 16x16x16 bytes (4 KB) con
 *     mascaras &15: continente + Ridge Noise + microdetalle, continuo en las
 *     12 aristas y 8 esquinas. Rios por descenso voraz global (LUT de 24).
 *   - Plano visual 3D: pool estatico de 16 chunks (16x16 celdas) con vertices
 *     s16 relativos al centro del chunk, luz solar + hemisferio + AO horneados
 *     y textura por bioma/pendiente. Se construye como maximo 1 chunk por
 *     frame (rafaga solo tras teletransporte) y se descarta por horizonte
 *     (dot normal/camara) + frustum + niebla.
 *   - LOD 0 (17x17) cerca y LOD 1 (9x9) al horizonte: los vertices impares
 *     del borde LOD 0 se interpolan con sus vecinos pares para sellar
 *     T-junctions. El agua es una malla independiente de menor resolucion.
 *   - Camara 3D continua: (forward, right, up) vive en el espacio planetario
 *     y se alinea con la normal radial; nunca hay saltos de 90 grados.
 *   - Fauna: pool estatico de 12 animales (pez / ave / critter) que se recicla
 *     delante del jugador segun el bioma de la celda destino.
 *
 * Cero malloc: todo el estado vive en mw_archi (BSS estatico de la app).
 */
#ifndef MW_ARCHI_H
#define MW_ARCHI_H

#include "mw_platform.h"
#include "mw_fixed.h"
#include "mw_math.h"
#include "mw_render.h"
#include "mw_input.h"

#ifdef __cplusplus
extern "C" {
#endif

#define MW_ARCHI_FACES            6
#define MW_ARCHI_N                64              /* celdas por lado de cara   */
#define MW_ARCHI_CHUNK            16              /* celdas por lado de chunk  */
#define MW_ARCHI_CH               (MW_ARCHI_N / MW_ARCHI_CHUNK)   /* 4       */
#define MW_ARCHI_CHUNKS_PER_FACE  (MW_ARCHI_CH * MW_ARCHI_CH)     /* 16      */
#define MW_ARCHI_TOTAL_CHUNKS     (MW_ARCHI_FACES * MW_ARCHI_CHUNKS_PER_FACE)
#define MW_ARCHI_SLOTS            16              /* pool estatico de chunks   */
#define MW_ARCHI_FAUNA            12              /* pool de fauna activa      */

#define MW_ARCHI_H_SEA            64              /* altura de la superficie del mar */
#define MW_ARCHI_RADIUS           FX(48)          /* radio al nivel del mar    */
#define MW_ARCHI_EYE              ((fx)MW_EYE_HEIGHT)
#define MW_ARCHI_ORBIT_ALT        FX(24)          /* altitud para vista orbital */
#define MW_ARCHI_VIEW_CELLS       23              /* tope de vision en celdas  */

#define MW_ARCHI_CV               (MW_ARCHI_CHUNK + 1)
#define MW_ARCHI_CHUNK_VERTS      (MW_ARCHI_CV * MW_ARCHI_CV)
#define MW_ARCHI_EDGE_ODD         (MW_ARCHI_CHUNK / 2)

/* Biomas (4 bits en el mapa logico). */
enum {
    MW_ARCHI_B_SEABED = 0,
    MW_ARCHI_B_BEACH,
    MW_ARCHI_B_DESERT,
    MW_ARCHI_B_SAVANNA,
    MW_ARCHI_B_GRASSLAND,
    MW_ARCHI_B_FOREST,
    MW_ARCHI_B_JUNGLE,
    MW_ARCHI_B_HIGHLAND,
    MW_ARCHI_B_ROCK,
    MW_ARCHI_B_TUNDRA,
    MW_ARCHI_B_SNOW,
    MW_ARCHI_B_RIVERBED,
    MW_ARCHI_B_COUNT
};

/* Bits de atributo por celda. */
#define MW_ARCHI_BIOME(a)   ((u8)((a) & 15))
#define MW_ARCHI_RIVER_BIT  0x10
#define MW_ARCHI_PROP(a)    ((u8)(((a) >> 5) & 7))

enum {
    MW_ARCHI_PROP_NONE = 0,
    MW_ARCHI_PROP_TREE,
    MW_ARCHI_PROP_ROCK,
    MW_ARCHI_PROP_PALM,
    MW_ARCHI_PROP_PINE
};

/* Vertice de chunk (10 bytes): posicion s16 local al centro del chunk en
 * unidades de 1/128 u, UV de rejilla (0..64) y luz horneada 0..15. */
typedef struct {
    s16 x, y, z;
    u8  u, v;
    u8  shade;
    u8  pad;
} mw_archi_vert;

/* Chunk activo del pool. */
typedef struct {
    mw_vec3 center;                    /* centro 3D (radio R)               */
    mw_vec3 dir;                       /* normal central unitaria           */
    fx bound_r;                        /* radio envolvente                  */
    u32 stamp;                         /* LRU                               */
    u8 face, cx, cz, valid;
    u8 has_water, lod, pad0, pad1;
    mw_archi_vert v[MW_ARCHI_CHUNK_VERTS];
    mw_archi_vert snap[4][MW_ARCHI_EDGE_ODD]; /* borde impar para LOD 0<->1 */
    u8 cell_tex[MW_ARCHI_CHUNK * MW_ARCHI_CHUNK]; /* 0 arena 1 hierba 2 roca 3 nieve */
} mw_archi_chunk;

/* Metadatos ligeros de cada chunk (96 en total), calculados en init. */
typedef struct {
    mw_vec3 center;                    /* centro 3D (radio R)               */
    mw_vec3 dir;                       /* normal central unitaria           */
    fx bound_r;                        /* radio envolvente real             */
} mw_archi_meta;

/* Animal del pool activo. */
typedef struct {
    u8 active, kind;                   /* 0 pez, 1 ave, 2 critter           */
    u8 face, pad;
    fx u, v;                           /* ancla en la rejilla de la cara    */
    fx phase, speed;
    fx radius_off;                     /* altura extra sobre suelo/agua (u) */
    u16 counter;
} mw_archi_animal;

/* Estado completo del planeta (sin punteros, copiable, cero malloc). */
typedef struct {
    u32 seed;
    fx radius;                         /* radio al nivel del mar            */
    fx cell_arc;                       /* unidades de mundo por celda       */

    /* Mapa logico permanente: 6 x 64 x 64 celdas x 2 bytes = 48 KB. */
    u8 hgt[MW_ARCHI_FACES * MW_ARCHI_N * MW_ARCHI_N];
    u8 att[MW_ARCHI_FACES * MW_ARCHI_N * MW_ARCHI_N];

    /* Offsets pseudoaleatorios (seed) para las octavas de ruido. */
    mw_vec3 off[8];

    /* Pool de chunks y chunk de trabajo (sin cache) para huecos. */
    mw_archi_meta meta[MW_ARCHI_TOTAL_CHUNKS];
    mw_archi_chunk chunks[MW_ARCHI_SLOTS];
    mw_archi_chunk scratch;
    s8 slot_of[MW_ARCHI_TOTAL_CHUNKS];
    u8 draw_state[MW_ARCHI_TOTAL_CHUNKS]; /* 0 nada, 1 LOD, 2 HD este frame */
    u8 needed_flag[MW_ARCHI_TOTAL_CHUNKS]; /* 1 = dentro de horizonte/cono  */
    u32 stamp_counter;
    fx hd_dist;
    fx inv_arc1, inv_arc2;

    /* Jugador (plano logico) + camara 3D (espacio planetario). */
    u8 face;
    fx u, v;
    fx alt;                            /* altura de los pies sobre el mar   */
    fx vy;
    u8 on_ground;
    u8 mode;                           /* 0 tierra, 1 mar, 2 rio            */
    u8 biome;
    fx traveled;
    mw_vec3 up;
    mw_vec3 yaw_fwd;                   /* direccion horizontal tangente     */
    s32 pitch;                         /* -700..700 (1024 = 90 grados)      */
    mw_vec3 eye, cam_fwd;
    mw_vec3 last_move;                 /* ultima direccion de avance 3D     */

    /* Fauna y ambiente. */
    mw_archi_animal fauna[MW_ARCHI_FAUNA];
    u32 fauna_counter;
    fx time;
    u8 fog_index;

    /* Estadisticas del ultimo frame / acumuladas (HUD, tests y perfil). */
    u32 frames;
    u32 loads;                         /* chunks construidos en el pool     */
    u32 evictions;
    u32 scratch_builds;                /* chunks fuera de presupuesto       */
    u32 crossings;                     /* cambios de cara del jugador       */
    u32 needed_max;
    u32 culled_horizon;
    u32 culled_frustum;
    u32 culled_fog;
    u32 river_cells;
    u32 last_needed;
    u32 last_missing;
    u32 last_lod0;
    u32 last_lod1;
    fx  view_limit;                    /* distancia de vision (mundo)       */
    fx  horizon_dist;
    int orbit;                         /* 1 = vista orbital (globo entero)  */
} mw_archi;

/* ------------------------------------------------------------------------- */
/* API principal                                                             */
/* ------------------------------------------------------------------------- */

/* Genera el planeta completo (mapa logico, rios, spawn). No usa malloc. */
void mw_archi_init(mw_archi *a, u32 seed);

/* Control en modo a pie: WASD, Shift, Espacio, flechas para mirar. Actualiza
 * la camara (custom=1) con la base 3D continua. */
void mw_archi_player_update(mw_archi *a, const mw_input *in, fx dt,
                            mw_camera *cam);

/* Actualiza fauna y estado de ambiente para la camara actual (modo a pie o
 * freecam). Llamar cada frame antes de mw_archi_render. */
void mw_archi_update(mw_archi *a, const mw_camera *cam, fx dt);

/* Construye como maximo 1 chunk del pool (o rafaga tras teletransporte) y
 * dibuja terreno, agua, vegetacion, fauna o globo orbital. Debe llamarse
 * entre mw_render_begin() y mw_render_end(). */
void mw_archi_render(mw_archi *a, const mw_camera *cam, u32 tick);

/* Color de niebla (indice de paleta; 0 = automatico) para mw_render_begin. */
u8 mw_archi_fog_color(const mw_archi *a, const mw_camera *cam);

/* Coloca al jugador en una cara/rejilla (tests y capturas). local_yaw:
 * 0 = +v (norte local), 1024 = +u (este local). */
void mw_archi_place(mw_archi *a, int face, fx u, fx v, s32 local_yaw,
                    s32 pitch);

/* ------------------------------------------------------------------------- */
/* Consultas (HUD, pruebas)                                                  */
/* ------------------------------------------------------------------------- */
int  mw_archi_face(const mw_archi *a);
const char *mw_archi_face_name(int face);
fx   mw_archi_altitude(const mw_archi *a);      /* pies sobre el nivel del mar */
const char *mw_archi_mode_name(const mw_archi *a);
u8   mw_archi_biome(const mw_archi *a);
const char *mw_archi_biome_name(u8 biome);
const char *mw_archi_prop_name(u8 prop);
u32  mw_archi_loads(const mw_archi *a);
u32  mw_archi_evictions(const mw_archi *a);
u32  mw_archi_scratch_builds(const mw_archi *a);
u32  mw_archi_crossings(const mw_archi *a);
u32  mw_archi_river_cells(const mw_archi *a);
int  mw_archi_slots_ready(const mw_archi *a);
int  mw_archi_in_orbit(const mw_archi *a, const mw_camera *cam);
fx   mw_archi_traveled(const mw_archi *a);
fx   mw_archi_view_limit(const mw_archi *a);
fx   mw_archi_ground_alt(const mw_archi *a, int face, fx u, fx v);
int  mw_archi_cell_info(const mw_archi *a, int face, int i, int j,
                        u8 *height, u8 *attr);

/* Pruebas de integridad (devuelven numero de fallos, 0 = OK). */
int  mw_archi_check_topology(void);
int  mw_archi_check_seams(const mw_archi *a);
u32  mw_archi_state_bytes(void);

#ifdef __cplusplus
}
#endif

#endif /* MW_ARCHI_H */
