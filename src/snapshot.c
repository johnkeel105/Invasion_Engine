/* snapshot.c — mid-phase snapshot capture/restore (batch 57).
 * See include/snapshot.h for the retail model (phasestart
 * dump 0x00487510, reload 0x00487770, slot save/load
 * 0x00487b00/0x00487b30) and the named own-format deviation.
 * Clean-room C written from behaviour; no retail bytes are
 * read or written. */
#include "snapshot.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* ------------------------------------------------------------------ */
/* Writer helpers */

typedef struct {
    FILE *f;
    int err;
} Wr;

static void w_tok(Wr *w, const char *tok)
{
    if (w->err)
        return;
    if (fprintf(w->f, "%s ", tok) < 0)
        w->err = 1;
}

static void w_long(Wr *w, long v)
{
    char buf[32];
    snprintf(buf, sizeof buf, "%ld", v);
    w_tok(w, buf);
}

static void w_ulong(Wr *w, unsigned long v)
{
    char buf[32];
    snprintf(buf, sizeof buf, "%lu", v);
    w_tok(w, buf);
}

static void w_int(Wr *w, int v) { w_long(w, v); }

static void w_dbl(Wr *w, double v)
{
    char buf[40];
    snprintf(buf, sizeof buf, "%.17g", v);
    w_tok(w, buf);
}

static void w_vec(Wr *w, const double v[3])
{
    w_dbl(w, v[0]);
    w_dbl(w, v[1]);
    w_dbl(w, v[2]);
}

/* Strings: "N" for NULL, "H<hex>" otherwise (empty = "H"). */
static void w_str(Wr *w, const char *s)
{
    static const char hexd[] = "0123456789abcdef";
    size_t i, n;
    if (w->err)
        return;
    if (!s) {
        w_tok(w, "N");
        return;
    }
    n = strlen(s);
    if (fputc('H', w->f) == EOF)
        w->err = 1;
    for (i = 0; i < n && !w->err; i++) {
        unsigned char c = (unsigned char)s[i];
        if (fputc(hexd[c >> 4], w->f) == EOF ||
            fputc(hexd[c & 15], w->f) == EOF)
            w->err = 1;
    }
    if (fputc(' ', w->f) == EOF)
        w->err = 1;
}

static int obj_id(const VmObject *o) { return o ? o->id : -1; }

/* ------------------------------------------------------------------ */
/* Reader helpers */

typedef struct Fix {
    void **slot;
    int id;
    struct Fix *next;
} Fix;

typedef struct {
    char *buf;
    char *pos;
    char *tok;
    size_t tok_cap;
    int err;
    Fix *fixes;
    VmObject **by_id;      /* objects by snapshot order */
    int nby_id;
} Rd;

static const char *r_tok(Rd *r)
{
    char *p = r->pos;
    size_t n = 0;
    if (r->err)
        return "";
    while (*p == ' ' || *p == '\t' || *p == '\n' || *p == '\r')
        p++;
    if (!*p) {
        r->err = 1;
        r->pos = p;
        return "";
    }
    while (p[n] && p[n] != ' ' && p[n] != '\t' && p[n] != '\n' &&
           p[n] != '\r')
        n++;
    if (n + 1 > r->tok_cap) {
        char *nt = realloc(r->tok, n + 1);
        if (!nt) {
            r->err = 1;
            return "";
        }
        r->tok = nt;
        r->tok_cap = n + 1;
    }
    memcpy(r->tok, p, n);
    r->tok[n] = 0;
    r->pos = p + n;
    return r->tok;
}

static void r_expect(Rd *r, const char *want)
{
    if (strcmp(r_tok(r), want) != 0)
        r->err = 1;
}

static long r_long(Rd *r)
{
    const char *t = r_tok(r);
    char *end;
    long v = strtol(t, &end, 10);
    if (end == t || *end)
        r->err = 1;
    return v;
}

static unsigned long r_ulong(Rd *r)
{
    const char *t = r_tok(r);
    char *end;
    unsigned long v = strtoul(t, &end, 10);
    if (end == t || *end)
        r->err = 1;
    return v;
}

static int r_int(Rd *r) { return (int)r_long(r); }

static double r_dbl(Rd *r)
{
    const char *t = r_tok(r);
    char *end;
    double v = strtod(t, &end);
    if (end == t || *end)
        r->err = 1;
    return v;
}

static void r_vec(Rd *r, double v[3])
{
    v[0] = r_dbl(r);
    v[1] = r_dbl(r);
    v[2] = r_dbl(r);
}

static int hexval(char c)
{
    if (c >= '0' && c <= '9')
        return c - '0';
    if (c >= 'a' && c <= 'f')
        return c - 'a' + 10;
    return -1;
}

/* Owned string or NULL; sets err on malformed token. */
static char *r_str(Rd *r)
{
    const char *t = r_tok(r);
    size_t n, i;
    char *s;
    if (r->err)
        return NULL;
    if (strcmp(t, "N") == 0)
        return NULL;
    if (t[0] != 'H') {
        r->err = 1;
        return NULL;
    }
    n = strlen(t + 1);
    if (n % 2) {
        r->err = 1;
        return NULL;
    }
    s = malloc(n / 2 + 1);
    if (!s) {
        r->err = 1;
        return NULL;
    }
    for (i = 0; i < n / 2; i++) {
        int hi = hexval(t[1 + i * 2]);
        int lo = hexval(t[2 + i * 2]);
        if (hi < 0 || lo < 0) {
            free(s);
            r->err = 1;
            return NULL;
        }
        s[i] = (char)(hi * 16 + lo);
    }
    s[n / 2] = 0;
    return s;
}

static void r_fix(Rd *r, void **slot, int id)
{
    Fix *fx;
    if (id < 0) {
        *slot = NULL;
        return;
    }
    fx = malloc(sizeof *fx);
    if (!fx) {
        r->err = 1;
        *slot = NULL;
        return;
    }
    fx->slot = slot;
    fx->id = id;
    fx->next = r->fixes;
    r->fixes = fx;
    *slot = NULL;
}

/* ------------------------------------------------------------------ */
/* Conditions and vector phrases */

static void w_vecphrase(Wr *w, const VecPhrase *v)
{
    w_int(w, (int)v->kind);
    w_vec(w, v->v);
    w_str(w, v->name);
    w_int(w, (int)v->rel);
    w_str(w, v->rel_name);
    w_vec(w, v->rel_point);
    w_int(w, v->rel_on_ground);
}

static void r_vecphrase(Rd *r, VecPhrase *v)
{
    memset(v, 0, sizeof *v);
    v->kind = (VecKind)r_int(r);
    r_vec(r, v->v);
    v->name = r_str(r);
    v->rel = (VecRelKind)r_int(r);
    v->rel_name = r_str(r);
    r_vec(r, v->rel_point);
    v->rel_on_ground = r_int(r);
}

static void w_cond(Wr *w, const CondExpr *e, int has)
{
    int i;
    w_int(w, has ? e->natoms : -1);
    if (!has)
        return;
    for (i = 0; i < e->natoms; i++) {
        const CondAtom *a = &e->atoms[i];
        int s;
        w_int(w, (int)a->kind);
        w_int(w, a->negated);
        w_long(w, a->index);
        w_int(w, a->value);
        w_str(w, a->name);
        w_int(w, a->number_kind);
        w_long(w, a->mask);
        w_int(w, (int)a->cmp);
        w_dbl(w, a->number);
        for (s = 0; s < 2; s++) {
            w_int(w, (int)a->side[s].kind);
            w_str(w, a->side[s].name);
            w_str(w, a->side[s].to_name);
            w_vecphrase(w, &a->side[s].point);
        }
        if (i + 1 < e->natoms)
            w_int(w, e->ops ? e->ops[i] : 0);
    }
}

static void r_cond(Rd *r, CondExpr *e, int *has)
{
    int n, i;
    memset(e, 0, sizeof *e);
    n = r_int(r);
    *has = n >= 0;
    if (n <= 0)
        return;
    e->atoms = calloc((size_t)n, sizeof *e->atoms);
    e->ops = calloc((size_t)n, sizeof *e->ops);
    if (!e->atoms || !e->ops) {
        r->err = 1;
        return;
    }
    e->natoms = n;
    e->cap = n;
    for (i = 0; i < n; i++) {
        CondAtom *a = &e->atoms[i];
        int s;
        a->kind = (CondKind)r_int(r);
        a->negated = r_int(r);
        a->index = r_long(r);
        a->value = r_int(r);
        a->name = r_str(r);
        a->number_kind = r_int(r);
        a->mask = r_long(r);
        a->cmp = (CondCmp)r_int(r);
        a->number = r_dbl(r);
        for (s = 0; s < 2; s++) {
            a->side[s].kind = (CondSideKind)r_int(r);
            a->side[s].name = r_str(r);
            a->side[s].to_name = r_str(r);
            r_vecphrase(r, &a->side[s].point);
        }
        if (i + 1 < n)
            e->ops[i] = r_int(r);
    }
}

/* ------------------------------------------------------------------ */
/* Task trees.  Nodes get preorder ids across all of one
 * owner's trees so cursors (object task, saved task, node
 * body_cursor) resolve by id after the rebuild. */

