/* asc_reader.c — tokeniser mirroring the retail parser helpers.
 * Behaviour derived from docs/ghidra-evidence/parsers.c:
 *   0x0047de80 open+load whole file (106,496-byte buffer cap)
 *   0x0047df40 reset cursor, 0x0047df70 save/restore cursor+line
 *   0x0047ed20 get_token, 0x0047e530 expect (prefix match)
 *   0x0047e230 get_string (quoted, interned in retail)
 *   0x00480200 get_int ("seconds" suffix multiplies by 30)
 * Original clean-room implementation; no decompiler output copied.
 */
#include "asc.h"

#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

void asc_reader_init(AscReader *r, const char *buf, const char *filename)
{
    memset(r, 0, sizeof *r);
    r->buf = buf;
    r->pos = buf;
    r->line_start = buf;
    r->filename = filename;
    r->line = 1;
}

void asc_error(AscReader *r, const char *fmt, ...)
{
    va_list ap;
    if (r->error[0])
        return; /* keep the first error */
    va_start(ap, fmt);
    vsnprintf(r->error, sizeof r->error, fmt, ap);
    va_end(ap);
    r->error_line = r->line;
}

void asc_skip_space(AscReader *r)
{
    for (;;) {
        char c = *r->pos;
        if (c == ' ' || c == '\t' || c == '\r') {
            r->pos++;
        } else if (c == '\n') {
            r->pos++;
            r->line++;
            r->line_start = r->pos;
        } else if (c == '#' || c == ';') {
            while (*r->pos && *r->pos != '\n')
                r->pos++;
        } else {
            return;
        }
    }
}

AscMark asc_mark(const AscReader *r)
{
    AscMark m;
    m.pos = r->pos;
    m.line_start = r->line_start;
    m.line = r->line;
    return m;
}

void asc_restore(AscReader *r, AscMark m)
{
    r->pos = m.pos;
    r->line_start = m.line_start;
    r->line = m.line;
}

int asc_at_eof(AscReader *r)
{
    asc_skip_space(r);
    return *r->pos == '\0';
}

int asc_get_token(AscReader *r, char *out, size_t out_size)
{
    size_t n = 0;
    asc_skip_space(r);
    if (*r->pos == '\0') {
        if (out_size)
            out[0] = '\0';
        return 0;
    }
    while (*r->pos && *r->pos != ' ' && *r->pos != '\t' &&
           *r->pos != '\r' && *r->pos != '\n' && *r->pos != '#' &&
           *r->pos != ';') {
        if (n + 1 < out_size)
            out[n++] = *r->pos;
        r->pos++;
    }
    if (out_size)
        out[n] = '\0';
    r->tokens++;
    return 1;
}

int asc_peek_token(AscReader *r, char *out, size_t out_size)
{
    AscMark m = asc_mark(r);
    long tokens = r->tokens;
    int ok = asc_get_token(r, out, out_size);
    asc_restore(r, m);
    r->tokens = tokens;
    return ok;
}

int asc_expect(AscReader *r, const char *word, int consume)
{
    size_t n = strlen(word);
    asc_skip_space(r);
    if (strncmp(r->pos, word, n) != 0)
        return 0;
    if (consume)
        r->pos += n;
    return 1;
}

/* Batch 32: retail find 0x0047e670 (sole caller create
 * 0x004813c0, error-recovery skip).  Raw substring scan;
 * line state is recomputed afterwards (retail leaves its
 * line counter stale — named deviation, errors only). */
int asc_find(AscReader *r, const char *word, int consume)
{
    const char *start = r->pos;
    size_t n = strlen(word);
    const char *p;
    if (n == 0)
        return 1;
    for (p = start; *p; p++) {
        if (*p == word[0] && strncmp(p, word, n) == 0) {
            r->pos = consume ? p + n : p;
            r->line = 1;
            r->line_start = r->buf;
            for (p = r->buf; p < r->pos; p++)
                if (*p == '\n') {
                    r->line++;
                    r->line_start = p + 1;
                }
            return 1;
        }
    }
    if (!consume)
        r->pos = start;
    else
        r->pos = p;
    return 0;
}

int asc_get_string(AscReader *r, char *out, size_t out_size)
{
    size_t n = 0;
    asc_skip_space(r);
    if (*r->pos != '"') {
        asc_error(r, "expected string, found '%.20s'", r->pos);
        return 0;
    }
    r->pos++;
    while (*r->pos != '"') {
        if (*r->pos == '\0' || *r->pos == '\n' || *r->pos == '\r') {
            asc_error(r, "expected closing quotes");
            return 0;
        }
        if (n + 1 < out_size)
            out[n++] = *r->pos;
        r->pos++;
    }
    r->pos++;
    if (out_size)
        out[n] = '\0';
    r->strings++;
    return 1;
}

