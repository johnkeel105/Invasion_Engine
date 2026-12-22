/* odl.c — .odl object-definition parser.
 * Retail: loader 0x00404380 (include/type top level, textual
 * include via 0x0047db80 + tokeniser include stack), type body
 * 0x00404930 dispatching table 0x004d0070 until the next type,
 * child 0x00407550 / sibling 0x00407580 recursing into the type
 * body, land 0x00405500 calling the environment reader 0x0042ce60.
 * Because include is textual, a type body can span the include
 * boundary — which is how land/sky blocks after an include are
 * dispatched.  Batch 59: asc_parse_odl_with_includes splices
 * includes in textually via the batch-46 stack (cap 4), at top
 * level and inside type/child bodies; plain asc_parse_odl still
 * records includes without inlining so per-file reconciliation
 * counts stay per file.  Module name is ours.
 */
#include "asc.h"

#include <string.h>

static int type_handler(AscParser *p, AscCommand *cmd,
                        const AscDispatch *entry);
static int child_handler(AscParser *p, AscCommand *cmd,
                         const AscDispatch *entry);
static int dynamics_handler(AscParser *p, AscCommand *cmd,
                            const AscDispatch *entry);
static int cannons_handler(AscParser *p, AscCommand *cmd,
                           const AscDispatch *entry);
static int animate_handler(AscParser *p, AscCommand *cmd,
                           const AscDispatch *entry);
static int land_handler(AscParser *p, AscCommand *cmd,
                        const AscDispatch *entry);
static int sky_handler(AscParser *p, AscCommand *cmd,
                       const AscDispatch *entry);

#define TEXFLAGS "{(transparent|alphainv|alphabright|alpha|low|" \
                 "high|nomipmap|mipmap|agponly|uncompressable)}"

const AscDispatch asc_odl_table[] = {
    { "objfile",          0x00404f00, "(lod N S|as S|S) [scale N]", NULL },
    { "sphere",           0x00405130, "{K}", NULL },
    { "hemisphere",       0x004051d0, "{K} [N]", NULL },
    { "sprite",           0x00406690, "{K} [colour K N N]", NULL },
    { "fuzzline",         0x00406470, "{K}", NULL },
    { "polyline",         0x00406580, "N N N [K] [K]", NULL }, /* not in data */
    { "scale",            0x004067d0, "N", NULL },   /* type line: rage letters only */
    { "drawtype",         0x00404d30,
      "{(reflective|viewh|double|sided|semiinv|semi|self|illuminating|"
      "transparent|flipx|flipz|gun_base)}", NULL },
    { "texture",          0x004067f0, "S " TEXFLAGS, NULL },
    { "group",            0x00406870, "S", NULL },
    { "subgroup",         0x00406990, "S", NULL },
    { "dynamics",         0x00406a70, "S", dynamics_handler },
    { "operate",          0x004074a0, "S [N N N]", NULL },
    { "oncollision",      0x004074f0, "S", NULL },
    { "hitpoints",        0x00407530, "N", NULL },
    { "child",            0x00407550, "S", child_handler },
    { "sibling",          0x00407580, "S", child_handler },
    { "position",         0x004075b0, "V [forward G]", NULL },
    { "cannons",          0x004052a0, "", cannons_handler },
    { "lamplight",        0x00406210, "N N N N N N N", NULL },
    { "colourfade",       0x00407390, "speed N", NULL },
    { "smoke",            0x00407210,
      "N N N rate N frames N size N colour N N N [alpha N]", NULL },
    { "secondary_cannons",0x00406300, "", cannons_handler },
    { "sfx",              0x004076f0,
      "S [channels N] [min N] [max N] [loop]", NULL },
    { "flameout",         0x00404ed0, "N", NULL },
    { "sinkout1",         0x00404e90, "", NULL },
    { "sinkout1",         0x00404eb0, "", NULL }, /* duplicate in retail */
    { "cockpit",          0x00406400, "[N N N]", NULL },
    { "points",           0x00406450, "N", NULL },
    { "noshockwave",      0x004063e0, "", NULL },
    { "animatemodel",     0x00406150, "", animate_handler },
    { "shadow",           0x00406110, "S " TEXFLAGS, NULL },
    { "schematic",        0x004060d0, "S", NULL },
    { "pulseengine",      0x00405090, "{K}", NULL },
    { "land",             0x00405500, "", land_handler },
    { "water",            0x00405540, "N", NULL },
    { "waterfill",        0x00405d10, "N N N N N", NULL }, /* not in data; batch 37 */
    { "cutland",          0x00405950, "N N N N N", NULL }, /* not in data; batch 37 */
    { "animate",          0x00409560, "", animate_handler },
    { "nextdestroy",      0x00409130, "S", NULL },
    { "with_turret",      0x00409a20, "", NULL },
    { "name",             0x00409470, "S", NULL },
    { "lod1bias",         0x00409540, "N", NULL },
    { "setcolor",         0x00406560, "N N N", NULL },
    { NULL, 0, NULL, NULL }
};