typedef struct {
    const VmTaskNode **nodes;
    int n, cap;
} NodeMap;

static int nodemap_add(NodeMap *m, const VmTaskNode *node)
{
    if (m->n == m->cap) {
        int cap = m->cap ? m->cap * 2 : 32;
        const VmTaskNode **nn =
            realloc(m->nodes, (size_t)cap * sizeof *nn);
        if (!nn)
            return -1;
        m->nodes = nn;
        m->cap = cap;
    }
    m->nodes[m->n] = node;
    return m->n++;
}

static void nodemap_collect(NodeMap *m, const VmTaskNode *node)
{
    for (; node; node = node->next) {
        nodemap_add(m, node);
        nodemap_collect(m, node->body);
        nodemap_collect(m, node->else_body);
    }
}

static int nodemap_find(const NodeMap *m, const VmTaskNode *node)
{
    int i;
    if (!node)
        return -1;
    for (i = 0; i < m->n; i++)
        if (m->nodes[i] == node)
            return i;
    return -1;
}

static void w_command(Wr *w, const AscCommand *cmd)
{
    int i;
    if (!cmd) {
        w_int(w, 0);
        return;
    }
    w_int(w, 1);
    w_str(w, cmd->keyword);
    w_ulong(w, cmd->handler_addr);
    w_int(w, cmd->line);
    w_int(w, cmd->nargs);
    for (i = 0; i < cmd->nargs; i++) {
        w_int(w, (int)cmd->args[i].kind);
        w_str(w, cmd->args[i].text);
        w_dbl(w, cmd->args[i].num);
        w_int(w, cmd->args[i].percent);
        w_int(w, cmd->args[i].has_num);
    }
    w_int(w, cmd->nchildren);
    for (i = 0; i < cmd->nchildren; i++)
        w_command(w, cmd->children[i]);
    w_int(w, cmd->nelse);
    for (i = 0; i < cmd->nelse; i++)
        w_command(w, cmd->else_children[i]);
    w_str(w, cmd->terminator);
}

static AscCommand *r_command(Rd *r)
{
    AscCommand *cmd;
    char *kw;
    int i, n;
    if (!r_int(r))
        return NULL;
    kw = r_str(r);
    cmd = asc_command_new(kw ? kw : "", 0, 0);
    free(kw);
    if (!cmd) {
        r->err = 1;
        return NULL;
    }
    cmd->handler_addr = (unsigned)r_ulong(r);
    cmd->line = r_int(r);
    n = r_int(r);
    for (i = 0; i < n; i++) {
        int kind = r_int(r);
        char *text = r_str(r);
        double num = r_dbl(r);
        int percent = r_int(r);
        int has_num = r_int(r);
        asc_command_add_arg(cmd, (AscArgKind)kind,
                            text ? text : "", num, percent,
                            has_num);
        free(text);
    }
    n = r_int(r);
    for (i = 0; i < n; i++) {
        AscCommand *child = r_command(r);
        if (child)
            asc_command_add_child(cmd, child);
    }
    n = r_int(r);
    for (i = 0; i < n; i++) {
        AscCommand *child = r_command(r);
        if (child)
            asc_command_add_else(cmd, child);
    }
    cmd->terminator = r_str(r);
    return cmd;
}

static void w_tasklist(Wr *w, const NodeMap *m,
                       const VmTaskNode *node)
{
    int count = 0;
    const VmTaskNode *n;
    for (n = node; n; n = n->next)
        count++;
    w_int(w, count);
    for (; node; node = node->next) {
        int i;
        w_int(w, nodemap_find(m, node));
        w_int(w, nodemap_find(m, node->body_cursor));
        w_int(w, obj_id(node->node_target));
        w_int(w, node->loop_kind);
        w_long(w, node->loop_count_init);
        w_long(w, node->pause_frames);
        w_int(w, node->line);
        w_long(w, node->state_counter);
        w_int(w, node->state_armed);
        w_int(w, node->point_index);
        w_int(w, node->move_state);
        w_int(w, node->powerup_kind);
        w_int(w, node->retry);
        w_vec(w, node->home);
        w_int(w, node->has_home);
        w_int(w, node->steer_substate);
        w_int(w, node->steer_counter);
        w_vec(w, node->stored);
        w_int(w, node->has_stored);
        w_dbl(w, node->settle_vel);
        w_command(w, node->cmd);
        w_cond(w, &node->cond, node->has_cond);
        w_cond(w, &node->break_cond, node->has_break_cond);
        w_int(w, node->npoints);
        for (i = 0; i < node->npoints; i++)
            w_vecphrase(w, &node->points[i]);
        w_tasklist(w, m, node->body);
        w_tasklist(w, m, node->else_body);
    }
}

typedef struct {
    VmTaskNode **nodes;
    int *cursor_ids;
    int n, cap;
} NodeBuild;

static int nodebuild_add(NodeBuild *b, VmTaskNode *node,
                         int cursor_id)
{
    if (b->n == b->cap) {
        int cap = b->cap ? b->cap * 2 : 32;
        VmTaskNode **nn =
            realloc(b->nodes, (size_t)cap * sizeof *nn);
        int *nc;
        if (!nn)
            return -1;
        b->nodes = nn;
        nc = realloc(b->cursor_ids, (size_t)cap * sizeof *nc);
        if (!nc)
            return -1;
        b->cursor_ids = nc;
        b->cap = cap;
    }
    b->nodes[b->n] = node;
    b->cursor_ids[b->n] = cursor_id;
    return b->n++;
}

static VmTaskNode *r_tasklist(Rd *r, NodeBuild *b)
{
    int count = r_int(r);
    VmTaskNode *head = NULL, **tail = &head;
    int i;
    if (count < 0 || count > 100000) {
        r->err = 1;
        return NULL;
    }
    for (i = 0; i < count; i++) {
        VmTaskNode *node = calloc(1, sizeof *node);
        int id, cursor_id, target_id, npoints, j;
        if (!node) {
            r->err = 1;
            return head;
        }
        node->powerup_kind = -1;
        id = r_int(r);
        cursor_id = r_int(r);
        target_id = r_int(r);
        node->loop_kind = r_int(r);
        node->loop_count_init = r_long(r);
        node->pause_frames = r_long(r);
        node->line = r_int(r);
        node->state_counter = r_long(r);
        node->state_armed = r_int(r);
        node->point_index = r_int(r);
        node->move_state = r_int(r);
        node->powerup_kind = r_int(r);
        node->retry = r_int(r);
        r_vec(r, node->home);
        node->has_home = r_int(r);
        node->steer_substate = r_int(r);
        node->steer_counter = r_int(r);
        r_vec(r, node->stored);
        node->has_stored = r_int(r);
        node->settle_vel = r_dbl(r);
        node->owned_cmd = r_command(r);
        node->cmd = node->owned_cmd;
        r_cond(r, &node->cond, &node->has_cond);
        r_cond(r, &node->break_cond, &node->has_break_cond);
        npoints = r_int(r);
        if (npoints < 0 || npoints > 100000) {
            r->err = 1;
            npoints = 0;
        }
        if (npoints > 0) {
            node->points =
                calloc((size_t)npoints, sizeof *node->points);
            if (!node->points)
                r->err = 1;
            else {
                node->npoints = npoints;
                node->points_cap = npoints;
                for (j = 0; j < npoints; j++)
                    r_vecphrase(r, &node->points[j]);
            }
        }
        node->body = r_tasklist(r, b);
        node->else_body = r_tasklist(r, b);
        /* Ids are preorder; body/else nodes were added to
         * the build table before this node, so record by
         * explicit id in a sparse-safe way: grow and place. */
        while (b->n <= id)
            nodebuild_add(b, NULL, -1);
        if (id >= 0) {
            b->nodes[id] = node;
            b->cursor_ids[id] = cursor_id;
        }
        r_fix(r, (void **)&node->node_target, target_id);
        *tail = node;
        tail = &node->next;
    }
    return head;
}

static void nodebuild_resolve(NodeBuild *b)
{
    int i;
    for (i = 0; i < b->n; i++) {
        int c = b->cursor_ids[i];
        if (b->nodes[i] && c >= 0 && c < b->n)
            b->nodes[i]->body_cursor = b->nodes[c];
    }
    free(b->nodes);
    free(b->cursor_ids);
    memset(b, 0, sizeof *b);
}

/* ------------------------------------------------------------------ */
/* Objects */

