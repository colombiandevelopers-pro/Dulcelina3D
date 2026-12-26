/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * ed_mapwin.c - Editor visual de mapas de MOTOR3D.
 *
 * Mapa = sectores (salas) + portales (puertas) + objetos. La ventana tiene:
 *   - vista de planta 2D (arrastrar para dibujar salas, mover, redimensionar,
 *     colocar portales y objetos; rueda = zoom; boton derecho = desplazar);
 *   - vista previa 3D con el rasterizador del motor y camara libre;
 *   - panel de propiedades que cambia segun lo seleccionado;
 *   - deshacer/rehacer, abrir/guardar .mwmap, importar los mapas de ejemplo.
 */
#include <windows.h>
#include <commdlg.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ed_mapwin.h"
#include "mw_render.h"
#include "mw_palette.h"
#include "mw_texture.h"
#include "mw_fixed.h"

/* ------------------------------------------------------------------------- */
/* Constantes e identificadores                                              */
/* ------------------------------------------------------------------------- */
#define EDM_UNDO      100
#define TB_H          38
#define ST_H          22
#define PANEL_W       330
#define VIEW_W        MW_SCREEN_W
#define VIEW_H        MW_SCREEN_H
#define MIN_ROOM      2.0       /* metros */
#define TIMER_RENDER  1
#define TIMER_APPLY   2
#define PI_D          3.14159265358979323846

enum { TOOL_SELECT = 0, TOOL_ROOM, TOOL_PORTAL, TOOL_OBJECT };
enum { SEL_NONE = 0, SEL_SECTOR, SEL_PORTAL, SEL_ENT };
enum {
    DRAG_NONE = 0, DRAG_PAN, DRAG_ROOM, DRAG_MOVE_SECTOR, DRAG_RESIZE,
    DRAG_MOVE_ENT, DRAG_SLIDE_PORTAL, DRAG_CAM, DRAG_LOOK
};

enum {
    CM_NEW = 1001, CM_OPEN, CM_SAVE, CM_SAVEAS,
    CM_IMP_DEMO, CM_IMP_HOUSE, CM_IMP_INN, CM_IMP_DUN1, CM_IMP_DUN2,
    CM_EXPORT, CM_RUN, CM_PROJECTS, CM_EXIT,
    CM_UNDO, CM_REDO, CM_DUP, CM_DEL,
    CM_ZOOMIN, CM_ZOOMOUT, CM_FIT, CM_SNAP, CM_MARKERS,
    CM_TOOL_SELECT, CM_TOOL_ROOM, CM_TOOL_PORTAL, CM_TOOL_OBJECT,
    CM_CAM_START, CM_VALIDATE, CM_HELP, CM_ABOUT,
    ID_GRIDSZ, ID_ENTTYPE,
    ID_P_NAME, ID_P_E0, ID_P_E1, ID_P_E2, ID_P_E3, ID_P_E4, ID_P_E5,
    ID_P_C0, ID_P_C1, ID_P_C2, ID_P_C3, ID_P_C4, ID_P_C5,
    ID_P_TITLE, ID_P_INFO, ID_P_PROBLEMS, ID_P_MARKERS,
    ID_P_DUP, ID_P_DEL, ID_P_PTITLE, ID_P_NAMELBL
};

/* ------------------------------------------------------------------------- */
/* Estado                                                                    */
/* ------------------------------------------------------------------------- */
static edm_hooks g_hooks;
static int g_windows;
void edm_cmd(int id);

static HWND g_win, g_canvas, g_view, g_panel, g_status;
static HWND g_tool[4], g_snapchk, g_gridcmb, g_entcmb;
static HWND g_elbl[6], g_edit[6], g_clbl[6], g_combo[6];
static HWND g_name, g_title, g_info, g_problems, g_markchk, g_btn_dup, g_btn_del;
static HWND g_namelbl;
static HFONT g_font, g_font_bold;
static HMENU g_menu;

static mw_map M;                       /* mapa actual */
static char g_path[MAX_PATH];          /* archivo actual ("" = sin titulo) */
static int g_dirty;

static mw_map g_undo[EDM_UNDO], g_redo[EDM_UNDO];
static int g_nundo, g_nredo;

static int g_tool_cur = TOOL_SELECT;
static int g_sel_kind = SEL_NONE, g_sel_idx = -1;
static int g_snap = 1;
static double g_grid = 1.0;
static int g_markers = 1;
static int g_suppress;
static int g_combo_kind[6];

/* Vista de planta */
static double g_vx, g_vz, g_scale = 16.0;
static int g_cw = 640, g_ch = 480;

/* Camara 3D de la vista previa */
static double g_camx, g_camz;
static int g_camyaw, g_campitch;
static int g_view_dirty = 1;

/* Interaccion */
static int g_drag = DRAG_NONE;
static int g_drag_handle = -1;
static int g_drag_mx, g_drag_my;           /* pixel de inicio */
static double g_drag_wx, g_drag_wz;        /* mundo de inicio */
static double g_drag_vx, g_drag_vz;        /* vista al iniciar el pan */
static int g_drag_moved;
static int g_drag_cam_yaw, g_drag_cam_pitch;
static mw_map g_drag_orig;
static u8 g_drag_ent_in[MW_MAP_MAX_ENTS];
static double g_room_x0, g_room_z0, g_room_x1, g_room_z1;
static double g_mouse_wx, g_mouse_wz;
static int g_mouse_in;
static int g_hover_portal;                 /* resaltado herramienta Portal */
static int g_hp_a, g_hp_wall;
static double g_hp_u0, g_hp_u1;
static int g_rbtn_x, g_rbtn_y, g_rbtn_moved;
static char g_msg[200] = "Listo.";
static char g_last_status[400];
static DWORD g_last_prop_tick;
static int g_last_prop_kind, g_last_prop_idx;

/* Buffers de la vista 3D */
static u32 g_dib[MW_FB_PIXELS];
static int g_have_3d;
static int g_3d_tris;
static int g_3d_msg;                       /* 0 ok, 1 sin salas, 2 fuera */

#define F2D(v) ((double)(v) / 65536.0)

static fx d2f(double v)
{
    return (fx)(v * 65536.0 + (v < 0 ? -0.5 : 0.5));
}

/* ------------------------------------------------------------------------- */
/* Utilidades                                                                */
/* ------------------------------------------------------------------------- */
static double snapv(double v)
{
    if (!g_snap)
        return v;
    return floor(v / g_grid + 0.5) * g_grid;
}

/* Los objetos se ajustan a media rejilla. */
static double snapo(double v)
{
    double g = g_grid / 2.0;
    if (!g_snap)
        return v;
    return floor(v / g + 0.5) * g;
}

static void fmt_d(char *out, size_t cap, double v)
{
    char *p;
    snprintf(out, cap, "%.3f", v);
    p = out + strlen(out);
    while (p > out + 1 && p[-1] == '0')
        *--p = '\0';
    if (p > out && p[-1] == '.')
        *--p = '\0';
    if (!strcmp(out, "-0"))
        strcpy(out, "0");
}

static int parse_d(const char *s, double *out)
{
    char tmp[64];
    char *end;
    size_t i, n = 0;

    for (i = 0; s[i] && n + 1 < sizeof(tmp); ++i)
        tmp[n++] = s[i] == ',' ? '.' : s[i];
    tmp[n] = '\0';
    {
        char *t = tmp;
        while (*t == ' ')
            ++t;
        if (!*t)
            return 0;
        *out = strtod(t, &end);
        while (*end == ' ')
            ++end;
        return *end == '\0';
    }
}

static void set_msg(const char *fmt, ...)
{
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(g_msg, sizeof(g_msg), fmt, ap);
    va_end(ap);
}

static void mark_view(void) { g_view_dirty = 1; }

static const char *file_title(void)
{
    const char *s;
    if (!g_path[0])
        return "sin titulo";
    s = strrchr(g_path, '\\');
    return s ? s + 1 : g_path;
}

static void update_title(void)
{
    char t[MAX_PATH + 120];
    snprintf(t, sizeof(t), "MOTOR3D - Editor de mapas - %s%s",
             file_title(), g_dirty ? " *" : "");
    SetWindowTextA(g_win, t);
}

static void set_dirty(int d)
{
    if (g_dirty != d) {
        g_dirty = d;
        update_title();
    }
}

/* ------------------------------------------------------------------------- */
/* Deshacer / rehacer                                                        */
/* ------------------------------------------------------------------------- */
static void push_undo_snapshot(const mw_map *snap)
{
    if (g_nundo == EDM_UNDO) {
        memmove(&g_undo[0], &g_undo[1], sizeof(mw_map) * (EDM_UNDO - 1));
        g_nundo--;
    }
    g_undo[g_nundo++] = *snap;
    g_nredo = 0;
    set_dirty(1);
}

static void push_undo(void)
{
    push_undo_snapshot(&M);
}

static void clamp_selection(void)
{
    if (g_sel_kind == SEL_SECTOR && g_sel_idx >= M.pw.sector_count)
        g_sel_kind = SEL_NONE;
    if (g_sel_kind == SEL_PORTAL && g_sel_idx >= M.pw.portal_count)
        g_sel_kind = SEL_NONE;
    if (g_sel_kind == SEL_ENT && g_sel_idx >= M.ent_count)
        g_sel_kind = SEL_NONE;
    if (g_sel_kind == SEL_NONE)
        g_sel_idx = -1;
}

static void refresh_all(void);

static void do_undo(void)
{
    if (g_nundo == 0) {
        set_msg("Nada que deshacer.");
        return;
    }
    if (g_nredo < EDM_UNDO)
        g_redo[g_nredo++] = M;
    M = g_undo[--g_nundo];
    set_dirty(1);
    clamp_selection();
    set_msg("Deshacer.");
    refresh_all();
}

static void do_redo(void)
{
    if (g_nredo == 0) {
        set_msg("Nada que rehacer.");
        return;
    }
    if (g_nundo < EDM_UNDO)
        g_undo[g_nundo++] = M;
    M = g_redo[--g_nredo];
    set_dirty(1);
    clamp_selection();
    set_msg("Rehacer.");
    refresh_all();
}

/* ------------------------------------------------------------------------- */
/* Transformaciones de vista                                                 */
/* ------------------------------------------------------------------------- */
static int w2sx(double x) { return (int)floor(g_cw / 2.0 + (x - g_vx) * g_scale + 0.5); }
static int w2sy(double z) { return (int)floor(g_ch / 2.0 - (z - g_vz) * g_scale + 0.5); }
static double s2wx(int sx) { return g_vx + (sx - g_cw / 2.0) / g_scale; }
static double s2wz(int sy) { return g_vz - (sy - g_ch / 2.0) / g_scale; }

static void fit_view(void)
{
    double x0 = 1e9, x1 = -1e9, z0 = 1e9, z1 = -1e9;
    int i;
    double sx, sz;

    for (i = 0; i < M.pw.sector_count; ++i) {
        const mw_sector *s = &M.pw.sectors[i];
        if (F2D(s->minx) < x0) x0 = F2D(s->minx);
        if (F2D(s->maxx) > x1) x1 = F2D(s->maxx);
        if (F2D(s->minz) < z0) z0 = F2D(s->minz);
        if (F2D(s->maxz) > z1) z1 = F2D(s->maxz);
    }
    if (M.pw.sector_count == 0) {
        x0 = -12; x1 = 12; z0 = -8; z1 = 8;
    }
    g_vx = (x0 + x1) / 2;
    g_vz = (z0 + z1) / 2;
    sx = (g_cw - 40) / (x1 - x0 + 2.0);
    sz = (g_ch - 40) / (z1 - z0 + 2.0);
    g_scale = sx < sz ? sx : sz;
    if (g_scale > 48) g_scale = 48;
    if (g_scale < 3) g_scale = 3;
}

static void zoom_at(int sx, int sy, double factor)
{
    double wx = s2wx(sx), wz = s2wz(sy);
    g_scale *= factor;
    if (g_scale < 2.5) g_scale = 2.5;
    if (g_scale > 90) g_scale = 90;
    /* mantiene fijo el punto bajo el cursor */
    g_vx = wx - (sx - g_cw / 2.0) / g_scale;
    g_vz = wz + (sy - g_ch / 2.0) / g_scale;
}

static void cam_to_start(void)
{
    fx x, y, z;
    s32 yaw;
    mw_map_start(&M, &x, &y, &z, &yaw);
    g_camx = F2D(x);
    g_camz = F2D(z);
    g_camyaw = yaw;
    g_campitch = 0;
}

/* ------------------------------------------------------------------------- */
/* Render 3D                                                                 */
/* ------------------------------------------------------------------------- */
static void capture_dib(void)
{
    int i;
    for (i = 0; i < MW_FB_PIXELS; ++i)
        g_dib[i] = mw_pal_rgb[mw_fb[i]] | 0xFF000000u;
}

/*
 * Dibuja el mapa 'src' desde la camara indicada en g_dib. Devuelve 0 si se
 * dibujo, 1 si el mapa no tiene salas y 2 si la camara esta fuera.
 */
static int render_map(const mw_map *src, double cx, double cz, int yaw,
                      int pitch, int markers)
{
    static mw_map tmp;
    mw_camera cam;
    int sid;
    fx floor_y = 0;

    if (g_hooks.engine_init)
        g_hooks.engine_init();
    if (src->pw.sector_count == 0)
        return 1;
    tmp = *src;
    mw_map_fix_portals(&tmp);    /* nunca renderiza portales invalidos */
    sid = mw_map_sector_at(&tmp, d2f(cx), d2f(cz));
    if (sid >= 0)
        floor_y = tmp.pw.sectors[sid].miny;
    memset(&cam, 0, sizeof(cam));
    cam.focal = FX(MW_FOCAL);
    cam.x = d2f(cx);
    cam.z = d2f(cz);
    cam.y = floor_y + FX(1.7);
    cam.yaw = yaw & (MW_TURN - 1);
    cam.pitch = pitch;
    mw_render_set_light(tmp.ambient);
    mw_render_begin(&cam);
    mw_map_render(&tmp, &cam, markers);
    capture_dib();
    g_3d_tris = (int)mw_stats.triangles;
    return sid < 0 ? 2 : 0;
}

static void view_render(void)
{
    g_3d_msg = render_map(&M, g_camx, g_camz, g_camyaw, g_campitch,
                          g_markers);
    g_have_3d = g_3d_msg != 1;
    if (g_view)
        InvalidateRect(g_view, NULL, FALSE);
    g_view_dirty = 0;
}

static int write_ppm_from_dib(const char *path)
{
    FILE *f = fopen(path, "wb");
    int i;
    if (!f)
        return 0;
    fprintf(f, "P6\n%d %d\n255\n", MW_SCREEN_W, MW_SCREEN_H);
    for (i = 0; i < MW_FB_PIXELS; ++i) {
        u32 c = g_dib[i];
        unsigned char px[3];
        px[0] = (unsigned char)((c >> 16) & 0xFF);
        px[1] = (unsigned char)((c >> 8) & 0xFF);
        px[2] = (unsigned char)(c & 0xFF);
        fwrite(px, 1, 3, f);
    }
    fclose(f);
    return 1;
}

