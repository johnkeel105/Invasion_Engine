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
