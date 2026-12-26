/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_pack.c - Lector de paquetes de assets MWPK.
 *
 * Formato little-endian:
 *
 *   cabecera (16 bytes)
 *     u32 magic "MWPK"
 *     u16 version
 *     u16 count
 *     u32 data_offset
 *     u32 reserved
 *
 *   entradas (32 bytes cada una)
 *     char name[16]
 *     u32  offset, size, raw_size
 *     u8   type, flags
 *     u16  reserved
 *
 *   datos, alineados a 4 bytes.
 *
 * RLE: un byte distinto de 0 es literal; 00 00 es un cero literal; 00 n v
 * repite v n veces (n entre 1 y 255). El decodificador esta acotado por la
 * capacidad del destino y comprueba que el resultado coincide con raw_size.
 */
#include "mw_pack.h"
#include "mw_file.h"

#include <string.h>

static u16 rd_u16(const u8 *p)
{
    return (u16)((u16)p[0] | ((u16)p[1] << 8));
}

static u32 rd_u32(const u8 *p)
{
    return (u32)p[0] | ((u32)p[1] << 8) | ((u32)p[2] << 16) |
           ((u32)p[3] << 24);
}

static int name_eq(const char *a, const char *b)
{
    int i;

    for (i = 0; i < MW_PACK_NAME_SIZE; ++i) {
        if (a[i] != b[i])
            return 0;
        if (a[i] == '\0')
            return 1;
    }
    return 1;
}

static int name_eq_nocase(const char *a, const char *b)
{
    int i;

    for (i = 0; i < MW_PACK_NAME_SIZE; ++i) {
        char ca = a[i];
        char cb = b[i];

        if (ca >= 'a' && ca <= 'z') ca = (char)(ca - 'a' + 'A');
        if (cb >= 'a' && cb <= 'z') cb = (char)(cb - 'a' + 'A');
        if (ca != cb)
            return 0;
        if (ca == '\0')
            return 1;
    }
    return 1;
}

static const char *base_name(const char *path)
{
    const char *base = path;
    const char *p;

    for (p = path; *p; ++p) {
        if (*p == '/' || *p == '\\')
            base = p + 1;
    }
    return base;
}

int mw_pack_open(mw_pack *p, const u8 *data, u32 size)
{
    u16 count;
    u32 i;
    u32 need;

    if (!p || !data || size < MW_PACK_HEADER_SIZE)
        return 0;
    if (rd_u32(data) != MW_PACK_MAGIC)
        return 0;
    if (rd_u16(data + 4) != MW_PACK_VERSION)
        return 0;

    count = rd_u16(data + 6);
    if (count == 0 || count > MW_PACK_MAX_ENTRIES)
        return 0;

    need = MW_PACK_HEADER_SIZE + (u32)count * MW_PACK_ENTRY_SIZE;
    if (need > size)
        return 0;

    p->data = data;
    p->size = size;
    p->count = count;
    p->entries = (const mw_pack_entry *)(const void *)(data + MW_PACK_HEADER_SIZE);

    for (i = 0; i < count; ++i) {
        const mw_pack_entry *e = &p->entries[i];
        u32 off = rd_u32((const u8 *)e + 16);
        u32 sz = rd_u32((const u8 *)e + 20);
        u32 raw = rd_u32((const u8 *)e + 24);

        if (off > size || sz > size - off)
            return 0;
        if (raw == 0 || sz == 0 || sz > raw)
            return 0;
        if ((e->flags & ~(MW_PACK_FLAG_RLE | MW_PACK_FLAG_LZSS)) != 0)
            return 0;
        if ((e->flags & MW_PACK_FLAG_RLE) &&
            (e->flags & MW_PACK_FLAG_LZSS))
            return 0;
        if (e->flags == 0 && sz != raw)
            return 0;
        if (e->name[MW_PACK_NAME_SIZE - 1] != '\0')
            return 0;
    }
    return 1;
}

const mw_pack_entry *mw_pack_find(const mw_pack *p, const char *name)
{
    u32 i;

    if (!p || !name)
        return MW_NULL;
    for (i = 0; i < p->count; ++i) {
        if (name_eq(p->entries[i].name, name))
            return &p->entries[i];
    }
    return MW_NULL;
}