/* ------------------------------------------------------------------------- */
/* Seleccion y geometria                                                     */
/* ------------------------------------------------------------------------- */
static void portal_segment(const mw_map *m, int pi, double *x0, double *z0,
                           double *x1, double *z1)
{
    const mw_portal *p = &m->pw.portals[pi];
    const mw_sector *s = &m->pw.sectors[p->a];
    double u0 = F2D(p->u0), u1 = F2D(p->u1);

    switch (p->wall_a) {
    case MW_WALL_NX: *x0 = *x1 = F2D(s->minx); *z0 = u0; *z1 = u1; break;
    case MW_WALL_PX: *x0 = *x1 = F2D(s->maxx); *z0 = u0; *z1 = u1; break;
    case MW_WALL_NZ: *z0 = *z1 = F2D(s->minz); *x0 = u0; *x1 = u1; break;
    default:         *z0 = *z1 = F2D(s->maxz); *x0 = u0; *x1 = u1; break;
    }
}

/* Tramo comun (u y altura) de la pared de un portal. */
static void portal_span(const mw_map *m, int pi, double *ul, double *uh,
                        double *vl, double *vh)
{
    const mw_portal *p = &m->pw.portals[pi];
    const mw_sector *a = &m->pw.sectors[p->a];
    const mw_sector *b = &m->pw.sectors[p->b];
    double alo, ahi, blo, bhi;

    if (p->wall_a < 2) {
        alo = F2D(a->minz); ahi = F2D(a->maxz);
        blo = F2D(b->minz); bhi = F2D(b->maxz);
    } else {
        alo = F2D(a->minx); ahi = F2D(a->maxx);
        blo = F2D(b->minx); bhi = F2D(b->maxx);
    }
    *ul = alo > blo ? alo : blo;
    *uh = ahi < bhi ? ahi : bhi;
    *vl = F2D(a->miny > b->miny ? a->miny : b->miny);
    *vh = F2D(a->maxy < b->maxy ? a->maxy : b->maxy);
}

static double dist_seg(double px, double py, double ax, double ay, double bx,
                       double by)
{
    double dx = bx - ax, dy = by - ay;
    double len2 = dx * dx + dy * dy;
    double t = len2 > 0 ? ((px - ax) * dx + (py - ay) * dy) / len2 : 0;
    double qx, qy;
    if (t < 0) t = 0;
    if (t > 1) t = 1;
    qx = ax + t * dx;
    qy = ay + t * dy;
    return sqrt((px - qx) * (px - qx) + (py - qy) * (py - qy));
}

static void sector_screen_rect(const mw_sector *s, int *l, int *t, int *r,
                               int *b)
{
    *l = w2sx(F2D(s->minx));
    *r = w2sx(F2D(s->maxx));
    *t = w2sy(F2D(s->maxz));
    *b = w2sy(F2D(s->minz));
}

/* Posicion del tirador 0..7 (esquinas y lados) de un rectangulo. */
static void handle_pos(int l, int t, int r, int b, int h, int *x, int *y)
{
    int cx = (l + r) / 2, cy = (t + b) / 2;
    switch (h) {
    case 0: *x = l;  *y = t;  break;
    case 1: *x = cx; *y = t;  break;
    case 2: *x = r;  *y = t;  break;
    case 3: *x = r;  *y = cy; break;
    case 4: *x = r;  *y = b;  break;
    case 5: *x = cx; *y = b;  break;
    case 6: *x = l;  *y = b;  break;
    default: *x = l; *y = cy; break;
    }
}

/*
 * Que hay bajo el pixel (mx,my). Devuelve SEL_* y rellena idx; handle recibe
 * el tirador (0..7) si es de la sala seleccionada, o -1.
 */
static int hit_test(int mx, int my, int *idx, int *handle)
{
    double wx = s2wx(mx), wz = s2wz(my);
    int i, best = -1;

    *idx = -1;
    *handle = -1;
    for (i = M.ent_count - 1; i >= 0; --i) {
        int ex = w2sx(F2D(M.ents[i].x)), ey = w2sy(F2D(M.ents[i].z));
        if ((mx - ex) * (mx - ex) + (my - ey) * (my - ey) <= 11 * 11) {
            *idx = i;
            return SEL_ENT;
        }
    }
    if (g_sel_kind == SEL_SECTOR && g_sel_idx >= 0 &&
        g_sel_idx < M.pw.sector_count) {
        int l, t, r, b, h;
        sector_screen_rect(&M.pw.sectors[g_sel_idx], &l, &t, &r, &b);
        for (h = 0; h < 8; ++h) {
            int hx, hy;
            handle_pos(l, t, r, b, h, &hx, &hy);
            if (abs(mx - hx) <= 6 && abs(my - hy) <= 6) {
                *idx = g_sel_idx;
                *handle = h;
                return SEL_SECTOR;
            }
        }
    }
    for (i = 0; i < M.pw.portal_count; ++i) {
        double x0, z0, x1, z1;
        portal_segment(&M, i, &x0, &z0, &x1, &z1);
        if (dist_seg(mx, my, w2sx(x0), w2sy(z0), w2sx(x1), w2sy(z1)) <= 7.0) {
            *idx = i;
            return SEL_PORTAL;
        }
    }
    {
        double best_area = 1e30;
        for (i = 0; i < M.pw.sector_count; ++i) {
            const mw_sector *s = &M.pw.sectors[i];
            double area;
            if (wx < F2D(s->minx) || wx > F2D(s->maxx) ||
                wz < F2D(s->minz) || wz > F2D(s->maxz))
                continue;
            area = (F2D(s->maxx) - F2D(s->minx)) * (F2D(s->maxz) - F2D(s->minz));
            if (area < best_area) {
                best_area = area;
                best = i;
            }
        }
    }
    if (best >= 0) {
        *idx = best;
        return SEL_SECTOR;
    }
    return SEL_NONE;
}

/* ------------------------------------------------------------------------- */
/* Operaciones sobre el mapa                                                 */
/* ------------------------------------------------------------------------- */
static void select_item(int kind, int idx);

static void delete_selection(void)
{
    if (g_sel_kind == SEL_NONE) {
        set_msg("No hay nada seleccionado.");
        return;
    }
    push_undo();
    if (g_sel_kind == SEL_SECTOR) {
        const mw_sector s = M.pw.sectors[g_sel_idx];
        int i;
        mw_map_remove_sector(&M, g_sel_idx);
        /* Quita los objetos que quedaron sin sala. */
        for (i = M.ent_count - 1; i >= 0; --i) {
            fx x = M.ents[i].x, z = M.ents[i].z;
            if (x >= s.minx && x <= s.maxx && z >= s.minz && z <= s.maxz &&
                mw_map_sector_at(&M, x, z) < 0)
                mw_map_remove_ent(&M, i);
        }
        set_msg("Sala eliminada con sus portales.");
    } else if (g_sel_kind == SEL_PORTAL) {
        mw_map_remove_portal(&M, g_sel_idx);
        set_msg("Portal eliminado.");
    } else {
        mw_map_remove_ent(&M, g_sel_idx);
        set_msg("Objeto eliminado.");
    }
    g_sel_kind = SEL_NONE;
    g_sel_idx = -1;
    refresh_all();
}

static void duplicate_selection(void)
{
    if (g_sel_kind == SEL_SECTOR) {
        const mw_sector s = M.pw.sectors[g_sel_idx];
        int n;
        push_undo();
        n = mw_map_add_sector(&M, s.minx + FX(2), s.minz - FX(2),
                              s.maxx + FX(2), s.maxz - FX(2));
        if (n < 0) {
            g_nundo--;
            set_msg("No se puede duplicar: limite de salas alcanzado.");
            return;
        }
        {
            mw_sector *d = &M.pw.sectors[n];
            d->miny = s.miny;
            d->maxy = s.maxy;
            d->tex_floor = s.tex_floor;
            d->tex_ceil = s.tex_ceil;
            memcpy(d->tex_wall, s.tex_wall, sizeof(d->tex_wall));
        }
        select_item(SEL_SECTOR, n);
        set_msg("Sala duplicada (desplazada 2 m). Arrastrala a su sitio.");
    } else if (g_sel_kind == SEL_ENT) {
        mw_map_ent e = M.ents[g_sel_idx];
        int n;
        if (e.type == MW_ENT_START) {
            set_msg("Solo puede haber un punto de inicio.");
            return;
        }
        push_undo();
        n = mw_map_add_ent(&M, e.type, e.x + FX(1), e.z - FX(1));
        if (n < 0) {
            g_nundo--;
            set_msg("Limite de objetos alcanzado.");
            return;
        }
        M.ents[n] = e;
        M.ents[n].x += FX(1);
        M.ents[n].z -= FX(1);
        select_item(SEL_ENT, n);
        set_msg("Objeto duplicado.");
    } else {
        set_msg("Selecciona una sala u objeto para duplicar.");
        return;
    }
    refresh_all();
}

static void create_room(double x0, double z0, double x1, double z1)
{
    int n;
    const mw_sector *like = NULL;
    mw_sector tpl;

    if (g_sel_kind == SEL_SECTOR && g_sel_idx < M.pw.sector_count) {
        tpl = M.pw.sectors[g_sel_idx];
        like = &tpl;
    }
    push_undo();
    n = mw_map_add_sector(&M, d2f(x0), d2f(z0), d2f(x1), d2f(z1));
    if (n < 0) {
        g_nundo--;
        set_msg("No se pudo crear la sala (limite de %d salas).",
                MW_MAX_SECTORS);
        return;
    }
    if (like) {
        mw_sector *s = &M.pw.sectors[n];
        s->miny = like->miny;
        s->maxy = like->maxy;
        s->tex_floor = like->tex_floor;
        s->tex_ceil = like->tex_ceil;
        memcpy(s->tex_wall, like->tex_wall, sizeof(s->tex_wall));
    }
    select_item(SEL_SECTOR, n);
    set_msg("Sala #%d creada. Usa la herramienta Portal (P) para abrir "
            "puertas entre salas pegadas.", n);
    refresh_all();
}

static void place_portal_at(double wx, double wz)
{
    int a, wa, b, wb, pi;
    fx umin, umax;
    double ul, uh, vl, vh, along, width, c, tol;
    const mw_sector *sa;
    const mw_sector *sb;

    tol = 9.0 / g_scale;
    if (tol < 0.4) tol = 0.4;
    if (!mw_map_wall_between(&M, d2f(wx), d2f(wz), d2f(tol), &a, &wa, &b, &wb,
                             &umin, &umax)) {
        set_msg("Haz clic sobre la pared que comparten dos salas pegadas.");
        return;
    }
    sa = &M.pw.sectors[a];
    sb = &M.pw.sectors[b];
    if (sa->portal[wa] >= 0) {
        select_item(SEL_PORTAL, sa->portal[wa]);
        set_msg("Esa pared ya tiene un portal (cada pared admite uno).");
        refresh_all();
        return;
    }
    if (sb->portal[wb] >= 0) {
        select_item(SEL_PORTAL, sb->portal[wb]);
        set_msg("La pared de la otra sala ya tiene un portal.");
        refresh_all();
        return;
    }
    ul = F2D(umin);
    uh = F2D(umax);
    vl = F2D(sa->miny > sb->miny ? sa->miny : sb->miny);
    vh = F2D(sa->maxy < sb->maxy ? sa->maxy : sb->maxy);
    along = (wa < 2) ? wz : wx;
    width = 3.0;
    if (width > uh - ul)
        width = uh - ul;
    c = snapv(along);
    if (c < ul + width / 2) c = ul + width / 2;
    if (c > uh - width / 2) c = uh - width / 2;
    push_undo();
    pi = mw_map_add_portal(&M, a, wa, b, wb, d2f(c - width / 2),
                           d2f(c + width / 2), d2f(vl),
                           d2f(vl + 3.0 < vh ? vl + 3.0 : vh));
    if (pi < 0) {
        g_nundo--;
        set_msg("No se pudo crear el portal (limite alcanzado).");
        return;
    }
    select_item(SEL_PORTAL, pi);
    set_msg("Portal creado. Arrastralo para moverlo o edita su tamano.");
    refresh_all();
}

static void place_entity(int type, double wx, double wz)
{
    int n;
    push_undo();
    n = mw_map_add_ent(&M, type, d2f(snapo(wx)), d2f(snapo(wz)));
    if (n < 0) {
        g_nundo--;
        set_msg("Limite de %d objetos alcanzado.", MW_MAP_MAX_ENTS);
        return;
    }
    select_item(SEL_ENT, n);
    if (mw_map_sector_at(&M, M.ents[n].x, M.ents[n].z) < 0)
        set_msg("%s colocado fuera de las salas: muevelo dentro de una.",
                mw_map_ent_label(type));
    else
        set_msg("%s colocado.", mw_map_ent_label(type));
    refresh_all();
}

/* Aplica el movimiento acumulado del arrastre a partir de g_drag_orig. */
static void drag_apply(double wx, double wz)
{
    const mw_map *o = &g_drag_orig;

    if (g_drag == DRAG_MOVE_SECTOR) {
        const mw_sector *os = &o->pw.sectors[g_sel_idx];
        double dx = snapv(F2D(os->minx) + (wx - g_drag_wx)) - F2D(os->minx);
        double dz = snapv(F2D(os->minz) + (wz - g_drag_wz)) - F2D(os->minz);
        mw_sector *s;
        int i, removed;

        M = *o;
        s = &M.pw.sectors[g_sel_idx];
        s->minx += d2f(dx); s->maxx += d2f(dx);
        s->minz += d2f(dz); s->maxz += d2f(dz);
        for (i = 0; i < M.pw.portal_count; ++i) {
            mw_portal *p = &M.pw.portals[i];
            if (p->a == g_sel_idx || p->b == g_sel_idx) {
                fx du = d2f(((p->a == g_sel_idx ? p->wall_a : p->wall_b) < 2)
                            ? dz : dx);
                p->u0 += du;
                p->u1 += du;
            }
        }
        for (i = 0; i < M.ent_count; ++i)
            if (g_drag_ent_in[i]) {
                M.ents[i].x += d2f(dx);
                M.ents[i].z += d2f(dz);
            }
        removed = mw_map_fix_portals(&M);
        if (removed)
            set_msg("Al mover se quitaron %d portal(es) sin pared comun.",
                    removed);
        else
            set_msg("Sala #%d: X %.1f..%.1f  Z %.1f..%.1f", g_sel_idx,
                    F2D(s->minx), F2D(s->maxx), F2D(s->minz), F2D(s->maxz));
    } else if (g_drag == DRAG_RESIZE) {
        mw_sector *s;
        double minx, maxx, minz, maxz;
        int h = g_drag_handle, removed;

        M = *o;
        s = &M.pw.sectors[g_sel_idx];
        minx = F2D(s->minx); maxx = F2D(s->maxx);
        minz = F2D(s->minz); maxz = F2D(s->maxz);
        if (h == 0 || h == 6 || h == 7) {
            minx = snapv(wx);
            if (maxx - minx < MIN_ROOM) minx = maxx - MIN_ROOM;
        }
        if (h == 2 || h == 3 || h == 4) {
            maxx = snapv(wx);
            if (maxx - minx < MIN_ROOM) maxx = minx + MIN_ROOM;
        }
        if (h == 4 || h == 5 || h == 6) {
            minz = snapv(wz);
            if (maxz - minz < MIN_ROOM) minz = maxz - MIN_ROOM;
        }
        if (h == 0 || h == 1 || h == 2) {
            maxz = snapv(wz);
            if (maxz - minz < MIN_ROOM) maxz = minz + MIN_ROOM;
        }
        s->minx = d2f(minx); s->maxx = d2f(maxx);
        s->minz = d2f(minz); s->maxz = d2f(maxz);
        removed = mw_map_fix_portals(&M);
        if (removed)
            set_msg("Al redimensionar se quitaron %d portal(es).", removed);
        else
            set_msg("Sala #%d: %.1f x %.1f m", g_sel_idx, maxx - minx,
                    maxz - minz);
    } else if (g_drag == DRAG_MOVE_ENT) {
        mw_map_ent *e;
        M = *o;
        e = &M.ents[g_sel_idx];
        e->x = d2f(snapo(wx));
        e->z = d2f(snapo(wz));
        set_msg("%s en X %.1f  Z %.1f", mw_map_ent_label(e->type),
                F2D(e->x), F2D(e->z));
    } else if (g_drag == DRAG_SLIDE_PORTAL) {
        mw_portal *p;
        double ul, uh, vl, vh, along, a0, du, u0, u1, w;
        M = *o;
        p = &M.pw.portals[g_sel_idx];
        portal_span(&M, g_sel_idx, &ul, &uh, &vl, &vh);
        along = (p->wall_a < 2) ? wz : wx;
        a0 = (p->wall_a < 2) ? g_drag_wz : g_drag_wx;
        u0 = F2D(o->pw.portals[g_sel_idx].u0);
        u1 = F2D(o->pw.portals[g_sel_idx].u1);
        w = u1 - u0;
        du = snapv(u0 + (along - a0)) - u0;
        if (u0 + du < ul) du = ul - u0;
        if (u1 + du > uh) du = uh - u1;
        p->u0 = d2f(u0 + du);
        p->u1 = d2f(u1 + du);
        (void)w;
        set_msg("Portal desplazado.");
    }
}

