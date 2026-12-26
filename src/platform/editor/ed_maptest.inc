/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * ed_maptest.inc - Autotest y prueba de interfaz del editor de mapas.
 * Se incluye al final de ed_mapwin.c para poder usar sus funciones estaticas.
 */

#define CHECK(cond, ...)                                                     \
    do {                                                                     \
        if (!(cond)) {                                                       \
            printf("[mapas] FALLO linea %d: ", __LINE__);                    \
            printf(__VA_ARGS__);                                             \
            printf("\n");                                                    \
            fails++;                                                         \
        }                                                                    \
    } while (0)

static void import_example(mw_map *m, int which)
{
    const u32 seed = 20261213u ^ 0x53545245u;
    switch (which) {
    case 0: mw_map_import_portal_demo(m); break;
    case 1: mw_map_import_interior(m, 0); break;
    case 2: mw_map_import_interior(m, 1); break;
    case 3: mw_map_import_dungeon(m, seed, 0); break;
    default: mw_map_import_dungeon(m, seed, 1); break;
    }
}

static int colors_in_fb(void)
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

int edm_selftest(void)
{
    static mw_map a, b;
    static char t1[MW_MAP_TEXT_MAX], t2[MW_MAP_TEXT_MAX];
    char err[200], msg[700];
    int fails = 0, w;
    unsigned int rng = 12345u;
    size_t n1, n2;

    if (g_hooks.engine_init)
        g_hooks.engine_init();

    /* 1. Los 5 mapas de ejemplo: guardar, releer y volver a guardar. */
    for (w = 0; w < 5; ++w) {
        int problems, colors;
        fx sx, sy, sz;
        s32 syaw;

        import_example(&a, w);
        n1 = mw_map_write(&a, t1, sizeof(t1));
        CHECK(n1 > 0, "ejemplo %d no se pudo escribir", w);
        if (!mw_map_parse(&b, t1, n1, err, sizeof(err))) {
            CHECK(0, "ejemplo %d no se releyo: %s", w, err);
            continue;
        }
        n2 = mw_map_write(&b, t2, sizeof(t2));
        CHECK(n1 == n2 && memcmp(t1, t2, n1) == 0,
              "ejemplo %d no es estable tras releer", w);
        CHECK(a.pw.sector_count == b.pw.sector_count &&
              a.pw.portal_count == b.pw.portal_count &&
              a.ent_count == b.ent_count, "ejemplo %d pierde elementos", w);
        CHECK(memcmp(a.pw.sectors, b.pw.sectors,
                     sizeof(mw_sector) * (size_t)a.pw.sector_count) == 0,
              "ejemplo %d: sectores distintos tras releer", w);
        CHECK(memcmp(a.pw.portals, b.pw.portals,
                     sizeof(mw_portal) * (size_t)a.pw.portal_count) == 0,
              "ejemplo %d: portales distintos tras releer", w);
        problems = mw_map_validate(&a, msg, sizeof(msg));
        CHECK(problems == 0, "ejemplo %d invalido (%d): %s", w, problems, msg);
        mw_map_start(&a, &sx, &sy, &sz, &syaw);
        CHECK(render_map(&a, F2D(sx), F2D(sz), syaw, 0, 1) == 0,
              "ejemplo %d: la camara de inicio queda fuera de las salas", w);
        colors = colors_in_fb();
        CHECK(g_3d_tris > 20 && colors >= 6,
              "ejemplo %d: render pobre tris=%d colores=%d", w, g_3d_tris,
              colors);
        printf("[mapas] ejemplo %d: %2d salas %2d portales %2d objetos  "
               "tris=%d colores=%d\n", w, a.pw.sector_count,
               a.pw.portal_count, a.ent_count, g_3d_tris, colors);
    }

    /* 2. Precision: cualquier valor 16.16 sobrevive a escribir y leer. */
    mw_map_new_room(&a);
    for (w = 0; w < 200; ++w) {
        fx v;
        rng = rng * 1664525u + 1013904223u;
        v = (fx)((s32)(rng >> 8) % (200 * 65536)) - 100 * 65536;
        a.ents[0].x = v;
        rng = rng * 1664525u + 1013904223u;
        a.ents[0].z = (fx)((s32)(rng >> 8) % (200 * 65536)) - 100 * 65536;
        n1 = mw_map_write(&a, t1, sizeof(t1));
        if (!mw_map_parse(&b, t1, n1, err, sizeof(err)) ||
            b.ents[0].x != a.ents[0].x || b.ents[0].z != a.ents[0].z) {
            CHECK(0, "precision: %d != %d", (int)a.ents[0].x, (int)b.ents[0].x);
            break;
        }
    }

    /* 3. Tolerancia del lector: comentarios, CRLF, espacios y nombre. */
    {
        const char *txt =
            "# comentario\r\nMWMAP 1\r\nname  Mi mapa de prueba  \r\n"
            "ambient 9   # luz\r\n\r\n"
            "sector -4 0 -4 4 0.0 4  floor ceil wall_a wall_b rock 3\r\n"
            "ent chest 1.5 0 -1.25 512 0\r\n";
        /* "4 0.0 4" tiene altura 0 -> debe rechazarse; se corrige abajo */
        CHECK(!mw_map_parse(&a, txt, strlen(txt), err, sizeof(err)),
              "acepto un sector sin altura");
        CHECK(strstr(err, "linea 6") != NULL, "falta numero de linea: %s", err);
    }
    {
        const char *txt =
            "MWMAP 1\r\nname  Mi mapa de prueba  \r\nambient 9   # luz\r\n\r\n"
            "sector -4 0 -4 4 4.5 4  floor ceil wall_a wall_b rock 3\r\n"
            "ent chest 1.5 0 -1.25 512 0\r\n";
        CHECK(mw_map_parse(&a, txt, strlen(txt), err, sizeof(err)),
              "no leyo un mapa CRLF valido: %s", err);
        CHECK(!strcmp(a.name, "Mi mapa de prueba") && a.ambient == 9 &&
              a.pw.sector_count == 1 && a.ent_count == 1 &&
              a.pw.sectors[0].tex_wall[3] == 3 &&
              a.ents[0].x == (fx)(1.5 * 65536) &&
              a.ents[0].z == -(fx)(1.25 * 65536) && a.ents[0].yaw == 512,
              "valores mal leidos: '%s'", a.name);
    }

    /* 4. Errores: deben rechazarse con mensaje util y sin tocar memoria. */
    {
        static const struct { const char *txt; const char *want; } bad[] = {
            { "MWMAP 2\n", "cabecera" },
            { "hola\n", "cabecera" },
            { "", "vacio" },
            { "MWMAP 1\nsector 0 0 0 1 1\n", "linea 2" },
            { "MWMAP 1\nsector 0 0 0 1 1 1 floor ceil wall_a wall_b wall_a "
              "wall_a\nportal 0 1 5 0 0 1 0 1\n", "linea 3" },
            { "MWMAP 1\nent dragon 0 0 0\n", "desconocido" },
            { "MWMAP 1\nsector a b c d e f floor ceil wall_a wall_a wall_a "
              "wall_a\n", "invalido" },
            { "MWMAP 1\nsector 0 0 0 4 4 4 floor ceil wall_a wall_a wall_a "
              "lava_x\n", "textura" },
            { "MWMAP 1\nvolar 1\n", "instruccion" }
        };
        for (w = 0; w < (int)(sizeof(bad) / sizeof(bad[0])); ++w) {
            int ok = mw_map_parse(&a, bad[w].txt, strlen(bad[w].txt), err,
                                  sizeof(err));
            CHECK(!ok && strstr(err, bad[w].want) != NULL,
                  "caso invalido %d: ok=%d err='%s'", w, ok, err);
        }
    }

    /* 5. Edicion: salas contiguas, portal, mover y borrar. */
    mw_map_new_room(&a);                       /* sala 0: -6..6 */
    CHECK(mw_map_add_sector(&a, FX(6), FX(-6), FX(18), FX(6)) == 1,
          "no anade la sala 1");
    CHECK(mw_map_add_sector(&a, FX(18), FX(-2), FX(26), FX(6)) == 2,
          "no anade la sala 2");
    {
        int sa, wa, sb, wb;
        fx u0, u1;
        CHECK(mw_map_wall_between(&a, FX(6), FX(1), FX(0.5), &sa, &wa, &sb,
                                  &wb, &u0, &u1) && wa == MW_WALL_PX &&
              wb == MW_WALL_NX && u0 == FX(-6) && u1 == FX(6),
              "no detecta la pared comun");
        CHECK(!mw_map_wall_between(&a, FX(0), FX(0), FX(0.5), &sa, &wa, &sb,
                                   &wb, &u0, &u1),
              "detecta pared en medio de una sala");
        CHECK(mw_map_add_portal(&a, 0, MW_WALL_PX, 1, MW_WALL_NX, FX(-1.5),
                                FX(1.5), 0, FX(3)) == 0, "no crea portal 0");
        CHECK(mw_map_add_portal(&a, 0, MW_WALL_PX, 1, MW_WALL_NX, FX(-1),
                                FX(1), 0, FX(3)) < 0,
              "permite dos portales en la misma pared");
        CHECK(mw_map_add_portal(&a, 1, MW_WALL_PX, 2, MW_WALL_NX, FX(-1),
                                FX(1), 0, FX(3)) == 1, "no crea portal 1");
    }
    CHECK(mw_map_validate(&a, msg, sizeof(msg)) == 0, "mapa valido: %s", msg);
    /* mover la sala 2 lejos: su portal debe desaparecer solo */
    a.pw.sectors[2].minx += FX(5);
    a.pw.sectors[2].maxx += FX(5);
    CHECK(mw_map_fix_portals(&a) == 1 && a.pw.portal_count == 1 &&
          a.pw.sectors[1].portal[MW_WALL_PX] < 0,
          "no limpia el portal huerfano");
    /* encoger la pared comun reubica la apertura */
    a.pw.sectors[1].minz = FX(0);
    CHECK(mw_map_fix_portals(&a) == 0 && a.pw.portals[0].u0 >= FX(0),
          "no reajusta la apertura del portal");
    /* borrar sala 0 elimina su portal y reindexa */
    mw_map_remove_sector(&a, 0);
    CHECK(a.pw.sector_count == 2 && a.pw.portal_count == 0 &&
          a.pw.sectors[0].portal[0] < 0 && a.pw.sectors[0].portal[1] < 0,
          "borrado de sala incoherente");

    /* 6. Limites. */
    mw_map_init(&a);
    for (w = 0; w < MW_MAX_SECTORS + 4; ++w)
        mw_map_add_sector(&a, FX(w * 3), 0, FX(w * 3 + 2), FX(2));
    CHECK(a.pw.sector_count == MW_MAX_SECTORS, "no respeta MW_MAX_SECTORS");
    for (w = 0; w < MW_MAP_MAX_ENTS + 8; ++w)
        mw_map_add_ent(&a, MW_ENT_CHEST, 0, 0);
    CHECK(a.ent_count == MW_MAP_MAX_ENTS, "no respeta MW_MAP_MAX_ENTS");
    n1 = mw_map_write(&a, t1, sizeof(t1));
    CHECK(n1 > 0 && mw_map_parse(&b, t1, n1, err, sizeof(err)),
          "mapa lleno no sobrevive a guardar/leer: %s", err);

    /* 7. Archivos reales. */
    {
        const char *path = "maps\\__selftest__.mwmap";
        CreateDirectoryA("maps", NULL);
        import_example(&a, 3);
        CHECK(mw_map_save_file(&a, path), "no guarda archivo");
        CHECK(mw_map_load_file(&b, path, err, sizeof(err)) &&
              b.pw.sector_count == a.pw.sector_count, "no relee archivo: %s",
              err);
        DeleteFileA(path);
        CHECK(!mw_map_load_file(&b, "maps\\no_existe.mwmap", err,
                                sizeof(err)), "abre un archivo inexistente");
    }

    printf("mapas selftest: %s (%d fallos)\n", fails ? "FALLO" : "OK", fails);
    return fails ? 1 : 0;
}