static void w_object(Wr *w, const VmObject *o)
{
    NodeMap m;
    int i, j;
    memset(&m, 0, sizeof m);
    nodemap_collect(&m, o->task_head);
    nodemap_collect(&m, o->saved_task_head);
    nodemap_collect(&m, o->order_head);
    nodemap_collect(&m, o->retired_order);

    w_int(w, o->id);
    w_str(w, o->type_name);
    w_str(w, o->type ? o->type->name : NULL);
    w_str(w, o->label);
    w_vec(w, o->pos);
    w_vec(w, o->forward);
    w_vec(w, o->up);
    w_int(w, o->has_forward);
    w_dbl(w, o->hitpoints);
    w_int(w, o->destroyed);
    w_int(w, o->inert);
    w_int(w, o->hero);
    w_int(w, o->body_state);
    w_int(w, o->body_state_prev);
    w_dbl(w, o->body_spin);
    w_int(w, o->mission_critical);
    w_str(w, o->operate);
    w_str(w, o->oncollision);
    w_long(w, o->operate_counter);
    w_long(w, o->operate_counter2);
    w_int(w, o->sink_mode);
    w_int(w, o->dying);
    w_long(w, o->dying_counter);
    w_dbl(w, o->dying_fall_vel);
    w_dbl(w, o->dying_spin[0]);
    w_dbl(w, o->dying_spin[1]);
    w_int(w, o->dying_smoke);
    w_dbl(w, o->operate_scale);
    w_dbl(w, o->operate_angle);
    w_str(w, o->armed_with);
    w_dbl(w, o->armed_rate);
    w_str(w, o->secondary_armed_with);
    w_dbl(w, o->secondary_rate);
    w_long(w, o->secondary_rounds);
    w_str(w, o->attached_to);
    w_str(w, o->die_with);
    w_int(w, o->task_state);
    w_long(w, o->task_counter);
    w_int(w, o->task_counter_armed);
    w_long(w, o->created_frame);
    w_int(w, o->from_wdl);
    w_vec(w, o->vel);
    w_vec(w, o->ang_rate);
    w_dbl(w, o->throttle);
    w_dbl(w, o->pitch_in);
    w_dbl(w, o->yaw_in);
    w_dbl(w, o->roll_in);
    w_int(w, obj_id(o->target));
    w_int(w, obj_id(o->slave_master));
    w_int(w, o->slave_fire);
    w_int(w, o->sfx_disabled);
    w_int(w, o->auto_aim);
    w_int(w, o->in_range);
    w_int(w, o->invulnerable);
    w_int(w, o->reflect);
    w_int(w, o->no_collision);
    w_int(w, o->is_volatile);
    w_int(w, o->usable);
    w_int(w, o->attacking);
    w_str(w, o->fixed_to);
    w_vec(w, o->fixed_offset);
    w_int(w, obj_id(o->docked_to));
    w_vec(w, o->dock_offset);
    w_int(w, o->dock_cooldown);
    w_int(w, o->anim_dir);
    w_long(w, o->anim_frame);
    w_dbl(w, o->anim_pos);
    w_int(w, o->n_anim_nodes);
    for (i = 0; i < o->n_anim_nodes; i++) {
        const struct VmAnimNode *an = &o->anim_nodes[i];
        w_str(w, an->part_type ? an->part_type->name : NULL);
        for (j = 0; j < 12; j++)
            w_dbl(w, an->matrix[j]);
        for (j = 0; j < 12; j++)
            w_dbl(w, an->from[j]);
        for (j = 0; j < 12; j++)
            w_dbl(w, an->target[j]);
        w_dbl(w, an->timer);
        w_int(w, an->armed);
    }
    w_int(w, o->morphed_dead);
    w_int(w, o->order_mode);
    w_int(w, o->globalised);
    w_int(w, o->side_override);
    w_ulong(w, o->team_gate);
    w_int(w, o->female);
    w_int(w, o->ntrails);
    for (i = 0; i < 2; i++) {
        w_vec(w, o->trail_offset[i]);
        w_int(w, o->trail_hist_n[i]);
        for (j = 0; j < 20; j++) {
            w_vec(w, o->trail_hist[i][j]);
            w_ulong(w, o->trail_col[i][j]);
            w_dbl(w, o->trail_size[i][j]);
        }
    }
    w_dbl(w, o->pitch_override);
    w_int(w, o->mirror);
    w_long(w, o->invuln_timer);
    w_long(w, o->mirror_timer);
    w_long(w, o->anim_counter);
    w_int(w, o->player_index);
    w_int(w, o->net_id);
    w_int(w, o->net_owner);
    w_int(w, o->net_replica);
    w_int(w, o->net_destroy_sent);
    w_dbl(w, o->fuel);
    w_dbl(w, o->fuel_rate);
    w_vec(w, o->colour);
    w_int(w, o->has_colour);
    w_long(w, o->fire_cooldown);
    w_long(w, o->secondary_cooldown);
    w_long(w, o->damage_counter);
    w_int(w, o->cannon_index);
    w_int(w, o->secondary_cannon_index);
    w_vec(w, o->gun_home);
    w_int(w, o->has_gun_home);
    w_dbl(w, o->distance_travelled);
    /* Task trees + cursors. */
    w_int(w, nodemap_find(&m, o->task));
    w_int(w, nodemap_find(&m, o->saved_task));
    w_tasklist(w, &m, o->task_head);
    w_tasklist(w, &m, o->saved_task_head);
    w_tasklist(w, &m, o->order_head);
    w_tasklist(w, &m, o->retired_order);
    free(m.nodes);
}

static VmObject *r_object(Rd *r, Vm *vm)
{
    VmObject *o = calloc(1, sizeof *o);
    NodeBuild b;
    int i, j, target_id, slave_id, docked_id;
    int task_cursor, saved_cursor;
    char *type_actual;
    if (!o) {
        r->err = 1;
        return NULL;
    }
    memset(&b, 0, sizeof b);
    o->side_override = -1;
    o->player_index = -1;
    o->net_owner = -1;
    o->order_mode = -1;
    o->id = r_int(r);
    o->type_name = r_str(r);
    type_actual = r_str(r);
    o->type = (vm->types && type_actual)
                  ? vm_types_find(vm->types, type_actual)
                  : NULL;
    free(type_actual);
    o->label = r_str(r);
    r_vec(r, o->pos);
    r_vec(r, o->forward);
    r_vec(r, o->up);
    o->has_forward = r_int(r);
    o->hitpoints = r_dbl(r);
    o->destroyed = r_int(r);
    o->inert = r_int(r);
    o->hero = r_int(r);
    o->body_state = r_int(r);
    o->body_state_prev = r_int(r);
    o->body_spin = r_dbl(r);
    o->mission_critical = r_int(r);
    o->operate = r_str(r);
    o->oncollision = r_str(r);
    o->operate_counter = r_long(r);
    o->operate_counter2 = r_long(r);
    o->sink_mode = r_int(r);
    o->dying = r_int(r);
    o->dying_counter = r_long(r);
    o->dying_fall_vel = r_dbl(r);
    o->dying_spin[0] = r_dbl(r);
    o->dying_spin[1] = r_dbl(r);
    o->dying_smoke = r_int(r);
    o->operate_scale = r_dbl(r);
    o->operate_angle = r_dbl(r);
    o->armed_with = r_str(r);
    o->armed_rate = r_dbl(r);
    o->secondary_armed_with = r_str(r);
    o->secondary_rate = r_dbl(r);
    o->secondary_rounds = r_long(r);
    o->attached_to = r_str(r);
    o->die_with = r_str(r);
    o->task_state = r_int(r);
    o->task_counter = r_long(r);
    o->task_counter_armed = r_int(r);
    o->created_frame = r_long(r);
    o->from_wdl = r_int(r);
    r_vec(r, o->vel);
    r_vec(r, o->ang_rate);
    o->throttle = r_dbl(r);
    o->pitch_in = r_dbl(r);
    o->yaw_in = r_dbl(r);
    o->roll_in = r_dbl(r);
    target_id = r_int(r);
    slave_id = r_int(r);
    o->slave_fire = r_int(r);
    o->sfx_disabled = r_int(r);
    o->auto_aim = r_int(r);
    o->in_range = r_int(r);
    o->invulnerable = r_int(r);
    o->reflect = r_int(r);
    o->no_collision = r_int(r);
    o->is_volatile = r_int(r);
    o->usable = r_int(r);
    o->attacking = r_int(r);
    o->fixed_to = r_str(r);
    r_vec(r, o->fixed_offset);
    docked_id = r_int(r);
    r_vec(r, o->dock_offset);
    o->dock_cooldown = r_int(r);
    o->anim_dir = r_int(r);
    o->anim_frame = r_long(r);
    o->anim_pos = r_dbl(r);
    o->n_anim_nodes = r_int(r);
    if (o->n_anim_nodes < 0 || o->n_anim_nodes > 10000) {
        r->err = 1;
        o->n_anim_nodes = 0;
    }
    if (o->n_anim_nodes > 0) {
        o->anim_nodes = calloc((size_t)o->n_anim_nodes,
                               sizeof *o->anim_nodes);
        if (!o->anim_nodes)
            r->err = 1;
        else
            o->anim_nodes_cap = o->n_anim_nodes;
    }
    for (i = 0; i < o->n_anim_nodes; i++) {
        struct VmAnimNode *an =
            o->anim_nodes ? &o->anim_nodes[i] : NULL;
        char *part = r_str(r);
        double scratch;
        if (an && vm->types && part)
            an->part_type = vm_types_find(vm->types, part);
        free(part);
        for (j = 0; j < 12; j++) {
            scratch = r_dbl(r);
            if (an)
                an->matrix[j] = scratch;
        }
        for (j = 0; j < 12; j++) {
            scratch = r_dbl(r);
            if (an)
                an->from[j] = scratch;
        }
        for (j = 0; j < 12; j++) {
            scratch = r_dbl(r);
            if (an)
                an->target[j] = scratch;
        }
        scratch = r_dbl(r);
        if (an)
            an->timer = scratch;
        j = r_int(r);
        if (an)
            an->armed = j;
    }
    o->morphed_dead = r_int(r);
    o->order_mode = r_int(r);
    o->globalised = r_int(r);
    o->side_override = r_int(r);
    o->team_gate = (unsigned)r_ulong(r);
    o->female = r_int(r);
    o->ntrails = r_int(r);
    for (i = 0; i < 2; i++) {
        r_vec(r, o->trail_offset[i]);
        o->trail_hist_n[i] = r_int(r);
        for (j = 0; j < 20; j++) {
            r_vec(r, o->trail_hist[i][j]);
            o->trail_col[i][j] = (unsigned)r_ulong(r);
            o->trail_size[i][j] = r_dbl(r);
        }
    }
    o->pitch_override = r_dbl(r);
    o->mirror = r_int(r);
    o->invuln_timer = r_long(r);
    o->mirror_timer = r_long(r);
    o->anim_counter = r_long(r);
    o->player_index = r_int(r);
    o->net_id = r_int(r);
    o->net_owner = r_int(r);
    o->net_replica = r_int(r);
    o->net_destroy_sent = r_int(r);
    o->fuel = r_dbl(r);
    o->fuel_rate = r_dbl(r);
    r_vec(r, o->colour);
    o->has_colour = r_int(r);
    o->fire_cooldown = r_long(r);
    o->secondary_cooldown = r_long(r);
    o->damage_counter = r_long(r);
    o->cannon_index = r_int(r);
    o->secondary_cannon_index = r_int(r);
    r_vec(r, o->gun_home);
    o->has_gun_home = r_int(r);
    o->distance_travelled = r_dbl(r);
    task_cursor = r_int(r);
    saved_cursor = r_int(r);
    o->task_head = r_tasklist(r, &b);
    o->saved_task_head = r_tasklist(r, &b);
    o->order_head = r_tasklist(r, &b);
    o->retired_order = r_tasklist(r, &b);
    if (task_cursor >= 0 && task_cursor < b.n)
        o->task = b.nodes[task_cursor];
    if (saved_cursor >= 0 && saved_cursor < b.n)
        o->saved_task = b.nodes[saved_cursor];
    nodebuild_resolve(&b);
    r_fix(r, (void **)&o->target, target_id);
    r_fix(r, (void **)&o->slave_master, slave_id);
    r_fix(r, (void **)&o->docked_to, docked_id);
    return o;
}