/* ------------------------------------------------------------------------- */
/* Panel de propiedades                                                      */
/* ------------------------------------------------------------------------- */
static const char *const k_surf_label[] = {
    "Muro A (ladrillo)", "Muro B", "Suelo", "Techo", "Roca", "Arena",
    "Hierba", "Nieve", "Lava", "Camino", "Agua"
};

static void show(HWND h, int on)
{
    ShowWindow(h, on ? SW_SHOW : SW_HIDE);
}

static void set_combo_items(int slot, int kind)
{
    int i;
    if (g_combo_kind[slot] == kind)
        return;
    g_combo_kind[slot] = kind;
    SendMessageA(g_combo[slot], CB_RESETCONTENT, 0, 0);
    if (kind == 1) {
        for (i = 0; i < mw_map_surface_count(); ++i)
            SendMessageA(g_combo[slot], CB_ADDSTRING, 0,
                         (LPARAM)k_surf_label[i]);
    } else if (kind == 2) {
        for (i = 0; i < MW_ENT_TYPES; ++i)
            SendMessageA(g_combo[slot], CB_ADDSTRING, 0,
                         (LPARAM)mw_map_ent_label(i));
    }
    SendMessageA(g_combo[slot], CB_SETDROPPEDWIDTH, 170, 0);
}

static void set_row(int slot, const char *label, double v, int integer)
{
    char buf[48];
    HWND focus = GetFocus();
    SetWindowTextA(g_elbl[slot], label);
    show(g_elbl[slot], 1);
    show(g_edit[slot], 1);
    if (focus == g_edit[slot])
        return;                     /* no pisa lo que el usuario escribe */
    if (integer)
        snprintf(buf, sizeof(buf), "%d", (int)floor(v + 0.5));
    else
        fmt_d(buf, sizeof(buf), v);
    SetWindowTextA(g_edit[slot], buf);
}

static void set_combo_row(int slot, const char *label, int kind, int sel)
{
    set_combo_items(slot, kind);
    SetWindowTextA(g_clbl[slot], label);
    show(g_clbl[slot], 1);
    show(g_combo[slot], 1);
    SendMessageA(g_combo[slot], CB_SETCURSEL, (WPARAM)sel, 0);
}

static const char *ent_arg_label(int type)
{
    switch (type) {
    case MW_ENT_LIGHT: return "Intensidad";
    case MW_ENT_DOOR:  return "Eje (0/1)";
    case MW_ENT_ENEMY: return "Variante";
    default:           return "Dato";
    }
}

static void problems_refresh(void)
{
    char msg[600];
    char out[700];
    int n = mw_map_validate(&M, msg, sizeof(msg));
    if (n == 0)
        snprintf(out, sizeof(out), "Sin problemas. Salas: %d  Portales: %d  "
                 "Objetos: %d", M.pw.sector_count, M.pw.portal_count,
                 M.ent_count);
    else
        snprintf(out, sizeof(out), "%d problema(s):\r\n%s", n, msg);
    {
        /* \n -> \r\n para el control STATIC */
        char fixed[900];
        size_t i, o = 0;
        for (i = 0; out[i] && o + 2 < sizeof(fixed); ++i) {
            if (out[i] == '\n' && (i == 0 || out[i - 1] != '\r'))
                fixed[o++] = '\r';
            fixed[o++] = out[i];
        }
        fixed[o] = '\0';
        SetWindowTextA(g_problems, fixed);
    }
}

static void panel_refresh(void)
{
    int i;
    char buf[200];

    g_suppress++;
    for (i = 0; i < 6; ++i) {
        show(g_elbl[i], 0); show(g_edit[i], 0);
        show(g_clbl[i], 0); show(g_combo[i], 0);
    }
    show(g_name, 0); show(g_namelbl, 0); show(g_markchk, 0);
    show(g_btn_dup, 0); show(g_btn_del, 0);

    if (g_sel_kind == SEL_SECTOR && g_sel_idx < M.pw.sector_count) {
        const mw_sector *s = &M.pw.sectors[g_sel_idx];
        int pc = 0, w;
        for (w = 0; w < 4; ++w)
            if (s->portal[w] >= 0)
                pc++;
        snprintf(buf, sizeof(buf), "Sala #%d", g_sel_idx);
        SetWindowTextA(g_title, buf);
        snprintf(buf, sizeof(buf), "%.1f x %.1f m, %d portal(es). Arrastra "
                 "para mover; tiradores para cambiar el tamano.",
                 F2D(s->maxx - s->minx), F2D(s->maxz - s->minz), pc);
        SetWindowTextA(g_info, buf);
        set_row(0, "X min", F2D(s->minx), 0);
        set_row(1, "X max", F2D(s->maxx), 0);
        set_row(2, "Z min", F2D(s->minz), 0);
        set_row(3, "Z max", F2D(s->maxz), 0);
        set_row(4, "Suelo Y", F2D(s->miny), 0);
        set_row(5, "Altura", F2D(s->maxy - s->miny), 0);
        set_combo_row(0, "Suelo", 1, mw_map_surface_index(s->tex_floor));
        set_combo_row(1, "Techo", 1, mw_map_surface_index(s->tex_ceil));
        set_combo_row(2, "Muro -X", 1, mw_map_surface_index(s->tex_wall[0]));
        set_combo_row(3, "Muro +X", 1, mw_map_surface_index(s->tex_wall[1]));
        set_combo_row(4, "Muro -Z", 1, mw_map_surface_index(s->tex_wall[2]));
        set_combo_row(5, "Muro +Z", 1, mw_map_surface_index(s->tex_wall[3]));
        show(g_btn_dup, 1); show(g_btn_del, 1);
    } else if (g_sel_kind == SEL_PORTAL && g_sel_idx < M.pw.portal_count) {
        const mw_portal *p = &M.pw.portals[g_sel_idx];
        static const char *wn[4] = { "-X", "+X", "-Z", "+Z" };
        snprintf(buf, sizeof(buf), "Portal #%d", g_sel_idx);
        SetWindowTextA(g_title, buf);
        snprintf(buf, sizeof(buf), "Une la sala #%d (pared %s) con la #%d "
                 "(pared %s). Arrastralo para deslizarlo.", p->a,
                 wn[p->wall_a & 3], p->b, wn[p->wall_b & 3]);
        SetWindowTextA(g_info, buf);
        set_row(0, p->wall_a < 2 ? "Z desde" : "X desde", F2D(p->u0), 0);
        set_row(1, p->wall_a < 2 ? "Z hasta" : "X hasta", F2D(p->u1), 0);
        set_row(2, "Base Y", F2D(p->v0), 0);
        set_row(3, "Tope Y", F2D(p->v1), 0);
        show(g_btn_del, 1);
    } else if (g_sel_kind == SEL_ENT && g_sel_idx < M.ent_count) {
        const mw_map_ent *e = &M.ents[g_sel_idx];
        snprintf(buf, sizeof(buf), "Objeto #%d: %s", g_sel_idx,
                 mw_map_ent_label(e->type));
        SetWindowTextA(g_title, buf);
        SetWindowTextA(g_info, e->type == MW_ENT_START ?
                       "Punto de inicio del jugador (solo hay uno)." :
                       "Arrastralo para moverlo. Giro en grados.");
        set_combo_row(0, "Tipo", 2, e->type);
        set_row(0, "X", F2D(e->x), 0);
        set_row(1, "Z", F2D(e->z), 0);
        set_row(2, "Altura Y", F2D(e->y), 0);
        set_row(3, "Giro grados", e->yaw * 360.0 / MW_TURN, 0);
        set_row(4, ent_arg_label(e->type), e->arg, 1);
        /* El combo de tipo comparte posicion con el slot 0: se reubica. */
        show(g_btn_dup, 1); show(g_btn_del, 1);
    } else {
        SetWindowTextA(g_title, "Mapa");
        SetWindowTextA(g_info, "Nada seleccionado. Elige la herramienta Sala "
                       "(R) y arrastra en la planta para dibujar.");
        SetWindowTextA(g_namelbl, "Nombre");
        show(g_namelbl, 1);
        show(g_name, 1);
        if (GetFocus() != g_name)
            SetWindowTextA(g_name, M.name);
        set_row(2, "Luz 0-15", M.ambient, 1);
        show(g_markchk, 1);
    }
    problems_refresh();
    g_suppress--;
}

static void refresh_all(void)
{
    panel_refresh();
    update_title();
    mark_view();
    if (g_canvas)
        InvalidateRect(g_canvas, NULL, FALSE);
}

static void select_item(int kind, int idx)
{
    g_sel_kind = kind;
    g_sel_idx = idx;
}

static int read_edit(int slot, double *v)
{
    char buf[64];
    GetWindowTextA(g_edit[slot], buf, sizeof(buf));
    return parse_d(buf, v);
}

static void coalesce_undo(void)
{
    DWORD now = GetTickCount();
    if (now - g_last_prop_tick > 1500 || g_last_prop_kind != g_sel_kind ||
        g_last_prop_idx != g_sel_idx)
        push_undo();
    else
        set_dirty(1);
    g_last_prop_tick = now;
    g_last_prop_kind = g_sel_kind;
    g_last_prop_idx = g_sel_idx;
}

/* Lee los campos del panel y los aplica a la seleccion. */
static void panel_apply(void)
{
    double v[6];
    int ok[6], i;
    static mw_map backup;

    backup = M;
    for (i = 0; i < 6; ++i)
        ok[i] = IsWindowVisible(g_edit[i]) ? read_edit(i, &v[i]) : -1;

    if (g_sel_kind == SEL_SECTOR) {
        mw_sector *s = &M.pw.sectors[g_sel_idx];
        double minx = F2D(s->minx), maxx = F2D(s->maxx);
        double minz = F2D(s->minz), maxz = F2D(s->maxz);
        double fy = F2D(s->miny), h = F2D(s->maxy - s->miny);
        int removed;

        if (ok[0] == 1) minx = v[0];
        if (ok[1] == 1) maxx = v[1];
        if (ok[2] == 1) minz = v[2];
        if (ok[3] == 1) maxz = v[3];
        if (ok[4] == 1) fy = v[4];
        if (ok[5] == 1) h = v[5];
        for (i = 0; i < 6; ++i)
            if (ok[i] == 0) {
                set_msg("Valor no valido en el campo %d.", i + 1);
                return;
            }
        if (maxx - minx < 1.0 || maxz - minz < 1.0 || h < 1.5) {
            set_msg("Tamano minimo: 1 m de lado y 1.5 m de altura.");
            return;
        }
        if (fabs(minx) > 400 || fabs(maxx) > 400 || fabs(minz) > 400 ||
            fabs(maxz) > 400 || fabs(fy) > 100 || h > 100) {
            set_msg("Valores fuera de rango (maximo 400 m).");
            return;
        }
        coalesce_undo();
        s->minx = d2f(minx); s->maxx = d2f(maxx);
        s->minz = d2f(minz); s->maxz = d2f(maxz);
        s->miny = d2f(fy); s->maxy = d2f(fy + h);
        for (i = 0; i < 6; ++i) {
            int sel = (int)SendMessageA(g_combo[i], CB_GETCURSEL, 0, 0);
            u8 tex;
            if (sel < 0)
                continue;
            tex = (u8)mw_map_surface_tex(sel);
            if (i == 0) s->tex_floor = tex;
            else if (i == 1) s->tex_ceil = tex;
            else s->tex_wall[i - 2] = tex;
        }
        removed = mw_map_fix_portals(&M);
        if (removed)
            set_msg("Se quitaron %d portal(es) sin pared comun.", removed);
        else
            set_msg("Sala actualizada.");
    } else if (g_sel_kind == SEL_PORTAL) {
        mw_portal *p = &M.pw.portals[g_sel_idx];
        double ul, uh, vl, vh;
        double u0 = F2D(p->u0), u1 = F2D(p->u1), v0 = F2D(p->v0),
               v1 = F2D(p->v1);
        if (ok[0] == 1) u0 = v[0];
        if (ok[1] == 1) u1 = v[1];
        if (ok[2] == 1) v0 = v[2];
        if (ok[3] == 1) v1 = v[3];
        for (i = 0; i < 4; ++i)
            if (ok[i] == 0) {
                set_msg("Valor no valido en el campo %d.", i + 1);
                return;
            }
        portal_span(&M, g_sel_idx, &ul, &uh, &vl, &vh);
        if (u1 - u0 < 0.5 || v1 - v0 < 0.5 || u0 < ul - 0.01 ||
            u1 > uh + 0.01 || v0 < vl - 0.01 || v1 > vh + 0.01) {
            set_msg("El portal debe caber en la pared comun: %.1f..%.1f "
                    "(ancho min 0.5), alto %.1f..%.1f.", ul, uh, vl, vh);
            return;
        }
        coalesce_undo();
        p->u0 = d2f(u0); p->u1 = d2f(u1);
        p->v0 = d2f(v0); p->v1 = d2f(v1);
        set_msg("Portal actualizado.");
    } else if (g_sel_kind == SEL_ENT) {
        mw_map_ent *e = &M.ents[g_sel_idx];
        int sel = (int)SendMessageA(g_combo[0], CB_GETCURSEL, 0, 0);
        double x = F2D(e->x), z = F2D(e->z), y = F2D(e->y);
        double deg = e->yaw * 360.0 / MW_TURN, arg = e->arg;
        if (ok[0] == 1) x = v[0];
        if (ok[1] == 1) z = v[1];
        if (ok[2] == 1) y = v[2];
        if (ok[3] == 1) deg = v[3];
        if (ok[4] == 1) arg = v[4];
        for (i = 0; i < 5; ++i)
            if (ok[i] == 0) {
                set_msg("Valor no valido en el campo %d.", i + 1);
                return;
            }
        if (fabs(x) > 400 || fabs(z) > 400 || fabs(y) > 100 ||
            fabs(arg) > 100000) {
            set_msg("Valores fuera de rango.");
            return;
        }
        coalesce_undo();
        e->x = d2f(x); e->z = d2f(z); e->y = d2f(y);
        e->yaw = (s32)floor(deg * MW_TURN / 360.0 + 0.5) & (MW_TURN - 1);
        e->arg = (s32)floor(arg + 0.5);
        if (sel >= 0 && sel < MW_ENT_TYPES && sel != e->type) {
            if (sel == MW_ENT_START) {
                int k;
                for (k = 0; k < M.ent_count; ++k)
                    if (k != g_sel_idx && M.ents[k].type == MW_ENT_START) {
                        M = backup;
                        set_msg("Ya existe un punto de inicio.");
                        refresh_all();
                        return;
                    }
            }
            e->type = (u8)sel;
            if (sel == MW_ENT_LIGHT && e->arg == 0)
                e->arg = 12;
        }
        set_msg("Objeto actualizado.");
    } else {
        char nm[MW_MAP_NAME_MAX + 8];
        GetWindowTextA(g_name, nm, sizeof(nm));
        if (ok[2] == 0) {
            set_msg("Valor no valido en la luz ambiente.");
            return;
        }
        coalesce_undo();
        nm[MW_MAP_NAME_MAX - 1] = '\0';
        {
            size_t n = strlen(nm);
            while (n > 0 && (nm[n - 1] == ' ' || nm[n - 1] == '\r'))
                nm[--n] = '\0';
        }
        if (nm[0])
            strcpy(M.name, nm);
        if (ok[2] == 1) {
            int a = (int)floor(v[2] + 0.5);
            M.ambient = a < 0 ? 0 : (a > 15 ? 15 : a);
        }
        set_msg("Mapa actualizado.");
    }
    panel_refresh();
    mark_view();
    InvalidateRect(g_canvas, NULL, FALSE);
}


