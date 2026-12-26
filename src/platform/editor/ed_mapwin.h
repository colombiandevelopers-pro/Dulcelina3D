/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * ed_mapwin.h - Editor visual de mapas (sectores, portales y objetos).
 *
 * Ventana Win32 con vista de planta 2D, vista previa 3D con el rasterizador
 * del motor, deshacer/rehacer, abrir/guardar .mwmap e importacion de los
 * mapas de ejemplo del motor (portales, casa, posada, mazmorra).
 */
#ifndef ED_MAPWIN_H
#define ED_MAPWIN_H
#include <windows.h>
#include "mw_map.h"

typedef struct {
    const char *root;                    /* carpeta raiz del motor */
    void (*open_projects)(void);         /* abre el editor de proyectos */
    /* Convierte un .mwproj en mapa (mazmorra/interior). 0 + err si no se puede. */
    int (*import_project)(const char *path, mw_map *out, char *err, size_t cap);
    void (*engine_init)(void);           /* inicializa el render (idempotente) */
} edm_hooks;

void edm_set_hooks(const edm_hooks *hooks);
int  edm_open(const char *file_or_null); /* crea la ventana principal */
int  edm_translate(MSG *msg);            /* atajos globales; 1 si consumio */
void edm_window_opened(void);
void edm_window_closed(void);            /* publica WM_QUIT al cerrar la ultima */

/* Genera los mapas de ejemplo en <dir>. Devuelve cuantos escribio. */
int  edm_export_examples(const char *dir);
/* Autotest del formato, las operaciones y el render. 0 = correcto. */
int  edm_selftest(void);
/* Prueba de interfaz: ventana, raton simulado y captura BMP. 0 = correcto. */
int  edm_gui_test(const char *bmp_path);
/* Renderiza un mapa en PPM desde su punto de inicio (o la camara dada). */
int  edm_render_file(const char *map_path, const char *ppm_path,
                     int have_cam, double x, double z, int yaw, int pitch);

#endif /* ED_MAPWIN_H */