/* Free helpers mirroring vm_free's object/task arms (the
 * originals are static to mdl_vm.c). */
static void snap_task_free(VmTaskNode *node)
{
    while (node) {
        VmTaskNode *next = node->next;
        int i;
        cond_expr_free(&node->break_cond);
        cond_expr_free(&node->cond);
        for (i = 0; i < node->npoints; i++)
            vec_phrase_clear(&node->points[i]);
        free(node->points);
        snap_task_free(node->body);
        snap_task_free(node->else_body);
        asc_command_free(node->owned_cmd);
        free(node);
        node = next;
    }
}

static void snap_objects_free(Vm *vm)
{
    VmObject *o = vm->objects;
    while (o) {
        VmObject *next = o->next;
        snap_task_free(o->task_head);
        snap_task_free(o->saved_task_head);
        snap_task_free(o->order_head);
        snap_task_free(o->retired_order);
        free(o->type_name);
        free(o->label);
        free(o->operate);
        free(o->oncollision);
        free(o->armed_with);
        free(o->secondary_armed_with);
        free(o->attached_to);
        free(o->die_with);
        free(o->fixed_to);
        free(o->anim_nodes);
        free(o);
        o = next;
    }
    vm->objects = NULL;
    vm->nobjects = 0;
    vm->hero = NULL;
    vm->hero2 = NULL; /* batch 66 */
    vm->local_hero = NULL;
    vm->current = NULL;
}

/* ------------------------------------------------------------------ */
/* Whole-VM capture */

#define STAT_FIELDS(X) \
    X(instructions_executed) X(stub_calls) X(tasks_spawned) \
    X(task_nodes_executed) X(objects_created) \
    X(objects_destroyed) X(frames_run) X(unanswered_queries) \
    X(budget_overruns) X(proc_slot_overflows) X(shots_fired) \
    X(secondary_shots) X(damage_events) X(objects_moved) \
    X(projectiles_spawned) X(projectiles_hit) \
    X(projectiles_expired) X(projectiles_terrain) \
    X(projectile_kills) X(low_health_speech) X(morphs) \
    X(player_frames) X(slave_shots) X(camera_updates) \
    X(present_events) X(speech_started) X(messages_shown) \
    X(effects_spawned) X(sprites_spawned) X(wuf_spawned) \
    X(smoke_spawned) X(trail_nodes) X(explosions) \
    X(powerups_collected) X(operate_calls) \
    X(oncollision_calls) X(point_lights) X(body_collisions) \
    X(hero_deaths) X(hero2_deaths)

static void w_message(Wr *w, const VmMessageSlot *ms)
{
    w_int(w, ms->id);
    w_long(w, ms->duration);
    w_long(w, ms->age);
    w_int(w, ms->revealed);
    w_str(w, ms->text);
}

static void r_message(Rd *r, VmMessageSlot *ms)
{
    free(ms->text);
    memset(ms, 0, sizeof *ms);
    ms->id = r_int(r);
    ms->duration = r_long(r);
    ms->age = r_long(r);
    ms->revealed = r_int(r);
    ms->text = r_str(r);
}

