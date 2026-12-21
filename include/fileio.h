/* fileio.h — whole-file read/write helpers (batch 45).
 *
 * Retail anchors (docs/INPUT.md): the 0x00448xxx cluster
 * is the game's file layer — file size 0x00448c50, read
 * into a caller buffer with a size cap 0x00448ca0, read
 * exactly N bytes 0x00448dc0, write whole file
 * 0x00448e80, read whole file into a fresh allocation
 * 0x00448f10.  Retail opens in binary mode (mode strings
 * in .data), reports "File %s not found !!" / "%s to big
 * for buffer" [sic] / "Write File error (%s)" through
 * the fatal-error path 0x0043cd20, and runs a debug
 * xcopy hook + a post-load callback under debug flags.
 * Here errors return -1/NULL instead of exiting (named
 * deviation; callers already handle missing data), and
 * the debug hooks are omitted.  Module name is ours. */
#ifndef FILEIO_H
#define FILEIO_H

#include <stdio.h>

#ifdef __cplusplus
extern "C" {
#endif

/* File size via ftell/fseek-end/restore (0x00448c50).
 * Returns -1 on error; the stream position is restored. */
long fileio_size(FILE *f);

/* Read a whole file into a caller buffer (0x00448ca0):
 * reads min(file size, cap) bytes, returns the count,
 * or -1 if the file cannot be opened.  Retail fatals
 * when the file is bigger than the buffer; ours
 * truncates to cap (deviation, see header). */
long fileio_read_into(const char *path, void *buf, long cap);

/* Read exactly n bytes from a file (0x00448dc0).
 * Returns bytes read, or -1 if it cannot be opened. */
long fileio_read_exact(const char *path, void *buf, long n);

/* Write a whole file (0x00448e80).  Returns 1 on
 * success, 0 on open/write failure (retail returns 1
 * either way after the fatal path; deviation). */
int fileio_write_all(const char *path, const void *buf,
                     long n);

/* Read a whole file into a fresh malloc'd buffer with a
 * NUL terminator appended (0x00448f10: allocates
 * size+1, stores 0 at [size]).  *size_out (if non-NULL)
 * receives the file size.  Caller frees.  NULL on
 * failure. */
char *fileio_read_all(const char *path, long *size_out);


/* fopen/fclose wrappers (0x00446ef0 / 0x00446f10):
 * retail passes straight through to the CRT. */
FILE *fileio_open(const char *path, const char *mode);
int fileio_close(FILE *f);

/* Formatted whole-file write (0x0043cf10): vsnprintf
 * into a 400-byte buffer (retail local_190), then the
 * write-whole-file path 0x00448e80.  Caller in retail
 * is the FPS meter writing fps.txt.  Returns 1 on
 * success.  Output truncates at 399 chars as retail. */
int fileio_writef(const char *path, const char *fmt, ...);

/* Debug asset copy (0x00446e90): when flag 0x02000000
 * is set retail shells out to xcopy the asset into
 * temp\ (called from the wav loader 0x00428510).
 * Ours never shells out (named deviation): returns 1
 * when the gate is set (copy would have run), else 0. */
int fileio_debug_copy(const char *path, unsigned flags);

/* global.dat exit flush (0x00447470, reached through
 * the 0x00402284 jmp thunk from d3dmain/shutdown):
 * if the pack file is open and the dirty bit (0x80 of
 * the mode word) is set, seek to offset 0 and rewrite
 * the 0xa41c-byte index header, then close either way.
 * The register/append arm 0x00447000 is dead (no
 * callers), so no pack writer is modelled; this flush
 * takes the header from the caller.  Returns 1 if the
 * header was written. */
typedef struct {
    FILE *fp;
    int dirty;
} FileioGlobal;
int fileio_global_flush(FileioGlobal *g, const void *header,
                        long header_size);

/* Config bitfield translate (0x004495c0): option
 * toggles default on (options reset 0x00449800), then
 * three saved/command-line flag words clear selected
 * toggles and set extras.  toggle[] is in retail
 * global order 0x004efb00,04,08,0c,10,14,18,1c,20;
 * the last is flags bit 7, not a default.  Extras are
 * the 0x004efaec / 0x004efa74 / 0x004efaf0 /
 * 0x004ec014 / 0x004ec010 / 0x004ba7d0 writes. */
typedef struct {
    int toggle[9];
    int extra_efaec; /* flags2 0x10 -> 1 */
    int extra_efa74; /* flags2 0x200 -> 0, else 1 */
    int extra_efaf0; /* flags2 0x20 -> 0, else 1 */
    int extra_ec014; /* flags3 0x200: bit 9 */
    int extra_ec010; /* flags3 0x200 -> 1 */
    int extra_ba7d0_clear; /* flags3 0x200 -> clear */
} FileioConfigToggles;
void fileio_config_translate(unsigned flags, unsigned flags2,
                             unsigned flags3,
                             FileioConfigToggles *out);

#ifdef __cplusplus
}
#endif
#endif /* FILEIO_H */
