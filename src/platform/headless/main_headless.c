/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * main_headless.c - Render de prueba sin ventana (Windows/MinGW).
 *
 * Inicializa el motor, coloca la camara y escribe un PPM para inspeccion
 * visual. Es la forma rapida de validar el rasterizador sin emulador.
 *
 * Uso:
 *   mw3d_headless --scene 0 --out shot.ppm [--cam x,y,z,yaw,pitch]
 *                 [--frames N] [--selftest]
 */
#include "mw_app.h"
#include "mw_render.h"
#include "mw_palette.h"
#include "mw_fixed.h"
#include "mw_terrain.h"
#include "mw_input.h"
#include "mw_arena.h"
#include "mw_noise.h"
#include "mw_math.h"
#include "mw_planet.h"
#include "mw_system.h"
#include "mw_model.h"
#include "mw_texture.h"
#include "mw_stream.h"
#include "mw_rpg.h"
#include "mw_town.h"
#include "mw_dungeon.h"
#include "mw_archi.h"
#include "mw_audio.h"
#include "mw_pack.h"
#include "mw_profile.h"
#include "mw_file.h"
#include "mw_script.h"
#include "mw_nav.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <windows.h>

/* Reloj de alta resolucion para el bench (el headless es solo Windows). */
static LARGE_INTEGER g_qpc_freq;

static u32 qpc_ticks(void)
{
    LARGE_INTEGER c;
    QueryPerformanceCounter(&c);
    return (u32)((c.QuadPart * 1000000) / g_qpc_freq.QuadPart);
}

static int g_fails;
static int g_audio_events;
static int g_audio_last_sfx;

static void test_audio_sink(int sfx)
{
    ++g_audio_events;
    g_audio_last_sfx = sfx;
}

#define CHECK(cond, name) do { \
    if (!(cond)) { printf("  [FALLO] %s\n", name); ++g_fails; } \
} while (0)

/* Hash FNV-1a del framebuffer: regresion visual sin guardar la imagen. */
static u32 fb_hash(void)
{
    u32 h = 2166136261u;
    int i;

    for (i = 0; i < MW_FB_PIXELS; ++i) {
        h ^= mw_fb[i];
        h *= 16777619u;
    }
    return h;
}