/* Auxiliary keywords: not in the retail dispatch table, consumed
 * by handlers / outer loops.  Handler address 0 = not evidenced. */
static const AscDispatch odl_aux_table[] = {
    { "colour",   0, "N N N", NULL },
    { "parent",   0, "", NULL },
    { "end",      0, "", NULL },
    { "<<",       0, "", NULL },
    { "wait",     0, "[N]", NULL },
    { "range",    0, "N", NULL },
    { "sky",      0, "", sky_handler },
    { NULL, 0, NULL, NULL }
};

static const AscDispatch dynamics_table[] = {
    { "mass",    0, "N", NULL },
    { "max",     0, "(altitude|vel|ang|yaw) N", NULL },
    { "min",     0, "(altitude|vel|ang|yaw) N", NULL },
    { "yaw",     0, "acc N", NULL },
    { "pitch",   0, "acc N", NULL },
    { "roll",    0, "acc N", NULL },
    { "linear",  0, "(acc|drag) N", NULL },
    { "angular", 0, "(acc|drag) N", NULL },
    { "bank",    0, "stability N", NULL },
    { "up",      0, "thrust N", NULL },
    { "range",   0, "N", NULL },
    { "fire",    0, "angle N", NULL },
    { "size",    0, "N", NULL },
    { "Fire",    0, "Angle N", NULL },
    { NULL, 0, NULL, NULL }
};

static const AscDispatch sky_table[] = {
    { "flat",      0, "", NULL },
    { "texture",   0x004067f0, "S " TEXFLAGS, NULL },
    { "RGB",       0, "N N N", NULL },
    { "fog",       0, "N N N [bounds N N]", NULL },
    { "cloud",     0, "level N", NULL },
    { "ambiance",  0, "N N N", NULL },
    { "direct",    0, "N N N", NULL },
    { "from",      0, "N N N [not_unit]", NULL },
    { "sunimage",  0, "S " TEXFLAGS, NULL },
    { "color",     0, "N N N", NULL },
    { "colour",    0, "N N N", NULL },
    { "size",      0, "N", NULL },
    { "offset",    0, "N", NULL },
    { "draw_type", 0, "self illuminating", NULL },
    { NULL, 0, NULL, NULL }
};

static int include_splice_fields(AscParser *p, AscCommand *parent,
                                 const char *const *terminators);
static int parse_fields(AscParser *p, AscCommand *parent,
                        const char *const *terminators);

/* Resolve + push an include; reader ends up on the
 * included text.  Returns 0 on missing/over-cap. */
static int include_push_resolved(AscParser *p, const char *inc)
{
    char path[1024];
    if (!p->include_resolve(p->include_ctx, inc, path,
                            sizeof path)) {
        p->includes_missing++;
        asc_error(p->r, "include not found: %s", inc);
        return 0;
    }
    if (!asc_include_push(p->r, p->include_stack, path)) {
        p->includes_missing++;
        return 0;
    }
    p->includes_inlined++;
    return 1;
}

