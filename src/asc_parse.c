/* asc_parse.c — command tree, argument-spec engine, dispatch loop.
 *
 * Spec language (one string per dispatch entry):
 *   S          quoted string            N   number (optional %)
 *   I          integer ("seconds" x30)  W   bare word
 *   K          key=value token          V   vector phrase (below)
 *   C          one condition            L   condition list (and/or)
 *   G          forward phrase: N N N [up N N N]
 *   word       literal word, retail expect() prefix semantics
 *   [ ... ]    optional group           { ... }  zero or more
 *   ( a | b )  alternatives (backtracking)
 *
 * Vector phrase V, from shipped data:
 *   random
 *   N [on ground] [N] [relative|local to|toxz (S|me|closest S|N N N)]
 *   N N N [relative|local to|toxz ...]      (also relative tocam)
 *
 * Condition C, from shipped data:
 *   flag N set|clear        proc S terminated
 *   S [not] destroyed       number_of S cmp N
 *   number_of_baddies cmp N number_of_attackers cmp N
 *   framecount (<|>|& N cmp) N [seconds]
 *   rand & N cmp N          timer cmp N
 *   vel cmp N               (also attached: vel<2)
 *   distance_between (S|me|waypoint|closest S|N [on ground] N [N])
 *                    and (S|me|waypoint|N N N) cmp N
 * cmp may be attached to the number (<3, =0, <=2) or separate.
 * L joins conditions with and/or.
 *
 * Specs are derived from the shipped data signatures and spot
 * handler evidence; they describe argument consumption only.
 * Command semantics are later batches (docs/PARSERS.md).
 */
#include "asc.h"

#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* Command tree */

static char *xstrdup(const char *s)
{
    size_t n = strlen(s) + 1;
    char *p = malloc(n);
    if (p)
        memcpy(p, s, n);
    return p;
}

void asc_result_init(AscResult *res)
{
    memset(res, 0, sizeof *res);
}

AscCommand *asc_command_new(const char *keyword, unsigned handler_addr,
                            int line)
{
    AscCommand *cmd = calloc(1, sizeof *cmd);
    if (!cmd)
        return NULL;
    cmd->keyword = xstrdup(keyword);
    cmd->handler_addr = handler_addr;
    cmd->line = line;
    return cmd;
}

static void free_children(AscCommand **list, int n)
{
    int i;
    for (i = 0; i < n; i++)
        asc_command_free(list[i]);
    free(list);
}

void asc_command_free(AscCommand *cmd)
{
    int i;
    if (!cmd)
        return;
    free(cmd->keyword);
    free(cmd->terminator);
    for (i = 0; i < cmd->nargs; i++)
        free(cmd->args[i].text);
    free(cmd->args);
    free_children(cmd->children, cmd->nchildren);
    free_children(cmd->else_children, cmd->nelse);
    free(cmd);
}

void asc_result_free(AscResult *res)
{
    free_children(res->commands, res->ncommands);
    memset(res, 0, sizeof *res);
}

void asc_command_add_arg(AscCommand *cmd, AscArgKind kind,
                         const char *text, double num, int percent,
                         int has_num)
{
    AscArg *a;
    if (cmd->nargs == cmd->args_cap) {
        int cap = cmd->args_cap ? cmd->args_cap * 2 : 8;
        AscArg *grown = realloc(cmd->args, (size_t)cap * sizeof *grown);
        if (!grown)
            return;
        cmd->args = grown;
        cmd->args_cap = cap;
    }
    a = &cmd->args[cmd->nargs++];
    a->kind = kind;
    a->text = text ? xstrdup(text) : NULL;
    a->num = num;
    a->percent = percent;
    a->has_num = has_num;
}

static void add_to(AscCommand ***list, int *n, int *cap, AscCommand *cmd)
{
    if (*n == *cap) {
        int c = *cap ? *cap * 2 : 8;
        AscCommand **grown = realloc(*list, (size_t)c * sizeof *grown);
        if (!grown)
            return;
        *list = grown;
        *cap = c;
    }
    (*list)[(*n)++] = cmd;
}