/* ------------------------------------------------------------------------- */
/* Prueba de interfaz con raton simulado                                     */
/* ------------------------------------------------------------------------- */
static void pump(int ms)
{
    DWORD end = GetTickCount() + (DWORD)ms;
    MSG m;
    do {
        while (PeekMessageA(&m, NULL, 0, 0, PM_REMOVE)) {
            TranslateMessage(&m);
            DispatchMessageA(&m);
        }
        Sleep(5);
    } while (GetTickCount() < end);
}

static void sim_mouse(UINT msg, double wx, double wz, WPARAM wp)
{
    SendMessageA(g_canvas, msg, wp,
                 MAKELPARAM((short)w2sx(wx), (short)w2sy(wz)));
}

static void sim_drag(double x0, double z0, double x1, double z1)
{
    int i;
    sim_mouse(WM_LBUTTONDOWN, x0, z0, MK_LBUTTON);
    for (i = 1; i <= 5; ++i)
        sim_mouse(WM_MOUSEMOVE, x0 + (x1 - x0) * i / 5,
                  z0 + (z1 - z0) * i / 5, MK_LBUTTON);
    sim_mouse(WM_LBUTTONUP, x1, z1, 0);
}

static int save_window_bmp(HWND hwnd, const char *path)
{
    RECT rc;
    HDC dc, mem;
    HBITMAP bmp;
    BITMAPINFO bi;
    BITMAPFILEHEADER fh;
    unsigned char *px;
    int w, h, stride;
    FILE *f;

    GetClientRect(hwnd, &rc);
    w = rc.right;
    h = rc.bottom;
    dc = GetDC(hwnd);
    mem = CreateCompatibleDC(dc);
    bmp = CreateCompatibleBitmap(dc, w, h);
    SelectObject(mem, bmp);
    if (!PrintWindow(hwnd, mem, PW_CLIENTONLY))
        BitBlt(mem, 0, 0, w, h, dc, 0, 0, SRCCOPY);
    stride = ((w * 3 + 3) / 4) * 4;
    px = (unsigned char *)malloc((size_t)stride * (size_t)h);
    memset(&bi, 0, sizeof(bi));
    bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bi.bmiHeader.biWidth = w;
    bi.bmiHeader.biHeight = h;
    bi.bmiHeader.biPlanes = 1;
    bi.bmiHeader.biBitCount = 24;
    bi.bmiHeader.biCompression = BI_RGB;
    GetDIBits(mem, bmp, 0, (UINT)h, px, &bi, DIB_RGB_COLORS);
    f = fopen(path, "wb");
    if (f) {
        memset(&fh, 0, sizeof(fh));
        fh.bfType = 0x4D42;
        fh.bfOffBits = sizeof(fh) + sizeof(BITMAPINFOHEADER);
        fh.bfSize = fh.bfOffBits + (DWORD)stride * (DWORD)h;
        fwrite(&fh, sizeof(fh), 1, f);
        fwrite(&bi.bmiHeader, sizeof(BITMAPINFOHEADER), 1, f);
        fwrite(px, 1, (size_t)stride * (size_t)h, f);
        fclose(f);
    }
    free(px);
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(hwnd, dc);
    return f != NULL;
}