int vm_snapshot_write(const char *path, const Vm *vm, int level)
{
    FILE *f = fopen(path, "w");
    Wr w;
    int i, j;
    const VmObject *o;
    if (!f)
        return 0;
    w.f = f;
    w.err = 0;
    /* Batch-12 header keys first (slot census compat). */
    fprintf(f, "incoming-cleanroom-snapshot %d\n"
               "level %d\nphase_count %ld\nscore %ld\n"
               "frame %ld\nhero_hp %.17g\n"
               "hero_pos %.17g %.17g %.17g\n",
            VM_SNAPSHOT_VERSION, level,
            vm->present.phase_count, vm->present.score,
            vm->framecount,
            vm->hero ? vm->hero->hitpoints : 0.0,
            vm->hero ? vm->hero->pos[0] : 0.0,
            vm->hero ? vm->hero->pos[1] : 0.0,
            vm->hero ? vm->hero->pos[2] : 0.0);
    w_tok(&w, "vmstate");
    w_int(&w, VM_SNAPSHOT_VERSION);
    w_int(&w, vm->nins);
    w_int(&w, vm->nprocs);
    /* VM scalars. */
    w_int(&w, vm->main_pc);
    w_int(&w, vm->main_done);
    w_int(&w, vm->next_object_id);
    w_int(&w, obj_id(vm->hero));
    w_int(&w, obj_id(vm->local_hero));
    w_int(&w, obj_id(vm->current));
    w_int(&w, vm->pending_player_state);
    w_ulong(&w, vm->flags);
    w_long(&w, vm->framecount);
    w_int(&w, vm->debug_overlay);
    w_long(&w, vm->timer);
    w_int(&w, vm->timer_armed);
    w_long(&w, vm->game_time_limit);
    w_long(&w, vm->game_time_elapsed);
    w_int(&w, vm->game_time_expired);
    w_long(&w, vm->rand_state);
    w_vec(&w, vm->waypoint);
    w_int(&w, vm->has_waypoint);
    w_int(&w, vm->ngen_points);
    for (i = 0; i < vm->ngen_points; i++)
        w_vec(&w, vm->gen_points[i]);
    w_int(&w, vm->gen_point_next);
    w_int(&w, vm->human_slot_next);
    w_int(&w, vm->nrefuel_pads);
    for (i = 0; i < vm->nrefuel_pads; i++)
        w_str(&w, vm->refuel_pads[i]);
    w_dbl(&w, vm->gravity);
    w_dbl(&w, vm->drag_coeff);
    w_int(&w, vm->projectile_next);
    w_int(&w, vm->effect_next);
    w_int(&w, vm->sprite_next);
    w_int(&w, vm->npoint_lights);
    w_int(&w, vm->point_light_next);
    for (i = 0; i < 8; i++) {
        w_vec(&w, vm->point_lights[i].pos);
        w_vec(&w, vm->point_lights[i].colour);
        w_dbl(&w, vm->point_lights[i].range);
        w_dbl(&w, vm->point_lights[i].intensity);
    }
    w_int(&w, vm->rope_state);
    for (i = 0; i < 14; i++) {
        w_vec(&w, vm->rope_pos[i]);
        w_vec(&w, vm->rope_vel[i]);
    }
    w_long(&w, vm->lives);
    w_int(&w, vm->multiplayer);
    w_int(&w, vm->split_screen); /* batch 66 */
    w_long(&w, vm->lives2);
    w_int(&w, vm->respawn2_active);
    w_long(&w, vm->respawn2_timer);
    w_int(&w, vm->respawn_active);
    w_long(&w, vm->respawn_timer);
    w_vec(&w, vm->death_pos);
    w_int(&w, vm->game_over);
    w_int(&w, vm->reload_pending);
    w_int(&w, vm->difficulty);
    w_ulong(&w, vm->cheats);
    for (i = 0; i < 2; i++) {
        w_dbl(&w, vm->input[i].axis_x);
        w_dbl(&w, vm->input[i].axis_y);
        w_ulong(&w, vm->input[i].buttons);
    }
    w_int(&w, vm->controls_locked);
#define WSTAT(field) w_long(&w, vm->stats.field);
    STAT_FIELDS(WSTAT)
#undef WSTAT
    w_int(&w, vm->nstub_names);
    for (i = 0; i < vm->nstub_names; i++) {
        w_str(&w, vm->stub_names[i]);
        w_long(&w, vm->stub_counts[i]);
    }
    /* Instruction runtime state (program itself is the
     * freshly compiled level's). */
    for (i = 0; i < vm->nins; i++) {
        const VmInstruction *ins = &vm->ins[i];
        w_int(&w, ins->state);
        w_long(&w, ins->loop_count);
        w_long(&w, ins->pause_remaining);
        w_long(&w, ins->cmd_counter);
        w_int(&w, ins->cmd_armed);
    }
    for (i = 0; i < vm->nprocs; i++) {
        const VmProcedure *p = &vm->procs[i];
        w_str(&w, p->name);
        w_int(&w, p->pc);
        w_int(&w, p->active);
        w_int(&w, p->spawned);
        w_int(&w, p->terminated);
        w_long(&w, p->loops_done);
        w_long(&w, p->terminate_after);
    }
    /* Objects in list order. */
    w_int(&w, vm->nobjects);
    for (o = vm->objects; o; o = o->next)
        w_object(&w, o);
    /* Camera + camera task. */
    {
        const VmCamera *c = &vm->camera;
        NodeMap m;
        memset(&m, 0, sizeof m);
        nodemap_collect(&m, vm->camera_task_head);
        w_int(&w, c->mode);
        w_int(&w, c->saved_mode);
        w_vec(&w, c->pos);
        w_vec(&w, c->forward);
        w_vec(&w, c->up);
        w_vec(&w, c->offset);
        w_int(&w, c->has_offset);
        w_int(&w, obj_id(c->attached));
        w_int(&w, obj_id(c->focus));
        w_vec(&w, c->focus_point);
        w_int(&w, c->has_focus_point);
        w_dbl(&w, c->dolly);
        w_dbl(&w, c->dolly_speed);
        w_long(&w, c->locked);
        w_int(&w, nodemap_find(&m, vm->camera_task));
        w_tasklist(&w, &m, vm->camera_task_head);
        free(m.nodes);
    }
    /* Projectiles / effects / sprites. */
    for (i = 0; i < VM_PROJECTILE_POOL; i++) {
        const VmProjectile *p = &vm->projectiles[i];
        w_int(&w, p->active);
        w_vec(&w, p->pos);
        w_vec(&w, p->vel);
        w_long(&w, p->lifetime);
        w_long(&w, p->age);
        w_dbl(&w, p->damage);
        w_str(&w, p->weapon ? p->weapon->name : NULL);
        w_int(&w, obj_id(p->shooter));
        w_int(&w, obj_id(p->target));
        w_int(&w, p->side);
        w_int(&w, p->secondary);
        w_dbl(&w, p->spin);
        w_int(&w, p->net_visual);
    }
    for (i = 0; i < VM_EFFECT_POOL; i++) {
        const VmEffect *e = &vm->effects[i];
        w_int(&w, e->active);
        w_int(&w, e->kind);
        w_long(&w, e->life);
        w_vec(&w, e->pos);
        w_vec(&w, e->vel);
        w_dbl(&w, e->scale);
        w_ulong(&w, e->colour);
        for (j = 0; j < 9; j++)
            w_dbl(&w, e->basis[j]);
        w_int(&w, e->nfrags);
        for (j = 0; j < e->nfrags; j++) {
            int k;
            w_vec(&w, e->frags[j].pos);
            w_vec(&w, e->frags[j].vel);
            for (k = 0; k < 3; k++)
                w_vec(&w, e->frags[j].v[k]);
        }
        w_int(&w, e->nfrag_verts);
        for (j = 0; j < e->nfrag_verts * 3; j++)
            w_dbl(&w, e->frag_verts[j]);
        for (j = 0; j < e->nfrag_verts * 3; j++)
            w_dbl(&w, e->frag_vels[j]);
        w_int(&w, e->nfrag_faces);
        for (j = 0; j < e->nfrag_faces; j++) {
            w_int(&w, e->frag_faces[j][0]);
            w_int(&w, e->frag_faces[j][1]);
            w_int(&w, e->frag_faces[j][2]);
        }
    }
    for (i = 0; i < VM_SPRITE_POOL; i++) {
        const VmSprite *s = &vm->sprites[i];
        w_int(&w, s->active);
        w_int(&w, s->kind);
        w_long(&w, s->life);
        w_long(&w, s->life_init);
        w_vec(&w, s->pos);
        w_vec(&w, s->vel);
        w_dbl(&w, s->size);
        w_dbl(&w, s->growth);
        w_dbl(&w, s->rot);
        w_dbl(&w, s->rot_rate);
        w_int(&w, s->cell);
        w_long(&w, s->frame_period);
        w_long(&w, s->frame_timer);
        w_ulong(&w, s->colour);
    }
    /* Present state (language tables excluded). */
    {
        const VmPresent *pr = &vm->present;
        w_int(&w, pr->hud_on);
        w_int(&w, pr->map_on);
        w_dbl(&w, pr->map_cx);
        w_dbl(&w, pr->map_cz);
        w_dbl(&w, pr->map_range);
        w_dbl(&w, pr->map_yaw);
        w_dbl(&w, pr->map_pitch);
        w_dbl(&w, pr->map_dist);
        w_int(&w, pr->map_dragging);
        w_dbl(&w, pr->map_drag_x0);
        w_dbl(&w, pr->map_drag_z0);
        w_dbl(&w, pr->map_drag_x1);
        w_dbl(&w, pr->map_drag_z1);
        w_long(&w, pr->map_selected);
        w_int(&w, pr->n_map_selection);
        for (i = 0; i < 32; i++)
            w_int(&w, obj_id(pr->map_selection[i]));
        w_int(&w, pr->map_kamikaze);
        w_int(&w, obj_id(pr->map_primary));
        w_int(&w, obj_id(pr->map_attacker));
        w_int(&w, obj_id(pr->map_focus));
        w_int(&w, obj_id(pr->map_hover));
        w_int(&w, obj_id(pr->map_snap));
        w_int(&w, pr->map_hover_class);
        w_dbl(&w, pr->map_cursor_x);
        w_dbl(&w, pr->map_cursor_z);
        w_int(&w, pr->map_menu_open);
        w_int(&w, obj_id(pr->map_menu_unit));
        w_int(&w, pr->map_menu_row);
        w_long(&w, pr->map_marker_frames);
        w_dbl(&w, pr->map_marker_x);
        w_dbl(&w, pr->map_marker_z);
        w_int(&w, pr->map_ack_last);
        w_ulong(&w, pr->map_rng);
        w_int(&w, pr->map_zoom_pct);
        w_ulong(&w, pr->map_toggles);
        w_int(&w, pr->map_mouse_x);
        w_int(&w, pr->map_mouse_y);
        w_int(&w, pr->map_toolbar_hover);
        w_long(&w, pr->phase_count);
        w_long(&w, pr->score);
        w_long(&w, pr->player_score[0]);
        w_long(&w, pr->player_score[1]);
        w_int(&w, obj_id(pr->objective));
        w_str(&w, pr->objective_label);
        w_int(&w, pr->ncritical);
        for (i = 0; i < pr->ncritical; i++)
            w_str(&w, pr->critical_groups[i]);
        w_message(&w, &pr->message);
        w_message(&w, &pr->message2);
        w_str(&w, pr->banner_text);
        w_long(&w, pr->banner_frames);
        w_str(&w, pr->speech_name);
        w_long(&w, pr->speech_until);
        w_int(&w, pr->speech_active);
        w_int(&w, pr->cd_track);
        w_int(&w, pr->music_enabled);
        w_int(&w, pr->cd_cycle);
        w_ulong(&w, pr->cd_mask);
        w_int(&w, pr->mission_failed);
        w_int(&w, pr->fail_complete);
        w_int(&w, pr->fail_death);
        w_long(&w, pr->next_level);
        w_int(&w, pr->earth_kill_active);
        w_long(&w, pr->earth_kill_frames);
        w_long(&w, pr->fade_alpha);
        w_int(&w, pr->nstandings);
        for (i = 0; i < 32; i++) {
            w_str(&w, pr->standings_name[i]);
            w_long(&w, pr->standings_score[i]);
        }
        w_long(&w, pr->on_victory);
        w_long(&w, pr->on_failure);
        for (i = 0; i < VM_PRESENT_WAVES; i++) {
            w_vec(&w, pr->waves[i].pos);
            w_int(&w, pr->waves[i].type);
            w_long(&w, pr->waves[i].age);
            w_int(&w, pr->waves[i].active);
        }
        w_int(&w, pr->wave_next);
        w_long(&w, pr->warnings);
    }
    /* Environment overrides. */
    {
        const VmEnv *e = &vm->env;
        w_int(&w, e->has_fog);
        w_vec(&w, e->fog);
        w_dbl(&w, e->fog_near);
        w_dbl(&w, e->fog_far);
        w_int(&w, e->has_ambient);
        w_vec(&w, e->ambiance);
        w_vec(&w, e->amb_delta);
        w_long(&w, e->amb_frames);
        w_int(&w, e->has_direct);
        w_vec(&w, e->direct);
        w_vec(&w, e->direct_from);
        for (i = 0; i < 6; i++)
            w_dbl(&w, e->dir_delta[i]);
        w_long(&w, e->dir_frames);
        w_int(&w, e->has_sky);
        w_int(&w, e->sky_flat);
        w_str(&w, e->sky_texture);
        for (i = 0; i < 8; i++) {
            w_vec(&w, e->sky_rgb[i]);
            w_vec(&w, e->sky_delta[i]);
        }
        w_int(&w, e->nsky_rgb);
        w_long(&w, e->sky_frames);
        w_dbl(&w, e->cloud_grey);
        w_dbl(&w, e->cloud_grey_delta);
        w_int(&w, e->has_cloud_grey);
    }
    /* Terrain tile marks (cutland/waterfill); heights are
     * static level data. */
    w_int(&w, vm->terrain.tiles ? 1 : 0);
    if (vm->terrain.tiles) {
        if (fprintf(f, "\n") < 0)
            w.err = 1;
        for (i = 0; i < 128 * 128 && !w.err; i++)
            if (fprintf(f, "%04x", vm->terrain.tiles[i]) < 0)
                w.err = 1;
        if (fprintf(f, " ") < 0)
            w.err = 1;
    }
    w_tok(&w, "endstate");
    if (fprintf(f, "\n") < 0)
        w.err = 1;
    if (fclose(f) != 0)
        w.err = 1;
    return !w.err;
}

