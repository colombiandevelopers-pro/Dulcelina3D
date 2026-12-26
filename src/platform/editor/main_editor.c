/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * main_editor.c - Editor de proyectos de MOTOR3D.
 *
 * Aplicacion Win32 con controles nativos (sin dependencias externas):
 *   - lista de proyectos (projects\*.mwproj) y cinco tipos de proyecto:
 *     mundo streaming, planetas, mazmorra, poblado e interior;
 *   - nombre, semilla, radio, slots, variante, clima, hora, yaw, pitch y
 *     distancia/zoom editables con validacion y ajuste automatico;
 *   - vista previa viva con el rasterizador del motor para los CINCO tipos
 *     (incluido el poblado, con terreno streaming, casas MDL3, puertas y
 *     vecinos), clima y luz coherentes con el proyecto;
 *   - camara interactiva: arrastrar sobre la vista previa gira yaw/pitch y
 *     la rueda acerca/aleja; boton para volver a la camara por defecto;
 *   - nuevo / guardar / duplicar / borrar / refrescar / renderizar /
 *     exportar PPM / lanzar vista previa en el motor;
 *   - cada proyecto se guarda como texto (MWPROJ 1) y genera un .bat con
 *     los argumentos reales del proyecto (semilla, luz, clima, camara...).
 *
 * Modo CLI:
 *   --list                       lista proyectos
 *   --create <tipo> [nombre] [semilla]
 *   --delete <nombre>
 *   --duplicate <nombre> <nuevo>
 *   --validate <proyecto.mwproj> valida y muestra los argumentos de lanzamiento
 *   --args <proyecto.mwproj>     imprime los argumentos para motor3d.exe
 *   --render <proyecto> <out.ppm> renderiza la vista previa (5 tipos)
 *   --selftest                   autotest (formato, validacion, camara, 5 renders)
 */
#include <windows.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

#include "mw_render.h"
#include "mw_palette.h"
#include "mw_texture.h"
#include "mw_fixed.h"
#include "mw_stream.h"
#include "mw_planet.h"
#include "mw_dungeon.h"
#include "mw_interior.h"
#include "mw_weather.h"
#include "mw_town.h"
#include "mw_model.h"
#include "mw_arena.h"
#include "mw_map.h"
#include "ed_mapwin.h"

#define ED_MAX_PROJECTS 64
#define ED_NAME_MAX     64
#define ED_PATH_MAX     (MAX_PATH + 128)
#define ED_MAX_RADIUS   400
#define ED_MAX_DISTANCE 128
#define ED_TIMER_PREVIEW 1

enum {
    ID_LIST = 100,
    ID_TYPE,
    ID_NAME,
    ID_SEED,
    ID_RADIUS,
    ID_DISTANCE,
    ID_SLOTS,
    ID_VARIANT,
    ID_HOUR,
    ID_WEATHER,
    ID_YAW,
    ID_PITCH,
    ID_NEW,
    ID_SAVE,
    ID_DUPLICATE,
    ID_DELETE,
    ID_PREVIEW,
    ID_REFRESH,
    ID_RENDER,
    ID_EXPORT,
    ID_RESETCAM,
    ID_STATUS,
    ID_HELP,
    ID_MAPS
};

typedef struct {
    int type;
    char name[ED_NAME_MAX];
    unsigned int seed;
    int radius;      /* radio del planeta o metadato del mundo */
    int slots;       /* slots de streaming (metadato de referencia) */
    int variant;     /* planta de mazmorra / tipo de interior (0..1) */
    int weather;     /* 0 claro, 1 lluvia, 2 nieve */
    int hour;        /* 0..23 para el ciclo dia/noche */
    int yaw;         /* 0..4095 */
    int pitch;       /* -2048..2048 */
    int distance;    /* zoom/distancia orbital/altitud extra (0..128) */
} ed_project;

typedef struct {
    const char *id;
    const char *label;
    const char *launch;
    int def_radius;
    int def_slots;
    int def_distance;
    int def_hour;
    int def_yaw;
    int def_pitch;
} ed_type;

static const ed_type k_types[] = {
    { "stream",   "Mundo streaming", "--scene 5",            2, 36,  0, 9, 0,  -40 },
    { "planet",   "Planetas",        "--scene 2",           30,  0,  4, 9, 0, -300 },
    { "dungeon",  "Mazmorra",        "--scene 5 --dungeon",  1,  0,  0, 9, 0,    0 },
    { "town",     "Poblado",         "--scene 5 --town",     1,  0, 34, 9, 0, -340 },
    { "interior", "Interior",        "--scene 5 --inside",   1,  0,  0, 9, 0,    0 }
};
#define ED_TYPE_COUNT ((int)(sizeof(k_types) / sizeof(k_types[0])))

static char g_root[MAX_PATH];
static HWND g_win;
static HWND g_list;
static HWND g_status;
static int g_suppress_events;

/* ------------------------------------------------------------------------- */
/* Utilidades de proyecto                                                    */
/* ------------------------------------------------------------------------- */
static void ed_sanitize(const char *in, char *out, size_t cap)
{
    size_t i = 0;

    for (; *in && i + 1 < cap; ++in) {
        char c = *in;
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '-' || c == '_')
            out[i++] = c;
        else if (c == ' ')
            out[i++] = '_';
    }
    if (i == 0) {
        strncpy(out, "nuevo", cap - 1);
        out[cap - 1] = '\0';
    } else {
        out[i] = '\0';
    }
}

static int ed_type_from_id(const char *id)
{
    int i;
    for (i = 0; i < ED_TYPE_COUNT; ++i)
        if (!strcmp(k_types[i].id, id))
            return i;
    return 0;
}

/* Devuelve el indice del tipo o -1 si el identificador no existe. */
static int ed_type_find(const char *id)
{
    int i;
    for (i = 0; i < ED_TYPE_COUNT; ++i)
        if (!strcmp(k_types[i].id, id))
            return i;
    return -1;
}

static void ed_project_default(ed_project *p, int type)
{
    const ed_type *t;

    memset(p, 0, sizeof(*p));
    if (type < 0 || type >= ED_TYPE_COUNT)
        type = 0;
    t = &k_types[type];
    p->type = type;
    strncpy(p->name, "nuevo", sizeof(p->name) - 1);
    p->seed = 12345u;
    p->radius = t->def_radius;
    p->slots = t->def_slots;
    p->variant = 0;
    p->weather = 0;
    p->hour = t->def_hour;
    p->yaw = t->def_yaw;
    p->pitch = t->def_pitch;
    p->distance = t->def_distance;
}

/*
 * Normaliza y valida un proyecto. Corrige rangos fuera de limite y limpia el
 * nombre (sin caracteres de control ni espacios sobrantes). Devuelve el
 * numero de campos ajustados; si msg no es NULL deja una descripcion legible.
 */
static int ed_project_clamp(ed_project *p, char *msg, size_t cap)
{
    int changed = 0;
    char what[160];
    char clean[ED_NAME_MAX];
    size_t i, o = 0;

    if (msg && cap)
        msg[0] = '\0';
    what[0] = '\0';

    if (p->type < 0 || p->type >= ED_TYPE_COUNT) {
        p->type = 0;
        changed++;
        strncat(what, "tipo ", sizeof(what) - strlen(what) - 1);
    }

    /* Nombre: solo imprimibles, sin espacios al principio/final. */
    for (i = 0; p->name[i] && o + 1 < sizeof(clean); ++i) {
        unsigned char c = (unsigned char)p->name[i];
        if (c >= 32 && c != 127)
            clean[o++] = (char)c;
    }
    clean[o] = '\0';
    while (o > 0 && clean[o - 1] == ' ')
        clean[--o] = '\0';
    {
        size_t start = 0;
        while (clean[start] == ' ')
            ++start;
        if (start > 0)
            memmove(clean, clean + start, strlen(clean + start) + 1);
    }
    if (clean[0] == '\0')
        strcpy(clean, "nuevo");
    if (strcmp(clean, p->name) != 0) {
        strncpy(p->name, clean, sizeof(p->name) - 1);
        p->name[sizeof(p->name) - 1] = '\0';
        changed++;
        strncat(what, "nombre ", sizeof(what) - strlen(what) - 1);
    }

    if (p->radius < 0 || p->radius > ED_MAX_RADIUS) {
        if (p->radius < 0) p->radius = 0;
        if (p->radius > ED_MAX_RADIUS) p->radius = ED_MAX_RADIUS;
        changed++;
        strncat(what, "radio ", sizeof(what) - strlen(what) - 1);
    }
    if (p->type == 1 && p->radius < 5) {
        p->radius = 5;
        changed++;
        strncat(what, "radio(planeta) ", sizeof(what) - strlen(what) - 1);
    }
    if (p->slots < 1) { p->slots = 1; changed++;
        strncat(what, "slots ", sizeof(what) - strlen(what) - 1); }
    if (p->slots > 64) { p->slots = 64; changed++;
        strncat(what, "slots ", sizeof(what) - strlen(what) - 1); }
    if (p->variant < 0 || p->variant > 1) {
        if (p->variant < 0) p->variant = 0;
        if (p->variant > 1) p->variant = 1;
        changed++;
        strncat(what, "variante ", sizeof(what) - strlen(what) - 1);
    }
    if (p->weather < 0 || p->weather > 2) {
        if (p->weather < 0) p->weather = 0;
        if (p->weather > 2) p->weather = 2;
        changed++;
        strncat(what, "clima ", sizeof(what) - strlen(what) - 1);
    }
    if (p->hour < 0 || p->hour > 23) {
        if (p->hour < 0) p->hour = 0;
        if (p->hour > 23) p->hour = 23;
        changed++;
        strncat(what, "hora ", sizeof(what) - strlen(what) - 1);
    }
    {
        int yaw = p->yaw & (MW_TURN - 1);
        if (yaw != p->yaw) {
            p->yaw = yaw;
            changed++;
            strncat(what, "yaw ", sizeof(what) - strlen(what) - 1);
        }
    }
    if (p->pitch < -2048 || p->pitch > 2048) {
        if (p->pitch < -2048) p->pitch = -2048;
        if (p->pitch > 2048) p->pitch = 2048;
        changed++;
        strncat(what, "pitch ", sizeof(what) - strlen(what) - 1);
    }
    if (p->distance < 0 || p->distance > ED_MAX_DISTANCE) {
        if (p->distance < 0) p->distance = 0;
        if (p->distance > ED_MAX_DISTANCE) p->distance = ED_MAX_DISTANCE;
        changed++;
        strncat(what, "distancia ", sizeof(what) - strlen(what) - 1);
    }

    if (changed && msg && cap) {
        snprintf(msg, cap, "Ajustado automaticamente: %s", what);
    }
    return changed;
}