int edm_gui_test(const char *bmp_path)
{
    int fails = 0;
    char text1[MW_MAP_TEXT_MAX / 4], text2[MW_MAP_TEXT_MAX / 4];
    char path[MAX_PATH];
    size_t n1, n2;

    if (!create_window(1)) {
        printf("[gui] no se pudo crear la ventana\n");
        return 1;
    }
    mw_map_new_room(&M);
    g_path[0] = '\0';
    reset_document();
    g_scale = 20.0;
    g_vx = 10.0;
    g_vz = 0.0;
    pump(100);
    CHECK(g_cw > 200 && g_ch > 200, "canvas sin tamano: %dx%d", g_cw, g_ch);

    /* dibujar una sala a la derecha de la primera, pegada a ella */
    edm_cmd(CM_TOOL_ROOM);
    sim_drag(6, -6, 18, 6);
    CHECK(M.pw.sector_count == 2, "no se creo la sala: %d", M.pw.sector_count);
    CHECK(g_sel_kind == SEL_SECTOR && g_sel_idx == 1, "no selecciona la nueva");
    CHECK(M.pw.sectors[1].minx == FX(6) && M.pw.sectors[1].maxz == FX(6),
          "sala fuera de la rejilla");
    /* una sala demasiado pequena no se crea */
    sim_drag(30, 0, 30.5, 0.5);
    CHECK(M.pw.sector_count == 2, "creo una sala de 0.5 m");

    /* portal sobre la pared comun */
    edm_cmd(CM_TOOL_PORTAL);
    sim_mouse(WM_MOUSEMOVE, 6, 1, 0);
    CHECK(g_hover_portal, "no resalta la pared comun");
    sim_mouse(WM_LBUTTONDOWN, 6, 1, MK_LBUTTON);
    sim_mouse(WM_LBUTTONUP, 6, 1, 0);
    CHECK(M.pw.portal_count == 1 && g_sel_kind == SEL_PORTAL,
          "no creo el portal");
    CHECK(mw_map_validate(&M, NULL, 0) == 0, "mapa con portal no valida");

    /* objetos */
    SendMessageA(g_entcmb, CB_SETCURSEL, MW_ENT_ENEMY, 0);
    edm_cmd(CM_TOOL_OBJECT);
    sim_mouse(WM_LBUTTONDOWN, 12, 3, MK_LBUTTON);
    sim_mouse(WM_LBUTTONUP, 12, 3, 0);
    CHECK(M.ent_count == 2 && M.ents[1].type == MW_ENT_ENEMY &&
          M.ents[1].x == FX(12) && M.ents[1].z == FX(3), "objeto mal puesto");

    /* seleccionar y mover la sala 1 +2 m: el portal ya no tiene pared */
    edm_cmd(CM_TOOL_SELECT);
    sim_mouse(WM_LBUTTONDOWN, 15, -4, MK_LBUTTON);
    sim_mouse(WM_LBUTTONUP, 15, -4, 0);
    CHECK(g_sel_kind == SEL_SECTOR && g_sel_idx == 1, "no selecciona sala");
    sim_drag(15, -4, 17, -4);
    CHECK(M.pw.sectors[1].minx == FX(8), "no movio la sala: %d",
          (int)(M.pw.sectors[1].minx >> 16));
    CHECK(M.pw.portal_count == 0, "no quito el portal huerfano");
    CHECK(M.ents[1].x == FX(14), "el objeto no se movio con su sala");
    /* deshacer devuelve todo */
    do_undo();
    CHECK(M.pw.sectors[1].minx == FX(6) && M.pw.portal_count == 1 &&
          M.ents[1].x == FX(12), "deshacer no restaura");
    do_redo();
    CHECK(M.pw.sectors[1].minx == FX(8), "rehacer no repite");
    do_undo();

    /* redimensionar con el tirador del lado este (3) */
    sim_mouse(WM_LBUTTONDOWN, 15, -4, MK_LBUTTON);
    sim_mouse(WM_LBUTTONUP, 15, -4, 0);
    sim_drag(18, 0, 22, 0);
    CHECK(M.pw.sectors[1].maxx == FX(22), "no redimensiono: %d",
          (int)(M.pw.sectors[1].maxx >> 16));
    CHECK(M.pw.portal_count == 1, "el portal se perdio al agrandar");

    /* panel de propiedades: cambiar el techo de la sala 1 */
    panel_refresh();
    g_suppress++;
    SetWindowTextA(g_edit[5], "6.5");
    g_suppress--;
    panel_apply();
    CHECK(M.pw.sectors[1].maxy == FX(6.5), "el panel no aplico la altura");
    g_suppress++;
    SetWindowTextA(g_edit[0], "abc");
    g_suppress--;
    panel_apply();
    CHECK(M.pw.sectors[1].minx == FX(6), "acepto un numero invalido");
    panel_refresh();

    /* portal a mano desde el panel */
    select_item(SEL_PORTAL, 0);
    panel_refresh();
    g_suppress++;
    SetWindowTextA(g_edit[0], "-2");
    SetWindowTextA(g_edit[1], "99");
    g_suppress--;
    panel_apply();
    CHECK(M.pw.portals[0].u1 < FX(7), "dejo el portal fuera de la pared");

    /* camara y vista 3D */
    cam_to_start();
    view_render();
    CHECK(g_have_3d && g_3d_tris > 0, "la vista 3D no dibuja");
    SendMessageA(g_view, WM_LBUTTONDOWN, MK_LBUTTON, MAKELPARAM(100, 100));
    SendMessageA(g_view, WM_MOUSEMOVE, MK_LBUTTON, MAKELPARAM(150, 100));
    SendMessageA(g_view, WM_LBUTTONUP, 0, MAKELPARAM(150, 100));
    CHECK(g_camyaw != 0, "arrastrar en 3D no gira la camara");

    /* borrar y duplicar */
    select_item(SEL_ENT, 1);
    duplicate_selection();
    CHECK(M.ent_count == 3, "no duplica el objeto");
    delete_selection();
    CHECK(M.ent_count == 2, "no borra el objeto");

    /* guardar, reabrir y comparar */
    snprintf(path, sizeof(path), "maps\\__guitest__.mwmap");
    CreateDirectoryA("maps", NULL);
    CHECK(save_path(path) && !g_dirty, "guardar no limpia 'modificado'");
    n1 = mw_map_write(&M, text1, sizeof(text1));
    mw_map_init(&M);
    CHECK(load_path(path), "no reabre el mapa guardado");
    n2 = mw_map_write(&M, text2, sizeof(text2));
    CHECK(n1 == n2 && memcmp(text1, text2, n1) == 0,
          "el mapa reabierto es distinto");
    DeleteFileA(path);

    /* los ejemplos se cargan en el editor sin pasar por archivo */
    g_dirty = 0;
    {
        int w;
        for (w = 0; w < 5; ++w) {
            do_import(w);
            CHECK(M.pw.sector_count > 0 && !g_path[0],
                  "importar ejemplo %d falla", w);
            view_render();
            CHECK(g_3d_msg == 0 && g_3d_tris > 0,
                  "ejemplo %d no se ve en 3D (msg=%d)", w, g_3d_msg);
        }
    }
    /* termina con la mazmorra encuadrada para la captura */
    do_import(3);
    fit_view();
    select_item(SEL_SECTOR, 0);
    refresh_all();
    view_render();
    pump(150);
    if (bmp_path && bmp_path[0] && !save_window_bmp(g_win, bmp_path))
        printf("[gui] no pude escribir %s\n", bmp_path);

    g_dirty = 0;
    DestroyWindow(g_win);
    pump(50);
    printf("gui test: %s (%d fallos)\n", fails ? "FALLO" : "OK", fails);
    return fails ? 1 : 0;
}