void asc_command_add_child(AscCommand *cmd, AscCommand *child)
{
    add_to(&cmd->children, &cmd->nchildren, &cmd->children_cap, child);
}

void asc_command_add_else(AscCommand *cmd, AscCommand *child)
{
    add_to(&cmd->else_children, &cmd->nelse, &cmd->else_cap, child);
}

void asc_result_add(AscResult *res, AscCommand *cmd)
{
    add_to(&res->commands, &res->ncommands, &res->commands_cap, cmd);
}

static void recount_cmd(AscResult *res, AscCommand *cmd)
{
    int i;
    res->total_commands++;
    res->total_args += cmd->nargs;
    for (i = 0; i < cmd->nchildren; i++)
        recount_cmd(res, cmd->children[i]);
    for (i = 0; i < cmd->nelse; i++)
        recount_cmd(res, cmd->else_children[i]);
}

void asc_result_recount(AscResult *res)
{
    int i;
    res->total_commands = 0;
    res->total_args = 0;
    for (i = 0; i < res->ncommands; i++)
        recount_cmd(res, res->commands[i]);
}

/* ------------------------------------------------------------------ */
/* Spec engine */

typedef struct {
    AscParser *p;
    AscCommand *cmd;
    const char *spec;
    int quiet; /* inside optional/alternative: suppress errors */
} SpecCtx;

static int spec_seq(SpecCtx *ctx, const char *end_chars);

static void spec_fail(SpecCtx *ctx, const char *what)
{
    if (!ctx->quiet)
        asc_error(ctx->p->r, "%s: expected %s", ctx->cmd->keyword, what);
}

static int consume_number_arg(AscParser *p, AscCommand *cmd);
static int peek_is_word(AscReader *r, const char *word)
{
    char tok[128];
    if (!asc_peek_token(r, tok, sizeof tok))
        return 0;
    return strcmp(tok, word) == 0;
}

static int take_word(AscParser *p, AscCommand *cmd, const char *word)
{
    if (!asc_expect(p->r, word, 1))
        return 0;
    asc_command_add_arg(cmd, ASC_ARG_WORD, word, 0, 0, 0);
    return 1;
}

/* relative/local phrase tail shared by V and friends; the leading
 * relative|local word is already known to be present. */
static int consume_relative(AscParser *p, AscCommand *cmd)
{
    char tok[256];
    if (!take_word(p, cmd, "relative") && !take_word(p, cmd, "local"))
        return 0;
    if (asc_expect(p->r, "tocam", 0)) {
        take_word(p, cmd, "tocam");
        return 1;
    }
    /* toxz before to: retail expect() is a prefix match */
    if (!take_word(p, cmd, "toxz") && !take_word(p, cmd, "to")) {
        asc_error(p->r, "%s: expected to/toxz", cmd->keyword);
        return 0;
    }
    if (take_word(p, cmd, "me"))
        return 1;
    if (take_word(p, cmd, "closest")) {
        if (!asc_get_string(p->r, tok, sizeof tok))
            return 0;
        asc_command_add_arg(cmd, ASC_ARG_STRING, tok, 0, 0, 0);
        return 1;
    }
    asc_skip_space(p->r);
    if (*p->r->pos == '"') {
        if (!asc_get_string(p->r, tok, sizeof tok))
            return 0;
        asc_command_add_arg(cmd, ASC_ARG_STRING, tok, 0, 0, 0);
        return 1;
    }
    /* relative to a literal point: N N N or N on ground N */
    if (!consume_number_arg(p, cmd))
        return 0;
    if (peek_is_word(p->r, "on")) {
        take_word(p, cmd, "on");
        if (!take_word(p, cmd, "ground"))
            return 0;
        return consume_number_arg(p, cmd);
    }
    return consume_number_arg(p, cmd) && consume_number_arg(p, cmd);
    return 1;
}