/* Consume `include "x"` at the cursor and splice the
 * included field commands into parent. */
static int include_splice_fields(AscParser *p, AscCommand *parent,
                                 const char *const *terminators)
{
    char tok[128], inc[512];
    int ok;
    if (!asc_get_token(p->r, tok, sizeof tok) ||
        !asc_get_string(p->r, inc, sizeof inc))
        return 0;
    if (!include_push_resolved(p, inc))
        return 0;
    ok = parse_fields(p, parent, terminators);
    asc_include_pop(p->r, p->include_stack);
    if (!ok)
        return 0;
    return parse_fields(p, parent, terminators);
}

/* Parse field commands into parent until a peeked terminator. */
static int parse_fields(AscParser *p, AscCommand *parent,
                        const char *const *terminators)
{
    char tok[128];
    int i, rc;
    for (;;) {
        if (!asc_peek_token(p->r, tok, sizeof tok))
            return 1;
        for (i = 0; terminators && terminators[i]; i++)
            if (strcmp(tok, terminators[i]) == 0) {
                /* Textual include inside a type/child
                 * body (batch 59): splice the included
                 * fields into this same body, then keep
                 * parsing the parent stream. */
                if (strcmp(tok, "include") == 0 &&
                    p->include_resolve)
                    return include_splice_fields(p, parent,
                                                 terminators);
                return 1;
            }
        rc = asc_parse_one(p, asc_odl_table, parent);
        if (rc < 0)
            return 0;
        if (rc == 0) {
            rc = asc_parse_one(p, odl_aux_table, parent);
            if (rc <= 0) {
                if (rc == 0) {
                    p->res->unknown_keywords++;
                    asc_error(p->r, "unknown ODL keyword '%s'", tok);
                }
                return 0;
            }
        }
    }
}

static const char *const type_terminators[] = {
    "type", "include", NULL
};
static const char *const child_terminators[] = {
    "type", "include", "child", "sibling", "<<", "parent", NULL
};

static int type_handler(AscParser *p, AscCommand *cmd,
                        const AscDispatch *entry)
{
    (void)entry;
    if (!asc_consume_spec(p, cmd, "S [scale N]"))
        return 0;
    return parse_fields(p, cmd, type_terminators);
}

static int child_handler(AscParser *p, AscCommand *cmd,
                         const AscDispatch *entry)
{
    if (!asc_consume_spec(p, cmd, entry->spec))
        return 0;
    return parse_fields(p, cmd, child_terminators);
}

static int dynamics_handler(AscParser *p, AscCommand *cmd,
                            const AscDispatch *entry)
{
    int rc;
    if (!asc_consume_spec(p, cmd, entry->spec))
        return 0;
    while ((rc = asc_parse_one(p, dynamics_table, cmd)) > 0)
        ;
    return rc == 0;
}

static const AscDispatch pos_table[] = {
    { "pos", 0, "N N N [S]", NULL },
    { NULL, 0, NULL, NULL }
};

static int cannons_handler(AscParser *p, AscCommand *cmd,
                           const AscDispatch *entry)
{
    int rc;
    (void)entry;
    while ((rc = asc_parse_one(p, pos_table, cmd)) > 0)
        ;
    return rc == 0;
}

static int animate_handler(AscParser *p, AscCommand *cmd,
                           const AscDispatch *entry)
{
    char tok[512];
    (void)entry;
    for (;;) {
        AscCommand *part;
        char peek[128];
        if (asc_peek_token(p->r, peek, sizeof peek) &&
            (strcmp(peek, "wait") == 0 || strcmp(peek, "end") == 0)) {
            AscCommand *marker;
            asc_get_token(p->r, peek, sizeof peek);
            marker = asc_command_new(peek, 0, p->r->line);
            asc_command_add_child(cmd, marker);
            if (strcmp(peek, "end") == 0)
                return 1;
            continue;
        }
        asc_skip_space(p->r);
        if (*p->r->pos != '"')
            return 1;
        if (!asc_get_string(p->r, tok, sizeof tok))
            return 0;
        part = asc_command_new("part", 0, p->r->line);
        asc_command_add_arg(part, ASC_ARG_STRING, tok, 0, 0, 0);
        asc_command_add_child(cmd, part);
        if (!asc_consume_spec(p, part, "[position V] [forward G]"))
            return 0;
    }
}