static int write_ppm(const char *path)
{
    FILE *f = fopen(path, "wb");
    int i;
    if (!f)
        return 0;
    fprintf(f, "P6\n%d %d\n255\n", MW_SCREEN_W, MW_SCREEN_H);
    for (i = 0; i < MW_FB_PIXELS; ++i) {
        u32 c = mw_pal_rgb[mw_fb[i]];
        u8 rgb[3];
        rgb[0] = (u8)((c >> 16) & 0xFF);
        rgb[1] = (u8)((c >> 8) & 0xFF);
        rgb[2] = (u8)(c & 0xFF);
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
    return 1;
}

static int selftest(void)
{
    int i;
    mw_world *world;
    mw_arena arena;
    u8 arena_mem[1024];

    g_fails = 0;
    fx_trig_init();

    printf("[selftest] punto fijo 16.16\n");
    printf("  1.0*1.0      = %d (esperado 65536)\n", fx_mul(FX_ONE, FX_ONE));
    printf("  3.5/0.5      = %d (esperado 458752)\n", fx_div(FX(3.5), FX(0.5)));
    printf("  sqrt(2)      = %d (esperado ~92681)\n", fx_sqrt(FX(2)));
    printf("  sin(1024)    = %d (esperado ~65534)\n", fx_sin(1024));
    printf("  cos(0)       = %d (esperado ~65534)\n", fx_cos(0));

    CHECK(fx_mul(FX_ONE, FX_ONE) == FX_ONE, "fx_mul");
    CHECK(fx_div(FX(3.5), FX(0.5)) == FX(7), "fx_div");
    CHECK(fx_abs(fx_sqrt(FX(2)) - FX(1.41421)) < FX(0.002), "fx_sqrt");
    CHECK(fx_sin(1024) > FX(0.999), "fx_sin(90)");
    CHECK(fx_cos(0) > FX(0.999), "fx_cos(0)");

    for (i = 0; i < MW_TURN; ++i) {
        fx s = fx_sin(i);
        fx c = fx_cos(i);
        s64 k = ((s64)s * s + (s64)c * c) >> 16;
        if (k < FX(0.99) || k > FX(1.01)) {
            printf("  [FALLO] sin^2+cos^2 en angulo %d = %d\n", i, (int)k);
            ++g_fails;
            break;
        }
    }

    printf("[selftest] redondeo y distancias largas (> 181 u)\n");
    CHECK(fx_round(FX(1.5)) == 2, "fx_round(+1.5)");
    CHECK(fx_round(FX(-1.5)) == -2, "fx_round(-1.5)");
    CHECK(fx_round(FX(-1.4)) == -1, "fx_round(-1.4)");
    CHECK(fx_round(FX(-0.49)) == 0, "fx_round(-0.49)");
    {
        mw_vec3 v = mw_vec3_make(FX(300), FX(400), 0);
        mw_vec3 n = mw_vec3_normalize(v);
        CHECK(fx_abs(mw_vec3_length(v) - FX(500)) < FX(0.01),
              "mw_vec3_length(300,400,0) = 500");
        CHECK(fx_abs(fx_dist2d(0, 0, FX(300), FX(400)) - FX(500)) < FX(0.01),
              "fx_dist2d(300,400) = 500");
        CHECK(fx_abs(fx_dist3d(0, 0, 0, FX(600), FX(800), 0) - FX(1000)) < FX(0.01),
              "fx_dist3d(600,800,0) = 1000");
        CHECK(fx_abs(n.x - FX(0.6)) < FX(0.001) &&
              fx_abs(n.y - FX(0.8)) < FX(0.001),
              "mw_vec3_normalize > 181 u");
        CHECK(fx_abs(fx_dist2d(0, 0, FX(3), FX(4)) - FX(5)) < FX(0.002),
              "fx_dist2d corta exacta");
    }

    printf("[selftest] memoria estatica (arena)\n");
    mw_arena_init(&arena, arena_mem, sizeof(arena_mem));
    {
        void *p1 = mw_arena_alloc(&arena, 3, 1);
        void *p2 = mw_arena_alloc(&arena, 8, 8);
        CHECK(p1 == arena_mem, "arena primer puntero");
        CHECK(((size_t)p2 % 8) == 0, "arena alineacion");
        CHECK(mw_arena_used(&arena) > 0, "arena usada");
    }

    printf("[selftest] ruido procedural\n");
    {
        fx n1 = mw_noise2(FX(12.5), FX(-3.25), 99);
        fx n2 = mw_noise2(FX(12.5), FX(-3.25), 99);
        fx n3a = mw_noise3(FX(1.5), FX(-2.25), FX(3.75), 7);
        fx n3b = mw_noise3(FX(1.5), FX(-2.25), FX(3.75), 7);
        CHECK(n1 == n2, "ruido 2D determinista");
        CHECK(n1 >= 0 && n1 <= FX_ONE, "ruido 2D en rango");
        CHECK(n3a == n3b, "ruido 3D determinista");
        CHECK(n3a >= 0 && n3a <= FX_ONE, "ruido 3D en rango");
    }

    printf("[selftest] mundo de celdas\n");
    world = (mw_world *)malloc(sizeof(mw_world));
    if (!world) {
        printf("  [FALLO] malloc mundo\n");
        ++g_fails;
    } else {
        fx h1, h2;
        mw_world_generate(world, 424242);
        h1 = mw_world_height_at(world, FX(0), FX(0));
        h2 = mw_world_height_at(world, FX(0), FX(0));
        CHECK(h1 == h2, "altura determinista");
        CHECK(h1 > FX(-30) && h1 < FX(40), "altura en rango");
        mw_world_generate(world, 999);
        CHECK(mw_world_height_at(world, FX(10), FX(10)) !=
              mw_world_height_at(world, FX(10), FX(10)) + 1, "mundo regenerado");
        free(world);
    }

    printf("[selftest] regiones convexas (portales)\n");
    {
        mw_region screen, quad, out;
        mw_region_screen(&screen);
        quad.n = 4;
        quad.x[0] = (fx)(100 << 16); quad.y[0] = (fx)(50 << 16);
        quad.x[1] = (fx)(220 << 16); quad.y[1] = (fx)(50 << 16);
        quad.x[2] = (fx)(220 << 16); quad.y[2] = (fx)(150 << 16);
        quad.x[3] = (fx)(100 << 16); quad.y[3] = (fx)(150 << 16);
        quad.fullscreen = 0;
        mw_region_bbox(&quad);
        CHECK(mw_region_intersect(&out, &screen, &quad) == 1, "interseccion");
        CHECK(out.minx == 100 && out.maxx == 220 && out.miny == 50 && out.maxy == 150,
              "bbox de interseccion");
    }

    printf("[selftest] planeta: montanas y mar\n");
    {
        mw_planet pl;
        mw_vec3 water_dir = mw_vec3_make(0, 0, FX_ONE);
        int i, water = 0, high = 0;
        fx hmin = FX(100), hmax = FX(-100);

        mw_planet_init(&pl, FX(30), 4242u);
        CHECK(pl.sea < 0, "nivel del mar definido");
        for (i = 0; i < 256; ++i) {
            fx z = (fx)(((s32)i - 128) * (2 * 65536 / 256));
            fx r = fx_sqrt(FX_ONE - fx_mul(z, z));
            s32 a = i * 16;
            mw_vec3 d = mw_vec3_make(fx_mul(fx_cos(a), r), z,
                                    fx_mul(fx_sin(a), r));
            fx hh = mw_planet_height(&pl, d);

            if (hh < hmin) hmin = hh;
            if (hh > hmax) hmax = hh;
            if (hh < pl.sea) {
                water++;
                water_dir = d;
            }
            if (hh > FX(1.5))
                high++;
        }
        printf("  alturas min=%d max=%d  mar=%d montanas=%d  (sea=%d)\n",
               (int)hmin, (int)hmax, water, high, (int)pl.sea);
        CHECK(water > 0, "hay mar en el planeta");
        CHECK(high > 0, "hay montanas en el planeta");

        /* Render desde encima del mar: deben salir quads de agua. */
        if (water > 0) {
            mw_camera cam;
            mw_vec3 up = water_dir;
            mw_vec3 tang = mw_vec3_cross(up, mw_vec3_make(0, 0, FX_ONE));
            mw_vec3 fwd, pos;

            if (mw_vec3_length(tang) < FX(0.1))
                tang = mw_vec3_cross(up, mw_vec3_make(FX_ONE, 0, 0));
            tang = mw_vec3_normalize(tang);
            fwd = mw_vec3_normalize(
                mw_vec3_sub(tang, mw_vec3_scale(up, FX_HALF)));
            pos = mw_vec3_scale(up, pl.radius + pl.sea + FX(2));

            mw_palette_init();
            mw_textures_init();
            mw_render_init();
            memset(&cam, 0, sizeof(cam));
            cam.focal = FX(MW_FOCAL);
            mw_camera_set_basis(&cam, pos, fwd, up);
            mw_render_begin(&cam);
            mw_planet_render(&pl, &cam);
            CHECK(mw_planet_water_tris() > 0, "mar renderizado");
        }
    }

    printf("[selftest] matrices\n");
    {
        mw_mat4 m;
        mw_vec3 p;
        mw_mat4_identity(&m);
        p = mw_mat4_transform_point(&m, mw_vec3_make(FX(2), FX(3), FX(-4)));
        CHECK(p.x == FX(2) && p.y == FX(3) && p.z == FX(-4), "identidad");
    }

    printf("[selftest] planeta grande (radio 150) renderiza terreno\n");
    {
        mw_planet big;
        mw_camera cam;
        mw_vec3 tang, eye;

        mw_planet_init(&big, FX(150), 9001u);
        tang = mw_vec3_cross(big.spawn_dir, mw_vec3_make(0, 0, FX_ONE));
        if (mw_vec3_length(tang) < FX(0.1))
            tang = mw_vec3_cross(big.spawn_dir, mw_vec3_make(FX_ONE, 0, 0));
        tang = mw_vec3_normalize(tang);
        eye = mw_vec3_add(big.center,
                          mw_vec3_scale(big.spawn_dir,
                                        mw_planet_radius_at(&big, big.spawn_dir) +
                                        MW_EYE_HEIGHT + FX(3)));
        memset(&cam, 0, sizeof(cam));
        cam.focal = FX(MW_FOCAL);
        mw_palette_init();
        mw_textures_init();
        mw_render_init();
        mw_camera_set_basis(&cam, eye, tang, big.spawn_dir);
        mw_render_begin(&cam);
        mw_planet_render(&big, &cam);
        CHECK(mw_stats.triangles > 100, "terreno del planeta de radio 150 visible");
    }

    printf("[selftest] proyeccion de geometria lejana (sin overflow)\n");
    {
        mw_camera cam;
        mw_vertex a, b, c;
        int px = 100 * MW_SCREEN_W + 294;
        u8 before;

        mw_palette_init();
        mw_textures_init();
        mw_render_init();
        memset(&cam, 0, sizeof(cam));
        cam.focal = FX(MW_FOCAL);
        mw_render_begin(&cam);
        before = mw_fb[px];

        /* Triangulo a z=1000 con x ~ 1050 (>256 u): fx_mul(x, focal)
         * desbordaba antes de dividir por z. Debe caer en ~(294,100). */
        a.x = FX(1000); a.y = FX(-120); a.z = FX(1000);
        b.x = FX(1100); b.y = FX(-120); b.z = FX(1000);
        c.x = FX(1050); c.y = FX(120);  c.z = FX(1000);
        a.u = 0; a.v = 0; b.u = FX(0.5); b.v = 0; c.u = FX(0.25); c.v = FX(0.5);
        a.shade = b.shade = c.shade = 15;
        a.fog = b.fog = c.fog = 0;
        mw_render_tri(&a, &b, &c, MW_TEX_WALL_A);
        CHECK(mw_stats.triangles > 0, "triangulo lejano emitido");
        CHECK(mw_fb[px] != before, "triangulo lejano proyectado en pantalla");
    }

    printf("[selftest] %s (%d fallos)\n", g_fails ? "FALLO" : "OK", g_fails);
    return g_fails ? 1 : 0;
}

static int modeltest(void)
{
    union {
        u32 align;
        u8 b[1024];
    } storage;
    mw_mdl_header *h;
    mw_mdl_tri *tri;
    mw_mdl_frame *fr;
    mw_mdl_vert *v;
    mw_model_asset asset;
    mw_model_pose pose;
    mw_camera cam;
    int fails = 0;
    int frame;

    memset(&storage, 0, sizeof(storage));
    h = (mw_mdl_header *)storage.b;
    h->magic = MW_MODEL_MAGIC;
    h->version = MW_MODEL_VERSION;
    h->flags = MW_MDL_FLAG_KEYFRAMES;
    h->num_verts = 3;
    h->num_tris = 1;
    h->num_frames = 2;
    h->num_bones = 0;
    h->tex_id = MW_TEX_MODEL;
    /* Paso 16.16 de 1/65536 por unidad cuantizada. */
    h->scale[0] = h->scale[1] = h->scale[2] = 1;
    h->origin[0] = h->origin[1] = h->origin[2] = 0;
    h->off_tris = MW_MODEL_HEADER_SIZE;
    h->off_frames = h->off_tris + MW_MODEL_TRI_SIZE;
    h->off_verts = h->off_frames + 2 * MW_MODEL_FRAME_SIZE;

    tri = (mw_mdl_tri *)(storage.b + h->off_tris);
    tri->v[0] = 0; tri->v[1] = 1; tri->v[2] = 2;
    tri->u[0] = 0;    tri->u[1] = 1024; tri->u[2] = 512;
    tri->v_tex[0] = 0; tri->v_tex[1] = 0; tri->v_tex[2] = 1024;

    fr = (mw_mdl_frame *)(storage.b + h->off_frames);
    fr[0].bmin[0] = -20000; fr[0].bmax[0] = 20000;
    fr[0].bmin[1] = 0;      fr[0].bmax[1] = 30000;
    fr[0].bmin[2] = 0;      fr[0].bmax[2] = 0;
    fr[0].first_vert = 0;
    fr[1] = fr[0];
    fr[1].bmin[1] = 2000;
    fr[1].bmax[1] = 32000;
    fr[1].first_vert = 3;

    v = (mw_mdl_vert *)(storage.b + h->off_verts);
    for (frame = 0; frame < 2; ++frame) {
        mw_mdl_vert *f = v + frame * 3;
        s16 dy = (s16)(frame * 2000);
        f[0].x = -20000; f[0].y = (s16)(0 + dy);    f[0].z = 0;
        f[1].x = 20000;  f[1].y = (s16)(0 + dy);    f[1].z = 0;
        f[2].x = 0;      f[2].y = (s16)(30000 + dy); f[2].z = 0;
        f[0].light = f[1].light = f[2].light = 15;
    }

    printf("[modeltest] formato MDL3\n");
    printf("  header=%u tri=%u frame=%u vert=%u\n",
           (unsigned)sizeof(mw_mdl_header), (unsigned)sizeof(mw_mdl_tri),
           (unsigned)sizeof(mw_mdl_frame), (unsigned)sizeof(mw_mdl_vert));

    if (!mw_model_bind(&asset, storage.b, h->off_verts +
                       (u32)(2 * 3 * sizeof(mw_mdl_vert)))) {
        printf("  [FALLO] bind\n");
        return 1;
    }
    CHECK(mw_model_frame_count(&asset) == 2, "numero de frames");
    CHECK(asset.hdr->num_tris == 1, "numero de triangulos");

    h->magic = 0xDEADBEEFu;
    CHECK(!mw_model_bind(&asset, storage.b, 512), "rechaza magic invalido");
    h->magic = MW_MODEL_MAGIC;
    CHECK(!mw_model_bind(&asset, storage.b, h->off_verts + 8),
          "rechaza bloque truncado");
    CHECK(mw_model_bind(&asset, storage.b, h->off_verts +
                        (u32)(2 * 3 * sizeof(mw_mdl_vert))),
          "re-bind valido");

    mw_palette_init();
    mw_textures_init();
    mw_render_init();
    memset(&cam, 0, sizeof(cam));
    cam.focal = FX(MW_FOCAL);
    cam.yaw = 0;
    cam.x = 0; cam.y = FX(1); cam.z = FX(-2);

    memset(&pose, 0, sizeof(pose));
    pose.pos.y = FX(0);
    pose.scale = FX_ONE;

    {
        mw_vec3 mn0, mx0, mn1, mx1, mnh, mxh;
        mw_model_bounds(&asset, 0, FX_ONE, &mn0, &mx0);
        mw_model_bounds(&asset, 1, FX_ONE, &mn1, &mx1);
        CHECK(mn0.y != mn1.y || mx0.y != mx1.y, "keyframes distintos");
        CHECK(mx0.y > mn0.y && mx0.x > mn0.x, "bounds del frame");
        /* La escala extra debe conservar la proporcion (antes fx_mul con
         * pasos minimos 1/2 truncaba el alto a cero). */
        mw_model_bounds(&asset, 0, FX(0.5), &mnh, &mxh);
        CHECK(fx_abs((mxh.y - mnh.y) - (mx0.y - mn0.y) / 2) < FX(0.001),
              "bounds con escala 0.5");
        CHECK(fx_abs((mxh.x - mnh.x) - (mx0.x - mn0.x) / 2) < FX(0.001),
              "bounds con escala 0.5 en X");
    }

    mw_render_begin(&cam);
    if (mw_model_draw(&asset, 1, &pose, 13, 0, -1) != 1) {
        printf("  [FALLO] draw emitio %d triangulos\n", 0);
        ++fails;
    }
    CHECK(mw_stats.triangles >= 1, "triangulo rasterizado");

    /* Culling de instancia completa: detras de la camara o fuera del frustum
     * no se emite ni un triangulo; delante y centrado si. */
    mw_render_begin(&cam);
    pose.pos = mw_vec3_make(0, 0, FX(-50));
    CHECK(mw_model_draw(&asset, 1, &pose, 13, 0, -1) == 0,
          "culling detras de la camara");
    CHECK(mw_stats.triangles == 0, "sin triangulos detras");
    pose.pos = mw_vec3_make(FX(500), 0, 0);
    CHECK(mw_model_draw(&asset, 1, &pose, 13, 0, -1) == 0,
          "culling fuera del frustum");
    pose.pos = mw_vec3_make(0, 0, FX(5));
    CHECK(mw_model_draw(&asset, 1, &pose, 13, 0, -1) == 1,
          "modelo visible no se culla");
    pose.pos = mw_vec3_make(0, 0, FX(0));

    /* Endianness (N64 big-endian): roundtrip LE -> BE -> LE en sitio. */
    {
        struct { u32 align; u8 b[256]; } swapped;
        u32 mdl_size = h->off_verts + (u32)(2 * 3 * sizeof(mw_mdl_vert));
        mw_model_asset tmp_asset;
        if (mdl_size <= sizeof(swapped.b)) {
            memcpy(swapped.b, storage.b, mdl_size);
            CHECK(mw_model_swap_endian(swapped.b, mdl_size) == 1,
                  "swap LE->BE");
            CHECK(mw_model_bind(&tmp_asset, swapped.b, mdl_size) == 0,
                  "bind rechaza MDL3 BE en host LE");
            CHECK(mw_model_swap_endian(swapped.b, mdl_size) == 1,
                  "swap BE->LE");
            CHECK(mw_model_bind(&tmp_asset, swapped.b, mdl_size) == 1,
                  "bind tras roundtrip BE->LE");
            CHECK(memcmp(swapped.b, storage.b, mdl_size) == 0,
                  "roundtrip endian identico byte a byte");
        }
    }

    /* Backface culling opcional: con vertices CCW en XY su normal apunta a
     * +Z (de espaldas a la camara en el origen mirando a +Z). Con yaw=0 se
     * descarta y al rotar 180 deg (yaw=2048) queda frontal y se dibuja. */
    {
        mw_render_begin(&cam);
        pose.pos = mw_vec3_make(0, 0, FX(5));
        pose.yaw = 0;
        mw_model_set_backface_cull(1);
        CHECK(mw_model_backface_cull_enabled() == 1,
              "backface cull activado");
        CHECK(mw_model_draw(&asset, 1, &pose, 13, 0, -1) == 0,
              "cara trasera descartada con backface cull");
        pose.yaw = 2048;
        CHECK(mw_model_draw(&asset, 1, &pose, 13, 0, -1) == 1,
              "cara frontal visible con backface cull");
        mw_model_set_backface_cull(0);
        pose.yaw = 0;
    }

    printf("[modeltest] %s (%d fallos)\n", (fails || g_fails) ? "FALLO" : "OK",
           fails + g_fails);
    return (fails || g_fails) ? 1 : 0;
}

/*
 * F0: los cargadores binarios no deben desbordar ni colgar con entradas
 * truncadas o corruptas. Se prueban MDL3 (cero-copia) y el guardado v3.
 */
static int scripttest(void)
{
    mw_script vm;
    u8 code[64];
    u32 n;

    printf("[scripttest] VM bytecode: pila, datos, saltos, eventos y limite\n");
    g_fails = 0;

    /* data[0] = 5 + 7 */
    n = 0;
    code[n++] = MW_OP_PUSH8;  code[n++] = 5;
    code[n++] = MW_OP_PUSH8;  code[n++] = 7;
    code[n++] = MW_OP_ADD;
    code[n++] = MW_OP_STORE8; code[n++] = 0;
    code[n++] = MW_OP_HALT;
    mw_script_init(&vm);
    CHECK(mw_script_load(&vm, code, n), "cargar programa");
    CHECK(mw_script_run(&vm, 64), "ejecutar programa");
    CHECK(vm.data[0] == 12, "aritmetica y store");
    CHECK(vm.halted && !vm.error, "termina con HALT");

    /* if data[0] == 12 -> EMIT 7; si no -> EMIT 9 */
    n = 0;
    code[n++] = MW_OP_LOAD8;  code[n++] = 0;
    code[n++] = MW_OP_PUSH8;  code[n++] = 12;
    code[n++] = MW_OP_EQ;
    code[n++] = MW_OP_JZ;     code[n++] = 5; code[n++] = 0;
    code[n++] = MW_OP_EMIT;   code[n++] = 7;
    code[n++] = MW_OP_JMP;    code[n++] = 2; code[n++] = 0;
    code[n++] = MW_OP_EMIT;   code[n++] = 9;
    code[n++] = MW_OP_HALT;

    CHECK(mw_script_load(&vm, code, n), "cargar rama");
    vm.data[0] = 12;
    CHECK(mw_script_run(&vm, 64), "rama verdadera");
    CHECK(vm.event_count == 1 && vm.events[0] == 7, "evento 7");
    CHECK(mw_script_load(&vm, code, n), "recargar rama");
    CHECK(mw_script_run(&vm, 64), "rama falsa");
    CHECK(vm.event_count == 1 && vm.events[0] == 9, "evento 9");

    /* Bucle: data[1] de 3 a 0 */
    n = 0;
    code[n++] = MW_OP_LOAD8;  code[n++] = 1;
    code[n++] = MW_OP_PUSH8;  code[n++] = 1;
    code[n++] = MW_OP_SUB;
    code[n++] = MW_OP_STORE8; code[n++] = 1;
    code[n++] = MW_OP_LOAD8;  code[n++] = 1;
    code[n++] = MW_OP_JNZ;    code[n++] = 0xF4; code[n++] = 0xFF;
    code[n++] = MW_OP_HALT;
    CHECK(mw_script_load(&vm, code, n), "cargar bucle");
    vm.data[1] = 3;
    CHECK(mw_script_run(&vm, 128), "bucle termina");
    CHECK(vm.data[1] == 0, "contador a cero");

    /* Limite de pasos: JMP a si mismo */
    n = 0;
    code[n++] = MW_OP_JMP; code[n++] = 0xFD; code[n++] = 0xFF;
    CHECK(mw_script_load(&vm, code, n), "cargar bucle infinito");
    CHECK(!mw_script_run(&vm, 50), "limite de pasos corta");
    CHECK(vm.error && vm.steps >= 50, "error por limite");

    /* Errores: opcode invalido, pila vacia y salto fuera de rango */
    n = 0;
    code[n++] = 0xFE;
    CHECK(mw_script_load(&vm, code, n) && !mw_script_run(&vm, 8),
          "opcode invalido rechazado");

    n = 0;
    code[n++] = MW_OP_ADD;
    code[n++] = MW_OP_HALT;
    CHECK(mw_script_load(&vm, code, n) && !mw_script_run(&vm, 8),
          "underflow rechazado");

    n = 0;
    code[n++] = MW_OP_JMP; code[n++] = 0x7F; code[n++] = 0x00;
    CHECK(mw_script_load(&vm, code, n) && !mw_script_run(&vm, 8),
          "salto fuera de rango rechazado");

    printf("[scripttest] %s (%d fallos)\n", g_fails ? "FALLO" : "OK", g_fails);
    return g_fails ? 1 : 0;
}

static int navtest(void)
{
    static mw_nav_grid nav;
    u8 px[MW_NAV_MAX_PATH], pz[MW_NAV_MAX_PATH];
    u8 qx[MW_NAV_MAX_PATH], qz[MW_NAV_MAX_PATH];
    int n, m, i;

    printf("[navtest] A*: camino, rodeo, sin ruta, determinismo\n");
    g_fails = 0;
    mw_nav_init(&nav);

    n = mw_nav_find_path(&nav, 0, 0, 7, 7, px, pz, MW_NAV_MAX_PATH);
    CHECK(n == 15, "manhattan 7+7+1 nodos");
    CHECK(n > 0 && px[0] == 0 && pz[0] == 0 && px[n - 1] == 7 &&
          pz[n - 1] == 7, "extremos del camino");
    for (i = 1; i < n; ++i) {
        int dx = (int)px[i] - px[i - 1];
        int dz = (int)pz[i] - pz[i - 1];
        CHECK((dx < 0 ? -dx : dx) + (dz < 0 ? -dz : dz) == 1,
              "paso adyacente");
    }

    n = mw_nav_find_path(&nav, 4, 4, 4, 4, px, pz, MW_NAV_MAX_PATH);
    CHECK(n == 1 && px[0] == 4 && pz[0] == 4, "inicio igual a destino");
    CHECK(mw_nav_find_path(&nav, -1, 0, 0, 0, px, pz, MW_NAV_MAX_PATH) == 0,
          "origen fuera de la rejilla");
    CHECK(mw_nav_find_path(&nav, 0, 0, MW_NAV_W, 0, px, pz,
                           MW_NAV_MAX_PATH) == 0, "destino fuera");
    mw_nav_set_blocked(&nav, 3, 3, 1);
    CHECK(mw_nav_find_path(&nav, 3, 3, 5, 5, px, pz, MW_NAV_MAX_PATH) == 0,
          "origen bloqueado");

    /* Muro parcial: debe rodearlo y no pisar celdas bloqueadas. */
    mw_nav_init(&nav);
    for (i = 0; i < 7; ++i)
        mw_nav_set_blocked(&nav, 3, i, 1);
    n = mw_nav_find_path(&nav, 0, 0, 7, 0, px, pz, MW_NAV_MAX_PATH);
    CHECK(n > 8, "rodea el muro (mas largo que la recta)");
    for (i = 0; i < n; ++i)
        CHECK(!mw_nav_blocked(&nav, px[i], pz[i]), "camino libre");

    /* Determinismo: misma consulta, mismo camino. */
    m = mw_nav_find_path(&nav, 0, 0, 7, 0, qx, qz, MW_NAV_MAX_PATH);
    CHECK(n == m && memcmp(px, qx, (size_t)n) == 0 &&
          memcmp(pz, qz, (size_t)n) == 0, "camino determinista");

    /* Muro completo: sin ruta. */
    for (i = 0; i < MW_NAV_H; ++i)
        mw_nav_set_blocked(&nav, 3, i, 1);
    CHECK(mw_nav_find_path(&nav, 0, 0, 7, 0, px, pz, MW_NAV_MAX_PATH) == 0,
          "sin ruta");

    printf("[navtest] %s (%d fallos)\n", g_fails ? "FALLO" : "OK", g_fails);
    return g_fails ? 1 : 0;
}

static int fuzztest(void)
{
    static u8 filebuf[256 * 1024];
    static u8 tmp[256 * 1024];
    mw_file f;
    long size;
    int fails = 0;
    int i, cut;
    u32 rng = 0x12345678u;
    mw_model_asset m;

    printf("[fuzztest] cargadores MDL3 y guardado v3\n");

    /* ---------- MDL3: truncaciones y bytes corruptos ---------- */
    if (!mw_file_open_read(&f, "assets/models/demo.mdl")) {
        printf("  no pude abrir assets/models/demo.mdl\n");
        return 1;
    }
    size = mw_file_size(&f);
    if (size <= 0 || size > (long)sizeof(filebuf) ||
        mw_file_read(&f, filebuf, (size_t)size) != (size_t)size) {
        mw_file_close(&f);
        return 1;
    }
    mw_file_close(&f);

    for (cut = 0; cut < size; cut += 13) {
        memcpy(tmp, filebuf, (size_t)cut);
        if (mw_model_bind(&m, tmp, (u32)cut)) {
            int fr;
            for (fr = 0; fr < mw_model_frame_count(&m); ++fr) {
                mw_vec3 mn, mx;
                mw_model_bounds(&m, fr, FX_ONE, &mn, &mx);
            }
        }
    }
    for (i = 0; i < 300; ++i) {
        memcpy(tmp, filebuf, (size_t)size);
        rng = rng * 1664525u + 1013904223u;
        tmp[(rng >> 8) % (u32)size] ^= (u8)(1u << ((rng >> 3) & 7));
        if (mw_model_bind(&m, tmp, (u32)size)) {
            int fr;
            for (fr = 0; fr < mw_model_frame_count(&m); ++fr) {
                mw_vec3 mn, mx;
                mw_model_bounds(&m, fr, FX_ONE, &mn, &mx);
            }
        }
    }

    /* ---------- Guardado v3: truncaciones y corrupcion ---------- */
    {
        static mw_stream s;
        mw_stream_pose pose;
        u8 extra[16];
        u8 extra_out[16];
        u32 n;
        long ssize;

        memset(&pose, 0, sizeof(pose));
        pose.x = FX(10);
        pose.y = FX(5);
        pose.z = FX(20);
        pose.tick = 7;
        memset(extra, 0xA5, sizeof(extra));
        mw_stream_init(&s, 12345u);

        if (!mw_stream_save_ext(&s, &pose, extra, sizeof(extra), "FUZZ.SAV")) {
            printf("  no pude crear FUZZ.SAV\n");
            return 1;
        }
        if (!mw_file_open_read(&f, "FUZZ.SAV")) {
            printf("  no pude releer FUZZ.SAV\n");
            return 1;
        }
        ssize = mw_file_size(&f);
        if (ssize <= 0 || ssize > (long)sizeof(filebuf) ||
            mw_file_read(&f, filebuf, (size_t)ssize) != (size_t)ssize) {
            mw_file_close(&f);
            return 1;
        }
        mw_file_close(&f);

        for (cut = 0; cut < ssize; ++cut) {
            if (mw_file_open_write(&f, "FUZZ.SAV")) {
                mw_file_write(&f, filebuf, (size_t)cut);
                mw_file_close(&f);
            }
            if (mw_stream_load_ext(&s, &pose, extra_out, sizeof(extra_out),
                                   &n, "FUZZ.SAV"))
                ++fails;    /* una truncacion nunca debe ser valida */
        }

        for (i = 0; i < 200; ++i) {
            memcpy(tmp, filebuf, (size_t)ssize);
            rng = rng * 1664525u + 1013904223u;
            tmp[(rng >> 8) % (u32)ssize] ^= 0xFF;
            if (mw_file_open_write(&f, "FUZZ.SAV")) {
                mw_file_write(&f, tmp, (size_t)ssize);
                mw_file_close(&f);
            }
            (void)mw_stream_load_ext(&s, &pose, extra_out, sizeof(extra_out),
                                     &n, "FUZZ.SAV");
        }
        remove("FUZZ.SAV");
    }

    if (fails == 0)
        printf("[fuzztest] OK (0 fallos)\n");
    else
        printf("[fuzztest] %d fallos\n", fails);
    return fails ? 1 : 0;
}

static int towntest(void)
{
    mw_town t1, t2;
    mw_worldpos c;
    mw_input in;
    s64 gx0, gz0;
    int i, b = -1;

    printf("[towntest] poblado, rutinas de vecinos, puertas, interior y guardado\n");
    g_fails = 0;
    c.x = FX(100);
    c.z = FX(-50);
    mw_town_generate(&t1, c, 12345);
    mw_town_generate(&t2, c, 12345);
    CHECK(t1.count == MW_TOWN_BUILDINGS, "numero de edificios");
    CHECK(t1.npc_count == MW_TOWN_NPCS, "vecinos generados");
    CHECK(t1.npc[0].kind == 3, "anciano en la plaza");
    CHECK(mw_town_hour(0) == 9, "hora inicial de manana");
    CHECK(mw_town_hour(30000u) == 10, "el reloj avanza");
    {
        mw_worldpos p1, p2;
        mw_town_npc_pos(&t1.npc[1], 0, &p1);
        mw_town_npc_pos(&t1.npc[1], 100000u, &p2);
        CHECK(mw_town_distance(p1, p2) > FX(2), "rutina cambia de sitio");
        CHECK(mw_town_npc_near(&t1, p1, 0, FX(0.8)) >= 0,
              "vecino detectable");
    }
    CHECK(mw_town_distance(t1.center, c) == 0, "centro del poblado");
    for (i = 0; i < t1.count; ++i) {
        CHECK(t1.b[i].valid, "edificio valido");
        CHECK(t1.b[i].pos.x == t2.b[i].pos.x &&
              t1.b[i].pos.z == t2.b[i].pos.z &&
              t1.b[i].door.x == t2.b[i].door.x &&
              t1.b[i].door.z == t2.b[i].door.z,
              "poblado determinista");
    }
    CHECK(mw_town_door_near(&t1, t1.b[0].door, FX(0.5)) == 0,
          "detectar puerta");
    {
        mw_worldpos door_far = t1.b[0].door;
        door_far.x += FX(100);
        CHECK(mw_town_door_near(&t1, door_far, FX(1)) < 0,
              "ignorar puerta lejana");
    }

    if (!mw_app_init()) {
        printf("  [FALLO] mw_app_init\n");
        return 1;
    }
    mw_app_set_scene(5);
    mw_app_set_freecam(0);
    memset(&in, 0, sizeof(in));
    for (i = 0; i < 180; ++i)
        mw_app_frame(&in, FX_ONE / 60, (u32)(i * 16));

    gx0 = mw_app_stream_global_x();
    gz0 = mw_app_stream_global_z();

    CHECK(mw_app_town_npc_count() == MW_TOWN_NPCS, "vecinos en el poblado");
    CHECK(mw_app_town_focus(0), "enfocar al anciano");
    in.pressed = (u32)1 << MW_ACT_INTERACT;
    mw_app_frame(&in, FX_ONE / 60, 3000);
    in.pressed = 0;
    in.pressed = (u32)1 << MW_ACT_OPT1;
    mw_app_frame(&in, FX_ONE / 60, 3016);
    in.pressed = 0;
    CHECK(mw_quest_active(mw_app_quest()), "el anciano ofrece la mision");
    mw_app_set_freecam(0);
    mw_app_frame(&in, FX_ONE / 60, 3032);

    in.pressed = (u32)1 << MW_ACT_OPT3;
    mw_app_frame(&in, FX_ONE / 60, 3040);
    in.pressed = 0;
    mw_app_frame(&in, FX_ONE / 60, 3056);

    {
        fx px = mw_app_camera()->x;
        fx pz = mw_app_camera()->z;

        mw_app_pause(1);
        in.held = (u32)1 << MW_ACT_FORWARD;
        for (i = 0; i < 10; ++i)
            mw_app_frame(&in, FX_ONE / 60, (u32)(3072 + i * 16));
        in.held = 0;
        CHECK(mw_app_camera()->x == px && mw_app_camera()->z == pz,
              "la pausa bloquea el movimiento");
        mw_app_pause(0);
        mw_app_frame(&in, FX_ONE / 60, 3200);
    }

    for (i = 0; i < MW_TOWN_BUILDINGS; ++i) {
        if (mw_app_town_enter(i)) {
            b = i;
            break;
        }
    }
    CHECK(b >= 0, "entrar en un edificio");
    CHECK(mw_app_is_inside(), "estado interior");

    in.pressed = (u32)1 << MW_ACT_INTERACT;
    mw_app_frame(&in, FX_ONE / 60, 4000);
    in.pressed = 0;
    CHECK(!mw_app_is_inside(), "salir del interior");
    CHECK(mw_app_stream_global_x() == gx0 &&
          mw_app_stream_global_z() == gz0, "volver al exterior");

    if (b >= 0) {
        CHECK(mw_app_town_enter(b), "entrar de nuevo");
        in.pressed = (u32)1 << MW_ACT_SAVE;
        mw_app_frame(&in, FX_ONE / 60, 5000);
        in.pressed = 0;
        in.pressed = (u32)1 << MW_ACT_LOAD;
        mw_app_frame(&in, FX_ONE / 60, 5016);
        in.pressed = 0;
        CHECK(!mw_app_is_inside(), "cargar estando dentro sale fuera");
        CHECK(mw_app_stream_global_x() == gx0 &&
              mw_app_stream_global_z() == gz0,
              "guardado interior usa la posicion exterior");
    }

    remove("MW3D.SAV");
    printf("[towntest] %s (%d fallos)\n", g_fails ? "FALLO" : "OK",
           g_fails);
    return g_fails ? 1 : 0;
}

static int dungeontest(void)
{
    mw_dungeon d1, d2;
    mw_input in;
    s64 gx0, gz0;
    int i;
    int ci;
    int ki;

    printf("[dungeontest] layout, escaleras, jefe, cofres, puertas y guardado\n");
    g_fails = 0;
    mw_dungeon_build(&d1, 999);
    mw_dungeon_build(&d2, 999);
    CHECK(d1.room_count >= 5, "salas generadas");
    CHECK(d1.pw.sector_count > d1.room_count, "pasillos/sectores");
    CHECK(d1.pw.portal_count >= 8, "portales");
    CHECK(d1.door_count > 0, "puerta con llave generada");
    CHECK(d1.key_count > 0, "llave generada");
    CHECK(d1.trap_count > 0, "trampas generadas");
    CHECK(d1.has_stair && mw_dungeon_near_stair(&d1, d1.stair_x,
                                                 d1.stair_z),
          "escalera a otra planta");
    CHECK(mw_dungeon_walkable(&d1, d1.stair_x, d1.stair_z),
          "escalera transitable");
    CHECK(d1.start_x == d2.start_x && d1.start_z == d2.start_z,
          "mazmorra determinista");
    {
        mw_dungeon d3;
        mw_dungeon_build(&d3, 1000);
        CHECK(d3.start_x != d1.start_x || d3.start_z != d1.start_z ||
              d3.room_count != d1.room_count,
              "planta distinta con otra semilla");
    }
    CHECK(mw_dungeon_walkable(&d1, d1.start_x, d1.start_z),
          "inicio transitable");
    CHECK(!mw_dungeon_walkable(&d1, d1.start_x + FX(100),
                               d1.start_z), "fuera no transitable");
    if (d1.door_count > 0) {
        mw_dungeon_door *dr = &d1.doors[0];
        CHECK(!mw_dungeon_walkable(&d1, dr->x, dr->z),
              "puerta cerrada bloquea");
        CHECK(mw_dungeon_door_near(&d1, dr->x, dr->z) == 0,
              "puerta detectable");
        CHECK(mw_dungeon_unlock_door(&d1, 0), "abrir puerta");
        CHECK(mw_dungeon_walkable(&d1, dr->x, dr->z),
              "puerta abierta transitable");
        {
            fx a0 = dr->anim;
            int t;
            mw_dungeon_update_doors(&d1, FX(0.25));
            CHECK(dr->anim > a0, "puerta se anima al abrir");
            for (t = 0; t < 10; ++t)
                mw_dungeon_update_doors(&d1, FX(0.1));
            CHECK(dr->anim == FX_ONE, "puerta abierta del todo");
        }
    }
    if (d1.key_count > 0) {
        ki = mw_dungeon_key_near(&d1, d1.keys[0].x, d1.keys[0].z);
        CHECK(ki == 0, "llave detectable");
        CHECK(mw_dungeon_take_key(&d1, 0), "recoger llave");
        CHECK(mw_dungeon_key_near(&d1, d1.keys[0].x, d1.keys[0].z) < 0,
              "llave recogida");
    }
    if (d1.trap_count > 0) {
        int dmg = mw_dungeon_trap_check(&d1, d1.traps[0].x,
                                        d1.traps[0].z);
        CHECK(dmg > 0, "trampa hace dano");
        CHECK(mw_dungeon_trap_check(&d1, d1.traps[0].x,
                                    d1.traps[0].z) == 0,
              "trampa desarmada");
    }
    CHECK(mw_dungeon_near_exit(&d1, d1.exit_x, d1.exit_z) == 1,
          "salida detectable");
    CHECK(d1.chest_count > 0, "cofres en la mazmorra");
    ci = mw_dungeon_chest_near(&d1, d1.chest_x[0], d1.chest_z[0]);
    CHECK(ci >= 0, "cofre detectable");
    if (ci >= 0) {
        mw_dungeon_loot_chest(&d1, ci);
        CHECK(mw_dungeon_chest_near(&d1, d1.chest_x[ci],
                                    d1.chest_z[ci]) < 0,
              "cofre saqueado");
    }
    if (d1.enemy_count > 0) {
        /* Persecucion: el enemigo se acerca al centro de su sala. */
        mw_dungeon_enemy *en = &d1.enemies[0];
        fx px = en->x, pz = en->z;
        fx dist0, dist1;

        for (i = 0; i < d1.rect_count; ++i) {
            if (en->x >= d1.rects[i].x0 && en->x <= d1.rects[i].x1 &&
                en->z >= d1.rects[i].z0 && en->z <= d1.rects[i].z1) {
                px = (d1.rects[i].x0 + d1.rects[i].x1) / 2;
                pz = (d1.rects[i].z0 + d1.rects[i].z1) / 2;
                break;
            }
        }
        dist0 = fx_dist2d(en->x, en->z, px, pz);
        for (i = 0; i < 240; ++i)
            mw_dungeon_update_enemies(&d1, px, pz, FX_ONE / 60);
        dist1 = fx_dist2d(en->x, en->z, px, pz);
        CHECK(dist0 > FX(1.6) && dist1 < dist0, "enemigo persigue al jugador");
    }
    if (d1.enemy_count > 0) {
        int k = mw_dungeon_attack(&d1, d1.enemies[0].x, d1.enemies[0].z);
        CHECK(k > 0 && d1.enemies[0].alive == 0, "derrotar enemigo interior");
        CHECK(d1.boss.alive, "jefe generado");
        CHECK(mw_dungeon_boss_near(&d1, d1.boss.x, d1.boss.z),
              "jefe detectable");
        {
            s32 hp0 = d1.boss.hp;
            CHECK(mw_dungeon_boss_hit(&d1, 1) == 0 &&
                  d1.boss.hp == hp0 - 1, "jefe recibe dano");
        }
        {
            u8 dbuf[MW_DUNGEON_SERIAL_SIZE];
            u8 v1[24];
            mw_dungeon d3;
            u32 dn = mw_dungeon_serialize(&d1, dbuf, sizeof(dbuf));
            CHECK(dn == MW_DUNGEON_SERIAL_SIZE, "serializar mazmorra");
            mw_dungeon_build(&d3, 999);
            CHECK(mw_dungeon_deserialize(&d3, dbuf, dn), "deserializar mazmorra");
            CHECK(d3.enemies[0].alive == 0, "enemigo persistente");
            if (ci >= 0)
                CHECK(d3.chest_looted[ci] == 1, "cofre persistente");
            CHECK(d3.doors[0].open == 1 && d3.doors[0].anim == FX_ONE,
                  "puerta persistente");
            CHECK(d3.keys[0].taken == 1, "llave persistente");
            CHECK(d3.traps[0].armed == 0, "trampa persistente");
            CHECK(d3.boss.alive == 1 && d3.boss.hp == d1.boss.hp,
                  "vida del jefe persistente");

            memset(v1, 0, sizeof(v1));
            v1[0] = 0x44;
            v1[1] = 1;
            v1[2] = (u8)d3.chest_count;
            v1[3] = (u8)d3.enemy_count;
            v1[4] = 1;
            mw_dungeon_build(&d3, 999);
            (void)mw_dungeon_unlock_door(&d3, 0);
            (void)mw_dungeon_take_key(&d3, 0);
            (void)mw_dungeon_trap_check(&d3, d3.traps[0].x,
                                        d3.traps[0].z);
            CHECK(mw_dungeon_deserialize(&d3, v1, sizeof(v1)),
                  "guardado v1 compatible");
            CHECK(d3.chest_looted[0] == 1, "v1 restaura cofres");
            CHECK(d3.doors[0].open == 0, "v1 restaura puerta cerrada");
            CHECK(d3.keys[0].taken == 0, "v1 restaura llave");
            CHECK(d3.traps[0].armed == 1, "v1 rearma trampa");
            CHECK(d3.boss.alive == 1 && d3.boss.hp == d3.boss.hp_max,
                  "v1 restaura jefe");
        }
    }
    {
        mw_camera cam;
        mw_palette_init();
        mw_textures_init();
        mw_render_init();
        memset(&cam, 0, sizeof(cam));
        cam.focal = FX(MW_FOCAL);
        cam.x = d1.start_x;
        cam.y = MW_EYE_HEIGHT;
        cam.z = d1.start_z;
        cam.yaw = 0;
        mw_render_begin(&cam);
        mw_dungeon_render(&d1, &cam, 0);
        CHECK(mw_stats.triangles > 0 && mw_stats.portals > 0,
              "render de mazmorra");
    }

    if (!mw_app_init()) {
        printf("  [FALLO] mw_app_init\n");
        return 1;
    }
    mw_app_set_scene(5);
    mw_app_set_freecam(0);
    memset(&in, 0, sizeof(in));
    for (i = 0; i < 180; ++i)
        mw_app_frame(&in, FX_ONE / 60, (u32)(i * 16));
    gx0 = mw_app_stream_global_x();
    gz0 = mw_app_stream_global_z();

    CHECK(mw_app_dungeon_enter(), "entrar en la mazmorra");
    CHECK(mw_app_is_in_dungeon(), "estado mazmorra");
    CHECK(mw_app_dungeon_focus(0) == 1, "camara enfoca puerta");
    CHECK(mw_app_dungeon_focus(1) == 1, "camara enfoca llave");
    CHECK(mw_app_dungeon_focus(2) == 1, "camara enfoca trampa");
    CHECK(mw_app_dungeon_focus(3) == 1, "camara enfoca jefe");
    CHECK(mw_app_dungeon_focus(4) == 1, "camara enfoca escalera");
    CHECK(mw_app_dungeon_floor() == 0, "empieza en la planta superior");
    CHECK(mw_app_dungeon_set_floor(1), "bajar a la cripta");
    CHECK(mw_app_dungeon_floor() == 1, "planta inferior activa");
    CHECK(mw_app_dungeon_set_floor(0), "subir a la planta superior");
    CHECK(mw_app_dungeon_floor() == 0, "planta superior activa");
    CHECK(mw_app_dungeon_set_floor(1), "bajar antes de guardar");
    CHECK(mw_quest_accept(mw_app_quest(), 12345), "aceptar mision");
    mw_quest_boss_defeated(mw_app_quest());
    CHECK(mw_quest_ready(mw_app_quest()), "mision lista");
    in.pressed = (u32)1 << MW_ACT_SAVE;
    mw_app_frame(&in, FX_ONE / 60, 4000);
    in.pressed = 0;
    in.pressed = (u32)1 << MW_ACT_LOAD;
    mw_app_frame(&in, FX_ONE / 60, 4016);
    in.pressed = 0;
    CHECK(!mw_app_is_in_dungeon(), "cargar dentro sale de la mazmorra");
    CHECK(mw_app_dungeon_floor() == 1, "planta persistente");
    CHECK(mw_quest_ready(mw_app_quest()), "mision persistente");
    CHECK(mw_app_stream_global_x() == gx0 &&
          mw_app_stream_global_z() == gz0,
          "mazmorra usa pose exterior");

    remove("MW3D.SAV");
    printf("[dungeontest] %s (%d fallos)\n", g_fails ? "FALLO" : "OK",
           g_fails);
    return g_fails ? 1 : 0;
}

static int rpgtest(void)
{
    mw_rpg r, r2;
    u8 buf[MW_RPG_SERIAL_SIZE];
    int gold0, pot0, level0;
    u32 n;

    printf("[rpgtest] estado, botin, niveles, muerte y serializacion\n");
    g_fails = 0;
    mw_rpg_init(&r);
    CHECK(r.hp == 100 && r.hp_max == 100, "vida inicial");
    CHECK(r.gold == 20 && r.potions == 2, "oro y pociones iniciales");

    gold0 = r.gold;
    mw_rpg_loot(&r, 0, 3);
    CHECK(r.gold > gold0, "loot de oro");
    pot0 = r.potions;
    mw_rpg_loot(&r, 1, 7);
    CHECK(r.potions == pot0 + 1, "loot de pocion");
    mw_rpg_loot(&r, 2, 11);
    CHECK(r.weapon == 1, "loot de arma");
    mw_rpg_loot(&r, 3, 13);
    CHECK(r.relics == 1, "loot de reliquia");

    CHECK(r.mana == 40 && r.mana_max == 40 && r.armor == 0 && r.spell == 0,
          "mana y magia iniciales");

    level0 = r.level;
    CHECK(mw_rpg_add_xp(&r, 250) > 0 && r.level > level0, "subida de nivel");
    CHECK(mw_rpg_add_xp(&r, 200) > 0 && r.level >= 3, "segundo nivel");
    CHECK(r.mana == r.mana_max && r.spell == 1 && r.armor >= 1,
          "mana, hechizo y armadura al subir de nivel");

    r.hp = 20;
    {
        s32 m0 = r.mana;
        CHECK(mw_rpg_cast_heal(&r) && r.hp > 20 && r.mana == m0 - 20,
              "lanzar curacion");
    }
    r.hp = r.hp_max;
    CHECK(!mw_rpg_cast_heal(&r), "no cura con vida llena");

    r.armor = 3;
    r.hp = r.hp_max;
    (void)mw_rpg_damage(&r, 10);
    CHECK(r.hp == r.hp_max - 4, "armadura reduce el dano");

    r.mana = 0;
    r.hp = 1;
    r.potions = 2;
    CHECK(mw_rpg_use_potion(&r) && r.mana == 15, "pocion restaura mana");

    {
        u8 ext[MW_RPG_EXT_SIZE];
        u8 bad[MW_RPG_EXT_SIZE];

        CHECK(mw_rpg_serialize_ext(&r, ext, sizeof(ext)) == MW_RPG_EXT_SIZE,
              "serializar extension");
        mw_rpg_init(&r2);
        CHECK(mw_rpg_deserialize_ext(&r2, ext, sizeof(ext)),
              "deserializar extension");
        CHECK(r2.mana == r.mana && r2.armor == r.armor &&
              r2.spell == r.spell, "extension restaurada");
        memcpy(bad, ext, sizeof(bad));
        bad[0] ^= 0xFF;
        CHECK(!mw_rpg_deserialize_ext(&r2, bad, sizeof(bad)),
              "magic de extension invalido");
    }

    r.hp = 50;
    pot0 = r.potions;
    CHECK(mw_rpg_use_potion(&r) && r.potions == pot0 - 1 && r.hp > 50,
          "usar pocion");
    CHECK(mw_rpg_damage(&r, 9999) && r.hp == 0, "caida");
    mw_rpg_respawn(&r);
    CHECK(r.hp > 0 && r.hp <= r.hp_max, "reaparecer");

    n = mw_rpg_serialize(&r, buf, sizeof(buf));
    CHECK(n == MW_RPG_SERIAL_SIZE, "tamano serializado");
    mw_rpg_init(&r2);
    CHECK(mw_rpg_deserialize(&r2, buf, n), "deserializar");
    CHECK(r2.hp == r.hp && r2.gold == r.gold &&
          r2.level == r.level && r2.weapon == r.weapon &&
          r2.kills == r.kills, "estado restaurado");

    CHECK(mw_rpg_line(0, 1, 0) != MW_NULL, "linea de dialogo");
    CHECK(mw_rpg_npc_name(1) != MW_NULL &&
          mw_rpg_weapon_name(&r) != MW_NULL, "nombres RPG");

    printf("[rpgtest] %s (%d fallos)\n", g_fails ? "FALLO" : "OK", g_fails);
    return g_fails ? 1 : 0;
}

static int streamtest(void)
{
    static mw_stream world;
    static mw_stream world2;
    mw_stream_pose pose, loaded;
    const char *path = "build/stream_test.sav";
    const mw_stream_record *rec;
    mw_camera cam;
    mw_worldpos wp;
    fx h0, h1, hA, hB, hSave;
    fx itemx = 0, itemz = 0, ttx = 0, ttz = 0;
    fx npcx = 0, npcz = 0;
    fx enx = 0, enz = 0;
    s64 item_cx = 0, item_cz = 0;
    s64 npc_cx = 0, npc_cz = 0;
    s64 enemy_cx = 0, enemy_cz = 0;
    s64 big;
    int item_idx = -1;
    int npc_idx = -1;
    int enemy_idx = -1;
    int i;

    printf("[streamtest] mundo grande + streaming + persistencia\n");
    fx_trig_init();
    g_fails = 0;

    mw_stream_init(&world, 424242u);

    /* La carga es incremental (presupuesto por frame): varios updates. */
    for (i = 0; i < 32; ++i)
        mw_stream_update(&world, 0, 0);

    printf("  chunks=%d/%d cargas=%u descargas=%u visitados=%d\n",
           mw_stream_loaded(&world), (int)MW_STREAM_SLOTS,
           (unsigned)mw_stream_loads(&world),
           (unsigned)mw_stream_unloads(&world),
           mw_stream_visited(&world));
    CHECK(mw_stream_loaded(&world) >= 9, "ventana inicial cargada");
    CHECK(mw_stream_loaded(&world) <= MW_STREAM_SLOTS, "cache acotada");
    CHECK(mw_stream_visited(&world) >= 9, "chunks registrados");
    CHECK(mw_stream_chunk_at(&world, 0, 0) != MW_NULL, "chunk central");

    h0 = mw_stream_height_at(&world, FX(3.25), FX(-7.5));
    CHECK(h0 > FX(-30) && h0 < FX(60), "altura en rango");

    /* Viaje de 10.000 unidades: entran y salen chunks de la cache. */
    for (i = 1; i <= 100; ++i)
        mw_stream_update(&world, FX(i * 100), FX(0));

    printf("  tras viaje: chunks=%d cargas=%u descargas=%u visitados=%d\n",
           mw_stream_loaded(&world),
           (unsigned)mw_stream_loads(&world),
           (unsigned)mw_stream_unloads(&world),
           mw_stream_visited(&world));
    CHECK(mw_stream_loaded(&world) <= MW_STREAM_SLOTS, "cache acotada al viajar");
    CHECK(mw_stream_unloads(&world) > 0, "descarga chunks al viajar");
    CHECK(mw_stream_generated(&world) > MW_STREAM_SLOTS, "genera chunks nuevos");
    CHECK(mw_stream_visited(&world) <= MW_STREAM_RECORDS,
          "tabla de registros acotada");

    h1 = mw_stream_height_at(&world, FX(3.25), FX(-7.5));
    CHECK(h1 == h0, "terreno determinista tras descargar");

    /* Volver: el chunk se regenera igual y la baliza persiste. */
    for (i = 0; i < 32; ++i)
        mw_stream_update(&world, 0, 0);
    CHECK(mw_stream_add_mark(&world, FX(3), FX(5), 1), "colocar baliza");
    rec = mw_stream_record_find(&world, 0, 0);
    CHECK(rec && rec->mark_count == 1, "baliza en registro");

    for (i = 0; i < 12; ++i)
        mw_stream_update(&world, FX(-900), FX(500));
    for (i = 0; i < 32; ++i)
        mw_stream_update(&world, 0, 0);

    rec = mw_stream_record_find(&world, 0, 0);
    CHECK(rec && rec->mark_count == 1, "baliza persiste al volver");
    CHECK(mw_stream_mark_count(&world) == 1, "contador de balizas");

    /* Objetos persistentes: buscar un cofre cargado cerca del origen. */
    for (i = 0; i < MW_STREAM_SLOTS; ++i) {
        const mw_stream_slot *sl = &world.slots[i];
        int j;

        if (!sl->valid)
            continue;
        if (sl->cx < -MW_STREAM_RADIUS || sl->cx > MW_STREAM_RADIUS ||
            sl->cz < -MW_STREAM_RADIUS || sl->cz > MW_STREAM_RADIUS)
            continue;
        for (j = 0; j < sl->chunk.item_count; ++j) {
            const mw_stream_record *rr =
                mw_stream_record_find(&world, sl->cx, sl->cz);
            if (rr && (rr->item_mask & ((u32)1 << j)))
                continue;
            item_cx = sl->cx;
            item_cz = sl->cz;
            item_idx = j;
            itemx = (fx)(sl->cx * MW_STREAM_CHUNK_FIXED) +
                    (fx)((u32)sl->chunk.items[j].lx << 8);
            itemz = (fx)(sl->cz * MW_STREAM_CHUNK_FIXED) +
                    (fx)((u32)sl->chunk.items[j].lz << 8);
            break;
        }
        if (item_idx >= 0)
            break;
    }
    CHECK(item_idx >= 0, "hay objetos en los chunks");
    if (item_idx >= 0) {
        CHECK(mw_stream_collect_item(&world, itemx, itemz) > 0,
              "recoger objeto");
        rec = mw_stream_record_find(&world, item_cx, item_cz);
        CHECK(rec && (rec->item_mask & ((u32)1 << item_idx)),
              "objeto marcado como recogido");
    }

    /* NPCs: buscar uno y comprobar que el saludo persiste. */
    for (i = 0; i < MW_STREAM_SLOTS; ++i) {
        const mw_stream_slot *sl = &world.slots[i];
        int j;

        if (!sl->valid)
            continue;
        if (sl->cx < -MW_STREAM_RADIUS || sl->cx > MW_STREAM_RADIUS ||
            sl->cz < -MW_STREAM_RADIUS || sl->cz > MW_STREAM_RADIUS)
            continue;
        for (j = 0; j < sl->chunk.npc_count; ++j) {
            npc_cx = sl->cx;
            npc_cz = sl->cz;
            npc_idx = j;
            npcx = (fx)(sl->cx * MW_STREAM_CHUNK_FIXED) +
                   (fx)((u32)sl->chunk.npcs[j].lx << 8);
            npcz = (fx)(sl->cz * MW_STREAM_CHUNK_FIXED) +
                   (fx)((u32)sl->chunk.npcs[j].lz << 8);
            break;
        }
        if (npc_idx >= 0)
            break;
    }
    CHECK(npc_idx >= 0, "hay NPCs en los chunks");
    if (npc_idx >= 0) {
        CHECK(mw_stream_talk_npc(&world, npcx, npcz) > 0, "hablar con NPC");
        rec = mw_stream_record_find(&world, npc_cx, npc_cz);
        CHECK(rec && (rec->npc_mask & ((u32)1 << npc_idx)),
              "NPC marcado como visitado");
    }

    /* Enemigos: atacar al mas cercano y comprobar la mascara persistente. */
    for (i = 0; i < MW_STREAM_SLOTS; ++i) {
        const mw_stream_slot *sl = &world.slots[i];
        int j;

        if (!sl->valid)
            continue;
        if (sl->cx < -MW_STREAM_RADIUS || sl->cx > MW_STREAM_RADIUS ||
            sl->cz < -MW_STREAM_RADIUS || sl->cz > MW_STREAM_RADIUS)
            continue;
        for (j = 0; j < sl->chunk.enemy_count; ++j) {
            enemy_cx = sl->cx;
            enemy_cz = sl->cz;
            enemy_idx = j;
            enx = (fx)(sl->cx * MW_STREAM_CHUNK_FIXED) +
                  (fx)((u32)sl->chunk.enemies[j].lx << 8);
            enz = (fx)(sl->cz * MW_STREAM_CHUNK_FIXED) +
                  (fx)((u32)sl->chunk.enemies[j].lz << 8);
            break;
        }
        if (enemy_idx >= 0)
            break;
    }
    CHECK(enemy_idx >= 0, "hay enemigos en los chunks");
    if (enemy_idx >= 0) {
        CHECK(mw_stream_enemy_threat(&world, enx, enz) > 0,
              "enemigo detectado como amenaza");
        CHECK(mw_stream_attack(&world, enx, enz) > 0, "derrotar enemigo");
        rec = mw_stream_record_find(&world, enemy_cx, enemy_cz);
        CHECK(rec && (rec->enemy_mask & ((u32)1 << enemy_idx)),
              "enemigo marcado como derrotado");
    }

    /* Descargar y volver: el objeto sigue recogido. */
    for (i = 0; i < 12; ++i)
        mw_stream_update(&world, FX(-900), FX(500));
    for (i = 0; i < 32; ++i)
        mw_stream_update(&world, 0, 0);
    rec = mw_stream_record_find(&world, item_cx, item_cz);
    CHECK(rec && (rec->item_mask & ((u32)1 << item_idx)),
          "objeto persiste al volver");
    rec = mw_stream_record_find(&world, npc_cx, npc_cz);
    CHECK(rec && (rec->npc_mask & ((u32)1 << npc_idx)),
          "NPC persiste al volver");
    rec = mw_stream_record_find(&world, enemy_cx, enemy_cz);
    CHECK(rec && (rec->enemy_mask & ((u32)1 << enemy_idx)),
          "enemigo persiste al volver");

    /* Coordenadas globales: rebase de un millon de chunks. */
    big = 1000000;
    mw_stream_rebase(&world, big, big);
    hA = mw_stream_height_at(&world, FX(10), FX(20));
    mw_stream_rebase(&world, big - 1, big);
    hB = mw_stream_height_at(&world, FX(74), FX(20));
    CHECK(hA == hB, "terreno continuo tras rebase global");
    wp = mw_stream_worldpos(&world, FX(74), FX(20));
    CHECK(wp.x == (s64)big * MW_STREAM_CHUNK_FIXED + FX(10) &&
          wp.z == (s64)big * MW_STREAM_CHUNK_FIXED + FX(20),
          "worldpos supera el rango de fx");

    /* Viaje rapido: desde el chunk millon vuelve a la baliza global 0. */
    CHECK(mw_stream_fast_travel(&world, FX(10), FX(10), &ttx, &ttz),
          "viaje rapido encuentra baliza");
    CHECK(mw_stream_base_cx(&world) == 0 &&
          mw_stream_base_cz(&world) == 0 &&
          ttx == FX(3) && ttz == FX(5),
          "viaje rapido ajusta el origen");

    /* Guardado/carga con base global lejana. */
    mw_stream_rebase(&world, big, big);
    hSave = mw_stream_height_at(&world, FX(10), FX(20));
    pose.x = FX(10);
    pose.y = hSave + MW_EYE_HEIGHT;
    pose.z = FX(20);
    pose.yaw = 123;
    pose.pitch = -45;
    pose.tick = 777;
    remove(path);
    CHECK(mw_stream_save(&world, &pose, path), "escribir guardado");

    mw_stream_init(&world, 999);
    CHECK(mw_stream_loaded(&world) == 0, "mundo nuevo vacio");
    CHECK(mw_stream_load(&world, &loaded, path), "leer guardado");
    CHECK(world.seed == 424242u, "semilla restaurada");
    CHECK(mw_stream_base_cx(&world) == big &&
          mw_stream_base_cz(&world) == big,
          "origen global restaurado");
    CHECK(loaded.x == pose.x && loaded.z == pose.z &&
          loaded.tick == pose.tick, "posicion local restaurada");
    CHECK(mw_stream_mark_count(&world) == 1, "balizas restauradas");
    rec = mw_stream_record_find(&world, item_cx, item_cz);
    CHECK(rec && (rec->item_mask & ((u32)1 << item_idx)),
          "objetos restaurados");
    rec = mw_stream_record_find(&world, npc_cx, npc_cz);
    CHECK(rec && (rec->npc_mask & ((u32)1 << npc_idx)),
          "NPCs restaurados");
    rec = mw_stream_record_find(&world, enemy_cx, enemy_cz);
    CHECK(rec && (rec->enemy_mask & ((u32)1 << enemy_idx)),
          "enemigos restaurados");
    CHECK(mw_stream_height_at(&world, FX(10), FX(20)) == hSave,
          "terreno restaurado");

    /* Extra RPG: se guarda tras los registros y entra en el CRC. */
    {
        u8 extra_in[4] = { 0xDE, 0xAD, 0xBE, 0xEF };
        u8 extra_out[4] = { 0, 0, 0, 0 };
        u32 ext_n = 0;

        CHECK(mw_stream_save_ext(&world, &pose, extra_in, 4, path),
              "guardado con bloque extra");
        mw_stream_init(&world2, 77);
        CHECK(mw_stream_load_ext(&world2, &loaded, extra_out,
                                 sizeof(extra_out), &ext_n, path),
              "carga con bloque extra");
        CHECK(ext_n == 4 && memcmp(extra_in, extra_out, 4) == 0,
              "bloque extra restaurado");
    }

    /* Render real del terreno para validar el pipeline. */
    mw_palette_init();
    mw_textures_init();
    mw_render_init();
    for (i = 0; i < 32; ++i)
        mw_stream_update(&world, FX(10), FX(20));

    memset(&cam, 0, sizeof(cam));
    cam.focal = FX(MW_FOCAL);
    cam.x = FX(10);
    cam.y = hSave + MW_EYE_HEIGHT;
    cam.z = FX(20);
    cam.yaw = 0;
    cam.pitch = -60;
    mw_render_begin(&cam);
    mw_stream_render(&world, &cam, 0);
    printf("  render tri=%lu\n", (unsigned long)mw_stats.triangles);
    CHECK(mw_stats.triangles > 100, "terreno visible");

    /* CRC: un byte corrupto debe rechazar la carga sin tocar el mundo. */
    {
        FILE *f = fopen(path, "r+b");
        if (f) {
            int c;
            fseek(f, 0, SEEK_END);
            if (ftell(f) > 0) {
                fseek(f, -1, SEEK_END);
                c = fgetc(f);
                fseek(f, -1, SEEK_END);
                fputc(c ^ 0xFF, f);
            }
            fclose(f);
        }
        mw_stream_init(&world, 1);
        CHECK(!mw_stream_load(&world, &loaded, path),
              "CRC rechaza guardado corrupto");
    }

    /* Perfil compacto <= 8 KB para memory card de PS1. */
    {
        static u8 mem_buf[MW_SAVE_COMPACT_MAX];
        static mw_stream mem_world;
        mw_stream_pose mp;
        const u8 extra_in[4] = { 0x11, 0x22, 0x33, 0x44 };
        u8 extra_out[4] = { 0, 0, 0, 0 };
        u32 extra_len = 0;
        u32 used;

        mw_stream_init(&world, 12345u);
        mw_stream_update(&world, FX(10), FX(10));
        mw_stream_add_mark(&world, FX(10), FX(10), 1);
        memset(&mp, 0, sizeof(mp));
        mp.x = FX(10);
        mp.z = FX(10);
        mp.tick = 42u;

        used = mw_stream_save_mem(&world, &mp, extra_in, sizeof(extra_in),
                                  mem_buf, sizeof(mem_buf));
        CHECK(used > 0 && used <= MW_SAVE_COMPACT_MAX,
              "save_mem cabe en 8 KB (memory card PS1)");
        CHECK(mw_stream_load_mem(&mem_world, &loaded, extra_out,
                                 sizeof(extra_out), &extra_len,
                                 mem_buf, used) == 1,
              "load_mem roundtrip OK");
        CHECK(extra_len == sizeof(extra_in) &&
              memcmp(extra_in, extra_out, sizeof(extra_in)) == 0,
              "load_mem conserva bloque extra");
        CHECK(mw_stream_mark_count(&mem_world) == 1,
              "load_mem conserva baliza");

        mem_buf[used - 1] ^= 0xFF;
        CHECK(mw_stream_load_mem(&mem_world, &loaded, extra_out,
                                 sizeof(extra_out), &extra_len,
                                 mem_buf, used) == 0,
              "load_mem rechaza CRC corrupto");
        printf("  save_mem compacto: %u / %u bytes\n",
               (unsigned)used, (unsigned)MW_SAVE_COMPACT_MAX);
    }

    /* Compara solo el contenido util: la cola de props[]/items[]... de un
     * slot reutilizado conserva datos del chunk anterior y la estructura
     * tiene relleno final, asi que memcmp del struct no sirve. */
#define CHUNK_EQ(a, b) ((a) && (b) && \
    memcmp((a)->cells, (b)->cells, sizeof((a)->cells)) == 0 && \
    (a)->prop_count == (b)->prop_count && \
    (a)->item_count == (b)->item_count && \
    (a)->npc_count == (b)->npc_count && \
    (a)->enemy_count == (b)->enemy_count && (a)->flags == (b)->flags && \
    memcmp((a)->props, (b)->props, (a)->prop_count * sizeof((a)->props[0])) == 0 && \
    memcmp((a)->items, (b)->items, (a)->item_count * sizeof((a)->items[0])) == 0 && \
    memcmp((a)->npcs, (b)->npcs, (a)->npc_count * sizeof((a)->npcs[0])) == 0 && \
    memcmp((a)->enemies, (b)->enemies, \
           (a)->enemy_count * sizeof((a)->enemies[0])) == 0)

    /* Invariancia al rebase: un chunk global debe generarse identico sea
     * cual sea el origen local desde el que se carga, tambien muy lejos
     * (~2^35 chunks, cerca del limite del formato de guardado). */
    {
        const s64 gx = ((s64)1 << 35) + 3;
        const s64 gz = -((s64)1 << 34) - 5;
        const fx cu = FX(MW_STREAM_CHUNK_UNITS);
        const mw_stream_chunk *ca, *cb;
        int k, same_h = 1;

        mw_stream_init(&world, 777u);
        mw_stream_init(&world2, 777u);
        mw_stream_rebase(&world, gx, gz);          /* G en local (0,0)  */
        mw_stream_rebase(&world2, gx - 1, gz + 1); /* G en local (1,-1) */
        for (k = 0; k < 32; ++k) {
            mw_stream_update(&world, FX(32), FX(32));
            mw_stream_update(&world2, cu + FX(32), -cu + FX(32));
        }
        ca = mw_stream_chunk_at(&world, gx, gz);
        cb = mw_stream_chunk_at(&world2, gx, gz);
        CHECK(ca && cb, "chunk lejano cargado desde dos origenes");
        CHECK(CHUNK_EQ(ca, cb), "chunk lejano identico con otro origen");
        for (k = 0; k < 16; ++k) {
            fx px = FX(1) + (fx)k * FX(3.7);
            fx pz = FX(2) + (fx)k * FX(2.9);
            if (mw_stream_height_at(&world, px, pz) !=
                mw_stream_height_at(&world2, px + cu, pz - cu))
                same_h = 0;
        }
        CHECK(same_h, "altura lejana identica con otro origen");
    }

    /* Viaje con rebase por frontera (como mw_app) frente a salto directo:
     * la cache LRU, los registros y el origen no deben alterar el mundo. */
    {
        const fx cu = FX(MW_STREAM_CHUNK_UNITS);
        fx px = FX(32);
        const mw_stream_chunk *ca, *cb;
        int k;

        mw_stream_init(&world, 4242u);
        for (k = 0; k < 10 * 64; ++k) {
            px += FX(1);
            if (px >= cu) {   /* cruzo frontera: rebase de un chunk */
                px -= cu;
                mw_stream_rebase(&world, mw_stream_base_cx(&world) + 1,
                                 mw_stream_base_cz(&world));
            }
            mw_stream_update(&world, px, FX(32));
        }
        for (k = 0; k < 32; ++k)
            mw_stream_update(&world, px, FX(32));

        mw_stream_init(&world2, 4242u);
        mw_stream_rebase(&world2, 10, 0);
        for (k = 0; k < 32; ++k)
            mw_stream_update(&world2, px, FX(32));

        CHECK(mw_stream_base_cx(&world) == 10, "10 rebases al viajar");
        ca = mw_stream_chunk_at(&world, 10, 0);
        cb = mw_stream_chunk_at(&world2, 10, 0);
        CHECK(CHUNK_EQ(ca, cb), "viaje con rebases == salto directo");
        CHECK(mw_stream_height_at(&world, px, FX(20)) ==
              mw_stream_height_at(&world2, px, FX(20)),
              "altura tras viaje == salto directo");
        printf("  rebase: chunk 2^35 y viaje de 10 chunks deterministas\n");
    }
#undef CHUNK_EQ

    remove(path);
    printf("[streamtest] %s (%d fallos)\n", g_fails ? "FALLO" : "OK",
           g_fails);
    return g_fails ? 1 : 0;
}

