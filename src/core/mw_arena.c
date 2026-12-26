/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_arena.c - Bump allocator con alineacion.
 */
#include "mw_arena.h"

void mw_arena_init(mw_arena *a, void *memory, size_t capacity)
{
    a->base = (u8 *)memory;
    a->capacity = capacity;
    a->used = 0;
    a->peak = 0;
}

void *mw_arena_alloc(mw_arena *a, size_t size, size_t align)
{
    size_t offset;
    size_t aligned;

    if (align < 1)
        align = 1;

    offset = a->used;
    aligned = (offset + (align - 1)) & ~(align - 1);

    if (aligned + size > a->capacity)
        return MW_NULL;

    a->used = aligned + size;
    if (a->used > a->peak)
        a->peak = a->used;

    return a->base + aligned;
}

void mw_arena_reset(mw_arena *a)
{
    a->used = 0;
}

size_t mw_arena_used(const mw_arena *a)
{
    return a->used;
}

size_t mw_arena_peak(const mw_arena *a)
{
    return a->peak;
}
