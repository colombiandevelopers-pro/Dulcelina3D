/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_nds_gx.h - Backend 3D nativo Nintendo DS (motor GX hardware, videoGL).
 */
#ifndef MW_NDS_GX_H
#define MW_NDS_GX_H

#include "mw_render.h"

int  mw_nds_gx_init(void);
void mw_nds_gx_register(void);
void mw_nds_gx_draw_hud(void);
void mw_nds_gx_end_frame(void);

#endif /* MW_NDS_GX_H */