static int questtest(void)
{
    mw_quest q, q2;
    u8 buf[MW_QUEST_SERIAL_SIZE];
    u8 bad[MW_QUEST_SERIAL_SIZE];
    u32 n;
    s32 gold, xp;

    printf("[questtest] oferta, jefe, recompensa y serializacion\n");
    g_fails = 0;
    mw_quest_init(&q);
    CHECK(!mw_quest_active(&q) && !mw_quest_ready(&q) &&
          !mw_quest_done(&q), "mision inicial vacia");
    CHECK(!mw_quest_turn_in(&q), "no se cobra sin completar");
    CHECK(mw_quest_accept(&q, 777), "aceptar mision");
    CHECK(mw_quest_active(&q) && q.progress == 0, "mision activa");
    CHECK(!mw_quest_accept(&q, 888), "no se duplica la mision");
    gold = mw_quest_gold_reward(&q);
    xp = mw_quest_xp_reward(&q);
    CHECK(gold > 0 && xp > 0, "recompensa positiva");
    CHECK(mw_quest_objective(&q)[0] != '\0', "objetivo con texto");

    mw_quest_boss_defeated(&q);
    CHECK(mw_quest_ready(&q) && q.progress == 1, "jefe derrotado completa");
    n = mw_quest_serialize(&q, buf, sizeof(buf));
    CHECK(n == MW_QUEST_SERIAL_SIZE, "serializar mision");
    mw_quest_init(&q2);
    CHECK(mw_quest_deserialize(&q2, buf, n), "deserializar mision");
    CHECK(mw_quest_ready(&q2) && q2.seed == q.seed, "estado persistente");

    CHECK(mw_quest_turn_in(&q2), "cobrar mision");
    CHECK(mw_quest_done(&q2), "mision completada");
    CHECK(!mw_quest_turn_in(&q2), "no se cobra dos veces");

    memcpy(bad, buf, sizeof(bad));
    bad[0] = 0;
    mw_quest_init(&q2);
    CHECK(!mw_quest_deserialize(&q2, bad, sizeof(bad)),
          "magic invalido rechazado");
    CHECK(!mw_quest_deserialize(&q2, buf, 4), "tamano invalido rechazado");

    printf("[questtest] %s (%d fallos)\n", g_fails ? "FALLO" : "OK",
           g_fails);
    return g_fails ? 1 : 0;
}

