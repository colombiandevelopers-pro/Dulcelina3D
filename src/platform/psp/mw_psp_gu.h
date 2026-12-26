/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_psp_gu.h - Backend 3D nativo PlayStation Portable (GE / sceGu + sceGum).
 */
#ifndef MW_PSP_GU_H
#define MW_PSP_GU_H

#include "mw_render.h"

#if defined(MW_PSP_USE_PSPSDK) && MW_PSP_USE_PSPSDK
int  mw_psp_gu_init(void);
void mw_psp_gu_register(void);
void mw_psp_gu_draw_hud(void);
void mw_psp_gu_present(void);
#endif

#endif /* MW_PSP_GU_H */
