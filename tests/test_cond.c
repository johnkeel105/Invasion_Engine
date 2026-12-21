/* test_cond.c — condition compiler/evaluator tests.
 *
 * 1. Extract every condition expression from every shipped .mdl
 *    (wait_until, do_procedure_until, if, break_task_if, and
 *    do while/until terminators) and compile it; all must compile.
 * 2. Synthetic evaluator tests against a stub world.
 *
 * Usage: test_cond <asc-dir>
 */
#include "asc.h"
#include "vm.h"

#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static int failures;
static long cond_total, atom_total;
static long kind_counts[16];

#define CHECK(cond, msg) do { \
    if (!(cond)) { \
        printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, msg); \
        failures++; \
    } \
} while (0)

static char *read_file(const char *path)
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
    return buf;
}

static void compile_one(const AscCommand *cmd, const char *path)
{
    CondExpr e;
    char err[160];
    int i;
    cond_total++;
    if (!cond_compile_args(cmd->args, cmd->nargs, &e,
                           err, sizeof err)) {
        printf("FAIL %s:%d %s: %s\n", path, cmd->line,
               cmd->keyword, err);
        failures++;
        return;
    }
    atom_total += e.natoms;
    for (i = 0; i < e.natoms; i++)
        if (e.atoms[i].kind < 16)
            kind_counts[e.atoms[i].kind]++;
    cond_expr_free(&e);
}

static void walk_commands(AscCommand **cmds, int n, const char *path)
{
    int i;
    for (i = 0; i < n; i++) {
        AscCommand *cmd = cmds[i];
        if (strcmp(cmd->keyword, "wait_until") == 0 ||
            strcmp(cmd->keyword, "do_procedure_until") == 0 ||
            strcmp(cmd->keyword, "if") == 0 ||
            strcmp(cmd->keyword, "break_task_if") == 0)
            compile_one(cmd, path);
        if (strcmp(cmd->keyword, "do") == 0 && cmd->nchildren > 0) {
            AscCommand *term = cmd->children[cmd->nchildren - 1];
            if (strcmp(term->keyword, "while") == 0 ||
                strcmp(term->keyword, "until") == 0)
                compile_one(term, path);
        }
        walk_commands(cmd->children, cmd->nchildren, path);
        walk_commands(cmd->else_children, cmd->nelse, path);
    }
}

static void test_file(const char *path)
{
    char *buf = read_file(path);
    AscReader r;
    AscResult res;
    if (!buf) {
        printf("FAIL %s: cannot read\n", path);
        failures++;
        return;
    }
    asc_reader_init(&r, buf, path);
    asc_result_init(&res);
    if (!asc_parse_mdl(&r, &res)) {
        printf("FAIL %s:%d: parse: %s\n", path, r.error_line,
               r.error);
        failures++;
    } else {
        walk_commands(res.commands, res.ncommands, path);
    }
    asc_result_free(&res);
    free(buf);
}

static void walk_dir(const char *dir)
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
            walk_dir(path);
            continue;
        }
        dot = strrchr(e->d_name, '.');
        if (dot && strcmp(dot, ".mdl") == 0)
            test_file(path);
    }
    closedir(d);
}

/* ------------------------------------------------------------------ */
/* Synthetic evaluator tests */

typedef struct {
    unsigned flags;
    long framecount;
    long timer;
    long rand_value;
    double vel;
    int speech;
} Stub;

static int s_flag(void *ctx, int i)
{
    return (int)(((Stub *)ctx)->flags >> i) & 1;
}
static int s_proc(void *ctx, const char *name)
{
    (void)ctx;
    return strcmp(name, "done") == 0;
}
static int s_destroyed(void *ctx, const char *name)
{
    (void)ctx;
    return strcmp(name, "dead") == 0;
}
static int s_no_operate(void *ctx, const char *name)
{
    (void)ctx;
    return strcmp(name, "idle") == 0;
}
static long s_number_of(void *ctx, const char *group)
{
    (void)ctx;
    return strcmp(group, "aliens") == 0 ? 3 : 0;
}
static long s_number_kind(void *ctx, int kind)
{
    (void)ctx;
    return kind == 0 ? 12 : 1;
}
static long s_framecount(void *ctx) { return ((Stub *)ctx)->framecount; }
static long s_timer(void *ctx) { return ((Stub *)ctx)->timer; }
static long s_rand(void *ctx) { return ((Stub *)ctx)->rand_value; }
static double s_vel(void *ctx) { return ((Stub *)ctx)->vel; }
static int s_speech(void *ctx) { return ((Stub *)ctx)->speech; }
static int s_position(void *ctx, const char *name, double out[3])
{
    (void)ctx;
    if (strcmp(name, "a") == 0) {
        out[0] = 0; out[1] = 0; out[2] = 0;
        return 1;
    }
    if (strcmp(name, "b") == 0) {
        out[0] = 300; out[1] = 400; out[2] = 0;
        return 1;
    }
    return 0;
}
static int s_me(void *ctx, double out[3])
{
    (void)ctx;
    out[0] = 0; out[1] = 0; out[2] = 0;
    return 1;
}
static int s_waypoint(void *ctx, double out[3])
{
    (void)ctx;
    out[0] = 0; out[1] = 0; out[2] = 1000;
    return 1;
}
static double s_ground(void *ctx, double x, double z)
{
    (void)ctx; (void)x; (void)z;
    return -50;
}