static int consume_number_arg(AscParser *p, AscCommand *cmd)
{
    double v;
    int pct;
    if (!asc_get_number(p->r, &v, &pct))
        return 0;
    asc_command_add_arg(cmd, ASC_ARG_NUMBER, NULL, v, pct, 1);
    return 1;
}

static int consume_vec(AscParser *p, AscCommand *cmd)
{
    if (take_word(p, cmd, "random"))
        return 1;
    if (peek_is_word(p->r, "closest")) {
        char tok[256];
        take_word(p, cmd, "closest");
        if (!asc_get_string(p->r, tok, sizeof tok))
            return 0;
        asc_command_add_arg(cmd, ASC_ARG_STRING, tok, 0, 0, 0);
        if (!take_word(p, cmd, "to"))
            return 0;
        return take_word(p, cmd, "me");
    }
    if (peek_is_word(p->r, "radial")) {
        char tok[256];
        take_word(p, cmd, "radial");
        if (!take_word(p, cmd, "to"))
            return 0;
        if (!asc_get_string(p->r, tok, sizeof tok))
            return 0;
        asc_command_add_arg(cmd, ASC_ARG_STRING, tok, 0, 0, 0);
        if (!take_word(p, cmd, "at"))
            return 0;
        return consume_number_arg(p, cmd);
    }
    if (peek_is_word(p->r, "at")) {
        take_word(p, cmd, "at");
        if (!take_word(p, cmd, "generation") ||
            !take_word(p, cmd, "point"))
            return 0;
        if (!take_word(p, cmd, "RAND"))
            take_word(p, cmd, "rand");
        return 1;
    }
    if (!consume_number_arg(p, cmd))
        return 0;
    if (peek_is_word(p->r, "on")) {
        take_word(p, cmd, "on");
        if (!take_word(p, cmd, "ground")) {
            asc_error(p->r, "%s: expected ground", cmd->keyword);
            return 0;
        }
        if (!consume_number_arg(p, cmd))
            return 0;
    } else {
        if (!consume_number_arg(p, cmd))
            return 0;
        if (!consume_number_arg(p, cmd))
            return 0;
    }
    if (peek_is_word(p->r, "relative") || peek_is_word(p->r, "local"))
        return consume_relative(p, cmd);
    return 1;
}

static int consume_cmp_number(AscParser *p, AscCommand *cmd)
{
    /* cmp may be its own token (=, <, >, <=, >=) or attached (<3) */
    char tok[128];
    if (!asc_peek_token(p->r, tok, sizeof tok))
        return 0;
    if (tok[0] == '=' || tok[0] == '<' || tok[0] == '>') {
        size_t i = 0;
        char cmp[4];
        asc_get_token(p->r, tok, sizeof tok);
        while (tok[i] == '=' || tok[i] == '<' || tok[i] == '>')
            i++;
        if (i >= sizeof cmp)
            i = sizeof cmp - 1;
        memcpy(cmp, tok, i);
        cmp[i] = '\0';
        asc_command_add_arg(cmd, ASC_ARG_WORD, cmp, 0, 0, 0);
        if (tok[i]) { /* attached number */
            double v = strtod(tok + i, NULL);
            asc_command_add_arg(cmd, ASC_ARG_NUMBER, NULL, v, 0, 1);
            p->r->numbers++;
            return 1;
        }
        return consume_number_arg(p, cmd);
    }
    asc_error(p->r, "%s: expected comparison, found '%s'",
              cmd->keyword, tok);
    return 0;
}