static void pack_put16(u8 *p, u32 v)
{
    p[0] = (u8)(v & 0xFF);
    p[1] = (u8)((v >> 8) & 0xFF);
}

static void pack_put32(u8 *p, u32 v)
{
    p[0] = (u8)(v & 0xFF);
    p[1] = (u8)((v >> 8) & 0xFF);
    p[2] = (u8)((v >> 16) & 0xFF);
    p[3] = (u8)((v >> 24) & 0xFF);
}

/* Codificador LZSS de referencia (lento; solo para el test). */
static u32 lzss_encode_ref(const u8 *src, u32 n, u8 *dst, u32 cap)
{
    u32 o = 0, i = 0, flags_pos = 0;
    int bits = 0;

    while (i < n) {
        u32 best_len = 0, best_off = 0, start, maxl, k, l;

        if (bits == 0) {
            if (o >= cap)
                return 0;
            flags_pos = o;
            dst[o++] = 0;
            bits = 8;
        }

        start = (i > 4095) ? i - 4095 : 0;
        maxl = (n - i < 18) ? n - i : 18;
        for (k = i; k-- > start; ) {
            l = 0;
            while (l < maxl && src[k + l] == src[i + l])
                ++l;
            if (l > best_len) {
                best_len = l;
                best_off = i - k;
            }
        }

        if (best_len >= 3) {
            if (o + 2 > cap)
                return 0;
            dst[o++] = (u8)(best_off & 0xFF);
            dst[o++] = (u8)((((best_off >> 8) & 0x0F) << 4) |
                            (best_len - 3));
            i += best_len;
        } else {
            if (o >= cap)
                return 0;
            dst[flags_pos] |= (u8)(1u << (bits - 1));
            dst[o++] = src[i++];
        }
        --bits;
    }
    return o;
}

