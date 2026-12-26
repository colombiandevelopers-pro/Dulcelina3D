/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_vk.h - Backend 3D nativo Vulkan 1.x para Win32 (carga dinamica vulkan-1.dll).
 */
#ifndef MW_VK_H
#define MW_VK_H

int         mw_vk_init(void *hwnd, int vsync);
void        mw_vk_shutdown(void);
int         mw_vk_ready(void);
const char *mw_vk_renderer_name(void);
const char *mw_vk_version(void);
void        mw_vk_present(void);
void        mw_vk_resize(void);
int         mw_vk_screenshot(const char *path);
void        mw_vk_redraw(void);

#endif /* MW_VK_H */