static int sky_handler(AscParser *p, AscCommand *cmd,
                       const AscDispatch *entry)
{
    int rc;
    (void)entry;
    if (!asc_consume_spec(p, cmd, "{N}"))
        return 0;
    while ((rc = asc_parse_one(p, sky_table, cmd)) > 0)
        ;
    return rc == 0;
}

static int land_handler(AscParser *p, AscCommand *cmd,
                        const AscDispatch *entry)
{
    char tok[512];
    int rc, i;
    (void)entry;
    /* height grid + tile grid paths, then terrain textures */
    for (i = 0; i < 2; i++) {
        if (!asc_get_string(p->r, tok, sizeof tok))
            return 0;
        asc_command_add_arg(cmd, ASC_ARG_STRING, tok, 0, 0, 0);
    }
    {
        static const AscDispatch tex_table[] = {
            { "texture", 0x004067f0, "S " TEXFLAGS, NULL },
            { NULL, 0, NULL, NULL }
        };
        while ((rc = asc_parse_one(p, tex_table, cmd)) > 0)
            ;
        if (rc < 0)
            return 0;
    }
    /* environment block follows (retail land -> 0x0042ce60) */
    rc = asc_parse_one(p, odl_aux_table, cmd); /* sky */
    return rc >= 0;
}

static int include_handler(AscParser *p, AscCommand *cmd,
                           const AscDispatch *entry);
static const AscDispatch odl_top_table[] = {
    { "include", 0, "S", include_handler },
    { "type",    0x00404930, "S", type_handler },
    { "land",    0x00405500, "", land_handler },
    { "sky",     0, "", sky_handler },
    { "water",   0x00405540, "N", NULL },
    { NULL, 0, NULL, NULL }
};

/* Top-level include (retail loader 0x00404380): record
 * the directive; with a resolver, splice the included
 * top-level commands in after it (batch 59). */
static int include_handler(AscParser *p, AscCommand *cmd,
                           const AscDispatch *entry)
{
    int ok;
    (void)entry;
    if (!asc_consume_spec(p, cmd, "S"))
        return 0;
    if (!p->include_resolve)
        return 1;
    if (cmd->nargs < 1 || !cmd->args[0].text)
        return 0;
    if (!include_push_resolved(p, cmd->args[0].text))
        return 0;
    asc_command_add_arg(cmd, ASC_ARG_WORD, "inlined", 0, 0, 0);
    ok = asc_parse_list(p, odl_top_table, NULL, NULL, NULL, 0);
    asc_include_pop(p->r, p->include_stack);
    return ok;
}

int asc_parse_odl(AscReader *r, AscResult *res)
{
    AscParser p;
    memset(&p, 0, sizeof p);
    p.r = r;
    p.res = res;
    return asc_parse_list(&p, odl_top_table, NULL, NULL, NULL, 0);
}

int asc_parse_odl_with_includes(AscReader *r, AscResult *res,
                                AscIncludeResolveFn resolve,
                                void *ctx, int *inlined_out)
{
    AscParser p;
    AscIncludeStack stack;
    int ok;
    memset(&p, 0, sizeof p);
    memset(&stack, 0, sizeof stack);
    p.r = r;
    p.res = res;
    p.include_resolve = resolve;
    p.include_ctx = ctx;
    p.include_stack = &stack;
    ok = asc_parse_list(&p, odl_top_table, NULL, NULL, NULL, 0);
    while (asc_include_pop(r, &stack))
        ;
    if (inlined_out)
        *inlined_out = p.includes_inlined;
    return ok;
}