static int consume_cond_atom(AscParser *p, AscCommand *cmd)
{
    char tok[256];
    if (take_word(p, cmd, "flag")) {
        if (!consume_number_arg(p, cmd))
            return 0;
        if (!take_word(p, cmd, "set") && !take_word(p, cmd, "clear")) {
            asc_error(p->r, "%s: expected set/clear", cmd->keyword);
            return 0;
        }
        return 1;
    }
    if (take_word(p, cmd, "proc")) {
        if (!asc_get_string(p->r, tok, sizeof tok))
            return 0;
        asc_command_add_arg(cmd, ASC_ARG_STRING, tok, 0, 0, 0);
        return take_word(p, cmd, "terminated");
    }
    if (asc_expect(p->r, "number_of", 0)) {
        static const char *const kinds[] = {
            "number_of_baddies", "number_of_attackers",
            "number_of_humans", "number_of_allies", "number_of", NULL
        };
        int i, with_string = 0;
        for (i = 0; kinds[i]; i++) {
            if (asc_expect(p->r, kinds[i], 1)) {
                asc_command_add_arg(cmd, ASC_ARG_WORD, kinds[i],
                                    0, 0, 0);
                with_string = strcmp(kinds[i], "number_of") == 0;
                break;
            }
        }
        if (with_string) {
            if (!asc_get_string(p->r, tok, sizeof tok))
                return 0;
            asc_command_add_arg(cmd, ASC_ARG_STRING, tok, 0, 0, 0);
        }
        return consume_cmp_number(p, cmd);
    }
    if (take_word(p, cmd, "framecount")) {
        if (asc_expect(p->r, "&", 0)) {
            take_word(p, cmd, "&");
            if (!consume_number_arg(p, cmd))
                return 0;
        }
        if (!consume_cmp_number(p, cmd))
            return 0;
        take_word(p, cmd, "seconds"); /* optional */
        return 1;
    }
    if (take_word(p, cmd, "rand")) {
        if (!take_word(p, cmd, "&"))
            return 0;
        if (!consume_number_arg(p, cmd))
            return 0;
        return consume_cmp_number(p, cmd);
    }
    if (take_word(p, cmd, "speech_ended"))
        return 1;
    if (take_word(p, cmd, "timer"))
        return consume_cmp_number(p, cmd);
    if (asc_expect(p->r, "vel", 0)) {
        /* vel<2 attached, or vel < N */
        asc_get_token(p->r, tok, sizeof tok);
        asc_command_add_arg(cmd, ASC_ARG_WORD, "vel", 0, 0, 0);
        if (tok[3]) {
            /* reparse the tail as cmp+number */
            char *tail = tok + 3;
            size_t i = 0;
            char cmp[4];
            while (tail[i] == '=' || tail[i] == '<' || tail[i] == '>')
                i++;
            memcpy(cmp, tail, i < sizeof cmp ? i : sizeof cmp - 1);
            cmp[i < sizeof cmp ? i : sizeof cmp - 1] = '\0';
            asc_command_add_arg(cmd, ASC_ARG_WORD, cmp, 0, 0, 0);
            if (tail[i]) {
                asc_command_add_arg(cmd, ASC_ARG_NUMBER, NULL,
                                    strtod(tail + i, NULL), 0, 1);
                p->r->numbers++;
                return 1;
            }
            return consume_number_arg(p, cmd);
        }
        return consume_cmp_number(p, cmd);
    }
    if (take_word(p, cmd, "distance_between")) {
        int side;
        for (side = 0; side < 2; side++) {
            if (take_word(p, cmd, "me") ||
                take_word(p, cmd, "waypoint")) {
                /* bare side */
            } else if (take_word(p, cmd, "closest")) {
                if (!asc_get_string(p->r, tok, sizeof tok))
                    return 0;
                asc_command_add_arg(cmd, ASC_ARG_STRING, tok, 0, 0, 0);
                if (take_word(p, cmd, "to")) {
                    if (!asc_get_string(p->r, tok, sizeof tok))
                        return 0;
                    asc_command_add_arg(cmd, ASC_ARG_STRING, tok,
                                        0, 0, 0);
                }
            } else {
                asc_skip_space(p->r);
                if (*p->r->pos == '"') {
                    if (!asc_get_string(p->r, tok, sizeof tok))
                        return 0;
                    asc_command_add_arg(cmd, ASC_ARG_STRING, tok, 0, 0, 0);
                } else if (!consume_vec(p, cmd)) {
                    return 0;
                }
            }
            if (side == 0 && !take_word(p, cmd, "and")) {
                asc_error(p->r, "%s: expected and", cmd->keyword);
                return 0;
            }
        }
        return consume_cmp_number(p, cmd);
    }
    /* S [not] destroyed */
    asc_skip_space(p->r);
    if (*p->r->pos == '"') {
        if (!asc_get_string(p->r, tok, sizeof tok))
            return 0;
        asc_command_add_arg(cmd, ASC_ARG_STRING, tok, 0, 0, 0);
        take_word(p, cmd, "not"); /* optional */
        if (take_word(p, cmd, "no"))
            return take_word(p, cmd, "operate");
        if (!take_word(p, cmd, "destroyed")) {
            asc_error(p->r, "%s: expected destroyed", cmd->keyword);
            return 0;
        }
        return 1;
    }
    asc_error(p->r, "%s: unrecognised condition", cmd->keyword);
    return 0;
}

