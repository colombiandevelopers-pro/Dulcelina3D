/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_ps1_gpu.h - Backend de render por hardware para PlayStation 1 (GPU + OT).
 *
 * Emite primitivas POLY_F3 sombreadas en plano dentro de mw_ps1_ot y las
 * envia al GPU mediante DrawOTag(). Activable compilando con -DMW_PS1_USE_GPU=1.
 */
#ifndef MW_PS1_GPU_H
#define MW_PS1_GPU_H

#include "mw_render.h"
#include "mw_ps1_ot.h"

void mw_ps1_gpu_register(mw_ps1_ot *ot);
void mw_ps1_gpu_init_gte(void);
void mw_ps1_gpu_set_vram_tex(u16 tpage, u16 clut);
void mw_ps1_gpu_upload_clut_palette(int vram_x, int vram_y);
int  mw_ps1_gpu_upload_texture(int tex_slot, int vram_x, int vram_y);
void mw_ps1_gpu_clear_vram_tex(void);
void mw_ps1_gpu_flush(void);

#endif /* MW_PS1_GPU_H */
