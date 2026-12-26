/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_pack.h - Paquete de assets MWPK.
 *
 * Un pack es un bloque de bytes en memoria (o mapeado desde un archivo) con
 * una cabecera, una tabla de entradas y los datos. Cada entrada puede estar
 * comprimida con un RLE simple. El nucleo no reserva memoria: la plataforma
 * posee el buffer y registra el pack como global para que los cargadores
 * (por ejemplo mw_model_load_file) lo consulten antes del sistema de archivos.
 */
#ifndef MW_PACK_H
#define MW_PACK_H

#include "mw_types.h"

#define MW_PACK_MAGIC       0x4B50574Du   /* "MWPK" little-endian */
#define MW_PACK_VERSION     1
#define MW_PACK_NAME_SIZE   16
#define MW_PACK_HEADER_SIZE 16
#define MW_PACK_ENTRY_SIZE  32
#define MW_PACK_MAX_ENTRIES 4096

/* Tipos de entrada (informativo; el lector no los interpreta). */
#define MW_PACK_TYPE_DATA    0
#define MW_PACK_TYPE_MODEL   1
#define MW_PACK_TYPE_TEXTURE 2
#define MW_PACK_TYPE_AUDIO   3
#define MW_PACK_TYPE_FONT    4

/* Flags de entrada (excluyentes entre si). */
#define MW_PACK_FLAG_RLE     1
#define MW_PACK_FLAG_LZSS    2

typedef struct {
    char name[MW_PACK_NAME_SIZE];
    u32  offset;      /* inicio de los datos dentro del pack */
    u32  size;        /* bytes almacenados */
    u32  raw_size;    /* bytes tras descomprimir */
    u8   type;
    u8   flags;
    u16  reserved;
} mw_pack_entry;

typedef struct {
    const u8 *data;
    u32 size;
    u16 count;
    const mw_pack_entry *entries;
} mw_pack;

/* Valida la cabecera y la tabla de entradas. Devuelve 0 si el pack esta mal. */
int mw_pack_open(mw_pack *p, const u8 *data, u32 size);

/* Busqueda exacta por nombre y busqueda por ruta (basename, sin distinguir
 * mayusculas ni la barra usada). Devuelve 0 si no existe. */
const mw_pack_entry *mw_pack_find(const mw_pack *p, const char *name);
const mw_pack_entry *mw_pack_find_path(const mw_pack *p, const char *path);

/* Descomprime una entrada en dst (capacidad cap). Devuelve los bytes escritos
 * o 0 si no cabe, esta corrupta o la entrada no es valida. No escribe mas de
 * cap bytes aunque el RLE este truncado. */
u32 mw_pack_read(const mw_pack *p, const mw_pack_entry *e, u8 *dst, u32 cap);

/* Carga un pack desde disco en storage (propiedad de la plataforma) y lo abre.
 * Devuelve 1 si el archivo cabe y es un MWPK valido. */
int mw_pack_load_file(mw_pack *p, const char *path, u8 *storage, u32 cap);

/* Pack global opcional usado por los cargadores de assets. */
void mw_pack_set_global(const mw_pack *p);
const mw_pack *mw_pack_global(void);

#endif /* MW_PACK_H */