static void ed_path(const char *name, const char *ext, char *out, size_t cap)
{
    char safe[ED_NAME_MAX];
    ed_sanitize(name, safe, sizeof(safe));
    snprintf(out, cap, "%s\\projects\\%s%s", g_root, safe, ext);
}

static int ed_project_write(const ed_project *p, const char *path)
{
    FILE *f = fopen(path, "w");
    if (!f)
        return 0;
    fprintf(f, "MWPROJ 1\n");
    fprintf(f, "type=%s\n", k_types[p->type].id);
    fprintf(f, "name=%s\n", p->name);
    fprintf(f, "seed=%u\n", p->seed);
    fprintf(f, "radius=%d\n", p->radius);
    fprintf(f, "slots=%d\n", p->slots);
    fprintf(f, "variant=%d\n", p->variant);
    fprintf(f, "weather=%d\n", p->weather);
    fprintf(f, "hour=%d\n", p->hour);
    fprintf(f, "yaw=%d\n", p->yaw);
    fprintf(f, "pitch=%d\n", p->pitch);
    fprintf(f, "distance=%d\n", p->distance);
    fclose(f);
    return 1;
}

static void ed_trim(char *s)
{
    size_t n;
    while (*s == ' ' || *s == '\t')
        memmove(s, s + 1, strlen(s));
    n = strlen(s);
    while (n > 0 && (s[n - 1] == ' ' || s[n - 1] == '\t' ||
                     s[n - 1] == '\r' || s[n - 1] == '\n')) {
        s[--n] = '\0';
    }
}

static int ed_project_read(ed_project *p, const char *path)
{
    FILE *f = fopen(path, "r");
    char line[512];
    int version = 0;
    int type = 0;
    int have_distance = 0;

    if (!f)
        return 0;
    ed_project_default(p, 0);
    while (fgets(line, sizeof(line), f)) {
        char *nl = strpbrk(line, "\r\n");
        if (nl) *nl = '\0';
        if (!strncmp(line, "MWPROJ ", 7)) {
            version = atoi(line + 7);
        } else if (!strncmp(line, "type=", 5)) {
            ed_trim(line + 5);
            type = ed_type_from_id(line + 5);
            if (type != p->type) {
                ed_project_default(p, type);
                strncpy(p->name, "nuevo", sizeof(p->name) - 1);
                p->name[sizeof(p->name) - 1] = '\0';
                p->seed = 12345u;
            }
        } else if (!strncmp(line, "name=", 5)) {
            strncpy(p->name, line + 5, sizeof(p->name) - 1);
            p->name[sizeof(p->name) - 1] = '\0';
        } else if (!strncmp(line, "seed=", 5)) {
            p->seed = (unsigned int)strtoul(line + 5, NULL, 0);
        } else if (!strncmp(line, "radius=", 7)) {
            p->radius = atoi(line + 7);
        } else if (!strncmp(line, "slots=", 6)) {
            p->slots = atoi(line + 6);
        } else if (!strncmp(line, "variant=", 8)) {
            p->variant = atoi(line + 8);
        } else if (!strncmp(line, "weather=", 8)) {
            p->weather = atoi(line + 8);
        } else if (!strncmp(line, "hour=", 5)) {
            p->hour = atoi(line + 5);
        } else if (!strncmp(line, "yaw=", 4)) {
            p->yaw = atoi(line + 4);
        } else if (!strncmp(line, "pitch=", 6)) {
            p->pitch = atoi(line + 6);
        } else if (!strncmp(line, "distance=", 9)) {
            p->distance = atoi(line + 9);
            have_distance = 1;
        }
    }
    fclose(f);
    if (version != 1)
        return 0;
    if (!have_distance)
        p->distance = k_types[p->type].def_distance;
    ed_project_clamp(p, NULL, 0);
    return 1;
}

/* Luz global 0..15 segun la hora (misma formula que mw_app). */
static int ed_daylight(int hour)
{
    if (hour < 0) hour = 0;
    if (hour > 23) hour = 23;
    if (hour >= 7 && hour < 19)
        return 15;
    if (hour < 5 || hour >= 21)
        return 4;
    if (hour < 7)
        return 4 + (hour - 5) * 11 / 2;
    return 4 + (21 - hour) * 11 / 2;
}

/*
 * Argumentos reales de lanzamiento del motor para un proyecto. Los usan el
 * .bat, el boton VISTA PREVIA, --args/--validate y el selftest.
 */
static void ed_append_arg(char *out, size_t cap, size_t *used, const char *fmt,
                          ...)
{
    va_list ap;
    int n;

    if (*used >= cap)
        return;
    va_start(ap, fmt);
    n = vsnprintf(out + *used, cap - *used, fmt, ap);
    va_end(ap);
    if (n > 0)
        *used += (size_t)n;
    if (*used > cap - 1)
        *used = cap - 1;
}

static void ed_launch_args(const ed_project *p, char *out, size_t cap)
{
    size_t used;
    ed_project q = *p;

    ed_project_clamp(&q, NULL, 0);
    snprintf(out, cap, "%s", k_types[q.type].launch);
    used = strlen(out);
    ed_append_arg(out, cap, &used, " --seed %u", q.seed);
    ed_append_arg(out, cap, &used, " --light %d", ed_daylight(q.hour));
    if (q.type != 1 && q.type != 4) {
        if (q.weather == 1)
            ed_append_arg(out, cap, &used, " --weather rain");
        else if (q.weather == 2)
            ed_append_arg(out, cap, &used, " --weather snow");
    }
    if (q.type != 1) {
        /* En el poblado la camara por defecto del motor ya encuadra la casa
         * de la plaza; solo se sobreescribe si el proyecto la cambio. */
        int send_view = (q.type != 3) ||
                        (q.yaw != k_types[3].def_yaw) ||
                        (q.pitch != k_types[3].def_pitch);
        if (send_view)
            ed_append_arg(out, cap, &used, " --yaw %d --pitch %d",
                          q.yaw & (MW_TURN - 1), q.pitch);
    }
    if (q.type == 2)
        ed_append_arg(out, cap, &used, " --floor %d", q.variant & 1);
    if (q.type == 4)
        ed_append_arg(out, cap, &used, " --inside-kind %d", q.variant & 1);
}

static void ed_write_bat(const ed_project *p)
{
    char path[ED_PATH_MAX];
    char args[256];
    FILE *f;

    ed_launch_args(p, args, sizeof(args));
    ed_path(p->name, ".bat", path, sizeof(path));
    f = fopen(path, "w");
    if (!f)
        return;
    fprintf(f, "@echo off\r\n");
    fprintf(f, "cd /d \"%%~dp0..\"\r\n");
    fprintf(f, "build\\motor3d.exe %s\r\n", args);
    fprintf(f, "pause\r\n");
    fclose(f);
}

static int ed_scan(char names[][ED_NAME_MAX], int max)
{
    char pattern[ED_PATH_MAX];
    WIN32_FIND_DATAA fd;
    HANDLE h;
    int n = 0;

    snprintf(pattern, sizeof(pattern), "%s\\projects\\*.mwproj", g_root);
    h = FindFirstFileA(pattern, &fd);
    if (h == INVALID_HANDLE_VALUE)
        return 0;
    do {
        char *dot;
        if (n >= max)
            break;
        {
            size_t len = strlen(fd.cFileName);
            if (len >= ED_NAME_MAX)
                len = ED_NAME_MAX - 1;
            memcpy(names[n], fd.cFileName, len);
            names[n][len] = '\0';
        }
        dot = strrchr(names[n], '.');
        if (dot) *dot = '\0';
        n++;
    } while (FindNextFileA(h, &fd));
    FindClose(h);
    return n;
}