/* ------------------------------------------------------------------ */
/* Restore */

static char *slurp(const char *path)
{
    FILE *f = fopen(path, "rb");
    long n;
    char *buf;
    if (!f)
        return NULL;
    if (fseek(f, 0, SEEK_END) != 0 || (n = ftell(f)) < 0 ||
        fseek(f, 0, SEEK_SET) != 0) {
        fclose(f);
        return NULL;
    }
    buf = malloc((size_t)n + 1);
    if (!buf) {
        fclose(f);
        return NULL;
    }
    if (n > 0 && fread(buf, 1, (size_t)n, f) != (size_t)n) {
        free(buf);
        fclose(f);
        return NULL;
    }
    buf[n] = 0;
    fclose(f);
    return buf;
}

/* Parse the header + vmstate counts; leaves rd positioned
 * just after the counts when keep_rd is set. */
static int parse_header(Rd *r, int *level, int *nins,
                        int *nprocs)
{
    int version, lv = -1;
    r_expect(r, "incoming-cleanroom-snapshot");
    version = r_int(r);
    if (version != VM_SNAPSHOT_VERSION)
        r->err = 1;
    /* Header keys until vmstate. */
    for (;;) {
        const char *key = r_tok(r);
        if (r->err)
            return 0;
        if (strcmp(key, "vmstate") == 0)
            break;
        if (strcmp(key, "level") == 0)
            lv = r_int(r);
        else if (strcmp(key, "phase_count") == 0 ||
                 strcmp(key, "score") == 0 ||
                 strcmp(key, "frame") == 0 ||
                 strcmp(key, "hero_hp") == 0)
            (void)r_tok(r);
        else if (strcmp(key, "hero_pos") == 0) {
            (void)r_tok(r);
            (void)r_tok(r);
            (void)r_tok(r);
        } else {
            r->err = 1;
            return 0;
        }
    }
    if (r_int(r) != VM_SNAPSHOT_VERSION)
        r->err = 1;
    if (level)
        *level = lv;
    if (nins)
        *nins = r_int(r);
    else
        (void)r_int(r);
    if (nprocs)
        *nprocs = r_int(r);
    else
        (void)r_int(r);
    return !r->err;
}

int vm_snapshot_peek(const char *path, int *level, int *nins,
                     int *nprocs)
{
    Rd r;
    int ok;
    memset(&r, 0, sizeof r);
    r.buf = slurp(path);
    if (!r.buf)
        return 0;
    r.pos = r.buf;
    ok = parse_header(&r, level, nins, nprocs);
    free(r.tok);
    free(r.buf);
    return ok;
}

