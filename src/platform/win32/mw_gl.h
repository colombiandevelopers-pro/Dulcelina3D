/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_gl.h - Backend de renderizado por hardware (OpenGL) para escritorio.
 *
 * El nucleo (world/game/render) no depende de OpenGL: este backend se
 * registra en mw_render_set_backend() y recibe las mismas primitivas que el
 * rasterizador por software. El HUD se dibuja en mw_fb (8bpp) y se compone
 * como overlay con transparencia (indice MW_HUD_TRANSPARENT).
 */
#ifndef MW_GL_H
#define MW_GL_H

#include "mw_types.h"

/* hwnd: HWND de Win32 (void* para no incluir windows.h en el resto). */
int  mw_gl_init(void *hwnd, int vsync);
void mw_gl_shutdown(void);
int  mw_gl_ready(void);

/* Compone el HUD y presenta el frame (SwapBuffers). */
void mw_gl_present(void);

/* Captura el frame actual (incluye HUD) a un PPM RGB. Devuelve 1 si ok. */
int  mw_gl_screenshot(const char *path);

/* Redibuja el ultimo frame (para WM_PAINT). */
void mw_gl_redraw(void);

const char *mw_gl_renderer_name(void);
const char *mw_gl_version(void);

#endif /* MW_GL_H */
