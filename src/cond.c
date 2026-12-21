/* cond.c — mission condition compiler and evaluator.
 *
 * Retail anchors (docs/VM.md): 0x0043a880 compiles a condition from
 * the tokeniser into a 0x4c-byte block; 0x0043a830 begins a
 * task-node break condition and returns its block pointer;
 * 0x0043bfe0 evaluates a compiled block (nonzero = true), called
 * from if/do/wait_until execute paths and the task walker.
 *
 * Here conditions compile from the argument lists the batch-3
 * parser recorded (same grammar, validated on all shipped .mdl
 * data by tests/test_cond.c) into an atom list joined by and/or.
 * Evaluation order is left-to-right with short-circuit; retail
 * precedence between and/or is not yet evidenced (only a handful
 * of shipped conditions mix them, all same-operator chains).
 * Module name is ours.
 */
#include "vm.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static char *xstrdup(const char *s)
{
    size_t n = strlen(s) + 1;
    char *p = malloc(n);
    if (p)
        memcpy(p, s, n);
    return p;
}

/* ------------------------------------------------------------------ */
/* Argument cursor helpers */

typedef struct {
    const AscArg *args;
    int nargs;
    int i;
} ArgCur;

static const AscArg *cur_peek(ArgCur *c)
{
    return c->i < c->nargs ? &c->args[c->i] : NULL;
}

static int cur_word(ArgCur *c, const char *word)
{
    const AscArg *a = cur_peek(c);
    if (a && a->kind == ASC_ARG_WORD && a->text &&
        strcmp(a->text, word) == 0) {
        c->i++;
        return 1;
    }
    return 0;
}

static int cur_peek_word(ArgCur *c, const char *word)
{
    const AscArg *a = cur_peek(c);
    return a && a->kind == ASC_ARG_WORD && a->text &&
           strcmp(a->text, word) == 0;
}

static int cur_number(ArgCur *c, double *out)
{
    const AscArg *a = cur_peek(c);
    if (a && a->kind == ASC_ARG_NUMBER && a->has_num) {
        *out = a->num;
        c->i++;
        return 1;
    }
    return 0;
}

