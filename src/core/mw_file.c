/*
 * Dulcelina 3d engine (c) copyright 2026 Colombian Developers
 * Licensed under the GNU General Public License, version 2 (GPL-2.0).
 * See LICENSE for details.
 */
/*
 * mw_file.c - Backend por defecto de la HAL de archivos.
 *
 * En escritorio y MS-DOS usa stdio. En PS1 el libc de PSn00bSDK no expone
 * FILE, asi que el backend por defecto es nulo y la plataforma instala el
 * suyo (CD-ROM, memory card o pack en RAM) con mw_file_set_backend().
 */
#include "mw_file.h"
#include "mw_platform.h"

#if !MW_PLATFORM_NO_STDIO
#include <stdio.h>
#endif

#if !MW_PLATFORM_NO_STDIO

static int stdio_open(mw_file *f, const char *path, int mode)
{
    FILE *fp;

    if (!f || !path)
        return 0;
    f->handle = MW_NULL;
    fp = fopen(path, mode == MW_FILE_MODE_WRITE ? "wb" : "rb");
    if (!fp)
        return 0;
    f->handle = fp;
    return 1;
}

static long stdio_size(mw_file *f)
{
    FILE *fp;
    long cur, end;

    if (!f || !f->handle)
        return -1;
    fp = (FILE *)f->handle;
    cur = ftell(fp);
    if (cur < 0)
        return -1;
    if (fseek(fp, 0, SEEK_END) != 0)
        return -1;
    end = ftell(fp);
    if (fseek(fp, cur, SEEK_SET) != 0)
        return -1;
    return end;
}

static int stdio_seek(mw_file *f, long offset)
{
    if (!f || !f->handle)
        return 0;
    return fseek((FILE *)f->handle, offset, SEEK_SET) == 0;
}

static size_t stdio_read(mw_file *f, void *buf, size_t n)
{
    if (!f || !f->handle || !buf)
        return 0;
    return fread(buf, 1, n, (FILE *)f->handle);
}

static size_t stdio_write(mw_file *f, const void *buf, size_t n)
{
    if (!f || !f->handle || (!buf && n > 0))
        return 0;
    return fwrite(buf, 1, n, (FILE *)f->handle);
}

static void stdio_close(mw_file *f)
{
    if (!f || !f->handle)
        return;
    fclose((FILE *)f->handle);
    f->handle = MW_NULL;
}

static const mw_file_backend g_default_backend = {
    stdio_open,
    stdio_size,
    stdio_seek,
    stdio_read,
    stdio_write,
    stdio_close
};

#else /* MW_PLATFORM_PS1 */

static int null_open(mw_file *f, const char *path, int mode)
{
    (void)path;
    (void)mode;
    if (f)
        f->handle = MW_NULL;
    return 0;
}

static long null_size(mw_file *f) { (void)f; return -1; }
static int null_seek(mw_file *f, long offset) { (void)f; (void)offset; return 0; }
static size_t null_read(mw_file *f, void *buf, size_t n)
{
    (void)f; (void)buf; (void)n; return 0;
}
static size_t null_write(mw_file *f, const void *buf, size_t n)
{
    (void)f; (void)buf; (void)n; return 0;
}
static void null_close(mw_file *f) { if (f) f->handle = MW_NULL; }

static const mw_file_backend g_default_backend = {
    null_open, null_size, null_seek, null_read, null_write, null_close
};

#endif

static const mw_file_backend *g_backend;

void mw_file_set_backend(const mw_file_backend *backend)
{
    g_backend = backend;
}

const mw_file_backend *mw_file_active_backend(void)
{
    return g_backend ? g_backend : &g_default_backend;
}

int mw_file_open_read(mw_file *f, const char *path)
{
    const mw_file_backend *b = mw_file_active_backend();
    return b->open ? b->open(f, path, MW_FILE_MODE_READ) : 0;
}

int mw_file_open_write(mw_file *f, const char *path)
{
    const mw_file_backend *b = mw_file_active_backend();
    return b->open ? b->open(f, path, MW_FILE_MODE_WRITE) : 0;
}

long mw_file_size(mw_file *f)
{
    const mw_file_backend *b = mw_file_active_backend();
    return b->size ? b->size(f) : -1;
}

int mw_file_seek(mw_file *f, long offset)
{
    const mw_file_backend *b = mw_file_active_backend();
    return b->seek ? b->seek(f, offset) : 0;
}

size_t mw_file_read(mw_file *f, void *buf, size_t n)
{
    const mw_file_backend *b = mw_file_active_backend();
    return b->read ? b->read(f, buf, n) : 0;
}

size_t mw_file_write(mw_file *f, const void *buf, size_t n)
{
    const mw_file_backend *b = mw_file_active_backend();
    return b->write ? b->write(f, buf, n) : 0;
}

void mw_file_close(mw_file *f)
{
    const mw_file_backend *b = mw_file_active_backend();
    if (b->close)
        b->close(f);
}
