/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_arena.h - Asignador de memoria estatica (arena / bump allocator).
 *
 * Regla del motor: NADA de malloc/free durante el juego. Toda la memoria se
 * reserva al arrancar en buffers estaticos y se reparte con esta arena.
 */
#ifndef MW_ARENA_H
#define MW_ARENA_H

#include "mw_types.h"

typedef struct {
    u8 *base;
    size_t capacity;
    size_t used;
    size_t peak;
} mw_arena;

void  mw_arena_init(mw_arena *a, void *memory, size_t capacity);
void *mw_arena_alloc(mw_arena *a, size_t size, size_t align);
void  mw_arena_reset(mw_arena *a);
size_t mw_arena_used(const mw_arena *a);
size_t mw_arena_peak(const mw_arena *a);

#endif /* MW_ARENA_H */
