/* asc.h — text-data core for the Incoming reimplementation.
 *
 * Clean-room C99 written from the behaviour of the retail parsers and
 * the shipped .mdl/.odl/.wdl data.  No platform dependencies.
 *
 * The retail engine is table-driven: four {keyword, handler} dispatch
 * tables (.odl 0x004d0070, .mdl procedure 0x004d01e0, .mdl task
 * 0x004d0488, .wdl 0x004d0670).  Our tables mirror those entries,
 * including keywords absent from shipped data; each entry carries the
 * retail handler address for ledger cross-reference and an argument
 * spec describing what the handler consumes.  Handler semantics
 * (what the command does in game) are mostly not yet decompiled:
 * at this batch a handler records its arguments faithfully into an
 * AscCommand tree.  See docs/PARSERS.md.
 */
#ifndef ASC_H
#define ASC_H

#include <stddef.h>

#ifdef __cplusplus
extern "C" {
#endif

/* ------------------------------------------------------------------ */
/* Reader: mirrors the retail tokeniser (0x0047de80 open/load,
 * 0x0047ed20 get_token, 0x0047e530 expect, 0x0047e230 get_string,
 * 0x00480200 get_int).  Whole file in memory, NUL terminated.
 * Whitespace is space/tab/CR; LF advances the line counter.
 * '#' and ';' comment to end of line.  Quoted strings have no
 * escapes and may not span lines. */

typedef struct {
    const char *buf;      /* NUL-terminated file contents (borrowed) */
    const char *pos;      /* cursor */
    const char *line_start;
    const char *filename; /* for diagnostics, may be NULL */
    int line;             /* 1-based */
    char error[256];      /* first error, empty if none */
    int error_line;
    long tokens;          /* get_token calls that returned a token */
    long strings;         /* get_string calls */
    long numbers;         /* get_number/get_int calls */
    unsigned rand_state;  /* get_float rand % N source (LCG) */
} AscReader;

typedef struct {
    const char *pos;
    const char *line_start;
    int line;
} AscMark;

void asc_reader_init(AscReader *r, const char *buf, const char *filename);
void asc_skip_space(AscReader *r);
AscMark asc_mark(const AscReader *r);
void asc_restore(AscReader *r, AscMark m);
int asc_at_eof(AscReader *r);
/* Next bare token (until whitespace, '#', ';' or NUL).  Quotes are
 * ordinary characters here, as in retail.  Returns 0 at EOF. */
int asc_get_token(AscReader *r, char *out, size_t out_size);
/* Copy of next token without consuming it; 0 at EOF. */
int asc_peek_token(AscReader *r, char *out, size_t out_size);
/* Retail expect(): prefix match at the cursor after skipping space
 * and comments (strncmp, no word-boundary check).  Consumes the
 * matched prefix when consume != 0.  Returns 1 on match. */
int asc_expect(AscReader *r, const char *word, int consume);
/* Retail find (0x0047e670): raw substring scan of the remaining
 * stream (no space/comment skipping).  On a match the cursor is
 * left at the match, or past it when consume != 0; returns 1.
 * On no match returns 0 and restores the cursor unless consume. */
int asc_find(AscReader *r, const char *word, int consume);
/* Quoted string; fails (error set) if the next non-space char is not
 * '"' or the string runs to end of line. */
int asc_get_string(AscReader *r, char *out, size_t out_size);
/* Number: [0-9.-]+ with optional '%' suffix (reported via percent).
 * Retail get_int additionally accepts a following "seconds" word and
 * multiplies by 30 (frames); asc_get_int mirrors that. */
int asc_get_number(AscReader *r, double *out, int *percent);
int asc_get_int(AscReader *r, long *out);
/* Retail get_float 0x0047f9e0: asc_get_number plus the
 * "rand % N" form (rand_u16 / N).  get_vec3 0x0047f830 is
 * three get_floats; get_colour 0x0047f040 is three get_ints
 * packed 0xRRGGBB (seconds suffix applies, as retail). */
int asc_get_float(AscReader *r, double *out);
int asc_get_vec3(AscReader *r, double out[3]);
int asc_get_colour(AscReader *r, unsigned *out);
void asc_error(AscReader *r, const char *fmt, ...);
/* Nested include push (retail 0x0047db80, called from
 * the .odl loader 0x00404380): only 4 nested includes
 * (depth > 3 is fatal in retail, "only %d nested
 * includes (%s)"); the parent cursor first skips
 * whitespace/comments, the included file is read whole
 * and becomes the stream at line 1, parent state is
 * saved on a 0x10-stride stack.  Ours returns 0 on
 * cap/missing instead of the fatal path, and the pop
 * arm is ours (retail pop is in the reader cluster).
 * Wired into the .odl include directive in batch 59
 * (asc_parse_odl_with_includes; plain asc_parse_odl
 * still records includes for per-file reconciliation). */
#define ASC_INCLUDE_MAX 4
typedef struct {
    char *buf;              /* owned included text */
    const char *saved_buf;
    const char *saved_filename;
    AscMark saved;
} AscIncludeFrame;
typedef struct {
    AscIncludeFrame frames[ASC_INCLUDE_MAX];
    int depth;
} AscIncludeStack;
int asc_include_push(AscReader *r, AscIncludeStack *st,
                     const char *path);
int asc_include_pop(AscReader *r, AscIncludeStack *st);


/* ------------------------------------------------------------------ */
/* Parsed command tree */

typedef enum {
    ASC_ARG_STRING,  /* "quoted" */
    ASC_ARG_WORD,    /* bare word, incl. literal keywords consumed */
    ASC_ARG_NUMBER,  /* numeric; percent flag for e.g. 20% */
    ASC_ARG_KEYVAL   /* key=value, value numeric when it parses */
} AscArgKind;

typedef struct {
    AscArgKind kind;
    char *text;      /* string/word/key text (owned) */
    double num;      /* number / keyval numeric value */
    int percent;
    int has_num;
} AscArg;

typedef struct AscCommand {
    char *keyword;               /* owned */
    unsigned handler_addr;       /* retail handler VA, 0 if none */
    int line;
    AscArg *args;
    int nargs, args_cap;
    struct AscCommand **children;
    int nchildren, children_cap;
    struct AscCommand **else_children;  /* if/do terminator branch */
    int nelse, else_cap;
    char *terminator;            /* block terminator word, if any */
} AscCommand;

typedef struct {
    AscCommand **commands;
    int ncommands, commands_cap;
    long total_commands;  /* recursive */
    long total_args;
    long unknown_keywords;
    long errors;
} AscResult;

void asc_result_init(AscResult *res);
void asc_result_free(AscResult *res);
AscCommand *asc_command_new(const char *keyword, unsigned handler_addr,
                            int line);
void asc_command_free(AscCommand *cmd);
void asc_command_add_arg(AscCommand *cmd, AscArgKind kind,
                         const char *text, double num, int percent,
                         int has_num);
void asc_command_add_child(AscCommand *cmd, AscCommand *child);
void asc_command_add_else(AscCommand *cmd, AscCommand *child);
void asc_result_add(AscResult *res, AscCommand *cmd);
/* Recompute recursive totals; call after parsing. */
void asc_result_recount(AscResult *res);

/* ------------------------------------------------------------------ */
/* Dispatch tables.  spec is the argument grammar the handler
 * consumes (see src/asc_parse.c for the spec language); handler is
 * the clean-C handler, generic spec consumption for most entries. */

typedef struct AscParser AscParser;
typedef struct AscDispatch AscDispatch;
typedef int (*AscHandlerFn)(AscParser *p, AscCommand *cmd,
                            const AscDispatch *entry);

struct AscDispatch {
    const char *keyword;
    unsigned handler_addr;   /* retail handler VA (0 = no retail fn) */
    const char *spec;        /* argument spec, may be "" */
    AscHandlerFn handler;    /* NULL = generic spec handler */
};

/* Resolve an .odl include name to a filesystem path.
 * Returns 1 and fills path on success. */
typedef int (*AscIncludeResolveFn)(void *ctx,
                                   const char *include,
                                   char *path, size_t path_size);
struct AscParser {
    AscReader *r;
    AscResult *res;
    int depth;
    /* Batch 59 textual-include state (NULL = record
     * includes only, the asc_parse_odl default). */
    AscIncludeResolveFn include_resolve;
    void *include_ctx;
    AscIncludeStack *include_stack;
    int includes_inlined;
    int includes_missing;
};

/* Parse a command list against a dispatch table until EOF or one of
 * the NULL-terminated terminator keywords (peeked, not consumed;
 * the matched terminator is returned via term_out when non-NULL).
 * When parent is non-NULL commands become its children, else they
 * go to the result root.  Returns 0 on error. */
int asc_parse_list(AscParser *p, const AscDispatch *table,
                   const char *const *terminators, AscCommand *parent,
                   char *term_out, size_t term_size);
const AscDispatch *asc_lookup(const AscDispatch *table,
                              const char *keyword);
/* Parse one command if the next token is in table.
 * Returns 1 parsed, 0 next token not in table / EOF, -1 error. */
int asc_parse_one(AscParser *p, const AscDispatch *table,
                  AscCommand *parent);
/* Consume arguments per spec into cmd.  Returns 0 on error. */
int asc_consume_spec(AscParser *p, AscCommand *cmd, const char *spec);

/* Format entry points.  Each parses one file's text.  .odl include
 * directives are recorded as commands, not inlined (retail inlines
 * textually; see docs/PARSERS.md). */
int asc_parse_wdl(AscReader *r, AscResult *res);
int asc_parse_odl(AscReader *r, AscResult *res);
/* Batch 59: .odl parse with retail textual includes
 * (loader 0x00404380 + push 0x0047db80, cap 4 nested):
 * included commands splice in at the directive, and a
 * type body may span the include boundary.  Each
 * inlined include command gains a second "inlined"
 * word arg so type loading does not follow it twice.
 * Missing/over-cap includes fail the parse. */
int asc_parse_odl_with_includes(AscReader *r, AscResult *res,
                                AscIncludeResolveFn resolve,
                                void *ctx, int *inlined_out);
int asc_parse_mdl(AscReader *r, AscResult *res);

/* The four retail dispatch tables, mirrored. */
extern const AscDispatch asc_odl_table[];        /* 44 entries */
extern const AscDispatch asc_mdl_table[];        /* 84 entries */
extern const AscDispatch asc_task_table[];       /* 60 entries */
extern const AscDispatch asc_wdl_table[];        /* 5 entries */

#ifdef __cplusplus
}
#endif
#endif /* ASC_H */