/* ------------------------------------------------------------------------- */
/* Vista previa con el motor                                                 */
/* ------------------------------------------------------------------------- */
static u8 g_rgb[MW_FB_PIXELS * 3];
/* Buffer 0x00RRGGBB para el blit DIB de 32 bits (BI_RGB espera B,G,R,0). */
static u32 g_dib[MW_FB_PIXELS];
static int g_has_preview;
static int g_engine_ready;
static mw_stream  g_ed_stream;
static mw_planet  g_ed_planet;
static mw_dungeon g_ed_dungeon;
static mw_interior g_ed_interior;
static mw_town    g_ed_town;
static mw_arena   g_ed_arena;
static u8         g_ed_model_mem[64 * 1024];
static mw_model_asset g_ed_house;
static int g_ed_house_tried;
static int g_ed_house_ok;
static int g_ed_preview_tris;
static u32 g_ed_preview_ms;

static void ed_engine_init(void)
{
    if (g_engine_ready)
        return;
    mw_palette_init();
    mw_textures_init();
    mw_render_init();
    g_engine_ready = 1;
}

static void ed_load_house(void)
{
    char path[ED_PATH_MAX];

    if (g_ed_house_tried)
        return;
    g_ed_house_tried = 1;
    snprintf(path, sizeof(path), "%s\\assets\\models\\world\\house.mdl",
             g_root);
    mw_arena_init(&g_ed_arena, g_ed_model_mem, sizeof(g_ed_model_mem));
    g_ed_house_ok = mw_model_load_file(&g_ed_house, &g_ed_arena, path);
}

static void ed_capture(void)
{
    int i;

    for (i = 0; i < MW_FB_PIXELS; ++i) {
        u32 c = mw_pal_rgb[mw_fb[i]];
        g_rgb[i * 3 + 0] = (u8)((c >> 16) & 0xFF);
        g_rgb[i * 3 + 1] = (u8)((c >> 8) & 0xFF);
        g_rgb[i * 3 + 2] = (u8)(c & 0xFF);
        g_dib[i] = c | 0xFF000000u;
    }
    g_has_preview = 1;
    g_ed_preview_tris = (int)mw_stats.triangles;
}

/* Ilumina interiores/nocturnos con una antorcha en la camara. */
static void ed_torch_if_needed(int type, int light, const mw_camera *cam)
{
    if (type == 2 || type == 4 || light < 10)
        mw_render_add_light(cam->x, cam->y, cam->z, FX(8), 15);
}

/* Busca un claro transitable cerca del origen para el poblado del editor. */
static int ed_town_center(const mw_stream *s, fx *out_x, fx *out_z)
{
    int gx, gz;
    int found = 0;
    fx best = 0;

    for (gz = -48; gz <= 48; gz += 8) {
        for (gx = -48; gx <= 48; gx += 8) {
            fx h = mw_stream_height_at(s, FX(gx), FX(gz));
            if (h >= FX(2) && h <= FX(12)) {
                fx d = fx_dist2d(0, 0, FX(gx), FX(gz));
                if (!found || d < best) {
                    best = d;
                    *out_x = FX(gx);
                    *out_z = FX(gz);
                    found = 1;
                }
            }
        }
    }
    if (!found) {
        *out_x = 0;
        *out_z = 0;
    }
    return found;
}

static void ed_render_town(const ed_project *q, mw_camera *cam, int light,
                           u32 tick, u32 town_tick)
{
    fx cx = 0, cz = 0;
    fx target_y, dist, cp, sp, eye_x, eye_y, eye_z;
    fx ground, fwd_x, fwd_y, fwd_z;
    mw_vec3 eye, fwd, up;
    mw_model_instance inst[MW_TOWN_BUILDINGS];
    int inst_count = 0;
    int i;

    mw_stream_init(&g_ed_stream, q->seed);
    for (i = 0; i < 40; ++i)
        mw_stream_update(&g_ed_stream, 0, 0);
    ed_town_center(&g_ed_stream, &cx, &cz);
    mw_stream_update(&g_ed_stream, cx, cz);

    mw_town_generate(&g_ed_town, mw_stream_worldpos(&g_ed_stream, cx, cz),
                     q->seed ^ 0x70A11u);

    for (i = 0; i < g_ed_town.count; ++i) {
        mw_town_building *b = &g_ed_town.b[i];
        s64 lx64 = b->pos.x - mw_stream_global_x(&g_ed_stream, 0);
        s64 lz64 = b->pos.z - mw_stream_global_z(&g_ed_stream, 0);
        fx lx = (fx)lx64;
        fx lz = (fx)lz64;
        fx h = mw_stream_height_at(&g_ed_stream, lx, lz);
        if (h < FX(1) || h > FX(20))
            b->valid = 0;
    }

    ground = mw_stream_height_at(&g_ed_stream, cx, cz);
    if (ground < MW_SEA_LEVEL)
        ground = MW_SEA_LEVEL;
    target_y = ground + FX(2.2);

    dist = FX(q->distance > 0 ? q->distance : k_types[3].def_distance);
    if (dist > FX(60))
        dist = FX(60);
    if (dist < FX(6))
        dist = FX(6);
    cp = fx_cos(q->pitch);
    sp = fx_sin(q->pitch);
    fwd_x = fx_mul(fx_sin(q->yaw), cp);
    fwd_y = sp;
    fwd_z = fx_mul(fx_cos(q->yaw), cp);
    eye_x = cx - fx_mul(fwd_x, dist);
    eye_y = target_y - fx_mul(fwd_y, dist);
    eye_z = cz - fx_mul(fwd_z, dist);

    ground = mw_stream_height_at(&g_ed_stream, eye_x, eye_z);
    if (ground < MW_SEA_LEVEL)
        ground = MW_SEA_LEVEL;
    if (eye_y < ground + FX(1.4))
        eye_y = ground + FX(1.4);

    eye = mw_vec3_make(eye_x, eye_y, eye_z);
    fwd = mw_vec3_make(cx - eye_x, target_y - eye_y, cz - eye_z);
    up = mw_vec3_make(0, FX_ONE, 0);
    memset(cam, 0, sizeof(*cam));
    cam->focal = FX(MW_FOCAL);
    mw_camera_set_basis(cam, eye, fwd, up);

    mw_render_begin(cam);
    ed_torch_if_needed(q->type, light, cam);
    mw_stream_render(&g_ed_stream, cam, tick);

    ed_load_house();
    for (i = 0; i < g_ed_town.count; ++i) {
        const mw_town_building *b = &g_ed_town.b[i];
        fx lx, lz, h, scale;
        fx dx, dz, dy;

        if (!b->valid)
            continue;
        lx = (fx)(b->pos.x - mw_stream_global_x(&g_ed_stream, 0));
        lz = (fx)(b->pos.z - mw_stream_global_z(&g_ed_stream, 0));
        h = mw_stream_height_at(&g_ed_stream, lx, lz);
        scale = b->scale;
        if (g_ed_house_ok) {
            mw_vec3 mn, mx;
            mw_model_bounds(&g_ed_house, 0, FX_ONE, &mn, &mx);
            inst[inst_count].pos.x = lx - fx_mul((mn.x + mx.x) / 2, scale);
            inst[inst_count].pos.y = h - fx_mul(mn.y, scale);
            inst[inst_count].pos.z = lz - fx_mul((mn.z + mx.z) / 2, scale);
            inst[inst_count].yaw = b->yaw;
            inst[inst_count].pitch = 0;
            inst[inst_count].roll = 0;
            inst[inst_count].scale = scale;
            inst_count++;
        } else {
            mw_render_billboard(lx, h, lz, FX(5), FX(4), MW_TEX_WALL_A, 12,
                                0);
        }
        dx = (fx)(b->door.x - mw_stream_global_x(&g_ed_stream, 0));
        dz = (fx)(b->door.z - mw_stream_global_z(&g_ed_stream, 0));
        dy = mw_stream_height_at(&g_ed_stream, dx, dz);
        mw_render_billboard(dx, dy, dz, FX(1.6), FX(2.6), MW_TEX_WALL_B,
                            9, 0);
    }
    if (g_ed_house_ok && inst_count > 0)
        mw_model_draw_instances(&g_ed_house, 0, inst, inst_count, 15, -1);

    for (i = 0; i < g_ed_town.npc_count; ++i) {
        mw_worldpos np;
        fx lx, lz, h;
        if (!g_ed_town.npc[i].valid)
            continue;
        mw_town_npc_pos(&g_ed_town.npc[i], town_tick, &np);
        lx = (fx)(np.x - mw_stream_global_x(&g_ed_stream, 0));
        lz = (fx)(np.z - mw_stream_global_z(&g_ed_stream, 0));
        h = mw_stream_height_at(&g_ed_stream, lx, lz);
        mw_render_billboard(lx, h, lz, FX(1.8), FX(1.9), MW_TEX_NPC,
                            (u8)(10 + (g_ed_town.npc[i].kind & 3)), 0);
    }
}

/*
 * Renderiza la vista previa descrita por el proyecto (los 5 tipos).
 * Devuelve 1 si hay imagen en g_rgb; deja un mensaje en err si falla.
 */