static int cur_string(ArgCur *c, char **out)
{
    const AscArg *a = cur_peek(c);
    if (a && a->kind == ASC_ARG_STRING && a->text) {
        *out = xstrdup(a->text);
        c->i++;
        return 1;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Vector phrases */

void vec_phrase_clear(VecPhrase *v)
{
    free(v->name);
    free(v->rel_name);
    memset(v, 0, sizeof *v);
}

static int vec_parse_relative(ArgCur *c, VecPhrase *out)
{
    double n;
    if (!cur_word(c, "relative") && !cur_word(c, "local"))
        return 0;
    if (cur_word(c, "tocam")) {
        out->rel = VEC_REL_TO_CAM;
        return 1;
    }
    if (!cur_word(c, "toxz") && !cur_word(c, "to"))
        return 0;
    if (cur_word(c, "me")) {
        out->rel = VEC_REL_TO_ME;
        return 1;
    }
    if (cur_word(c, "closest")) {
        out->rel = VEC_REL_TO_CLOSEST;
        return cur_string(c, &out->rel_name);
    }
    {
        const AscArg *a = cur_peek(c);
        if (a && a->kind == ASC_ARG_STRING) {
            out->rel = VEC_REL_TO_NAME;
            return cur_string(c, &out->rel_name);
        }
    }
    out->rel = VEC_REL_TO_POINT;
    if (!cur_number(c, &out->rel_point[0]))
        return 0;
    if (cur_word(c, "on")) {
        if (!cur_word(c, "ground") ||
            !cur_number(c, &out->rel_point[2]))
            return 0;
        out->rel_on_ground = 1;
        out->rel_point[1] = 0;
        return 1;
    }
    if (!cur_number(c, &n))
        return 0;
    out->rel_point[1] = n;
    return cur_number(c, &out->rel_point[2]);
}

int vec_parse_args(const AscArg *args, int nargs, int *index,
                   VecPhrase *out)
{
    ArgCur c;
    memset(out, 0, sizeof *out);
    c.args = args;
    c.nargs = nargs;
    c.i = *index;
    if (cur_word(&c, "random")) {
        out->kind = VEC_RANDOM;
    } else if (cur_word(&c, "closest")) {
        out->kind = VEC_CLOSEST;
        if (!cur_string(&c, &out->name) || !cur_word(&c, "to") ||
            !cur_word(&c, "me"))
            goto fail;
    } else if (cur_word(&c, "radial")) {
        out->kind = VEC_RADIAL;
        if (!cur_word(&c, "to") || !cur_string(&c, &out->name) ||
            !cur_word(&c, "at") || !cur_number(&c, &out->v[0]))
            goto fail;
    } else if (cur_word(&c, "at")) {
        out->kind = VEC_GENERATION_POINT;
        if (!cur_word(&c, "generation") || !cur_word(&c, "point"))
            goto fail;
        if (cur_word(&c, "RAND") || cur_word(&c, "rand"))
            out->kind = VEC_GENERATION_RAND;
    } else {
        if (!cur_number(&c, &out->v[0]))
            goto fail;
        if (cur_word(&c, "on")) {
            out->kind = VEC_ON_GROUND;
            if (!cur_word(&c, "ground") ||
                !cur_number(&c, &out->v[2]))
                goto fail;
            out->v[1] = 0;
        } else {
            out->kind = VEC_ABSOLUTE;
            if (!cur_number(&c, &out->v[1]) ||
                !cur_number(&c, &out->v[2]))
                goto fail;
        }
        if (cur_peek_word(&c, "relative") ||
            cur_peek_word(&c, "local")) {
            if (!vec_parse_relative(&c, out))
                goto fail;
        }
    }
    *index = c.i;
    return 1;
fail:
    vec_phrase_clear(out);
    return 0;
}

/* Resolve a vector phrase to a world position through callbacks.
 * "me" is the current object/procedure context position. */
int vm_vec_resolve(const VecPhrase *v, const VmWorld *w,
                       double out[3])
{
    double base[3] = { 0, 0, 0 };
    int have_base = 0;
    switch (v->kind) {
    case VEC_ABSOLUTE:
        out[0] = v->v[0]; out[1] = v->v[1]; out[2] = v->v[2];
        break;
    case VEC_ON_GROUND:
        out[0] = v->v[0];
        out[1] = w->ground_height
                     ? w->ground_height(w->ctx, v->v[0], v->v[2]) : 0;
        out[2] = v->v[2];
        break;
    case VEC_RANDOM:
        /* No evidenced distribution; origin until decompiled. */
        out[0] = out[1] = out[2] = 0;
        break;
    case VEC_GENERATION_POINT:
        if (!w->generation_point ||
            !w->generation_point(w->ctx, out))
            out[0] = out[1] = out[2] = 0;
        break;
    case VEC_GENERATION_RAND:
        if ((!w->generation_rand ||
             !w->generation_rand(w->ctx, out)) &&
            (!w->generation_point ||
             !w->generation_point(w->ctx, out)))
            out[0] = out[1] = out[2] = 0;
        break;
    case VEC_CLOSEST:
        if (!w->closest_position ||
            !w->closest_position(w->ctx, v->name, NULL, out))
            out[0] = out[1] = out[2] = 0;
        break;
    case VEC_RADIAL:
        /* Point at radius v[0] from the named object; direction is
         * simulation state, not yet decompiled.  Named position is
         * the honest placeholder. */
        if (!w->position_of || !w->position_of(w->ctx, v->name, out))
            out[0] = out[1] = out[2] = 0;
        break;
    }
    switch (v->rel) {
    case VEC_REL_NONE:
        return 1;
    case VEC_REL_TO_ME:
        have_base = w->me_position && w->me_position(w->ctx, base);
        break;
    case VEC_REL_TO_NAME:
        have_base = w->position_of &&
                    w->position_of(w->ctx, v->rel_name, base);
        break;
    case VEC_REL_TO_CLOSEST:
        have_base = w->closest_position &&
                    w->closest_position(w->ctx, v->rel_name, NULL, base);
        break;
    case VEC_REL_TO_CAM:
        have_base = w->camera_position &&
                    w->camera_position(w->ctx, base);
        break;
    case VEC_REL_TO_POINT:
        base[0] = v->rel_point[0];
        base[1] = v->rel_on_ground && w->ground_height
                      ? w->ground_height(w->ctx, v->rel_point[0],
                                         v->rel_point[2])
                      : v->rel_point[1];
        base[2] = v->rel_point[2];
        have_base = 1;
        break;
    }
    if (have_base) {
        out[0] += base[0];
        out[1] += base[1];
        out[2] += base[2];
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/* Condition compile */

static int parse_cmp(ArgCur *c, CondCmp *out)
{
    const AscArg *a = cur_peek(c);
    if (!a || a->kind != ASC_ARG_WORD || !a->text)
        return 0;
    if (strcmp(a->text, "<") == 0) *out = CMP_LT;
    else if (strcmp(a->text, "<=") == 0) *out = CMP_LE;
    else if (strcmp(a->text, "=") == 0) *out = CMP_EQ;
    else if (strcmp(a->text, ">=") == 0) *out = CMP_GE;
    else if (strcmp(a->text, ">") == 0) *out = CMP_GT;
    else if (strcmp(a->text, "!=") == 0) *out = CMP_NE;
    else return 0;
    c->i++;
    return 1;
}

static int parse_side(ArgCur *c, CondSide *side)
{
    memset(side, 0, sizeof *side);
    if (cur_word(c, "me")) {
        side->kind = SIDE_ME;
        return 1;
    }
    if (cur_word(c, "waypoint")) {
        side->kind = SIDE_WAYPOINT;
        return 1;
    }
    if (cur_word(c, "closest")) {
        side->kind = SIDE_CLOSEST;
        if (!cur_string(c, &side->name))
            return 0;
        if (cur_word(c, "to"))
            return cur_string(c, &side->to_name);
        return 1;
    }
    {
        const AscArg *a = cur_peek(c);
        if (a && a->kind == ASC_ARG_STRING) {
            side->kind = SIDE_NAME;
            return cur_string(c, &side->name);
        }
    }
    side->kind = SIDE_POINT;
    return vec_parse_args(c->args, c->nargs, &c->i, &side->point);
}

static void atom_clear(CondAtom *a)
{
    int i;
    free(a->name);
    for (i = 0; i < 2; i++) {
        free(a->side[i].name);
        free(a->side[i].to_name);
        vec_phrase_clear(&a->side[i].point);
    }
    memset(a, 0, sizeof *a);
}

static int parse_atom(ArgCur *c, CondAtom *a)
{
    double n;
    memset(a, 0, sizeof *a);
    a->mask = -1;
    if (cur_word(c, "flag")) {
        a->kind = COND_FLAG;
        if (!cur_number(c, &n))
            return 0;
        a->index = (long)n;
        if (cur_word(c, "set"))
            a->value = 1;
        else if (cur_word(c, "clear"))
            a->value = 0;
        else
            return 0;
        return 1;
    }
    if (cur_word(c, "proc")) {
        a->kind = COND_PROC_TERMINATED;
        return cur_string(c, &a->name) && cur_word(c, "terminated");
    }
    if (cur_peek_word(c, "number_of") ||
        cur_peek_word(c, "number_of_baddies") ||
        cur_peek_word(c, "number_of_attackers") ||
        cur_peek_word(c, "number_of_humans") ||
        cur_peek_word(c, "number_of_allies")) {
        static const char *const kinds[] = {
            "number_of_baddies", "number_of_attackers",
            "number_of_humans", "number_of_allies"
        };
        int i;
        if (cur_word(c, "number_of")) {
            a->kind = COND_NUMBER_OF;
            if (!cur_string(c, &a->name))
                return 0;
        } else {
            a->kind = COND_NUMBER_OF_KIND;
            for (i = 0; i < 4; i++)
                if (cur_word(c, kinds[i]))
                    a->number_kind = i;
        }
        return parse_cmp(c, &a->cmp) && cur_number(c, &a->number);
    }
    if (cur_word(c, "framecount")) {
        a->kind = COND_FRAMECOUNT;
        if (cur_word(c, "&")) {
            if (!cur_number(c, &n))
                return 0;
            a->mask = (long)n;
        }
        if (!parse_cmp(c, &a->cmp) || !cur_number(c, &a->number))
            return 0;
        if (cur_word(c, "seconds"))
            a->number *= 30.0; /* time is frames at 30 fps */
        return 1;
    }
    if (cur_word(c, "rand")) {
        a->kind = COND_RAND;
        if (!cur_word(c, "&") || !cur_number(c, &n))
            return 0;
        a->mask = (long)n;
        return parse_cmp(c, &a->cmp) && cur_number(c, &a->number);
    }
    if (cur_word(c, "speech_ended")) {
        a->kind = COND_SPEECH_ENDED;
        return 1;
    }
    if (cur_word(c, "timer")) {
        a->kind = COND_TIMER;
        return parse_cmp(c, &a->cmp) && cur_number(c, &a->number);
    }
    if (cur_word(c, "vel")) {
        a->kind = COND_VEL;
        return parse_cmp(c, &a->cmp) && cur_number(c, &a->number);
    }
    if (cur_word(c, "distance_between")) {
        a->kind = COND_DISTANCE;
        if (!parse_side(c, &a->side[0]) || !cur_word(c, "and") ||
            !parse_side(c, &a->side[1]))
            return 0;
        return parse_cmp(c, &a->cmp) && cur_number(c, &a->number);
    }
    {
        const AscArg *peek = cur_peek(c);
        if (peek && peek->kind == ASC_ARG_STRING) {
            if (!cur_string(c, &a->name))
                return 0;
            if (cur_word(c, "no")) {
                a->kind = COND_NO_OPERATE;
                return cur_word(c, "operate");
            }
            a->kind = COND_DESTROYED;
            a->negated = cur_word(c, "not");
            return cur_word(c, "destroyed");
        }
    }
    return 0;
}

int cond_compile_args(const AscArg *args, int nargs, CondExpr *out,
                      char *err, size_t err_size)
{
    ArgCur c;
    memset(out, 0, sizeof *out);
    c.args = args;
    c.nargs = nargs;
    c.i = 0;
    for (;;) {
        CondAtom atom;
        if (!parse_atom(&c, &atom)) {
            if (err && err_size)
                snprintf(err, err_size,
                         "unrecognised condition at arg %d of %d",
                         c.i, nargs);
            atom_clear(&atom);
            cond_expr_free(out);
            return 0;
        }
        if (out->natoms == out->cap) {
            int cap = out->cap ? out->cap * 2 : 4;
            out->atoms = realloc(out->atoms,
                                 (size_t)cap * sizeof *out->atoms);
            out->ops = realloc(out->ops,
                               (size_t)cap * sizeof *out->ops);
            out->cap = cap;
        }
        out->atoms[out->natoms++] = atom;
        if (cur_word(&c, "and")) {
            out->ops[out->natoms - 1] = 0;
            continue;
        }
        if (cur_word(&c, "or")) {
            out->ops[out->natoms - 1] = 1;
            continue;
        }
        break;
    }
    if (c.i != nargs) {
        if (err && err_size)
            snprintf(err, err_size,
                     "trailing condition args (%d of %d consumed)",
                     c.i, nargs);
        cond_expr_free(out);
        return 0;
    }
    return 1;
}

void cond_expr_free(CondExpr *e)
{
    int i;
    for (i = 0; i < e->natoms; i++)
        atom_clear(&e->atoms[i]);
    free(e->atoms);
    free(e->ops);
    memset(e, 0, sizeof *e);
}

/* ------------------------------------------------------------------ */
/* Evaluation */

static int cmp_apply(CondCmp cmp, double lhs, double rhs)
{
    switch (cmp) {
    case CMP_LT: return lhs < rhs;
    case CMP_LE: return lhs <= rhs;
    case CMP_EQ: return lhs == rhs;
    case CMP_GE: return lhs >= rhs;
    case CMP_GT: return lhs > rhs;
    case CMP_NE: return lhs != rhs;
    }
    return 0;
}

static int side_position(const CondSide *s, const VmWorld *w,
                         double out[3])
{
    switch (s->kind) {
    case SIDE_NAME:
        if (w->position_of && w->position_of(w->ctx, s->name, out))
            return 1;
        break;
    case SIDE_ME:
        if (w->me_position && w->me_position(w->ctx, out))
            return 1;
        break;
    case SIDE_WAYPOINT:
        if (w->waypoint_position &&
            w->waypoint_position(w->ctx, out))
            return 1;
        break;
    case SIDE_CLOSEST:
        if (w->closest_position &&
            w->closest_position(w->ctx, s->name, s->to_name, out))
            return 1;
        break;
    case SIDE_POINT:
        return vm_vec_resolve(&s->point, w, out);
    }
    out[0] = out[1] = out[2] = 0;
    return 0;
}

static int atom_eval(const CondAtom *a, const VmWorld *w)
{
    double p[3], q[3], d;
    long v;
    switch (a->kind) {
    case COND_FLAG:
        v = w->flag_get ? w->flag_get(w->ctx, (int)a->index) : 0;
        return (v != 0) == (a->value != 0);
    case COND_PROC_TERMINATED:
        return w->proc_terminated &&
               w->proc_terminated(w->ctx, a->name);
    case COND_DESTROYED:
        v = w->object_destroyed &&
            w->object_destroyed(w->ctx, a->name);
        return a->negated ? !v : (int)v;
    case COND_NO_OPERATE:
        return w->object_no_operate &&
               w->object_no_operate(w->ctx, a->name);
    case COND_NUMBER_OF:
        v = w->number_of ? w->number_of(w->ctx, a->name) : 0;
        return cmp_apply(a->cmp, (double)v, a->number);
    case COND_NUMBER_OF_KIND:
        v = w->number_of_kind
                ? w->number_of_kind(w->ctx, a->number_kind) : 0;
        return cmp_apply(a->cmp, (double)v, a->number);
    case COND_FRAMECOUNT:
        v = w->framecount ? w->framecount(w->ctx) : 0;
        if (a->mask >= 0)
            v &= a->mask;
        return cmp_apply(a->cmp, (double)v, a->number);
    case COND_RAND:
        v = w->rand_bits ? w->rand_bits(w->ctx) : 0;
        if (a->mask >= 0)
            v &= a->mask;
        return cmp_apply(a->cmp, (double)v, a->number);
    case COND_TIMER:
        v = w->timer ? w->timer(w->ctx) : 0;
        return cmp_apply(a->cmp, (double)v, a->number);
    case COND_VEL:
        d = w->vel ? w->vel(w->ctx) : 0;
        return cmp_apply(a->cmp, d, a->number);
    case COND_SPEECH_ENDED:
        return w->speech_ended && w->speech_ended(w->ctx);
    case COND_DISTANCE:
        side_position(&a->side[0], w, p);
        side_position(&a->side[1], w, q);
        d = sqrt((p[0] - q[0]) * (p[0] - q[0]) +
                 (p[1] - q[1]) * (p[1] - q[1]) +
                 (p[2] - q[2]) * (p[2] - q[2]));
        return cmp_apply(a->cmp, d, a->number);
    }
    return 0;
}

int cond_eval(const CondExpr *e, const VmWorld *world)
{
    /* Retail evaluator 0x0043bfe0: result starts at 1, each atom
     * is ANDed (op 1) or ORed (op 2) in left-to-right, and every
     * atom is evaluated — no short-circuit, which matters for
     * rand atoms. */
    int i, result = 1;
    if (e->natoms == 0)
        return 1; /* empty condition: no break / already satisfied */
    for (i = 0; i < e->natoms; i++) {
        int v = atom_eval(&e->atoms[i], world);
        if (i == 0 || e->ops[i - 1] == 0)
            result &= v;
        else
            result |= v;
    }
    return result;
}

/* ------------------------------------------------------------------ */
/* Diagnostics */

static const char *cmp_text(CondCmp cmp)
{
    switch (cmp) {
    case CMP_LT: return "<";
    case CMP_LE: return "<=";
    case CMP_EQ: return "=";
    case CMP_GE: return ">=";
    case CMP_GT: return ">";
    case CMP_NE: return "!=";
    }
    return "?";
}

char *cond_expr_describe(const CondExpr *e)
{
    char buf[1024];
    size_t used = 0;
    int i;
    buf[0] = '\0';
    for (i = 0; i < e->natoms; i++) {
        const CondAtom *a = &e->atoms[i];
        char atom[256];
        switch (a->kind) {
        case COND_FLAG:
            snprintf(atom, sizeof atom, "flag %ld %s", a->index,
                     a->value ? "set" : "clear");
            break;
        case COND_PROC_TERMINATED:
            snprintf(atom, sizeof atom, "proc \"%s\" terminated",
                     a->name);
            break;
        case COND_DESTROYED:
            snprintf(atom, sizeof atom, "\"%s\" %sdestroyed", a->name,
                     a->negated ? "not " : "");
            break;
        case COND_NO_OPERATE:
            snprintf(atom, sizeof atom, "\"%s\" no operate", a->name);
            break;
        case COND_NUMBER_OF:
            snprintf(atom, sizeof atom, "number_of \"%s\" %s %g",
                     a->name, cmp_text(a->cmp), a->number);
            break;
        case COND_NUMBER_OF_KIND: {
            static const char *const kinds[] = {
                "baddies", "attackers", "humans", "allies"
            };
            snprintf(atom, sizeof atom, "number_of_%s %s %g",
                     kinds[a->number_kind & 3], cmp_text(a->cmp),
                     a->number);
            break;
        }
        case COND_FRAMECOUNT:
            if (a->mask >= 0)
                snprintf(atom, sizeof atom,
                         "framecount & %ld %s %g", a->mask,
                         cmp_text(a->cmp), a->number);
            else
                snprintf(atom, sizeof atom, "framecount %s %g",
                         cmp_text(a->cmp), a->number);
            break;
        case COND_RAND:
            snprintf(atom, sizeof atom, "rand & %ld %s %g", a->mask,
                     cmp_text(a->cmp), a->number);
            break;
        case COND_TIMER:
            snprintf(atom, sizeof atom, "timer %s %g",
                     cmp_text(a->cmp), a->number);
            break;
        case COND_VEL:
            snprintf(atom, sizeof atom, "vel %s %g",
                     cmp_text(a->cmp), a->number);
            break;
        case COND_SPEECH_ENDED:
            snprintf(atom, sizeof atom, "speech_ended");
            break;
        case COND_DISTANCE:
            snprintf(atom, sizeof atom, "distance_between ... %s %g",
                     cmp_text(a->cmp), a->number);
            break;
        default:
            snprintf(atom, sizeof atom, "?");
            break;
        }
        used += (size_t)snprintf(buf + used, sizeof buf - used,
                                 "%s%s", i ? (e->ops[i - 1] ? " or "
                                                            : " and ")
                                          : "",
                                 atom);
        if (used >= sizeof buf)
            break;
    }
    return xstrdup(buf);
}
