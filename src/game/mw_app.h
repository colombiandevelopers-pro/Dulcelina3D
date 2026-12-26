/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_app.h - Aplicacion de demostracion del motor3D.
 *
 * Contiene dos escenas ejecutables con el MISMO nucleo y HAL:
 *   0: isla procedural (celdas con rampas, mar, billboards, fisicas)
 *   1: interiores por sectores + portales (recorte recursivo)
 *
 * La capa de plataforma (Windows / MS-DOS / headless) solo aporta:
 * ventana o VGA, teclado, tiempo y presentacion del framebuffer.
 */
#ifndef MW_APP_H
#define MW_APP_H

#include "mw_input.h"
#include "mw_render.h"
#include "mw_rpg.h"
#include "mw_quest.h"
#include "mw_portal.h"
#include "mw_archi.h"

int  mw_app_init(void);
void mw_app_frame(const mw_input *in, fx dt, u32 tick);
void mw_app_render(void);

void mw_app_set_scene(int scene);
int  mw_app_scene(void);
int  mw_app_wants_quit(void);

/* Teletransporte de camara (util para capturas y herramientas). */
void mw_app_teleport(fx x, fx y, fx z, s32 yaw, s32 pitch);
void mw_app_set_freecam(int on);

const mw_camera *mw_app_camera(void);
const char *mw_app_scene_name(void);

/* 1 si la camara esta bajo el nivel del agua (para niebla/tinte). */
int mw_app_underwater(void);

/* Carga un MDL3 concreto en la arena de la escena de modelos. */
int mw_app_load_model(const char *path);

/* Estado del mini planeta / sistema (escena 2). */
fx  mw_app_planet_circumference(void);
fx  mw_app_planet_traveled(void);
u32 mw_app_planet_laps(void);
fx  mw_app_planet_home_distance(void);

/* Sistema de planetas / origen flotante. */
void mw_app_cycle_planet(void);
int  mw_app_system_active(void);
int  mw_app_system_rebases(void);
mw_vec3 mw_app_system_active_center(void);

/* Vuelo libre y aterrizaje (escena 2). */
void mw_app_enter_flight(void);
int  mw_app_start_landing(void);
int  mw_app_is_flying(void);
int  mw_app_is_landing(void);

/* Escena 5: automatapa y baliza (util para capturas y pruebas). */
void mw_app_stream_map(int on);
void mw_app_stream_mark_here(void);

/* Escena 5: posicion global del jugador (s64, 16.16) y estado. */
s64 mw_app_stream_global_x(void);
s64 mw_app_stream_global_z(void);
int mw_app_stream_collected(void);
int mw_app_stream_marks(void);

/* Escena 5: estado RPG y paneles (capturas/pruebas). */
const mw_rpg *mw_app_rpg(void);
void mw_app_rpg_inventory(int on);
void mw_app_rpg_dialog(int npc_type);
int mw_app_stream_nearest_enemy(fx *x, fx *z);
fx mw_app_stream_height_at(fx x, fx z);

/* Poblado e interiores (capturas/pruebas). */
int mw_app_town_center(fx *x, fx *z);
int mw_app_town_enter(int index);
int mw_app_town_door_info(int index, fx *x, fx *z, s32 *yaw);
int mw_app_is_inside(void);

/* Mazmorra (capturas/pruebas). */
int mw_app_dungeon_enter(void);
int mw_app_is_in_dungeon(void);
int mw_app_dungeon_floor(void);
int mw_app_dungeon_set_floor(int floor);

/* Mision y diario (capturas/pruebas). */
mw_quest *mw_app_quest(void);
void mw_app_quest_log(int on);

/* Escena 6: planeta cubo-esfera de 6 islas (capturas y pruebas). */
mw_archi *mw_app_archi(void);
void mw_app_archi_place(int face, fx u, fx v, s32 yaw, s32 pitch);

/* Menu de pausa (capturas/pruebas). */
void mw_app_pause(int on);

/* Fuerza el nivel de luz global 0..15 (-1 vuelve al ciclo dia/noche). */
void mw_app_set_light_override(int level);

/* Intensidad de la antorcha del jugador (0..15; 0 la apaga). */
void mw_app_set_torch(int level);

/* Clima: 0 despejado, 1 lluvia, 2 nieve. */
void mw_app_set_weather(int kind);

/* Semilla de proyecto (antes de entrar por primera vez en la escena). */
void mw_app_set_seed(u32 seed);

/* Orientacion inicial de camara (yaw 0..4095, pitch -2048..2048). */
void mw_app_set_view(s32 yaw, s32 pitch);

/* Vecinos del poblado (capturas/pruebas). */
int mw_app_town_npc_count(void);
int mw_app_town_npc_pos(int index, fx *x, fx *z);
int mw_app_town_focus(int index);

/* 0 = puerta, 1 = llave, 2 = trampa, 3 = jefe, 4 = escalera. */
int mw_app_dungeon_focus(int what);

/*
 * Mapa personalizado en la escena 1 (editor). El mundo de portales se copia;
 * 'render' dibuja el mapa completo (sectores y objetos) cada frame y 'user'
 * debe seguir vivo mientras dure la aplicacion. (x,y,z,yaw) = inicio.
 */
typedef void (*mw_app_map_render_fn)(const mw_camera *cam, const void *user);
void mw_app_set_custom_map(const mw_portal_world *pw,
                           mw_app_map_render_fn render, const void *user,
                           fx x, fx y, fx z, s32 yaw);
#endif /* MW_APP_H */
