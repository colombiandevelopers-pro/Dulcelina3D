/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
#ifndef MW_3DS_C3D_H
#define MW_3DS_C3D_H

int  mw_3ds_c3d_init(void);
void mw_3ds_c3d_register(void);
void mw_3ds_c3d_begin_frame(void);
void mw_3ds_c3d_draw_hud(void);
void mw_3ds_c3d_end_frame(void);
void mw_3ds_c3d_shutdown(void);

#endif /* MW_3DS_C3D_H */