static void set_tool(int tool)
{
    int i;
    g_tool_cur = tool;
    for (i = 0; i < 4; ++i)
        SendMessageA(g_tool[i], BM_SETCHECK, i == tool ? BST_CHECKED
                                                       : BST_UNCHECKED, 0);
    switch (tool) {
    case TOOL_SELECT:
        set_msg("Seleccionar: clic para elegir, arrastrar para mover.");
        break;
    case TOOL_ROOM:
        set_msg("Sala: arrastra en la planta para dibujar una sala "
                "(minimo %.0f m).", MIN_ROOM);
        break;
    case TOOL_PORTAL:
        set_msg("Portal: clic sobre la pared que comparten dos salas.");
        break;
    default:
        set_msg("Objeto: clic para colocar un '%s'. Cambia el tipo en la "
                "barra.",
                mw_map_ent_label((int)SendMessageA(g_entcmb, CB_GETCURSEL, 0,
                                                   0)));
        break;
    }
    g_hover_portal = 0;
    if (g_canvas)
        InvalidateRect(g_canvas, NULL, FALSE);
}

/* ------------------------------------------------------------------------- */
/* Dibujo de la planta                                                       */
/* ------------------------------------------------------------------------- */
static COLORREF surf_color(int tex)
{
    static const COLORREF c[] = {
        RGB(150, 112, 92), RGB(104, 122, 150), RGB(96, 98, 110),
        RGB(120, 120, 134), RGB(106, 100, 94), RGB(190, 172, 118),
        RGB(74, 128, 66), RGB(220, 228, 240), RGB(196, 72, 34),
        RGB(66, 66, 72), RGB(46, 94, 180)
    };
    int i = mw_map_surface_index(tex);
    return c[i];
}

static COLORREF ent_color(int t)
{
    static const COLORREF c[MW_ENT_TYPES] = {
        RGB(70, 220, 90), RGB(210, 210, 210), RGB(232, 172, 60),
        RGB(204, 154, 104), RGB(214, 164, 40), RGB(224, 62, 62),
        RGB(176, 36, 124), RGB(244, 232, 80), RGB(156, 104, 60),
        RGB(244, 124, 44), RGB(124, 174, 232), RGB(255, 244, 150)
    };
    return c[t >= 0 && t < MW_ENT_TYPES ? t : 0];
}

static void gdi_line(HDC dc, int x0, int y0, int x1, int y1, COLORREF c,
                     int w)
{
    HPEN pen = CreatePen(PS_SOLID, w, c);
    HGDIOBJ old = SelectObject(dc, pen);
    MoveToEx(dc, x0, y0, NULL);
    LineTo(dc, x1, y1);
    SelectObject(dc, old);
    DeleteObject(pen);
}

static void gdi_rect(HDC dc, int l, int t, int r, int b, COLORREF fill)
{
    RECT rc;
    HBRUSH br = CreateSolidBrush(fill);
    rc.left = l; rc.top = t; rc.right = r; rc.bottom = b;
    FillRect(dc, &rc, br);
    DeleteObject(br);
}

static void gdi_frame(HDC dc, int l, int t, int r, int b, COLORREF c, int w)
{
    HPEN pen = CreatePen(PS_SOLID, w, c);
    HGDIOBJ op = SelectObject(dc, pen);
    HGDIOBJ ob = SelectObject(dc, GetStockObject(NULL_BRUSH));
    Rectangle(dc, l, t, r, b);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(pen);
}

static void gdi_circle(HDC dc, int cx, int cy, int r, COLORREF fill,
                       COLORREF edge, int w)
{
    HBRUSH br = fill == (COLORREF)-1 ? (HBRUSH)GetStockObject(NULL_BRUSH)
                                     : CreateSolidBrush(fill);
    HPEN pen = CreatePen(PS_SOLID, w, edge);
    HGDIOBJ ob = SelectObject(dc, br);
    HGDIOBJ op = SelectObject(dc, pen);
    Ellipse(dc, cx - r, cy - r, cx + r + 1, cy + r + 1);
    SelectObject(dc, ob);
    SelectObject(dc, op);
    DeleteObject(pen);
    if (fill != (COLORREF)-1)
        DeleteObject(br);
}

static void gdi_text(HDC dc, int x, int y, const char *s, COLORREF c,
                     UINT fmt)
{
    RECT rc;
    rc.left = x; rc.top = y; rc.right = x + 400; rc.bottom = y + 20;
    if (fmt & DT_CENTER) { rc.left = x - 200; rc.right = x + 200; }
    if (fmt & DT_RIGHT) { rc.left = x - 400; rc.right = x; }
    SetTextColor(dc, c);
    DrawTextA(dc, s, -1, &rc, fmt | DT_SINGLELINE | DT_NOPREFIX | DT_NOCLIP);
}

static void draw_grid(HDC dc)
{
    static const double steps[] = { 0.5, 1, 2, 5, 10, 20, 50, 100 };
    double step = 100;
    int i;
    double x0 = s2wx(0), x1 = s2wx(g_cw), z1 = s2wz(0), z0 = s2wz(g_ch);
    double x, z;
    char buf[32];

    for (i = 0; i < 8; ++i)
        if (steps[i] * g_scale >= 14.0) {
            step = steps[i];
            break;
        }
    for (x = floor(x0 / step) * step; x <= x1; x += step) {
        int sx = w2sx(x);
        long k = (long)floor(x / step + 0.5);
        int major = (k % 5) == 0;
        gdi_line(dc, sx, 0, sx, g_ch, major ? RGB(58, 62, 74) : RGB(42, 45, 54),
                 1);
        if (major && step * g_scale >= 14) {
            fmt_d(buf, sizeof(buf), x);
            gdi_text(dc, sx + 3, g_ch - 16, buf, RGB(110, 116, 132),
                     DT_LEFT);
        }
    }
    for (z = floor(z0 / step) * step; z <= z1; z += step) {
        int sy = w2sy(z);
        long k = (long)floor(z / step + 0.5);
        int major = (k % 5) == 0;
        gdi_line(dc, 0, sy, g_cw, sy, major ? RGB(58, 62, 74) : RGB(42, 45, 54),
                 1);
        if (major && step * g_scale >= 14) {
            fmt_d(buf, sizeof(buf), z);
            gdi_text(dc, 3, sy - 14, buf, RGB(110, 116, 132), DT_LEFT);
        }
    }
    /* ejes */
    gdi_line(dc, w2sx(0), 0, w2sx(0), g_ch, RGB(70, 110, 70), 1);
    gdi_line(dc, 0, w2sy(0), g_cw, w2sy(0), RGB(120, 70, 70), 1);
}

static void draw_entity(HDC dc, const mw_map_ent *e, int selected)
{
    int sx = w2sx(F2D(e->x)), sy = w2sy(F2D(e->z));
    COLORREF col = ent_color(e->type);
    static const char letters[] = "SXMNCEJKDTZL";
    char l[2];
    double a = e->yaw * 2.0 * PI_D / MW_TURN;

    if (e->type == MW_ENT_LIGHT && selected)
        gdi_circle(dc, sx, sy, (int)(8.0 * g_scale), (COLORREF)-1,
                   RGB(120, 110, 60), 1);
    if (e->type == MW_ENT_START) {
        POINT pt[3];
        double fx_ = sin(a), fz_ = cos(a);
        HBRUSH br = CreateSolidBrush(col);
        HPEN pen = CreatePen(PS_SOLID, selected ? 3 : 1,
                             selected ? RGB(255, 220, 60) : RGB(20, 60, 20));
        HGDIOBJ ob = SelectObject(dc, br), op = SelectObject(dc, pen);
        pt[0].x = (LONG)(sx + fx_ * 15);
        pt[0].y = (LONG)(sy - fz_ * 15);
        pt[1].x = (LONG)(sx - fx_ * 9 + fz_ * 9);
        pt[1].y = (LONG)(sy + fz_ * 9 + fx_ * 9);
        pt[2].x = (LONG)(sx - fx_ * 9 - fz_ * 9);
        pt[2].y = (LONG)(sy + fz_ * 9 - fx_ * 9);
        Polygon(dc, pt, 3);
        SelectObject(dc, ob);
        SelectObject(dc, op);
        DeleteObject(br);
        DeleteObject(pen);
    } else {
        gdi_circle(dc, sx, sy, 9, col,
                   selected ? RGB(255, 220, 60) : RGB(20, 20, 24),
                   selected ? 3 : 1);
    }
    if (e->type != MW_ENT_START) {
        l[0] = letters[e->type < MW_ENT_TYPES ? e->type : 0];
        l[1] = '\0';
        SetBkMode(dc, TRANSPARENT);
        gdi_text(dc, sx, sy - 7, l, RGB(10, 10, 14), DT_CENTER);
    }
}

static void draw_canvas(HDC dc)
{
    int i, w;
    char buf[96];
    RECT rc;

    rc.left = 0; rc.top = 0; rc.right = g_cw; rc.bottom = g_ch;
    {
        HBRUSH br = CreateSolidBrush(RGB(30, 32, 38));
        FillRect(dc, &rc, br);
        DeleteObject(br);
    }
    SetBkMode(dc, TRANSPARENT);
    SelectObject(dc, g_font);
    draw_grid(dc);

    /* salas */
    for (i = 0; i < M.pw.sector_count; ++i) {
        const mw_sector *s = &M.pw.sectors[i];
        int l, t, r, b;
        COLORREF fc = surf_color(s->tex_floor);
        sector_screen_rect(s, &l, &t, &r, &b);
        gdi_rect(dc, l, t, r, b,
                 RGB(GetRValue(fc) * 6 / 10, GetGValue(fc) * 6 / 10,
                     GetBValue(fc) * 6 / 10));
        /* paredes: -X, +X, -Z, +Z */
        gdi_line(dc, l, t, l, b, surf_color(s->tex_wall[0]), 4);
        gdi_line(dc, r, t, r, b, surf_color(s->tex_wall[1]), 4);
        gdi_line(dc, l, b, r, b, surf_color(s->tex_wall[2]), 4);
        gdi_line(dc, l, t, r, t, surf_color(s->tex_wall[3]), 4);
        if ((r - l <= 110 || b - t <= 36) && r - l > 22 && b - t > 16) {
            snprintf(buf, sizeof(buf), "#%d", i);
            gdi_text(dc, l + 4, t + 2, buf, RGB(235, 235, 240), DT_LEFT);
        } else if (r - l > 110 && b - t > 36) {
            snprintf(buf, sizeof(buf), "#%d  %.0fx%.0f  h%.1f", i,
                     F2D(s->maxx - s->minx), F2D(s->maxz - s->minz),
                     F2D(s->maxy - s->miny));
            gdi_text(dc, l + 6, t + 5, buf, RGB(235, 235, 240), DT_LEFT);
            if (s->miny != 0) {
                snprintf(buf, sizeof(buf), "Y %.1f", F2D(s->miny));
                gdi_text(dc, l + 6, t + 20, buf, RGB(200, 200, 140), DT_LEFT);
            }
        }
    }
    /* portales */
    for (w = 0; w < M.pw.portal_count; ++w) {
        double x0, z0, x1, z1;
        int sel = g_sel_kind == SEL_PORTAL && g_sel_idx == w;
        portal_segment(&M, w, &x0, &z0, &x1, &z1);
        gdi_line(dc, w2sx(x0), w2sy(z0), w2sx(x1), w2sy(z1),
                 sel ? RGB(255, 220, 60) : RGB(70, 220, 255), sel ? 8 : 6);
    }
    /* seleccion de sala + tiradores */
    if (g_sel_kind == SEL_SECTOR && g_sel_idx < M.pw.sector_count) {
        int l, t, r, b, h;
        sector_screen_rect(&M.pw.sectors[g_sel_idx], &l, &t, &r, &b);
        gdi_frame(dc, l - 1, t - 1, r + 2, b + 2, RGB(255, 210, 60), 2);
        for (h = 0; h < 8; ++h) {
            int hx, hy;
            handle_pos(l, t, r, b, h, &hx, &hy);
            gdi_rect(dc, hx - 4, hy - 4, hx + 5, hy + 5, RGB(255, 255, 255));
            gdi_frame(dc, hx - 4, hy - 4, hx + 5, hy + 5, RGB(30, 30, 30), 1);
        }
    }
    /* resalte de la herramienta Portal */
    if (g_tool_cur == TOOL_PORTAL && g_hover_portal) {
        const mw_sector *s = &M.pw.sectors[g_hp_a];
        double x0, z0, x1, z1;
        switch (g_hp_wall) {
        case MW_WALL_NX: x0 = x1 = F2D(s->minx); z0 = g_hp_u0; z1 = g_hp_u1; break;
        case MW_WALL_PX: x0 = x1 = F2D(s->maxx); z0 = g_hp_u0; z1 = g_hp_u1; break;
        case MW_WALL_NZ: z0 = z1 = F2D(s->minz); x0 = g_hp_u0; x1 = g_hp_u1; break;
        default:         z0 = z1 = F2D(s->maxz); x0 = g_hp_u0; x1 = g_hp_u1; break;
        }
        gdi_line(dc, w2sx(x0), w2sy(z0), w2sx(x1), w2sy(z1),
                 RGB(255, 90, 200), 6);
    }
    /* objetos */
    for (i = 0; i < M.ent_count; ++i)
        draw_entity(dc, &M.ents[i], g_sel_kind == SEL_ENT && g_sel_idx == i);

    /* sala en construccion */
    if (g_drag == DRAG_ROOM) {
        double x0 = g_room_x0 < g_room_x1 ? g_room_x0 : g_room_x1;
        double x1 = g_room_x0 < g_room_x1 ? g_room_x1 : g_room_x0;
        double z0 = g_room_z0 < g_room_z1 ? g_room_z0 : g_room_z1;
        double z1 = g_room_z0 < g_room_z1 ? g_room_z1 : g_room_z0;
        int ok = (x1 - x0 >= MIN_ROOM && z1 - z0 >= MIN_ROOM);
        gdi_frame(dc, w2sx(x0), w2sy(z1), w2sx(x1), w2sy(z0),
                  ok ? RGB(90, 230, 120) : RGB(230, 90, 90), 2);
        snprintf(buf, sizeof(buf), "%.1f x %.1f m", x1 - x0, z1 - z0);
        gdi_text(dc, w2sx((x0 + x1) / 2), w2sy((z0 + z1) / 2) - 7, buf,
                 RGB(255, 255, 255), DT_CENTER);
    }
    /* fantasma del objeto */
    if (g_tool_cur == TOOL_OBJECT && g_mouse_in && g_drag == DRAG_NONE) {
        int type = (int)SendMessageA(g_entcmb, CB_GETCURSEL, 0, 0);
        mw_map_ent e;
        if (type < 0) type = 0;
        memset(&e, 0, sizeof(e));
        e.type = (u8)type;
        e.x = d2f(snapo(g_mouse_wx));
        e.z = d2f(snapo(g_mouse_wz));
        draw_entity(dc, &e, 0);
    }
    /* camara 3D */
    {
        double a = g_camyaw * 2.0 * PI_D / MW_TURN;
        double fxv = sin(a), fzv = cos(a);
        int cx = w2sx(g_camx), cy = w2sy(g_camz);
        POINT pt[3];
        HBRUSH br = CreateSolidBrush(RGB(90, 170, 255));
        HPEN pen = CreatePen(PS_SOLID, 1, RGB(10, 30, 60));
        HGDIOBJ ob, op;
        double half = 30.0 * PI_D / 180.0;
        gdi_line(dc, cx, cy, (int)(cx + sin(a - half) * 46),
                 (int)(cy - cos(a - half) * 46), RGB(70, 120, 190), 1);
        gdi_line(dc, cx, cy, (int)(cx + sin(a + half) * 46),
                 (int)(cy - cos(a + half) * 46), RGB(70, 120, 190), 1);
        ob = SelectObject(dc, br);
        op = SelectObject(dc, pen);
        pt[0].x = (LONG)(cx + fxv * 14); pt[0].y = (LONG)(cy - fzv * 14);
        pt[1].x = (LONG)(cx - fxv * 7 + fzv * 7);
        pt[1].y = (LONG)(cy + fzv * 7 + fxv * 7);
        pt[2].x = (LONG)(cx - fxv * 7 - fzv * 7);
        pt[2].y = (LONG)(cy + fzv * 7 - fxv * 7);
        Polygon(dc, pt, 3);
        SelectObject(dc, ob);
        SelectObject(dc, op);
        DeleteObject(br);
        DeleteObject(pen);
    }
    if (M.pw.sector_count == 0) {
        gdi_text(dc, g_cw / 2, g_ch / 2 - 20, "Mapa vacio", RGB(220, 220, 230),
                 DT_CENTER);
        gdi_text(dc, g_cw / 2, g_ch / 2 + 2,
                 "Pulsa Sala (R) y arrastra en la planta para dibujar la "
                 "primera sala.", RGB(160, 165, 180), DT_CENTER);
    }
    snprintf(buf, sizeof(buf), "%.0f px/m   rejilla %.1f m%s", g_scale, g_grid,
             g_snap ? "" : " (iman off)");
    gdi_text(dc, g_cw - 8, 6, buf, RGB(130, 136, 150), DT_RIGHT);
}