static int consume_cond_list(AscParser *p, AscCommand *cmd)
{
    if (!consume_cond_atom(p, cmd))
        return 0;
    while (peek_is_word(p->r, "and") || peek_is_word(p->r, "or")) {
        char tok[16];
        asc_get_token(p->r, tok, sizeof tok);
        asc_command_add_arg(cmd, ASC_ARG_WORD, tok, 0, 0, 0);
        if (!consume_cond_atom(p, cmd))
            return 0;
    }
    return 1;
}

static void truncate_args(AscCommand *cmd, int nargs)
{
    while (cmd->nargs > nargs) {
        cmd->nargs--;
        free(cmd->args[cmd->nargs].text);
        cmd->args[cmd->nargs].text = NULL;
    }
}

/* Try a sub-spec; on failure restore reader + args. */
static int spec_try(SpecCtx *ctx, const char *sub)
{
    AscMark mark = asc_mark(ctx->p->r);
    int nargs = ctx->cmd->nargs;
    const char *saved = ctx->spec;
    int saved_quiet = ctx->quiet;
    int ok;
    ctx->spec = sub;
    ctx->quiet = 1;
    ok = spec_seq(ctx, "");
    ctx->spec = saved;
    ctx->quiet = saved_quiet;
    if (!ok) {
        asc_restore(ctx->p->r, mark);
        truncate_args(ctx->cmd, nargs);
        ctx->p->r->error[0] = '\0';
    }
    return ok;
}

static void spec_skip_space(SpecCtx *ctx)
{
    while (*ctx->spec == ' ')
        ctx->spec++;
}

/* Extract a balanced [...]/{...}/(...) group body; ctx->spec points
 * just past the opening char.  Returns malloc'd body or NULL. */
static char *spec_group_body(SpecCtx *ctx, char open, char close)
{
    const char *start = ctx->spec;
    int depth = 1;
    while (*ctx->spec) {
        if (*ctx->spec == open)
            depth++;
        else if (*ctx->spec == close && --depth == 0) {
            size_t n = (size_t)(ctx->spec - start);
            char *body = malloc(n + 1);
            if (body) {
                memcpy(body, start, n);
                body[n] = '\0';
            }
            ctx->spec++; /* past close */
            return body;
        }
        ctx->spec++;
    }
    return NULL;
}

