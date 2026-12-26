/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_gx_render.h - Backend 3D nativo compartido GameCube / Wii (libogc GX).
 */
#ifndef MW_GX_RENDER_H
#define MW_GX_RENDER_H

#include "mw_render.h"

#if (defined(MW_GC_USE_LIBOGC) && MW_GC_USE_LIBOGC) || \
    (defined(MW_WII_USE_LIBOGC) && MW_WII_USE_LIBOGC)
#  include <gccore.h>
int  mw_gx_init(GXRModeObj *rmode);
void mw_gx_register(const char *name);
void mw_gx_draw_hud(void);
void mw_gx_present(void *xfb);
#endif

#endif /* MW_GX_RENDER_H */