/* ------------------------------------------------------------------------- */
/* Archivos                                                                  */
/* ------------------------------------------------------------------------- */
static void maps_dir(char *out, size_t cap)
{
    snprintf(out, cap, "%s\\maps", g_hooks.root ? g_hooks.root : ".");
}

static void reset_document(void)
{
    g_nundo = g_nredo = 0;
    g_sel_kind = SEL_NONE;
    g_sel_idx = -1;
    g_dirty = 0;
    g_last_prop_tick = 0;
    cam_to_start();
    fit_view();
    refresh_all();
}

static int confirm_discard(void)
{
    int r;
    if (!g_dirty)
        return 1;
    r = MessageBoxA(g_win, "El mapa tiene cambios sin guardar.\n\n"
                    "Quieres guardarlos antes de continuar?",
                    "MOTOR3D - Editor de mapas",
                    MB_YESNOCANCEL | MB_ICONQUESTION);
    if (r == IDCANCEL)
        return 0;
    if (r == IDYES) {
        edm_cmd(CM_SAVE);
        return !g_dirty;
    }
    return 1;
}

static int pick_file(int save, char *path, size_t cap)
{
    OPENFILENAMEA ofn;
    char dir[MAX_PATH];

    maps_dir(dir, sizeof(dir));
    CreateDirectoryA(dir, NULL);
    memset(&ofn, 0, sizeof(ofn));
    ofn.lStructSize = sizeof(ofn);
    ofn.hwndOwner = g_win;
    ofn.lpstrFilter = save ?
        "Mapas MOTOR3D (*.mwmap)\0*.mwmap\0Todos los archivos\0*.*\0" :
        "Mapas y proyectos (*.mwmap;*.mwproj)\0*.mwmap;*.mwproj\0"
        "Mapas MOTOR3D (*.mwmap)\0*.mwmap\0Proyectos (*.mwproj)\0*.mwproj\0"
        "Todos los archivos\0*.*\0";
    ofn.lpstrFile = path;
    ofn.nMaxFile = (DWORD)cap;
    ofn.lpstrInitialDir = dir;
    ofn.lpstrDefExt = "mwmap";
    ofn.lpstrTitle = save ? "Guardar mapa" : "Abrir mapa";
    ofn.Flags = OFN_NOCHANGEDIR | OFN_PATHMUSTEXIST |
                (save ? OFN_OVERWRITEPROMPT : OFN_FILEMUSTEXIST);
    return save ? GetSaveFileNameA(&ofn) : GetOpenFileNameA(&ofn);
}

static int has_ext(const char *p, const char *ext)
{
    size_t a = strlen(p), b = strlen(ext);
    return a >= b && !_stricmp(p + a - b, ext);
}

static int load_path(const char *path)
{
    static mw_map tmp;
    char err[200];

    if (has_ext(path, ".mwproj")) {
        if (!g_hooks.import_project ||
            !g_hooks.import_project(path, &tmp, err, sizeof(err))) {
            MessageBoxA(g_win, err[0] ? err : "No se pudo importar.",
                        "Abrir proyecto", MB_OK | MB_ICONINFORMATION);
            return 0;
        }
        M = tmp;
        g_path[0] = '\0';
        reset_document();
        set_msg("Proyecto importado como mapa. Guardalo con otro nombre.");
        return 1;
    }
    if (!mw_map_load_file(&tmp, path, err, sizeof(err))) {
        char msg[400];
        snprintf(msg, sizeof(msg), "No se pudo abrir el mapa:\n%s\n\n%s", path,
                 err);
        MessageBoxA(g_win, msg, "Abrir mapa", MB_OK | MB_ICONERROR);
        return 0;
    }
    M = tmp;
    snprintf(g_path, sizeof(g_path), "%s", path);
    reset_document();
    set_msg("Mapa abierto: %s", file_title());
    return 1;
}

static int save_path(const char *path)
{
    char msg[600];
    int n;

    if (!mw_map_save_file(&M, path)) {
        MessageBoxA(g_win, "No se pudo escribir el archivo.", "Guardar mapa",
                    MB_OK | MB_ICONERROR);
        return 0;
    }
    snprintf(g_path, sizeof(g_path), "%s", path);
    set_dirty(0);
    n = mw_map_validate(&M, msg, sizeof(msg));
    if (n)
        set_msg("Guardado %s con %d aviso(s): mira el panel Comprobacion.",
                file_title(), n);
    else
        set_msg("Guardado: %s", path);
    update_title();
    return 1;
}

static void do_save_as(void)
{
    char path[MAX_PATH];
    char name[MW_MAP_NAME_MAX];
    size_t i, o = 0;

    for (i = 0; M.name[i] && o + 1 < sizeof(name); ++i) {
        char c = M.name[i];
        if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
            (c >= '0' && c <= '9') || c == '_' || c == '-')
            name[o++] = c;
        else if (c == ' ')
            name[o++] = '_';
    }
    name[o] = '\0';
    if (g_path[0])
        snprintf(path, sizeof(path), "%s", g_path);
    else
        snprintf(path, sizeof(path), "%s.mwmap", o ? name : "mapa");
    if (pick_file(1, path, sizeof(path)))
        save_path(path);
}

static void do_save(void)
{
    if (!g_path[0])
        do_save_as();
    else
        save_path(g_path);
}

static void do_open(void)
{
    char path[MAX_PATH] = "";
    if (!confirm_discard())
        return;
    if (pick_file(0, path, sizeof(path)))
        load_path(path);
}

static void do_new(void)
{
    if (!confirm_discard())
        return;
    mw_map_new_room(&M);
    g_path[0] = '\0';
    reset_document();
    select_item(SEL_SECTOR, 0);
    refresh_all();
    set_msg("Mapa nuevo con una sala y el punto de inicio.");
}

static void do_import(int which)
{
    static const char *const names[] = {
        "Demo de portales", "Casa", "Posada", "Mazmorra piso 1",
        "Mazmorra piso 2"
    };
    const u32 seed = 20261213u ^ 0x53545245u;     /* semilla por defecto */
    if (!confirm_discard())
        return;
    switch (which) {
    case 0: mw_map_import_portal_demo(&M); break;
    case 1: mw_map_import_interior(&M, 0); break;
    case 2: mw_map_import_interior(&M, 1); break;
    case 3: mw_map_import_dungeon(&M, seed, 0); break;
    default: mw_map_import_dungeon(&M, seed, 1); break;
    }
    g_path[0] = '\0';
    reset_document();
    set_msg("Ejemplo '%s' cargado: ya puedes editarlo y guardarlo.",
            names[which]);
    refresh_all();
}

int edm_export_examples(const char *dir)
{
    static mw_map m;
    static const struct { const char *file; int which; } list[] = {
        { "ejemplo_portales.mwmap", 0 }, { "ejemplo_casa.mwmap", 1 },
        { "ejemplo_posada.mwmap", 2 }, { "ejemplo_mazmorra_piso1.mwmap", 3 },
        { "ejemplo_mazmorra_piso2.mwmap", 4 }
    };
    const u32 seed = 20261213u ^ 0x53545245u;
    int i, n = 0;
    char path[MAX_PATH + 64];

    CreateDirectoryA(dir, NULL);
    for (i = 0; i < 5; ++i) {
        switch (list[i].which) {
        case 0: mw_map_import_portal_demo(&m); break;
        case 1: mw_map_import_interior(&m, 0); break;
        case 2: mw_map_import_interior(&m, 1); break;
        case 3: mw_map_import_dungeon(&m, seed, 0); break;
        default: mw_map_import_dungeon(&m, seed, 1); break;
        }
        snprintf(path, sizeof(path), "%s\\%s", dir, list[i].file);
        if (mw_map_save_file(&m, path))
            n++;
    }
    return n;
}

static void do_run(void)
{
    char exe[MAX_PATH + 32], tmp[MAX_PATH + 32], dir[MAX_PATH];
    char cmd[MAX_PATH * 3];
    STARTUPINFOA si;
    PROCESS_INFORMATION pi;
    const char *use;

    snprintf(exe, sizeof(exe), "%s\\build\\motor3d.exe", g_hooks.root);
    if (GetFileAttributesA(exe) == INVALID_FILE_ATTRIBUTES) {
        MessageBoxA(g_win, "No encuentro build\\motor3d.exe.\n"
                    "Compila el motor primero (mingw32-make).",
                    "Probar en el motor", MB_OK | MB_ICONWARNING);
        return;
    }
    maps_dir(dir, sizeof(dir));
    CreateDirectoryA(dir, NULL);
    if (g_path[0] && !g_dirty) {
        use = g_path;
    } else {
        snprintf(tmp, sizeof(tmp), "%s\\__prueba__.mwmap", dir);
        if (!mw_map_save_file(&M, tmp)) {
            set_msg("No pude escribir el mapa temporal.");
            return;
        }
        use = tmp;
    }
    snprintf(cmd, sizeof(cmd), "\"%s\" --map \"%s\"", exe, use);
    memset(&si, 0, sizeof(si));
    si.cb = sizeof(si);
    if (!CreateProcessA(NULL, cmd, NULL, NULL, FALSE, 0, NULL, g_hooks.root,
                        &si, &pi)) {
        set_msg("No pude lanzar el motor.");
        return;
    }
    CloseHandle(pi.hThread);
    CloseHandle(pi.hProcess);
    set_msg("Motor lanzado con el mapa%s. Vuela con WASD, Q/E altura.",
            use == tmp ? " (copia temporal sin guardar)" : "");
}

static const char k_help[] =
    "PLANTA (izquierda)\n"
    "  V Seleccionar   R Sala   P Portal   O Objeto   (tambien en la barra)\n"
    "  Sala: arrastra un rectangulo. Seleccionar: clic y arrastra para mover;\n"
    "  los cuadros blancos cambian el tamano de la sala.\n"
    "  Portal: clic sobre la pared que comparten dos salas pegadas.\n"
    "  Objeto: clic para colocar el tipo elegido en la barra.\n"
    "  Rueda = zoom. Boton derecho (arrastrar) = desplazar. Doble clic = poner\n"
    "  la camara 3D ahi. Supr = borrar. Flechas = mover lo seleccionado.\n"
    "  G = iman a la rejilla.  F / Inicio = encuadrar todo el mapa.\n"
    "VISTA 3D (arriba a la derecha)\n"
    "  Arrastra para mirar. Rueda o W/S = avanzar/retroceder. A/D = lado.\n"
    "  Q/E = girar. El triangulo azul de la planta es la camara.\n"
    "ARCHIVO\n"
    "  Ctrl+N/O/S, Ctrl+Z/Y, Ctrl+D (duplicar), F5 = probar en el motor.\n"
    "  Archivo > Importar ejemplo carga los mapas de las demos del motor.\n"
    "  Los mapas se guardan en maps\\*.mwmap (texto) y se juegan con\n"
    "  build\\motor3d.exe --map maps\\mi_mapa.mwmap";

void edm_cmd(int id);

