/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_ps1_ot.c - Implementacion portable de Ordering Table para PS1.
 */
#include "mw_ps1_ot.h"

#include <string.h>

#if defined(PSN00BSDK)
#  include <psxgpu.h>
#endif

void mw_ps1_ot_init(mw_ps1_ot *t)
{
    if (!t)
        return;
    memset(t, 0, sizeof(*t));
    mw_ps1_ot_begin(t);
}

void mw_ps1_ot_begin(mw_ps1_ot *t)
{
    if (!t)
        return;
#if defined(PSN00BSDK)
    ClearOTagR(t->ot[t->buf], (int)MW_PS1_OT_LEN);
#else
    memset(t->ot[t->buf], 0, sizeof(t->ot[t->buf]));
#endif
    t->next = t->prims[t->buf];
    t->prim_count = 0;
    t->dropped = 0;
}

void *mw_ps1_ot_alloc(mw_ps1_ot *t, u32 bytes, u32 z_index)
{
    u8 *p;
    u8 *end;

    if (!t || bytes == 0)
        return MW_NULL;
    if (z_index >= MW_PS1_OT_LEN)
        z_index = MW_PS1_OT_LEN - 1u;

    /* Alineacion a 4 bytes requerida por el DMA del GPU de PS1. */
    bytes = (bytes + 3u) & ~3u;
    end = t->prims[t->buf] + MW_PS1_PRIM_BYTES;
    if ((u32)(end - t->next) < bytes) {
        t->dropped++;
        return MW_NULL;
    }

    p = t->next;
    t->next += bytes;
    t->prim_count++;
#if defined(PSN00BSDK)
    {
        /* Equivalente a addPrim(ot, p) sin violar strict-aliasing. */
        u32 *ot_word = &t->ot[t->buf][z_index];
        u32 prim_word = 0;
        memcpy(&prim_word, p, sizeof(prim_word));
        prim_word = (prim_word & 0xFF000000u) | (*ot_word & 0x00FFFFFFu);
        memcpy(p, &prim_word, sizeof(prim_word));
        *ot_word = (*ot_word & 0xFF000000u) |
                   ((u32)(uintptr_t)p & 0x00FFFFFFu);
    }
#else
    (void)z_index;
#endif
    return p;
}

u32 *mw_ps1_ot_root(mw_ps1_ot *t)
{
    if (!t)
        return MW_NULL;
    return &t->ot[t->buf][MW_PS1_OT_LEN - 1u];
}

void mw_ps1_ot_swap(mw_ps1_ot *t)
{
    if (!t)
        return;
    t->buf ^= 1;
    mw_ps1_ot_begin(t);
}
