/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_n64_rdpq.h - Backend 3D nativo Nintendo 64 usando libdragon RDPQ.
 *
 * Pipeline hardware real en RDP:
 *   - Z-buffer de 16 bits (surface_t FMT_RGBA16 320x240)
 *   - Texturas indexadas FMT_CI8 (mip 32x32 -> 1 KB en TMEM) + TLUT RGBA5551
 *   - Correccion de perspectiva (rdpq_mode_persp), Gouraud y niebla RDP
 *   - Scissor para recorte de portales y overlay HUD 8bpp por tiras en TMEM
 */
#ifndef MW_N64_RDPQ_H
#define MW_N64_RDPQ_H

#include <libdragon.h>
#include "mw_render.h"

int  mw_n64_rdpq_init(void);
void mw_n64_rdpq_register(void);
void mw_n64_rdpq_begin_frame(surface_t *disp);
void mw_n64_rdpq_draw_hud(void);
void mw_n64_rdpq_end_frame(void);

#endif /* MW_N64_RDPQ_H */
