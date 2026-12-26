/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_dc_pvr.h - Backend 3D nativo Sega Dreamcast (PowerVR2 Tile Accelerator).
 *
 * Usa KallistiOS (dc/pvr.h) directamente:
 *   - Listas PVR_LIST_OP_POLY (opacos), PVR_LIST_PT_POLY (billboards alpha-key)
 *     y PVR_LIST_TR_POLY (agua y HUD 8bpp)
 *   - Texturas PAL8BPP twiddled + 3 bancos de paleta ARGB1555 (1024 entradas HW)
 *   - Correccion de perspectiva nativa (1/W) y fog table por hardware
 */
#ifndef MW_DC_PVR_H
#define MW_DC_PVR_H

#include "mw_render.h"

int  mw_dc_pvr_init(void);
void mw_dc_pvr_register(void);
void mw_dc_pvr_draw_hud(void);

#endif /* MW_DC_PVR_H */