/* ------------------------------------------------------------------------- */
/* Comandos                                                                  */
/* ------------------------------------------------------------------------- */
static void nudge(int dxs, int dzs)
{
    double dx = dxs * (g_snap ? g_grid : 0.5);
    double dz = dzs * (g_snap ? g_grid : 0.5);

    if (g_sel_kind == SEL_NONE)
        return;
    push_undo();
    if (g_sel_kind == SEL_SECTOR) {
        mw_sector *s = &M.pw.sectors[g_sel_idx];
        int i;
        for (i = 0; i < M.ent_count; ++i)
            if (M.ents[i].x >= s->minx && M.ents[i].x <= s->maxx &&
                M.ents[i].z >= s->minz && M.ents[i].z <= s->maxz) {
                M.ents[i].x += d2f(dx);
                M.ents[i].z += d2f(dz);
            }
        s->minx += d2f(dx); s->maxx += d2f(dx);
        s->minz += d2f(dz); s->maxz += d2f(dz);
        for (i = 0; i < M.pw.portal_count; ++i) {
            mw_portal *p = &M.pw.portals[i];
            if (p->a == g_sel_idx || p->b == g_sel_idx) {
                fx du = d2f(((p->a == g_sel_idx ? p->wall_a : p->wall_b) < 2)
                            ? dz : dx);
                p->u0 += du; p->u1 += du;
            }
        }
        mw_map_fix_portals(&M);
    } else if (g_sel_kind == SEL_ENT) {
        M.ents[g_sel_idx].x += d2f(dx);
        M.ents[g_sel_idx].z += d2f(dz);
    } else {
        mw_portal *p = &M.pw.portals[g_sel_idx];
        double ul, uh, vl, vh, du = (p->wall_a < 2) ? dz : dx;
        double u0 = F2D(p->u0), u1 = F2D(p->u1);
        portal_span(&M, g_sel_idx, &ul, &uh, &vl, &vh);
        if (u0 + du < ul) du = ul - u0;
        if (u1 + du > uh) du = uh - u1;
        p->u0 = d2f(u0 + du);
        p->u1 = d2f(u1 + du);
    }
    refresh_all();
}

void edm_cmd(int id)
{
    switch (id) {
    case CM_NEW:  do_new(); break;
    case CM_OPEN: do_open(); break;
    case CM_SAVE: do_save(); break;
    case CM_SAVEAS: do_save_as(); break;
    case CM_IMP_DEMO: do_import(0); break;
    case CM_IMP_HOUSE: do_import(1); break;
    case CM_IMP_INN: do_import(2); break;
    case CM_IMP_DUN1: do_import(3); break;
    case CM_IMP_DUN2: do_import(4); break;
    case CM_EXPORT: {
        char dir[MAX_PATH];
        int n;
        maps_dir(dir, sizeof(dir));
        n = edm_export_examples(dir);
        set_msg("%d mapas de ejemplo escritos en %s", n, dir);
        break;
    }
    case CM_RUN: do_run(); break;
    case CM_PROJECTS:
        if (g_hooks.open_projects)
            g_hooks.open_projects();
        break;
    case CM_EXIT: SendMessageA(g_win, WM_CLOSE, 0, 0); break;
    case CM_UNDO: do_undo(); break;
    case CM_REDO: do_redo(); break;
    case CM_DUP: case ID_P_DUP: duplicate_selection(); break;
    case CM_DEL: case ID_P_DEL: delete_selection(); break;
    case CM_ZOOMIN: zoom_at(g_cw / 2, g_ch / 2, 1.25); break;
    case CM_ZOOMOUT: zoom_at(g_cw / 2, g_ch / 2, 0.8); break;
    case CM_FIT: fit_view(); break;
    case CM_SNAP:
        g_snap = !g_snap;
        SendMessageA(g_snapchk, BM_SETCHECK, g_snap ? BST_CHECKED
                                                    : BST_UNCHECKED, 0);
        CheckMenuItem(g_menu, CM_SNAP,
                      MF_BYCOMMAND | (g_snap ? MF_CHECKED : MF_UNCHECKED));
        set_msg("Iman a la rejilla: %s.", g_snap ? "si" : "no");
        break;
    case CM_MARKERS: case ID_P_MARKERS:
        g_markers = !g_markers;
        SendMessageA(g_markchk, BM_SETCHECK, g_markers ? BST_CHECKED
                                                       : BST_UNCHECKED, 0);
        CheckMenuItem(g_menu, CM_MARKERS,
                      MF_BYCOMMAND | (g_markers ? MF_CHECKED : MF_UNCHECKED));
        mark_view();
        break;
    case CM_TOOL_SELECT: set_tool(TOOL_SELECT); break;
    case CM_TOOL_ROOM: set_tool(TOOL_ROOM); break;
    case CM_TOOL_PORTAL: set_tool(TOOL_PORTAL); break;
    case CM_TOOL_OBJECT: set_tool(TOOL_OBJECT); break;
    case CM_CAM_START: cam_to_start(); mark_view(); break;
    case CM_VALIDATE: {
        char msg[700];
        int n = mw_map_validate(&M, msg, sizeof(msg));
        if (n == 0)
            MessageBoxA(g_win, "El mapa no tiene problemas.", "Validar mapa",
                        MB_OK | MB_ICONINFORMATION);
        else {
            char out[900];
            snprintf(out, sizeof(out), "%d problema(s):\n\n%s", n, msg);
            MessageBoxA(g_win, out, "Validar mapa", MB_OK | MB_ICONWARNING);
        }
        break;
    }
    case CM_HELP:
        MessageBoxA(g_win, k_help, "Guia rapida - Editor de mapas",
                    MB_OK | MB_ICONINFORMATION);
        break;
    case CM_ABOUT:
        MessageBoxA(g_win, "MOTOR3D - Editor de mapas\n"
                    "Formato MWMAP 1: sectores + portales + objetos.",
                    "Acerca de", MB_OK | MB_ICONINFORMATION);
        break;
    default:
        return;
    }
    if (id != CM_UNDO && id != CM_REDO)
        refresh_all();
    if (g_canvas)
        InvalidateRect(g_canvas, NULL, FALSE);
}

/* ------------------------------------------------------------------------- */
/* Ventana de la planta                                                      */
/* ------------------------------------------------------------------------- */
static LPCSTR cursor_for_handle(int h)
{
    switch (h) {
    case 0: case 4: return IDC_SIZENWSE;
    case 2: case 6: return IDC_SIZENESW;
    case 1: case 5: return IDC_SIZENS;
    default:        return IDC_SIZEWE;
    }
}

static void update_status(void)
{
    char buf[400];
    static const char *const tn[] = { "Seleccionar", "Sala", "Portal",
                                      "Objeto" };
    snprintf(buf, sizeof(buf), " %s    |    X %.1f  Z %.1f    |    %s    |    "
             "3D: %d tris", g_msg, g_mouse_in ? g_mouse_wx : g_camx,
             g_mouse_in ? g_mouse_wz : g_camz, tn[g_tool_cur], g_3d_tris);
    if (strcmp(buf, g_last_status)) {
        snprintf(g_last_status, sizeof(g_last_status), "%s", buf);
        SetWindowTextA(g_status, buf);
    }
}

static void begin_drag_common(int mx, int my)
{
    g_drag_mx = mx;
    g_drag_my = my;
    g_drag_wx = s2wx(mx);
    g_drag_wz = s2wz(my);
    g_drag_moved = 0;
    g_drag_orig = M;
}

static void on_lbutton_down(int mx, int my)
{
    int kind, idx, handle;
    double wx = s2wx(mx), wz = s2wz(my);

    SetFocus(g_canvas);
    SetCapture(g_canvas);
    begin_drag_common(mx, my);

    /* la camara se puede agarrar siempre */
    if ((mx - w2sx(g_camx)) * (mx - w2sx(g_camx)) +
        (my - w2sy(g_camz)) * (my - w2sy(g_camz)) <= 12 * 12 &&
        g_tool_cur == TOOL_SELECT) {
        g_drag = DRAG_CAM;
        set_msg("Moviendo la camara 3D.");
        return;
    }
    if (g_tool_cur == TOOL_ROOM) {
        g_drag = DRAG_ROOM;
        g_room_x0 = g_room_x1 = snapv(wx);
        g_room_z0 = g_room_z1 = snapv(wz);
        return;
    }
    if (g_tool_cur == TOOL_PORTAL) {
        g_drag = DRAG_NONE;
        place_portal_at(wx, wz);
        ReleaseCapture();
        return;
    }
    if (g_tool_cur == TOOL_OBJECT) {
        g_drag = DRAG_NONE;
        place_entity((int)SendMessageA(g_entcmb, CB_GETCURSEL, 0, 0), wx, wz);
        ReleaseCapture();
        return;
    }
    kind = hit_test(mx, my, &idx, &handle);
    select_item(kind, idx);
    g_drag = DRAG_NONE;
    if (kind == SEL_SECTOR) {
        if (handle >= 0) {
            g_drag = DRAG_RESIZE;
            g_drag_handle = handle;
        } else {
            int i;
            const mw_sector *s = &M.pw.sectors[idx];
            g_drag = DRAG_MOVE_SECTOR;
            for (i = 0; i < M.ent_count; ++i)
                g_drag_ent_in[i] = (u8)(M.ents[i].x >= s->minx &&
                                        M.ents[i].x <= s->maxx &&
                                        M.ents[i].z >= s->minz &&
                                        M.ents[i].z <= s->maxz);
        }
    } else if (kind == SEL_ENT) {
        g_drag = DRAG_MOVE_ENT;
    } else if (kind == SEL_PORTAL) {
        g_drag = DRAG_SLIDE_PORTAL;
    }
    refresh_all();
}

static void on_mouse_move(int mx, int my, WPARAM wp)
{
    double wx = s2wx(mx), wz = s2wz(my);
    g_mouse_wx = wx;
    g_mouse_wz = wz;
    g_mouse_in = 1;

    if (g_drag == DRAG_PAN) {
        g_vx = g_drag_vx - (mx - g_drag_mx) / g_scale;
        g_vz = g_drag_vz + (my - g_drag_my) / g_scale;
        InvalidateRect(g_canvas, NULL, FALSE);
        return;
    }
    if (g_drag != DRAG_NONE && (wp & MK_LBUTTON)) {
        if (!g_drag_moved && abs(mx - g_drag_mx) + abs(my - g_drag_my) < 3)
            return;
        if (g_drag == DRAG_ROOM) {
            g_room_x1 = snapv(wx);
            g_room_z1 = snapv(wz);
            g_drag_moved = 1;
        } else if (g_drag == DRAG_CAM) {
            g_camx = wx;
            g_camz = wz;
            mark_view();
            g_drag_moved = 1;
        } else {
            if (!g_drag_moved) {
                push_undo_snapshot(&g_drag_orig);
                g_drag_moved = 1;
            }
            drag_apply(wx, wz);
            panel_refresh();
            mark_view();
        }
        InvalidateRect(g_canvas, NULL, FALSE);
        return;
    }
    if (g_tool_cur == TOOL_PORTAL) {
        int a, wa, b, wb;
        fx umin, umax;
        double tol = 9.0 / g_scale;
        if (tol < 0.4) tol = 0.4;
        g_hover_portal = mw_map_wall_between(&M, d2f(wx), d2f(wz), d2f(tol),
                                             &a, &wa, &b, &wb, &umin, &umax);
        if (g_hover_portal) {
            g_hp_a = a;
            g_hp_wall = wa;
            g_hp_u0 = F2D(umin);
            g_hp_u1 = F2D(umax);
        }
    }
    InvalidateRect(g_canvas, NULL, FALSE);
}

static void on_lbutton_up(void)
{
    if (g_drag == DRAG_NONE)
        return;
    ReleaseCapture();
    if (g_drag == DRAG_ROOM) {
        double x0 = g_room_x0 < g_room_x1 ? g_room_x0 : g_room_x1;
        double x1 = g_room_x0 < g_room_x1 ? g_room_x1 : g_room_x0;
        double z0 = g_room_z0 < g_room_z1 ? g_room_z0 : g_room_z1;
        double z1 = g_room_z0 < g_room_z1 ? g_room_z1 : g_room_z0;
        g_drag = DRAG_NONE;
        if (x1 - x0 >= MIN_ROOM && z1 - z0 >= MIN_ROOM)
            create_room(x0, z0, x1, z1);
        else
            set_msg("Sala demasiado pequena: arrastra al menos %.0f x %.0f m.",
                    MIN_ROOM, MIN_ROOM);
    } else {
        g_drag = DRAG_NONE;
        refresh_all();
    }
    InvalidateRect(g_canvas, NULL, FALSE);
}

static void context_menu(int mx, int my)
{
    HMENU m = CreatePopupMenu();
    POINT pt;
    int cmd, kind, idx, handle;

    kind = hit_test(mx, my, &idx, &handle);
    if (kind != SEL_NONE && !(g_sel_kind == kind && g_sel_idx == idx)) {
        select_item(kind, idx);
        refresh_all();
    }
    AppendMenuA(m, MF_STRING | (g_sel_kind == SEL_NONE ? MF_GRAYED : 0),
                CM_DUP, "Duplicar\tCtrl+D");
    AppendMenuA(m, MF_STRING | (g_sel_kind == SEL_NONE ? MF_GRAYED : 0),
                CM_DEL, "Eliminar\tSupr");
    AppendMenuA(m, MF_SEPARATOR, 0, NULL);
    AppendMenuA(m, MF_STRING, 9001, "Poner la camara 3D aqui");
    AppendMenuA(m, MF_STRING, CM_FIT, "Encuadrar el mapa");
    pt.x = mx; pt.y = my;
    ClientToScreen(g_canvas, &pt);
    cmd = (int)TrackPopupMenu(m, TPM_RETURNCMD | TPM_RIGHTBUTTON, pt.x, pt.y, 0,
                              g_win, NULL);
    DestroyMenu(m);
    if (cmd == 9001) {
        g_camx = s2wx(mx);
        g_camz = s2wz(my);
        mark_view();
        InvalidateRect(g_canvas, NULL, FALSE);
    } else if (cmd) {
        edm_cmd(cmd);
    }
}

