/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_file_ps1.c - HAL de archivos sobre el sistema de archivos de la BIOS.
 *
 * Las mismas llamadas sirven para CD-ROM ("cdrom:\...") y memory card
 * ("bu00:\..."), segun la ruta que use el juego.
 */
#include "mw_file_ps1.h"

#include <psxapi.h>
#include <stdint.h>

/* Modos del open() de la BIOS. */
#define PS1_F_READ   0x0001
#define PS1_F_WRITE  0x0002

static int fd_of(mw_file *f)
{
    return (int)((uintptr_t)f->handle) - 1;
}

static int ps1_open(mw_file *f, const char *path, int mode)
{
    int fd;

    if (!f || !path)
        return 0;
    fd = open(path, (mode == MW_FILE_MODE_WRITE) ? PS1_F_WRITE : PS1_F_READ);
    if (fd < 0)
        return 0;
    /* fd 0 es valido: se guarda +1 para no confundirlo con "sin archivo". */
    f->handle = (void *)(uintptr_t)(fd + 1);
    return 1;
}

static long ps1_size(mw_file *f)
{
    int fd, cur, end;

    if (!f || !f->handle)
        return -1;
    fd = fd_of(f);
    cur = lseek(fd, 0, SEEK_CUR);
    if (cur < 0)
        return -1;
    end = lseek(fd, 0, SEEK_END);
    if (end < 0)
        return -1;
    if (lseek(fd, (uint32_t)cur, SEEK_SET) < 0)
        return -1;
    return end;
}

static int ps1_seek(mw_file *f, long offset)
{
    if (!f || !f->handle || offset < 0)
        return 0;
    return lseek(fd_of(f), (uint32_t)offset, SEEK_SET) >= 0;
}

static size_t ps1_read(mw_file *f, void *buf, size_t n)
{
    int got;

    if (!f || !f->handle || !buf)
        return 0;
    got = read(fd_of(f), buf, n);
    return (got > 0) ? (size_t)got : 0;
}

static size_t ps1_write(mw_file *f, const void *buf, size_t n)
{
    int put;

    if (!f || !f->handle || (!buf && n > 0))
        return 0;
    put = write(fd_of(f), buf, n);
    return (put > 0) ? (size_t)put : 0;
}

static void ps1_close(mw_file *f)
{
    if (!f || !f->handle)
        return;
    close(fd_of(f));
    f->handle = MW_NULL;
}

const mw_file_backend mw_file_ps1_backend = {
    ps1_open,
    ps1_size,
    ps1_seek,
    ps1_read,
    ps1_write,
    ps1_close
};
