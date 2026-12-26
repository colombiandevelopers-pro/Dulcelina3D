/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_ps1_ot.h - Ordering Table (OT) y arena de primitivas para PS1 GPU.
 *
 * En PlayStation 1 no existe z-buffer por hardware: las primitivas se
 * ordenan por profundidad en una tabla de cubetas (ordering table) y se
 * envian por DMA con DrawOTag(). Esta capa mantiene memoria estatica fija
 * (sin malloc) y doble buffer para evitar stalls.
 */
#ifndef MW_PS1_OT_H
#define MW_PS1_OT_H

#include "mw_types.h"

#define MW_PS1_OT_LEN      1024u       /* profundidad Z: 0 (cerca) .. 1023 (lejos) */
#define MW_PS1_PRIM_BYTES  (48u * 1024u) /* 48 KB por frame (doble buffer = 96 KB) */

typedef struct {
    u32 ot[2][MW_PS1_OT_LEN];
    u8  prims[2][MW_PS1_PRIM_BYTES];
    u8 *next;
    int buf;
    u32 prim_count;
    u32 dropped;
} mw_ps1_ot;

void  mw_ps1_ot_init(mw_ps1_ot *t);
void  mw_ps1_ot_begin(mw_ps1_ot *t);
void *mw_ps1_ot_alloc(mw_ps1_ot *t, u32 bytes, u32 z_index);
u32  *mw_ps1_ot_root(mw_ps1_ot *t);
void  mw_ps1_ot_swap(mw_ps1_ot *t);

#endif /* MW_PS1_OT_H */