static LRESULT CALLBACK canvas_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_SIZE:
        g_cw = LOWORD(lp);
        g_ch = HIWORD(lp);
        return 0;
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        HDC mem = CreateCompatibleDC(dc);
        HBITMAP bmp = CreateCompatibleBitmap(dc, g_cw, g_ch);
        HGDIOBJ old = SelectObject(mem, bmp);
        draw_canvas(mem);
        BitBlt(dc, 0, 0, g_cw, g_ch, mem, 0, 0, SRCCOPY);
        SelectObject(mem, old);
        DeleteObject(bmp);
        DeleteDC(mem);
        EndPaint(hwnd, &ps);
        update_status();
        return 0;
    }
    case WM_LBUTTONDOWN:
        on_lbutton_down((short)LOWORD(lp), (short)HIWORD(lp));
        return 0;
    case WM_LBUTTONDBLCLK:
        g_camx = s2wx((short)LOWORD(lp));
        g_camz = s2wz((short)HIWORD(lp));
        mark_view();
        set_msg("Camara 3D colocada. Arrastra en la vista 3D para mirar.");
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_LBUTTONUP:
        on_lbutton_up();
        return 0;
    case WM_MOUSEMOVE: {
        TRACKMOUSEEVENT tme;
        tme.cbSize = sizeof(tme);
        tme.dwFlags = TME_LEAVE;
        tme.hwndTrack = hwnd;
        TrackMouseEvent(&tme);
        on_mouse_move((short)LOWORD(lp), (short)HIWORD(lp), wp);
        return 0;
    }
    case WM_MOUSELEAVE:
        g_mouse_in = 0;
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    case WM_RBUTTONDOWN:
    case WM_MBUTTONDOWN:
        SetFocus(hwnd);
        SetCapture(hwnd);
        g_drag = DRAG_PAN;
        g_drag_mx = (short)LOWORD(lp);
        g_drag_my = (short)HIWORD(lp);
        g_drag_vx = g_vx;
        g_drag_vz = g_vz;
        g_rbtn_x = g_drag_mx;
        g_rbtn_y = g_drag_my;
        g_rbtn_moved = 0;
        return 0;
    case WM_RBUTTONUP:
    case WM_MBUTTONUP:
        if (g_drag == DRAG_PAN) {
            int mx = (short)LOWORD(lp), my = (short)HIWORD(lp);
            g_drag = DRAG_NONE;
            ReleaseCapture();
            if (msg == WM_RBUTTONUP && abs(mx - g_rbtn_x) +
                abs(my - g_rbtn_y) < 4)
                context_menu(mx, my);
        }
        return 0;
    case WM_MOUSEWHEEL: {
        POINT pt;
        int d = (short)HIWORD(wp);
        pt.x = (short)LOWORD(lp);
        pt.y = (short)HIWORD(lp);
        ScreenToClient(hwnd, &pt);
        zoom_at(pt.x, pt.y, d > 0 ? 1.15 : 1.0 / 1.15);
        InvalidateRect(hwnd, NULL, FALSE);
        return 0;
    }
    case WM_SETCURSOR:
        if (LOWORD(lp) == HTCLIENT) {
            POINT pt;
            int kind, idx, handle;
            LPCSTR cur = IDC_ARROW;
            GetCursorPos(&pt);
            ScreenToClient(hwnd, &pt);
            if (g_drag == DRAG_PAN)
                cur = IDC_SIZEALL;
            else if (g_tool_cur != TOOL_SELECT)
                cur = IDC_CROSS;
            else {
                kind = hit_test(pt.x, pt.y, &idx, &handle);
                if (kind == SEL_SECTOR && handle >= 0)
                    cur = cursor_for_handle(handle);
                else if (kind != SEL_NONE)
                    cur = IDC_SIZEALL;
            }
            SetCursor(LoadCursorA(NULL, cur));
            return TRUE;
        }
        break;
    case WM_GETDLGCODE:
        return DLGC_WANTALLKEYS;
    case WM_KEYDOWN: {
        int ctrl = GetKeyState(VK_CONTROL) & 0x8000;
        if (ctrl)
            return 0;
        switch (wp) {
        case 'V': edm_cmd(CM_TOOL_SELECT); break;
        case 'R': edm_cmd(CM_TOOL_ROOM); break;
        case 'P': edm_cmd(CM_TOOL_PORTAL); break;
        case 'O': edm_cmd(CM_TOOL_OBJECT); break;
        case 'G': edm_cmd(CM_SNAP); break;
        case 'F': case VK_HOME: edm_cmd(CM_FIT); break;
        case VK_OEM_PLUS: case VK_ADD: edm_cmd(CM_ZOOMIN); break;
        case VK_OEM_MINUS: case VK_SUBTRACT: edm_cmd(CM_ZOOMOUT); break;
        case VK_DELETE: edm_cmd(CM_DEL); break;
        case VK_ESCAPE:
            if (g_drag == DRAG_ROOM) {
                g_drag = DRAG_NONE;
                ReleaseCapture();
            }
            g_sel_kind = SEL_NONE;
            g_sel_idx = -1;
            set_tool(TOOL_SELECT);
            refresh_all();
            break;
        case VK_LEFT:  nudge(-1, 0); break;
        case VK_RIGHT: nudge(1, 0); break;
        case VK_UP:    nudge(0, 1); break;
        case VK_DOWN:  nudge(0, -1); break;
        case 'W': case 'S': {
            double a = g_camyaw * 2.0 * PI_D / MW_TURN;
            double st = wp == 'W' ? 0.5 : -0.5;
            g_camx += sin(a) * st;
            g_camz += cos(a) * st;
            mark_view();
            InvalidateRect(hwnd, NULL, FALSE);
            break;
        }
        case 'A': case 'D': {
            double a = g_camyaw * 2.0 * PI_D / MW_TURN;
            double st = wp == 'D' ? 0.5 : -0.5;
            g_camx += cos(a) * st;
            g_camz -= sin(a) * st;
            mark_view();
            InvalidateRect(hwnd, NULL, FALSE);
            break;
        }
        case 'Q': g_camyaw = (g_camyaw - 128) & (MW_TURN - 1);
            mark_view(); InvalidateRect(hwnd, NULL, FALSE); break;
        case 'E': g_camyaw = (g_camyaw + 128) & (MW_TURN - 1);
            mark_view(); InvalidateRect(hwnd, NULL, FALSE); break;
        default: break;
        }
        return 0;
    }
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

/* ------------------------------------------------------------------------- */
/* Vista 3D                                                                  */
/* ------------------------------------------------------------------------- */
static LRESULT CALLBACK view_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_ERASEBKGND:
        return 1;
    case WM_PAINT: {
        PAINTSTRUCT ps;
        HDC dc = BeginPaint(hwnd, &ps);
        if (g_have_3d) {
            BITMAPINFO bi;
            memset(&bi, 0, sizeof(bi));
            bi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
            bi.bmiHeader.biWidth = MW_SCREEN_W;
            bi.bmiHeader.biHeight = -MW_SCREEN_H;
            bi.bmiHeader.biPlanes = 1;
            bi.bmiHeader.biBitCount = 32;
            bi.bmiHeader.biCompression = BI_RGB;
            StretchDIBits(dc, 0, 0, VIEW_W, VIEW_H, 0, 0, MW_SCREEN_W,
                          MW_SCREEN_H, g_dib, &bi, DIB_RGB_COLORS, SRCCOPY);
            if (g_3d_msg == 2) {
                RECT r = { 4, 4, VIEW_W - 4, 40 };
                SetBkMode(dc, TRANSPARENT);
                SetTextColor(dc, RGB(255, 220, 80));
                SelectObject(dc, g_font);
                DrawTextA(dc, "La camara esta fuera de las salas. Muevela "
                          "dentro (triangulo azul).", -1, &r, DT_WORDBREAK);
            }
        } else {
            RECT r = { 0, 0, VIEW_W, VIEW_H };
            HBRUSH br = CreateSolidBrush(RGB(20, 20, 24));
            FillRect(dc, &r, br);
            DeleteObject(br);
            SetBkMode(dc, TRANSPARENT);
            SetTextColor(dc, RGB(180, 180, 190));
            SelectObject(dc, g_font);
            DrawTextA(dc, "Vista 3D: dibuja una sala para verla aqui.", -1, &r,
                      DT_CENTER | DT_VCENTER | DT_SINGLELINE);
        }
        EndPaint(hwnd, &ps);
        return 0;
    }
    case WM_LBUTTONDOWN:
        SetFocus(g_canvas);
        SetCapture(hwnd);
        g_drag = DRAG_LOOK;
        g_drag_mx = (short)LOWORD(lp);
        g_drag_my = (short)HIWORD(lp);
        g_drag_cam_yaw = g_camyaw;
        g_drag_cam_pitch = g_campitch;
        return 0;
    case WM_MOUSEMOVE:
        if (g_drag == DRAG_LOOK && (wp & MK_LBUTTON)) {
            int dx = (short)LOWORD(lp) - g_drag_mx;
            int dy = (short)HIWORD(lp) - g_drag_my;
            int p = g_drag_cam_pitch - dy * 4;
            g_camyaw = (g_drag_cam_yaw + dx * 4) & (MW_TURN - 1);
            if (p < -1400) p = -1400;
            if (p > 1400) p = 1400;
            g_campitch = p;
            mark_view();
            InvalidateRect(g_canvas, NULL, FALSE);
        }
        return 0;
    case WM_LBUTTONUP:
        if (g_drag == DRAG_LOOK) {
            g_drag = DRAG_NONE;
            ReleaseCapture();
        }
        return 0;
    case WM_MOUSEWHEEL: {
        double a = g_camyaw * 2.0 * PI_D / MW_TURN;
        double st = ((short)HIWORD(wp) > 0 ? 1.0 : -1.0);
        g_camx += sin(a) * st;
        g_camz += cos(a) * st;
        mark_view();
        InvalidateRect(g_canvas, NULL, FALSE);
        return 0;
    }
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

/* ------------------------------------------------------------------------- */
/* Panel y ventana principal                                                 */
/* ------------------------------------------------------------------------- */
static LRESULT CALLBACK panel_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    if (msg == WM_COMMAND)
        return SendMessageA(g_win, WM_COMMAND, wp, lp);
    return DefWindowProcA(hwnd, msg, wp, lp);
}

static HWND mk(HWND parent, const char *cls, const char *text, DWORD style,
               DWORD ex, int x, int y, int w, int h, int id)
{
    HWND c = CreateWindowExA(ex, cls, text, WS_CHILD | WS_VISIBLE | style, x,
                             y, w, h, parent, (HMENU)(INT_PTR)id,
                             GetModuleHandleA(NULL), NULL);
    return c;
}

static BOOL CALLBACK set_font_cb(HWND h, LPARAM lp)
{
    char cls[32];
    GetClassNameA(h, cls, sizeof(cls));
    if (strncmp(cls, "MW3D_", 5) != 0)
        SendMessageA(h, WM_SETFONT, (WPARAM)lp, TRUE);
    return TRUE;
}

static void layout(void)
{
    RECT rc;
    int w, h, ph;

    if (!g_win)
        return;
    GetClientRect(g_win, &rc);
    w = rc.right;
    h = rc.bottom;
    ph = h - TB_H - ST_H;
    MoveWindow(g_canvas, 0, TB_H, w - PANEL_W, ph, TRUE);
    MoveWindow(g_panel, w - PANEL_W, TB_H, PANEL_W, ph, TRUE);
    MoveWindow(g_problems, 5, 492, PANEL_W - 10, ph - 496 > 20 ? ph - 496 : 20,
               TRUE);
    MoveWindow(g_status, 0, h - ST_H, w, ST_H, TRUE);
}

static void create_ui(void)
{
    static const struct { int id; const char *text; int w; } tb[] = {
        { CM_NEW, "Nuevo", 56 }, { CM_OPEN, "Abrir...", 66 },
        { CM_SAVE, "Guardar", 66 }
    };
    int x = 6, i;
    static const char *const tool_txt[4] = {
        "Seleccionar (V)", "Sala (R)", "Portal (P)", "Objeto (O)"
    };
    static const int tool_w[4] = { 112, 76, 82, 86 };
    static const int tool_id[4] = { CM_TOOL_SELECT, CM_TOOL_ROOM,
                                    CM_TOOL_PORTAL, CM_TOOL_OBJECT };
    HWND bar = g_win;

    for (i = 0; i < 3; ++i) {
        mk(bar, "BUTTON", tb[i].text, BS_PUSHBUTTON, 0, x, 5, tb[i].w, 27,
           tb[i].id);
        x += tb[i].w + 3;
    }
    x += 14;
    for (i = 0; i < 4; ++i) {
        g_tool[i] = mk(bar, "BUTTON", tool_txt[i],
                       BS_AUTOCHECKBOX | BS_PUSHLIKE, 0, x, 5, tool_w[i], 27,
                       tool_id[i]);
        x += tool_w[i] + 2;
    }
    g_entcmb = mk(bar, "COMBOBOX", "", CBS_DROPDOWNLIST | WS_VSCROLL, 0, x + 4,
                  6, 110, 220, ID_ENTTYPE);
    for (i = 0; i < MW_ENT_TYPES; ++i)
        SendMessageA(g_entcmb, CB_ADDSTRING, 0, (LPARAM)mw_map_ent_label(i));
    SendMessageA(g_entcmb, CB_SETCURSEL, MW_ENT_CHEST, 0);
    x += 124 + 14;
    mk(bar, "BUTTON", "Deshacer", BS_PUSHBUTTON, 0, x, 5, 70, 27, CM_UNDO);
    x += 73;
    mk(bar, "BUTTON", "Rehacer", BS_PUSHBUTTON, 0, x, 5, 66, 27, CM_REDO);
    x += 66 + 14;
    g_snapchk = mk(bar, "BUTTON", "Iman", BS_AUTOCHECKBOX, 0, x, 9, 52, 20,
                   CM_SNAP);
    SendMessageA(g_snapchk, BM_SETCHECK, BST_CHECKED, 0);
    x += 54;
    g_gridcmb = mk(bar, "COMBOBOX", "", CBS_DROPDOWNLIST | WS_VSCROLL, 0, x, 6,
                   64, 160, ID_GRIDSZ);
    SendMessageA(g_gridcmb, CB_ADDSTRING, 0, (LPARAM)"0.5 m");
    SendMessageA(g_gridcmb, CB_ADDSTRING, 0, (LPARAM)"1 m");
    SendMessageA(g_gridcmb, CB_ADDSTRING, 0, (LPARAM)"2 m");
    SendMessageA(g_gridcmb, CB_ADDSTRING, 0, (LPARAM)"4 m");
    SendMessageA(g_gridcmb, CB_SETCURSEL, 1, 0);
    x += 64 + 14;
    mk(bar, "BUTTON", "Probar (F5)", BS_PUSHBUTTON, 0, x, 5, 90, 27, CM_RUN);
    x += 93;
    mk(bar, "BUTTON", "Proyectos...", BS_PUSHBUTTON, 0, x, 5, 90, 27,
       CM_PROJECTS);

    g_canvas = mk(g_win, "MW3D_MAPED_CANVAS", "", WS_TABSTOP | WS_CLIPSIBLINGS,
                  WS_EX_CLIENTEDGE, 0, TB_H, 600, 400, 0);
    g_panel = mk(g_win, "MW3D_MAPED_PANEL", "", WS_CLIPCHILDREN, 0, 900, TB_H,
                 PANEL_W, 600, 0);
    g_status = mk(g_win, "STATIC", "", SS_LEFT | SS_CENTERIMAGE | WS_BORDER, 0,
                  0, 700, 900, ST_H, 0);

    g_view = mk(g_panel, "MW3D_MAPED_VIEW", "", 0, WS_EX_CLIENTEDGE, 5, 4,
                VIEW_W + 4, VIEW_H + 4, 0);
    g_title = mk(g_panel, "STATIC", "Mapa", SS_LEFT, 0, 5, 214, 320, 18,
                 ID_P_TITLE);
    g_info = mk(g_panel, "STATIC", "", SS_LEFT, 0, 5, 232, 320, 32, ID_P_INFO);
    g_namelbl = mk(g_panel, "STATIC", "Nombre", SS_LEFT, 0, 5, 270, 60, 18,
                   ID_P_NAMELBL);
    g_name = mk(g_panel, "EDIT", "", WS_BORDER | ES_AUTOHSCROLL,
                WS_EX_CLIENTEDGE, 66, 267, 254, 22, ID_P_NAME);
    for (i = 0; i < 6; ++i) {
        int col = i & 1, row = i >> 1;
        int lx = col ? 165 : 5, ex = col ? 238 : 78;
        int ew = col ? 82 : 82;
        g_elbl[i] = mk(g_panel, "STATIC", "", SS_LEFT, 0, lx, 270 + row * 26,
                       72, 18, 0);
        g_edit[i] = mk(g_panel, "EDIT", "", WS_BORDER | ES_AUTOHSCROLL,
                       WS_EX_CLIENTEDGE, ex, 267 + row * 26, ew, 22,
                       ID_P_E0 + i);
    }
    for (i = 0; i < 6; ++i) {
        int col = i & 1, row = i >> 1;
        int lx = col ? 165 : 5, cx = col ? 225 : 65;
        g_clbl[i] = mk(g_panel, "STATIC", "", SS_LEFT, 0, lx, 352 + row * 26,
                       58, 18, 0);
        g_combo[i] = mk(g_panel, "COMBOBOX", "", CBS_DROPDOWNLIST | WS_VSCROLL,
                        0, cx, 349 + row * 26, col ? 95 : 95, 240, ID_P_C0 + i);
    }
    g_markchk = mk(g_panel, "BUTTON", "Mostrar marcadores en la vista 3D",
                   BS_AUTOCHECKBOX, 0, 5, 300, 315, 20, ID_P_MARKERS);
    SendMessageA(g_markchk, BM_SETCHECK, BST_CHECKED, 0);
    g_btn_dup = mk(g_panel, "BUTTON", "Duplicar", BS_PUSHBUTTON, 0, 5, 432, 154,
                   26, ID_P_DUP);
    g_btn_del = mk(g_panel, "BUTTON", "Eliminar", BS_PUSHBUTTON, 0, 166, 432,
                   154, 26, ID_P_DEL);
    mk(g_panel, "STATIC", "Comprobacion del mapa:", SS_LEFT, 0, 5, 470, 320, 18,
       ID_P_PTITLE);
    g_problems = mk(g_panel, "STATIC", "", SS_LEFT, 0, 5, 492, 320, 80,
                    ID_P_PROBLEMS);

    g_font = (HFONT)GetStockObject(DEFAULT_GUI_FONT);
    EnumChildWindows(g_win, set_font_cb, (LPARAM)g_font);
    {
        LOGFONTA lf;
        GetObjectA(g_font, sizeof(lf), &lf);
        lf.lfWeight = FW_BOLD;
        g_font_bold = CreateFontIndirectA(&lf);
        SendMessageA(g_title, WM_SETFONT, (WPARAM)g_font_bold, TRUE);
    }
    set_tool(TOOL_SELECT);
}