/* Parse "wait_until <cond>" and evaluate it. */
static int eval_text(const char *cond_text, Stub *stub)
{
    char buf[512];
    AscReader r;
    AscResult res;
    CondExpr e;
    char err[160];
    VmWorld w;
    int result = -1;
    snprintf(buf, sizeof buf, "wait_until %s\n", cond_text);
    asc_reader_init(&r, buf, "synthetic");
    asc_result_init(&res);
    if (!asc_parse_mdl(&r, &res) || res.ncommands != 1) {
        printf("FAIL synthetic parse: %s (%s)\n", cond_text, r.error);
        failures++;
        asc_result_free(&res);
        return -1;
    }
    if (!cond_compile_args(res.commands[0]->args,
                           res.commands[0]->nargs, &e,
                           err, sizeof err)) {
        printf("FAIL synthetic compile: %s (%s)\n", cond_text, err);
        failures++;
        asc_result_free(&res);
        return -1;
    }
    memset(&w, 0, sizeof w);
    w.ctx = stub;
    w.flag_get = s_flag;
    w.proc_terminated = s_proc;
    w.object_destroyed = s_destroyed;
    w.object_no_operate = s_no_operate;
    w.number_of = s_number_of;
    w.number_of_kind = s_number_kind;
    w.framecount = s_framecount;
    w.timer = s_timer;
    w.rand_bits = s_rand;
    w.vel = s_vel;
    w.speech_ended = s_speech;
    w.position_of = s_position;
    w.me_position = s_me;
    w.waypoint_position = s_waypoint;
    w.ground_height = s_ground;
    result = cond_eval(&e, &w);
    cond_expr_free(&e);
    asc_result_free(&res);
    return result;
}

static void synthetic_tests(void)
{
    Stub st;
    memset(&st, 0, sizeof st);
    st.flags = (1u << 3) | (1u << 31);
    st.framecount = 900;
    st.timer = 0;
    st.rand_value = 0x55;
    st.vel = 1.5;
    st.speech = 1;

    CHECK(eval_text("flag 3 set", &st) == 1, "flag set");
    CHECK(eval_text("flag 4 set", &st) == 0, "flag unset");
    CHECK(eval_text("flag 4 clear", &st) == 1, "flag clear");
    CHECK(eval_text("flag 31 set", &st) == 1, "flag 31");
    CHECK(eval_text("proc \"done\" terminated", &st) == 1, "proc");
    CHECK(eval_text("proc \"running\" terminated", &st) == 0,
          "proc running");
    CHECK(eval_text("\"dead\" destroyed", &st) == 1, "destroyed");
    CHECK(eval_text("\"dead\" not destroyed", &st) == 0,
          "not destroyed");
    CHECK(eval_text("\"idle\" no operate", &st) == 1, "no operate");
    CHECK(eval_text("number_of \"aliens\" = 3", &st) == 1,
          "number_of eq");
    CHECK(eval_text("number_of \"aliens\" < 3", &st) == 0,
          "number_of lt");
    CHECK(eval_text("number_of_baddies <= 12", &st) == 1,
          "baddies");
    CHECK(eval_text("number_of_humans > 1", &st) == 0, "humans");
    /* 900 frames = 30 seconds at 30 fps */
    CHECK(eval_text("framecount < 31 seconds", &st) == 1,
          "framecount seconds");
    CHECK(eval_text("framecount > 30 seconds", &st) == 0,
          "framecount seconds gt");
    CHECK(eval_text("framecount & 7 = 4", &st) == 1,
          "framecount mask"); /* 900 & 7 = 4 */
    CHECK(eval_text("rand & 15 = 5", &st) == 1, "rand mask");
    CHECK(eval_text("timer = 0", &st) == 1, "timer");
    CHECK(eval_text("vel < 2", &st) == 1, "vel");
    CHECK(eval_text("vel<1", &st) == 0, "vel attached");
    CHECK(eval_text("speech_ended", &st) == 1, "speech");
    /* distance a->b is 500 (3-4-5) */
    CHECK(eval_text("distance_between \"a\" and \"b\" = 500", &st)
              == 1, "distance name-name");
    CHECK(eval_text("distance_between \"b\" and me < 600", &st)
              == 1, "distance me");
    CHECK(eval_text("distance_between \"a\" and waypoint = 1000",
                    &st) == 1, "distance waypoint");
    CHECK(eval_text("distance_between 0 on ground 0 and me < 100",
                    &st) == 1, "distance ground point");
    /* and/or chains, left to right */
    CHECK(eval_text("flag 3 set and timer = 0", &st) == 1, "and");
    CHECK(eval_text("flag 4 set or timer = 0", &st) == 1, "or");
    CHECK(eval_text("flag 4 set and timer = 0 or flag 3 set",
                    &st) == 1, "and-or chain");
    CHECK(eval_text("flag 4 set or flag 5 set", &st) == 0,
          "or false");
}

int main(int argc, char **argv)
{
    static const char *const kind_names[] = {
        "flag", "proc_terminated", "destroyed", "no_operate",
        "number_of", "number_of_kind", "framecount", "rand",
        "timer", "vel", "speech_ended", "distance"
    };
    int i;
    if (argc < 2) {
        printf("usage: test_cond <asc-dir>\n");
        return 2;
    }
    walk_dir(argv[1]);
    printf("conditions extracted: %ld, atoms: %ld\n",
           cond_total, atom_total);
    for (i = 0; i < 12; i++)
        printf("  %-16s %ld\n", kind_names[i], kind_counts[i]);
    if (cond_total == 0) {
        printf("FAIL: no conditions found\n");
        failures++;
    }
    synthetic_tests();
    printf(failures ? "test_cond: %d failures\n"
                    : "test_cond: all ok\n", failures);
    return failures ? 1 : 0;
}
