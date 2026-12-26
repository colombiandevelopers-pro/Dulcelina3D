/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_app_ui.c - Utilidades de HUD, botones y barras para mw_app.
 */
#include "mw_app_ui.h"
#include "mw_render.h"
#include "mw_font.h"
#include "mw_palette.h"
#include "mw_config.h"

int mw_app_ui_hit(const mw_input *in, int x, int y, int w, int h)
{
    return in->mouse_x >= x && in->mouse_x < x + w &&
           in->mouse_y >= y && in->mouse_y < y + h;
}

int mw_app_ui_hover(int mx, int my, int x, int y, int w, int h)
{
    return mx >= x && mx < x + w && my >= y && my < y + h;
}

int mw_app_ui_clicked(const mw_input *in, int x, int y, int w, int h)
{
    return (in->mouse_clicked & 1) && mw_app_ui_hit(in, x, y, w, h);
}

void mw_app_ui_button(int mx, int my, int x, int y, int w, int h,
                      const char *label, u8 color)
{
    int hot = mw_app_ui_hover(mx, my, x, y, w, h);

    mw_fb_rect(x, y, w, h, hot ? MW_PAL_GRAY(7) : MW_PAL_GRAY(3));
    mw_fb_rect(x, y, w, 1, hot ? MW_PAL_WHITE : MW_PAL_GRAY(9));
    mw_fb_rect(x, y + h - 1, w, 1, hot ? MW_PAL_WHITE : MW_PAL_GRAY(9));
    mw_font_draw(x + 4, y + 4, label, hot ? MW_PAL_WHITE : color);
}

void mw_app_ui_hud_line(int y, const char *text)
{
    int w = mw_font_width(text) + 6;
    if (w > MW_SCREEN_W)
        w = MW_SCREEN_W;
    mw_fb_rect(0, y - 1, w, 9, 0);
    mw_font_draw(4, y, text, MW_PAL_WHITE);
}

void mw_app_ui_bars(s32 hp, s32 hp_max, s32 stamina, s32 stamina_max)
{
    int hpw = (int)((s64)hp * 100 / (hp_max > 0 ? hp_max : 1));
    int stw = (int)((s64)stamina * 100 / (stamina_max > 0 ? stamina_max : 1));

    if (hpw < 0) hpw = 0;
    if (hpw > 100) hpw = 100;
    if (stw < 0) stw = 0;
    if (stw > 100) stw = 100;

    mw_fb_rect(4, 66, 102, 5, MW_PAL_GRAY(3));
    mw_fb_rect(4, 66, hpw + 2, 5, MW_PAL_RAMP(MW_HUE_RED, 11));
    mw_fb_rect(4, 72, 102, 4, MW_PAL_GRAY(3));
    mw_fb_rect(4, 72, stw + 2, 4, MW_PAL_RAMP(MW_HUE_CYAN, 11));
}
