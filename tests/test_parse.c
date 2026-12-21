/* test_parse.c — parse every shipped .mdl/.odl/.wdl and reconcile.
 * Usage: test_parse <asc-dir>
 * Per file: commands (recursive), args, unknown keywords, errors,
 * and whether the tokeniser reached EOF (every token consumed).
 * Exit non-zero if any file fails or has unknown keywords.
 */
#include "asc.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static int failures;
static long tot_files, tot_commands, tot_args, tot_unknown;
static long fmt_files[3], fmt_commands[3], fmt_args[3];
static const char *fmt_names[3] = { ".mdl", ".odl", ".wdl" };

static char *read_file(const char *path, long *size_out)
{
    FILE *f = fopen(path, "rb");
    long size;
    char *buf;
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    buf = malloc((size_t)size + 1);
    if (!buf || fread(buf, 1, (size_t)size, f) != (size_t)size) {
        fclose(f);
        free(buf);
        return NULL;
    }
    fclose(f);
    buf[size] = '\0';
    *size_out = size;
    return buf;
}

static void test_file(const char *path, const char *ext)
{
    long size;
    char *buf = read_file(path, &size);
    AscReader r;
    AscResult res;
    int ok, eof;
    if (!buf) {
        printf("FAIL %s: cannot read\n", path);
        failures++;
        return;
    }
    asc_reader_init(&r, buf, path);
    asc_result_init(&res);
    if (strcmp(ext, ".mdl") == 0)
        ok = asc_parse_mdl(&r, &res);
    else if (strcmp(ext, ".odl") == 0)
        ok = asc_parse_odl(&r, &res);
    else
        ok = asc_parse_wdl(&r, &res);
    eof = asc_at_eof(&r);
    asc_result_recount(&res);
    tot_files++;
    {
        int fi = strcmp(ext, ".mdl") == 0 ? 0 :
                 strcmp(ext, ".odl") == 0 ? 1 : 2;
        fmt_files[fi]++;
        fmt_commands[fi] += res.total_commands;
        fmt_args[fi] += res.total_args;
    }
    tot_commands += res.total_commands;
    tot_args += res.total_args;
    tot_unknown += res.unknown_keywords;
    if (!ok || !eof || res.unknown_keywords || res.errors) {
        printf("FAIL %s:%d: %s (commands=%ld args=%ld unknown=%ld "
               "eof=%d)\n", path, r.error_line,
               r.error[0] ? r.error : "parse error",
               res.total_commands, res.total_args,
               res.unknown_keywords, eof);
        failures++;
    } else {
        printf("ok   %s commands=%ld args=%ld\n", path,
               res.total_commands, res.total_args);
    }
    asc_result_free(&res);
    free(buf);
}

static void walk(const char *dir)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    if (!d)
        return;
    while ((e = readdir(d)) != NULL) {
        char path[1024];
        struct stat st;
        const char *dot;
        if (e->d_name[0] == '.')
            continue;
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        if (stat(path, &st) != 0)
            continue;
        if (S_ISDIR(st.st_mode)) {
            walk(path);
            continue;
        }
        dot = strrchr(e->d_name, '.');
        if (dot && (strcmp(dot, ".mdl") == 0 ||
                    strcmp(dot, ".odl") == 0 ||
                    strcmp(dot, ".wdl") == 0))
            test_file(path, dot);
    }
    closedir(d);
}

int main(int argc, char **argv)
{
    if (argc < 2) {
        fprintf(stderr, "usage: test_parse <asc-dir>\n");
        return 2;
    }
    /* asc_find (retail 0x0047e670): raw substring scan,
     * consume/restore semantics. */
    {
        AscReader r;
        const char *buf = "alpha beta\ngamma delta end";
        asc_reader_init(&r, buf, "synthetic");
        if (!asc_find(&r, "gamma", 0) ||
            strncmp(r.pos, "gamma", 5) != 0 || r.line != 2) {
            printf("FAIL asc_find match/line\n");
            failures++;
        }
        if (!asc_find(&r, "delta", 1) ||
            strncmp(r.pos, " end", 4) != 0) {
            printf("FAIL asc_find consume\n");
            failures++;
        }
        if (asc_find(&r, "omega", 0) ||
            strncmp(r.pos, " end", 4) != 0) {
            printf("FAIL asc_find miss restores\n");
            failures++;
        }
        printf("asc_find: ok\n");
    }
    /* Batch 36: get_float rand % N (0x0047f9e0),
     * get_vec3 (0x0047f830), get_colour (0x0047f040). */
    {
        AscReader r;
        double v, vec[3];
        unsigned col;
        const char *buf = "rand % 100 1.5 -2 3 255 128 0";
        asc_reader_init(&r, buf, "synthetic");
        if (!asc_get_float(&r, &v) || v < 0 || v > 655) {
            printf("FAIL asc_get_float rand\n");
            failures++;
        }
        if (!asc_get_vec3(&r, vec) || vec[0] != 1.5 ||
            vec[1] != -2 || vec[2] != 3) {
            printf("FAIL asc_get_vec3\n");
            failures++;
        }
        if (!asc_get_colour(&r, &col) || col != 0xff8000u) {
            printf("FAIL asc_get_colour\n");
            failures++;
        }
        printf("asc get_float/vec3/colour: ok\n");
    }
    walk(argv[1]);
    {
        int fi;
        for (fi = 0; fi < 3; fi++)
            printf("FORMAT %s files=%ld commands=%ld args=%ld\n",
                   fmt_names[fi], fmt_files[fi], fmt_commands[fi],
                   fmt_args[fi]);
    }
    printf("TOTAL files=%ld commands=%ld args=%ld unknown=%ld "
           "failures=%d\n", tot_files, tot_commands, tot_args,
           tot_unknown, failures);
    return failures ? 1 : 0;
}
