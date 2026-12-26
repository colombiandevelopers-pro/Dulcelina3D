/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_app.c - Logica de la demo y HUD.
 */
#include "mw_app.h"
#include "mw_app_ui.h"
#include "mw_app_modals.h"
#include "mw_app_map.h"
#include "mw_config.h"
#include "mw_fixed.h"
#include "mw_palette.h"
#include "mw_texture.h"
#include "mw_font.h"
#include "mw_terrain.h"
#include "mw_portal.h"
#include "mw_entity.h"
#include "mw_physics.h"
#include "mw_noise.h"
#include "mw_planet.h"
#include "mw_planet_player.h"
#include "mw_system.h"
#include "mw_archi.h"
#include "mw_model.h"
#include "mw_arena.h"
#include "mw_living.h"
#include "mw_particles.h"
#include "mw_stream.h"
#include "mw_rpg.h"
#include "mw_town.h"
#include "mw_interior.h"
#include "mw_dungeon.h"
#include "mw_quest.h"
#include "mw_audio.h"
#include "mw_weather.h"
#include "mw_platform.h"

#include <string.h>
#include <stdio.h>

/* Escena 3: modelos MDL3 convertidos offline desde los formatos estandar. */
#if MW_PLATFORM_TINY_MEM
#  define MW_MODEL_MEM_SIZE (8u * 1024u)
#  define MW_MODEL_SLOTS    1
#elif MW_PLATFORM_LOW_MEM
#  define MW_MODEL_MEM_SIZE (96u * 1024u)
#  define MW_MODEL_SLOTS    1
#elif MW_PLATFORM_MID_MEM
#  define MW_MODEL_MEM_SIZE (512u * 1024u)
#  define MW_MODEL_SLOTS    4
#else
#  define MW_MODEL_MEM_SIZE (1536u * 1024u)
#  define MW_MODEL_SLOTS    4
#endif

typedef struct {
    mw_model_asset asset;
    const char *label;
    int ready;
} mw_model_slot;

/* Actores que viven sobre la superficie del planeta (escena 2). */
#define MW_PLANET_AMBULANCES 6
#define MW_TROOPER_SCALE     FX(1.5)
#define MW_AMBULANCE_SCALE   FX(4.0)

typedef struct {
    mw_vec3 up;       /* normal radial de la superficie */
    mw_vec3 heading;  /* tangente de avance           */
    mw_vec3 pos;      /* apoyado en el suelo          */
    fx speed;
    fx phase;
    fx anim;
} mw_planet_ambulance;

typedef struct {
    mw_planet_ambulance ambulances[MW_PLANET_AMBULANCES];
    int ready;
    fx time;
    fx walk;          /* fase de animacion del trooper */
    fx last_traveled;
} mw_planet_actors;

typedef struct {
    mw_world world;
    mw_portal_world portals;
    mw_entity_pool ents;
    mw_player player;
    mw_system system;
    mw_planet_player pplayer;
    mw_planet_actors actors;
    mw_camera cam;
    int scene;
    int freecam;
    int quit;
    int fps;
    int planet_ready;
    u32 tick;
    fx fly_x, fly_y, fly_z;

    /* Vuelo / aterrizaje */
    int flying;
    int landing;
    int landing_planet;
    int near_planet;
    int flight_msg;
    int flight_msg_kind;   /* 1 = lejos, 2 = aterrizaje */
    fx near_gap;
    fx flight_speed;
    fx landing_t;
    mw_vec3 ship_pos, ship_fwd, ship_up;
    mw_vec3 l_from_pos, l_to_pos;
    mw_vec3 l_from_up, l_to_up;
    mw_vec3 l_from_fwd, l_to_fwd;

    /* Escena de modelos: galeria de bloques MDL3 en la arena. */
    mw_model_slot models[MW_MODEL_SLOTS];
    mw_arena model_arena;
    u8 model_mem[MW_MODEL_MEM_SIZE];
    int model_count;
    int model_custom;
    int model_ready;
    s32 model_yaw;
    fx model_time;

    /* Mundo vivo (escena 4). */
#if MW_ENABLE_SCENE_LIVING
    mw_living living;
    mw_model_asset world_models[4];
#endif
    int world_ready;

    /* Mundo grande con streaming (escena 5). */
#if MW_ENABLE_SCENE_STREAM
    mw_stream stream;
    mw_player splayer;
    mw_town town;
    mw_interior interior;
    mw_dungeon dungeons[2];
    mw_worldpos dungeon_door;
#endif
    int stream_ready;
    int stream_map;
    int stream_msg;
    int stream_msg_kind;

    /* Planeta cubo-esfera de 6 islas (escena 6). */
#if MW_ENABLE_SCENE_ARCHI
    mw_archi archi;
#endif
    int archi_ready;

    /* Vertical slice RPG (escena 5). */
    mw_rpg rpg;
    int rpg_inventory;
    int rpg_dialog;
    int rpg_dialog_type;
    u32 rpg_dialog_seed;
    int rpg_dialog_page;
    int rpg_dialog_note;
    fx rpg_attack_cd;
    fx rpg_hurt_cd;
    int rpg_hurt_flash;
    mw_quest quest;
    int quest_log;
    int paused;

    /* Poblado e interiores (escena 5). */
    int dungeon_floor;
    int town_ready;
    int dungeon_ready;
    int inside;
    int inside_dungeon;
    int inside_kind;
    fx outside_x, outside_y, outside_z;
    s32 outside_yaw, outside_pitch;

    /* Audio y pasos. */
    fx step_cd;
    int mouse_x, mouse_y;

    /* Clima (F6). */
    mw_weather weather;
} mw_app;

static MW_EWRAM_BSS mw_app app;

/* Overrides opcionales de proyecto (--seed / --yaw / --pitch). 0 = defecto. */
static u32 g_seed_override;
/* Mapa personalizado para la escena 1 (editor: --map archivo.mwmap). */
static int g_map_custom;
static mw_app_map_render_fn g_map_render;
static const void *g_map_user;
static fx g_map_x, g_map_y, g_map_z;
static s32 g_map_yaw;

#if MW_ENABLE_SCENE_STREAM
static mw_dungeon *dun(void)
{
    return &app.dungeons[app.dungeon_floor & 1];
}
#endif

#define MW_STREAM_SAVE_PATH "MW3D.SAV"
#define MW_APP_EXTRA_SIZE   (MW_RPG_SERIAL_SIZE + MW_DUNGEON_SERIAL_SIZE * 2 + \
                             MW_QUEST_SERIAL_SIZE + 1 + MW_RPG_EXT_SIZE)

#define MW_FLIGHT_SPEED   (30 << 16)
#define MW_FLIGHT_BOOST   (70 << 16)
#define MW_FLIGHT_TURN    1300
#define MW_FLIGHT_LOOK    1000
#define MW_LANDING_TIME   FX(0.9)
#define MW_LANDING_RANGE  FX(8)

#if MW_ENABLE_SCENE_ARCHI
#  define MW_SCENE_COUNT 7
#elif MW_ENABLE_SCENE_STREAM
#  define MW_SCENE_COUNT 6
#elif MW_ENABLE_SCENE_LIVING
#  define MW_SCENE_COUNT 5
#else
#  define MW_SCENE_COUNT 4
#endif

/* ------------------------------------------------------------------------- */
/* Helpers                                                                   */
/* ------------------------------------------------------------------------- */
static int action_held(const mw_input *in, int act)
{
    return (in->held & ((u32)1 << act)) != 0;
}

static int action_pressed(const mw_input *in, int act)
{
    return (in->pressed & ((u32)1 << act)) != 0;
}

#if MW_ENABLE_SCENE_STREAM
static int ui_clicked(const mw_input *in, int x, int y, int w, int h)
{
    return mw_app_ui_clicked(in, x, y, w, h);
}
#endif

static void find_spawn(fx *out_x, fx *out_z)
{
    int half = MW_WORLD_CELLS / 2;
    int r = (half > 8) ? 8 : half;
    int cz, cx;
    for (cz = half - r; cz < half + r; ++cz) {
        for (cx = half - r; cx < half + r; ++cx) {
            fx x = MW_WORLD_ORIGIN + (fx)(cx * (MW_CELL_UNITS << 16)) + FX(1);
            fx z = MW_WORLD_ORIGIN + (fx)(cz * (MW_CELL_UNITS << 16)) + FX(1);
            fx h = mw_world_height_at(&app.world, x, z);
            if (h > FX(2) && h < FX(8)) {
                *out_x = x;
                *out_z = z;
                return;
            }
        }
    }
    *out_x = 0;
    *out_z = 0;
}