static int spec_element(SpecCtx *ctx)
{
    AscParser *p = ctx->p;
    AscCommand *cmd = ctx->cmd;
    char tok[512];
    char c = *ctx->spec;

    if (c == '[' || c == '{') {
        char *body;
        ctx->spec++;
        body = spec_group_body(ctx, c, c == '[' ? ']' : '}');
        if (!body)
            return 0;
        if (c == '[') {
            spec_try(ctx, body);
        } else {
            while (spec_try(ctx, body))
                ;
        }
        free(body);
        return 1;
    }
    if (c == '(') {
        char *body, *alt, *saveptr = NULL;
        int ok = 0;
        ctx->spec++;
        body = spec_group_body(ctx, '(', ')');
        if (!body)
            return 0;
        {
            char *start = body, *q;
            int depth = 0;
            for (q = body; ; q++) {
                if (*q == '[' || *q == '{' || *q == '(')
                    depth++;
                else if (*q == ']' || *q == '}' || *q == ')')
                    depth--;
                if ((*q == '|' && depth == 0) || *q == '\0') {
                    int last = *q == '\0';
                    *q = '\0';
                    alt = start;
                    if (!ok)
                        ok = spec_try(ctx, alt);
                    if (last)
                        break;
                    start = q + 1;
                }
            }
            (void)saveptr;
        }
        free(body);
        if (!ok)
            spec_fail(ctx, "one of the alternatives");
        return ok;
    }
    if (c == '\'') { /* quoted literal, e.g. 'SECONDARY' */
        char word[64];
        size_t n = 0;
        ctx->spec++;
        while (*ctx->spec && *ctx->spec != '\'') {
            if (n + 1 < sizeof word)
                word[n++] = *ctx->spec;
            ctx->spec++;
        }
        if (*ctx->spec == '\'')
            ctx->spec++;
        word[n] = '\0';
        if (!take_word(p, cmd, word)) {
            spec_fail(ctx, word);
            return 0;
        }
        return 1;
    }
    ctx->spec++;
    switch (c) {
    case 'S':
        if (!asc_get_string(p->r, tok, sizeof tok)) {
            spec_fail(ctx, "string");
            return 0;
        }
        asc_command_add_arg(cmd, ASC_ARG_STRING, tok, 0, 0, 0);
        return 1;
    case 'N':
        if (!consume_number_arg(p, cmd)) {
            spec_fail(ctx, "number");
            return 0;
        }
        return 1;
    case 'I': {
        long v;
        if (!asc_get_int(p->r, &v)) {
            spec_fail(ctx, "integer");
            return 0;
        }
        asc_command_add_arg(cmd, ASC_ARG_NUMBER, NULL, (double)v, 0, 1);
        return 1;
    }
    case 'W':
        asc_skip_space(p->r);
        if (*p->r->pos == '"' || !asc_get_token(p->r, tok, sizeof tok)) {
            spec_fail(ctx, "word");
            return 0;
        }
        asc_command_add_arg(cmd, ASC_ARG_WORD, tok, 0, 0, 0);
        return 1;
    case 'K': { /* key=value */
        char *eq;
        if (!asc_get_token(p->r, tok, sizeof tok) ||
            (eq = strchr(tok, '=')) == NULL) {
            spec_fail(ctx, "key=value");
            return 0;
        }
        *eq = '\0';
        asc_command_add_arg(cmd, ASC_ARG_KEYVAL, tok,
                            strtod(eq + 1, NULL), 0, eq[1] != '\0');
        return 1;
    }
    case 'V':
        if (!consume_vec(p, cmd)) {
            spec_fail(ctx, "vector");
            return 0;
        }
        return 1;
    case 'G': { /* forward phrase */
        int i;
        for (i = 0; i < 3; i++)
            if (!consume_number_arg(p, cmd))
                return 0;
        if (take_word(p, cmd, "up")) {
            for (i = 0; i < 3; i++)
                if (!consume_number_arg(p, cmd))
                    return 0;
        }
        return 1;
    }
    case 'C':
        return consume_cond_atom(p, cmd);
    case 'L':
        return consume_cond_list(p, cmd);
    default:
        if (islower((unsigned char)c) || c == '_' ||
            (isupper((unsigned char)c) && c != 'S' && c != 'N' &&
             c != 'I' && c != 'W' && c != 'K' && c != 'V' &&
             c != 'C' && c != 'L' && c != 'G')) {
            /* literal word: [A-Za-z_0-9]+ starting at c */
            char word[64];
            size_t n = 0;
            word[n++] = c;
            while (isalpha((unsigned char)*ctx->spec) ||
                   isdigit((unsigned char)*ctx->spec) ||
                   *ctx->spec == '_') {
                if (n + 1 < sizeof word)
                    word[n++] = *ctx->spec;
                ctx->spec++;
            }
            word[n] = '\0';
            if (!take_word(p, cmd, word)) {
                spec_fail(ctx, word);
                return 0;
            }
            return 1;
        }
        spec_fail(ctx, "valid spec");
        return 0;
    }
}