static int ed_render_preview(const ed_project *p, char *err, size_t errcap)
{
    ed_project q = *p;
    mw_camera cam;
    mw_weather weather;
    int i, light;
    u32 t0, tick, town_tick;
    int ok = 1;

    ed_project_clamp(&q, NULL, 0);
    ed_engine_init();
    g_has_preview = 0;
    if (err && errcap)
        err[0] = '\0';
    t0 = GetTickCount();

    memset(&cam, 0, sizeof(cam));
    cam.focal = FX(MW_FOCAL);
    cam.yaw = q.yaw & (MW_TURN - 1);
    cam.pitch = q.pitch;
    light = ed_daylight(q.hour);
    mw_render_set_light(light);

    tick = (u32)q.hour * 1000u;
    town_tick = (u32)(((q.hour - 9 + 24) % 24) * 30000 + 4200);

    switch (q.type) {
    case 0: {   /* mundo streaming */
        fx gy;
        mw_stream_init(&g_ed_stream, q.seed);
        for (i = 0; i < 40; ++i)
            mw_stream_update(&g_ed_stream, 0, 0);
        gy = mw_stream_height_at(&g_ed_stream, 0, 0);
        if (gy < MW_SEA_LEVEL)
            gy = MW_SEA_LEVEL;
        cam.x = 0;
        cam.y = gy + MW_EYE_HEIGHT + FX(q.distance);
        cam.z = 0;
        mw_render_begin(&cam);
        ed_torch_if_needed(q.type, light, &cam);
        mw_stream_render(&g_ed_stream, &cam, tick);
        break;
    }
    case 1: {   /* planetas */
        fx R = FX(q.radius > 4 ? q.radius : 5);
        int alt = 3 + q.distance;
        fx cp, sp;
        mw_vec3 pos, up, fwd;
        if (alt > q.radius)
            alt = q.radius;
        mw_planet_init(&g_ed_planet, R, q.seed);
        mw_planet_cache_clear();
        pos = mw_vec3_make(0, R + FX(alt), 0);
        up = mw_vec3_make(0, FX_ONE, 0);
        cp = fx_cos(q.pitch);
        sp = fx_sin(q.pitch);
        fwd = mw_vec3_make(fx_mul(fx_sin(q.yaw), cp), sp,
                           fx_mul(fx_cos(q.yaw), cp));
        mw_camera_set_basis(&cam, pos, fwd, up);
        cam.space = 1;
        mw_render_begin(&cam);
        ed_torch_if_needed(q.type, light, &cam);
        mw_planet_render(&g_ed_planet, &cam);
        break;
    }
    case 2:     /* mazmorra */
        mw_dungeon_build(&g_ed_dungeon,
                         q.seed + (u32)q.variant * 7919u);
        cam.x = g_ed_dungeon.start_x;
        cam.y = MW_EYE_HEIGHT;
        cam.z = g_ed_dungeon.start_z;
        mw_render_begin(&cam);
        ed_torch_if_needed(q.type, light, &cam);
        mw_dungeon_render(&g_ed_dungeon, &cam, tick);
        break;
    case 3:     /* poblado */
        ed_render_town(&q, &cam, light, tick, town_tick);
        break;
    case 4:     /* interior */
        mw_interior_build(&g_ed_interior, q.variant & 1);
        cam.x = 0;
        cam.y = MW_EYE_HEIGHT;
        cam.z = FX(-4);
        mw_render_begin(&cam);
        ed_torch_if_needed(q.type, light, &cam);
        mw_interior_render(&g_ed_interior, &cam);
        break;
    default:
        ok = 0;
        break;
    }

    if (!ok) {
        if (err && errcap)
            snprintf(err, errcap, "Tipo de proyecto no soportado.");
        return 0;
    }

    /* Clima solo al aire libre (mundo streaming y poblado), como en mw_app. */
    if (q.type == 0 || q.type == 3) {
        mw_weather_set(&weather, q.weather, 0xBEEFu);
        for (i = 0; i < 8; ++i)
            mw_weather_update(&weather, FX_ONE / 60, (u32)(i * 16));
        mw_weather_render(&weather, &cam);
    }

    ed_capture();
    g_ed_preview_ms = GetTickCount() - t0;
    if (mw_stats.triangles == 0) {
        if (err && errcap)
            snprintf(err, errcap, "La vista previa no dibujo geometria.");
        return 0;
    }
    return 1;
}

static int ed_write_ppm(const char *path)
{
    FILE *f;

    if (!g_has_preview)
        return 0;
    f = fopen(path, "wb");
    if (!f)
        return 0;
    fprintf(f, "P6\n%d %d\n255\n", MW_SCREEN_W, MW_SCREEN_H);
    fwrite(g_rgb, 1, sizeof(g_rgb), f);
    fclose(f);
    return 1;
}

/* ------------------------------------------------------------------------- */
/* GUI                                                                       */
/* ------------------------------------------------------------------------- */
static HWND ed_mk(const char *cls, const char *text, DWORD style,
                  int x, int y, int w, int h, int id)
{
    return CreateWindowExA(0, cls, text, WS_CHILD | WS_VISIBLE | style,
                           x, y, w, h, g_win, (HMENU)(INT_PTR)id,
                           GetModuleHandleA(NULL), NULL);
}

static void ed_status(const char *text)
{
    SetWindowTextA(g_status, text);
}

static void ed_schedule_preview(int ms)
{
    if (g_suppress_events || !g_win)
        return;
    KillTimer(g_win, ED_TIMER_PREVIEW);
    SetTimer(g_win, ED_TIMER_PREVIEW, (UINT)ms, NULL);
}

static void ed_refresh(void)
{
    char names[ED_MAX_PROJECTS][ED_NAME_MAX];
    int n = ed_scan(names, ED_MAX_PROJECTS);
    int i;

    g_suppress_events++;
    SendMessageA(g_list, LB_RESETCONTENT, 0, 0);
    for (i = 0; i < n; ++i)
        SendMessageA(g_list, LB_ADDSTRING, 0, (LPARAM)names[i]);
    g_suppress_events--;
}

static void ed_fill_fields(const ed_project *p)
{
    g_suppress_events++;
    SendDlgItemMessageA(g_win, ID_TYPE, CB_SETCURSEL, (WPARAM)p->type, 0);
    SetDlgItemTextA(g_win, ID_NAME, p->name);
    SetDlgItemInt(g_win, ID_SEED, p->seed, FALSE);
    SetDlgItemInt(g_win, ID_RADIUS, (UINT)p->radius, TRUE);
    SetDlgItemInt(g_win, ID_DISTANCE, (UINT)p->distance, TRUE);
    SetDlgItemInt(g_win, ID_SLOTS, (UINT)p->slots, TRUE);
    SetDlgItemInt(g_win, ID_VARIANT, (UINT)p->variant, TRUE);
    SendDlgItemMessageA(g_win, ID_WEATHER, CB_SETCURSEL, (WPARAM)p->weather, 0);
    SetDlgItemInt(g_win, ID_HOUR, (UINT)p->hour, TRUE);
    SetDlgItemInt(g_win, ID_YAW, (UINT)p->yaw, TRUE);
    SetDlgItemInt(g_win, ID_PITCH, (UINT)(INT_PTR)p->pitch, TRUE);
    g_suppress_events--;
}

static void ed_read_fields(ed_project *p)
{
    int sel;

    memset(p, 0, sizeof(*p));
    sel = (int)SendDlgItemMessageA(g_win, ID_TYPE, CB_GETCURSEL, 0, 0);
    p->type = (sel >= 0 && sel < ED_TYPE_COUNT) ? sel : 0;
    GetDlgItemTextA(g_win, ID_NAME, p->name, sizeof(p->name));
    p->seed = (unsigned int)GetDlgItemInt(g_win, ID_SEED, NULL, FALSE);
    p->radius = (int)GetDlgItemInt(g_win, ID_RADIUS, NULL, TRUE);
    p->distance = (int)GetDlgItemInt(g_win, ID_DISTANCE, NULL, TRUE);
    p->slots = (int)GetDlgItemInt(g_win, ID_SLOTS, NULL, TRUE);
    p->variant = (int)GetDlgItemInt(g_win, ID_VARIANT, NULL, TRUE);
    p->weather = (int)SendDlgItemMessageA(g_win, ID_WEATHER, CB_GETCURSEL, 0, 0);
    if (p->weather < 0)
        p->weather = 0;
    p->hour = (int)GetDlgItemInt(g_win, ID_HOUR, NULL, TRUE);
    p->yaw = (int)GetDlgItemInt(g_win, ID_YAW, NULL, TRUE) & (MW_TURN - 1);
    p->pitch = (int)GetDlgItemInt(g_win, ID_PITCH, NULL, TRUE);
}

static void ed_do_render(void);

static void ed_do_new(void)
{
    ed_project p;
    int sel = (int)SendDlgItemMessageA(g_win, ID_TYPE, CB_GETCURSEL, 0, 0);

    ed_project_default(&p, sel);
    ed_fill_fields(&p);
    ed_status("Proyecto nuevo: ajusta los campos. La vista previa se "
              "actualiza sola al editar.");
    ed_do_render();
}

