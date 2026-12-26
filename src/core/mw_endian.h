/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_endian.h - Deteccion de endianness y lectura little-endian.
 *
 * Politica de assets binarios:
 *   - Guardado v3, MWPK y MWTX se leen campo a campo: son portables tal cual.
 *   - MDL3 es un bloque cero-copia que se castea a structs: exige que el
 *     asset este en el endianness del host. En una plataforma big-endian
 *     (N64 es MIPS big-endian) se puede generar offline con
 *     `mw_conv.py --endian big` o convertir en sitio con
 *     `mw_model_swap_endian()`.
 */
#ifndef MW_ENDIAN_H
#define MW_ENDIAN_H

#include "mw_types.h"

#if defined(__BYTE_ORDER__) && defined(__ORDER_BIG_ENDIAN__) && \
    (__BYTE_ORDER__ == __ORDER_BIG_ENDIAN__)
#  define MW_BIG_ENDIAN 1
#else
#  define MW_LITTLE_ENDIAN 1
#endif

MW_INLINE u16 mw_bswap16(u16 v)
{
    return (u16)((v >> 8) | (v << 8));
}

MW_INLINE u32 mw_bswap32(u32 v)
{
    return ((v & 0x000000FFu) << 24) | ((v & 0x0000FF00u) << 8) |
           ((v & 0x00FF0000u) >> 8)  | ((v & 0xFF000000u) >> 24);
}

MW_INLINE u64 mw_bswap64(u64 v)
{
    return ((u64)mw_bswap32((u32)v) << 32) | (u64)mw_bswap32((u32)(v >> 32));
}

/* Lectores little-endian desde bytes: los formatos en disco son LE. */
MW_INLINE u16 mw_le16(const u8 *p)
{
    return (u16)((u16)p[0] | ((u16)p[1] << 8));
}

MW_INLINE u32 mw_le32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) |
           ((u32)p[3] << 24);
}

MW_INLINE u64 mw_le64(const u8 *p)
{
    return (u64)mw_le32(p) | ((u64)mw_le32(p + 4) << 32);
}

#endif /* MW_ENDIAN_H */