static void spawn_props(void)
{
    int cz, cx;
    u32 seed = app.world.seed ^ 0x00C0FFEEu;

    for (cz = 0; cz < MW_WORLD_CELLS; ++cz) {
        for (cx = 0; cx < MW_WORLD_CELLS; ++cx) {
            u32 h = mw_hash2_u32(cx, cz, seed);
            fx wx, wz, wy, scale;
            fx sw, sh;

            if (app.ents.count >= MW_MAX_ENTITIES - 8)
                return;
            if ((h & 31) != 0)
                continue;

            wx = MW_WORLD_ORIGIN + (fx)(cx * (MW_CELL_UNITS << 16)) +
                 (fx)((h & 0xFFFF) << 1);
            wz = MW_WORLD_ORIGIN + (fx)(cz * (MW_CELL_UNITS << 16)) +
                 (fx)(((h >> 16) & 0xFFFF) << 1);
            wy = mw_world_height_at(&app.world, wx, wz);
            if (wy < FX(1.5) || wy > FX(11))
                continue;

            scale = FX(0.7) + (fx)(((s64)((h >> 24) & 0xFF) * FX(0.8)) / 255);
            if (scale < FX(0.7)) scale = FX(0.7);
            if (scale > FX(1.5)) scale = FX(1.5);
            sw = fx_mul(FX(2.0), scale);
            sh = fx_mul(FX(4.2), scale);

            mw_entity_spawn(&app.ents, MW_ENT_BILLBOARD, MW_TEX_TREE,
                            wx, wy, wz, sw, sh,
                            (u8)(11 + ((h >> 20) & 3)));
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Mundo grande con streaming (escena 5)                                     */
/* ------------------------------------------------------------------------- */
#if MW_ENABLE_SCENE_STREAM
static fx stream_ground(void *ctx, fx x, fx z)
{
    (void)ctx;
    return mw_stream_height_at(&app.stream, x, z);
}

/*
 * Rebase del origen: mantiene las coordenadas locales dentro de un chunk
 * (0..63 u). Se ejecuta al cruzar cada frontera de chunk, de modo que la
 * simulacion y el render nunca salen de un rango pequeno. El mundo global
 * (s64) no cambia.
 */
static void stream_rebase_if_needed(void)
{
    fx ax = app.freecam ? app.cam.x : app.splayer.x;
    fx az = app.freecam ? app.cam.z : app.splayer.z;
    s32 sx = ax >> MW_STREAM_CHUNK_SHIFT;
    s32 sz = az >> MW_STREAM_CHUNK_SHIFT;
    fx dx, dz;

    if (sx == 0 && sz == 0)
        return;

    dx = (fx)(sx * (MW_STREAM_CHUNK_UNITS << 16));
    dz = (fx)(sz * (MW_STREAM_CHUNK_UNITS << 16));

    app.splayer.x -= dx;
    app.splayer.z -= dz;
    app.cam.x -= dx;
    app.cam.z -= dz;
    app.fly_x -= dx;
    app.fly_z -= dz;

    mw_stream_rebase(&app.stream,
                     mw_stream_base_cx(&app.stream) + sx,
                     mw_stream_base_cz(&app.stream) + sz);
}

/* Busca tierra firme cerca del origen y elige el candidato con mas tierra
 * alrededor, para no aparecer en una playa encajonada. */
static void stream_find_spawn(fx *out_x, fx *out_z)
{
    int r, i, j;
    fx best_x = 0, best_z = 0;
    int best_score = -1;

    for (r = 0; r <= 32; ++r) {
        for (j = -r; j <= r; ++j) {
            for (i = -r; i <= r; ++i) {
                fx x, z, h, hmin, hmax;
                int k, score = 0;

                if ((i < 0 ? -i : i) != r && (j < 0 ? -j : j) != r)
                    continue;

                x = FX(i * 32);
                z = FX(j * 32);
                h = mw_stream_sample(x, z, app.stream.seed);
                if (h < FX(2) || h > FX(18))
                    continue;

                /* Anillo de 32 u: sin agua inmediata ni acantilados fuertes. */
                hmin = hmax = h;
                for (k = 0; k < 8; ++k) {
                    static const s8 ox[8] =
                        { -32, 0, 32, -32, 32, -32, 0, 32 };
                    static const s8 oz[8] =
                        { -32, -32, -32, 0, 0, 32, 32, 32 };
                    fx hn = mw_stream_sample(x + FX(ox[k]),
                                             z + FX(oz[k]),
                                             app.stream.seed);
                    if (hn < hmin) hmin = hn;
                    if (hn > hmax) hmax = hn;
                }
                if (hmin < FX(1))
                    continue;

                /* Puntuar tierra en 8 direcciones hasta 192 u. */
                for (k = 0; k < 8; ++k) {
                    static const s8 ox[8] =
                        { -1, 0, 1, -1, 1, -1, 0, 1 };
                    static const s8 oz[8] =
                        { -1, -1, -1, 0, 0, 1, 1, 1 };
                    int d;
                    for (d = 64; d <= 192; d += 32) {
                        fx hn = mw_stream_sample(x + FX(ox[k] * d),
                                                 z + FX(oz[k] * d),
                                                 app.stream.seed);
                        if (hn > FX(1)) score += 2;
                        if (hn > FX(3)) score += 1;
                    }
                }
                if (hmax - hmin > FX(6))
                    score -= 6;

                if (score > best_score) {
                    best_score = score;
                    best_x = x;
                    best_z = z;
                }
            }
        }
        if (best_score >= 60)
            break;
    }

    *out_x = best_x;
    *out_z = best_z;
}

/* Direccion inicial hacia la zona con mas tierra (evita mirar al mar). */
static s32 stream_best_yaw(fx x, fx z)
{
    s32 best = 512;
    int best_score = -1;
    s32 a;

    for (a = 0; a < MW_TURN; a += 512) {
        int score = 0;
        int d;
        for (d = 32; d <= 192; d += 32) {
            fx h = mw_stream_sample(x + fx_mul(fx_sin(a), FX(d)),
                                    z + fx_mul(fx_cos(a), FX(d)),
                                    app.stream.seed);
            if (h > FX(1)) score += 2;
            if (h > FX(4)) score += 1;
        }
        if (score > best_score) {
            best_score = score;
            best = a;
        }
    }
    return best;
}

static void stream_save_game(void);
static void stream_load_game(void);

static u8 app_fog(fx d)
{
    fx t;
    int f;

    if (d <= MW_STREAM_FOG_START)
        return 0;
    if (d >= MW_STREAM_FOG_END)
        return 15;
    t = fx_div(d - MW_STREAM_FOG_START,
               MW_STREAM_FOG_END - MW_STREAM_FOG_START);
    t = fx_mul(t, t);
    f = fx_to_int(fx_mul(t, FX(15)));
    if (f < 0) f = 0;
    if (f > 15) f = 15;
    return (u8)f;
}

static void ensure_town(void)
{
    fx cx, cz;
    int i;

    if (app.town_ready)
        return;

    /* La plaza se centra en el spawn: el terreno ya se valido como transitable
     * y el jugador empieza dentro del poblado. */
    cx = app.splayer.x;
    cz = app.splayer.z;

    mw_town_generate(&app.town, mw_stream_worldpos(&app.stream, cx, cz),
                     app.stream.seed ^ 0x70A11u);

    {
        s64 bx = mw_stream_global_x(&app.stream, 0);
        s64 bz = mw_stream_global_z(&app.stream, 0);
        for (i = 0; i < app.town.count; ++i) {
            mw_town_building *b = &app.town.b[i];
            s64 lx = b->pos.x - bx;
            s64 lz = b->pos.z - bz;
            fx h;
            if (lx < -FX(120) || lx > FX(120) ||
                lz < -FX(120) || lz > FX(120)) {
                b->valid = 0;
                continue;
            }
            h = mw_stream_height_at(&app.stream, (fx)lx, (fx)lz);
            if (h < FX(1) || h > FX(20))
                b->valid = 0;
        }
    }
    /* Entrada de mazmorra: una ruina fuera del anillo del poblado. */
    app.dungeon_ready = 0;
    for (i = 0; i < 8; ++i) {
        s32 a = fx_angle_norm(app.cam.yaw + 256 + i * 512);
        fx ex = cx + fx_mul(fx_sin(a), FX(38));
        fx ez = cz + fx_mul(fx_cos(a), FX(38));
        if (mw_stream_height_at(&app.stream, ex, ez) > FX(1.5)) {
            app.dungeon_door = mw_stream_worldpos(&app.stream, ex, ez);
            app.dungeon_ready = 1;
            break;
        }
    }
    if (!app.dungeon_ready) {
        app.dungeon_door = mw_stream_worldpos(&app.stream,
                                              cx + FX(38), cz);
        app.dungeon_ready = 1;
    }

    app.town_ready = 1;
}

static void stream_town_render(const mw_camera *cam)
{
    const mw_model_asset *model = &app.world_models[0];
    s64 bx = mw_stream_global_x(&app.stream, 0);
    s64 bz = mw_stream_global_z(&app.stream, 0);
    mw_model_instance inst[MW_TOWN_BUILDINGS];
    int inst_count = 0;
    int use_inst = model && model->hdr && mw_model_instancing_enabled();
    int i;

    for (i = 0; i < app.town.count; ++i) {
        const mw_town_building *b = &app.town.b[i];
        s64 lx64, lz64;
        fx x, z, y, d, fog;
        mw_model_pose pose;

        if (!b->valid)
            continue;
        lx64 = b->pos.x - bx;
        lz64 = b->pos.z - bz;
        if (lx64 < -FX(90) || lx64 > FX(90) ||
            lz64 < -FX(90) || lz64 > FX(90))
            continue;

        x = (fx)lx64;
        z = (fx)lz64;
        d = fx_dist2d(cam->x, cam->z, x, z);
        if (d > MW_STREAM_FOG_END)
            continue;

        y = mw_stream_height_at(&app.stream, x, z);
        fog = app_fog(d);

        if (model && model->hdr) {
            mw_vec3 mn, mx;
            mw_model_bounds(model, 0, b->scale, &mn, &mx);
            if (use_inst) {
                inst[inst_count].pos.x = x;
                inst[inst_count].pos.y = y - mn.y;
                inst[inst_count].pos.z = z;
                inst[inst_count].yaw = b->yaw;
                inst[inst_count].pitch = 0;
                inst[inst_count].roll = 0;
                inst[inst_count].scale = b->scale;
                inst_count++;
            } else {
                pose.pos.x = x;
                pose.pos.y = y - mn.y;
                pose.pos.z = z;
                pose.yaw = b->yaw;
                pose.pitch = 0;
                pose.roll = 0;
                pose.scale = b->scale;
                mw_model_draw(model, 0, &pose, 15, fog, -1);
            }
        } else {
            mw_render_billboard(x, y, z, FX(5), FX(4), MW_TEX_WALL_A,
                                12, fog);
        }

        /* Puerta: billboard de madera para localizarla. */
        {
            s64 dx64 = b->door.x - bx;
            s64 dz64 = b->door.z - bz;
            if (dx64 >= -FX(90) && dx64 <= FX(90) &&
                dz64 >= -FX(90) && dz64 <= FX(90)) {
                fx dx = (fx)dx64;
                fx dz = (fx)dz64;
                fx dy = mw_stream_height_at(&app.stream, dx, dz);
                mw_render_billboard(dx, dy, dz, FX(1.6), FX(2.6),
                                    MW_TEX_WALL_B, 9, app_fog(d));
            }
        }
    }

    if (use_inst && inst_count > 0)
        mw_model_draw_instances(model, 0, inst, inst_count, 15, -1);

    /* Vecinos con rutina diaria. La posicion depende del reloj del mundo. */
    for (i = 0; i < app.town.npc_count; ++i) {
        mw_worldpos np;
        s64 lx64, lz64;
        fx x, z, y, d;

        if (!app.town.npc[i].valid)
            continue;
        mw_town_npc_pos(&app.town.npc[i], app.tick, &np);
        lx64 = np.x - bx;
        lz64 = np.z - bz;
        if (lx64 < -FX(90) || lx64 > FX(90) ||
            lz64 < -FX(90) || lz64 > FX(90))
            continue;
        x = (fx)lx64;
        z = (fx)lz64;
        d = fx_dist2d(cam->x, cam->z, x, z);
        if (d > MW_STREAM_FOG_END)
            continue;
        y = mw_stream_height_at(&app.stream, x, z);
        mw_render_billboard(x, y, z, FX(1.8), FX(1.9), MW_TEX_NPC,
                            (u8)(10 + (app.town.npc[i].kind & 3)),
                            app_fog(d));
    }
}

static int stream_town_block(fx x, fx z)
{
    s64 bx = mw_stream_global_x(&app.stream, 0);
    s64 bz = mw_stream_global_z(&app.stream, 0);
    int i;

    for (i = 0; i < app.town.count; ++i) {
        const mw_town_building *b = &app.town.b[i];
        s64 lx64, lz64;
        fx lx, lz;

        if (!b->valid)
            continue;
        lx64 = b->pos.x - bx;
        lz64 = b->pos.z - bz;
        if (lx64 < -FX(40) || lx64 > FX(40) ||
            lz64 < -FX(40) || lz64 > FX(40))
            continue;
        lx = (fx)lx64;
        lz = (fx)lz64;
        if (fx_dist2d(x, z, lx, lz) < FX(3.4))
            return 1;
    }
    return 0;
}

static int stream_town_door(fx x, fx z)
{
    mw_worldpos p = mw_stream_worldpos(&app.stream, x, z);
    return mw_town_door_near(&app.town, p, FX(2.8));
}

static void stream_enter_interior(int index)
{
    mw_town_building *b;

    if (index < 0 || index >= app.town.count)
        return;
    b = &app.town.b[index];
    if (!b->valid)
        return;

    app.outside_x = app.splayer.x;
    app.outside_y = app.splayer.y;
    app.outside_z = app.splayer.z;
    app.outside_yaw = app.cam.yaw;
    app.outside_pitch = app.cam.pitch;
    app.inside_kind = b->kind;
    b->visited = 1;

    mw_interior_build(&app.interior, b->kind);
    app.inside = 1;
    app.inside_dungeon = 0;
    app.freecam = 0;
    app.rpg_dialog = 0;
    app.rpg_inventory = 0;

    app.splayer.x = 0;
    app.splayer.z = FX(3.5);
    app.splayer.y = MW_INTERIOR_FLOOR;
    app.splayer.vy = 0;
    app.splayer.airborne = 0;
    app.splayer.on_ground = 1;
    app.cam.custom = 0;
    app.cam.space = 0;
    app.cam.x = 0;
    app.cam.y = MW_EYE_HEIGHT;
    app.cam.z = FX(3.5);
    app.cam.yaw = 2048;
    app.cam.pitch = 0;
    app.stream_map = 0;
    app.stream_msg = 140;
    app.stream_msg_kind = 20;
    mw_audio_play(MW_SFX_DOOR);
}

static void stream_exit_interior(void)
{
    if (!app.inside)
        return;

    app.inside = 0;
    app.rpg_dialog = 0;
    app.rpg_inventory = 0;
    app.splayer.x = app.outside_x;
    app.splayer.y = app.outside_y;
    app.splayer.z = app.outside_z;
    app.splayer.vy = 0;
    app.splayer.airborne = 0;
    app.splayer.on_ground = 1;
    app.cam.custom = 0;
    app.cam.space = 0;
    app.cam.yaw = app.outside_yaw;
    app.cam.pitch = app.outside_pitch;
    app.cam.x = app.outside_x;
    app.cam.y = app.outside_y + MW_EYE_HEIGHT;
    app.cam.z = app.outside_z;
    app.fly_x = app.outside_x;
    app.fly_y = app.cam.y;
    app.fly_z = app.outside_z;
    mw_stream_update(&app.stream, app.splayer.x, app.splayer.z);
    app.stream_msg = 140;
    app.stream_msg_kind = 21;
    mw_audio_play(MW_SFX_DOOR);
}

static void dungeon_ensure(int floor)
{
    mw_dungeon *d = &app.dungeons[floor & 1];
    u32 seed;

    if (d->built)
        return;
    seed = app.stream.seed ^ 0xD00D5EEDu;
    if (floor & 1)
        seed ^= 0x9E3779B9u;
    mw_dungeon_build(d, seed);
}

static void stream_enter_dungeon(void)
{
    app.outside_x = app.splayer.x;
    app.outside_y = app.splayer.y;
    app.outside_z = app.splayer.z;
    app.outside_yaw = app.cam.yaw;
    app.outside_pitch = app.cam.pitch;
    app.inside = 0;
    app.inside_dungeon = 1;
    app.dungeon_floor = 0;
    app.freecam = 0;
    app.rpg_dialog = 0;
    app.rpg_inventory = 0;
    app.quest_log = 0;
    app.stream_map = 0;

    dungeon_ensure(0);

    app.splayer.x = dun()->start_x;
    app.splayer.z = dun()->start_z;
    app.splayer.y = 0;
    app.splayer.vy = 0;
    app.splayer.airborne = 0;
    app.splayer.on_ground = 1;
    app.cam.custom = 0;
    app.cam.space = 0;
    app.cam.x = app.splayer.x;
    app.cam.y = MW_EYE_HEIGHT;
    app.cam.z = app.splayer.z;
    app.cam.yaw = 0;
    app.cam.pitch = 0;
    app.stream_msg = 140;
    app.stream_msg_kind = 22;
    mw_audio_play(MW_SFX_MAGIC);
}

/* Cambia entre la planta superior (0) y la cripta inferior (1). */
static void dungeon_change_floor(void)
{
    app.dungeon_floor ^= 1;
    dungeon_ensure(app.dungeon_floor);
    app.splayer.x = dun()->start_x;
    app.splayer.z = dun()->start_z;
    app.splayer.y = 0;
    app.splayer.vy = 0;
    app.splayer.airborne = 0;
    app.splayer.on_ground = 1;
    app.cam.x = app.splayer.x;
    app.cam.y = MW_EYE_HEIGHT;
    app.cam.z = app.splayer.z;
    app.cam.yaw = 0;
    app.cam.pitch = 0;
    app.stream_msg = 150;
    app.stream_msg_kind = (app.dungeon_floor == 0) ? 36 : 35;
    mw_audio_play(MW_SFX_DOOR);
}

static void stream_exit_dungeon(void)
{
    if (!app.inside_dungeon)
        return;

    app.inside_dungeon = 0;
    app.rpg_dialog = 0;
    app.rpg_inventory = 0;
    app.splayer.x = app.outside_x;
    app.splayer.y = app.outside_y;
    app.splayer.z = app.outside_z;
    app.splayer.vy = 0;
    app.splayer.airborne = 0;
    app.splayer.on_ground = 1;
    app.cam.custom = 0;
    app.cam.space = 0;
    app.cam.yaw = app.outside_yaw;
    app.cam.pitch = app.outside_pitch;
    app.cam.x = app.outside_x;
    app.cam.y = app.outside_y + MW_EYE_HEIGHT;
    app.cam.z = app.outside_z;
    app.fly_x = app.outside_x;
    app.fly_y = app.cam.y;
    app.fly_z = app.outside_z;
    mw_stream_update(&app.stream, app.splayer.x, app.splayer.z);
    app.stream_msg = 140;
    app.stream_msg_kind = 23;
    mw_audio_play(MW_SFX_DOOR);
}

static void stream_inside_dungeon_actions(const mw_input *in)
{
    if (action_pressed(in, MW_ACT_SAVE))
        stream_save_game();
    if (action_pressed(in, MW_ACT_LOAD))
        stream_load_game();
    if (action_pressed(in, MW_ACT_USE)) {
        if (mw_rpg_use_potion(&app.rpg)) {
            app.stream_msg = 110;
            app.stream_msg_kind = 18;
            mw_audio_play(MW_SFX_POTION);
        } else {
            app.stream_msg = 110;
            app.stream_msg_kind = 19;
        }
    }
    if (action_pressed(in, MW_ACT_INVENTORY)) {
        app.rpg_inventory = 1;
        app.stream_msg = 0;
        return;
    }
    if (action_pressed(in, MW_ACT_TOGGLE_FLIGHT)) {
        int k;
        if (app.rpg_attack_cd <= 0 && app.rpg.stamina >= 10) {
            app.rpg_attack_cd = FX(0.55);
            app.rpg.stamina -= 10;
            mw_audio_play(MW_SFX_ATTACK);
            if (mw_dungeon_boss_near(dun(), app.splayer.x,
                                     app.splayer.z)) {
                if (mw_dungeon_boss_hit(dun(),
                                        mw_rpg_attack_damage(&app.rpg))) {
                    int levels;
                    mw_quest_boss_defeated(&app.quest);
                    mw_audio_play(MW_SFX_HIT);
                    mw_audio_play(MW_SFX_LOOT);
                    app.rpg.kills++;
                    app.rpg.gold += 25;
                    mw_rpg_loot(&app.rpg, 3,
                                app.tick * 2654435761u + 77u);
                    levels = mw_rpg_add_xp(&app.rpg, 45);
                    app.stream_msg = 180;
                    app.stream_msg_kind = 31;
                    if (levels > 0) {
                        app.stream_msg = 190;
                        app.stream_msg_kind = 16;
                        mw_audio_play(MW_SFX_LEVEL);
                    }
                } else {
                    mw_audio_play(MW_SFX_HIT);
                    app.stream_msg = 120;
                    app.stream_msg_kind = 32;
                }
                return;
            }
            k = mw_dungeon_attack(dun(), app.splayer.x,
                                  app.splayer.z);
            if (k > 0) {
                int levels;
                mw_audio_play(MW_SFX_HIT);
                app.rpg.kills++;
                app.rpg.gold += 8 + (k - 1) * 3;
                levels = mw_rpg_add_xp(&app.rpg, 14 + (k - 1) * 4);
                app.stream_msg = 140;
                app.stream_msg_kind = 15;
                if (levels > 0) {
                    app.stream_msg = 190;
                    app.stream_msg_kind = 16;
                    mw_audio_play(MW_SFX_LEVEL);
                }
            }
        } else {
            app.stream_msg = 100;
            app.stream_msg_kind = 17;
        }
    }
    if (action_pressed(in, MW_ACT_INTERACT)) {
        int ci, di, ki;
        if (mw_dungeon_near_exit(dun(), app.splayer.x,
                                 app.splayer.z)) {
            stream_exit_dungeon();
            return;
        }
        if (mw_dungeon_near_stair(dun(), app.splayer.x,
                                  app.splayer.z)) {
            dungeon_change_floor();
            return;
        }
        di = mw_dungeon_door_near(dun(), app.splayer.x,
                                  app.splayer.z);
        if (di >= 0) {
            if (app.rpg.keys > 0 &&
                mw_dungeon_unlock_door(dun(), di)) {
                app.rpg.keys--;
                app.stream_msg = 140;
                app.stream_msg_kind = 28;
                mw_audio_play(MW_SFX_DOOR);
            } else {
                app.stream_msg = 170;
                app.stream_msg_kind = 29;
            }
            return;
        }
        ki = mw_dungeon_key_near(dun(), app.splayer.x,
                                 app.splayer.z);
        if (ki >= 0) {
            if (mw_dungeon_take_key(dun(), ki)) {
                app.rpg.keys++;
                app.stream_msg = 140;
                app.stream_msg_kind = 27;
                mw_audio_play(MW_SFX_LOOT);
            }
            return;
        }
        ci = mw_dungeon_chest_near(dun(), app.splayer.x,
                                   app.splayer.z);
        if (ci >= 0) {
            mw_dungeon_loot_chest(dun(), ci);
            mw_rpg_loot(&app.rpg, (ci & 1) ? 3 : 2,
                        app.tick * 2654435761u + (u32)ci);
            app.stream_msg = 140;
            app.stream_msg_kind = 24;
            mw_audio_play(MW_SFX_LOOT);
        } else {
            app.stream_msg = 110;
            app.stream_msg_kind = 9;
        }
    }
}

static void dungeon_combat_update(fx dt)
{
    if (app.rpg_attack_cd > 0)
        app.rpg_attack_cd -= dt;
    if (app.rpg_hurt_cd > 0)
        app.rpg_hurt_cd -= dt;
    if (app.rpg_hurt_flash > 0)
        app.rpg_hurt_flash--;

    if (app.rpg.stamina < app.rpg.stamina_max) {
        int gain = fx_to_int(fx_mul(FX(15), dt));
        if (gain < 1)
            gain = 1;
        app.rpg.stamina += gain;
        if (app.rpg.stamina > app.rpg.stamina_max)
            app.rpg.stamina = app.rpg.stamina_max;
    }

    if (app.inside_dungeon && !app.rpg_inventory) {
        int trap = mw_dungeon_trap_check(dun(), app.splayer.x,
                                         app.splayer.z);
        int threat;

        if (trap > 0) {
            app.rpg_hurt_cd = FX_ONE;
            app.rpg_hurt_flash = 16;
            app.stream_msg = 170;
            app.stream_msg_kind = 30;
            mw_audio_play(MW_SFX_HURT);
            if (mw_rpg_damage(&app.rpg, trap)) {
                stream_exit_dungeon();
                mw_rpg_respawn(&app.rpg);
                app.stream_msg = 220;
                app.stream_msg_kind = 14;
                return;
            }
        }

        threat = mw_dungeon_threat(dun(), app.splayer.x,
                                   app.splayer.z);
        if (threat > 0 && app.rpg_hurt_cd <= 0) {
            int dmg = 3 + threat * 2;
            app.rpg_hurt_cd = FX_ONE;
            app.rpg_hurt_flash = 14;
            app.stream_msg = 120;
            app.stream_msg_kind = 13;
            mw_audio_play(MW_SFX_HURT);
            if (mw_rpg_damage(&app.rpg, dmg)) {
                stream_exit_dungeon();
                mw_rpg_respawn(&app.rpg);
                app.stream_msg = 220;
                app.stream_msg_kind = 14;
            }
        }
    }
}

static void stream_dungeon_entrance_render(const mw_camera *cam)
{
    s64 bx = mw_stream_global_x(&app.stream, 0);
    s64 bz = mw_stream_global_z(&app.stream, 0);
    s64 lx64, lz64;
    fx x, z, y, d;

    if (!app.dungeon_ready)
        return;
    lx64 = app.dungeon_door.x - bx;
    lz64 = app.dungeon_door.z - bz;
    if (lx64 < -FX(90) || lx64 > FX(90) ||
        lz64 < -FX(90) || lz64 > FX(90))
        return;
    x = (fx)lx64;
    z = (fx)lz64;
    d = fx_dist2d(cam->x, cam->z, x, z);
    if (d > MW_STREAM_FOG_END)
        return;
    y = mw_stream_height_at(&app.stream, x, z);
    mw_render_billboard(x, y, z, FX(2.4), FX(3.4),
                        MW_TEX_WALL_A, 5, app_fog(d));
    mw_render_billboard(x, y, z + FX(0.3), FX(1.6), FX(2.4),
                        MW_TEX_WALL_B, 3, app_fog(d));
}

static int stream_dungeon_door_near(fx x, fx z)
{
    mw_worldpos p;

    if (!app.dungeon_ready)
        return 0;
    p = mw_stream_worldpos(&app.stream, x, z);
    return mw_town_distance(p, app.dungeon_door) < FX(3);
}

static fx interior_ground(void *ctx, fx x, fx z)
{
    (void)ctx;
    (void)x;
    (void)z;
    return MW_INTERIOR_FLOOR;
}

static int dungeon_safe_position(fx x, fx z)
{
    const fx r = FX(1.2);

    return mw_dungeon_walkable(dun(), x, z) &&
           mw_dungeon_walkable(dun(), x + r, z) &&
           mw_dungeon_walkable(dun(), x - r, z) &&
           mw_dungeon_walkable(dun(), x, z + r) &&
           mw_dungeon_walkable(dun(), x, z - r);
}

static void stream_inside_actions(const mw_input *in)
{
    if (action_pressed(in, MW_ACT_SAVE))
        stream_save_game();
    if (action_pressed(in, MW_ACT_LOAD))
        stream_load_game();
    if (action_pressed(in, MW_ACT_USE)) {
        if (mw_rpg_use_potion(&app.rpg)) {
            app.stream_msg = 110;
            app.stream_msg_kind = 18;
            mw_audio_play(MW_SFX_POTION);
        } else {
            app.stream_msg = 110;
            app.stream_msg_kind = 19;
        }
    }
    if (action_pressed(in, MW_ACT_INVENTORY)) {
        app.rpg_inventory = 1;
        app.stream_msg = 0;
        return;
    }
    if (action_pressed(in, MW_ACT_INTERACT)) {
        if (mw_interior_near_exit(&app.interior, app.splayer.x,
                                  app.splayer.z)) {
            stream_exit_interior();
        } else if (mw_interior_near_merchant(&app.interior,
                                             app.splayer.x,
                                             app.splayer.z)) {
            app.rpg_dialog = 1;
            app.rpg_dialog_type = 1;
            app.rpg_dialog_seed = app.tick * 2654435761u;
            app.rpg_dialog_page = 0;
            app.rpg_dialog_note = 0;
            app.rpg.talks++;
        } else {
            app.stream_msg = 110;
            app.stream_msg_kind = 9;
        }
    }
}

static void ensure_stream(void)
{
    if (app.stream_ready)
        return;

    mw_stream_init(&app.stream, g_seed_override
                                  ? g_seed_override
                                  : (20261213u ^ 0x53545245u));

    {
        fx sx, sz;
        stream_find_spawn(&sx, &sz);
        mw_player_spawn_ground(&app.splayer, stream_ground,
                               &app.stream, sx, sz);
        app.cam.yaw = stream_best_yaw(sx, sz);
        stream_rebase_if_needed();
    }

    mw_stream_update(&app.stream, app.splayer.x, app.splayer.z);
    app.stream_ready = 1;
    ensure_town();
}

static void stream_save_game(void)
{
    mw_stream_pose pose;
    u8 extra[MW_APP_EXTRA_SIZE];
    u32 n;
    u32 dn0 = 0, dn1 = 0;
    u32 qn = 0;
    u32 size;

    pose.x = (app.inside || app.inside_dungeon) ? app.outside_x : app.splayer.x;
    pose.y = (app.inside || app.inside_dungeon) ? app.outside_y : app.splayer.y;
    pose.z = (app.inside || app.inside_dungeon) ? app.outside_z : app.splayer.z;
    pose.yaw = (app.inside || app.inside_dungeon) ? app.outside_yaw : app.cam.yaw;
    pose.pitch = (app.inside || app.inside_dungeon) ? app.outside_pitch : app.cam.pitch;
    pose.tick = app.tick;

    dungeon_ensure(0);
    dungeon_ensure(1);

    n = mw_rpg_serialize(&app.rpg, extra, sizeof(extra));
    dn0 = mw_dungeon_serialize(&app.dungeons[0], extra + n,
                               (u32)sizeof(extra) - n);
    if (n + dn0 < sizeof(extra))
        qn = mw_quest_serialize(&app.quest, extra + n + dn0,
                                (u32)sizeof(extra) - n - dn0);
    if (n + dn0 + qn < sizeof(extra))
        dn1 = mw_dungeon_serialize(&app.dungeons[1],
                                   extra + n + dn0 + qn,
                                   (u32)sizeof(extra) - n - dn0 - qn);
    size = n + dn0 + qn + dn1;
    if (size < sizeof(extra))
        extra[size++] = (u8)(app.dungeon_floor & 1);

    /* Extension RPG al final: los guardados antiguos no la traen. */
    if (size + MW_RPG_EXT_SIZE <= sizeof(extra)) {
        u32 en = mw_rpg_serialize_ext(&app.rpg, extra + size,
                                      (u32)sizeof(extra) - size);
        size += en;
    }

    if (mw_stream_save_ext(&app.stream, &pose, extra, size,
                           MW_STREAM_SAVE_PATH)) {
        app.stream_msg = 130;
        app.stream_msg_kind = 1;
    } else {
        app.stream_msg = 160;
        app.stream_msg_kind = 3;
    }
}

static void stream_load_game(void)
{
    mw_stream_pose pose;
    u8 extra[MW_APP_EXTRA_SIZE];
    u32 n = 0;
    u32 off;

    if (!mw_stream_load_ext(&app.stream, &pose, extra, sizeof(extra), &n,
                            MW_STREAM_SAVE_PATH)) {
        app.stream_msg = 160;
        app.stream_msg_kind = 4;
        return;
    }

    memset(app.dungeons, 0, sizeof(app.dungeons));
    app.dungeon_floor = 0;

    if (n >= MW_RPG_SERIAL_SIZE &&
        mw_rpg_deserialize(&app.rpg, extra, MW_RPG_SERIAL_SIZE)) {
        u32 dsz = 0;

        off = MW_RPG_SERIAL_SIZE;
        if (n >= off + MW_DUNGEON_SERIAL_SIZE)
            dsz = MW_DUNGEON_SERIAL_SIZE;
        else if (n >= off + 24)
            dsz = 24;
        if (dsz > 0) {
            dungeon_ensure(0);
            mw_dungeon_deserialize(&app.dungeons[0], extra + off, dsz);
        }
        off += dsz;
        if (n >= off + MW_QUEST_SERIAL_SIZE)
            mw_quest_deserialize(&app.quest, extra + off,
                                 MW_QUEST_SERIAL_SIZE);
        else
            mw_quest_init(&app.quest);
        off += MW_QUEST_SERIAL_SIZE;
        if (n >= off + MW_DUNGEON_SERIAL_SIZE + 1) {
            dungeon_ensure(1);
            mw_dungeon_deserialize(&app.dungeons[1], extra + off,
                                   MW_DUNGEON_SERIAL_SIZE);
            off += MW_DUNGEON_SERIAL_SIZE;
            app.dungeon_floor = extra[off] & 1;
        }
    } else {
        mw_rpg_init(&app.rpg);
        mw_quest_init(&app.quest);
    }

    /* Si el bloque trae la extension RPG al final, se aplica; si no, quedan
     * los valores por defecto (guardados antiguos). */
    if (n >= MW_RPG_EXT_SIZE)
        (void)mw_rpg_deserialize_ext(&app.rpg, extra + n - MW_RPG_EXT_SIZE,
                                     MW_RPG_EXT_SIZE);

    app.splayer.x = pose.x;
    app.splayer.z = pose.z;
    app.splayer.y = mw_stream_height_at(&app.stream, pose.x, pose.z);
    if (app.splayer.y < MW_SEA_LEVEL)
        app.splayer.y = MW_SEA_LEVEL;
    app.splayer.vy = 0;
    app.splayer.airborne = 0;
    app.splayer.on_ground = 1;

    app.inside = 0;
    app.inside_dungeon = 0;
    app.freecam = 0;
    app.rpg_dialog = 0;
    app.rpg_inventory = 0;
    app.cam.custom = 0;
    app.cam.space = 0;
    app.cam.yaw = fx_angle_norm(pose.yaw);
    app.cam.pitch = pose.pitch;
    app.fly_x = app.splayer.x;
    app.fly_y = app.splayer.y + MW_EYE_HEIGHT;
    app.fly_z = app.splayer.z;

    mw_stream_update(&app.stream, app.splayer.x, app.splayer.z);

    app.cam.x = app.splayer.x;
    app.cam.y = app.splayer.y + MW_EYE_HEIGHT;
    app.cam.z = app.splayer.z;
    app.stream_msg = 130;
    app.stream_msg_kind = 2;
}

static u32 stream_local_seed(fx x, fx z)
{
    return (u32)(x >> 8) ^ ((u32)(z >> 8) * 2654435761u) ^ app.tick;
}

static void stream_loot_item(int item_type, fx x, fx z)
{
    mw_rpg_loot(&app.rpg, item_type, stream_local_seed(x, z));
    app.stream_msg = 130;
    app.stream_msg_kind = 12;
    mw_audio_play(MW_SFX_LOOT);
}

static void stream_player_die(void)
{
    fx tx, tz;

    if (mw_stream_fast_travel(&app.stream, app.splayer.x, app.splayer.z,
                              &tx, &tz)) {
        app.freecam = 0;
        app.splayer.x = tx;
        app.splayer.z = tz;
        app.splayer.y = mw_stream_height_at(&app.stream, tx, tz);
        if (app.splayer.y < MW_SEA_LEVEL)
            app.splayer.y = MW_SEA_LEVEL;
        app.splayer.vy = 0;
        app.splayer.airborne = 0;
        app.splayer.on_ground = 1;
        app.cam.x = tx;
        app.cam.z = tz;
        app.cam.y = app.splayer.y + MW_EYE_HEIGHT;
        app.fly_x = tx;
        app.fly_y = app.cam.y;
        app.fly_z = tz;
        mw_stream_update(&app.stream, tx, tz);
    }
    mw_rpg_respawn(&app.rpg);
    app.rpg_dialog = 0;
    app.rpg_inventory = 0;
    app.rpg_hurt_flash = 24;
    app.stream_msg = 220;
    app.stream_msg_kind = 14;
}

static void stream_attack(void)
{
    int k, levels;

    if (app.freecam || app.rpg_attack_cd > 0)
        return;
    if (app.rpg.stamina < 10) {
        app.stream_msg = 100;
        app.stream_msg_kind = 17;
        return;
    }

    app.rpg_attack_cd = FX(0.55);
    app.rpg.stamina -= 10;
    mw_audio_play(MW_SFX_ATTACK);
    k = mw_stream_attack(&app.stream, app.splayer.x, app.splayer.z);
    if (k > 0) {
        mw_audio_play(MW_SFX_HIT);
        app.rpg.kills++;
        app.rpg.gold += 5 + (k - 1) * 3;
        levels = mw_rpg_add_xp(&app.rpg, 10 + (k - 1) * 4);
        app.stream_msg = 140;
        app.stream_msg_kind = 15;
        if (levels > 0) {
            app.stream_msg = 190;
            app.stream_msg_kind = 16;
            mw_audio_play(MW_SFX_LEVEL);
        }
    }
}

static void stream_combat_update(fx dt)
{
    if (app.rpg_attack_cd > 0)
        app.rpg_attack_cd -= dt;
    if (app.rpg_hurt_cd > 0)
        app.rpg_hurt_cd -= dt;
    if (app.rpg_hurt_flash > 0)
        app.rpg_hurt_flash--;

    /* Regeneración lenta de aguante. */
    if (app.rpg.stamina < app.rpg.stamina_max) {
        int gain = fx_to_int(fx_mul(FX(15), dt));
        if (gain < 1)
            gain = 1;
        app.rpg.stamina += gain;
        if (app.rpg.stamina > app.rpg.stamina_max)
            app.rpg.stamina = app.rpg.stamina_max;
    }

    if (!app.freecam && !app.rpg_dialog && !app.rpg_inventory) {
        int threat = mw_stream_enemy_threat(&app.stream,
                                             app.splayer.x, app.splayer.z);
        if (threat > 0 && app.rpg_hurt_cd <= 0) {
            int dmg = 3 + threat * 2;
            app.rpg_hurt_cd = FX_ONE;
            app.rpg_hurt_flash = 14;
            app.stream_msg = 120;
            app.stream_msg_kind = 13;
            mw_audio_play(MW_SFX_HURT);
            if (mw_rpg_damage(&app.rpg, dmg))
                stream_player_die();
        }
    }
}

static void pause_input(const mw_input *in)
{
    int cont = ui_clicked(in, 84, 64, 152, 16);
    int save = ui_clicked(in, 84, 86, 152, 16);
    int load = ui_clicked(in, 84, 108, 152, 16);
    int quit = ui_clicked(in, 84, 130, 152, 16);

    if (cont) {
        app.paused = 0;
        return;
    }
    if (quit) {
        app.quit = 1;
        return;
    }
    if (save || action_pressed(in, MW_ACT_SAVE)) {
        stream_save_game();
        app.paused = 1;
        return;
    }
    if (load || action_pressed(in, MW_ACT_LOAD)) {
        app.paused = 0;
        stream_load_game();
    }
}

static void pause_draw(void)
{
    mw_app_modal_pause_draw(app.mouse_x, app.mouse_y, app.inside,
                            app.inside_dungeon, &app.rpg, app.fps);
}

static void stream_dialog_input(const mw_input *in)
{
    int rumor = ui_clicked(in, 12, 146, 58, 14);
    int buy = ui_clicked(in, 76, 146, 114, 14);
    int bye = ui_clicked(in, 196, 146, 58, 14);

    if (action_pressed(in, MW_ACT_OPT1) || rumor) {
        if (app.rpg_dialog_type == 3 && mw_quest_active(&app.quest)) {
            app.rpg_dialog_note = 5;
        } else if (app.rpg_dialog_type == 3 && mw_quest_ready(&app.quest)) {
            s32 gold = mw_quest_gold_reward(&app.quest);
            s32 xp = mw_quest_xp_reward(&app.quest);

            if (mw_quest_turn_in(&app.quest)) {
                app.rpg.gold += gold;
                mw_rpg_add_xp(&app.rpg, xp);
                app.stream_msg = 170;
                app.stream_msg_kind = 34;
                app.rpg_dialog_note = 6;
                mw_audio_play(MW_SFX_LEVEL);
            }
        } else if (app.rpg_dialog_type == 3 && !mw_quest_done(&app.quest)) {
            if (mw_quest_accept(&app.quest,
                                app.tick * 2654435761u + 19u)) {
                app.stream_msg = 170;
                app.stream_msg_kind = 33;
                app.rpg_dialog_note = 3;
                mw_audio_play(MW_SFX_MAGIC);
            }
        } else {
            app.rpg_dialog_page++;
            app.rpg_dialog_note = 0;
        }
    }
    if (action_pressed(in, MW_ACT_OPT2) || buy) {
        if (mw_rpg_buy_potion(&app.rpg)) {
            app.rpg_dialog_note = 2;
            mw_audio_play(MW_SFX_POTION);
        } else {
            app.rpg_dialog_note = 1;
        }
    }
    if (action_pressed(in, MW_ACT_OPT3) || bye) {
        app.rpg_dialog = 0;
        app.rpg_dialog_note = 0;
    }
}

static void stream_inventory_input(const mw_input *in)
{
    int use = ui_clicked(in, 52, 142, 68, 16);
    int heal = ui_clicked(in, 124, 142, 68, 16);
    int close = ui_clicked(in, 196, 142, 64, 16);

    if (action_pressed(in, MW_ACT_INVENTORY) || close) {
        app.rpg_inventory = 0;
        return;
    }
    if (action_pressed(in, MW_ACT_USE) || use) {
        if (mw_rpg_use_potion(&app.rpg)) {
            app.stream_msg = 110;
            app.stream_msg_kind = 18;
            mw_audio_play(MW_SFX_POTION);
        } else {
            app.stream_msg = 110;
            app.stream_msg_kind = 19;
        }
    }
    if (action_pressed(in, MW_ACT_OPT1) || heal) {
        if (mw_rpg_cast_heal(&app.rpg)) {
            app.stream_msg = 110;
            app.stream_msg_kind = 37;
            mw_audio_play(MW_SFX_MAGIC);
        } else {
            app.stream_msg = 110;
            app.stream_msg_kind = 38;
        }
    }
}

static void stream_footsteps(const mw_input *in, fx dt)
{
    int moving;

    if (app.scene != 5 || app.freecam || app.rpg_inventory ||
        app.rpg_dialog || app.stream_map) {
        app.step_cd = 0;
        return;
    }

    moving = action_held(in, MW_ACT_FORWARD) ||
             action_held(in, MW_ACT_BACK) ||
             action_held(in, MW_ACT_LEFT) ||
             action_held(in, MW_ACT_RIGHT);
    if (!moving || app.splayer.airborne) {
        app.step_cd = 0;
        return;
    }
    if (app.step_cd > 0) {
        app.step_cd -= dt;
        return;
    }

    mw_audio_play(MW_SFX_STEP);
    app.step_cd = action_held(in, MW_ACT_RUN) ? FX(0.24) : FX(0.38);
}

static void stream_actions(const mw_input *in)
{
    fx ax = app.freecam ? app.cam.x : app.splayer.x;
    fx az = app.freecam ? app.cam.z : app.splayer.z;

    if (action_pressed(in, MW_ACT_INVENTORY)) {
        app.rpg_inventory = 1;
        app.stream_msg = 0;
        return;
    }

    if (action_pressed(in, MW_ACT_MAP))
        app.stream_map = !app.stream_map;

    if (action_pressed(in, MW_ACT_USE)) {
        if (mw_rpg_use_potion(&app.rpg)) {
            app.stream_msg = 110;
            app.stream_msg_kind = 18;
            mw_audio_play(MW_SFX_POTION);
        } else {
            app.stream_msg = 110;
            app.stream_msg_kind = 19;
        }
    }

    if (action_pressed(in, MW_ACT_MARK)) {
        if (mw_stream_add_mark(&app.stream, ax, az, 1)) {
            app.stream_msg = 110;
            app.stream_msg_kind = 5;
            mw_audio_play(MW_SFX_MAGIC);
        } else {
            app.stream_msg = 150;
            app.stream_msg_kind = 6;
        }
    }

    if (action_pressed(in, MW_ACT_INTERACT)) {
        int door = stream_town_door(ax, az);
        int k;

        if (stream_dungeon_door_near(ax, az)) {
            stream_enter_dungeon();
            return;
        }
        if (door >= 0) {
            stream_enter_interior(door);
            return;
        }

        {
            mw_worldpos wp = mw_stream_worldpos(&app.stream, ax, az);
            int npc = mw_town_npc_near(&app.town, wp, app.tick, FX(3.2));
            if (npc >= 0) {
                app.rpg.talks++;
                app.rpg_dialog = 1;
                app.rpg_dialog_type = app.town.npc[npc].kind & 3;
                app.rpg_dialog_seed = (u32)npc * 2654435761u + app.tick;
                app.rpg_dialog_page = 0;
                app.rpg_dialog_note = 0;
                app.stream_msg = 0;
                return;
            }
        }

        k = mw_stream_collect_item(&app.stream, ax, az);
        if (k > 0) {
            stream_loot_item(k - 1, ax, az);
        } else {
            k = mw_stream_talk_npc(&app.stream, ax, az);
            if (k > 0) {
                app.rpg.talks++;
                app.rpg_dialog = 1;
                app.rpg_dialog_type = k - 1;
                app.rpg_dialog_seed = stream_local_seed(ax, az);
                app.rpg_dialog_page = 0;
                app.rpg_dialog_note = 0;
                app.stream_msg = 0;
            } else {
                app.stream_msg = 110;
                app.stream_msg_kind = 9;
            }
        }
    }

    /* En la escena 5, F (TOGGLE_FLIGHT global) es el ataque cuerpo a cuerpo. */
    if (action_pressed(in, MW_ACT_TOGGLE_FLIGHT))
        stream_attack();

    if (action_pressed(in, MW_ACT_TRAVEL)) {
        fx tx, tz;

        if (mw_stream_fast_travel(&app.stream, ax, az, &tx, &tz)) {
            app.freecam = 0;
            app.splayer.x = tx;
            app.splayer.z = tz;
            app.splayer.y = mw_stream_height_at(&app.stream, tx, tz);
            if (app.splayer.y < MW_SEA_LEVEL)
                app.splayer.y = MW_SEA_LEVEL;
            app.splayer.vy = 0;
            app.splayer.airborne = 0;
            app.splayer.on_ground = 1;
            app.cam.custom = 0;
            app.cam.space = 0;
            app.cam.x = tx;
            app.cam.z = tz;
            app.cam.y = app.splayer.y + MW_EYE_HEIGHT;
            app.cam.pitch = 0;
            app.fly_x = tx;
            app.fly_y = app.cam.y;
            app.fly_z = tz;
            mw_stream_update(&app.stream, tx, tz);
            app.stream_msg = 150;
            app.stream_msg_kind = 10;
        } else {
            app.stream_msg = 150;
            app.stream_msg_kind = 11;
        }
    }

    if (action_pressed(in, MW_ACT_SAVE))
        stream_save_game();
    if (action_pressed(in, MW_ACT_LOAD))
        stream_load_game();
}

static const char *stream_msg_text(int kind)
{
    switch (kind) {
    case 1:  return "PARTIDA GUARDADA";
    case 2:  return "PARTIDA CARGADA";
    case 3:  return "ERROR AL GUARDAR";
    case 4:  return "ERROR AL CARGAR";
    case 5:  return "BALIZA COLOCADA";
    case 6:  return "SIN HUECO PARA BALIZAS";
    case 7:  return "OBJETO RECOGIDO";
    case 8:  return "HABITANTE SALUDADO";
    case 9:  return "NADA AL ALCANCE";
    case 10: return "VIAJE RAPIDO A BALIZA";
    case 11: return "NO HAY BALIZAS";
    case 12: return "OBJETO RECOGIDO";
    case 13: return "TE ATACAN";
    case 14: return "HAS CAIDO. DESPIERTAS EN UNA BALIZA";
    case 15: return "ENEMIGO DERROTADO";
    case 16: return "SUBISTE DE NIVEL";
    case 17: return "SIN ALIENTO";
    case 18: return "POCION USADA";
    case 19: return "NO TIENES POCIONES";
    case 20: return "ENTRAS EN EL EDIFICIO";
    case 21: return "SALES AL EXTERIOR";
    case 22: return "ENTRAS EN LA MAZMORRA";
    case 23: return "SALES DE LA MAZMORRA";
    case 24: return "COFRE SAQUEADO";
    case 25: return "SONIDO ACTIVADO";
    case 26: return "SONIDO SILENCIADO";
    case 27: return "LLAVE RECOGIDA";
    case 28: return "PUERTA ABIERTA";
    case 29: return "PUERTA CERRADA: NECESITAS UNA LLAVE";
    case 30: return "TRAMPA DE PINCHOS";
    case 31: return "JEFE DERROTADO. VUELVE CON EL ANCIANO";
    case 32: return "GOLPE AL JEFE";
    case 33: return "MISION ACEPTADA";
    case 34: return "RECOMPENSA DE MISION";
    case 35: return "DESCIENDES A LA CRIPTA";
    case 36: return "SUBES A LA PLANTA SUPERIOR";
    case 37: return "CURACION";
    case 38: return "SIN MANA O VIDA LLENA";
    default: return "";
    }
}

/* Automapa de chunks alrededor del jugador (estilo Daggerfall). */
static void stream_map_draw(void)
{
    fx wx = app.freecam ? app.cam.x : app.splayer.x;
    fx wz = app.freecam ? app.cam.z : app.splayer.z;

    mw_app_map_draw(&app.stream, wx, wz, app.town_ready, &app.town);
}

static void stream_dialog_draw(void)
{
    mw_app_modal_dialog_draw(app.mouse_x, app.mouse_y, app.rpg_dialog_type,
                             app.rpg_dialog_seed, app.rpg_dialog_page,
                             app.rpg_dialog_note, &app.rpg, &app.quest);
}

static void stream_inventory_draw(void)
{
    mw_app_modal_inventory_draw(app.mouse_x, app.mouse_y, &app.rpg);
}

static void stream_quest_draw(void)
{
    mw_app_modal_quest_draw(app.mouse_x, app.mouse_y, &app.quest, dun()->built);
}

static void stream_bars_draw(void)
{
    mw_app_ui_bars(app.rpg.hp, app.rpg.hp_max,
                   app.rpg.stamina, app.rpg.stamina_max);
}
#endif /* MW_ENABLE_SCENE_STREAM */

/* ------------------------------------------------------------------------- */
/* Modelos MDL3 (escena 3)                                                   */
/* ------------------------------------------------------------------------- */
static const char *const k_asset_roots[] = {
    "", "../", "../../", "build/", "../build/", "build/dos/", "../build/dos/", 0
};

static int model_try_load(mw_model_asset *out, mw_arena *arena, const char *rel)
{
    char buf[320];
    int i;

    for (i = 0; k_asset_roots[i]; ++i) {
        size_t save = arena->used;
        snprintf(buf, sizeof(buf), "%s%s", k_asset_roots[i], rel);
        if (mw_model_load_file(out, arena, buf))
            return 1;
        arena->used = save;
    }
    return 0;
}

#if !MW_PLATFORM_LOW_MEM
static const struct {
    int slot;
    const char *path;
} k_model_textures[] = {
    { MW_TEX_TROOPER,            "assets/models/trooper/trooper.mwtex" },
    { MW_TEX_AMBULANCE_FLASHERS, "assets/models/br_ambulance/br_flashers.mwtex" },
    { MW_TEX_AMBULANCE_TIRES,    "assets/models/br_ambulance/br_ambutires.mwtex" },
    { MW_TEX_AMBULANCE_BODY2,    "assets/models/br_ambulance/br_ambulance2.mwtex" },
    { MW_TEX_AMBULANCE_BODY1,    "assets/models/br_ambulance/br_ambulance1.mwtex" },
    { MW_TEX_AMBULANCE_WINDOWS,  "assets/models/br_ambulance/br_ambuwindows.mwtex" }
};

static void load_model_textures(void)
{
    int i, r;

    for (i = 0; i < MW_ARRAY_LEN(k_model_textures); ++i) {
        if (mw_texture_ready(k_model_textures[i].slot))
            continue;
        for (r = 0; k_asset_roots[r]; ++r) {
            char buf[320];
            snprintf(buf, sizeof(buf), "%s%s", k_asset_roots[r],
                     k_model_textures[i].path);
            if (mw_texture_load_mwtex(k_model_textures[i].slot, buf))
                break;
        }
    }
}
#endif

static const struct {
    const char *path;
    const char *label;
} k_gallery_models[] = {
    { "assets/models/demo.mdl", "DEMO.MDL" },
#if !MW_PLATFORM_LOW_MEM
    { "assets/models/trooper/trooper.mdl", "TROOPER.MDL" },
    { "assets/models/br_ambulance/br_ambulance.mdl", "BR_AMBULANCE.MDL" }
#endif
};

int mw_app_load_model(const char *path)
{
    mw_model_asset asset;

    mw_arena_reset(&app.model_arena);
    app.model_count = 0;
    app.model_custom = 1;
    app.model_ready = 0;
    app.model_yaw = 0;
    app.model_time = 0;
    app.world_ready = 0;
#if MW_ENABLE_SCENE_LIVING
    app.living.ready = 0;
#endif
    if (!path)
        return 0;

    if (model_try_load(&asset, &app.model_arena, path)) {
        app.models[0].asset = asset;
        app.models[0].label = path;
        app.models[0].ready = 1;
        app.model_count = 1;
        app.model_ready = 1;
        return 1;
    }
    return 0;
}

static void load_gallery_models(void)
{
    int i;

    mw_arena_reset(&app.model_arena);
    app.model_count = 0;
    app.model_custom = 0;
    app.model_ready = 0;
    app.model_yaw = 0;
    app.model_time = 0;

#if !MW_PLATFORM_LOW_MEM
    load_model_textures();
#endif

    for (i = 0; i < MW_ARRAY_LEN(k_gallery_models) &&
                app.model_count < MW_MODEL_SLOTS; ++i) {
        mw_model_asset asset;
        int ok = model_try_load(&asset, &app.model_arena,
                                k_gallery_models[i].path);
        if (!ok && i == 0) {
            /* En MS-DOS el modelo de la demo se distribuye como DEMO.MDL. */
            static const char *const aliases[] = {
                "DEMO.MDL", "build/DEMO.MDL", "build/dos/DEMO.MDL", 0
            };
            int a;
            for (a = 0; aliases[a] && !ok; ++a) {
                size_t save = app.model_arena.used;
                ok = mw_model_load_file(&asset, &app.model_arena, aliases[a]);
                if (!ok)
                    app.model_arena.used = save;
            }
        }
        if (ok) {
            int s = app.model_count++;
            app.models[s].asset = asset;
            app.models[s].label = k_gallery_models[i].label;
            app.models[s].ready = 1;
        }
    }
    app.model_ready = app.model_count > 0;
}

static void load_world_models(void)
{
#if MW_ENABLE_SCENE_LIVING
    static const char *const paths[4] = {
        "assets/models/world/house.mdl",
        "assets/models/world/car.mdl",
        "assets/models/world/plane.mdl",
        "assets/models/world/boat.mdl"
    };
    int i;

    app.world_ready = 0;
    for (i = 0; i < 4; ++i)
        app.world_models[i].hdr = MW_NULL;
    for (i = 0; i < 4; ++i)
        model_try_load(&app.world_models[i], &app.model_arena, paths[i]);

    mw_living_init(&app.living);
    app.living.house = app.world_models[0].hdr ? &app.world_models[0] : MW_NULL;
    app.living.car = app.world_models[1].hdr ? &app.world_models[1] : MW_NULL;
    app.living.plane = app.world_models[2].hdr ? &app.world_models[2] : MW_NULL;
    app.living.boat = app.world_models[3].hdr ? &app.world_models[3] : MW_NULL;
    app.living.person = app.model_count > 1 ? &app.models[1].asset : MW_NULL;
    app.living.van = app.model_count > 2 ? &app.models[2].asset : MW_NULL;
    app.living.ready = (app.living.house || app.living.car ||
                        app.living.person || app.living.boat);
    app.world_ready = app.living.ready;
#else
    app.world_ready = 0;
#endif
}

static void model_floor(void){
    const int half = 7;
    const fx cell = FX(3);
    int gx, gz;

    for (gz = -half; gz < half; ++gz) {
        for (gx = -half; gx < half; ++gx) {
            fx x0 = (fx)gx * cell;
            fx z0 = (fx)gz * cell;
            fx x1 = x0 + cell;
            fx z1 = z0 + cell;
            fx u0 = (fx)(((gx + half) * 64) << 16);
            fx v0 = (fx)(((gz + half) * 64) << 16);
            fx u1 = u0 + (fx)(64 << 16);
            fx v1 = v0 + (fx)(64 << 16);
            u8 sh = (u8)(7 + ((gx + gz) & 1));
            mw_vertex a, b, c, d;

            a.x = x0; a.y = 0; a.z = z0;
            b.x = x0; b.y = 0; b.z = z1;
            c.x = x1; c.y = 0; c.z = z1;
            d.x = x1; d.y = 0; d.z = z0;

            a.u = u0; a.v = v0;
            b.u = u0; b.v = v1;
            c.u = u1; c.v = v1;
            d.u = u1; d.v = v0;

            a.shade = b.shade = c.shade = d.shade = sh;
            a.fog = b.fog = c.fog = d.fog = 0;

            mw_render_tri(&a, &b, &c, MW_TEX_FLOOR);
            mw_render_tri(&a, &c, &d, MW_TEX_FLOOR);
        }
    }
}

static void model_render(void)
{
    fx width[MW_MODEL_SLOTS];
    fx scale[MW_MODEL_SLOTS];
    fx mnx[MW_MODEL_SLOTS], mny[MW_MODEL_SLOTS], mnz[MW_MODEL_SLOTS];
    fx mxx[MW_MODEL_SLOTS], mxz[MW_MODEL_SLOTS];
    fx total_w = 0, gap = FX(1.4);
    fx cursor;
    int i, count = app.model_count;

    if (count <= 0)
        return;
    if (count > MW_MODEL_SLOTS)
        count = MW_MODEL_SLOTS;

    model_floor();

    /* Primera pasada: bounds, escala y anchura de cada modelo. */
    for (i = 0; i < count; ++i) {
        mw_vec3 mn, mx;
        fx w, h, d, maxdim, sc = FX_ONE;

        mw_model_bounds(&app.models[i].asset, 0, FX_ONE, &mn, &mx);
        mnx[i] = mn.x; mny[i] = mn.y; mnz[i] = mn.z;
        mxx[i] = mx.x; mxz[i] = mx.z;

        w = mx.x - mn.x;
        h = mx.y - mn.y;
        d = mx.z - mn.z;
        maxdim = w > h ? w : h;
        if (d > maxdim) maxdim = d;
        /* Galeria: altura comun; los vehiculos conservan su proporcion. */
        if (h > FX(0.2))
            sc = fx_div(FX(2.2), h);
        if (maxdim > 0 && fx_mul(maxdim, sc) > FX(6.5))
            sc = fx_div(FX(6.5), maxdim);
        if (sc < FX(0.05))
            sc = FX(0.05);
        scale[i] = sc;

        width[i] = fx_mul(w, sc);
        if (width[i] < FX(1.0))
            width[i] = FX(1.0);
        total_w += width[i];
    }
    if (count > 1)
        total_w += fx_mul(gap, fx_from_int(count - 1));

    cursor = -(total_w / 2);
    for (i = 0; i < count; ++i) {
        const mw_model_asset *m = &app.models[i].asset;
        mw_model_pose pose;
        fx cx_local = (mnx[i] + mxx[i]) / 2;
        fx cz_local = (mnz[i] + mxz[i]) / 2;
        fx center_x = cursor + width[i] / 2;
        fx sc = scale[i];
        int frames = mw_model_frame_count(m);
        int frame = 0;

        if (frames > 1) {
            int f = fx_to_int(fx_mul(app.model_time, FX(8)));
            if (f < 0) f = 0;
            frame = (f + i * 3) % frames;
        }

        pose.pos.x = center_x - fx_mul(cx_local, sc);
        pose.pos.y = -fx_mul(mny[i], sc);
        pose.pos.z = -fx_mul(cz_local, sc);
        pose.yaw = fx_angle_norm(app.model_yaw + i * 512 + MW_HALF_TURN);
        pose.pitch = 0;
        pose.roll = 0;
        pose.scale = sc;

        mw_model_draw(m, frame, &pose, 15, 0, -1);
        cursor += width[i] + gap;
    }
}

/* ------------------------------------------------------------------------- */
/* Inicializacion                                                            */
/* ------------------------------------------------------------------------- */
#ifdef MW_DOS_TRACE
static void wtrace(const char *m)
{
    FILE *f = fopen("PROGRESS.TXT", "ab");
    if (f) { fprintf(f, "%s\n", m); fclose(f); }
}
#else
#define wtrace(m) ((void)0)
#endif

int mw_app_init(void)
{
    wtrace("init: memset");
    memset(&app, 0, sizeof(app));

    wtrace("init: trig");
    fx_trig_init();
    wtrace("init: palette");
    mw_palette_init();
    wtrace("init: textures");
    mw_textures_init();
    wtrace("init: render");
    mw_render_init();

    wtrace("init: world");
    mw_world_generate(&app.world, 20261211u);
    wtrace("init: rpg");
    mw_rpg_init(&app.rpg);
    mw_quest_init(&app.quest);
    wtrace("init: portals");
    mw_portal_world_build_demo(&app.portals);

    wtrace("init: ents");
    mw_entity_pool_init(&app.ents);
    spawn_props();

    wtrace("init: model");
    mw_arena_init(&app.model_arena, app.model_mem, sizeof(app.model_mem));
    load_gallery_models();
    load_world_models();

    wtrace("init: spawn");
    {
        fx sx, sz;
        find_spawn(&sx, &sz);
        mw_player_spawn(&app.player, &app.world, sx, sz);
    }

    app.scene = 0;
    app.fps = 60;
    app.cam.x = app.player.x;
    app.cam.y = app.player.y + MW_EYE_HEIGHT;
    app.cam.z = app.player.z;
    app.cam.yaw = 512;
    app.cam.pitch = 0;
    app.cam.focal = FX(MW_FOCAL);

    app.fly_x = app.cam.x;
    app.fly_y = app.cam.y;
    app.fly_z = app.cam.z;

    wtrace("init: done");
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Actualizacion                                                             */
/* ------------------------------------------------------------------------- */
static void update_look(const mw_input *in, fx dt)
{
    fx turn = fx_mul(FX(MW_TURN_SPEED), dt);
    fx look = fx_mul(FX(MW_LOOK_SPEED), dt);
    int t = fx_to_int(turn);
    int l = fx_to_int(look);

    /* En el planeta (escena 2) y en el cubo-esfera a pie (escena 6) la
     * camara 3D gestiona ella misma el giro; aqui solo se inclina. */
    if (app.scene != 2 && !(app.scene == 6 && !app.freecam)) {
        if (action_held(in, MW_ACT_TURN_L)) app.cam.yaw -= t;
        if (action_held(in, MW_ACT_TURN_R)) app.cam.yaw += t;
    }
    if (app.scene == 6 && !app.freecam)
        return;
    if (action_held(in, MW_ACT_LOOK_UP)) app.cam.pitch += l;
    if (action_held(in, MW_ACT_LOOK_DOWN)) app.cam.pitch -= l;

    app.cam.yaw = fx_angle_norm(app.cam.yaw);
    if (app.cam.pitch > 800) app.cam.pitch = 800;
    if (app.cam.pitch < -800) app.cam.pitch = -800;
}

static void update_fly(const mw_input *in, fx dt, int clamp_room)
{
    fx fwd = 0, str = 0, vert = 0;
    fx speed = (action_held(in, MW_ACT_RUN)) ? MW_FLY_SPEED * 2 : MW_FLY_SPEED;
    fx step = fx_mul(speed, dt);
    fx sy, cy;

    if (action_held(in, MW_ACT_FORWARD)) fwd += FX_ONE;
    if (action_held(in, MW_ACT_BACK))    fwd -= FX_ONE;
    if (action_held(in, MW_ACT_RIGHT))   str += FX_ONE;
    if (action_held(in, MW_ACT_LEFT))    str -= FX_ONE;
    if (action_held(in, MW_ACT_UP))      vert += FX_ONE;
    if (action_held(in, MW_ACT_DOWN))    vert -= FX_ONE;

    {
        int axes = (fwd != 0) + (str != 0) + (vert != 0);
        if (axes > 1)
            step = fx_mul(step, axes == 2 ? FX(0.7071) : FX(0.5773));
    }

    sy = fx_sin(app.cam.yaw);
    cy = fx_cos(app.cam.yaw);

    app.fly_x += fx_mul(step, fx_mul(sy, fwd) + fx_mul(cy, str));
    app.fly_z += fx_mul(step, fx_mul(cy, fwd) - fx_mul(sy, str));
    app.fly_y += fx_mul(step, vert);

    if (clamp_room) {
        if (app.fly_x < FX(-9.5)) app.fly_x = FX(-9.5);
        if (app.fly_x > FX(9.5))  app.fly_x = FX(9.5);
        if (app.fly_z < FX(-5.5)) app.fly_z = FX(-5.5);
        if (app.fly_z > FX(17.5)) app.fly_z = FX(17.5);
        if (app.fly_y < FX(0.5))  app.fly_y = FX(0.5);
        if (app.fly_y > FX(4.5))  app.fly_y = FX(4.5);
    }
}

#if MW_ENABLE_SCENE_ARCHI
static void ensure_archi(void)
{
    if (app.archi_ready)
        return;
    mw_archi_init(&app.archi, g_seed_override ? g_seed_override : 0x1B0A7E52u);
    app.archi_ready = 1;
}
#endif

static void planet_actors_init(const mw_planet *p);

static void ensure_planet(void)
{
    if (app.planet_ready)
        return;
    mw_system_init(&app.system);
    if (g_seed_override) {
        int i;
        for (i = 0; i < MW_SYSTEM_PLANETS; ++i) {
            mw_planet *pl = &app.system.planets[i];
            fx radius = pl->radius;
            mw_planet_init(pl, radius, g_seed_override + (u32)i * 7919u);
            pl->body_id = (u8)i;
        }
        mw_planet_cache_clear();
    }
    mw_planet_player_spawn(&app.pplayer, mw_system_active(&app.system));
    app.planet_ready = 1;
    planet_actors_init(mw_system_active(&app.system));
}

/* ------------------------------------------------------------------------- */
/* Actores del planeta: trooper (avatar) y ambulancias autonomas (escena 2)   */
/* ------------------------------------------------------------------------- */
static mw_vec3 planet_dir_tangent(mw_vec3 up)
{
    mw_vec3 ref = mw_vec3_make(0, 0, FX_ONE);
    mw_vec3 t = mw_vec3_cross(up, ref);

    if (mw_vec3_length(t) < FX(0.1))
        t = mw_vec3_cross(up, mw_vec3_make(FX_ONE, 0, 0));
    return mw_vec3_normalize(t);
}

/* Radio de apoyo: terreno, o nivel del mar si el terreno queda debajo. */
static fx planet_ground_radius(const mw_planet *p, mw_vec3 dir)
{
    fx r = mw_planet_radius_at(p, dir);
    fx sea = p->radius + p->sea;

    return (r < sea) ? sea : r;
}

/* Gira un vector tangente alrededor de la normal local. */
static void planet_tangent_turn(mw_vec3 *v, mw_vec3 up, s32 angle)
{
    fx s = fx_sin(angle), c = fx_cos(angle);
    mw_vec3 right = mw_vec3_normalize(mw_vec3_cross(up, *v));

    *v = mw_vec3_normalize(mw_vec3_add(mw_vec3_scale(*v, c),
                                      mw_vec3_scale(right, s)));
}

/* Direccion a "angle" unidades de arco desde base, hacia tangent. */
static mw_vec3 planet_dir_offset(mw_vec3 base, mw_vec3 tangent, s32 angle)
{
    return mw_vec3_normalize(mw_vec3_add(mw_vec3_scale(base, fx_cos(angle)),
                                        mw_vec3_scale(tangent,
                                                      fx_sin(angle))));
}

static const mw_model_asset *model_trooper(void)
{
#if MW_PLATFORM_LOW_MEM
    return MW_NULL;
#else
    return app.model_count > 1 ? &app.models[1].asset : MW_NULL;
#endif
}

static const mw_model_asset *model_ambulance(void)
{
#if MW_PLATFORM_LOW_MEM
    return MW_NULL;
#else
    return app.model_count > 2 ? &app.models[2].asset : MW_NULL;
#endif
}

static void planet_actors_init(const mw_planet *p)
{
    int i;
    mw_vec3 tan;

    app.actors.ready = 1;
    app.actors.time = 0;
    app.actors.walk = 0;
    app.actors.last_traveled = app.pplayer.traveled;

    tan = planet_dir_tangent(p->spawn_dir);

    for (i = 0; i < MW_PLANET_AMBULANCES; ++i) {
        mw_planet_ambulance *a = &app.actors.ambulances[i];
        s32 ang = 55 + i * 780;
        int tries;

        /*
         * La primera arranca delante del trooper para que se vea desde el
         * inicio; el resto se reparte por la esfera.
         */
        for (tries = 0; tries < 64; ++tries) {
            a->up = planet_dir_offset(p->spawn_dir, tan, ang);
            if (!mw_planet_is_water(p, a->up))
                break;
            ang += 223;
        }

        a->heading = planet_dir_tangent(a->up);
        planet_tangent_turn(&a->heading, a->up, 500 + i * 640);
        a->pos = mw_vec3_add(p->center,
                    mw_vec3_scale(a->up, planet_ground_radius(p, a->up)));
        a->speed = FX(4.5) + fx_from_int(i);
        a->phase = fx_from_int(i * 37);
        a->anim = fx_from_int(i * 11);
    }
}

static void planet_actors_update(const mw_planet *p, fx dt)
{
    int i;

    if (!app.actors.ready || dt <= 0)
        return;
    if (!model_trooper() && !model_ambulance())
        return;     /* sin modelos (DOS/PS1) no hay nada que animar */
    app.actors.time += dt;

    /* Animacion de caminar del trooper ligada a la distancia recorrida. */
    {
        fx moved = app.pplayer.traveled - app.actors.last_traveled;
        if (moved > 0)
            app.actors.walk += fx_mul(moved, FX(7));
        else
            app.actors.walk = 0;
        app.actors.last_traveled = app.pplayer.traveled;
    }

    for (i = 0; i < MW_PLANET_AMBULANCES; ++i) {
        mw_planet_ambulance *a = &app.actors.ambulances[i];
        fx step = fx_mul(a->speed, dt);
        int tries;

        /* Zigzag suave para que no vayan en linea recta eterna. El tiempo
         * se convierte a unidades de angulo (4096/vuelta) para que el seno
         * oscile de verdad (~11 s por ciclo) en vez de quedar casi fijo. */
        {
            s32 wob = fx_to_int(fx_mul(
                fx_sin(fx_to_int(fx_mul(app.actors.time, FX(360))) + a->phase),
                fx_mul(dt, FX(160))));
            planet_tangent_turn(&a->heading, a->up, wob);
        }

        /* Evitar el mar y las laderas fuertes girando la direccion. */
        for (tries = 0; tries < 4; ++tries) {
            mw_vec3 np = mw_vec3_add(a->pos,
                                    mw_vec3_scale(a->heading, step));
            mw_vec3 nd = mw_vec3_normalize(mw_vec3_sub(np, p->center));
            fx h = mw_planet_height(p, nd);
            fx cur = mw_planet_height(p, a->up);

            if (!mw_planet_is_water(p, nd) && h - cur < FX(0.9))
                break;
            planet_tangent_turn(&a->heading, a->up, 700 + i * 97);
        }

        /* Avanzar sobre la esfera y transportar la direccion en paralelo. */
        {
            mw_vec3 np = mw_vec3_add(a->pos,
                                    mw_vec3_scale(a->heading, step));
            mw_vec3 nd = mw_vec3_normalize(mw_vec3_sub(np, p->center));
            fx d = mw_vec3_dot(a->heading, nd);

            a->up = nd;
            a->heading = mw_vec3_sub(a->heading, mw_vec3_scale(nd, d));
            if (mw_vec3_length(a->heading) < FX(0.1))
                a->heading = planet_dir_tangent(nd);
            a->heading = mw_vec3_normalize(a->heading);
            a->pos = mw_vec3_add(p->center,
                        mw_vec3_scale(nd, planet_ground_radius(p, nd)));
        }
        a->anim += dt;
    }
}

static u8 planet_fog_level(fx dist, fx fog_end)
{
    fx fog_start = fx_mul(fog_end, FX(0.2));
    fx t;

    if (dist <= fog_start)
        return 0;
    if (dist >= fog_end)
        return 15;
    t = fx_div(dist - fog_start, fog_end - fog_start);
    return (u8)fx_to_int(fx_mul(t, FX(15)));
}

/*
 * Camara en tercera persona sobre el hombro del trooper. Mira hacia delante
 * (no al modelo) para que el paisaje siga viendose; si una loma se cruza
 * entre el jugador y la camara, se acerca. La posicion final se reancla por
 * encima de la superficie del planeta.
 */
static int planet_point_below(const mw_planet *p, mw_vec3 point)
{
    mw_vec3 rel = mw_vec3_sub(point, p->center);
    fx len = mw_vec3_length(rel);

    if (len < FX(0.1))
        return 0;
    rel = mw_vec3_normalize(rel);
    return len < planet_ground_radius(p, rel) + FX(0.25);
}

static void planet_camera_third(const mw_planet *p)
{
    mw_vec3 up = app.pplayer.up;
    mw_vec3 hd = app.pplayer.heading;
    mw_vec3 right = mw_vec3_normalize(mw_vec3_cross(up, hd));
    fx sp = fx_sin(app.cam.pitch);
    fx height = FX(2.4);
    fx dist = FX(2.6);
    mw_vec3 head = mw_vec3_add(app.pplayer.pos, mw_vec3_scale(up, FX(1.4)));
    mw_vec3 target = mw_vec3_add(
        app.pplayer.pos,
        mw_vec3_add(mw_vec3_scale(up, FX(0.2) + fx_mul(sp, FX(3))),
                    mw_vec3_scale(hd, FX(3.0))));
    mw_vec3 off, eye;
    fx best = FX_ONE;
    int i;

    if (height < FX(0.9))
        height = FX(0.9);

    off = mw_vec3_add(mw_vec3_add(mw_vec3_scale(up, height),
                                 mw_vec3_scale(hd, -dist)),
                      mw_vec3_scale(right, FX(0.6)));

    for (i = 1; i <= 8; ++i) {
        fx t = fx_div(fx_from_int(i), fx_from_int(8));
        mw_vec3 sample = mw_vec3_add(head, mw_vec3_scale(off, t));

        if (planet_point_below(p, sample)) {
            best = fx_div(fx_from_int(i - 1), fx_from_int(8));
            break;
        }
    }
    if (best < FX(0.35))
        best = FX(0.35);
    eye = mw_vec3_add(head, mw_vec3_scale(off, best));

    /* No atravesar la superficie en la posicion final. */
    {
        mw_vec3 rel = mw_vec3_sub(eye, p->center);
        fx len = mw_vec3_length(rel);
        mw_vec3 dir;
        fx ground;

        if (len < FX(0.1)) {
            rel = up;
            len = FX(0.1);
        }
        dir = mw_vec3_normalize(rel);
        ground = planet_ground_radius(p, dir) + FX(0.7);
        if (len < ground)
            eye = mw_vec3_add(p->center, mw_vec3_scale(dir, ground));
    }

    {
        mw_vec3 look = mw_vec3_sub(target, eye);
        mw_vec3 fwd = mw_vec3_length(look) > FX(0.1)
                          ? mw_vec3_normalize(look)
                          : mw_vec3_add(hd, mw_vec3_scale(up,
                                            fx_mul(sp, FX(0.5))));

        mw_camera_set_basis(&app.cam, eye, fwd, up);
        app.cam.space = 1;
    }
}

/*
 * Dibuja un MDL3 apoyado en la superficie. front_x = 1 si el modelo mira
 * hacia su +X local (convencion Quake), 0 si mira hacia +Z.
 */
static void planet_model_draw(const mw_model_asset *m, int frame,
                              mw_vec3 surface, mw_vec3 up, mw_vec3 facing,
                              fx scale, u8 fog, int front_x)
{
    mw_vec3 mn, mx, right, fwd, pos;

    if (!m || !m->hdr)
        return;

    if (front_x) {
        right = mw_vec3_normalize(facing);
        fwd = mw_vec3_normalize(mw_vec3_cross(right, up));
    } else {
        fwd = mw_vec3_normalize(facing);
        right = mw_vec3_normalize(mw_vec3_cross(up, fwd));
    }

    mw_model_bounds(m, frame, FX_ONE, &mn, &mx);

    /* Pies (min Y) sobre la superficie y centro horizontal en el punto. */
    pos = mw_vec3_add(surface, mw_vec3_scale(up, -fx_mul(mn.y, scale)));
    pos = mw_vec3_sub(pos,
            mw_vec3_scale(right, fx_mul((mn.x + mx.x) / 2, scale)));
    pos = mw_vec3_sub(pos,
            mw_vec3_scale(fwd, fx_mul((mn.z + mx.z) / 2, scale)));

    mw_model_draw_basis(m, frame, pos, up, fwd, scale, 15, fog, -1);
}

static void planet_actors_render(const mw_planet *p)
{
    const mw_model_asset *tmodel = model_trooper();
    const mw_model_asset *amodel = model_ambulance();
    mw_vec3 campos = mw_vec3_make(app.cam.x, app.cam.y, app.cam.z);
    fx alt = mw_vec3_length(mw_vec3_sub(campos, p->center)) - p->radius;
    fx horizon, fog_end;
    int i;

    if (!app.actors.ready)
        return;
    if (alt < 0)
        alt = 0;
    if (alt > FX(35))
        return;     /* desde el espacio solo se ve el planeta */
    horizon = fx_sqrt(fx_mul(FX(2), fx_mul(p->radius, alt)) +
                      fx_mul(alt, alt));
    fog_end = fx_mul(horizon, FX(1.05)) + FX(3);

    if (tmodel) {
        int frames = mw_model_frame_count(tmodel);
        int frame = (frames > 1 && app.actors.walk > 0)
                        ? fx_to_int(app.actors.walk) % frames : 0;
        fx dist = mw_vec3_length(mw_vec3_sub(app.pplayer.pos, campos));

        planet_model_draw(tmodel, frame, app.pplayer.pos, app.pplayer.up,
                          app.pplayer.heading, MW_TROOPER_SCALE,
                          planet_fog_level(dist, fog_end), 1);
    }

    if (amodel) {
        int frames = mw_model_frame_count(amodel);
        for (i = 0; i < MW_PLANET_AMBULANCES; ++i) {
            const mw_planet_ambulance *a = &app.actors.ambulances[i];
            fx dist = mw_vec3_length(mw_vec3_sub(a->pos, campos));
            int frame = 0;

            if (dist > fog_end + FX(2))
                continue;
            if (frames > 1)
                frame = fx_to_int(fx_mul(a->anim, FX(10))) % frames;
            planet_model_draw(amodel, frame, a->pos, a->up, a->heading,
                              MW_AMBULANCE_SCALE,
                              planet_fog_level(dist, fog_end), 1);
        }
    }
}

/* ------------------------------------------------------------------------- */
/* Vuelo libre y aterrizaje                                                  */
/* ------------------------------------------------------------------------- */
static mw_vec3 flight_tangent(mw_vec3 up, mw_vec3 dir)
{
    mw_vec3 t = mw_vec3_sub(dir, mw_vec3_scale(up, mw_vec3_dot(dir, up)));

    if (mw_vec3_length(t) < FX(0.1)) {
        t = mw_vec3_cross(up, mw_vec3_make(0, 0, FX_ONE));
        if (mw_vec3_length(t) < FX(0.1))
            t = mw_vec3_cross(up, mw_vec3_make(FX_ONE, 0, 0));
    }
    return mw_vec3_normalize(t);
}

/*
 * Devuelve el planeta mas cercano a pos y la altura sobre su superficie.
 * gap = |pos-center| - radio_superficie(dir).
 */
static int flight_nearest(mw_vec3 pos, int *idx, fx *gap_out, mw_vec3 *dir_out)
{
    int i, best = -1;
    fx best_gap = FX(10000);
    mw_vec3 best_dir = mw_vec3_make(0, 0, FX_ONE);

    for (i = 0; i < MW_SYSTEM_PLANETS; ++i) {
        const mw_planet *p = &app.system.planets[i];
        mw_vec3 rel = mw_vec3_sub(pos, p->center);
        fx len = mw_vec3_length(rel);
        mw_vec3 dir;
        fx r, gap;

        if (len < FX(0.1))
            continue;
        dir = mw_vec3_normalize(rel);
        r = mw_planet_radius_at(p, dir);
        gap = len - r;
        if (gap < best_gap) {
            best_gap = gap;
            best = i;
            best_dir = dir;
        }
    }

    if (idx) *idx = best;
    if (gap_out) *gap_out = best_gap;
    if (dir_out) *dir_out = best_dir;
    return best;
}

static void ship_yaw(s32 ang)
{
    fx c = fx_cos(ang), s = fx_sin(ang);
    mw_vec3 right = mw_vec3_normalize(mw_vec3_cross(app.ship_up, app.ship_fwd));
    mw_vec3 f = mw_vec3_add(mw_vec3_scale(app.ship_fwd, c),
                            mw_vec3_scale(right, s));

    app.ship_fwd = mw_vec3_normalize(f);
    right = mw_vec3_normalize(mw_vec3_cross(app.ship_up, app.ship_fwd));
    app.ship_up = mw_vec3_normalize(mw_vec3_cross(app.ship_fwd, right));
}

static void ship_pitch(s32 ang)
{
    fx c = fx_cos(ang), s = fx_sin(ang);
    mw_vec3 f = app.ship_fwd;
    mw_vec3 u = app.ship_up;
    mw_vec3 right;

    app.ship_fwd = mw_vec3_normalize(
        mw_vec3_add(mw_vec3_scale(f, c), mw_vec3_scale(u, s)));
    app.ship_up = mw_vec3_normalize(
        mw_vec3_sub(mw_vec3_scale(u, c), mw_vec3_scale(f, s)));
    right = mw_vec3_normalize(mw_vec3_cross(app.ship_up, app.ship_fwd));
    app.ship_up = mw_vec3_normalize(mw_vec3_cross(app.ship_fwd, right));
}

void mw_app_enter_flight(void)
{
    mw_vec3 base, up, fwd;
    fx lift;

    if (!app.planet_ready)
        ensure_planet();
    if (app.scene != 2 || app.flying || app.landing)
        return;

    /* Despegar desde el trooper, no desde la camara en tercera persona. */
    up = app.pplayer.up;
    fwd = app.pplayer.heading;
    base = app.pplayer.pos;
    lift = MW_EYE_HEIGHT + FX(6);

    app.ship_up = mw_vec3_normalize(up);
    app.ship_fwd = mw_vec3_normalize(fwd);
    app.ship_pos = mw_vec3_add(base, mw_vec3_scale(app.ship_up, lift));

    app.flying = 1;
    app.landing = 0;
    app.landing_t = 0;
    app.near_planet = -1;
    app.near_gap = FX(10000);
    app.flight_msg = 0;
    app.flight_msg_kind = 0;
    app.flight_speed = MW_FLIGHT_SPEED;

    mw_camera_set_basis(&app.cam, app.ship_pos, app.ship_fwd, app.ship_up);
    app.cam.space = 1;
}

int mw_app_start_landing(void)
{
    int idx;
    fx gap;
    mw_vec3 dir;

    if (!app.flying || app.landing)
        return 0;

    flight_nearest(app.ship_pos, &idx, &gap, &dir);
    if (idx < 0 || gap > MW_LANDING_RANGE) {
        app.flight_msg = 150;
        app.flight_msg_kind = 1;
        return 0;
    }

    {
        const mw_planet *p = &app.system.planets[idx];
        fx h = mw_planet_height(p, dir);
        mw_vec3 surface = mw_vec3_add(p->center,
                            mw_vec3_scale(dir, p->radius + h));
        mw_vec3 up = dir;

        app.l_from_pos = app.ship_pos;
        app.l_from_up = app.ship_up;
        app.l_from_fwd = app.ship_fwd;
        app.l_to_pos = mw_vec3_add(surface,
                                   mw_vec3_scale(up, MW_EYE_HEIGHT));
        app.l_to_up = up;
        app.l_to_fwd = flight_tangent(up, app.ship_fwd);

        app.landing_planet = idx;
        app.landing = 1;
        app.landing_t = 0;
        app.flight_msg = 0;
    }
    return 1;
}

static void finish_landing(void)
{
    mw_planet *p;

    mw_system_set_active(&app.system, app.landing_planet);
    p = mw_system_active(&app.system);
    mw_planet_player_place(&app.pplayer, p, app.l_to_up, app.l_to_fwd);
    planet_actors_init(p);

    app.flying = 0;
    app.landing = 0;
    app.landing_t = 0;
    app.cam.pitch = 0;
    app.flight_msg = 160;
    app.flight_msg_kind = 2;

    {
        mw_vec3 up = app.pplayer.up;
        mw_vec3 fwd = app.pplayer.heading;
        mw_vec3 eye = mw_vec3_add(app.pplayer.pos,
                                  mw_vec3_scale(up, MW_EYE_HEIGHT));
        mw_camera_set_basis(&app.cam, eye, fwd, up);
        app.cam.space = 1;
    }
}

static void update_landing(fx dt)
{
    fx t = app.landing_t + fx_div(dt, MW_LANDING_TIME);
    fx t2, sm;

    if (t > FX_ONE)
        t = FX_ONE;
    app.landing_t = t;

    t2 = fx_mul(t, t);
    sm = fx_mul(t2, (fx)(FX(3) - 2 * t));

    {
        mw_vec3 pos = mw_vec3_lerp(app.l_from_pos, app.l_to_pos, sm);
        mw_vec3 up = mw_vec3_normalize(mw_vec3_lerp(app.l_from_up,
                                                    app.l_to_up, sm));
        mw_vec3 fwd = mw_vec3_normalize(mw_vec3_lerp(app.l_from_fwd,
                                                     app.l_to_fwd, sm));
        mw_camera_set_basis(&app.cam, pos, fwd, up);
        app.cam.space = 1;
    }

    if (app.landing_t >= FX_ONE)
        finish_landing();
}

static void update_flight(const mw_input *in, fx dt)
{
    fx turn = fx_mul(FX(MW_FLIGHT_TURN), dt);
    fx look = fx_mul(FX(MW_FLIGHT_LOOK), dt);
    int t = fx_to_int(turn);
    int l = fx_to_int(look);
    fx fwd = 0, str = 0, vert = 0;
    fx speed, step;
    int axes;
    int i;
    mw_vec3 right;

    if (in->held & ((u32)1 << MW_ACT_TURN_L)) ship_yaw(-t);
    if (in->held & ((u32)1 << MW_ACT_TURN_R)) ship_yaw(t);
    if (in->held & ((u32)1 << MW_ACT_LOOK_UP)) ship_pitch(l);
    if (in->held & ((u32)1 << MW_ACT_LOOK_DOWN)) ship_pitch(-l);

    if (in->held & ((u32)1 << MW_ACT_FORWARD)) fwd += FX_ONE;
    if (in->held & ((u32)1 << MW_ACT_BACK))    fwd -= FX_ONE;
    if (in->held & ((u32)1 << MW_ACT_RIGHT))   str += FX_ONE;
    if (in->held & ((u32)1 << MW_ACT_LEFT))    str -= FX_ONE;
    if (in->held & ((u32)1 << MW_ACT_UP))      vert += FX_ONE;
    if (in->held & ((u32)1 << MW_ACT_DOWN))    vert -= FX_ONE;

    speed = (in->held & ((u32)1 << MW_ACT_RUN)) ? MW_FLIGHT_BOOST
                                                : MW_FLIGHT_SPEED;
    step = fx_mul(speed, dt);

    axes = (fwd != 0) + (str != 0) + (vert != 0);
    if (axes > 1)
        step = fx_mul(step, axes == 2 ? FX(0.7071) : FX(0.5773));

    right = mw_vec3_normalize(mw_vec3_cross(app.ship_up, app.ship_fwd));

    app.ship_pos = mw_vec3_add(app.ship_pos,
        mw_vec3_add(mw_vec3_scale(app.ship_fwd, fx_mul(fwd, step)),
        mw_vec3_add(mw_vec3_scale(right, fx_mul(str, step)),
                    mw_vec3_scale(app.ship_up, fx_mul(vert, step)))));

    /* Colision esferica: no atravesar la superficie. */
    for (i = 0; i < MW_SYSTEM_PLANETS; ++i) {
        const mw_planet *p = &app.system.planets[i];
        mw_vec3 rel = mw_vec3_sub(app.ship_pos, p->center);
        fx len = mw_vec3_length(rel);
        if (len < FX(0.1))
            continue;
        {
            mw_vec3 dir = mw_vec3_normalize(rel);
            fx r = mw_planet_radius_at(p, dir);
            if (len < r + FX(0.8))
                app.ship_pos = mw_vec3_add(p->center,
                                  mw_vec3_scale(dir, r + FX(0.8)));
        }
    }

    flight_nearest(app.ship_pos, &app.near_planet, &app.near_gap, MW_NULL);
    app.flight_speed = speed;

    mw_camera_set_basis(&app.cam, app.ship_pos, app.ship_fwd, app.ship_up);
    app.cam.space = 1;
}

int mw_app_is_flying(void)
{
    return app.flying;
}

int mw_app_is_landing(void)
{
    return app.landing;
}

void mw_app_frame(const mw_input *in, fx dt, u32 tick)
{
    int inst;

    app.mouse_x = in->mouse_x;
    app.mouse_y = in->mouse_y;

    if (dt <= 0)
        dt = FX_ONE / 60;
    if (dt > FX(0.2))
        dt = FX(0.2);

    inst = fx_to_int(fx_div(FX_ONE, dt));
    if (inst < 0) inst = 0;
    if (inst > 999) inst = 999;
    app.fps = (app.fps * 7 + inst) / 8;

    if (action_pressed(in, MW_ACT_QUIT)) {
        if (app.scene == 5 && !app.freecam) {
            if (app.rpg_dialog || app.rpg_inventory ||
                app.stream_map || app.quest_log) {
                app.rpg_dialog = 0;
                app.rpg_inventory = 0;
                app.stream_map = 0;
                app.quest_log = 0;
            } else {
                app.paused = !app.paused;
            }
        } else {
            app.quit = 1;
        }
    }

    if (action_pressed(in, MW_ACT_MUTE)) {
        int muted = mw_audio_toggle_mute();
        app.stream_msg = 100;
        app.stream_msg_kind = muted ? 26 : 25;
    }

    if (app.paused) {
#if MW_ENABLE_SCENE_STREAM
        pause_input(in);
        if (app.paused || app.quit)
            return;
#else
        app.paused = 0;
#endif
    }

    app.tick = tick;

    if (action_pressed(in, MW_ACT_DEBUG)) {
        app.freecam = !app.freecam;
        if (app.freecam) {
            app.fly_x = app.cam.x;
            app.fly_y = app.cam.y;
            app.fly_z = app.cam.z;
        }
    }

    if (action_pressed(in, MW_ACT_TOGGLE_SCENE)) {
        app.scene = (app.scene + 1) % MW_SCENE_COUNT;
        if (app.scene == 1) {
            app.fly_x = g_map_custom ? g_map_x : FX(-5);
            app.fly_y = g_map_custom ? g_map_y : FX(1.7);
            app.fly_z = g_map_custom ? g_map_z : 0;
            app.cam.yaw = g_map_custom ? g_map_yaw : 1024;     /* mirar +X, hacia el portal */
            app.cam.pitch = 0;
        } else if (app.scene == 2) {
            ensure_planet();
            app.cam.pitch = 0;
            app.freecam = 0;
        } else if (app.scene == 3) {
            app.fly_x = 0;
            app.fly_y = FX(2.6);
            app.fly_z = FX(-8);
            app.cam.yaw = 0;
            app.cam.pitch = -55;
            app.freecam = 1;
        } else if (app.scene == 4) {
            app.fly_x = 0;
            app.fly_y = FX(30);
            app.fly_z = FX(-88);
            app.cam.yaw = 220;
            app.cam.pitch = -175;
            app.freecam = 1;
        } else if (app.scene == 5) {
#if MW_ENABLE_SCENE_STREAM
            ensure_stream();
            app.freecam = 0;
            app.cam.pitch = 0;
            app.stream_map = 0;
            app.stream_msg = 0;
            app.rpg_dialog = 0;
            app.rpg_inventory = 0;
            app.inside = 0;
            app.inside_dungeon = 0;
            app.fly_x = app.splayer.x;
            app.fly_y = app.splayer.y + MW_EYE_HEIGHT;
            app.fly_z = app.splayer.z;
#endif
        } else if (app.scene == 6) {
#if MW_ENABLE_SCENE_ARCHI
            ensure_archi();
            app.freecam = 0;
            app.cam.pitch = 0;
            app.fly_x = app.cam.x;
            app.fly_y = app.cam.y;
            app.fly_z = app.cam.z;
#endif
        } else {
            app.freecam = 0;
            app.fly_x = app.player.x;
            app.fly_y = app.player.y + MW_EYE_HEIGHT + FX(8);
            app.fly_z = app.player.z + FX(8);
            app.cam.yaw = fx_angle_norm(app.cam.yaw);
            app.cam.pitch = -180;
        }
    }

    update_look(in, dt);

    if (app.scene == 3) {
        app.model_yaw = fx_angle_norm(
            app.model_yaw + fx_to_int(fx_mul(FX(420), dt)));
        app.model_time += dt;
    }

    if (app.scene == 4) {
#if MW_ENABLE_SCENE_LIVING
        mw_living_update(&app.living, dt);
#endif
    }

    if (app.scene == 2) {
        int toggle = action_pressed(in, MW_ACT_TOGGLE_FLIGHT);

        if (app.landing) {
            update_landing(dt);
        } else if (app.flying) {
            if (toggle || action_pressed(in, MW_ACT_JUMP))
                mw_app_start_landing();
            if (!app.landing)
                update_flight(in, dt);
        } else {
            if (toggle)
                mw_app_enter_flight();

            if (!app.flying) {
                mw_planet *active;
                mw_vec3 up, hd, fwd, eye;
                fx sp, cp;

                if (action_pressed(in, MW_ACT_CYCLE_PLANET))
                    mw_app_cycle_planet();

                active = mw_system_active(&app.system);
                mw_planet_player_update(&app.pplayer, active, in, dt);

                if (model_trooper()) {
                    /* Tercera persona: se ve al trooper caminar. */
                    planet_camera_third(active);
                } else {
                    up = app.pplayer.up;
                    hd = app.pplayer.heading;
                    sp = fx_sin(app.cam.pitch);
                    cp = fx_cos(app.cam.pitch);
                    fwd = mw_vec3_add(mw_vec3_scale(hd, cp),
                                      mw_vec3_scale(up, sp));
                    eye = mw_vec3_add(app.pplayer.pos,
                                      mw_vec3_scale(up, MW_EYE_HEIGHT));

                    mw_camera_set_basis(&app.cam, eye, fwd, up);
                    app.cam.space = 1;
                }
            } else {
                mw_camera_set_basis(&app.cam, app.ship_pos,
                                    app.ship_fwd, app.ship_up);
                app.cam.space = 1;
            }
        }

        if (app.planet_ready)
            planet_actors_update(mw_system_active(&app.system), dt);

        if (app.flight_msg > 0)
            app.flight_msg--;
    } else if (app.scene == 5) {
#if MW_ENABLE_SCENE_STREAM
        ensure_stream();
        app.cam.custom = 0;
        app.cam.space = 0;

        if (action_pressed(in, MW_ACT_JOURNAL))
            app.quest_log = !app.quest_log;
        if (app.quest_log && (in->mouse_clicked & 1))
            app.quest_log = 0;

        if (app.stream_map && (in->mouse_clicked & 1) &&
            !app.rpg_dialog && !app.rpg_inventory)
            app.stream_map = 0;

        if (app.inside) {
            if (app.rpg_dialog) {
                stream_dialog_input(in);
            } else if (app.rpg_inventory) {
                stream_inventory_input(in);
            } else {
                stream_inside_actions(in);
                if (app.inside) {
                    mw_player_update_ground(&app.splayer, in, app.cam.yaw,
                                            dt, interior_ground, MW_NULL);
                    if (app.splayer.x < MW_INTERIOR_MINX + FX(0.6))
                        app.splayer.x = MW_INTERIOR_MINX + FX(0.6);
                    if (app.splayer.x > MW_INTERIOR_MAXX - FX(0.6))
                        app.splayer.x = MW_INTERIOR_MAXX - FX(0.6);
                    if (app.splayer.z < MW_INTERIOR_MINZ + FX(0.6))
                        app.splayer.z = MW_INTERIOR_MINZ + FX(0.6);
                    if (app.splayer.z > MW_INTERIOR_MAXZ - FX(0.6))
                        app.splayer.z = MW_INTERIOR_MAXZ - FX(0.6);
                    app.cam.x = app.splayer.x;
                    app.cam.y = app.splayer.y + MW_EYE_HEIGHT;
                    app.cam.z = app.splayer.z;
                }
            }
            if (app.stream_msg > 0)
                app.stream_msg--;
        } else if (app.inside_dungeon) {
            if (app.rpg_inventory) {
                stream_inventory_input(in);
            } else {
                stream_inside_dungeon_actions(in);
                if (app.inside_dungeon) {
                    fx ox = app.splayer.x;
                    fx oz = app.splayer.z;

                    mw_player_update_ground(&app.splayer, in, app.cam.yaw,
                                            dt, interior_ground, MW_NULL);
                    if (!dungeon_safe_position(app.splayer.x,
                                               app.splayer.z)) {
                        app.splayer.x = ox;
                        app.splayer.z = oz;
                        app.splayer.y = 0;
                    }
                    app.cam.x = app.splayer.x;
                    app.cam.y = app.splayer.y + MW_EYE_HEIGHT;
                    app.cam.z = app.splayer.z;
                    mw_dungeon_update_enemies(dun(), app.splayer.x,
                                              app.splayer.z, dt);
                    mw_dungeon_update_doors(dun(), dt);
                    dungeon_combat_update(dt);
                }
            }
            if (app.stream_msg > 0)
                app.stream_msg--;
        } else {
            if (app.rpg_dialog) {
                stream_dialog_input(in);
            } else if (app.rpg_inventory) {
                stream_inventory_input(in);
            } else {
                fx oldx = app.splayer.x;
                fx oldz = app.splayer.z;

                stream_actions(in);

                if (!app.inside) {
                    if (app.freecam) {
                        update_fly(in, dt, 0);
                        app.cam.x = app.fly_x;
                        app.cam.y = app.fly_y;
                        app.cam.z = app.fly_z;
                    } else {
                        mw_player_update_ground(&app.splayer, in,
                                                app.cam.yaw, dt,
                                                stream_ground, &app.stream);
                        if (stream_town_block(app.splayer.x, app.splayer.z)) {
                            app.splayer.x = oldx;
                            app.splayer.z = oldz;
                            app.splayer.y = mw_stream_height_at(&app.stream,
                                                                oldx, oldz);
                        }
                        app.cam.x = app.splayer.x;
                        app.cam.y = app.splayer.y + MW_EYE_HEIGHT;
                        app.cam.z = app.splayer.z;
                    }
                }
            }

            stream_rebase_if_needed();
            mw_stream_update(&app.stream, app.cam.x, app.cam.z);
            if (!app.rpg_dialog && !app.rpg_inventory && !app.inside)
                stream_combat_update(dt);

            if (app.stream_msg > 0)
                app.stream_msg--;
        }

        stream_footsteps(in, dt);
#endif /* MW_ENABLE_SCENE_STREAM */
    } else if (app.scene == 6) {
#if MW_ENABLE_SCENE_ARCHI
        ensure_archi();
        if (app.freecam) {
            app.cam.custom = 0;
            app.cam.space = 1;
            update_fly(in, dt, 0);
            app.cam.x = app.fly_x;
            app.cam.y = app.fly_y;
            app.cam.z = app.fly_z;
        } else {
            app.cam.space = 0;
            mw_archi_player_update(&app.archi, in, dt, &app.cam);
            app.fly_x = app.cam.x;
            app.fly_y = app.cam.y;
            app.fly_z = app.cam.z;
        }
        mw_archi_update(&app.archi, &app.cam, dt);
#endif
    } else if (app.scene == 0 && !app.freecam) {
        app.cam.custom = 0;
        app.cam.space = 0;
        mw_player_update(&app.player, in, app.cam.yaw, dt, &app.world);
        app.cam.x = app.player.x;
        app.cam.y = app.player.y + MW_EYE_HEIGHT;
        app.cam.z = app.player.z;
    } else {
        app.cam.custom = 0;
        app.cam.space = 0;
        update_fly(in, dt, app.scene == 1 && !g_map_custom);
        app.cam.x = app.fly_x;
        app.cam.y = app.fly_y;
        app.cam.z = app.fly_z;
    }

    mw_weather_update(&app.weather, dt, app.tick);
}

/* ------------------------------------------------------------------------- */
/* HUD                                                                       */
/* ------------------------------------------------------------------------- */
static void hud_line(int y, const char *text)
{
    mw_app_ui_hud_line(y, text);
}

static int g_light_override = -1;

/* Luz global segun la hora del mundo (0..15). */
static int daylight_level(u32 tick)
{
#if MW_ENABLE_SCENE_STREAM
    int hour = mw_town_hour(tick);

    if (hour >= 7 && hour < 19)
        return 15;
    if (hour < 5 || hour >= 21)
        return 4;
    if (hour < 7)
        return 4 + (hour - 5) * 11 / 2;     /* 05-07: 4 -> 15 */
    return 4 + (21 - hour) * 11 / 2;        /* 19-21: 15 -> 4 */
#else
    (void)tick;
    return 15;
#endif
}

static int g_torch = 15;

void mw_app_set_light_override(int level)
{
    g_light_override = level;
}

/*
 * Semilla de proyecto. Debe fijarse antes de entrar por primera vez en la
 * escena (5 = mundo/poblado/mazmorra, 2 = sistema planetario). 0 restaura
 * las semillas por defecto de las demos.
 */
void mw_app_set_seed(u32 seed)
{
    g_seed_override = seed;
}

/* Orientacion inicial de camara (proyectos del editor: yaw/pitch). */
void mw_app_set_custom_map(const mw_portal_world *pw,
                           mw_app_map_render_fn render, const void *user,
                           fx x, fx y, fx z, s32 yaw)
{
    app.portals = *pw;
    g_map_custom = 1;
    g_map_render = render;
    g_map_user = user;
    g_map_x = x;
    g_map_y = y;
    g_map_z = z;
    g_map_yaw = yaw;
    if (app.scene == 1) {
        app.fly_x = x;
        app.fly_y = y;
        app.fly_z = z;
        app.cam.yaw = yaw;
        app.cam.pitch = 0;
    }
}
void mw_app_set_view(s32 yaw, s32 pitch)
{
    if (pitch < -2048) pitch = -2048;
    if (pitch > 2048) pitch = 2048;
    app.cam.yaw = fx_angle_norm(yaw);
    app.cam.pitch = pitch;
    app.fly_x = app.cam.x;
    app.fly_y = app.cam.y;
    app.fly_z = app.cam.z;
}

void mw_app_set_torch(int level)
{
    if (level < 0) level = 0;
    if (level > 15) level = 15;
    g_torch = level;
}

void mw_app_set_weather(int kind)
{
    mw_weather_set(&app.weather, kind, 0xC0FFEEu);
}

void mw_app_render(void)
{
    mw_render_set_light(g_light_override >= 0 ? g_light_override
                                             : daylight_level(app.tick));
    mw_render_set_env(app.scene, mw_app_underwater(), app.tick);
    {
        u8 fogc = 0;
#if MW_ENABLE_SCENE_ARCHI
        if (app.scene == 6 && app.archi_ready)
            fogc = mw_archi_fog_color(&app.archi, &app.cam);
#endif
        mw_render_set_fog_color(fogc);
    }
    mw_render_set_defer(1);
    mw_render_begin(&app.cam);

    if (g_torch > 0) {
        if (app.inside || app.inside_dungeon) {
            mw_render_add_light(app.cam.x, app.cam.y - FX(0.5), app.cam.z,
                                FX(7), g_torch);
        } else if (mw_render_light() < 10) {
            mw_render_add_light(app.cam.x, app.cam.y, app.cam.z,
                                FX(8), g_torch);
        }
    }

    if (app.scene == 0) {
        mw_terrain_render(&app.world, &app.cam, app.tick);
        mw_entity_render(&app.ents, &app.cam, FX(46));
    } else if (app.scene == 1) {
        if (g_map_custom && g_map_render)
            g_map_render(&app.cam, g_map_user);
        else
            mw_portal_world_render(&app.portals, &app.cam);
    } else if (app.scene == 3) {
        model_render();
    } else if (app.scene == 4) {
#if MW_ENABLE_SCENE_LIVING
        mw_living_render(&app.living, &app.cam);
#endif
    } else if (app.scene == 5) {
#if MW_ENABLE_SCENE_STREAM
        if (app.inside) {
            mw_interior_render(&app.interior, &app.cam);
        } else if (app.inside_dungeon) {
            mw_camera rc = app.cam;
            fx step = FX(0.25);
            fx nx = rc.x + fx_mul(fx_sin(rc.yaw), step);
            fx nz = rc.z + fx_mul(fx_cos(rc.yaw), step);

            if (mw_dungeon_walkable(dun(), nx, nz)) {
                rc.x = nx;
                rc.z = nz;
            } else {
                nx = rc.x - fx_mul(fx_sin(rc.yaw), step);
                nz = rc.z - fx_mul(fx_cos(rc.yaw), step);
                if (mw_dungeon_walkable(dun(), nx, nz)) {
                    rc.x = nx;
                    rc.z = nz;
                }
            }
            mw_dungeon_render(dun(), &rc, app.tick);
            if (mw_stats.triangles == 0) {
                int sec = mw_portal_find_sector(&dun()->pw, rc.x, rc.y,
                                                rc.z);
                mw_render_set_region(MW_NULL);
                if (sec >= 0) {
                    const mw_sector *s = &dun()->pw.sectors[sec];
                    mw_camera c2 = rc;
                    c2.x = (s->minx + s->maxx) / 2;
                    c2.z = (s->minz + s->maxz) / 2;
                    mw_dungeon_render(dun(), &c2, app.tick);
                }
                if (mw_stats.triangles == 0) {
                    mw_camera c3 = rc;
                    c3.x = dun()->start_x;
                    c3.z = dun()->start_z;
                    mw_render_set_region(MW_NULL);
                    mw_dungeon_render(dun(), &c3, app.tick);
                }
            }
        } else {
            mw_stream_render(&app.stream, &app.cam, app.tick);
            stream_town_render(&app.cam);
            stream_dungeon_entrance_render(&app.cam);
        }
#endif /* MW_ENABLE_SCENE_STREAM */
    } else if (app.scene == 6) {
#if MW_ENABLE_SCENE_ARCHI
        mw_archi_render(&app.archi, &app.cam, app.tick);
#endif
    } else {
        mw_system_render(&app.system, &app.cam);
        if (app.planet_ready)
            planet_actors_render(mw_system_active(&app.system));
    }

    mw_render_set_region(MW_NULL);

    if (app.scene != 2 && app.scene != 6 && !app.inside && !app.inside_dungeon)
        mw_weather_render(&app.weather, &app.cam);

    /* Agua diferida del rasterizador software (mismo orden que OpenGL). */
    mw_render_end();

    if (mw_app_underwater() && !mw_render_hardware()) {
        int i;
        u8 tint = MW_PAL_RAMP(MW_HUE_TEAL, 5);
        for (i = 0; i < MW_FB_PIXELS; i += 3)
            mw_fb[i] = tint;
    }

    if (app.scene == 5 && app.rpg_hurt_flash > 0) {
        u8 col = MW_PAL_RAMP(MW_HUE_RED, 12);
        mw_fb_rect(0, 0, MW_SCREEN_W, 2, col);
        mw_fb_rect(0, MW_SCREEN_H - 2, MW_SCREEN_W, 2, col);
        mw_fb_rect(0, 0, 2, MW_SCREEN_H, col);
        mw_fb_rect(MW_SCREEN_W - 2, 0, 2, MW_SCREEN_H, col);
    }

    /* Mira central. */
    mw_fb_pixel(MW_SCREEN_W / 2, MW_SCREEN_H / 2, MW_PAL_WHITE);
    mw_fb_pixel(MW_SCREEN_W / 2 - 2, MW_SCREEN_H / 2, MW_PAL_WHITE);
    mw_fb_pixel(MW_SCREEN_W / 2 + 2, MW_SCREEN_H / 2, MW_PAL_WHITE);
    mw_fb_pixel(MW_SCREEN_W / 2, MW_SCREEN_H / 2 - 2, MW_PAL_WHITE);
    mw_fb_pixel(MW_SCREEN_W / 2, MW_SCREEN_H / 2 + 2, MW_PAL_WHITE);

    /* HUD */
    {
        char buf[96];
        if (mw_render_hardware())
            snprintf(buf, sizeof(buf), "MOTOR3D 0.1 // %s 320X200",
                     mw_render_backend_name());
        else
            snprintf(buf, sizeof(buf), "MOTOR3D 0.1 // SOFTWARE 320X200 8BPP");
        hud_line(2, buf);

        snprintf(buf, sizeof(buf), "ESCENA %d: %s  FPS %d",
                 app.scene, mw_app_scene_name(), app.fps);
        hud_line(11, buf);

        if (app.scene == 2) {
            if (app.landing) {
                snprintf(buf, sizeof(buf), "ATERRIZANDO EN PLANETA %d/%d",
                         app.landing_planet + 1, MW_SYSTEM_PLANETS);
                hud_line(20, buf);
                snprintf(buf, sizeof(buf), "TRANSICION DE ATMOSFERA  REBASES %d",
                         app.system.rebases);
                hud_line(29, buf);
                snprintf(buf, sizeof(buf), "WASD/FLECHAS BLOQUEADOS");
                hud_line(38, buf);
            } else if (app.flying) {
                int vel = (int)fx_round(app.flight_speed);
                int alt = (int)fx_round(app.near_gap);
                int np = app.near_planet + 1;

                if (alt < 0) alt = 0;
                snprintf(buf, sizeof(buf),
                         "MODO VUELO  VEL %d  CERCANO P%d  ALT %d",
                         vel, np > 0 ? np : 0, alt);
                hud_line(20, buf);

                snprintf(buf, sizeof(buf),
                         "ORIGEN FLOTANTE  REBASES %d", app.system.rebases);
                hud_line(29, buf);

                snprintf(buf, sizeof(buf),
                         "WASD VOLAR  Q/E ALTURA  FLECHAS ORIENTAR");
                hud_line(38, buf);

                snprintf(buf, sizeof(buf),
                         "ESPACIO/F ATERRIZAR  SHIFT TURBO  TAB ESCENA");
                hud_line(47, buf);
            } else {
                fx circ = mw_planet_player_circumference(
                              mw_system_active(&app.system));
                fx prog = app.pplayer.traveled -
                          fx_mul(circ, fx_from_int((s32)app.pplayer.laps));
                int pct = fx_to_int(fx_mul(fx_div(prog, circ), FX(100)));
                int home = (int)fx_round(mw_planet_player_home_distance(&app.pplayer));

                if (pct < 0) pct = 0;
                if (pct > 100) pct = 100;
                snprintf(buf, sizeof(buf),
                         "PLANETA %d/%d  PROGRESO %d%%  VUELTAS %d  INICIO %d",
                         app.system.active + 1, MW_SYSTEM_PLANETS,
                         pct, (int)app.pplayer.laps, home);
                hud_line(20, buf);

                snprintf(buf, sizeof(buf),
                         "ORIGEN FLOTANTE  REBASES %d", app.system.rebases);
                hud_line(29, buf);

                snprintf(buf, sizeof(buf),
                         "WASD TROOPER  FLECHAS GIRAR  R PLANETA  F VUELO");
                hud_line(38, buf);
            }

            if (app.flight_msg > 0 && app.flight_msg_kind == 1) {
                const char *m = "ACERQUESE A UN PLANETA";
                int w = mw_font_width(m);
                int x = (MW_SCREEN_W - w) / 2;
                mw_fb_rect(x - 4, 60, w + 8, 12, MW_PAL_BLACK);
                mw_font_draw(x, 63, m, MW_PAL_RAMP(MW_HUE_ORANGE, 14));
            } else if (app.flight_msg > 0 && app.flight_msg_kind == 2) {
                const char *m = "ATERRIZAJE";
                int w = mw_font_width(m);
                int x = (MW_SCREEN_W - w) / 2;
                mw_fb_rect(x - 4, 60, w + 8, 12, MW_PAL_BLACK);
                mw_font_draw(x, 63, m, MW_PAL_RAMP(MW_HUE_ORANGE, 14));
                snprintf(buf, sizeof(buf), "P%d", app.system.active + 1);
                mw_font_draw(MW_SCREEN_W - 4 - mw_font_width(buf), 63, buf,
                             MW_PAL_GRAY(14));
            }
        } else if (app.scene == 3) {
            if (app.model_ready) {
                const mw_mdl_header *h = app.models[0].asset.hdr;
                char names[96];
                int n = 0;
                int i;

                snprintf(buf, sizeof(buf),
                         "MDL3 x%d  TRI %d  TEX %d  ARENA %dKB",
                         app.model_count, (int)mw_stats.triangles,
                         (int)h->tex_id,
                         (int)(mw_arena_used(&app.model_arena) / 1024));
                hud_line(20, buf);

                names[0] = '\0';
                for (i = 0; i < app.model_count; ++i) {
                    const char *lbl = app.models[i].label ? app.models[i].label
                                                          : "?";
                    const char *base = lbl;
                    const char *p;
                    for (p = lbl; *p; ++p)
                        if (*p == '/' || *p == '\\')
                            base = p + 1;
                    if (n > 0 && n < (int)sizeof(names) - 2)
                        names[n++] = ' ';
                    while (*base && n < (int)sizeof(names) - 1)
                        names[n++] = *base++;
                    names[n] = '\0';
                }
                hud_line(29, names);
            } else {
                hud_line(20, "MODELO NO ENCONTRADO (make models)");
                hud_line(29, "GLTF/GLB  OBJ  MD2  MD3  IQM  ->  MDL3");
            }
            hud_line(38, "WASD/FLECHAS CAMARA  TAB ESCENA  ESC SALIR");
        } else if (app.scene == 4) {
            snprintf(buf, sizeof(buf),
                     "MUNDO VIVO  TRI %d  PARTICULAS %d%s",
                     (int)mw_stats.triangles, mw_particles_count(),
                     mw_app_underwater() ? "  BAJO EL AGUA" : "");
            hud_line(20, buf);
            hud_line(29, "CASAS 11  COCHES 8  PERSONAS 12  BARCOS 3  AVION 1");
            hud_line(38, "WASD/FLECHAS CAMARA  TAB ESCENA  ESC SALIR");
        } else if (app.scene == 5) {
#if MW_ENABLE_SCENE_STREAM
            if (app.inside) {
                snprintf(buf, sizeof(buf), "INTERIOR: %s",
                         app.inside_kind == 1 ? "POSADA" : "CASA");
                hud_line(20, buf);
                snprintf(buf, sizeof(buf),
                         "H HABLAR / SALIR   TRI %d",
                         (int)mw_stats.triangles);
                hud_line(29, buf);
                hud_line(38, "WASD  I INV  U POCION  F5/F9 GUARDAR");

                if (!app.rpg_inventory) {
                    snprintf(buf, sizeof(buf),
                             "HP %d/%d  AGU %d/%d  ORO %d  POC %d  NV %d",
                             (int)app.rpg.hp, (int)app.rpg.hp_max,
                             (int)app.rpg.stamina, (int)app.rpg.stamina_max,
                             (int)app.rpg.gold, (int)app.rpg.potions,
                             (int)app.rpg.level);
                    hud_line(47, buf);
                    snprintf(buf, sizeof(buf),
                             "ARMA %s  BAJAS %u  RELIQUIAS %d  CHARLAS %u",
                             mw_rpg_weapon_name(&app.rpg),
                             (unsigned)app.rpg.kills, (int)app.rpg.relics,
                             (unsigned)app.rpg.talks);
                    hud_line(56, buf);
                    stream_bars_draw();
                }

                if (app.rpg_dialog)
                    stream_dialog_draw();
                else if (app.rpg_inventory)
                    stream_inventory_draw();
            } else if (app.inside_dungeon) {
                int looted = 0;
                int ci;
                for (ci = 0; ci < dun()->chest_count; ++ci)
                    looted += dun()->chest_looted[ci];

                snprintf(buf, sizeof(buf),
                         "MAZ P%d  SALAS %d  COFRES %d/%d  LLAVES %d  JEFE %d/%d",
                         app.dungeon_floor + 1,
                         dun()->room_count,
                         looted, dun()->chest_count,
                         (int)app.rpg.keys,
                         (int)(dun()->boss.hp > 0 ?
                               dun()->boss.hp : 0),
                         (int)dun()->boss.hp_max);
                hud_line(20, buf);
                snprintf(buf, sizeof(buf),
                         "H SAQUEAR / ABRIR / ESCALERA / SALIR   TRI %d",
                         (int)mw_stats.triangles);
                hud_line(29, buf);
                hud_line(38, "WASD  F ATACAR JEFE  I INV  J DIARIO  F5/F9");

                if (!app.rpg_inventory) {
                    snprintf(buf, sizeof(buf),
                             "HP %d/%d  AGU %d/%d  ORO %d  POC %d  NV %d",
                             (int)app.rpg.hp, (int)app.rpg.hp_max,
                             (int)app.rpg.stamina, (int)app.rpg.stamina_max,
                             (int)app.rpg.gold, (int)app.rpg.potions,
                             (int)app.rpg.level);
                    hud_line(47, buf);
                    snprintf(buf, sizeof(buf),
                             "ARMA %s  BAJAS %u  RELIQUIAS %d  CHARLAS %u",
                             mw_rpg_weapon_name(&app.rpg),
                             (unsigned)app.rpg.kills, (int)app.rpg.relics,
                             (unsigned)app.rpg.talks);
                    hud_line(56, buf);
                    stream_bars_draw();
                }

                if (app.rpg_inventory)
                    stream_inventory_draw();
            } else {
                s64 gx = mw_stream_global_x(&app.stream, app.cam.x);
                s64 gz = mw_stream_global_z(&app.stream, app.cam.z);

                snprintf(buf, sizeof(buf),
                         "STREAMING  CHUNKS %d/%d  CARGAS %u  DESCARGAS %u",
                         mw_stream_loaded(&app.stream), (int)MW_STREAM_SLOTS,
                         (unsigned)mw_stream_loads(&app.stream),
                         (unsigned)mw_stream_unloads(&app.stream));
                hud_line(20, buf);

                snprintf(buf, sizeof(buf),
                         "MUNDO %ld,%ld  VIS %d  BAL %d  OBJ %d  TRI %d",
                         (long)(gx >> 16), (long)(gz >> 16),
                         mw_stream_visited(&app.stream),
                         mw_stream_mark_count(&app.stream),
                         mw_stream_collected_items(&app.stream),
                         (int)mw_stats.triangles);
                hud_line(29, buf);

                hud_line(38, "WASD  H USAR  F ATACAR  I INV  J DIARIO  M MAPA  T VIAJE");

                if (!app.stream_map && !app.rpg_inventory) {
                    snprintf(buf, sizeof(buf),
                             "HP %d/%d  AGU %d/%d  ORO %d  POC %d  NV %d",
                             (int)app.rpg.hp, (int)app.rpg.hp_max,
                             (int)app.rpg.stamina, (int)app.rpg.stamina_max,
                             (int)app.rpg.gold, (int)app.rpg.potions,
                             (int)app.rpg.level);
                    hud_line(47, buf);

                    snprintf(buf, sizeof(buf),
                             "ARMA %s  BAJAS %u  RELIQUIAS %d  CHARLAS %u",
                             mw_rpg_weapon_name(&app.rpg),
                             (unsigned)app.rpg.kills, (int)app.rpg.relics,
                             (unsigned)app.rpg.talks);
                    hud_line(56, buf);
                    stream_bars_draw();
                }

                if (app.rpg_dialog)
                    stream_dialog_draw();
                else if (app.rpg_inventory)
                    stream_inventory_draw();
                else if (app.stream_map)
                    stream_map_draw();
            }
#endif /* MW_ENABLE_SCENE_STREAM */
        } else if (app.scene == 6) {
#if MW_ENABLE_SCENE_ARCHI
            const mw_archi *ar = &app.archi;
            int alt = (int)fx_round(mw_archi_altitude(ar));
            int vcell = (int)fx_round(fx_div(mw_archi_view_limit(ar),
                                             ar->cell_arc));

            snprintf(buf, sizeof(buf), "CUBO-ESFERA %d/6 %s  %s",
                     mw_archi_face(ar) + 1,
                     mw_archi_face_name(mw_archi_face(ar)),
                     app.freecam ? "CAMARA LIBRE" : mw_archi_mode_name(ar));
            hud_line(20, buf);
            snprintf(buf, sizeof(buf),
                     "POOL %d/%d  CARGAS %u  CRUCES %u  TRI %d",
                     mw_archi_slots_ready(ar), (int)MW_ARCHI_SLOTS,
                     (unsigned)mw_archi_loads(ar),
                     (unsigned)mw_archi_crossings(ar),
                     (int)mw_stats.triangles);
            hud_line(29, buf);
            snprintf(buf, sizeof(buf), "ALT %d  BIOMA %s  LOD %uH/%uL",
                     alt, mw_archi_biome_name(mw_archi_biome(ar)),
                     (unsigned)ar->last_lod0, (unsigned)ar->last_lod1);
            hud_line(38, buf);
            snprintf(buf, sizeof(buf), "RIOS %u CEL  VISTA %d CEL  NIEBLA %d",
                     (unsigned)mw_archi_river_cells(ar), vcell,
                     (int)fx_round(ar->view_limit));
            hud_line(47, buf);
#endif
        } else {
            snprintf(buf, sizeof(buf),
                     "POS X%d Y%d Z%d  TRI %d  PORT %d",
                     (int)fx_round(app.cam.x), (int)fx_round(app.cam.y),
                     (int)fx_round(app.cam.z), (int)mw_stats.triangles,
                     (int)mw_stats.portals);
            hud_line(20, buf);

            if (app.scene == 1) {
                snprintf(buf, sizeof(buf),
                         "WASD VOLAR  Q/E ALTURA  FLECHAS MIRAR  TAB ESCENA");
                hud_line(29, buf);
            } else {
                snprintf(buf, sizeof(buf),
                         "WASD MOVER  SHIFT CORRER  ESPACIO SALTAR  TAB ESCENA");
                hud_line(29, buf);
            }
        }

        {
            const char *hint;
            if (app.scene == 2)
                hint = "ESC SALIR  TAB ESCENA";
            else if (app.scene == 6)
                hint = "ESC SALIR  F1 CAMARA  SHIFT CORRER/VELA";
            else if (app.scene == 5)
                hint = app.inside
                    ? "ESC MENU  H HABLAR/SALIR  F5/F9 GUARDAR"
                    : app.inside_dungeon
                        ? "ESC MENU  H SAQUEAR/SALIR  F5/F9 GUARDAR"
                        : "ESC MENU  F1 CAMARA  U POCION  F5/F9 GUARDAR";
            else
                hint = "ESC SALIR  F1 VUELO LIBRE";
            mw_fb_rect(0, MW_SCREEN_H - 10, MW_SCREEN_W, 10, 0);
            mw_font_draw(4, MW_SCREEN_H - 8, hint, MW_PAL_GRAY(11));
        }

        if (app.scene == 2 && app.pplayer.lap_flash > 0) {
            const char *msg = "VUELTA COMPLETA!";
            int w = mw_font_width(msg);
            int x = (MW_SCREEN_W - w) / 2;
            mw_fb_rect(x - 4, 68, w + 8, 12, MW_PAL_BLACK);
            mw_font_draw(x, 71, msg, MW_PAL_RAMP(MW_HUE_ORANGE, 14));
            snprintf(buf, sizeof(buf), "x%d", (int)app.pplayer.laps);
            mw_font_draw(MW_SCREEN_W - 4 - mw_font_width(buf), 71, buf,
                         MW_PAL_RAMP(MW_HUE_ORANGE, 15));
        }

#if MW_ENABLE_SCENE_STREAM
        if (app.scene == 5 && app.quest_log)
            stream_quest_draw();

        if (app.scene == 5 && app.stream_msg > 0) {
            const char *msg = stream_msg_text(app.stream_msg_kind);
            int w = mw_font_width(msg);
            int x = (MW_SCREEN_W - w) / 2;
            int y = (app.rpg_dialog || app.rpg_inventory) ? 84 : 165;

            if (w > 0) {
                mw_fb_rect(x - 4, y, w + 8, 12, MW_PAL_BLACK);
                mw_font_draw(x, y + 3, msg,
                             app.stream_msg_kind >= 3 &&
                             app.stream_msg_kind != 7 &&
                             app.stream_msg_kind != 12 &&
                             app.stream_msg_kind != 15 &&
                             app.stream_msg_kind != 16 &&
                             app.stream_msg_kind != 18
                                 ? MW_PAL_RAMP(MW_HUE_ORANGE, 14)
                                 : MW_PAL_GRAY(14));
            }
        }

        if (app.paused)
            pause_draw();
#endif /* MW_ENABLE_SCENE_STREAM */
    }
}

/* ------------------------------------------------------------------------- */
/* API                                                                       */
/* ------------------------------------------------------------------------- */
void mw_app_set_scene(int scene)
{
    if (scene < 0) scene = 0;
    if (scene > MW_SCENE_COUNT - 1) scene = MW_SCENE_COUNT - 1;

    app.scene = scene;
    app.cam.custom = 0;
    app.cam.space = 0;
    app.paused = 0;
    app.freecam = 0;

    if (app.scene == 1) {
        app.fly_x = g_map_custom ? g_map_x : FX(-5);
        app.fly_y = g_map_custom ? g_map_y : FX(1.7);
        app.fly_z = g_map_custom ? g_map_z : 0;
        app.cam.yaw = g_map_custom ? g_map_yaw : 1024;
        app.cam.pitch = 0;
    } else if (app.scene == 2) {
        ensure_planet();
        app.cam.pitch = 0;
        app.freecam = 0;
        app.flying = 0;
        app.landing = 0;
        app.landing_t = 0;
        app.flight_msg = 0;
        app.flight_msg_kind = 0;
        app.near_planet = -1;
        app.near_gap = FX(10000);
    } else if (app.scene == 3) {
        app.fly_x = 0;
        app.fly_y = FX(2.6);
        app.fly_z = FX(-8);
        app.cam.yaw = 0;
        app.cam.pitch = -55;
        app.freecam = 1;
        app.model_yaw = 0;
        app.model_time = 0;
    } else if (app.scene == 4) {
        app.fly_x = 0;
        app.fly_y = FX(30);
        app.fly_z = FX(-88);
        app.cam.yaw = 220;
        app.cam.pitch = -175;
        app.freecam = 1;
    } else if (app.scene == 5) {
#if MW_ENABLE_SCENE_STREAM
        ensure_stream();
        app.freecam = 0;
        app.cam.pitch = 0;
        app.stream_map = 0;
        app.stream_msg = 0;
        app.rpg_dialog = 0;
        app.rpg_inventory = 0;
        app.inside = 0;
        app.inside_dungeon = 0;
        app.fly_x = app.splayer.x;
        app.fly_y = app.splayer.y + MW_EYE_HEIGHT;
        app.fly_z = app.splayer.z;
#endif
    } else if (app.scene == 6) {
#if MW_ENABLE_SCENE_ARCHI
        static const mw_input none_in;
        ensure_archi();
        app.freecam = 0;
        app.cam.pitch = 0;
        mw_archi_player_update(&app.archi, &none_in, FX_ONE / 60, &app.cam);
        app.fly_x = app.cam.x;
        app.fly_y = app.cam.y;
        app.fly_z = app.cam.z;
#endif
    }

    if (app.scene == 6) {
#if MW_ENABLE_SCENE_ARCHI
        /* La camara ya la fija el modulo cubo-esfera. */
#else
        app.cam.x = app.fly_x;
        app.cam.y = app.fly_y;
        app.cam.z = app.fly_z;
#endif
    }
#if MW_ENABLE_SCENE_STREAM
    else if (app.scene == 5 && !app.freecam) {
        app.cam.x = app.splayer.x;
        app.cam.y = app.splayer.y + MW_EYE_HEIGHT;
        app.cam.z = app.splayer.z;
    }
#endif
    else if (app.scene != 2) {
        app.cam.x = app.fly_x;
        app.cam.y = app.fly_y;
        app.cam.z = app.fly_z;
    }
}

int mw_app_scene(void)
{
    return app.scene;
}

int mw_app_wants_quit(void)
{
    return app.quit;
}

void mw_app_teleport(fx x, fx y, fx z, s32 yaw, s32 pitch)
{
    if (app.scene == 2)
        return;     /* el planeta usa su propio jugador */

    app.inside = 0;
    app.inside_dungeon = 0;
    app.fly_x = x;
    app.fly_y = y;
    app.fly_z = z;
    app.cam.x = x;
    app.cam.y = y;
    app.cam.z = z;
    app.cam.yaw = fx_angle_norm(yaw);
    if (pitch > 800) pitch = 800;
    if (pitch < -800) pitch = -800;
    app.cam.pitch = pitch;
    app.cam.custom = 0;
    app.cam.space = 0;
    app.freecam = 1;
}

void mw_app_set_freecam(int on)
{
    if (app.scene == 2)
        return;
    app.freecam = on ? 1 : 0;
    if (app.freecam) {
        app.fly_x = app.cam.x;
        app.fly_y = app.cam.y;
        app.fly_z = app.cam.z;
    }
#if MW_ENABLE_SCENE_ARCHI
    if (app.scene == 6 && on) {
        ensure_archi();
        app.cam.custom = 0;
        app.cam.space = 1;
    }
#endif
}

const mw_camera *mw_app_camera(void)
{
    return &app.cam;
}

const char *mw_app_scene_name(void)
{
    switch (app.scene) {
    case 1:  return "PORTALES/SECTORES";
    case 2:  return "SISTEMA PLANETARIO";
    case 3:  return "MODELOS 3D (MDL3)";
    case 4:  return "MUNDO VIVO";
    case 5:  return "MUNDO STREAMING";
    case 6:  return "PLANETA CUBO-ESFERA";
    default: return "ISLA PROCEDURAL";
    }
}

int mw_app_underwater(void)
{
#if MW_ENABLE_SCENE_LIVING
    if (app.scene == 4)
        return mw_living_underwater(&app.living, &app.cam);
#endif
    if (app.scene == 5)
        return app.cam.y < (fx)MW_SEA_LEVEL;
    if (app.scene == 0)
        return app.cam.y < (fx)MW_SEA_LEVEL;
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Estado del mini planeta (para HUD, tests y capturas)                      */
/* ------------------------------------------------------------------------- */
fx mw_app_planet_circumference(void)
{
    return mw_planet_player_circumference(mw_system_active(&app.system));
}

fx mw_app_planet_traveled(void)
{
    return app.pplayer.traveled;
}

u32 mw_app_planet_laps(void)
{
    return app.pplayer.laps;
}

void mw_app_cycle_planet(void)
{
    int next;

    if (!app.planet_ready)
        ensure_planet();
    if (app.scene != 2 || app.flying || app.landing)
        return;

    next = (app.system.active + 1) % MW_SYSTEM_PLANETS;
    mw_system_set_active(&app.system, next);
    mw_planet_player_spawn(&app.pplayer, mw_system_active(&app.system));
    planet_actors_init(mw_system_active(&app.system));
    app.cam.pitch = 0;
}

int mw_app_system_active(void)
{
    return app.system.active;
}

int mw_app_system_rebases(void)
{
    return app.system.rebases;
}

mw_vec3 mw_app_system_active_center(void)
{
    return mw_system_active(&app.system)->center;
}

fx mw_app_planet_home_distance(void)
{
    return mw_planet_player_home_distance(&app.pplayer);
}

/* ------------------------------------------------------------------------- */
/* Escena 5: utilidades de captura/prueba                                    */
/* ------------------------------------------------------------------------- */
#if MW_ENABLE_SCENE_STREAM
void mw_app_stream_map(int on)
{
    if (app.scene != 5)
        return;
    ensure_stream();
    app.stream_map = on ? 1 : 0;
}

void mw_app_stream_mark_here(void)
{
    fx x, z;

    if (app.scene != 5)
        return;
    ensure_stream();
    x = app.freecam ? app.cam.x : app.splayer.x;
    z = app.freecam ? app.cam.z : app.splayer.z;
    mw_stream_add_mark(&app.stream, x, z, 1);
}

s64 mw_app_stream_global_x(void)
{
    ensure_stream();
    return mw_stream_global_x(&app.stream,
                              app.freecam ? app.cam.x : app.splayer.x);
}

s64 mw_app_stream_global_z(void)
{
    ensure_stream();
    return mw_stream_global_z(&app.stream,
                              app.freecam ? app.cam.z : app.splayer.z);
}

int mw_app_stream_collected(void)
{
    return mw_stream_collected_items(&app.stream);
}

int mw_app_stream_marks(void)
{
    return mw_stream_mark_count(&app.stream);
}

const mw_rpg *mw_app_rpg(void)
{
    return &app.rpg;
}

void mw_app_rpg_inventory(int on)
{
    if (app.scene != 5)
        return;
    app.rpg_dialog = 0;
    app.rpg_inventory = on ? 1 : 0;
}

void mw_app_rpg_dialog(int npc_type)
{
    if (app.scene != 5)
        return;
    app.rpg_inventory = 0;
    app.rpg_dialog = 1;
    app.rpg_dialog_type = npc_type & 3;
    app.rpg_dialog_seed = app.tick * 2654435761u + (u32)npc_type;
    app.rpg_dialog_page = 0;
    app.rpg_dialog_note = 0;
}

int mw_app_stream_nearest_enemy(fx *x, fx *z)
{
    if (app.scene != 5)
        return 0;
    ensure_stream();
    return mw_stream_nearest_enemy(&app.stream, app.splayer.x, app.splayer.z,
                                   x, z);
}

fx mw_app_stream_height_at(fx x, fx z)
{
    ensure_stream();
    return mw_stream_height_at(&app.stream, x, z);
}

int mw_app_town_center(fx *x, fx *z)
{
    s64 bx, bz, lx, lz;

    ensure_stream();
    if (!app.town_ready)
        return 0;
    bx = mw_stream_global_x(&app.stream, 0);
    bz = mw_stream_global_z(&app.stream, 0);
    lx = app.town.center.x - bx;
    lz = app.town.center.z - bz;
    if (lx < -FX(20000) || lx > FX(20000) ||
        lz < -FX(20000) || lz > FX(20000))
        return 0;
    if (x) *x = (fx)lx;
    if (z) *z = (fx)lz;
    return 1;
}

int mw_app_town_enter(int index)
{
    if (app.scene != 5)
        return 0;
    ensure_stream();
    if (!app.town_ready || index < 0 || index >= app.town.count)
        return 0;
    if (!app.town.b[index].valid)
        return 0;
    stream_enter_interior(index);
    return app.inside;
}

int mw_app_town_door_info(int index, fx *x, fx *z, s32 *yaw)
{
    s64 bx, bz, lx, lz;

    ensure_stream();
    if (!app.town_ready || index < 0 || index >= app.town.count)
        return 0;
    if (!app.town.b[index].valid)
        return 0;
    bx = mw_stream_global_x(&app.stream, 0);
    bz = mw_stream_global_z(&app.stream, 0);
    lx = app.town.b[index].door.x - bx;
    lz = app.town.b[index].door.z - bz;
    if (lx < -FX(20000) || lx > FX(20000) ||
        lz < -FX(20000) || lz > FX(20000))
        return 0;
    if (x) *x = (fx)lx;
    if (z) *z = (fx)lz;
    if (yaw) *yaw = app.town.b[index].yaw;
    return 1;
}

int mw_app_is_inside(void)
{
    return app.scene == 5 && (app.inside || app.inside_dungeon);
}

int mw_app_town_npc_count(void)
{
    ensure_stream();
    return app.town_ready ? app.town.npc_count : 0;
}

int mw_app_town_npc_pos(int index, fx *x, fx *z)
{
    mw_worldpos np;
    s64 bx, bz, lx, lz;

    ensure_stream();
    if (!app.town_ready || index < 0 || index >= app.town.npc_count)
        return 0;
    if (!app.town.npc[index].valid)
        return 0;
    mw_town_npc_pos(&app.town.npc[index], app.tick, &np);
    bx = mw_stream_global_x(&app.stream, 0);
    bz = mw_stream_global_z(&app.stream, 0);
    lx = np.x - bx;
    lz = np.z - bz;
    if (lx < -FX(20000) || lx > FX(20000) ||
        lz < -FX(20000) || lz > FX(20000))
        return 0;
    if (x) *x = (fx)lx;
    if (z) *z = (fx)lz;
    return 1;
}

int mw_app_town_focus(int index)
{
    fx x, z, y;

    if (app.scene != 5)
        return 0;
    ensure_stream();
    if (!app.town_ready || index < 0 || index >= app.town.npc_count)
        return 0;
    if (!mw_app_town_npc_pos(index, &x, &z))
        return 0;
    y = mw_stream_height_at(&app.stream, x, z);
    /* Mirando al norte (+z) desde el sur del NPC. El billboard siempre
     * encara a la camara, de modo que se ve de frente. */
    mw_app_teleport(x, y + MW_EYE_HEIGHT, z - FX(3), 0, 0);
    return 1;
}

int mw_app_dungeon_enter(void)
{
    if (app.scene != 5)
        return 0;
    ensure_stream();
    stream_enter_dungeon();
    return app.inside_dungeon;
}

/* Coloca al jugador delante de una puerta, llave o trampa (capturas/debug). */
int mw_app_dungeon_focus(int what)
{
    mw_dungeon *d;
    fx x = 0, z = 0;
    int yaw = 0, ok = 0;

    if (app.scene != 5)
        return 0;
    if (!app.inside_dungeon) {
        ensure_stream();
        stream_enter_dungeon();
    }
    if (!app.inside_dungeon)
        return 0;
    d = dun();

    if (what == 0 && d->door_count > 0) {
        const mw_dungeon_door *dr = &d->doors[0];
        if (dr->axis == 0) {
            if (mw_dungeon_walkable(d, dr->x - FX(4), dr->z)) {
                x = dr->x - FX(4);
                z = dr->z;
                yaw = 1024;
                ok = 1;
            } else if (mw_dungeon_walkable(d, dr->x + FX(4), dr->z)) {
                x = dr->x + FX(4);
                z = dr->z;
                yaw = 3072;
                ok = 1;
            }
        } else {
            if (mw_dungeon_walkable(d, dr->x, dr->z - FX(4))) {
                x = dr->x;
                z = dr->z - FX(4);
                yaw = 0;
                ok = 1;
            } else if (mw_dungeon_walkable(d, dr->x, dr->z + FX(4))) {
                x = dr->x;
                z = dr->z + FX(4);
                yaw = 2048;
                ok = 1;
            }
        }
    } else if (what == 1 && d->key_count > 0) {
        fx kx = d->keys[0].x, kz = d->keys[0].z;
        if (mw_dungeon_walkable(d, kx + FX(3), kz)) {
            x = kx + FX(3); z = kz; yaw = 3072; ok = 1;
        } else if (mw_dungeon_walkable(d, kx - FX(3), kz)) {
            x = kx - FX(3); z = kz; yaw = 1024; ok = 1;
        } else if (mw_dungeon_walkable(d, kx, kz + FX(3))) {
            x = kx; z = kz + FX(3); yaw = 2048; ok = 1;
        } else if (mw_dungeon_walkable(d, kx, kz - FX(3))) {
            x = kx; z = kz - FX(3); yaw = 0; ok = 1;
        }
    } else if (what == 2 && d->trap_count > 0) {
        fx tx = d->traps[0].x, tz = d->traps[0].z;
        if (mw_dungeon_walkable(d, tx + FX(3), tz)) {
            x = tx + FX(3); z = tz; yaw = 3072; ok = 1;
        } else if (mw_dungeon_walkable(d, tx - FX(3), tz)) {
            x = tx - FX(3); z = tz; yaw = 1024; ok = 1;
        } else if (mw_dungeon_walkable(d, tx, tz + FX(3))) {
            x = tx; z = tz + FX(3); yaw = 2048; ok = 1;
        } else if (mw_dungeon_walkable(d, tx, tz - FX(3))) {
            x = tx; z = tz - FX(3); yaw = 0; ok = 1;
        }
    } else if (what == 3 && d->boss.alive) {
        fx bx = d->boss.x, bz = d->boss.z;
        if (mw_dungeon_walkable(d, bx + FX(3.5), bz)) {
            x = bx + FX(3.5); z = bz; yaw = 3072; ok = 1;
        } else if (mw_dungeon_walkable(d, bx - FX(3.5), bz)) {
            x = bx - FX(3.5); z = bz; yaw = 1024; ok = 1;
        } else if (mw_dungeon_walkable(d, bx, bz + FX(3.5))) {
            x = bx; z = bz + FX(3.5); yaw = 2048; ok = 1;
        } else if (mw_dungeon_walkable(d, bx, bz - FX(3.5))) {
            x = bx; z = bz - FX(3.5); yaw = 0; ok = 1;
        }
    } else if (what == 4 && d->has_stair) {
        fx sx = d->stair_x, sz = d->stair_z;
        if (mw_dungeon_walkable(d, sx + FX(3), sz)) {
            x = sx + FX(3); z = sz; yaw = 3072; ok = 1;
        } else if (mw_dungeon_walkable(d, sx - FX(3), sz)) {
            x = sx - FX(3); z = sz; yaw = 1024; ok = 1;
        } else if (mw_dungeon_walkable(d, sx, sz + FX(3))) {
            x = sx; z = sz + FX(3); yaw = 2048; ok = 1;
        } else if (mw_dungeon_walkable(d, sx, sz - FX(3))) {
            x = sx; z = sz - FX(3); yaw = 0; ok = 1;
        }
    }

    if (!ok)
        return 0;
    app.freecam = 0;
    app.rpg_inventory = 0;
    app.rpg_dialog = 0;
    app.splayer.x = x;
    app.splayer.z = z;
    app.splayer.y = 0;
    app.splayer.vy = 0;
    app.splayer.airborne = 0;
    app.splayer.on_ground = 1;
    app.cam.x = x;
    app.cam.y = MW_EYE_HEIGHT;
    app.cam.z = z;
    app.cam.yaw = (s32)yaw;
    app.cam.pitch = 0;
    return 1;
}

int mw_app_is_in_dungeon(void)
{
    return app.scene == 5 && app.inside_dungeon;
}

int mw_app_dungeon_floor(void)
{
    return app.dungeon_floor;
}

int mw_app_dungeon_set_floor(int floor)
{
    if (!app.inside_dungeon || floor < 0 || floor > 1)
        return 0;
    if (floor == (app.dungeon_floor & 1))
        return 1;
    dungeon_change_floor();
    return 1;
}

mw_quest *mw_app_quest(void)
{
    return &app.quest;
}

void mw_app_quest_log(int on)
{
    app.quest_log = on ? 1 : 0;
}

void mw_app_pause(int on)
{
    if (app.scene != 5)
        return;
    app.paused = on ? 1 : 0;
}

#if MW_ENABLE_SCENE_ARCHI
mw_archi *mw_app_archi(void)
{
    ensure_archi();
    return &app.archi;
}

void mw_app_archi_place(int face, fx u, fx v, s32 yaw, s32 pitch)
{
    static const mw_input no_in;
    if (app.scene != 6)
        return;
    ensure_archi();
    app.freecam = 0;
    mw_archi_place(&app.archi, face, u, v, yaw, pitch);
    mw_archi_player_update(&app.archi, &no_in, FX_ONE / 60, &app.cam);
    app.fly_x = app.cam.x;
    app.fly_y = app.cam.y;
    app.fly_z = app.cam.z;
}
#else
mw_archi *mw_app_archi(void) { return MW_NULL; }
void mw_app_archi_place(int face, fx u, fx v, s32 yaw, s32 pitch)
{
    (void)face; (void)u; (void)v; (void)yaw; (void)pitch;
}
#endif
#else
void mw_app_stream_map(int on) { (void)on; }
void mw_app_stream_mark_here(void) {}
s64  mw_app_stream_global_x(void) { return 0; }
s64  mw_app_stream_global_z(void) { return 0; }
int  mw_app_stream_collected(void) { return 0; }
int  mw_app_stream_marks(void) { return 0; }
const mw_rpg *mw_app_rpg(void) { return &app.rpg; }
void mw_app_rpg_inventory(int on) { (void)on; }
void mw_app_rpg_dialog(int npc_type) { (void)npc_type; }
int  mw_app_stream_nearest_enemy(fx *x, fx *z) { (void)x; (void)z; return 0; }
fx   mw_app_stream_height_at(fx x, fx z) { (void)x; (void)z; return 0; }
int  mw_app_town_center(fx *x, fx *z) { (void)x; (void)z; return 0; }
int  mw_app_town_enter(int index) { (void)index; return 0; }
int  mw_app_town_door_info(int index, fx *x, fx *z, s32 *yaw) { (void)index; (void)x; (void)z; (void)yaw; return 0; }
int  mw_app_is_inside(void) { return 0; }
int  mw_app_town_npc_count(void) { return 0; }
int  mw_app_town_npc_pos(int index, fx *x, fx *z) { (void)index; (void)x; (void)z; return 0; }
int  mw_app_town_focus(int index) { (void)index; return 0; }
int  mw_app_dungeon_enter(void) { return 0; }
int  mw_app_dungeon_focus(int what) { (void)what; return 0; }
int  mw_app_is_in_dungeon(void) { return 0; }
int  mw_app_dungeon_floor(void) { return 0; }
int  mw_app_dungeon_set_floor(int floor) { (void)floor; return 0; }
mw_quest *mw_app_quest(void) { return &app.quest; }
void mw_app_quest_log(int on) { (void)on; }
void mw_app_pause(int on) { (void)on; }
mw_archi *mw_app_archi(void) { return MW_NULL; }
void mw_app_archi_place(int face, fx u, fx v, s32 yaw, s32 pitch)
{
    (void)face; (void)u; (void)v; (void)yaw; (void)pitch;
}
#endif /* MW_ENABLE_SCENE_STREAM */




