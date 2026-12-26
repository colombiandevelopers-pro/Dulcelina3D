/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_app_map.h - Automapa de chunks para el modo streaming de mw_app.
 */
#ifndef MW_APP_MAP_H
#define MW_APP_MAP_H

#include "mw_types.h"
#include "mw_fixed.h"
#include "mw_stream.h"
#include "mw_town.h"

void mw_app_map_draw(const mw_stream *stream, fx wx, fx wz,
                     int town_ready, const mw_town *town);

#endif /* MW_APP_MAP_H */
