/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_file.h - HAL minima de archivos (F2 del plan de mejoras).
 *
 * El motor (core/render/world/game) no llama a stdio directamente: usa esta
 * interfaz. En escritorio/headless el backend por defecto es stdio; una
 * consola puede instalar otro backend (CD-ROM, memory card, pack en ROM)
 * sin tocar la logica de juego.
 */
#ifndef MW_FILE_H
#define MW_FILE_H

#include "mw_types.h"

typedef struct {
    void *handle;   /* lo que use el backend (FILE* en stdio) */
} mw_file;

enum {
    MW_FILE_MODE_READ = 0,
    MW_FILE_MODE_WRITE = 1
};

typedef struct {
    int    (*open)(mw_file *f, const char *path, int mode);
    long   (*size)(mw_file *f);
    int    (*seek)(mw_file *f, long offset);
    size_t (*read)(mw_file *f, void *buf, size_t n);
    size_t (*write)(mw_file *f, const void *buf, size_t n);
    void   (*close)(mw_file *f);
} mw_file_backend;

/* Backend activo. NULL restaura el de stdio. */
void mw_file_set_backend(const mw_file_backend *backend);
const mw_file_backend *mw_file_active_backend(void);

int    mw_file_open_read(mw_file *f, const char *path);
int    mw_file_open_write(mw_file *f, const char *path);
long   mw_file_size(mw_file *f);
int    mw_file_seek(mw_file *f, long offset);
size_t mw_file_read(mw_file *f, void *buf, size_t n);
size_t mw_file_write(mw_file *f, const void *buf, size_t n);
void   mw_file_close(mw_file *f);

#endif /* MW_FILE_H */
