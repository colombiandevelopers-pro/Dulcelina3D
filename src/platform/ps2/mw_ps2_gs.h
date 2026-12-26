/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_ps2_gs.h - Backend 3D nativo PlayStation 2 (GS/gsKit + DMA/GIF).
 */
#ifndef MW_PS2_GS_H
#define MW_PS2_GS_H

#include "mw_render.h"

#if defined(MW_PS2_USE_PS2SDK) && MW_PS2_USE_PS2SDK
int  mw_ps2_gs_init(void);
void mw_ps2_gs_register(void);
void mw_ps2_gs_draw_hud(void);
void mw_ps2_gs_present(void);
#endif

#endif /* MW_PS2_GS_H */