static int spec_seq(SpecCtx *ctx, const char *end_chars)
{
    for (;;) {
        spec_skip_space(ctx);
        if (*ctx->spec == '\0' || strchr(end_chars, *ctx->spec))
            return 1;
        if (!spec_element(ctx))
            return 0;
    }
}

int asc_consume_spec(AscParser *p, AscCommand *cmd, const char *spec)
{
    SpecCtx ctx;
    ctx.p = p;
    ctx.cmd = cmd;
    ctx.spec = spec ? spec : "";
    ctx.quiet = 0;
    return spec_seq(&ctx, "");
}

/* ------------------------------------------------------------------ */
/* Dispatch loop */

const AscDispatch *asc_lookup(const AscDispatch *table,
                              const char *keyword)
{
    int i;
    for (i = 0; table[i].keyword; i++)
        if (strcmp(table[i].keyword, keyword) == 0)
            return &table[i];
    return NULL;
}

static int is_terminator(const char *const *terminators, const char *tok)
{
    int i;
    if (!terminators)
        return 0;
    for (i = 0; terminators[i]; i++)
        if (strcmp(terminators[i], tok) == 0)
            return 1;
    return 0;
}

int asc_parse_one(AscParser *p, const AscDispatch *table,
                  AscCommand *parent)
{
    char tok[256];
    const AscDispatch *entry;
    AscCommand *cmd;
    int line, ok;
    if (!asc_peek_token(p->r, tok, sizeof tok))
        return 0;
    entry = asc_lookup(table, tok);
    if (!entry)
        return 0;
    line = p->r->line;
    asc_get_token(p->r, tok, sizeof tok);
    cmd = asc_command_new(entry->keyword, entry->handler_addr, line);
    if (parent)
        asc_command_add_child(parent, cmd);
    else
        asc_result_add(p->res, cmd);
    if (entry->handler)
        ok = entry->handler(p, cmd, entry);
    else
        ok = asc_consume_spec(p, cmd, entry->spec);
    if (!ok) {
        p->res->errors++;
        return -1;
    }
    return 1;
}

int asc_parse_list(AscParser *p, const AscDispatch *table,
                   const char *const *terminators, AscCommand *parent,
                   char *term_out, size_t term_size)
{
    char tok[256];
    if (term_out && term_size)
        term_out[0] = '\0';
    if (++p->depth > 64) {
        asc_error(p->r, "block nesting too deep");
        p->depth--;
        return 0;
    }
    for (;;) {
        const AscDispatch *entry;
        AscCommand *cmd;
        int line, ok;
        if (!asc_peek_token(p->r, tok, sizeof tok))
            break; /* EOF */
        if (is_terminator(terminators, tok)) {
            if (term_out)
                snprintf(term_out, term_size, "%s", tok);
            break;
        }
        line = p->r->line;
        asc_get_token(p->r, tok, sizeof tok);
        entry = asc_lookup(table, tok);
        if (!entry) {
            p->res->unknown_keywords++;
            asc_error(p->r, "unknown keyword '%s'", tok);
            p->depth--;
            return 0;
        }
        cmd = asc_command_new(entry->keyword, entry->handler_addr, line);
        if (parent)
            asc_command_add_child(parent, cmd);
        else
            asc_result_add(p->res, cmd);
        if (entry->handler)
            ok = entry->handler(p, cmd, entry);
        else
            ok = asc_consume_spec(p, cmd, entry->spec);
        if (!ok) {
            p->res->errors++;
            p->depth--;
            return 0;
        }
    }
    p->depth--;
    return 1;
}
