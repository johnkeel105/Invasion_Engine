/* fileio.c — whole-file read/write helpers (batch 45).
 * See include/fileio.h for retail anchors.  Module name
 * is ours. */
#include "fileio.h"

#include <stdarg.h>
#include <stdlib.h>
#include <string.h>

long fileio_size(FILE *f)
{
    long pos, size;
    if (!f)
        return -1;
    pos = ftell(f);
    if (pos < 0)
        return -1;
    if (fseek(f, 0, SEEK_END) != 0)
        return -1;
    size = ftell(f);
    if (fseek(f, pos, SEEK_SET) != 0)
        return -1;
    return size;
}

long fileio_read_into(const char *path, void *buf, long cap)
{
    FILE *f = fopen(path, "rb");
    long size, n;
    if (!f)
        return -1;
    size = fileio_size(f);
    if (size < 0) {
        fclose(f);
        return -1;
    }
    n = size < cap ? size : cap;
    if (n > 0 && fread(buf, 1, (size_t)n, f) != (size_t)n) {
        fclose(f);
        return -1;
    }
    fclose(f);
    return n;
}

long fileio_read_exact(const char *path, void *buf, long n)
{
    FILE *f = fopen(path, "rb");
    long got;
    if (!f)
        return -1;
    got = (long)fread(buf, 1, (size_t)n, f);
    fclose(f);
    return got;
}

int fileio_write_all(const char *path, const void *buf,
                     long n)
{
    FILE *f = fopen(path, "wb");
    if (!f)
        return 0;
    if (n > 0 && fwrite(buf, 1, (size_t)n, f) != (size_t)n) {
        fclose(f);
        return 0;
    }
    return fclose(f) == 0;
}

char *fileio_read_all(const char *path, long *size_out)
{
    FILE *f = fopen(path, "rb");
    long size;
    char *buf;
    if (!f)
        return NULL;
    size = fileio_size(f);
    if (size < 0) {
        fclose(f);
        return NULL;
    }
    buf = malloc((size_t)size + 1);
    if (!buf) {
        fclose(f);
        return NULL;
    }
    if (size > 0 &&
        fread(buf, 1, (size_t)size, f) != (size_t)size) {
        free(buf);
        fclose(f);
        return NULL;
    }
    buf[size] = '\0';
    fclose(f);
    if (size_out)
        *size_out = size;
    return buf;
}

FILE *fileio_open(const char *path, const char *mode)
{
    return fopen(path, mode);
}

int fileio_close(FILE *f)
{
    return f ? fclose(f) : EOF;
}

int fileio_writef(const char *path, const char *fmt, ...)
{
    char buf[400];
    va_list ap;
    int n;
    va_start(ap, fmt);
    n = vsnprintf(buf, sizeof buf, fmt, ap);
    va_end(ap);
    if (n < 0)
        return 0;
    if (n >= (int)sizeof buf)
        n = (int)sizeof buf - 1;
    return fileio_write_all(path, buf, n);
}

int fileio_debug_copy(const char *path, unsigned flags)
{
    (void)path; /* retail: xcopy "%s" "temp\%s" via shell */
    return (flags & 0x02000000u) != 0;
}

int fileio_global_flush(FileioGlobal *g, const void *header,
                        long header_size)
{
    int wrote = 0;
    if (!g || !g->fp)
        return 0;
    if (g->dirty && header && header_size > 0 &&
        fseek(g->fp, 0, SEEK_SET) == 0 &&
        fwrite(header, 1, (size_t)header_size, g->fp) ==
            (size_t)header_size)
        wrote = 1;
    fclose(g->fp);
    g->fp = NULL;
    g->dirty = 0;
    return wrote;
}

void fileio_config_translate(unsigned flags, unsigned flags2,
                             unsigned flags3,
                             FileioConfigToggles *out)
{
    int i;
    for (i = 0; i < 8; i++)
        out->toggle[i] = 1;
    out->toggle[8] = (int)(flags >> 7) & 1;
    if (!(flags & 0x10000u))
        out->toggle[1] = 0;
    if (!(flags & 0x20000u))
        out->toggle[2] = 0;
    if (!(flags & 0x40000u))
        out->toggle[3] = 0;
    if (!(flags & 0x1u))
        out->toggle[0] = 0;
    if (!(flags & 0x2u))
        out->toggle[4] = 0;
    if (!(flags & 0x4u))
        out->toggle[5] = 0;
    if (!(flags & 0x8u))
        out->toggle[6] = 0;
    if (!(flags & 0x10u))
        out->toggle[7] = 0;
    if (flags2 & 0x2u)
        out->toggle[1] = 0;
    if (flags2 & 0x100u)
        out->toggle[2] = 0;
    if (flags2 & 0x4u)
        out->toggle[3] = 0;
    if (flags2 & 0x1u)
        out->toggle[0] = 0;
    out->extra_efaec = (flags2 & 0x10u) != 0;
    out->extra_efa74 = !(flags2 & 0x200u);
    out->extra_efaf0 = !(flags2 & 0x20u);
    out->extra_ec014 = 0;
    out->extra_ec010 = 0;
    out->extra_ba7d0_clear = 0;
    if (flags3 & 0x200u) {
        out->extra_ec014 = (int)(flags3 >> 9) & 1;
        out->extra_ec010 = 1;
        out->extra_ba7d0_clear = 1;
    }
}