static void ed_do_save(void)
{
    ed_project p;
    char path[ED_PATH_MAX];
    char clamp_msg[200];
    char msg[280];

    ed_read_fields(&p);
    if (p.name[0] == '\0') {
        ed_status("Falta el nombre del proyecto.");
        return;
    }
    ed_project_clamp(&p, clamp_msg, sizeof(clamp_msg));
    ed_fill_fields(&p);
    ed_path(p.name, ".mwproj", path, sizeof(path));
    if (!ed_project_write(&p, path)) {
        ed_status("No pude escribir el proyecto.");
        return;
    }
    ed_write_bat(&p);
    ed_refresh();
    if (clamp_msg[0])
        snprintf(msg, sizeof(msg), "Guardado con ajustes: %s", clamp_msg);
    else
        snprintf(msg, sizeof(msg),
                 "Guardado. Tambien se genero el .bat de lanzamiento.");
    ed_status(msg);
}

static void ed_do_duplicate(void)
{
    ed_project p, copy;
    char path[ED_PATH_MAX];
    char base[56];
    int n;

    ed_read_fields(&p);
    if (p.name[0] == '\0') {
        ed_status("Falta el nombre del proyecto.");
        return;
    }
    ed_project_clamp(&p, NULL, 0);
    copy = p;
    snprintf(base, sizeof(base), "%.48s_copia", p.name);
    for (n = 1; n < 100; ++n) {
        char safe[ED_NAME_MAX];
        if (n == 1)
            snprintf(copy.name, sizeof(copy.name), "%.54s", base);
        else
            snprintf(copy.name, sizeof(copy.name), "%.52s%d", base, n);
        ed_sanitize(copy.name, safe, sizeof(safe));
        ed_path(safe, ".mwproj", path, sizeof(path));
        if (GetFileAttributesA(path) == INVALID_FILE_ATTRIBUTES)
            break;
    }
    if (n >= 100) {
        ed_status("No encontre un nombre libre para la copia.");
        return;
    }
    ed_path(copy.name, ".mwproj", path, sizeof(path));
    if (!ed_project_write(&copy, path)) {
        ed_status("No pude escribir la copia.");
        return;
    }
    ed_write_bat(&copy);
    ed_fill_fields(&copy);
    ed_refresh();
    ed_status("Proyecto duplicado y guardado como copia.");
    ed_do_render();
}

static void ed_do_delete(void)
{
    int sel = (int)SendMessageA(g_list, LB_GETCURSEL, 0, 0);
    char name[ED_NAME_MAX];
    char path[ED_PATH_MAX];

    if (sel < 0) {
        ed_status("Selecciona un proyecto de la lista.");
        return;
    }
    SendMessageA(g_list, LB_GETTEXT, (WPARAM)sel, (LPARAM)name);
    if (MessageBoxA(g_win, "Borrar el proyecto seleccionado (.mwproj y .bat)?",
                    "Borrar proyecto", MB_YESNO | MB_ICONQUESTION) != IDYES)
        return;
    ed_path(name, ".mwproj", path, sizeof(path));
    DeleteFileA(path);
    ed_path(name, ".bat", path, sizeof(path));
    DeleteFileA(path);
    ed_refresh();
    ed_status("Proyecto borrado.");
}

static void ed_do_preview(void)
{
    ed_project p;
    char args[256];
    char cmd[ED_PATH_MAX + 300];
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;

    ed_read_fields(&p);
    ed_launch_args(&p, args, sizeof(args));
    snprintf(cmd, sizeof(cmd), "\"%s\\build\\motor3d.exe\" %s",
             g_root, args);

    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, g_root,
                        &si, &pi)) {
        MessageBoxA(g_win,
                    "No pude lanzar build\\motor3d.exe.\n"
                    "Compila el motor primero (mingw32-make).",
                    "Vista previa", MB_ICONWARNING);
        return;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    ed_status("Vista previa lanzada con los parametros del proyecto.");
}

static void ed_do_render(void)
{
    ed_project p;
    char err[200];
    char msg[260];

    ed_read_fields(&p);
    if (ed_render_preview(&p, err, sizeof(err))) {
        snprintf(msg, sizeof(msg), "Vista previa: %d tris, %u ms.",
                 g_ed_preview_tris, (unsigned)g_ed_preview_ms);
        ed_status(msg);
        InvalidateRect(g_win, NULL, FALSE);
    } else {
        ed_status(err[0] ? err : "No se pudo renderizar.");
    }
}

static void ed_do_export(void)
{
    ed_project p;
    char path[ED_PATH_MAX];
    char msg[280];

    ed_read_fields(&p);
    if (!g_has_preview)
        ed_do_render();
    if (!g_has_preview) {
        ed_status("No hay vista previa que exportar.");
        return;
    }
    ed_project_clamp(&p, NULL, 0);
    ed_path(p.name, ".ppm", path, sizeof(path));
    if (!ed_write_ppm(path)) {
        ed_status("No pude escribir el PPM.");
        return;
    }
    snprintf(msg, sizeof(msg), "Exportado: projects\\%s.ppm",
             p.name[0] ? p.name : "nuevo");
    ed_status(msg);
}

static void ed_do_reset_cam(void)
{
    ed_project p;

    ed_read_fields(&p);
    p.yaw = k_types[p.type].def_yaw;
    p.pitch = k_types[p.type].def_pitch;
    p.distance = k_types[p.type].def_distance;
    ed_fill_fields(&p);
    ed_do_render();
}

static void ed_do_type_changed(void)
{
    ed_project p;
    int sel = (int)SendDlgItemMessageA(g_win, ID_TYPE, CB_GETCURSEL, 0, 0);
    char name[ED_NAME_MAX];
    unsigned int seed;

    ed_read_fields(&p);
    snprintf(name, sizeof(name), "%s", p.name);
    seed = p.seed;
    ed_project_default(&p, sel);
    snprintf(p.name, sizeof(p.name), "%s", name);
    p.seed = seed;
    ed_fill_fields(&p);
    ed_schedule_preview(30);
}

static void ed_load_selected(void)
{
    int sel = (int)SendMessageA(g_list, LB_GETCURSEL, 0, 0);
    char name[ED_NAME_MAX];
    char path[ED_PATH_MAX];
    ed_project p;

    if (sel < 0)
        return;
    SendMessageA(g_list, LB_GETTEXT, (WPARAM)sel, (LPARAM)name);
    ed_path(name, ".mwproj", path, sizeof(path));
    if (ed_project_read(&p, path)) {
        ed_fill_fields(&p);
        ed_do_render();
        ed_status("Proyecto cargado. La vista previa se actualiza al editar.");
    } else {
        ed_status("No pude leer el proyecto (formato o version invalidos).");
    }
}

/* Arrastre y rueda sobre la vista previa: camara interactiva. */
static int g_dragging;
static int g_drag_x, g_drag_y;
static int g_drag_yaw, g_drag_pitch, g_drag_type;

static int ed_in_preview(int x, int y)
{
    return x >= 10 && x < 650 && y >= 10 && y < 410;
}

