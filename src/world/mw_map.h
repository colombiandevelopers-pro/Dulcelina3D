/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_map.h - Mapas editables (formato de texto MWMAP 1).
 *
 * Un mapa es un mundo de sectores + portales (mw_portal_world) mas una lista
 * de entidades (inicio, salida, cofres, enemigos, luces...). Lo usan el
 * editor (build/motor3d_editor.exe) y el motor (--map archivo.mwmap).
 *
 * El parser y el escritor trabajan con buffers de memoria y aritmetica de
 * punto fijo, asi que no dependen de stdio ni de coma flotante.
 *
 * Formato (una instruccion por linea, '#' comenta, unidades en metros):
 *
 *   MWMAP 1
 *   name Mi mapa
 *   ambient 15
 *   sector x0 y0 z0 x1 y1 z1 suelo techo pared-X pared+X pared-Z pared+Z
 *   portal sectorA paredA sectorB paredB u0 u1 v0 v1
 *   ent tipo x y z yaw arg
 *
 * Paredes: 0=-X 1=+X 2=-Z 3=+Z. 'u' es la coordenada de mundo a lo largo de
 * la pared (z en paredes X, x en paredes Z) y 'v' la altura. El yaw va de 0 a
 * 4095. Las texturas se escriben por nombre (floor, wall_a...) o numero.
 */
#ifndef MW_MAP_H
#define MW_MAP_H
#include "mw_portal.h"

#define MW_MAP_MAX_ENTS   128
#define MW_MAP_NAME_MAX   48
#define MW_MAP_TEXT_MAX   (96 * 1024)   /* tamano maximo de un archivo */

enum {
    MW_ENT_START = 0,
    MW_ENT_EXIT,
    MW_ENT_MERCHANT,
    MW_ENT_NPC,
    MW_ENT_CHEST,
    MW_ENT_ENEMY,
    MW_ENT_BOSS,
    MW_ENT_KEY,
    MW_ENT_DOOR,
    MW_ENT_TRAP,
    MW_ENT_STAIR,
    MW_ENT_LIGHT,
    MW_ENT_TYPES
};

typedef struct {
    u8  type;       /* MW_ENT_* */
    fx  x, y, z;    /* y = altura sobre el suelo del sector */
    s32 yaw;        /* 0..4095 */
    s32 arg;        /* luz: intensidad 0..15, puerta: eje 0/1, resto: libre */
} mw_map_ent;

typedef struct {
    char name[MW_MAP_NAME_MAX];
    int  ambient;                       /* luz global 0..15 */
    mw_portal_world pw;
    mw_map_ent ents[MW_MAP_MAX_ENTS];
    int ent_count;
} mw_map;

/* Texturas seleccionables para suelo/techo/paredes. */
int         mw_map_surface_count(void);
const char *mw_map_surface_name(int index);
int         mw_map_surface_tex(int index);       /* indice -> MW_TEX_* */
int         mw_map_surface_index(int tex);       /* MW_TEX_* -> indice (0 si no esta) */

const char *mw_map_ent_id(int type);             /* "chest" */
const char *mw_map_ent_label(int type);          /* "Cofre" */
int         mw_map_ent_find(const char *id);     /* -1 si no existe */

void mw_map_init(mw_map *m);                     /* mapa vacio */
void mw_map_new_room(mw_map *m);                 /* una sala 12x12 con inicio */

/*
 * Lee un mapa desde texto. Devuelve 1 si es valido; si no, 0 y deja en err
 * un mensaje con el numero de linea.
 */
int mw_map_parse(mw_map *m, const char *text, size_t len,
                 char *err, size_t errcap);
/* Escribe el mapa en buf. Devuelve los bytes escritos (0 si no cabe). */
size_t mw_map_write(const mw_map *m, char *buf, size_t cap);

/* Lectura/escritura de archivos (usa mw_file, valido en cualquier backend). */
int mw_map_load_file(mw_map *m, const char *path, char *err, size_t errcap);
int mw_map_save_file(const mw_map *m, const char *path);

/* Edicion de la estructura (mantienen coherentes sectores y portales). */
int  mw_map_add_sector(mw_map *m, fx x0, fx z0, fx x1, fx z1);   /* indice o -1 */
void mw_map_remove_sector(mw_map *m, int index);
int  mw_map_add_portal(mw_map *m, int a, int wall_a, int b, int wall_b,
                       fx u0, fx u1, fx v0, fx v1);               /* indice o -1 */
void mw_map_remove_portal(mw_map *m, int index);
int  mw_map_add_ent(mw_map *m, int type, fx x, fx z);             /* indice o -1 */
void mw_map_remove_ent(mw_map *m, int index);

/*
 * Busca el portal posible entre dos sectores en el punto (x,z). Si hay una
 * pared compartida rellena los parametros y devuelve 1.
 */
int mw_map_wall_between(const mw_map *m, fx x, fx z, fx tol,
                        int *a, int *wall_a, int *b, int *wall_b,
                        fx *u_min, fx *u_max);

/*
 * Repara tras mover/redimensionar sectores: recoloca las aperturas dentro de
 * la pared comun y elimina los portales que ya no tienen pared compartida.
 * Devuelve cuantos portales se eliminaron.
 */
int mw_map_fix_portals(mw_map *m);

/* Sector que contiene (x,z), o -1. */
int mw_map_sector_at(const mw_map *m, fx x, fx z);

/*
 * Valida el mapa. Devuelve el numero de problemas; msg recibe una lista
 * legible (una linea por problema, hasta caber).
 */
int mw_map_validate(const mw_map *m, char *msg, size_t cap);

/* Posicion y orientacion de inicio (usa la entidad 'start' o la 1a sala). */
void mw_map_start(const mw_map *m, fx *x, fx *y, fx *z, s32 *yaw);

/*
 * Dibuja el mapa (tras mw_render_begin): luces, sectores con portales y las
 * entidades como billboards. markers != 0 muestra tambien inicio y luces.
 */
void mw_map_render(const mw_map *m, const mw_camera *cam, int markers);

/* Mapas de los ejemplos del motor. */
void mw_map_import_portal_demo(mw_map *m);               /* escena 1 */
void mw_map_import_interior(mw_map *m, int kind);        /* 0 casa, 1 posada */
void mw_map_import_dungeon(mw_map *m, u32 seed, int floor);

#endif /* MW_MAP_H */