static int packtest(void)
{
    u8 buf[128];
    u8 out[16];
    mw_pack pk;
    const mw_pack_entry *e;

    printf("[packtest] lector MWPK, RLE, busqueda y corrupcion\n");
    g_fails = 0;
    memset(buf, 0, sizeof(buf));

    /* Cabecera + 2 entradas (64 bytes) => datos en 80. */
    pack_put32(buf + 0, MW_PACK_MAGIC);
    pack_put16(buf + 4, MW_PACK_VERSION);
    pack_put16(buf + 6, 2);
    pack_put32(buf + 8, 80);

    /* Entrada 0: "DATA.BIN", cruda, 4 bytes en 80. */
    memcpy(buf + 16, "DATA.BIN", 9);
    pack_put32(buf + 32, 80);
    pack_put32(buf + 36, 4);
    pack_put32(buf + 40, 4);
    buf[44] = MW_PACK_TYPE_DATA;
    buf[45] = 0;

    /* Entrada 1: "RLE.BIN", RLE, 5 bytes en 84 -> 10 bytes. */
    memcpy(buf + 48, "RLE.BIN", 8);
    pack_put32(buf + 64, 84);
    pack_put32(buf + 68, 5);
    pack_put32(buf + 72, 10);
    buf[76] = MW_PACK_TYPE_MODEL;
    buf[77] = MW_PACK_FLAG_RLE;

    memcpy(buf + 80, "HOLA", 4);
    buf[84] = 0x00; buf[85] = 0x08; buf[86] = 0x00;
    buf[87] = 'A';  buf[88] = 'B';

    CHECK(mw_pack_open(&pk, buf, 89), "abrir pack valido");
    CHECK(mw_pack_find(&pk, "DATA.BIN") != MW_NULL, "busqueda exacta");
    CHECK(mw_pack_find(&pk, "NOPE.BIN") == MW_NULL, "nombre ausente");
    e = mw_pack_find_path(&pk, "assets/models/rle.bin");
    CHECK(e != MW_NULL && e->raw_size == 10, "busqueda por ruta y basename");

    memset(out, 0xEE, sizeof(out));
    e = mw_pack_find(&pk, "DATA.BIN");
    CHECK(mw_pack_read(&pk, e, out, sizeof(out)) == 4, "leer crudo");
    CHECK(memcmp(out, "HOLA", 4) == 0, "contenido crudo");

    e = mw_pack_find(&pk, "RLE.BIN");
    CHECK(mw_pack_read(&pk, e, out, sizeof(out)) == 10, "descomprimir RLE");
    CHECK(out[0] == 0 && out[7] == 0 && out[8] == 'A' && out[9] == 'B',
          "contenido RLE");
    CHECK(mw_pack_read(&pk, e, out, 9) == 0, "destino pequeno rechazado");

    buf[0] ^= 0xFF;
    CHECK(!mw_pack_open(&pk, buf, 89), "magic corrupto rechazado");
    buf[0] ^= 0xFF;

    buf[68] = 2;    /* RLE truncado: 00 08 sin valor */
    CHECK(mw_pack_open(&pk, buf, 89), "pack truncado sigue abriendo");
    CHECK(mw_pack_read(&pk, mw_pack_find(&pk, "RLE.BIN"), out,
                       sizeof(out)) == 0, "RLE truncado rechazado");
    buf[68] = 6;

    pack_put16(buf + 6, 0);
    CHECK(!mw_pack_open(&pk, buf, 89), "pack sin entradas rechazado");
    pack_put16(buf + 6, 2);

    mw_pack_set_global(&pk);
    CHECK(mw_pack_global() == &pk, "pack global registrado");
    mw_pack_set_global(MW_NULL);

    /* ---------- LZSS ---------- */
    {
        static const char msg[] =
            "MOTOR3D LZSS LZSS LZSS MOTOR3D 123123123 MOTOR3D ABCABCABC";
        u8 raw[sizeof(msg) - 1];
        u8 comp[128];
        u8 dec[128];
        u8 lbuf[192];
        mw_pack lp;
        const mw_pack_entry *le;
        u32 clen;

        memcpy(raw, msg, sizeof(raw));
        clen = lzss_encode_ref(raw, (u32)sizeof(raw), comp, sizeof(comp));
        CHECK(clen > 0 && clen < (u32)sizeof(raw), "LZSS comprime");

        memset(lbuf, 0, sizeof(lbuf));
        pack_put32(lbuf + 0, MW_PACK_MAGIC);
        pack_put16(lbuf + 4, MW_PACK_VERSION);
        pack_put16(lbuf + 6, 1);
        pack_put32(lbuf + 8, 48);
        memcpy(lbuf + 16, "LZSS.BIN", 9);
        pack_put32(lbuf + 32, 48);
        pack_put32(lbuf + 36, clen);
        pack_put32(lbuf + 40, (u32)sizeof(raw));
        lbuf[44] = MW_PACK_TYPE_DATA;
        lbuf[45] = MW_PACK_FLAG_LZSS;
        memcpy(lbuf + 48, comp, clen);

        CHECK(mw_pack_open(&lp, lbuf, 48 + clen), "abrir pack LZSS");
        le = mw_pack_find(&lp, "LZSS.BIN");
        CHECK(le != MW_NULL, "entrada LZSS");
        memset(dec, 0, sizeof(dec));
        CHECK(mw_pack_read(&lp, le, dec, sizeof(dec)) == (u32)sizeof(raw),
              "descomprimir LZSS");
        CHECK(memcmp(dec, raw, sizeof(raw)) == 0, "contenido LZSS");
        CHECK(mw_pack_read(&lp, le, dec, (u32)sizeof(raw) - 1) == 0,
              "LZSS destino pequeno");

        pack_put32(lbuf + 36, clen - 1);
        CHECK(mw_pack_open(&lp, lbuf, 48 + clen - 1),
              "pack LZSS truncado abre");
        CHECK(mw_pack_read(&lp, mw_pack_find(&lp, "LZSS.BIN"), dec,
                           sizeof(dec)) == 0, "LZSS truncado rechazado");

        pack_put32(lbuf + 36, clen);
        lbuf[45] = MW_PACK_FLAG_RLE | MW_PACK_FLAG_LZSS;
        CHECK(!mw_pack_open(&lp, lbuf, 48 + clen), "RLE+LZSS excluyentes");
    }

    printf("[packtest] %s (%d fallos)\n", g_fails ? "FALLO" : "OK", g_fails);
    return g_fails ? 1 : 0;
}