int asc_get_number(AscReader *r, double *out, int *percent)
{
    char tmp[64];
    size_t n = 0;
    asc_skip_space(r);
    while ((*r->pos >= '0' && *r->pos <= '9') || *r->pos == '.' ||
           *r->pos == '-') {
        if (n + 1 < sizeof tmp)
            tmp[n++] = *r->pos;
        r->pos++;
    }
    if (n == 0 || (n == 1 && (tmp[0] == '-' || tmp[0] == '.'))) {
        asc_error(r, "number expected, found '%.20s'", r->pos);
        return 0;
    }
    tmp[n] = '\0';
    if (percent)
        *percent = 0;
    if (*r->pos == '%') {
        r->pos++;
        if (percent)
            *percent = 1;
    }
    *out = strtod(tmp, NULL);
    r->numbers++;
    return 1;
}

int asc_get_int(AscReader *r, long *out)
{
    double v;
    if (!asc_get_number(r, &v, NULL))
        return 0;
    *out = (long)v;
    if (asc_expect(r, "seconds", 1))
        *out *= 30; /* retail: seconds to frames at 30 fps */
    return 1;
}

/* Batch 36: retail get_float 0x0047f9e0.  Plain numbers go
 * through the same token shape as asc_get_number (optional
 * '%' reported there; here consumed).  The "rand % N" form
 * returns rand_u16() / N (integer division in retail: the
 * decompile shows (short)rand / N; ours keeps the quotient
 * as a double of that integer division).  No shipped data
 * uses the rand form in a numeric slot (checked batch 36);
 * it is implemented for completeness.  The rand source is
 * a deterministic LCG (retail table source unmodelled). */
int asc_get_float(AscReader *r, double *out)
{
    asc_skip_space(r);
    if (asc_expect(r, "rand", 0)) {
        long n;
        unsigned v;
        r->pos += 4;
        if (!asc_expect(r, "%", 1)) {
            asc_error(r, "rand %% N expected");
            return 0;
        }
        if (!asc_get_int(r, &n) || n == 0) {
            asc_error(r, "rand %% N expected");
            return 0;
        }
        if (r->rand_state == 0)
            r->rand_state = 1;
        r->rand_state = r->rand_state * 1103515245u + 12345u;
        v = (r->rand_state >> 16) & 0xffffu;
        *out = (double)((long)v / n);
        r->numbers++;
        return 1;
    }
    return asc_get_number(r, out, NULL);
}

/* Retail get_vec3 0x0047f830: three get_floats. */
int asc_get_vec3(AscReader *r, double out[3])
{
    return asc_get_float(r, &out[0]) &&
           asc_get_float(r, &out[1]) &&
           asc_get_float(r, &out[2]);
}

/* Retail get_colour 0x0047f040: three get_ints (the seconds
 * suffix multiplies, as in retail's inlined copies), each
 * truncated to a byte, packed 0xRRGGBB. */
int asc_get_colour(AscReader *r, unsigned *out)
{
    long c[3];
    int i;
    for (i = 0; i < 3; i++)
        if (!asc_get_int(r, &c[i]))
            return 0;
    *out = ((unsigned)(c[0] & 0xff) << 16) |
           ((unsigned)(c[1] & 0xff) << 8) |
           (unsigned)(c[2] & 0xff);
    return 1;
}

/* Nested include push/pop (retail push 0x0047db80). */
int asc_include_push(AscReader *r, AscIncludeStack *st,
                     const char *path)
{
    FILE *f;
    long size;
    char *buf;
    AscIncludeFrame *fr;
    if (st->depth > 3) {
        asc_error(r, "only %d nested includes (%s)",
                  ASC_INCLUDE_MAX, path);
        return 0;
    }
    f = fopen(path, "rb");
    if (!f)
        return 0;
    if (fseek(f, 0, SEEK_END) != 0 || (size = ftell(f)) < 0 ||
        fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return 0;
    }
    buf = malloc((size_t)size + 1);
    if (!buf) {
        fclose(f);
        return 0;
    }
    if (size > 0 && fread(buf, 1, (size_t)size, f) != (size_t)size) {
        free(buf);
        fclose(f);
        return 0;
    }
    fclose(f);
    buf[size] = '\0';
    /* Retail advances the parent cursor past whitespace
     * and comments before saving it. */
    asc_skip_space(r);
    fr = &st->frames[st->depth++];
    fr->buf = buf;
    fr->saved_buf = r->buf;
    fr->saved_filename = r->filename;
    fr->saved = asc_mark(r);
    r->buf = buf;
    r->pos = buf;
    r->line_start = buf;
    r->filename = path;
    r->line = 1;
    return 1;
}

int asc_include_pop(AscReader *r, AscIncludeStack *st)
{
    AscIncludeFrame *fr;
    if (st->depth <= 0)
        return 0;
    fr = &st->frames[--st->depth];
    r->buf = fr->saved_buf;
    r->filename = fr->saved_filename;
    asc_restore(r, fr->saved);
    free(fr->buf);
    fr->buf = NULL;
    return 1;
}