static LRESULT CALLBACK ed_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_COMMAND:
        switch (LOWORD(wp)) {
        case ID_LIST:
            if (HIWORD(wp) == LBN_SELCHANGE)
                ed_load_selected();
            return 0;
        case ID_TYPE:
            if (HIWORD(wp) == CBN_SELCHANGE)
                ed_do_type_changed();
            return 0;
        case ID_WEATHER:
            if (HIWORD(wp) == CBN_SELCHANGE)
                ed_schedule_preview(60);
            return 0;
        case ID_NEW:      ed_do_new(); break;
        case ID_SAVE:     ed_do_save(); break;
        case ID_DUPLICATE: ed_do_duplicate(); break;
        case ID_DELETE:   ed_do_delete(); break;
        case ID_PREVIEW:  ed_do_preview(); break;
        case ID_REFRESH:  ed_refresh(); ed_status("Lista actualizada."); break;
        case ID_RENDER:   ed_do_render(); break;
        case ID_EXPORT:   ed_do_export(); break;
        case ID_RESETCAM: ed_do_reset_cam(); break;
        case ID_MAPS:     edm_open(NULL); break;
        default:
            if (LOWORD(wp) >= ID_NAME && LOWORD(wp) <= ID_PITCH &&
                HIWORD(wp) == EN_CHANGE) {
                ed_schedule_preview(180);
                return 0;
            }
            break;
        }
        return 0;
    case WM_TIMER:
        if (wp == ED_TIMER_PREVIEW) {
            KillTimer(hwnd, ED_TIMER_PREVIEW);
            if (g_dragging)
                ed_do_render();
            else
                ed_do_render();
        }
        return 0;
    case WM_LBUTTONDOWN: {
        int x = (int)(short)LOWORD(lp);
        int y = (int)(short)HIWORD(lp);
        ed_project p;
        if (ed_in_preview(x, y)) {
            ed_read_fields(&p);
            g_dragging = 1;
            g_drag_x = x;
            g_drag_y = y;
            g_drag_yaw = p.yaw;
            g_drag_pitch = p.pitch;
            g_drag_type = p.type;
            SetCapture(hwnd);
            return 0;
        }
        break;
    }
    case WM_MOUSEMOVE:
        if (g_dragging) {
            int x = (int)(short)LOWORD(lp);
            int y = (int)(short)HIWORD(lp);
            int yaw = (g_drag_yaw - (x - g_drag_x) * 4) & (MW_TURN - 1);
            int pitch = g_drag_pitch +
                        ((g_drag_type == 3) ? (y - g_drag_y) * 3
                                            : -(y - g_drag_y) * 3);
            if (pitch < -2048) pitch = -2048;
            if (pitch > 2048) pitch = 2048;
            g_suppress_events++;
            SetDlgItemInt(g_win, ID_YAW, (UINT)yaw, TRUE);
            SetDlgItemInt(g_win, ID_PITCH, (UINT)(INT_PTR)pitch, TRUE);
            g_suppress_events--;
            KillTimer(hwnd, ED_TIMER_PREVIEW);
            SetTimer(hwnd, ED_TIMER_PREVIEW, 55, NULL);
            return 0;
        }
        break;
    case WM_LBUTTONUP:
        if (g_dragging) {
            g_dragging = 0;
            ReleaseCapture();
            ed_do_render();
            return 0;
        }
        break;
    case WM_MOUSEWHEEL:
        if (g_has_preview) {
            POINT pt;
            RECT pr;
            pt.x = (int)(short)LOWORD(lp);
            pt.y = (int)(short)HIWORD(lp);
            ScreenToClient(hwnd, &pt);
            pr.left = 10; pr.top = 10; pr.right = 650; pr.bottom = 410;
            if (PtInRect(&pr, pt)) {
                ed_project p;
                int delta = (int)(short)HIWORD(wp);
                int step = delta / WHEEL_DELTA;
                if (step == 0 && delta != 0)
                    step = delta > 0 ? 1 : -1;
                ed_read_fields(&p);
                if (p.type == 3) {
                    p.distance -= step * 3;
                    if (p.distance < 6)
                        p.distance = 6;
                } else if (p.type == 0 || p.type == 1) {
                    p.distance += step * 3;
                    if (p.distance < 0)
                        p.distance = 0;
                } else {
                    break;
                }
                if (p.distance > ED_MAX_DISTANCE)
                    p.distance = ED_MAX_DISTANCE;
                g_suppress_events++;
                SetDlgItemInt(g_win, ID_DISTANCE, (UINT)p.distance, TRUE);
                g_suppress_events--;
                ed_do_render();
                return 0;
            }
        }
        break;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        RECT box;

        box.left = 10;
        box.top = 10;
        box.right = 650;
        box.bottom = 410;
        if (g_has_preview) {
            BITMAPINFO bi;

            memset(&bi, 0, sizeof(bi));
            bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bi.bmiHeader.biWidth = MW_SCREEN_W;
            bi.bmiHeader.biHeight = -MW_SCREEN_H;
            bi.bmiHeader.biPlanes = 1;
            bi.bmiHeader.biBitCount = 32;
            bi.bmiHeader.biCompression = BI_RGB;
            SetStretchBltMode(dc, COLORONCOLOR);
            StretchDIBits(dc, 10, 10, 640, 400, 0, 0,
                          MW_SCREEN_W, MW_SCREEN_H, g_dib, &bi,
                          DIB_RGB_COLORS, SRCCOPY);
        } else {
            FillRect(dc, &box, (HBRUSH)GetStockObject(BLACK_BRUSH));
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(200, 200, 200));
            DrawTextA(dc, "Sin vista previa: pulsa RENDERIZAR", -1, &box,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_DESTROY:
        KillTimer(hwnd, ED_TIMER_PREVIEW);
        g_win = NULL;
        edm_window_closed();
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

static int ed_gui_create(void)
{
    WNDCLASSA wc;
    int i;
    HFONT font;
    static const struct { int id; const char *text; int x, y, w, h; } items[] = {
        { ID_NEW, "NUEVO", 665, 397, 101, 25 },
        { ID_SAVE, "GUARDAR", 772, 397, 101, 25 },
        { ID_DUPLICATE, "DUPLICAR", 879, 397, 106, 25 },
        { ID_DELETE, "BORRAR", 665, 427, 101, 25 },
        { ID_RENDER, "RENDERIZAR", 772, 427, 101, 25 },
        { ID_EXPORT, "EXPORTAR", 879, 427, 106, 25 },
        { ID_PREVIEW, "VISTA PREVIA", 665, 457, 101, 25 },
        { ID_REFRESH, "REFRESCAR", 772, 457, 101, 25 },
        { ID_RESETCAM, "CENTRAR CAMARA", 825, 361, 160, 24 },
        { ID_MAPS, "EDITOR DE MAPAS", 879, 457, 106, 25 }
    };

    if (g_win) {
        SetForegroundWindow(g_win);
        return 0;
    }
    SetProcessDPIAware();      /* ventana de 1010 px reales en pantallas HiDPI */
    CreateDirectoryA("projects", NULL);

    memset(&wc, 0, sizeof(wc));
    wc.lpfnWndProc = ed_proc;
    wc.hInstance = GetModuleHandleA(NULL);
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);
    wc.hbrBackground = (HBRUSH)(COLOR_WINDOW + 1);
    wc.lpszClassName = "MW3D_EDITOR";
    RegisterClassA(&wc);
    g_dragging = 0;

    g_win = CreateWindowExA(0, "MW3D_EDITOR",
                           "MOTOR3D - Editor de mapas y proyectos",
                           WS_OVERLAPPEDWINDOW & ~WS_MAXIMIZEBOX &
                           ~WS_THICKFRAME,
                           CW_USEDEFAULT, CW_USEDEFAULT, 1010, 605,
                           NULL, NULL, wc.hInstance, NULL);
    if (!g_win)
        return 1;
    edm_window_opened();

    g_list = ed_mk("LISTBOX", "", WS_BORDER | WS_VSCROLL | LBS_NOTIFY,
                   665, 10, 320, 118, ID_LIST);

    ed_mk("STATIC", "Tipo de proyecto:", 0, 665, 133, 200, 16, 0);
    ed_mk("COMBOBOX", "", CBS_DROPDOWNLIST | WS_VSCROLL,
          665, 149, 320, 160, ID_TYPE);
    for (i = 0; i < ED_TYPE_COUNT; ++i)
        SendDlgItemMessageA(g_win, ID_TYPE, CB_ADDSTRING, 0,
                            (LPARAM)k_types[i].label);
    SendDlgItemMessageA(g_win, ID_TYPE, CB_SETCURSEL, 0, 0);

    ed_mk("STATIC", "Nombre del proyecto:", 0, 665, 178, 200, 16, 0);
    ed_mk("EDIT", "", WS_BORDER | ES_AUTOHSCROLL,
          665, 193, 320, 20, ID_NAME);

    ed_mk("STATIC", "Semilla:", 0, 665, 219, 95, 16, 0);
    ed_mk("STATIC", "Radio:", 0, 765, 219, 95, 16, 0);
    ed_mk("STATIC", "Distancia/zoom:", 0, 865, 219, 120, 16, 0);
    ed_mk("EDIT", "", WS_BORDER | ES_NUMBER, 665, 234, 95, 20, ID_SEED);
    ed_mk("EDIT", "", WS_BORDER | ES_NUMBER, 765, 234, 95, 20, ID_RADIUS);
    ed_mk("EDIT", "", WS_BORDER | ES_NUMBER, 865, 234, 120, 20, ID_DISTANCE);

    ed_mk("STATIC", "Slots:", 0, 665, 260, 95, 16, 0);
    ed_mk("STATIC", "Variante (0-1):", 0, 765, 260, 95, 16, 0);
    ed_mk("STATIC", "Hora (0-23):", 0, 865, 260, 120, 16, 0);
    ed_mk("EDIT", "", WS_BORDER | ES_NUMBER, 665, 275, 95, 20, ID_SLOTS);
    ed_mk("EDIT", "", WS_BORDER | ES_NUMBER, 765, 275, 95, 20, ID_VARIANT);
    ed_mk("EDIT", "", WS_BORDER | ES_NUMBER, 865, 275, 120, 20, ID_HOUR);

    ed_mk("STATIC", "Clima:", 0, 665, 301, 175, 16, 0);
    ed_mk("STATIC", "Yaw (0-4095):", 0, 850, 301, 135, 16, 0);
    ed_mk("COMBOBOX", "", CBS_DROPDOWNLIST | WS_VSCROLL,
          665, 317, 175, 120, ID_WEATHER);
    SendDlgItemMessageA(g_win, ID_WEATHER, CB_ADDSTRING, 0,
                        (LPARAM)"DESPEJADO");
    SendDlgItemMessageA(g_win, ID_WEATHER, CB_ADDSTRING, 0, (LPARAM)"LLUVIA");
    SendDlgItemMessageA(g_win, ID_WEATHER, CB_ADDSTRING, 0, (LPARAM)"NIEVE");
    SendDlgItemMessageA(g_win, ID_WEATHER, CB_SETCURSEL, 0, 0);
    ed_mk("EDIT", "", WS_BORDER | ES_NUMBER, 850, 317, 135, 20, ID_YAW);

    ed_mk("STATIC", "Pitch (-2048..2048):", 0, 665, 343, 160, 16, 0);
    ed_mk("EDIT", "", WS_BORDER, 665, 362, 150, 20, ID_PITCH);

    for (i = 0; i < (int)(sizeof(items) / sizeof(items[0])); ++i) {
        ed_mk("BUTTON", items[i].text, BS_PUSHBUTTON, items[i].x, items[i].y,
              items[i].w, items[i].h, items[i].id);
    }

    g_status = ed_mk("STATIC",
                     "Elige un tipo, ajusta las caracteristicas y pulsa "
                     "RENDERIZAR o GUARDAR.",
                     SS_LEFT, 665, 489, 320, 68, ID_STATUS);
    ed_mk("STATIC",
          "Vista previa en vivo para los 5 tipos de proyecto.\n"
          "Arrastra con el raton sobre la imagen para girar la camara\n"
          "(yaw/pitch); usa la rueda para acercar o alejar.\n"
          "El .bat y VISTA PREVIA usan la semilla, luz, clima y camara\n"
          "del proyecto. EXPORTAR guarda projects\\<nombre>.ppm.",
          0, 10, 420, 640, 100, ID_HELP);

    font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    SendMessageA(g_list, WM_SETFONT, (WPARAM)font, TRUE);
    for (i = ID_LIST; i <= ID_STATUS; ++i) {
        HWND h = GetDlgItem(g_win, i);
        if (h)
            SendMessageA(h, WM_SETFONT, (WPARAM)font, TRUE);
    }

    ShowWindow(g_win, SW_SHOW);
    UpdateWindow(g_win);
    ed_refresh();

    {
        ed_project p;
        ed_project_default(&p, 0);
        ed_fill_fields(&p);
    }
    ed_do_render();
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Modo CLI                                                                  */
/* ------------------------------------------------------------------------- */
static void ed_find_root(void)
{
    char cwd[MAX_PATH];

    GetCurrentDirectoryA(MAX_PATH, cwd);
    snprintf(g_root, sizeof(g_root), "%s", cwd);
    if (GetFileAttributesA("build\\motor3d.exe") == INVALID_FILE_ATTRIBUTES) {
        if (GetFileAttributesA("..\\build\\motor3d.exe") !=
            INVALID_FILE_ATTRIBUTES) {
            char parent[ED_PATH_MAX];
            snprintf(parent, sizeof(parent), "%s\\..", cwd);
            lstrcpynA(g_root, parent, sizeof(g_root));
        }
    }
}

static u32 ed_rgb_hash(void)
{
    u32 h = 2166136261u;
    size_t i;

    for (i = 0; i < sizeof(g_rgb); ++i) {
        h ^= g_rgb[i];
        h *= 16777619u;
    }
    return h;
}

static int ed_rgb_colors(void)
{
    u8 seen[256];
    int i, n = 0;

    memset(seen, 0, sizeof(seen));
    for (i = 0; i < MW_FB_PIXELS; ++i)
        seen[mw_fb[i]] = 1;
    for (i = 0; i < 256; ++i)
        n += seen[i];
    return n;
}

static int ed_selftest(void)
{
    int fails = 0;
    int t;
    ed_project a, b;
    char path[ED_PATH_MAX] = "projects\\__selftest__.mwproj";
    char msg[200];
    char args[256];

    CreateDirectoryA("projects", NULL);

    /* 1. Roundtrip de los 5 tipos con todos los campos. */
    for (t = 0; t < ED_TYPE_COUNT; ++t) {
        ed_project_default(&a, t);
        snprintf(a.name, sizeof(a.name), "__selftest_%d__", t);
        a.seed = 0xDEADBEEFu - (u32)t;
        a.radius = (t == 1) ? 77 : 9 + t;
        a.slots = 12;
        a.variant = t & 1;
        a.weather = 2;
        a.hour = 21;
        a.yaw = 1234;
        a.pitch = -321;
        a.distance = 17 + t;
        if (!ed_project_write(&a, path) || !ed_project_read(&b, path)) {
            fails++;
            continue;
        }
        if (b.type != a.type || strcmp(b.name, a.name) ||
            b.seed != a.seed || b.radius != a.radius ||
            b.slots != a.slots || b.variant != a.variant ||
            b.weather != a.weather || b.hour != a.hour ||
            b.yaw != a.yaw || b.pitch != a.pitch ||
            b.distance != a.distance) {
            printf("[editor] fallo roundtrip tipo %d\n", t);
            fails++;
        }
        DeleteFileA(path);
    }

    /* 2. Compatibilidad: CRLF, linea desconocida y archivo sin distance=. */
    {
        FILE *f = fopen(path, "w");
        if (f) {
            fprintf(f, "MWPROJ 1\r\n");
            fprintf(f, "type=town\r\n");
            fprintf(f, "name=  Pueblo CRLF  \r\n");
            fprintf(f, "seed=99\r\n");
            fprintf(f, "camino=ignorado\r\n");
            fprintf(f, "hour=20\r\n");
            fclose(f);
        }
        if (!ed_project_read(&b, path)) {
            fails++;
        } else {
            if (strcmp(b.name, "Pueblo CRLF") || b.seed != 99 ||
                b.type != 3 || b.hour != 20 ||
                b.distance != k_types[3].def_distance ||
                b.radius != k_types[3].def_radius) {
                printf("[editor] fallo compatibilidad CRLF/viejo: '%s' d=%d\n",
                       b.name, b.distance);
                fails++;
            }
        }
        DeleteFileA(path);
    }

    /* 3. Archivo invalido rechazado limpiamente. */
    {
        FILE *f = fopen(path, "w");
        if (f) {
            fprintf(f, "NOESUNPROYECTO 1\n");
            fclose(f);
        }
        if (ed_project_read(&b, path)) {
            printf("[editor] fallo: acepto archivo sin cabecera MWPROJ\n");
            fails++;
        }
        DeleteFileA(path);
    }

    /* 4. Validacion/ajuste de rangos. */
    ed_project_default(&a, 1);
    strcpy(a.name, "  mal\nnombre  ");
    a.radius = 3;
    a.slots = 0;
    a.variant = 9;
    a.weather = 7;
    a.hour = -4;
    a.yaw = 5000;
    a.pitch = -9000;
    a.distance = 999;
    if (ed_project_clamp(&a, msg, sizeof(msg)) < 8 ||
        strcmp(a.name, "malnombre") || a.radius != 5 || a.slots != 1 ||
        a.variant != 1 || a.weather != 2 || a.hour != 0 ||
        a.yaw != (5000 & (MW_TURN - 1)) || a.pitch != -2048 ||
        a.distance != ED_MAX_DISTANCE || msg[0] == '\0') {
        printf("[editor] fallo validacion de rangos: '%s' %d %d %d %d %d\n",
               a.name, a.radius, a.slots, a.variant, a.weather, a.hour);
        fails++;
    }

    /* 5. Argumentos de lanzamiento por tipo. */
    for (t = 0; t < ED_TYPE_COUNT; ++t) {
        ed_project_default(&a, t);
        snprintf(a.name, sizeof(a.name), "args_%d", t);
        a.seed = 4242u;
        a.weather = 1;
        a.hour = 22;
        a.yaw = 100;
        a.pitch = -50;
        a.variant = 1;
        ed_launch_args(&a, args, sizeof(args));
        if (!strstr(args, k_types[t].launch) ||
            !strstr(args, "--seed 4242") || !strstr(args, "--light 4")) {
            printf("[editor] fallo args tipo %d: %s\n", t, args);
            fails++;
        }
        if ((t == 2 && !strstr(args, "--floor 1")) ||
            (t == 4 && !strstr(args, "--inside-kind 1")) ||
            ((t == 0 || t == 3) && !strstr(args, "--weather rain"))) {
            printf("[editor] fallo args especificos tipo %d: %s\n", t, args);
            fails++;
        }
    }
    ed_project_default(&a, 3);
    ed_launch_args(&a, args, sizeof(args));
    if (strstr(args, "--yaw") || strstr(args, "--pitch")) {
        printf("[editor] el poblado por defecto no debe forzar camara: %s\n",
               args);
        fails++;
    }

    /* 6. Vista previa real con el motor para los 5 tipos. */
    for (t = 0; t < ED_TYPE_COUNT; ++t) {
        char err[200];
        int colors;
        u32 h1, h2;
        ed_project_default(&a, t);
        snprintf(a.name, sizeof(a.name), "__render_%d__", t);
        a.seed = 12345u;
        a.hour = 10;
        if (!ed_render_preview(&a, err, sizeof(err))) {
            printf("[editor] fallo render tipo %d: %s\n", t, err);
            fails++;
            continue;
        }
        colors = ed_rgb_colors();
        h1 = ed_rgb_hash();
        if (colors < 8 || g_ed_preview_tris <= 0) {
            printf("[editor] render tipo %d pobre: colors=%d tris=%d\n",
                   t, colors, g_ed_preview_tris);
            fails++;
        }
        if (!ed_render_preview(&a, err, sizeof(err)) ||
            ed_rgb_hash() != h1) {
            printf("[editor] render tipo %d no determinista\n", t);
            fails++;
        }
        if (t == 0 || t == 3) {
            /* viento/clima no cambia el terreno, pero dos semillas si. */
            a.seed = 777u;
            if (!ed_render_preview(&a, err, sizeof(err))) {
                fails++;
            } else {
                h2 = ed_rgb_hash();
                if (h2 == h1) {
                    printf("[editor] tipo %d no cambia con la semilla\n", t);
                    fails++;
                }
            }
        }
        printf("[editor] preview tipo %-8s tris=%d colors=%d hash=%08lx\n",
               k_types[t].id, g_ed_preview_tris, colors,
               (unsigned long)h1);
    }

    /* 7. Exportacion PPM. */
    if (g_has_preview) {
        char ppm[ED_PATH_MAX] = "projects\\__selftest__.ppm";
        long size = 0;
        FILE *f;
        if (!ed_write_ppm(ppm)) {
            fails++;
        } else {
            f = fopen(ppm, "rb");
            if (f) {
                fseek(f, 0, SEEK_END);
                size = ftell(f);
                fclose(f);
            }
            if (size != (long)(sizeof(g_rgb) + 15)) {
                printf("[editor] tamano PPM inesperado: %ld\n", size);
                fails++;
            }
        }
        DeleteFileA(ppm);
    }

    fails += edm_selftest();

    printf("editor selftest: %s (%d fallos)\n", fails ? "FALLO" : "OK",
           fails);
    return fails ? 1 : 0;
}

static int ed_list(void)
{
    char names[ED_MAX_PROJECTS][ED_NAME_MAX];
    int n = ed_scan(names, ED_MAX_PROJECTS);
    int i;

    printf("proyectos (%d):\n", n);
    for (i = 0; i < n; ++i)
        printf("  %s\n", names[i]);
    return 0;
}

/* ------------------------------------------------------------------------- */
/* Enlace con el editor de mapas                                             */
/* ------------------------------------------------------------------------- */
static void ed_open_projects(void)
{
    ed_gui_create();
}

/*
 * Convierte un proyecto de mazmorra o interior en mapa editable. Los demas
 * tipos son terreno procedural (heightmap) y se editan como proyecto.
 */
static int ed_import_project(const char *path, mw_map *out, char *err,
                             size_t cap)
{
    ed_project p;

    if (!ed_project_read(&p, path)) {
        snprintf(err, cap, "No pude leer el proyecto (formato o version "
                 "invalidos):\n%s", path);
        return 0;
    }
    if (p.type == 2) {
        mw_map_import_dungeon(out, p.seed, p.variant & 1);
        return 1;
    }
    if (p.type == 4) {
        mw_map_import_interior(out, p.variant & 1);
        return 1;
    }
    snprintf(err, cap, "El proyecto '%s' es de tipo '%s': es un terreno "
             "procedural sin salas ni portales.\nSe edita en el Editor de "
             "proyectos (semilla, clima, hora, camara).\n\nSolo las "
             "mazmorras y los interiores se convierten en mapas.",
             p.name, k_types[p.type].id);
    return 0;
}

static void ed_setup_hooks(void)
{
    edm_hooks h;
    h.root = g_root;
    h.open_projects = ed_open_projects;
    h.import_project = ed_import_project;
    h.engine_init = ed_engine_init;
    edm_set_hooks(&h);
}

static int ed_message_loop(void)
{
    MSG msg;

    while (GetMessageA(&msg, NULL, 0, 0) > 0) {
        if (edm_translate(&msg))
            continue;
        TranslateMessage(&msg);
        DispatchMessageA(&msg);
    }
    return 0;
}

static int ed_map_cli(int argc, char **argv)
{
    static mw_map m;
    char err[200], msg[800];

    if (argc > 2 && !strcmp(argv[1], "--map-validate")) {
        int n;
        if (!mw_map_load_file(&m, argv[2], err, sizeof(err))) {
            printf("invalido: %s (%s)\n", argv[2], err);
            return 1;
        }
        n = mw_map_validate(&m, msg, sizeof(msg));
        printf("%s: '%s' %d salas, %d portales, %d objetos, luz %d\n", argv[2],
               m.name, m.pw.sector_count, m.pw.portal_count, m.ent_count,
               m.ambient);
        if (n)
            printf("%d problema(s):\n%s", n, msg);
        else
            printf("OK\n");
        return n ? 1 : 0;
    }
    if (argc > 3 && !strcmp(argv[1], "--map-render")) {
        int have = argc > 6;
        return edm_render_file(argv[2], argv[3], have,
                               have ? atof(argv[4]) : 0,
                               have ? atof(argv[5]) : 0,
                               have ? atoi(argv[6]) : 0,
                               argc > 7 ? atoi(argv[7]) : 0);
    }
    if (!strcmp(argv[1], "--map-export-examples")) {
        char dir[ED_PATH_MAX];
        int n;
        snprintf(dir, sizeof(dir), "%s", argc > 2 ? argv[2] : "maps");
        n = edm_export_examples(dir);
        printf("%d mapas de ejemplo escritos en %s\n", n, dir);
        return n == 5 ? 0 : 1;
    }
    if (argc > 2 && !strcmp(argv[1], "--gui-test"))
        return edm_gui_test(argv[2]);
    return -1;
}
int main(int argc, char **argv)
{
    ed_find_root();
    ed_setup_hooks();

    if (argc > 1 && !strncmp(argv[1], "--map-", 6)) {
        int r = ed_map_cli(argc, argv);
        if (r >= 0)
            return r;
    }
    if (argc > 2 && !strcmp(argv[1], "--gui-test"))
        return edm_gui_test(argv[2]);
    if (argc > 1 && !strcmp(argv[1], "--selftest"))
        return ed_selftest();
    if (argc > 1 && !strcmp(argv[1], "--list"))
        return ed_list();

    if (argc > 3 && !strcmp(argv[1], "--render")) {
        ed_project p;
        char err[200];

        if (!ed_project_read(&p, argv[2])) {
            printf("no pude leer %s\n", argv[2]);
            return 1;
        }
        if (!ed_render_preview(&p, err, sizeof(err))) {
            printf("%s\n", err[0] ? err : "no se pudo renderizar");
            return 1;
        }
        if (!ed_write_ppm(argv[3])) {
            printf("no pude escribir %s\n", argv[3]);
            return 1;
        }
        printf("render %s -> %s (tris=%d, %ums)\n", argv[2], argv[3],
               g_ed_preview_tris, (unsigned)g_ed_preview_ms);
        return 0;
    }

    if (argc > 2 && (!strcmp(argv[1], "--args") ||
                     !strcmp(argv[1], "--validate"))) {
        ed_project p;
        char args[256];
        int verbose = !strcmp(argv[1], "--validate");

        if (!ed_project_read(&p, argv[2])) {
            printf("invalido: %s\n", argv[2]);
            return 1;
        }
        ed_launch_args(&p, args, sizeof(args));
        if (verbose) {
            printf("OK %s (%s, semilla=%u, hora=%d, clima=%d)\n",
                   argv[2], k_types[p.type].id, p.seed, p.hour, p.weather);
            printf("args: %s\n", args);
        } else {
            printf("%s\n", args);
        }
        return 0;
    }

    if (argc > 2 && !strcmp(argv[1], "--create")) {
        ed_project p;
        char path[ED_PATH_MAX];
        int type = ed_type_find(argv[2]);

        if (type < 0) {
            int i;
            printf("tipo desconocido '%s'; usa:", argv[2]);
            for (i = 0; i < ED_TYPE_COUNT; ++i)
                printf(" %s", k_types[i].id);
            printf("\n");
            return 1;
        }
        ed_project_default(&p, type);
        if (argc > 3) {
            strncpy(p.name, argv[3], sizeof(p.name) - 1);
            p.name[sizeof(p.name) - 1] = '\0';
        }
        if (argc > 4)
            p.seed = (unsigned int)strtoul(argv[4], NULL, 0);
        ed_project_clamp(&p, NULL, 0);
        ed_path(p.name, ".mwproj", path, sizeof(path));
        if (!ed_project_write(&p, path))
            return 1;
        ed_write_bat(&p);
        printf("creado %s\n", path);
        return 0;
    }

    if (argc > 3 && !strcmp(argv[1], "--duplicate")) {
        ed_project p;
        char src[ED_PATH_MAX], dst[ED_PATH_MAX];

        ed_path(argv[2], ".mwproj", src, sizeof(src));
        if (!ed_project_read(&p, src)) {
            printf("no pude leer %s\n", src);
            return 1;
        }
        strncpy(p.name, argv[3], sizeof(p.name) - 1);
        p.name[sizeof(p.name) - 1] = '\0';
        ed_project_clamp(&p, NULL, 0);
        ed_path(p.name, ".mwproj", dst, sizeof(dst));
        if (!ed_project_write(&p, dst))
            return 1;
        ed_write_bat(&p);
        printf("duplicado %s -> %s\n", src, dst);
        return 0;
    }

    if (argc > 2 && !strcmp(argv[1], "--delete")) {
        char path[ED_PATH_MAX];

        ed_path(argv[2], ".mwproj", path, sizeof(path));
        DeleteFileA(path);
        ed_path(argv[2], ".bat", path, sizeof(path));
        DeleteFileA(path);
        printf("borrado %s\n", argv[2]);
        return 0;
    }

    FreeConsole();      /* modo GUI: sin ventana de consola */
    if (argc > 1 && !strcmp(argv[1], "--projects")) {
        if (ed_gui_create())
            return 1;
    } else {
        /* Por defecto abre el editor de mapas (o el .mwmap/.mwproj dado). */
        if (!edm_open(argc > 1 ? argv[1] : NULL))
            return 1;
    }
    return ed_message_loop();
}