int vm_snapshot_read(const char *path, Vm *vm, int *level_out)
{
    Rd r;
    int level = -1, nins = -1, nprocs = -1;
    int i, j, hero_id, local_id, current_id, nobjects;
    VmObject **tail;
    memset(&r, 0, sizeof r);
    r.buf = slurp(path);
    if (!r.buf)
        return 0;
    r.pos = r.buf;
    if (!parse_header(&r, &level, &nins, &nprocs) ||
        nins != vm->nins || nprocs != vm->nprocs) {
        free(r.tok);
        free(r.buf);
        return 0;
    }
    if (level_out)
        *level_out = level;

    /* Drop current dynamic state (fresh level load). */
    snap_objects_free(vm);
    snap_task_free(vm->camera_task_head);
    vm->camera_task_head = NULL;
    vm->camera_task = NULL;
    free(vm->gen_points);
    vm->gen_points = NULL;
    vm->ngen_points = vm->gen_points_cap = 0;
    for (i = 0; i < vm->nrefuel_pads; i++)
        free(vm->refuel_pads[i]);
    free(vm->refuel_pads);
    vm->refuel_pads = NULL;
    vm->nrefuel_pads = vm->refuel_pads_cap = 0;
    for (i = 0; i < vm->nstub_names; i++)
        free(vm->stub_names[i]);
    free(vm->stub_names);
    free(vm->stub_counts);
    vm->stub_names = NULL;
    vm->stub_counts = NULL;
    vm->nstub_names = vm->stub_names_cap = 0;
    for (i = 0; i < VM_EFFECT_POOL; i++)
        vm_effect_free_fragments(&vm->effects[i]);
    vm_present_clear_events(vm);
    free(vm->present.objective_label);
    vm->present.objective_label = NULL;
    vm->present.objective = NULL;
    for (i = 0; i < vm->present.ncritical; i++)
        free(vm->present.critical_groups[i]);
    free(vm->present.critical_groups);
    vm->present.critical_groups = NULL;
    vm->present.ncritical = vm->present.critical_cap = 0;
    free(vm->present.banner_text);
    vm->present.banner_text = NULL;
    free(vm->present.speech_name);
    vm->present.speech_name = NULL;
    free(vm->env.sky_texture);
    vm->env.sky_texture = NULL;

    vm->main_pc = r_int(&r);
    vm->main_done = r_int(&r);
    vm->next_object_id = r_int(&r);
    hero_id = r_int(&r);
    local_id = r_int(&r);
    current_id = r_int(&r);
    vm->pending_player_state = r_int(&r);
    vm->flags = (unsigned)r_ulong(&r);
    vm->framecount = r_long(&r);
    vm->debug_overlay = r_int(&r);
    vm->timer = r_long(&r);
    vm->timer_armed = r_int(&r);
    vm->game_time_limit = r_long(&r);
    vm->game_time_elapsed = r_long(&r);
    vm->game_time_expired = r_int(&r);
    vm->rand_state = r_long(&r);
    r_vec(&r, vm->waypoint);
    vm->has_waypoint = r_int(&r);
    vm->ngen_points = r_int(&r);
    if (vm->ngen_points < 0 || vm->ngen_points > 100000) {
        r.err = 1;
        vm->ngen_points = 0;
    }
    if (vm->ngen_points > 0) {
        vm->gen_points = calloc((size_t)vm->ngen_points,
                                sizeof *vm->gen_points);
        if (!vm->gen_points)
            r.err = 1;
        else
            vm->gen_points_cap = vm->ngen_points;
    }
    for (i = 0; i < vm->ngen_points; i++) {
        double scratch[3];
        r_vec(&r, scratch);
        if (vm->gen_points)
            memcpy(vm->gen_points[i], scratch, sizeof scratch);
    }
    vm->gen_point_next = r_int(&r);
    vm->human_slot_next = r_int(&r);
    vm->nrefuel_pads = r_int(&r);
    if (vm->nrefuel_pads < 0 || vm->nrefuel_pads > 100000) {
        r.err = 1;
        vm->nrefuel_pads = 0;
    }
    if (vm->nrefuel_pads > 0) {
        vm->refuel_pads = calloc((size_t)vm->nrefuel_pads,
                                 sizeof *vm->refuel_pads);
        if (!vm->refuel_pads)
            r.err = 1;
        else
            vm->refuel_pads_cap = vm->nrefuel_pads;
    }
    for (i = 0; i < vm->nrefuel_pads; i++) {
        char *s = r_str(&r);
        if (vm->refuel_pads)
            vm->refuel_pads[i] = s;
        else
            free(s);
    }
    vm->gravity = r_dbl(&r);
    vm->drag_coeff = r_dbl(&r);
    vm->projectile_next = r_int(&r);
    vm->effect_next = r_int(&r);
    vm->sprite_next = r_int(&r);
    vm->npoint_lights = r_int(&r);
    vm->point_light_next = r_int(&r);
    for (i = 0; i < 8; i++) {
        r_vec(&r, vm->point_lights[i].pos);
        r_vec(&r, vm->point_lights[i].colour);
        vm->point_lights[i].range = r_dbl(&r);
        vm->point_lights[i].intensity = r_dbl(&r);
    }
    vm->rope_state = r_int(&r);
    for (i = 0; i < 14; i++) {
        r_vec(&r, vm->rope_pos[i]);
        r_vec(&r, vm->rope_vel[i]);
    }
    vm->lives = r_long(&r);
    vm->multiplayer = r_int(&r);
    vm->split_screen = r_int(&r); /* batch 66 */
    vm->lives2 = r_long(&r);
    vm->respawn2_active = r_int(&r);
    vm->respawn2_timer = r_long(&r);
    vm->respawn_active = r_int(&r);
    vm->respawn_timer = r_long(&r);
    r_vec(&r, vm->death_pos);
    vm->game_over = r_int(&r);
    vm->reload_pending = r_int(&r);
    vm->difficulty = r_int(&r);
    vm->cheats = (unsigned)r_ulong(&r);
    for (i = 0; i < 2; i++) {
        vm->input[i].axis_x = r_dbl(&r);
        vm->input[i].axis_y = r_dbl(&r);
        vm->input[i].buttons = (unsigned)r_ulong(&r);
    }
    vm->controls_locked = r_int(&r);
#define RSTAT(field) vm->stats.field = r_long(&r);
    STAT_FIELDS(RSTAT)
#undef RSTAT
    vm->nstub_names = r_int(&r);
    if (vm->nstub_names < 0 || vm->nstub_names > 100000) {
        r.err = 1;
        vm->nstub_names = 0;
    }
    if (vm->nstub_names > 0) {
        vm->stub_names = calloc((size_t)vm->nstub_names,
                                sizeof *vm->stub_names);
        vm->stub_counts = calloc((size_t)vm->nstub_names,
                                 sizeof *vm->stub_counts);
        if (!vm->stub_names || !vm->stub_counts)
            r.err = 1;
        else
            vm->stub_names_cap = vm->nstub_names;
    }
    for (i = 0; i < vm->nstub_names; i++) {
        char *s = r_str(&r);
        long c = r_long(&r);
        if (vm->stub_names) {
            vm->stub_names[i] = s;
            vm->stub_counts[i] = c;
        } else
            free(s);
    }
    for (i = 0; i < vm->nins; i++) {
        VmInstruction *ins = &vm->ins[i];
        ins->state = r_int(&r);
        ins->loop_count = r_long(&r);
        ins->pause_remaining = r_long(&r);
        ins->cmd_counter = r_long(&r);
        ins->cmd_armed = r_int(&r);
    }
    for (i = 0; i < vm->nprocs; i++) {
        VmProcedure *p = &vm->procs[i];
        char *name = r_str(&r);
        if (name && p->name && strcmp(name, p->name) != 0)
            r.err = 1; /* different mission than snapshot */
        free(name);
        p->pc = r_int(&r);
        p->active = r_int(&r);
        p->spawned = r_int(&r);
        p->terminated = r_int(&r);
        p->loops_done = r_long(&r);
        p->terminate_after = r_long(&r);
    }
    nobjects = r_int(&r);
    if (nobjects < 0 || nobjects > 100000) {
        r.err = 1;
        nobjects = 0;
    }
    r.by_id = calloc((size_t)(nobjects > 0 ? nobjects : 1),
                     sizeof *r.by_id);
    if (!r.by_id)
        r.err = 1;
    r.nby_id = nobjects;
    tail = &vm->objects;
    for (i = 0; i < nobjects; i++) {
        VmObject *o = r_object(&r, vm);
        if (!o) {
            r.err = 1;
            break;
        }
        *tail = o;
        tail = &o->next;
        if (r.by_id)
            r.by_id[i] = o;
    }
    vm->nobjects = nobjects;
    /* Camera + camera task. */
    {
        VmCamera *c = &vm->camera;
        NodeBuild b;
        int cursor, attached_id, focus_id;
        memset(&b, 0, sizeof b);
        c->mode = r_int(&r);
        c->saved_mode = r_int(&r);
        r_vec(&r, c->pos);
        r_vec(&r, c->forward);
        r_vec(&r, c->up);
        r_vec(&r, c->offset);
        c->has_offset = r_int(&r);
        attached_id = r_int(&r);
        focus_id = r_int(&r);
        r_vec(&r, c->focus_point);
        c->has_focus_point = r_int(&r);
        c->dolly = r_dbl(&r);
        c->dolly_speed = r_dbl(&r);
        c->locked = r_long(&r);
        cursor = r_int(&r);
        vm->camera_task_head = r_tasklist(&r, &b);
        if (cursor >= 0 && cursor < b.n)
            vm->camera_task = b.nodes[cursor];
        nodebuild_resolve(&b);
        r_fix(&r, (void **)&c->attached, attached_id);
        r_fix(&r, (void **)&c->focus, focus_id);
    }
    for (i = 0; i < VM_PROJECTILE_POOL; i++) {
        VmProjectile *p = &vm->projectiles[i];
        char *weapon;
        int shooter_id, target_id;
        memset(p, 0, sizeof *p);
        p->active = r_int(&r);
        r_vec(&r, p->pos);
        r_vec(&r, p->vel);
        p->lifetime = r_long(&r);
        p->age = r_long(&r);
        p->damage = r_dbl(&r);
        weapon = r_str(&r);
        p->weapon = (vm->types && weapon)
                        ? vm_types_find(vm->types, weapon)
                        : NULL;
        free(weapon);
        shooter_id = r_int(&r);
        target_id = r_int(&r);
        p->side = r_int(&r);
        p->secondary = r_int(&r);
        p->spin = r_dbl(&r);
        p->net_visual = r_int(&r);
        r_fix(&r, (void **)&p->shooter, shooter_id);
        r_fix(&r, (void **)&p->target, target_id);
    }
    for (i = 0; i < VM_EFFECT_POOL; i++) {
        VmEffect *e = &vm->effects[i];
        memset(e, 0, sizeof *e);
        e->active = r_int(&r);
        e->kind = r_int(&r);
        e->life = r_long(&r);
        r_vec(&r, e->pos);
        r_vec(&r, e->vel);
        e->scale = r_dbl(&r);
        e->colour = (unsigned)r_ulong(&r);
        for (j = 0; j < 9; j++)
            e->basis[j] = r_dbl(&r);
        e->nfrags = r_int(&r);
        if (e->nfrags < 0 || e->nfrags > 100000) {
            r.err = 1;
            e->nfrags = 0;
        }
        if (e->nfrags > 0) {
            e->frags = calloc((size_t)e->nfrags, sizeof *e->frags);
            if (!e->frags)
                r.err = 1;
        }
        for (j = 0; j < e->nfrags; j++) {
            VmFragment scratch;
            int k;
            memset(&scratch, 0, sizeof scratch);
            r_vec(&r, scratch.pos);
            r_vec(&r, scratch.vel);
            for (k = 0; k < 3; k++)
                r_vec(&r, scratch.v[k]);
            if (e->frags)
                e->frags[j] = scratch;
        }
        e->nfrag_verts = r_int(&r);
        if (e->nfrag_verts < 0 || e->nfrag_verts > 1000000) {
            r.err = 1;
            e->nfrag_verts = 0;
        }
        if (e->nfrag_verts > 0) {
            e->frag_verts = calloc((size_t)e->nfrag_verts * 3,
                                   sizeof *e->frag_verts);
            e->frag_vels = calloc((size_t)e->nfrag_verts * 3,
                                  sizeof *e->frag_vels);
            if (!e->frag_verts || !e->frag_vels)
                r.err = 1;
        }
        for (j = 0; j < e->nfrag_verts * 3; j++) {
            double v = r_dbl(&r);
            if (e->frag_verts)
                e->frag_verts[j] = v;
        }
        for (j = 0; j < e->nfrag_verts * 3; j++) {
            double v = r_dbl(&r);
            if (e->frag_vels)
                e->frag_vels[j] = v;
        }
        e->nfrag_faces = r_int(&r);
        if (e->nfrag_faces < 0 || e->nfrag_faces > 1000000) {
            r.err = 1;
            e->nfrag_faces = 0;
        }
        if (e->nfrag_faces > 0) {
            e->frag_faces = calloc((size_t)e->nfrag_faces,
                                   sizeof *e->frag_faces);
            if (!e->frag_faces)
                r.err = 1;
        }
        for (j = 0; j < e->nfrag_faces; j++) {
            int a = r_int(&r), bb = r_int(&r), cc = r_int(&r);
            if (e->frag_faces) {
                e->frag_faces[j][0] = a;
                e->frag_faces[j][1] = bb;
                e->frag_faces[j][2] = cc;
            }
        }
    }
    for (i = 0; i < VM_SPRITE_POOL; i++) {
        VmSprite *s = &vm->sprites[i];
        memset(s, 0, sizeof *s);
        s->active = r_int(&r);
        s->kind = r_int(&r);
        s->life = r_long(&r);
        s->life_init = r_long(&r);
        r_vec(&r, s->pos);
        r_vec(&r, s->vel);
        s->size = r_dbl(&r);
        s->growth = r_dbl(&r);
        s->rot = r_dbl(&r);
        s->rot_rate = r_dbl(&r);
        s->cell = r_int(&r);
        s->frame_period = r_long(&r);
        s->frame_timer = r_long(&r);
        s->colour = (unsigned)r_ulong(&r);
    }
    /* Present. */
    {
        VmPresent *pr = &vm->present;
        int objective_id;
        pr->hud_on = r_int(&r);
        pr->map_on = r_int(&r);
        pr->map_cx = r_dbl(&r);
        pr->map_cz = r_dbl(&r);
        pr->map_range = r_dbl(&r);
        pr->map_yaw = r_dbl(&r);
        pr->map_pitch = r_dbl(&r);
        pr->map_dist = r_dbl(&r);
        pr->map_dragging = r_int(&r);
        pr->map_drag_x0 = r_dbl(&r);
        pr->map_drag_z0 = r_dbl(&r);
        pr->map_drag_x1 = r_dbl(&r);
        pr->map_drag_z1 = r_dbl(&r);
        pr->map_selected = r_long(&r);
        pr->n_map_selection = r_int(&r);
        for (i = 0; i < 32; i++) {
            int id = r_int(&r);
            r_fix(&r, (void **)&pr->map_selection[i], id);
        }
        pr->map_kamikaze = r_int(&r);
        {
            int id;
            id = r_int(&r);
            r_fix(&r, (void **)&pr->map_primary, id);
            id = r_int(&r);
            r_fix(&r, (void **)&pr->map_attacker, id);
            id = r_int(&r);
            r_fix(&r, (void **)&pr->map_focus, id);
            id = r_int(&r);
            r_fix(&r, (void **)&pr->map_hover, id);
            id = r_int(&r);
            r_fix(&r, (void **)&pr->map_snap, id);
        }
        pr->map_hover_class = r_int(&r);
        pr->map_cursor_x = r_dbl(&r);
        pr->map_cursor_z = r_dbl(&r);
        pr->map_menu_open = r_int(&r);
        {
            int id = r_int(&r);
            r_fix(&r, (void **)&pr->map_menu_unit, id);
        }
        pr->map_menu_row = r_int(&r);
        pr->map_marker_frames = r_long(&r);
        pr->map_marker_x = r_dbl(&r);
        pr->map_marker_z = r_dbl(&r);
        pr->map_ack_last = r_int(&r);
        pr->map_rng = (unsigned)r_ulong(&r);
        pr->map_zoom_pct = r_int(&r);
        pr->map_toggles = (unsigned)r_ulong(&r);
        pr->map_mouse_x = r_int(&r);
        pr->map_mouse_y = r_int(&r);
        pr->map_toolbar_hover = r_int(&r);
        pr->phase_count = r_long(&r);
        pr->score = r_long(&r);
        pr->player_score[0] = r_long(&r);
        pr->player_score[1] = r_long(&r);
        objective_id = r_int(&r);
        r_fix(&r, (void **)&pr->objective, objective_id);
        pr->objective_label = r_str(&r);
        pr->ncritical = r_int(&r);
        if (pr->ncritical < 0 || pr->ncritical > 100000) {
            r.err = 1;
            pr->ncritical = 0;
        }
        if (pr->ncritical > 0) {
            pr->critical_groups =
                calloc((size_t)pr->ncritical,
                       sizeof *pr->critical_groups);
            if (!pr->critical_groups)
                r.err = 1;
            else
                pr->critical_cap = pr->ncritical;
        }
        for (i = 0; i < pr->ncritical; i++) {
            char *s = r_str(&r);
            if (pr->critical_groups)
                pr->critical_groups[i] = s;
            else
                free(s);
        }
        r_message(&r, &pr->message);
        r_message(&r, &pr->message2);
        pr->banner_text = r_str(&r);
        pr->banner_frames = r_long(&r);
        pr->speech_name = r_str(&r);
        pr->speech_until = r_long(&r);
        pr->speech_active = r_int(&r);
        pr->cd_track = r_int(&r);
        pr->music_enabled = r_int(&r);
        pr->cd_cycle = r_int(&r);
        pr->cd_mask = (unsigned)r_ulong(&r);
        pr->mission_failed = r_int(&r);
        pr->fail_complete = r_int(&r);
        pr->fail_death = r_int(&r);
        pr->next_level = r_long(&r);
        pr->earth_kill_active = r_int(&r);
        pr->earth_kill_frames = r_long(&r);
        pr->fade_alpha = r_long(&r);
        pr->nstandings = r_int(&r);
        for (i = 0; i < 32; i++) {
            char *s = r_str(&r);
            long sc = r_long(&r);
            snprintf(pr->standings_name[i],
                     sizeof pr->standings_name[i], "%s",
                     s ? s : "");
            free(s);
            pr->standings_score[i] = sc;
        }
        pr->on_victory = r_long(&r);
        pr->on_failure = r_long(&r);
        for (i = 0; i < VM_PRESENT_WAVES; i++) {
            r_vec(&r, pr->waves[i].pos);
            pr->waves[i].type = r_int(&r);
            pr->waves[i].age = r_long(&r);
            pr->waves[i].active = r_int(&r);
        }
        pr->wave_next = r_int(&r);
        pr->warnings = r_long(&r);
    }
    /* Environment. */
    {
        VmEnv *e = &vm->env;
        e->has_fog = r_int(&r);
        r_vec(&r, e->fog);
        e->fog_near = r_dbl(&r);
        e->fog_far = r_dbl(&r);
        e->has_ambient = r_int(&r);
        r_vec(&r, e->ambiance);
        r_vec(&r, e->amb_delta);
        e->amb_frames = r_long(&r);
        e->has_direct = r_int(&r);
        r_vec(&r, e->direct);
        r_vec(&r, e->direct_from);
        for (i = 0; i < 6; i++)
            e->dir_delta[i] = r_dbl(&r);
        e->dir_frames = r_long(&r);
        e->has_sky = r_int(&r);
        e->sky_flat = r_int(&r);
        e->sky_texture = r_str(&r);
        for (i = 0; i < 8; i++) {
            r_vec(&r, e->sky_rgb[i]);
            r_vec(&r, e->sky_delta[i]);
        }
        e->nsky_rgb = r_int(&r);
        e->sky_frames = r_long(&r);
        e->cloud_grey = r_dbl(&r);
        e->cloud_grey_delta = r_dbl(&r);
        e->has_cloud_grey = r_int(&r);
    }
    /* Terrain tiles. */
    if (r_int(&r)) {
        const char *hex = r_tok(&r);
        if (!r.err) {
            if (strlen(hex) != (size_t)128 * 128 * 4)
                r.err = 1;
            else {
                if (!vm->terrain.tiles)
                    vm->terrain.tiles =
                        calloc(128 * 128, sizeof *vm->terrain.tiles);
                if (!vm->terrain.tiles)
                    r.err = 1;
                else
                    for (i = 0; i < 128 * 128; i++) {
                        int v = 0, k;
                        for (k = 0; k < 4; k++) {
                            int hv = hexval(hex[i * 4 + k]);
                            if (hv < 0)
                                r.err = 1;
                            v = v * 16 + (hv < 0 ? 0 : hv);
                        }
                        vm->terrain.tiles[i] =
                            (unsigned short)v;
                    }
            }
        }
    }
    r_expect(&r, "endstate");

    /* Resolve object references by id. */
    r_fix(&r, (void **)&vm->hero, hero_id);
    /* Batch 66: hero2 relinks from the object flag. */
    vm->hero2 = NULL;
    for (i = 0; i < r.nby_id; i++)
        if (r.by_id && r.by_id[i] && r.by_id[i]->hero == 2)
            vm->hero2 = r.by_id[i];
    r_fix(&r, (void **)&vm->local_hero, local_id);
    r_fix(&r, (void **)&vm->current, current_id);
    while (r.fixes) {
        Fix *fx = r.fixes;
        VmObject *found = NULL;
        r.fixes = fx->next;
        for (i = 0; i < r.nby_id; i++)
            if (r.by_id && r.by_id[i] &&
                r.by_id[i]->id == fx->id) {
                found = r.by_id[i];
                break;
            }
        *fx->slot = found;
        free(fx);
    }
    free(r.by_id);
    free(r.tok);
    free(r.buf);
    return !r.err;
}