static HMENU build_menu(void)
{
    HMENU bar = CreateMenu();
    HMENU file = CreatePopupMenu(), imp = CreatePopupMenu();
    HMENU edit = CreatePopupMenu(), view = CreatePopupMenu();
    HMENU tools = CreatePopupMenu(), help = CreatePopupMenu();

    AppendMenuA(imp, MF_STRING, CM_IMP_DEMO, "Demo de portales (escena 1)");
    AppendMenuA(imp, MF_STRING, CM_IMP_HOUSE, "Interior: casa");
    AppendMenuA(imp, MF_STRING, CM_IMP_INN, "Interior: posada");
    AppendMenuA(imp, MF_STRING, CM_IMP_DUN1, "Mazmorra: piso 1");
    AppendMenuA(imp, MF_STRING, CM_IMP_DUN2, "Mazmorra: piso 2");

    AppendMenuA(file, MF_STRING, CM_NEW, "Nuevo\tCtrl+N");
    AppendMenuA(file, MF_STRING, CM_OPEN, "Abrir...\tCtrl+O");
    AppendMenuA(file, MF_STRING, CM_SAVE, "Guardar\tCtrl+S");
    AppendMenuA(file, MF_STRING, CM_SAVEAS, "Guardar como...\tCtrl+Shift+S");
    AppendMenuA(file, MF_SEPARATOR, 0, NULL);
    AppendMenuA(file, MF_POPUP, (UINT_PTR)imp, "Importar ejemplo");
    AppendMenuA(file, MF_STRING, CM_EXPORT, "Exportar ejemplos a maps\\");
    AppendMenuA(file, MF_SEPARATOR, 0, NULL);
    AppendMenuA(file, MF_STRING, CM_RUN, "Probar en el motor\tF5");
    AppendMenuA(file, MF_STRING, CM_PROJECTS, "Editor de proyectos...");
    AppendMenuA(file, MF_SEPARATOR, 0, NULL);
    AppendMenuA(file, MF_STRING, CM_EXIT, "Salir");

    AppendMenuA(edit, MF_STRING, CM_UNDO, "Deshacer\tCtrl+Z");
    AppendMenuA(edit, MF_STRING, CM_REDO, "Rehacer\tCtrl+Y");
    AppendMenuA(edit, MF_SEPARATOR, 0, NULL);
    AppendMenuA(edit, MF_STRING, CM_DUP, "Duplicar\tCtrl+D");
    AppendMenuA(edit, MF_STRING, CM_DEL, "Eliminar\tSupr");

    AppendMenuA(view, MF_STRING, CM_ZOOMIN, "Acercar\t+");
    AppendMenuA(view, MF_STRING, CM_ZOOMOUT, "Alejar\t-");
    AppendMenuA(view, MF_STRING, CM_FIT, "Encuadrar el mapa\tF");
    AppendMenuA(view, MF_STRING | MF_CHECKED, CM_SNAP, "Iman a la rejilla\tG");
    AppendMenuA(view, MF_STRING | MF_CHECKED, CM_MARKERS,
                "Marcadores en la vista 3D");

    AppendMenuA(tools, MF_STRING, CM_TOOL_SELECT, "Seleccionar\tV");
    AppendMenuA(tools, MF_STRING, CM_TOOL_ROOM, "Dibujar sala\tR");
    AppendMenuA(tools, MF_STRING, CM_TOOL_PORTAL, "Crear portal\tP");
    AppendMenuA(tools, MF_STRING, CM_TOOL_OBJECT, "Colocar objeto\tO");
    AppendMenuA(tools, MF_SEPARATOR, 0, NULL);
    AppendMenuA(tools, MF_STRING, CM_CAM_START, "Camara 3D al inicio");
    AppendMenuA(tools, MF_STRING, CM_VALIDATE, "Validar mapa");

    AppendMenuA(help, MF_STRING, CM_HELP, "Guia rapida");
    AppendMenuA(help, MF_STRING, CM_ABOUT, "Acerca de");

    AppendMenuA(bar, MF_POPUP, (UINT_PTR)file, "Archivo");
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)edit, "Editar");
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)view, "Ver");
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)tools, "Herramientas");
    AppendMenuA(bar, MF_POPUP, (UINT_PTR)help, "Ayuda");
    return bar;
}

static LRESULT CALLBACK main_proc(HWND hwnd, UINT msg, WPARAM wp, LPARAM lp)
{
    switch (msg) {
    case WM_SIZE:
        layout();
        return 0;
    case WM_GETMINMAXINFO: {
        MINMAXINFO *mm = (MINMAXINFO *)lp;
        mm->ptMinTrackSize.x = 1180;
        mm->ptMinTrackSize.y = 720;
        return 0;
    }
    case WM_COMMAND: {
        int id = LOWORD(wp), code = HIWORD(wp);
        if (id >= ID_P_E0 && id <= ID_P_E5 && code == EN_CHANGE) {
            if (!g_suppress) {
                KillTimer(hwnd, TIMER_APPLY);
                SetTimer(hwnd, TIMER_APPLY, 400, NULL);
            }
            return 0;
        }
        if (id == ID_P_NAME && code == EN_CHANGE) {
            if (!g_suppress) {
                KillTimer(hwnd, TIMER_APPLY);
                SetTimer(hwnd, TIMER_APPLY, 400, NULL);
            }
            return 0;
        }
        if (id >= ID_P_C0 && id <= ID_P_C5 && code == CBN_SELCHANGE) {
            if (!g_suppress)
                panel_apply();
            return 0;
        }
        if (id == ID_GRIDSZ && code == CBN_SELCHANGE) {
            static const double sizes[] = { 0.5, 1, 2, 4 };
            int sel = (int)SendMessageA(g_gridcmb, CB_GETCURSEL, 0, 0);
            if (sel >= 0 && sel < 4)
                g_grid = sizes[sel];
            InvalidateRect(g_canvas, NULL, FALSE);
            SetFocus(g_canvas);
            return 0;
        }
        if (id == ID_ENTTYPE && code == CBN_SELCHANGE) {
            set_tool(TOOL_OBJECT);
            SendMessageA(g_tool[TOOL_OBJECT], BM_SETCHECK, BST_CHECKED, 0);
            SetFocus(g_canvas);
            return 0;
        }
        if (id >= 1001 && id < ID_GRIDSZ) {
            edm_cmd(id);
            if (id >= CM_TOOL_SELECT && id <= CM_TOOL_OBJECT)
                SetFocus(g_canvas);
            return 0;
        }
        if (id == ID_P_DUP || id == ID_P_DEL || id == ID_P_MARKERS) {
            edm_cmd(id);
            return 0;
        }
        return 0;
    }
    case WM_TIMER:
        if (wp == TIMER_RENDER) {
            if (g_view_dirty)
                view_render();
            update_status();
        } else if (wp == TIMER_APPLY) {
            KillTimer(hwnd, TIMER_APPLY);
            panel_apply();
        }
        return 0;
    case WM_MOUSEWHEEL: {
        POINT pt;
        HWND h;
        pt.x = (short)LOWORD(lp);
        pt.y = (short)HIWORD(lp);
        h = WindowFromPoint(pt);
        if (h == g_canvas || h == g_view)
            return SendMessageA(h, WM_MOUSEWHEEL, wp, lp);
        break;
    }
    case WM_CLOSE:
        if (!confirm_discard())
            return 0;
        DestroyWindow(hwnd);
        return 0;
    case WM_DESTROY:
        KillTimer(hwnd, TIMER_RENDER);
        KillTimer(hwnd, TIMER_APPLY);
        g_win = NULL;
        edm_window_closed();
        return 0;
    }
    return DefWindowProcA(hwnd, msg, wp, lp);
}

/* ------------------------------------------------------------------------- */
/* API publica                                                               */
/* ------------------------------------------------------------------------- */
void edm_set_hooks(const edm_hooks *hooks)
{
    g_hooks = *hooks;
}

void edm_window_opened(void)
{
    g_windows++;
}

void edm_window_closed(void)
{
    if (--g_windows <= 0)
        PostQuitMessage(0);
}

static int register_classes(void)
{
    WNDCLASSA wc;
    static int done;

    if (done)
        return 1;
    memset(&wc, 0, sizeof(wc));
    wc.hInstance = GetModuleHandleA(NULL);
    wc.hCursor = LoadCursorA(NULL, IDC_ARROW);

    wc.lpfnWndProc = main_proc;
    wc.hbrBackground = (HBRUSH)(COLOR_BTNFACE + 1);
    wc.lpszClassName = "MW3D_MAPED";
    if (!RegisterClassA(&wc))
        return 0;
    wc.lpfnWndProc = panel_proc;
    wc.lpszClassName = "MW3D_MAPED_PANEL";
    if (!RegisterClassA(&wc))
        return 0;
    wc.lpfnWndProc = view_proc;
    wc.hbrBackground = NULL;
    wc.lpszClassName = "MW3D_MAPED_VIEW";
    if (!RegisterClassA(&wc))
        return 0;
    wc.lpfnWndProc = canvas_proc;
    wc.style = CS_DBLCLKS;
    wc.lpszClassName = "MW3D_MAPED_CANVAS";
    if (!RegisterClassA(&wc))
        return 0;
    done = 1;
    return 1;
}

/* Crea la ventana y deja un mapa (nuevo o cargado) listo. */
static int create_window(int visible)
{
    RECT rc;

    SetProcessDPIAware();
    if (!register_classes())
        return 0;
    g_menu = build_menu();
    g_win = CreateWindowExA(0, "MW3D_MAPED", "MOTOR3D - Editor de mapas",
                            WS_OVERLAPPEDWINDOW | WS_CLIPCHILDREN,
                            CW_USEDEFAULT, CW_USEDEFAULT, 1300, 820, NULL,
                            g_menu, GetModuleHandleA(NULL), NULL);
    if (!g_win)
        return 0;
    edm_window_opened();
    create_ui();
    GetClientRect(g_win, &rc);
    layout();
    SetTimer(g_win, TIMER_RENDER, 40, NULL);
    if (visible) {
        ShowWindow(g_win, SW_SHOW);
        UpdateWindow(g_win);
    }
    return 1;
}

int edm_open(const char *file)
{
    char dir[MAX_PATH];

    if (g_win) {
        SetForegroundWindow(g_win);
        return 1;
    }
    if (!create_window(1))
        return 0;
    /* Deja los ejemplos listos para abrir la primera vez. */
    maps_dir(dir, sizeof(dir));
    {
        char probe[MAX_PATH + 40];
        snprintf(probe, sizeof(probe), "%s\\ejemplo_portales.mwmap", dir);
        if (GetFileAttributesA(probe) == INVALID_FILE_ATTRIBUTES)
            edm_export_examples(dir);
    }
    mw_map_new_room(&M);
    g_path[0] = '\0';
    reset_document();
    select_item(SEL_NONE, -1);
    if (file && file[0] && !load_path(file)) {
        /* sigue con el mapa nuevo */
    } else if (!file || !file[0]) {
        set_msg("Bienvenido. Archivo > Importar ejemplo carga las demos del "
                "motor; F1 = guia rapida.");
    }
    refresh_all();
    SetFocus(g_canvas);
    return 1;
}

int edm_translate(MSG *msg)
{
    int ctrl, shift;
    char cls[16];

    if (!g_win || (msg->message != WM_KEYDOWN && msg->message != WM_SYSKEYDOWN))
        return 0;
    if (GetAncestor(msg->hwnd, GA_ROOT) != g_win)
        return 0;
    ctrl = GetKeyState(VK_CONTROL) & 0x8000;
    shift = GetKeyState(VK_SHIFT) & 0x8000;
    GetClassNameA(msg->hwnd, cls, sizeof(cls));
    if (msg->wParam == VK_F5) {
        PostMessageA(g_win, WM_COMMAND, CM_RUN, 0);
        return 1;
    }
    if (msg->wParam == VK_F1) {
        PostMessageA(g_win, WM_COMMAND, CM_HELP, 0);
        return 1;
    }
    if (ctrl) {
        int in_edit = !_stricmp(cls, "Edit");
        switch (msg->wParam) {
        case 'N': PostMessageA(g_win, WM_COMMAND, CM_NEW, 0); return 1;
        case 'O': PostMessageA(g_win, WM_COMMAND, CM_OPEN, 0); return 1;
        case 'S':
            PostMessageA(g_win, WM_COMMAND, shift ? CM_SAVEAS : CM_SAVE, 0);
            return 1;
        case 'Z': if (!in_edit) { PostMessageA(g_win, WM_COMMAND, CM_UNDO, 0);
                                  return 1; } break;
        case 'Y': if (!in_edit) { PostMessageA(g_win, WM_COMMAND, CM_REDO, 0);
                                  return 1; } break;
        case 'D': if (!in_edit) { PostMessageA(g_win, WM_COMMAND, CM_DUP, 0);
                                  return 1; } break;
        }
    }
    return 0;
}

int edm_render_file(const char *map_path, const char *ppm_path, int have_cam,
                    double x, double z, int yaw, int pitch)
{
    static mw_map m;
    char err[200];
    int r;

    if (!mw_map_load_file(&m, map_path, err, sizeof(err))) {
        printf("no pude leer %s: %s\n", map_path, err);
        return 1;
    }
    if (!have_cam) {
        fx sx, sy, sz;
        s32 syaw;
        mw_map_start(&m, &sx, &sy, &sz, &syaw);
        x = F2D(sx);
        z = F2D(sz);
        yaw = syaw;
    }
    r = render_map(&m, x, z, yaw, pitch, 0);
    if (r == 1) {
        printf("el mapa no tiene salas\n");
        return 1;
    }
    if (!write_ppm_from_dib(ppm_path)) {
        printf("no pude escribir %s\n", ppm_path);
        return 1;
    }
    printf("render %s -> %s (tris=%d%s)\n", map_path, ppm_path, g_3d_tris,
           r == 2 ? ", camara fuera de las salas" : "");
    return 0;
}

#include "ed_maptest.inc"