static int audiotest(void)
{    printf("[audiotest] eventos, mute y sink de audio\n");
    g_fails = 0;
    g_audio_events = 0;
    g_audio_last_sfx = -1;

    mw_audio_init(test_audio_sink);
    CHECK(mw_audio_muted() == 1, "arranca silenciado");
    mw_audio_set_muted(0);

    mw_audio_play(MW_SFX_STEP);
    CHECK(mw_audio_played() == 1, "primer evento emitido");
    CHECK(mw_audio_last() == MW_SFX_STEP, "ultimo evento paso");
    CHECK(g_audio_events == 1 && g_audio_last_sfx == MW_SFX_STEP,
          "sink recibe el paso");

    mw_audio_set_muted(1);
    CHECK(mw_audio_muted() == 1, "mute activo");
    mw_audio_play(MW_SFX_HIT);
    CHECK(mw_audio_played() == 1, "mute no emite");
    CHECK(g_audio_events == 1, "mute no llega al sink");
    CHECK(mw_audio_last() == MW_SFX_HIT, "ultimo evento aun se registra");

    CHECK(mw_audio_toggle_mute() == 0, "toggle reactiva");
    mw_audio_play(MW_SFX_LOOT);
    CHECK(mw_audio_played() == 2, "evento tras reactivar");
    CHECK(g_audio_events == 2 && g_audio_last_sfx == MW_SFX_LOOT,
          "sink recibe botin");

    mw_audio_play((mw_sfx)99);
    CHECK(mw_audio_played() == 2, "evento invalido ignorado");

    mw_audio_shutdown();
    mw_audio_play(MW_SFX_LEVEL);
    CHECK(g_audio_events == 2, "shutdown desconecta el sink");

    printf("[audiotest] %s (%d fallos)\n", g_fails ? "FALLO" : "OK",
           g_fails);
    return g_fails ? 1 : 0;
}

static int streamflow(void)
{
    mw_input in;
    s64 gx0, gz0;
    int gold_saved, pot_saved;
    int i;
    int ok = 1;

    printf("[streamflow] escena 5: baliza, guardado, viaje y carga\n");
    if (!mw_app_init()) {
        printf("  [FALLO] mw_app_init\n");
        return 1;
    }
    mw_app_set_scene(5);
    mw_app_set_freecam(0);

    memset(&in, 0, sizeof(in));

    /* Dejar que se cargue la ventana y asentar la camara. */
    for (i = 0; i < 180; ++i)
        mw_app_frame(&in, FX_ONE / 60, (u32)(i * 16));

    gx0 = mw_app_stream_global_x();
    gz0 = mw_app_stream_global_z();

    /* Diálogo y compra con ratón: el estado RPG debe viajar en el guardado. */
    mw_app_rpg_dialog(1);
    in.mouse_x = 100;
    in.mouse_y = 150;
    in.mouse_clicked = 1;
    mw_app_frame(&in, FX_ONE / 60, 2800);
    in.mouse_clicked = 0;
    if ((int)mw_app_rpg()->gold != 10 ||
        (int)mw_app_rpg()->potions != 3) {
        printf("  [FALLO] el clic de compra no actualizo el RPG\n");
        ok = 0;
    }
    gold_saved = (int)mw_app_rpg()->gold;
    pot_saved = (int)mw_app_rpg()->potions;

    /* La extension RPG (mana/armadura/hechizo) tambien debe persistir.
     * El test quita el const porque no hay setter publico. */
    ((mw_rpg *)mw_app_rpg())->armor = 2;
    ((mw_rpg *)mw_app_rpg())->spell = 1;
    ((mw_rpg *)mw_app_rpg())->mana = 7;
    ((mw_rpg *)mw_app_rpg())->mana_max = 55;
    in.mouse_x = 210;
    in.mouse_clicked = 1;
    mw_app_frame(&in, FX_ONE / 60, 2816);
    in.mouse_clicked = 0;

    in.pressed = (u32)1 << MW_ACT_MARK;
    mw_app_frame(&in, FX_ONE / 60, 3000);
    in.pressed = 0;

    in.pressed = (u32)1 << MW_ACT_SAVE;
    mw_app_frame(&in, FX_ONE / 60, 3016);
    in.pressed = 0;

    /* Gastar oro después de guardar; F9 debe restaurarlo. */
    mw_app_rpg_dialog(1);
    for (i = 0; i < 2; ++i) {
        in.pressed = (u32)1 << MW_ACT_OPT2;
        mw_app_frame(&in, FX_ONE / 60, (u32)(3030 + i * 16));
        in.pressed = 0;
    }
    in.pressed = (u32)1 << MW_ACT_OPT3;
    mw_app_frame(&in, FX_ONE / 60, 3060);
    in.pressed = 0;

    /* Viajar lejos sin mover al jugador. */
    mw_app_teleport(FX(4000), FX(20), FX(4000), 0, 0);
    for (i = 0; i < 120; ++i)
        mw_app_frame(&in, FX_ONE / 60, (u32)(3100 + i * 16));

    if (mw_app_stream_global_x() < gx0 + FX(1000) ||
        mw_app_stream_global_z() < gz0 + FX(1000)) {
        printf("  [FALLO] el teletransporte no movio la posicion global\n");
        ok = 0;
    }

    /* Viaje rapido: T debe volver a la baliza guardada. */
    in.pressed = (u32)1 << MW_ACT_TRAVEL;
    mw_app_frame(&in, FX_ONE / 60, 5000);
    in.pressed = 0;
    if (mw_app_stream_global_x() != gx0 ||
        mw_app_stream_global_z() != gz0) {
        printf("  [FALLO] el viaje rapido no llego a la baliza\n");
        ok = 0;
    }

    /* Volver a alejarse y cargar la partida con F9. */
    mw_app_teleport(FX(5000), FX(20), FX(5000), 0, 0);
    for (i = 0; i < 60; ++i)
        mw_app_frame(&in, FX_ONE / 60, (u32)(5200 + i * 16));
    in.pressed = (u32)1 << MW_ACT_LOAD;
    mw_app_frame(&in, FX_ONE / 60, 6000);
    in.pressed = 0;

    printf("  guardado en mundo (%lld,%lld), cargado en (%lld,%lld)\n",
           (long long)(gx0 >> 16), (long long)(gz0 >> 16),
           (long long)(mw_app_stream_global_x() >> 16),
           (long long)(mw_app_stream_global_z() >> 16));

    if (mw_app_stream_global_x() != gx0 ||
        mw_app_stream_global_z() != gz0) {
        printf("  [FALLO] la carga no restauro la posicion global\n");
        ok = 0;
    }
    if ((int)mw_app_rpg()->gold != gold_saved ||
        (int)mw_app_rpg()->potions != pot_saved) {
        printf("  [FALLO] la carga no restauro el estado RPG\n");
        ok = 0;
    }
    if (mw_app_rpg()->armor != 2 || mw_app_rpg()->spell != 1 ||
        mw_app_rpg()->mana != 7 || mw_app_rpg()->mana_max != 55) {
        printf("  [FALLO] la carga no restauro la extension RPG\n");
        ok = 0;
    }
    printf("  RPG: oro %d, pociones %d\n",
           (int)mw_app_rpg()->gold, (int)mw_app_rpg()->potions);

    remove("MW3D.SAV");
    printf("[streamflow] %s\n", ok ? "OK (guardado/carga de la escena)" :
                                     "FALLO");
    return ok ? 0 : 1;
}

/* Flujo completo de la escena 6: render por software, streaming, vuelta
 * al planeta, vista orbital y freecam cerca de la superficie. */
static int archiflow(void)
{
    mw_input in;
    mw_archi *ar;
    int i, ok = 1, seen = 0, frames = 0, lapped = 0;
    int min_tris = 1000000, max_tris = 0;
    u32 loads0, evict0, cross0;

    printf("[archiflow] escena 6: cubo-esfera, streaming y vuelta\n");
    if (!mw_app_init()) {
        printf("  [FALLO] mw_app_init\n");
        return 1;
    }
    mw_app_set_scene(6);
    mw_app_set_freecam(0);
    ar = mw_app_archi();
    if (!ar) {
        printf("  [FALLO] escena 6 no disponible\n");
        return 1;
    }
    memset(&in, 0, sizeof(in));

    /* 1. Reposo: el pool debe llenarse y dibujar sin huecos. */
    for (i = 0; i < 12; ++i) {
        int tr;
        mw_app_frame(&in, FX_ONE / 60, (u32)(i * 16));
        mw_app_render();
        tr = (int)mw_stats.triangles;
        if (tr < min_tris) min_tris = tr;
        if (tr > max_tris) max_tris = tr;
    }
    printf("  reposo: pool=%d/%d necesarios=%u max=%u lod=%uH/%uL tris=%d\n",
           mw_archi_slots_ready(ar), (int)MW_ARCHI_SLOTS,
           (unsigned)ar->last_needed, (unsigned)ar->needed_max,
           (unsigned)ar->last_lod0, (unsigned)ar->last_lod1,
           (int)mw_stats.triangles);
    if (mw_archi_slots_ready(ar) < 6 || mw_stats.triangles == 0) {
        printf("  [FALLO] el pool no se llena en reposo\n");
        ok = 0;
    }
    if (ar->needed_max > MW_ARCHI_SLOTS) {
        printf("  [FALLO] se necesitan mas chunks que slots del pool\n");
        ok = 0;
    }

    /* 2. Vuelta al planeta corriendo por el ecuador, con render cada frame. */
    mw_app_archi_place(0, FX(32), FX(32), 1024, 0);
    in.held = ((u32)1 << MW_ACT_FORWARD) | ((u32)1 << MW_ACT_RUN);
    for (i = 0; i < 6000; ++i) {
        int tr;
        in.pressed = ((i % 24) == 0) ? ((u32)1 << MW_ACT_JUMP) : 0u;
        mw_app_frame(&in, FX_ONE / 60, (u32)(i * 16));
        mw_app_render();
        frames = i + 1;
        tr = (int)mw_stats.triangles;
        if (tr < min_tris) min_tris = tr;
        if (tr > max_tris) max_tris = tr;
        seen |= 1 << mw_archi_face(ar);
        if (ar->crossings >= 4 && mw_archi_face(ar) == 0 &&
            ar->u >= FX(31) && ar->u <= FX(33) &&
            ar->v >= FX(29) && ar->v <= FX(35)) {
            lapped = 1;
            break;
        }
    }
    cross0 = ar->crossings;
    printf("  vuelta: frames=%d cruces=%u caras=0x%x recorrido=%.1f u "
           "tris=[%d..%d]\n", frames, (unsigned)cross0, seen,
           (double)ar->traveled / 65536.0, min_tris, max_tris);
    if (!lapped || cross0 < 4 || (seen & 0x0F) != 0x0F) {
        printf("  [FALLO] no se completa la vuelta al planeta\n");
        ok = 0;
    }
    printf("  streaming: cargas=%u descargas=%u fuera=%u max_necesarios=%u "
           "podado=%u/%u/%u\n",
           (unsigned)ar->loads, (unsigned)ar->evictions,
           (unsigned)ar->scratch_builds, (unsigned)ar->needed_max,
           (unsigned)ar->culled_horizon, (unsigned)ar->culled_frustum,
           (unsigned)ar->culled_fog);
    if (ar->loads < 8) {
        printf("  [FALLO] el streaming no construyo chunks\n");
        ok = 0;
    }
    if (ar->scratch_builds > 60) {
        printf("  [FALLO] demasiados chunks fuera de presupuesto (tirones)\n");
        ok = 0;
    }

    /* 3. Freecam orbital: globo completo desde el mapa logico. */
    in.held = 0;
    in.pressed = 0;
    mw_app_teleport(FX(0), FX(25), FX(100), 2048, -140);
    for (i = 0; i < 4; ++i) {
        mw_app_frame(&in, FX_ONE / 60, (u32)(100000 + i * 16));
        mw_app_render();
    }
    printf("  orbital: orbit=%d tris=%d\n", ar->orbit, (int)mw_stats.triangles);
    if (!ar->orbit || mw_stats.triangles < 500) {
        printf("  [FALLO] la vista orbital no dibuja el globo\n");
        ok = 0;
    }

    /* 4. Freecam cerca de la superficie: chunks reales con LOD. */
    mw_app_teleport(FX(0), FX(9), FX(61), 2048, -120);
    loads0 = ar->loads;
    evict0 = ar->evictions;
    for (i = 0; i < 16; ++i) {
        mw_app_frame(&in, FX_ONE / 60, (u32)(110000 + i * 16));
        mw_app_render();
    }
    printf("  freecam superficie: orbit=%d tris=%d cargas=%u descargas=%u\n",
           ar->orbit, (int)mw_stats.triangles,
           (unsigned)(ar->loads - loads0), (unsigned)(ar->evictions - evict0));
    if (ar->orbit || mw_stats.triangles < 400) {
        printf("  [FALLO] freecam de superficie no dibuja chunks\n");
        ok = 0;
    }

    /* 5. Barrido de horizontes: el peor caso (cumbre mas alta, 8 rumbos)
     *    no debe superar los slots del pool. */
    {
        int f, k, besth = -1, pf = 0, pi = 0, pj = 0;
        u32 worst = 0;
        for (f = 0; f < MW_ARCHI_FACES; ++f) {
            int x, y;
            u8 h, at;
            for (y = 0; y < MW_ARCHI_N; ++y)
                for (x = 0; x < MW_ARCHI_N; ++x)
                    if (mw_archi_cell_info(ar, f, x, y, &h, &at) &&
                        !(at & MW_ARCHI_RIVER_BIT) && h > besth) {
                        besth = h; pf = f; pi = x; pj = y;
                    }
        }
        for (k = 0; k < 8; ++k) {
            mw_app_archi_place(pf, ((fx)pi << 16) + FX_HALF,
                               ((fx)pj << 16) + FX_HALF, k * 512, -20);
            for (i = 0; i < 3; ++i) {
                mw_app_frame(&in, FX_ONE / 60, (u32)(120000 + i * 16));
                mw_app_render();
            }
            if (ar->last_needed > worst)
                worst = ar->last_needed;
        }
        printf("  cumbre: cara=%d h=%d  peor_necesarios=%u  max_historico=%u "
               "slots=%d\n", pf + 1, besth, (unsigned)worst,
               (unsigned)ar->needed_max, (int)MW_ARCHI_SLOTS);
        if (worst > MW_ARCHI_SLOTS) {
            printf("  [FALLO] desde la cumbre se necesitan mas chunks que "
                   "slots\n");
            ok = 0;
        }
    }

    printf("[archiflow] %s\n", ok ? "OK (escena 6: streaming + vuelta + orbital)"
                                   : "FALLO");
    return ok ? 0 : 1;
}