const mw_pack_entry *mw_pack_find_path(const mw_pack *p, const char *path)
{
    const char *base;
    u32 i;

    if (!p || !path)
        return MW_NULL;

    base = base_name(path);
    for (i = 0; i < p->count; ++i) {
        const mw_pack_entry *e = &p->entries[i];
        if (name_eq_nocase(e->name, path) || name_eq_nocase(e->name, base))
            return e;
    }
    return MW_NULL;
}

static u32 rle_decode(const u8 *src, u32 src_size, u8 *dst, u32 cap)
{
    u32 i = 0;
    u32 o = 0;

    while (i < src_size) {
        u8 b = src[i++];

        if (b != 0) {
            if (o >= cap)
                return 0;
            dst[o++] = b;
        } else {
            u8 n;
            u8 v;

            if (i >= src_size)
                return 0;
            n = src[i++];
            if (n == 0) {
                if (o >= cap)
                    return 0;
                dst[o++] = 0;
            } else {
                if (i >= src_size)
                    return 0;
                v = src[i++];
                if (o > cap || (u32)n > cap - o)
                    return 0;
                memset(dst + o, v, n);
                o += n;
            }
        }
    }
    return o;
}

/*
 * LZSS: bandera de 8 bits seguida de 8 tokens. Bit 1 = literal (1 byte);
 * bit 0 = pareja (offset 12 bits, longitud 4 bits + 3) contra la salida ya
 * decodificada. La ventana es 4095 y la longitud 3..18.
 */
static u32 lzss_decode(const u8 *src, u32 src_size, u8 *dst, u32 cap,
                       u32 raw_size)
{
    u32 i = 0;
    u32 o = 0;
    u32 flags = 0;
    int bits = 0;

    while (i < src_size && o < raw_size) {
        if (bits == 0) {
            flags = src[i++];
            bits = 8;
        }
        if (flags & 0x80u) {
            if (i >= src_size || o >= cap)
                return 0;
            dst[o++] = src[i++];
        } else {
            u32 off, len, k;

            if (i + 1 >= src_size)
                return 0;
            off = (u32)src[i] | (((u32)src[i + 1] & 0xF0u) << 4);
            len = (u32)(src[i + 1] & 0x0Fu) + 3u;
            i += 2;

            if (off == 0 || off > o || o + len > cap || o + len > raw_size)
                return 0;
            for (k = 0; k < len; ++k)
                dst[o + k] = dst[o + k - off];
            o += len;
        }
        flags <<= 1;
        --bits;
    }
    return (o == raw_size) ? o : 0;
}

u32 mw_pack_read(const mw_pack *p, const mw_pack_entry *e, u8 *dst, u32 cap)
{
    const u8 *src;
    u32 out;

    if (!p || !e || !dst || e->raw_size > cap)
        return 0;
    if (e->offset > p->size || e->size > p->size - e->offset)
        return 0;

    src = p->data + e->offset;
    if (e->flags & MW_PACK_FLAG_RLE) {
        out = rle_decode(src, e->size, dst, cap);
    } else if (e->flags & MW_PACK_FLAG_LZSS) {
        out = lzss_decode(src, e->size, dst, cap, e->raw_size);
    } else {
        if (e->size != e->raw_size)
            return 0;
        memcpy(dst, src, e->size);
        return e->size;
    }

    if (out != e->raw_size)
        return 0;
    return out;
}

static const mw_pack *g_pack;

int mw_pack_load_file(mw_pack *p, const char *path, u8 *storage, u32 cap)
{
    mw_file f;
    long size;
    size_t n;

    if (!p || !path || !storage || cap == 0)
        return 0;

    if (!mw_file_open_read(&f, path))
        return 0;
    size = mw_file_size(&f);
    if (size <= 0 || (unsigned long)size > cap) {
        mw_file_close(&f);
        return 0;
    }
    if (!mw_file_seek(&f, 0)) {
        mw_file_close(&f);
        return 0;
    }
    n = mw_file_read(&f, storage, (size_t)size);
    mw_file_close(&f);
    if (n != (size_t)size)
        return 0;

    return mw_pack_open(p, storage, (u32)size);
}

void mw_pack_set_global(const mw_pack *p)
{
    g_pack = p;
}

const mw_pack *mw_pack_global(void)
{
    return g_pack;
}
