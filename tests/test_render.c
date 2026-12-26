/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * test_render.c - Pruebas aisladas del rasterizador y la paleta.
 *
 *   test_render palette out.ppm  -> mosaico 16x16 con los 256 colores
 *   test_render quad out.ppm     -> un quad texturizado frontal
 *   test_render room out.ppm     -> una habitacion desde dentro
 */
#include "mw_render.h"
#include "mw_palette.h"
#include "mw_texture.h"
#include "mw_fixed.h"

#include <stdio.h>
#include <string.h>

static void write_ppm(const char *path)
{
    FILE *f = fopen(path, "wb");
    int i;
    if (!f) return;
    fprintf(f, "P6\n%d %d\n255\n", MW_SCREEN_W, MW_SCREEN_H);
    for (i = 0; i < MW_FB_PIXELS; ++i) {
        u32 c = mw_pal_rgb[mw_fb[i]];
        u8 rgb[3];
        rgb[0] = (u8)(c >> 16);
        rgb[1] = (u8)(c >> 8);
        rgb[2] = (u8)c;
        fwrite(rgb, 1, 3, f);
    }
    fclose(f);
}

static void setup(void)
{
    fx_trig_init();
    mw_palette_init();
    mw_textures_init();
    mw_render_init();
}

static void draw_quad(mw_camera *cam)
{
    mw_vertex v[4];
    int i;
    fx z = 0;
    fx y0 = FX(-1), y1 = FX(1), x0 = FX(-1.5), x1 = FX(1.5);

    v[0].x = x0; v[0].y = y0; v[0].z = z; v[0].u = 0;  v[0].v = 0;
    v[1].x = x1; v[1].y = y0; v[1].z = z; v[1].u = 64 << 16; v[1].v = 0;
    v[2].x = x1; v[2].y = y1; v[2].z = z; v[2].u = 64 << 16; v[2].v = 64 << 16;
    v[3].x = x0; v[3].y = y1; v[3].z = z; v[3].u = 0;  v[3].v = 64 << 16;
    for (i = 0; i < 4; ++i) { v[i].shade = 15; v[i].fog = 0; }

    mw_render_begin(cam);
    mw_render_tri(&v[0], &v[1], &v[2], MW_TEX_WALL_A);
    mw_render_tri(&v[0], &v[2], &v[3], MW_TEX_WALL_A);
}

int main(int argc, char **argv)
{
    if (argc < 3) {
        printf("uso: test_render palette|quad|room archivo.ppm\n");
        return 1;
    }

    setup();

    if (!strcmp(argv[1], "palette")) {
        int i, x, y;
        for (i = 0; i < 256; ++i) {
            int bx = (i & 15) * 20;
            int by = (i >> 4) * 12;
            for (y = by; y < by + 12; ++y)
                for (x = bx; x < bx + 20; ++x)
                    mw_fb_pixel(x, y, (u8)i);
        }
        write_ppm(argv[2]);
        return 0;
    }

    if (!strcmp(argv[1], "quad")) {
        mw_camera cam;
        memset(&cam, 0, sizeof(cam));
        cam.x = 0; cam.y = 0; cam.z = FX(-4);
        cam.yaw = 0; cam.pitch = 0; cam.focal = FX(128);
        draw_quad(&cam);
        printf("tris=%lu\n", (unsigned long)mw_stats.triangles);
        write_ppm(argv[2]);
        return 0;
    }

    if (!strcmp(argv[1], "floor")) {
        mw_camera cam;
        memset(&cam, 0, sizeof(cam));
        mw_vertex v[4];
        int i;
        cam.x = 0; cam.y = 0; cam.z = 0;
        cam.yaw = 0; cam.pitch = 0; cam.focal = FX(128);
        mw_render_begin(&cam);

        v[0].x = FX(-5); v[0].y = FX(-1); v[0].z = 0;   v[0].u = 0; v[0].v = 0;
        v[1].x = FX(5);  v[1].y = FX(-1); v[1].z = 0;   v[1].u = 0; v[1].v = 0;
        v[2].x = FX(5);  v[2].y = FX(-1); v[2].z = FX(6); v[2].u = 0; v[2].v = 0;
        v[3].x = FX(-5); v[3].y = FX(-1); v[3].z = FX(6); v[3].u = 0; v[3].v = 0;
        for (i = 0; i < 4; ++i) { v[i].shade = 15; v[i].fog = 0; }
        mw_render_tri(&v[0], &v[1], &v[2], MW_TEX_FLOOR);
        mw_render_tri(&v[0], &v[2], &v[3], MW_TEX_FLOOR);

        printf("tris=%lu\n", (unsigned long)mw_stats.triangles);
        write_ppm(argv[2]);
        return 0;
    }

    if (!strcmp(argv[1], "room")) {
        mw_camera cam;
        memset(&cam, 0, sizeof(cam));
        memset(&cam, 0, sizeof(cam));
        mw_vertex v[4];
        int i;
        cam.x = 0; cam.y = 0; cam.z = 0;
        cam.yaw = 0; cam.pitch = 0; cam.focal = FX(128);
        mw_render_begin(&cam);

        /* Pared frontal z=6, -4..4 x -2..2 */
        v[0].x = FX(-4); v[0].y = FX(-2); v[0].z = FX(6); v[0].u = 0; v[0].v = 0;
        v[1].x = FX(4); v[1].y = FX(-2); v[1].z = FX(6); v[1].u = 128 << 16; v[1].v = 0;
        v[2].x = FX(4); v[2].y = FX(2); v[2].z = FX(6); v[2].u = 128 << 16; v[2].v = 128 << 16;
        v[3].x = FX(-4); v[3].y = FX(2); v[3].z = FX(6); v[3].u = 0; v[3].v = 128 << 16;
        for (i = 0; i < 4; ++i) { v[i].shade = 15; v[i].fog = 0; }
        mw_render_tri(&v[0], &v[1], &v[2], MW_TEX_WALL_B);
        mw_render_tri(&v[0], &v[2], &v[3], MW_TEX_WALL_B);

        /* Suelo y=0 desde z=0 hasta z=6 */
        v[0].x = FX(-5); v[0].y = FX(-1); v[0].z = 0;  v[0].u = 0; v[0].v = 0;
        v[1].x = FX(5);  v[1].y = FX(-1); v[1].z = 0;  v[1].u = 64 << 16; v[1].v = 0;
        v[2].x = FX(5);  v[2].y = FX(-1); v[2].z = FX(6); v[2].u = 64 << 16; v[2].v = 64 << 16;
        v[3].x = FX(-5); v[3].y = FX(-1); v[3].z = FX(6); v[3].u = 0; v[3].v = 64 << 16;
        for (i = 0; i < 4; ++i) { v[i].shade = 15; v[i].fog = 0; }
        mw_render_tri(&v[0], &v[1], &v[2], MW_TEX_FLOOR);
        mw_render_tri(&v[0], &v[2], &v[3], MW_TEX_FLOOR);

        printf("tris=%lu\n", (unsigned long)mw_stats.triangles);
        write_ppm(argv[2]);
        return 0;
    }

    return 1;
}