static int parse_cam(const char *arg, fx *x, fx *y, fx *z, int *yaw, int *pitch)
{
    double dx, dy, dz;
    int yy, pp;
    if (sscanf(arg, "%lf,%lf,%lf,%d,%d", &dx, &dy, &dz, &yy, &pp) != 5)
        return 0;
    *x = (fx)(dx * 65536.0);
    *y = (fx)(dy * 65536.0);
    *z = (fx)(dz * 65536.0);
    *yaw = yy;
    *pitch = pp;
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Planeta cubo-esfera (escena 6): topologia, generacion, streaming, vuelta  */
/* ------------------------------------------------------------------------- */
static int architest(void)
{
    static mw_archi a;
    static mw_archi b;
    static mw_archi c;
    int f, i, j, k;
    int land = 0, ocean = 0, river = 0, snow = 0, desert = 0, forest = 0;
    int jungle = 0, rock = 0, hmax = 0, hmin = 255, beach = 0, tundra = 0;
    int fails;
    int cross0, lapped = 0, frames = 0, seen = 0;
    u8 start_biome;
    u32 t0;

    printf("[architest] planeta cubo-esfera 6 islas (v2.1)\n");
    g_fails = 0;

    fails = mw_archi_check_topology();
    CHECK(fails == 0, "LUT de 24 entradas coherente con la esfera 3D");

    t0 = GetTickCount();
    mw_archi_init(&a, 0x1B0A7E52u);
    printf("  init: %lu ms  estado=%u B (%u KB)\n",
           (unsigned long)(GetTickCount() - t0),
           (unsigned)mw_archi_state_bytes(),
           (unsigned)(mw_archi_state_bytes() / 1024u));

    fails = mw_archi_check_seams(&a);
    CHECK(fails == 0, "costuras de aristas/esquinas sin grietas");

    for (f = 0; f < MW_ARCHI_FACES; ++f) {
        for (j = 0; j < MW_ARCHI_N; ++j) {
            for (i = 0; i < MW_ARCHI_N; ++i) {
                u8 h = 0, at = 0;
                if (!mw_archi_cell_info(&a, f, i, j, &h, &at))
                    continue;
                if (h > hmax) hmax = h;
                if (h < hmin) hmin = h;
                if (h <= MW_ARCHI_H_SEA) {
                    ocean++;
                } else {
                    land++;
                }
                if (at & MW_ARCHI_RIVER_BIT) river++;
                switch (MW_ARCHI_BIOME(at)) {
                case MW_ARCHI_B_BEACH: beach++; break;
                case MW_ARCHI_B_DESERT: desert++; break;
                case MW_ARCHI_B_FOREST: forest++; break;
                case MW_ARCHI_B_JUNGLE: jungle++; break;
                case MW_ARCHI_B_ROCK: rock++; break;
                case MW_ARCHI_B_TUNDRA: tundra++; break;
                case MW_ARCHI_B_SNOW: snow++; break;
                default: break;
                }
            }
        }
    }
    printf("  mapa: tierra=%d mar=%d rios=%d  H=[%d..%d]\n",
           land, ocean, river, hmin, hmax);
    printf("  biomas: playa=%d desierto=%d selva=%d bosque=%d roca=%d "
           "tundra=%d nieve=%d\n", beach, desert, jungle, forest, rock,
           tundra, snow);
    CHECK(land > 246 * 6 && land < 246 * 45, "tierra entre 10% y 45% del globo");
    CHECK(ocean > 0, "hay oceanos");
    CHECK(river > 40, "hay rios globales");
    CHECK(hmax > 140, "hay montanas");
    CHECK(desert > 0 && forest > 0 && snow > 0 && jungle > 0,
          "variedad de biomas (desierto/bosque/selva/nieve)");
    CHECK(mw_archi_state_bytes() <= 128u * 1024u,
          "presupuesto estatico <= 128 KB");
    CHECK(mw_archi_river_cells(&a) == (u32)river, "contador de rios coincide");

    /* Determinismo: misma semilla -> mismo planeta; otra semilla -> distinto. */
    mw_archi_init(&b, 0x1B0A7E52u);
    CHECK(memcmp(a.hgt, b.hgt, sizeof(a.hgt)) == 0 &&
          memcmp(a.att, b.att, sizeof(a.att)) == 0,
          "generacion determinista con la misma semilla");
    mw_archi_init(&c, 0x1B0A7E53u);
    CHECK(memcmp(a.hgt, c.hgt, sizeof(a.hgt)) != 0,
          "otra semilla genera otro planeta");

    /* Vuelta completa al planeta caminando por el ecuador (6 caras). */
    mw_archi_init(&c, 0x1B0A7E52u);
    mw_archi_place(&c, 0, FX(32), FX(32), 1024, 0);
    start_biome = MW_ARCHI_BIOME(
        c.att[(c.face * MW_ARCHI_N + (u32)(c.v >> 16)) * MW_ARCHI_N +
              (u32)(c.u >> 16)]);
    (void)start_biome;
    for (k = 0; k < 12000; ++k) {
        mw_input in;
        mw_camera cam;
        memset(&in, 0, sizeof(in));
        in.held = ((u32)1 << MW_ACT_FORWARD) | ((u32)1 << MW_ACT_RUN);
        if ((k % 24) == 0)
            in.pressed = (u32)1 << MW_ACT_JUMP;
        mw_archi_player_update(&c, &in, FX_ONE / 60, &cam);
        mw_archi_update(&c, &cam, FX_ONE / 60);
        seen |= 1 << mw_archi_face(&c);
        frames = k + 1;
        if (c.crossings >= 4 && mw_archi_face(&c) == 0 &&
            c.u >= FX(31) && c.u <= FX(33) &&
            c.v >= FX(29) && c.v <= FX(35)) {
            lapped = 1;
            break;
        }
    }
    cross0 = (int)c.crossings;
    printf("  vuelta: frames=%d cruces=%d cara=%d uv=(%.2f,%.2f) "
           "recorrido=%.1f u caras=0x%x\n",
           frames, cross0, mw_archi_face(&c),
           (double)c.u / 65536.0, (double)c.v / 65536.0,
           (double)c.traveled / 65536.0, seen);
    CHECK(cross0 >= 4, "cruza al menos 4 aristas (6 caras)");
    CHECK((seen & 0x0F) == 0x0F, "visita las 4 caras ecuatoriales");
    CHECK(lapped, "completa la vuelta y regresa al punto de partida");

    /* Teleport a los polos: la gravedad y el cruce siguen siendo coherentes. */
    mw_archi_place(&c, 4, FX(32), FX(32), 0, 0);
    CHECK(mw_archi_altitude(&c) >= 0, "spawn en el polo norte es valido");
    {
        fx alt = mw_archi_altitude(&c);
        u8 biome = mw_archi_biome(&c);
        printf("  polo norte: alt=%.2f bioma=%s\n",
               (double)alt / 65536.0, mw_archi_biome_name(biome));
    }
    mw_archi_place(&c, 5, FX(32), FX(32), 0, 0);
    CHECK(mw_archi_altitude(&c) >= 0, "spawn en el polo sur es valido");

    printf("[architest] %s (%d fallos)\n", g_fails ? "FALLO" : "OK", g_fails);
    return g_fails ? 1 : 0;
}

/* Mapa ASCII del planeta (depuracion de biomas, rios y spawn). */
static int archimap(void)
{
    static mw_archi a;
    static const char k_ch[] = ".bdsgfghtn~";
    int f, i, j;

    mw_archi_init(&a, 0x1B0A7E52u);
    for (f = 0; f < MW_ARCHI_FACES; ++f) {
        printf("cara %d %s%s\n", f, mw_archi_face_name(f),
               a.face == f ? "  <-- spawn" : "");
        for (j = MW_ARCHI_N - 2; j >= 0; j -= 2) {
            char row[MW_ARCHI_N / 2 + 1];
            for (i = 0; i < MW_ARCHI_N; i += 2) {
                u8 h = 0, at = 0;
                char c;
                mw_archi_cell_info(&a, f, i, j, &h, &at);
                if (at & MW_ARCHI_RIVER_BIT)
                    c = '~';
                else if (h <= MW_ARCHI_H_SEA)
                    c = '.';
                else
                    c = k_ch[MW_ARCHI_BIOME(at)];
                if (a.face == f && (int)(a.u >> 17) == i / 2 &&
                    (int)(a.v >> 17) == j / 2)
                    c = '@';
                row[i / 2] = c;
            }
            row[MW_ARCHI_N / 2] = 0;
            printf("  %s\n", row);
        }
    }
    printf("spawn: cara %d  u=%.2f v=%.2f  bioma=%s\n",
           mw_archi_face(&a), (double)a.u / 65536.0,
           (double)a.v / 65536.0, mw_archi_biome_name(mw_archi_biome(&a)));
    return 0;
}

static int memreport(void)
{
    size_t fb = sizeof(mw_fb);
    size_t zbuf = sizeof(mw_zbuf);
    size_t stream = sizeof(mw_stream);
    size_t rec = sizeof(mw_stream_record);
    size_t total = fb + zbuf + stream;

    printf("[memreport] huella estatica de nucleo (perfil actual)\n");
    printf("  mw_fb:            %8lu B (%.1f KB)\n",
           (unsigned long)fb, (double)fb / 1024.0);
    printf("  mw_zbuf:          %8lu B (%.1f KB)\n",
           (unsigned long)zbuf, (double)zbuf / 1024.0);
    printf("  mw_stream:        %8lu B (%.1f KB)  [%d slots, %d records x %lu B]\n",
           (unsigned long)stream, (double)stream / 1024.0,
           MW_STREAM_SLOTS, MW_STREAM_RECORDS, (unsigned long)rec);
    printf("  save_mem max:     %8lu B (%.1f KB)  (bloque PS1 = 8 KB)\n",
           (unsigned long)MW_SAVE_COMPACT_MAX,
           (double)MW_SAVE_COMPACT_MAX / 1024.0);
    printf("  mw_archi:         %8lu B (%.1f KB)  [cubo-esfera 6 islas: mapa 48 KB + pool 16]\n",
           (unsigned long)sizeof(mw_archi), (double)sizeof(mw_archi) / 1024.0);
    total += sizeof(mw_archi);
    printf("  subtotal medido:  %8lu B (%.1f KB)  vs PS1 2048 KB / DOS 8192 KB\n",
           (unsigned long)total, (double)total / 1024.0);
    return 0;
}

int main(int argc, char **argv)
{
    const char *out = "build/shot.ppm";
    int scene = 0;
    int frames = 2;
    int i;
    int have_cam = 0;
    int player_cam = 0;
    int hold_forward = 0;
    int hold_run = 0;
    int planet_test = 0;
    int cache_test = 0;
    int system_test = 0;
    int flight_test = 0;
    int render_each = 0;
    int cycles = 0;
    int start_flight = 0;
    int hold_up = 0;
    int hold_down = 0;
    int open_map = 0;
    int mark_here = 0;
    int rpg_inv = 0;
    int rpg_talk = 0;
    int enemy_shot = 0;
    int town_shot = 0;
    int inside_shot = 0;
    int dungeon_shot = 0;
    int dungeon_focus = -1;
    int dungeon_floor = -1;
    int quest_log_shot = 0;
    int quest_accept_shot = 0;
    int pause_shot = 0;
    int bench = 0;
    int light_override = -1;
    int torch_level = -1;
    int weather_kind = -1;
    const char *archi_arg = 0;
    const char *model_path = 0;
    const char *pack_path = 0;
    fx cx = 0, cy = 0, cz = 0;
    int cyaw = 0, cpitch = 0;

    QueryPerformanceFrequency(&g_qpc_freq);
    mw_profile_set_tick_fn(qpc_ticks);
    mw_profile_set_ticks_per_sec(1000000u);

    for (i = 1; i < argc; ++i) {
        if (!strcmp(argv[i], "--selftest")) {
            return selftest();
        } else if (!strcmp(argv[i], "--modeltest")) {
            return modeltest();
        } else if (!strcmp(argv[i], "--memreport")) {
            return memreport();
        } else if (!strcmp(argv[i], "--fuzztest")) {
            return fuzztest();
        } else if (!strcmp(argv[i], "--scripttest")) {
            return scripttest();
        } else if (!strcmp(argv[i], "--navtest")) {
            return navtest();
        } else if (!strcmp(argv[i], "--streamtest")) {
            return streamtest();
        } else if (!strcmp(argv[i], "--rpgtest")) {
            return rpgtest();
        } else if (!strcmp(argv[i], "--questtest")) {
            return questtest();
        } else if (!strcmp(argv[i], "--audiotest")) {
            return audiotest();
        } else if (!strcmp(argv[i], "--packtest")) {
            return packtest();
        } else if (!strcmp(argv[i], "--towntest")) {
            return towntest();
        } else if (!strcmp(argv[i], "--dungeontest")) {
            return dungeontest();
        } else if (!strcmp(argv[i], "--architest")) {
            return architest();
        } else if (!strcmp(argv[i], "--archiflow")) {
            return archiflow();
        } else if (!strcmp(argv[i], "--archimap")) {
            return archimap();
        } else if (!strcmp(argv[i], "--streamflow")) {
            return streamflow();
        } else if (!strcmp(argv[i], "--planettest")) {
            planet_test = 1;
        } else if (!strcmp(argv[i], "--cachetest")) {
            cache_test = 1;
        } else if (!strcmp(argv[i], "--systemtest")) {
            system_test = 1;
        } else if (!strcmp(argv[i], "--flighttest")) {
            flight_test = 1;
        } else if (!strcmp(argv[i], "--flight")) {
            start_flight = 1;
        } else if (!strcmp(argv[i], "--up")) {
            hold_up = 1;
        } else if (!strcmp(argv[i], "--down")) {
            hold_down = 1;
        } else if (!strcmp(argv[i], "--map")) {
            open_map = 1;
        } else if (!strcmp(argv[i], "--mark")) {
            mark_here = 1;
        } else if (!strcmp(argv[i], "--inv")) {
            rpg_inv = 1;
        } else if (!strcmp(argv[i], "--talk")) {
            rpg_talk = 1;
        } else if (!strcmp(argv[i], "--enemy")) {
            enemy_shot = 1;
        } else if (!strcmp(argv[i], "--town")) {
            town_shot = 1;
        } else if (!strcmp(argv[i], "--inside")) {
            inside_shot = 1;
        } else if (!strcmp(argv[i], "--dungeon")) {
            dungeon_shot = 1;
        } else if (!strcmp(argv[i], "--focus") && i + 1 < argc) {
            const char *w = argv[++i];
            if (!strcmp(w, "door"))
                dungeon_focus = 0;
            else if (!strcmp(w, "key"))
                dungeon_focus = 1;
            else if (!strcmp(w, "trap"))
                dungeon_focus = 2;
            else if (!strcmp(w, "boss"))
                dungeon_focus = 3;
            else if (!strcmp(w, "stairs"))
                dungeon_focus = 4;
        } else if (!strcmp(argv[i], "--floor") && i + 1 < argc) {
            dungeon_floor = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "--journal")) {
            quest_log_shot = 1;
        } else if (!strcmp(argv[i], "--quest")) {
            quest_accept_shot = 1;
        } else if (!strcmp(argv[i], "--pause")) {
            pause_shot = 1;
        } else if (!strcmp(argv[i], "--archi") && i + 1 < argc) {
            archi_arg = argv[++i];
        } else if (!strcmp(argv[i], "--model") && i + 1 < argc) {
            model_path = argv[++i];
        } else if (!strcmp(argv[i], "--pack") && i + 1 < argc) {
            pack_path = argv[++i];
        } else if (!strcmp(argv[i], "--out") && i + 1 < argc) {
            out = argv[++i];
        } else if (!strcmp(argv[i], "--scene") && i + 1 < argc) {
            scene = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "--frames") && i + 1 < argc) {
            frames = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "--cam") && i + 1 < argc) {
            have_cam = parse_cam(argv[++i], &cx, &cy, &cz, &cyaw, &cpitch);
        } else if (!strcmp(argv[i], "--player")) {
            player_cam = 1;
        } else if (!strcmp(argv[i], "--forward")) {
            hold_forward = 1;
        } else if (!strcmp(argv[i], "--run")) {
            hold_run = 1;
        } else if (!strcmp(argv[i], "--bench")) {
            bench = 1;
            render_each = 1;
        } else if (!strcmp(argv[i], "--light") && i + 1 < argc) {
            light_override = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "--torch") && i + 1 < argc) {
            torch_level = atoi(argv[++i]);
        } else if (!strcmp(argv[i], "--weather") && i + 1 < argc) {
            const char *ww = argv[++i];
            if (!strcmp(ww, "rain")) weather_kind = 1;
            else if (!strcmp(ww, "snow")) weather_kind = 2;
            else weather_kind = 0;
        } else if (!strcmp(argv[i], "--render-each")) {
            render_each = 1;
        } else if (!strcmp(argv[i], "--cycle") && i + 1 < argc) {
            cycles = atoi(argv[++i]);
        }
    }

    if (planet_test) {
        scene = 2;
        frames = 6470;
        hold_forward = 1;
        hold_run = 1;
    }

    if (cache_test) {
        scene = 2;
        frames = 8;
        render_each = 1;
    }

    if (system_test) {
        scene = 2;
        frames = 1;
        render_each = 1;
    }

    if (flight_test) {
        scene = 2;
        frames = 1;
    }

    if (!mw_app_init()) {
        fprintf(stderr, "mw_app_init fallo\n");
        return 1;
    }

    mw_app_set_scene(scene);
    if (light_override >= 0)
        mw_app_set_light_override(light_override);
    if (torch_level >= 0)
        mw_app_set_torch(torch_level);
    if (weather_kind >= 0)
        mw_app_set_weather(weather_kind);
    if (scene == 5) {
        if (mark_here)
            mw_app_stream_mark_here();
        if (open_map)
            mw_app_stream_map(1);
        if (rpg_inv)
            mw_app_rpg_inventory(1);
        if (rpg_talk)
            mw_app_rpg_dialog(1);
    }
    if (pack_path) {
        static u8 pack_mem[512u * 1024u];
        static mw_pack pack;
        if (mw_pack_load_file(&pack, pack_path, pack_mem, (u32)sizeof(pack_mem)))
            mw_pack_set_global(&pack);
        else
            fprintf(stderr, "no pude abrir pack %s\n", pack_path);
    }
    if (model_path && !mw_app_load_model(model_path)) {
        fprintf(stderr, "no pude cargar modelo %s\n", model_path);
        return 1;
    }
    if (have_cam)
        mw_app_teleport(cx, cy, cz, cyaw, cpitch);
    else if (player_cam)
        mw_app_set_freecam(0);
    else if (scene == 0)
        mw_app_teleport(FX(0), FX(14), FX(46), 2048, -220);
    else if (scene == 3)
        mw_app_teleport(0, FX(2.2), FX(-5), 0, -50);
    else if (scene == 5)
        mw_app_set_freecam(0);
    else if (scene == 6)
        mw_app_set_freecam(0);
    else
        mw_app_teleport(FX(-7), FX(2), 0, 1024, 0);

    if (scene == 5 && enemy_shot) {
        mw_input zin;
        fx ex, ez, gy;

        memset(&zin, 0, sizeof(zin));
        for (i = 0; i < 120; ++i)
            mw_app_frame(&zin, FX_ONE / 60, (u32)(i * 16));
        if (mw_app_stream_nearest_enemy(&ex, &ez)) {
            gy = mw_app_stream_height_at(ex, ez);
            mw_app_teleport(ex, gy + FX(2), ez - FX(10), 0, 0);
        }
    }

    if (scene == 5 && town_shot) {
        fx tx, tz;
        s32 yaw = 0;
        if (mw_app_town_door_info(0, &tx, &tz, &yaw)) {
            fx cx = tx + fx_mul(fx_sin(yaw), FX(9));
            fx cz = tz + fx_mul(fx_cos(yaw), FX(9));
            fx gy = mw_app_stream_height_at(cx, cz);
            mw_app_teleport(cx, gy + FX(2), cz,
                            fx_angle_norm(yaw + MW_HALF_TURN), 0);
        }
    }

    if (scene == 5 && inside_shot)
        mw_app_town_enter(0);

    if (scene == 5 && (dungeon_shot || dungeon_focus >= 0)) {
        mw_app_dungeon_enter();
        if (dungeon_floor >= 0)
            mw_app_dungeon_set_floor(dungeon_floor);
        if (dungeon_focus >= 0)
            mw_app_dungeon_focus(dungeon_focus);
    }

    if (scene == 5 && quest_accept_shot)
        (void)mw_quest_accept(mw_app_quest(), 4242u);
    if (scene == 5 && quest_log_shot)
        mw_app_quest_log(1);
    if (scene == 5 && pause_shot)
        mw_app_pause(1);

    if (scene == 6 && archi_arg) {
        double au = 32.0, av = 32.0;
        int af = 0, ayaw = 1024, apitch = -40, an;
        an = sscanf(archi_arg, "%d,%lf,%lf,%d,%d", &af, &au, &av, &ayaw,
                    &apitch);
        if (an >= 4)
            mw_app_archi_place(af, (fx)(au * 65536.0), (fx)(av * 65536.0),
                               ayaw, apitch);
    }

    if (scene == 2) {
        int k;
        for (k = 0; k < cycles; ++k)
            mw_app_cycle_planet();
    }

    if (start_flight && scene == 2)
        mw_app_enter_flight();

    {
        mw_input in;
        u32 held = 0;

        memset(&in, 0, sizeof(in));
        if (hold_forward)
            held |= (u32)1 << MW_ACT_FORWARD;
        if (hold_run)
            held |= (u32)1 << MW_ACT_RUN;
        if (hold_up)
            held |= (u32)1 << MW_ACT_UP;
        if (hold_down)
            held |= (u32)1 << MW_ACT_LOOK_DOWN;

        if (bench)
            mw_profile_reset();

        for (i = 0; i < frames; ++i) {
            in.held = held;
            in.pressed = 0;
            mw_profile_begin_frame();
            mw_profile_begin(MW_PROF_SIM);
            mw_app_frame(&in, FX_ONE / 60, (u32)(i * 16));
            mw_profile_end(MW_PROF_SIM);
            if (render_each) {
                mw_profile_begin(MW_PROF_RENDER);
                mw_app_render();
                mw_profile_end(MW_PROF_RENDER);
            }
            mw_profile_end_frame();
        }

        if (planet_test) {
            u32 laps = mw_app_planet_laps();
            fx home = mw_app_planet_home_distance();
            printf("PLANET TEST: laps=%u traveled=%d circ=%d home=%d\n",
                   (unsigned)laps,
                   (int)fx_round(mw_app_planet_traveled()),
                   (int)fx_round(mw_app_planet_circumference()),
                   (int)fx_round(home));
            if (laps >= 1 && home < FX(5)) {
                printf("PLANET TEST: OK (vuelta completa, regreso al inicio)\n");
                return 0;
            }
            printf("PLANET TEST: FALLO\n");
            return 1;
        }

        if (cache_test) {
            u32 hits, misses;
            mw_planet_cache_stats(&hits, &misses);
            printf("CACHE TEST: hits=%u misses=%u water_tris=%u\n",
                   (unsigned)hits, (unsigned)misses,
                   (unsigned)mw_planet_water_tris());
            if (hits > 0 && misses > 0) {
                printf("CACHE TEST: OK (reutiliza parches entre frames)\n");
                return 0;
            }
            printf("CACHE TEST: FALLO\n");
            return 1;
        }

        if (system_test) {
            int a0 = mw_app_system_active();
            int r0 = mw_app_system_rebases();
            int a1, a2, r1, r2;
            mw_vec3 c0, c1, c2;
            int ok;

            c0 = mw_app_system_active_center();
            mw_app_cycle_planet();
            a1 = mw_app_system_active();
            r1 = mw_app_system_rebases();
            c1 = mw_app_system_active_center();
            mw_app_cycle_planet();
            a2 = mw_app_system_active();
            r2 = mw_app_system_rebases();
            c2 = mw_app_system_active_center();

            printf("SYSTEM TEST: active %d->%d->%d rebases %d->%d->%d\n",
                   a0, a1, a2, r0, r1, r2);
            printf("SYSTEM TEST: centros activos (%d,%d,%d) (%d,%d,%d) (%d,%d,%d)\n",
                   (int)fx_round(c0.x), (int)fx_round(c0.y), (int)fx_round(c0.z),
                   (int)fx_round(c1.x), (int)fx_round(c1.y), (int)fx_round(c1.z),
                   (int)fx_round(c2.x), (int)fx_round(c2.y), (int)fx_round(c2.z));

            ok = a1 == (a0 + 1) % MW_SYSTEM_PLANETS &&
                 a2 == (a1 + 1) % MW_SYSTEM_PLANETS &&
                 r1 == r0 + 1 && r2 == r1 + 1 &&
                 fx_abs(c0.x) < FX(0.01) && fx_abs(c0.y) < FX(0.01) &&
                 fx_abs(c0.z) < FX(0.01) &&
                 fx_abs(c1.x) < FX(0.01) && fx_abs(c1.y) < FX(0.01) &&
                 fx_abs(c1.z) < FX(0.01) &&
                 fx_abs(c2.x) < FX(0.01) && fx_abs(c2.y) < FX(0.01) &&
                 fx_abs(c2.z) < FX(0.01);

            if (ok) {
                printf("SYSTEM TEST: OK (planeta activo rebasado al origen)\n");
                return 0;
            }
            printf("SYSTEM TEST: FALLO\n");
            return 1;
        }

        if (flight_test) {
            mw_input fin;
            int flying, started, guard, done;

            memset(&fin, 0, sizeof(fin));
            mw_app_enter_flight();
            flying = mw_app_is_flying();
            started = mw_app_start_landing();
            guard = 0;
            while ((mw_app_is_landing() || mw_app_is_flying()) && guard < 300) {
                mw_app_frame(&fin, FX_ONE / 60, (u32)(guard * 16));
                guard++;
            }
            done = !mw_app_is_flying() && !mw_app_is_landing();
            printf("FLIGHT TEST: flying=%d landing=%d frames=%d done=%d\n",
                   flying, started, guard, done);
            if (flying && started && done) {
                printf("FLIGHT TEST: OK (despegue, descenso y aterrizaje)\n");
                return 0;
            }
            printf("FLIGHT TEST: FALLO\n");
            return 1;
        }

        if (!bench)
            mw_app_render();

        if (bench) {
            mw_profile_stats pr;
            u64 nframes;
            u64 us_frame, us_sim, us_render;
            u64 overdraw;

            mw_profile_snapshot(&pr);
            nframes = pr.frames ? pr.frames : 1;
            us_frame = pr.ticks_total[MW_PROF_FRAME] * 1000000u /
                       ((u64)pr.ticks_per_sec * nframes);
            us_sim = pr.ticks_total[MW_PROF_SIM] * 1000000u /
                     ((u64)pr.ticks_per_sec * nframes);
            us_render = pr.ticks_total[MW_PROF_RENDER] * 1000000u /
                        ((u64)pr.ticks_per_sec * nframes);
            overdraw = pr.pixels_shaded * 100u /
                       (pr.pixels_written ? pr.pixels_written : 1u);

            printf("bench,scene=%d,frames=%llu,us_frame=%llu,us_sim=%llu,"
                   "us_render=%llu,tris=%llu,draws=%llu,"
                   "spans=%llu,shaded=%llu,ztested=%llu,zreject=%llu,"
                   "texels=%llu,written=%llu,"
                   "mip0=%llu,mip1=%llu,mip2=%llu,mip3=%llu,"
                   "overdraw_x100=%llu,hash=%08lx,defer_ovf=%lu\n",
                   scene,
                   (unsigned long long)pr.frames,
                   (unsigned long long)us_frame,
                   (unsigned long long)us_sim,
                   (unsigned long long)us_render,
                   (unsigned long long)pr.triangles,
                   (unsigned long long)pr.draw_calls,
                   (unsigned long long)pr.spans,
                   (unsigned long long)pr.pixels_shaded,
                   (unsigned long long)pr.pixels_ztested,
                   (unsigned long long)pr.pixels_zrejected,
                   (unsigned long long)pr.pixels_texels,
                   (unsigned long long)pr.pixels_written,
                   (unsigned long long)pr.mip_samples[0],
                   (unsigned long long)pr.mip_samples[1],
                   (unsigned long long)pr.mip_samples[2],
                   (unsigned long long)pr.mip_samples[3],
                   (unsigned long long)overdraw,
                   (unsigned long)fb_hash(),
                   (unsigned long)mw_render_defer_overflow());
        }

        printf("scene=%d tris=%lu portals=%lu fb=%dx%d\n",
               scene, (unsigned long)mw_stats.triangles,
               (unsigned long)mw_stats.portals, MW_SCREEN_W, MW_SCREEN_H);
        if (mw_app_scene() == 2) {
            u32 hits, misses;
            mw_planet_cache_stats(&hits, &misses);
            printf("planeta: laps=%u traveled=%d circ=%d home=%d\n",
                   (unsigned)mw_app_planet_laps(),
                   (int)fx_round(mw_app_planet_traveled()),
                   (int)fx_round(mw_app_planet_circumference()),
                   (int)fx_round(mw_app_planet_home_distance()));
            printf("cache: hits=%u misses=%u\n",
                   (unsigned)hits, (unsigned)misses);
        }
        if (mw_app_scene() == 6 && mw_app_archi()) {
            mw_archi *ar = mw_app_archi();
            printf("archi: cara=%d cruces=%u pool=%d cargas=%u evic=%u "
                   "scratch=%u necesarios=%u max=%u lod=%u/%u\n",
                   mw_archi_face(ar), (unsigned)mw_archi_crossings(ar),
                   mw_archi_slots_ready(ar), (unsigned)ar->loads,
                   (unsigned)ar->evictions, (unsigned)ar->scratch_builds,
                   (unsigned)ar->last_needed, (unsigned)ar->needed_max,
                   (unsigned)ar->last_lod0, (unsigned)ar->last_lod1);
        }

        if (!write_ppm(out)) {
            fprintf(stderr, "no pude escribir %s\n", out);
            return 1;
        }
        printf("escrito %s\n", out);
    }

    return 0;
}


