/* mdl_vm.c — mission instruction execution core.
 *
 * Retail model (docs/VM.md): .mdl compiles into a flat instruction
 * array {state, handler, data size, data}, cap 2,000; state 1 =
 * ready, 3 = done.  if/do/wait_until data begins with a 0x4c-byte
 * compiled condition; if stores its jump target at data+0x4c, do
 * stores body-start index, loop kind (0 forever, 1 while, 2 until,
 * 3 for) and the for-counter after it.  A walker steps the array,
 * handlers redirect its next index on jumps, and loop-back resets
 * the body-start instruction to state 1.  Task blocks compile to
 * linked nodes {handler, next, break-condition, condition, ...};
 * the owning object carries the current node (+0x44) and a state
 * byte (+0x50).
 *
 * This file mirrors those roles and state transitions over the
 * batch-3 command tree.  Commands whose semantics are not yet
 * decompiled dispatch to a named, counted stub callback.
 * Module name is ours.
 */
#include "vm.h"
#include "net.h"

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

static const char *arg_string(const AscCommand *cmd, int i)
{
    if (i < cmd->nargs && cmd->args[i].kind == ASC_ARG_STRING)
        return cmd->args[i].text;
    return NULL;
}

static const char *arg_word(const AscCommand *cmd, int i)
{
    if (i < cmd->nargs && cmd->args[i].kind == ASC_ARG_WORD)
        return cmd->args[i].text;
    return NULL;
}

static double arg_number(const AscCommand *cmd, int i, double fallback)
{
    if (i < cmd->nargs && cmd->args[i].kind == ASC_ARG_NUMBER &&
        cmd->args[i].has_num)
        return cmd->args[i].num;
    return fallback;
}

static int kw_is(const AscCommand *cmd, const char *kw)
{
    return strcmp(cmd->keyword, kw) == 0;
}

static int execute_command(Vm *vm, const AscCommand *cmd,
                           VmObject *object, long *counter,
                           int *armed);

/* ------------------------------------------------------------------ */
/* Compilation: command tree -> flat instructions */

static VmInstruction *emit(Vm *vm, InsKind kind, const AscCommand *cmd)
{
    VmInstruction *ins;
    if (vm->nins == vm->ins_cap) {
        int cap = vm->ins_cap ? vm->ins_cap * 2 : 256;
        vm->ins = realloc(vm->ins, (size_t)cap * sizeof *vm->ins);
        vm->ins_cap = cap;
    }
    ins = &vm->ins[vm->nins++];
    memset(ins, 0, sizeof *ins);
    ins->kind = kind;
    ins->state = 1;
    ins->cmd = cmd;
    ins->target = -1;
    ins->terminate_after = -1;
    ins->pause_remaining = -1;
    ins->line = cmd ? cmd->line : 0;
    return ins;
}

static int compile_block(Vm *vm, AscCommand **cmds, int ncmds);
static VmTaskNode *compile_task_list(Vm *vm, AscCommand **cmds,
                                     int ncmds);

static int compile_condition(Vm *vm, VmInstruction *ins,
                             const AscCommand *cmd)
{
    char err[128];
    if (!cond_compile_args(cmd->args, cmd->nargs, &ins->cond,
                           err, sizeof err)) {
        snprintf(vm->error, sizeof vm->error, "%s line %d: %s",
                 cmd->keyword, cmd->line, err);
        return 0;
    }
    ins->has_cond = 1;
    return 1;
}

/* Body children excluding a trailing terminator/brace marker. */
static int body_count(const AscCommand *cmd, const char *marker)
{
    int n = cmd->nchildren;
    if (n > 0 && strcmp(cmd->children[n - 1]->keyword, marker) == 0)
        n--;
    return n;
}

static int compile_command(Vm *vm, const AscCommand *cmd)
{
    if (kw_is(cmd, "if")) {
        int if_index = vm->nins;
        VmInstruction *ins = emit(vm, INS_IF, cmd);
        int jump_index = -1;
        if (!compile_condition(vm, ins, cmd))
            return 0;
        if (!compile_block(vm, cmd->children,
                           body_count(cmd, "}")))
            return 0;
        if (cmd->nelse > 0) {
            jump_index = vm->nins;
            emit(vm, INS_JUMP, cmd);
            vm->ins[if_index].target = vm->nins;
            {
                const AscCommand *holder = cmd->else_children[0];
                if (!compile_block(vm, holder->children,
                                   body_count(holder, "}")))
                    return 0;
            }
            vm->ins[jump_index].target = vm->nins;
        } else {
            vm->ins[if_index].target = vm->nins;
        }
        return 1;
    }
    if (kw_is(cmd, "do")) {
        int body_start = vm->nins;
        const AscCommand *term;
        VmInstruction *ins;
        int n = cmd->nchildren;
        if (n == 0) {
            snprintf(vm->error, sizeof vm->error,
                     "do line %d: no terminator", cmd->line);
            return 0;
        }
        term = cmd->children[n - 1];
        if (!compile_block(vm, cmd->children, n - 1))
            return 0;
        ins = emit(vm, INS_DO_END, term);
        ins->target = body_start;
        if (kw_is(term, "forever")) {
            ins->loop_kind = 0;
        } else if (kw_is(term, "while") || kw_is(term, "until")) {
            ins->loop_kind = kw_is(term, "while") ? 1 : 2;
            if (!compile_condition(vm, ins, term))
                return 0;
        } else if (kw_is(term, "for")) {
            ins->loop_kind = 3;
            ins->loop_count_init = (long)arg_number(term, 0, 0);
            ins->loop_count = ins->loop_count_init;
        } else {
            snprintf(vm->error, sizeof vm->error,
                     "do line %d: bad terminator %s", cmd->line,
                     term->keyword);
            return 0;
        }
        return 1;
    }
    if (kw_is(cmd, "pause")) {
        VmInstruction *ins = emit(vm, INS_PAUSE, cmd);
        ins->pause_frames = (long)arg_number(cmd, 0, 0);
        return 1;
    }
    if (kw_is(cmd, "wait_until")) {
        VmInstruction *ins = emit(vm, INS_WAIT_UNTIL, cmd);
        return compile_condition(vm, ins, cmd);
    }
    if (kw_is(cmd, "create") || kw_is(cmd, "createstatic")) {
        emit(vm, INS_CREATE, cmd);
        return 1;
    }
    if (kw_is(cmd, "task") || kw_is(cmd, "camera_task") ||
        kw_is(cmd, "set_task")) {
        emit(vm, INS_TASK, cmd);
        return 1;
    }
    if (kw_is(cmd, "procedure")) {
        /* Retail: the definition compiles inline; executing the
         * procedure instruction copies the definition into one of
         * 5 instance slots and jumps the main stream past the
         * body.  The closing line is end_procedure [terminate
         * after N loops] or do_procedure_until <cond>; loops
         * default to -1 (forever).  end_procedure "name" inside a
         * body is a command terminating that procedure. */
        int proc_index, nbody = cmd->nchildren;
        VmProcedure *proc;
        VmInstruction *spawn;
        if (vm->nprocs == vm->procs_cap) {
            int cap = vm->procs_cap ? vm->procs_cap * 2 : 32;
            vm->procs = realloc(vm->procs,
                                (size_t)cap * sizeof *vm->procs);
            vm->procs_cap = cap;
        }
        proc_index = vm->nprocs++;
        proc = &vm->procs[proc_index];
        memset(proc, 0, sizeof *proc);
        proc->name = xstrdup(arg_string(cmd, 0)
                                 ? arg_string(cmd, 0) : "");
        proc->terminate_after = -1;
        spawn = emit(vm, INS_PROCEDURE, cmd);
        spawn->target = proc_index;
        proc = &vm->procs[proc_index];
        proc->start = vm->nins;
        proc->pc = proc->start;
        if (nbody > 0 &&
            (kw_is(cmd->children[nbody - 1], "end_procedure") ||
             kw_is(cmd->children[nbody - 1],
                   "do_procedure_until"))) {
            const AscCommand *end = cmd->children[nbody - 1];
            int i;
            nbody--;
            for (i = 0; i + 2 < end->nargs; i++) {
                if (arg_word(end, i) &&
                    strcmp(arg_word(end, i), "terminate") == 0 &&
                    arg_word(end, i + 1) &&
                    strcmp(arg_word(end, i + 1), "after") == 0)
                    proc->terminate_after =
                        (long)arg_number(end, i + 2, -1);
            }
            if (kw_is(end, "do_procedure_until")) {
                char err[128];
                int skip = 0, j;
                /* Optional "terminate after N loops" prefix
                 * (retail 0x004862c0) precedes the condition. */
                for (j = 0; j < end->nargs; j++)
                    if (arg_word(end, j) &&
                        strcmp(arg_word(end, j), "loops") == 0)
                        skip = j + 1;
                if (!cond_compile_args(end->args + skip,
                                       end->nargs - skip,
                                       &proc->until_cond,
                                       err, sizeof err)) {
                    snprintf(vm->error, sizeof vm->error,
                             "do_procedure_until line %d: %s",
                             end->line, err);
                    return 0;
                }
                proc->has_until = 1;
            }
        }
        if (!compile_block(vm, cmd->children, nbody))
            return 0;
        proc = &vm->procs[proc_index]; /* array may have moved */
        proc->end = vm->nins;
        emit(vm, INS_END_PROCEDURE, cmd);
        vm->ins[vm->nins - 1].target = proc_index;
        return 1;
    }
    if (kw_is(cmd, "do_procedure_until")) {
        /* Closing line outside a parsed procedure body (should
         * not happen in shipped data): record as stub-visible. */
        emit(vm, INS_COMMAND, cmd);
        return 1;
    }
    emit(vm, INS_COMMAND, cmd);
    return 1;
}

static int compile_block(Vm *vm, AscCommand **cmds, int ncmds)
{
    int i;
    for (i = 0; i < ncmds; i++)
        if (!compile_command(vm, cmds[i]))
            return 0;
    return 1;
}

int vm_compile_mdl(Vm *vm, const AscResult *mdl)
{
    vm->main_pc = vm->nins;
    if (!compile_block(vm, mdl->commands, mdl->ncommands))
        return 0;
    if (vm->nins > 2000) {
        /* Retail cap is a fatal "Too Many Instructions"; we keep
         * the program and report, since the cap is a retail
         * storage limit, not grammar. */
        snprintf(vm->error, sizeof vm->error,
                 "warning: %d instructions exceeds retail cap 2000",
                 vm->nins);
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/* Task node compilation */

static VmTaskNode *task_node_new(const AscCommand *cmd)
{
    VmTaskNode *node = calloc(1, sizeof *node);
    if (node)
        node->powerup_kind = -1;
    node->cmd = cmd;
    node->line = cmd ? cmd->line : 0;
    return node;
}

static void task_list_free(VmTaskNode *node)
{
    while (node) {
        VmTaskNode *next = node->next;
        cond_expr_free(&node->break_cond);
        cond_expr_free(&node->cond);
        {
            int i;
            for (i = 0; i < node->npoints; i++)
                vec_phrase_clear(&node->points[i]);
            free(node->points);
        }
        task_list_free(node->body);
        task_list_free(node->else_body);
        asc_command_free(node->owned_cmd);
        free(node);
        node = next;
    }
}

static int task_node_condition(Vm *vm, VmTaskNode *node,
                               const AscCommand *cmd)
{
    char err[128];
    if (!cond_compile_args(cmd->args, cmd->nargs, &node->cond,
                           err, sizeof err)) {
        snprintf(vm->error, sizeof vm->error, "%s line %d: %s",
                 cmd->keyword, cmd->line, err);
        return 0;
    }
    node->has_cond = 1;
    return 1;
}

static VmTaskNode *compile_task_list(Vm *vm, AscCommand **cmds,
                                     int ncmds)
{
    VmTaskNode *head = NULL, **tail = &head, *last = NULL;
    int i;
    for (i = 0; i < ncmds; i++) {
        const AscCommand *cmd = cmds[i];
        VmTaskNode *node;
        if (kw_is(cmd, "end"))
            continue;
        if (kw_is(cmd, "point") && last &&
            (kw_is(last->cmd, "patrol") ||
             kw_is(last->cmd, "patrol_towards") ||
             kw_is(last->cmd, "cam_patrol"))) {
            /* Retail patrol compile (0x0048d320) reads the
             * following point lines into the patrol node. */
            int idx = 0;
            VecPhrase v;
            if (vec_parse_args(cmd->args, cmd->nargs, &idx, &v)) {
                if (last->npoints == last->points_cap) {
                    int cap = last->points_cap
                                  ? last->points_cap * 2 : 4;
                    last->points = realloc(
                        last->points,
                        (size_t)cap * sizeof *last->points);
                    last->points_cap = cap;
                }
                last->points[last->npoints++] = v;
            }
            continue;
        }
        if (kw_is(cmd, "break_task_if")) {
            /* Retail: trailing condition on the previous task
             * node, evaluated by the task walker each step. */
            char err[128];
            if (!last) {
                last = task_node_new(cmd);
                *tail = last;
                tail = &last->next;
            }
            if (!cond_compile_args(cmd->args, cmd->nargs,
                                   &last->break_cond,
                                   err, sizeof err)) {
                snprintf(vm->error, sizeof vm->error,
                         "break_task_if line %d: %s", cmd->line, err);
                task_list_free(head);
                return NULL;
            }
            last->has_break_cond = 1;
            continue;
        }
        node = task_node_new(cmd);
        *tail = node;
        tail = &node->next;
        last = node;
        if (kw_is(cmd, "do")) {
            int n = cmd->nchildren;
            const AscCommand *term;
            if (n == 0) {
                task_list_free(head);
                return NULL;
            }
            term = cmd->children[n - 1];
            node->body = compile_task_list(vm, cmd->children, n - 1);
            if (kw_is(term, "forever")) {
                node->loop_kind = 0;
            } else if (kw_is(term, "while") ||
                       kw_is(term, "until")) {
                node->loop_kind = kw_is(term, "while") ? 1 : 2;
                if (!task_node_condition(vm, node, term)) {
                    task_list_free(head);
                    return NULL;
                }
            } else if (kw_is(term, "for")) {
                node->loop_kind = 3;
                node->loop_count_init =
                    (long)arg_number(term, 0, 0);
            }
        } else if (kw_is(cmd, "if")) {
            if (!task_node_condition(vm, node, cmd)) {
                task_list_free(head);
                return NULL;
            }
            node->body = compile_task_list(
                vm, cmd->children, body_count(cmd, "}"));
            if (cmd->nelse > 0) {
                const AscCommand *holder = cmd->else_children[0];
                node->else_body = compile_task_list(
                    vm, holder->children, body_count(holder, "}"));
            }
        } else if (kw_is(cmd, "pause")) {
            node->pause_frames = (long)arg_number(cmd, 0, 0);
        } else if (kw_is(cmd, "wait_until")) {
            if (!task_node_condition(vm, node, cmd)) {
                task_list_free(head);
                return NULL;
            }
        }
    }
    return head;
}

/* ------------------------------------------------------------------ */
/* Stub dispatch */

static int default_stub(Vm *vm, const AscCommand *cmd,
                        VmObject *object, void *ctx)
{
    int i;
    (void)object;
    (void)ctx;
    vm->stats.stub_calls++;
    for (i = 0; i < vm->nstub_names; i++)
        if (strcmp(vm->stub_names[i], cmd->keyword) == 0) {
            vm->stub_counts[i]++;
            return 1;
        }
    if (vm->nstub_names == vm->stub_names_cap) {
        int cap = vm->stub_names_cap ? vm->stub_names_cap * 2 : 32;
        vm->stub_names = realloc(vm->stub_names,
                                 (size_t)cap * sizeof *vm->stub_names);
        vm->stub_counts = realloc(vm->stub_counts,
                                  (size_t)cap * sizeof *vm->stub_counts);
        vm->stub_names_cap = cap;
    }
    vm->stub_names[vm->nstub_names] = xstrdup(cmd->keyword);
    vm->stub_counts[vm->nstub_names] = 1;
    vm->nstub_names++;
    return 1; /* stubs complete immediately; counted, never hidden */
}

static int call_stub(Vm *vm, const AscCommand *cmd, VmObject *object)
{
    if (vm->stub)
        return vm->stub(vm, cmd, object, vm->stub_ctx);
    return default_stub(vm, cmd, object, NULL);
}

/* ------------------------------------------------------------------ */
/* Default world adapter over VM state */

static int w_flag(void *ctx, int index)
{
    Vm *vm = ctx;
    if (index < 0 || index > 31)
        return 0;
    return (vm->flags >> index) & 1u;
}

static int w_proc_terminated(void *ctx, const char *name)
{
    Vm *vm = ctx;
    int i;
    /* Procedure names are reused after termination (data does
     * this constantly); the most recently spawned definition of
     * the name is the live one. */
    for (i = vm->nprocs - 1; i >= 0; i--)
        if (strcmp(vm->procs[i].name, name) == 0 &&
            vm->procs[i].spawned)
            return vm->procs[i].terminated;
    for (i = 0; i < vm->nprocs; i++)
        if (strcmp(vm->procs[i].name, name) == 0)
            return 0; /* defined, not yet spawned */
    return 1; /* unknown procedure: nothing to wait for (inference) */
}

static int w_destroyed(void *ctx, const char *name)
{
    Vm *vm = ctx;
    VmObject *o;
    int seen = 0;
    for (o = vm->objects; o; o = o->next) {
        int match = (o->label && strcmp(o->label, name) == 0) ||
                    (o->type && o->type->group &&
                     strcmp(o->type->group, name) == 0) ||
                    (o->type && o->type->subgroup &&
                     strcmp(o->type->subgroup, name) == 0);
        if (match) {
            seen = 1;
            if (!o->destroyed)
                return 0;
        }
    }
    return seen; /* never existed: not destroyed (inference) */
}

static int w_no_operate(void *ctx, const char *name)
{
    Vm *vm = ctx;
    VmObject *o = vm_find_label(vm, name);
    if (!o)
        return 1;
    return o->operate == NULL;
}

static long w_number_of(void *ctx, const char *group)
{
    return vm_count_group((Vm *)ctx, group);
}

static long w_number_of_kind(void *ctx, int kind)
{
    /* baddies = alien-side groups; attackers = objects with
     * the attacking create flag (0x00483130, batch 13);
     * humans/allies = human-side groups.  Group mapping is
     * inference from data vocabulary. */
    Vm *vm = ctx;
    VmObject *o;
    long n = 0;
    for (o = vm->objects; o; o = o->next) {
        const char *g = o->type ? o->type->group : NULL;
        int alien = g && (strcmp(g, "aliens") == 0 ||
                          strcmp(g, "alien") == 0);
        int human = g && (strcmp(g, "human") == 0 ||
                          strcmp(g, "humans") == 0 ||
                          strcmp(g, "allies") == 0);
        if (o->destroyed)
            continue;
        if (kind == 0 && alien)
            n++;
        if (kind == 1 && o->attacking)
            n++;
        if ((kind == 2 || kind == 3) && human)
            n++;
    }
    return n;
}

static long w_framecount(void *ctx) { return ((Vm *)ctx)->framecount; }
static long w_timer(void *ctx) { return ((Vm *)ctx)->timer; }

static long w_rand(void *ctx)
{
    Vm *vm = ctx;
    /* Deterministic LCG; retail rand source not yet decompiled.
     * Advanced once per evaluation, as a rand() call would be. */
    vm->rand_state = (long)((unsigned)vm->rand_state *
                                    1103515245u + 12345u);
    return (vm->rand_state >> 16) & 0x7fffL;
}

static double w_vel(void *ctx)
{
    Vm *vm = ctx;
    return vm_object_speed(vm->current ? vm->current : vm->hero);
}

static int w_speech_ended(void *ctx)
{
    /* Speech channel state (batch 10): ended when no
     * play_speech stream is active. */
    return !((Vm *)ctx)->present.speech_active;
}

static int w_position_of(void *ctx, const char *name, double out[3])
{
    Vm *vm = ctx;
    VmObject *o = vm_find_label(vm, name);
    if (!o) {
        for (o = vm->objects; o; o = o->next)
            if (!o->destroyed && o->type && o->type->group &&
                strcmp(o->type->group, name) == 0)
                break;
    }
    if (!o)
        return 0;
    out[0] = o->pos[0]; out[1] = o->pos[1]; out[2] = o->pos[2];
    return 1;
}

static int w_closest(void *ctx, const char *group,
                     const char *to_name, double out[3])
{
    Vm *vm = ctx;
    VmObject *o, *best = NULL;
    double origin[3] = { 0, 0, 0 }, best_d = 0;
    if (to_name)
        w_position_of(ctx, to_name, origin);
    else if (vm->current) {
        origin[0] = vm->current->pos[0];
        origin[1] = vm->current->pos[1];
        origin[2] = vm->current->pos[2];
    }
    for (o = vm->objects; o; o = o->next) {
        double d;
        if (o->destroyed || !o->type || !o->type->group ||
            strcmp(o->type->group, group) != 0)
            continue;
        d = (o->pos[0] - origin[0]) * (o->pos[0] - origin[0]) +
            (o->pos[1] - origin[1]) * (o->pos[1] - origin[1]) +
            (o->pos[2] - origin[2]) * (o->pos[2] - origin[2]);
        if (!best || d < best_d) {
            best = o;
            best_d = d;
        }
    }
    if (!best)
        return 0;
    out[0] = best->pos[0]; out[1] = best->pos[1]; out[2] = best->pos[2];
    return 1;
}

static int w_waypoint(void *ctx, double out[3])
{
    Vm *vm = ctx;
    out[0] = vm->waypoint[0];
    out[1] = vm->waypoint[1];
    out[2] = vm->waypoint[2];
    return vm->has_waypoint;
}

static int w_me(void *ctx, double out[3])
{
    Vm *vm = ctx;
    VmObject *o = vm->current ? vm->current : vm->hero;
    if (!o)
        return 0;
    out[0] = o->pos[0]; out[1] = o->pos[1]; out[2] = o->pos[2];
    return 1;
}

static double w_ground(void *ctx, double x, double z)
{
    return vm_ground_height((Vm *)ctx, x, z);
}

static int w_generation_point(void *ctx, double out[3])
{
    Vm *vm = ctx;
    if (vm->ngen_points == 0)
        return 0;
    out[0] = vm->gen_points[vm->gen_point_next][0];
    out[1] = vm->gen_points[vm->gen_point_next][1];
    out[2] = vm->gen_points[vm->gen_point_next][2];
    vm->gen_point_next =
        (vm->gen_point_next + 1) % vm->ngen_points;
    return 1;
}

/* Batch 36: human player-slot scans.  Retail slots are
 * 32 records at 0x00502a60 (alive bit, side pointer == 1,
 * type flag bit0); ours are hero objects (hero 1/2, plus
 * net ghosts with hero set).  0x00471360 counts them
 * (mode 900 counts every alive slot); 0x00471210 returns
 * the next one round-robin from a persistent cursor;
 * 0x00471280 returns the cursor slot if still valid, else
 * the next (startnetbaddie spawn centre). */
static int human_count(Vm *vm)
{
    VmObject *o;
    int n = 0;
    for (o = vm->objects; o; o = o->next)
        if (o->hero && !o->destroyed)
            n++;
    return n;
}

static VmObject *human_next(Vm *vm, int keep_current)
{
    VmObject *o;
    int seen = 0, total = human_count(vm);
    if (total == 0)
        return NULL;
    if (keep_current) {
        for (o = vm->objects; o; o = o->next)
            if (o->hero && !o->destroyed) {
                if (seen == vm->human_slot_next % total)
                    return o;
                seen++;
            }
    }
    vm->human_slot_next = (vm->human_slot_next + 1) % total;
    for (o = vm->objects; o; o = o->next)
        if (o->hero && !o->destroyed) {
            if (seen == vm->human_slot_next)
                return o;
            seen++;
        }
    return NULL;
}

/* "at generation point RAND" (vector case 11): centre on
 * the next human slot when more than one human is present
 * (retail also gates on the multiplayer flag), else the
 * hero; random XZ direction at radius 7000, clamped to
 * [27000, 331400] on both axes, y = ground - 700. */
static int w_generation_rand(void *ctx, double out[3])
{
    Vm *vm = ctx;
    VmObject *centre = NULL;
    double dx, dz, len;
    if (human_count(vm) != 1)
        centre = human_next(vm, 0);
    if (!centre)
        centre = human_next(vm, 1);
    if (!centre)
        centre = vm->hero;
    if (!centre)
        return w_generation_point(ctx, out);
    dx = (double)w_rand(ctx) * 2.0 - 16384.0;
    dz = (double)w_rand(ctx) * 2.0 - 16384.0;
    len = sqrt(dx * dx + dz * dz);
    if (len < 1)
        len = 1;
    out[0] = centre->pos[0] + dx / len * 7000.0;
    out[2] = centre->pos[2] + dz / len * 7000.0;
    if (out[0] < 27000.0) out[0] = 27000.0;
    if (out[0] > 331400.0) out[0] = 331400.0;
    if (out[2] < 27000.0) out[2] = 27000.0;
    if (out[2] > 331400.0) out[2] = 331400.0;
    out[1] = vm_ground_height_objects(vm, out[0], out[2]) - 700.0;
    return 1;
}

static int w_camera(void *ctx, double out[3])
{
    Vm *vm = ctx;
    out[0] = vm->camera.pos[0];
    out[1] = vm->camera.pos[1];
    out[2] = vm->camera.pos[2];
    return 1;
}

VmWorld vm_default_world(Vm *vm)
{
    VmWorld w;
    memset(&w, 0, sizeof w);
    w.ctx = vm;
    w.flag_get = w_flag;
    w.proc_terminated = w_proc_terminated;
    w.object_destroyed = w_destroyed;
    w.object_no_operate = w_no_operate;
    w.number_of = w_number_of;
    w.number_of_kind = w_number_of_kind;
    w.framecount = w_framecount;
    w.rand_bits = w_rand;
    w.timer = w_timer;
    w.vel = w_vel;
    w.speech_ended = w_speech_ended;
    w.position_of = w_position_of;
    w.closest_position = w_closest;
    w.waypoint_position = w_waypoint;
    w.me_position = w_me;
    w.ground_height = w_ground;
    w.generation_point = w_generation_point;
    w.generation_rand = w_generation_rand;
    w.camera_position = w_camera;
    return w;
}

/* Effective world: user overrides win, defaults fill the gaps. */
static VmWorld effective_world(Vm *vm)
{
    VmWorld w = vm_default_world(vm);
    VmWorld *u = &vm->world;
    if (u->ctx || u->flag_get || u->position_of) {
        /* any override present: take the whole struct, filling
         * NULL callbacks from defaults but keeping user ctx only
         * for user callbacks is not possible in one struct; the
         * documented contract is overrides share vm as ctx or
         * supply every callback they use with their own ctx and
         * accept defaults receiving that ctx.  Tests use the
         * default world; simulation code will supply a full set. */
        VmWorld merged = *u;
        if (!merged.flag_get) merged.flag_get = w.flag_get;
        if (!merged.proc_terminated)
            merged.proc_terminated = w.proc_terminated;
        if (!merged.object_destroyed)
            merged.object_destroyed = w.object_destroyed;
        if (!merged.object_no_operate)
            merged.object_no_operate = w.object_no_operate;
        if (!merged.number_of) merged.number_of = w.number_of;
        if (!merged.number_of_kind)
            merged.number_of_kind = w.number_of_kind;
        if (!merged.framecount) merged.framecount = w.framecount;
        if (!merged.rand_bits) merged.rand_bits = w.rand_bits;
        if (!merged.timer) merged.timer = w.timer;
        if (!merged.vel) merged.vel = w.vel;
        if (!merged.speech_ended)
            merged.speech_ended = w.speech_ended;
        if (!merged.position_of) merged.position_of = w.position_of;
        if (!merged.closest_position)
            merged.closest_position = w.closest_position;
        if (!merged.waypoint_position)
            merged.waypoint_position = w.waypoint_position;
        if (!merged.me_position) merged.me_position = w.me_position;
        if (!merged.ground_height)
            merged.ground_height = w.ground_height;
        if (!merged.generation_point)
            merged.generation_point = w.generation_point;
        if (!merged.generation_rand)
            merged.generation_rand = w.generation_rand;
        if (!merged.camera_position)
            merged.camera_position = w.camera_position;
        if (!merged.ctx)
            merged.ctx = vm;
        return merged;
    }
    return w;
}

/* ------------------------------------------------------------------ */
/* Object creation from create commands / .wdl placements */

static void apply_forward(VmObject *obj, const AscCommand *cmd,
                          int arg_index)
{
    obj->forward[0] = arg_number(cmd, arg_index, 0);
    obj->forward[1] = arg_number(cmd, arg_index + 1, 0);
    obj->forward[2] = arg_number(cmd, arg_index + 2, 0);
    obj->up[0] = 0; obj->up[1] = 1; obj->up[2] = 0;
    if (arg_word(cmd, arg_index + 3) &&
        strcmp(arg_word(cmd, arg_index + 3), "up") == 0) {
        obj->up[0] = arg_number(cmd, arg_index + 4, 0);
        obj->up[1] = arg_number(cmd, arg_index + 5, 0);
        obj->up[2] = arg_number(cmd, arg_index + 6, 0);
    }
    obj->has_forward = 1;
}

static void attach_task(Vm *vm, VmObject *obj,
                        const AscCommand *task_cmd)
{
    VmTaskNode *head;
    if (!obj)
        return;
    head = compile_task_list(vm, task_cmd->children,
                             body_count(task_cmd, "end"));
    task_list_free(obj->task_head);
    obj->task_head = head;
    obj->task = head;
    obj->task_state = head ? 1 : 3;
    obj->task_counter = 0;
    obj->task_counter_armed = 0;
    vm->stats.tasks_spawned++;
}

static VmObject *execute_create(Vm *vm, const AscCommand *cmd,
                                int from_wdl)
{
    const char *type_name = NULL;
    int hero = 0, i;
    VmObject *obj;
    VmWorld world = effective_world(vm);
    for (i = 0; i < cmd->nargs; i++) {
        const char *w = arg_word(cmd, i);
        if (w && strcmp(w, "hero") == 0)
            hero = 1;
        else if (w && strcmp(w, "hero2") == 0)
            hero = 2;
        else if (w && strcmp(w, "selected") == 0)
            type_name = "selected"; /* player-chosen craft */
        else if (arg_string(cmd, i))
            type_name = arg_string(cmd, i);
    }
    obj = vm_create_object(vm, type_name ? type_name : "", NULL,
                           from_wdl);
    if (!obj)
        return NULL;
    obj->hero = hero;
    if (hero == 1)
        vm->hero = obj;
    else if (hero == 2)
        vm->hero2 = obj; /* batch 66 */
    for (i = 0; i < cmd->nchildren; i++) {
        const AscCommand *sub = cmd->children[i];
        if (kw_is(sub, "label")) {
            free(obj->label);
            obj->label = xstrdup(arg_string(sub, 0)
                                     ? arg_string(sub, 0) : "");
        } else if (kw_is(sub, "position")) {
            int idx = 0;
            VecPhrase v;
            if (vec_parse_args(sub->args, sub->nargs, &idx, &v)) {
                vm_vec_resolve(&v, &world, obj->pos);
                vec_phrase_clear(&v);
            }
        } else if (kw_is(sub, "forward")) {
            apply_forward(obj, sub, 0);
        } else if (kw_is(sub, "armed_with")) {
            free(obj->armed_with);
            obj->armed_with = xstrdup(arg_string(sub, 0)
                                          ? arg_string(sub, 0) : "");
            obj->armed_rate = arg_number(sub, 2, 0);
        } else if (kw_is(sub, "secondary_armed_with")) {
            free(obj->secondary_armed_with);
            obj->secondary_armed_with =
                xstrdup(arg_string(sub, 0) ? arg_string(sub, 0) : "");
            obj->secondary_rate = arg_number(sub, 2, 0);
            obj->secondary_rounds = (long)arg_number(sub, 4, 0);
        } else if (kw_is(sub, "towards")) {
            double target[3];
            int have = 0;
            if (arg_string(sub, 0))
                have = world.position_of &&
                       world.position_of(world.ctx,
                                         arg_string(sub, 0),
                                         target);
            else {
                int idx = 0;
                VecPhrase v;
                if (vec_parse_args(sub->args, sub->nargs, &idx, &v)) {
                    vm_vec_resolve(&v, &world, target);
                    vec_phrase_clear(&v);
                    have = 1;
                }
            }
            if (have) {
                double dx = target[0] - obj->pos[0];
                double dy = target[1] - obj->pos[1];
                double dz = target[2] - obj->pos[2];
                double len = sqrt(dx * dx + dy * dy + dz * dz);
                if (len > 0) {
                    obj->forward[0] = dx / len;
                    obj->forward[1] = dy / len;
                    obj->forward[2] = dz / len;
                    obj->has_forward = 1;
                }
            }
        } else if (kw_is(sub, "inert")) {
            obj->inert = 1;
        } else if (kw_is(sub, "mission_critical")) {
            obj->mission_critical = 1;
        } else if (kw_is(sub, "attached_to")) {
            free(obj->attached_to);
            obj->attached_to = xstrdup(arg_string(sub, 0)
                                           ? arg_string(sub, 0) : "");
        } else if (kw_is(sub, "die_with")) {
            free(obj->die_with);
            obj->die_with = xstrdup(arg_string(sub, 0)
                                        ? arg_string(sub, 0) : "");
        } else if (kw_is(sub, "task")) {
            attach_task(vm, obj, sub);
        } else {
            /* Batch 13: create subcommands with mission
             * semantics (attacking, fixed_to, usable, ...)
             * route through execute_command. */
            long counter = 0;
            int armed = 0;
            if (execute_command(vm, sub, obj, &counter,
                                &armed) < 0)
                call_stub(vm, sub, obj);
        }
    }
    vm->current = obj;
    return obj;
}

int vm_load_wdl(Vm *vm, const AscResult *wdl)
{
    VmObject *last = NULL;
    int i;
    for (i = 0; i < wdl->ncommands; i++) {
        const AscCommand *cmd = wdl->commands[i];
        if (kw_is(cmd, "create")) {
            last = execute_create(vm, cmd, 1);
        } else if (kw_is(cmd, "label") && last) {
            free(last->label);
            last->label = xstrdup(arg_string(cmd, 0)
                                      ? arg_string(cmd, 0) : "");
        } else if (kw_is(cmd, "operate") && last) {
            free(last->operate);
            last->operate = xstrdup(arg_string(cmd, 0)
                                        ? arg_string(cmd, 0) : "");
        } else if (kw_is(cmd, "inert") && last) {
            last->inert = 1;
        } else if (kw_is(cmd, "setcolor") && last) {
            int j;
            for (j = 0; j < 3; j++)
                last->colour[j] = arg_number(cmd, j, 0);
            last->has_colour = 1;
        } else {
            call_stub(vm, cmd, last);
        }
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/* Instruction execution */

static void reset_range(Vm *vm, int from, int to)
{
    int i;
    for (i = from; i <= to && i < vm->nins; i++) {
        vm->ins[i].state = 1;
        vm->ins[i].pause_remaining = -1;
        vm->ins[i].cmd_armed = 0;
    }
}

/* Implemented command semantics; returns 1 done, 0 blocking,
 * -1 not implemented here (dispatch to stub). */
static int execute_command(Vm *vm, const AscCommand *cmd,
                           VmObject *object, long *counter,
                           int *armed)
{
    VmWorld world = effective_world(vm);
    if (kw_is(cmd, "set_flag")) {
        long idx = (long)arg_number(cmd, 0, -1);
        if (idx >= 0 && idx <= 31)
            vm->flags |= 1u << idx;
        return 1;
    }
    if (kw_is(cmd, "clear_flag")) {
        if (arg_word(cmd, 0) &&
            strcmp(arg_word(cmd, 0), "all") == 0)
            vm->flags = 0;
        else {
            long idx = (long)arg_number(cmd, 0, -1);
            if (idx >= 0 && idx <= 31)
                vm->flags &= ~(1u << idx);
        }
        return 1;
    }
    if (kw_is(cmd, "kill") || kw_is(cmd, "explode")) {
        /* Batch 13: explode 0x00481fa0 is 100000 damage
         * (death explosion runs, invulnerable survives);
         * kill 0x00482630 is silent removal, no explosion,
         * no hp change.  Both take label or group forms. */
        int explode = kw_is(cmd, "explode");
        const char *target = arg_string(cmd, 0);
        if (arg_word(cmd, 0) &&
            strcmp(arg_word(cmd, 0), "group") == 0)
            target = arg_string(cmd, 1);
        if (!target) {
            if (object) {
                if (explode)
                    vm_damage_object(vm, object, 100000);
                else
                    vm_destroy_object(vm, object);
            }
            return 1;
        }
        {
            VmObject *o;
            for (o = vm->objects; o; o = o->next) {
                if (!o->destroyed &&
                    ((o->label && strcmp(o->label, target) == 0) ||
                     (o->type && o->type->group &&
                      strcmp(o->type->group, target) == 0) ||
                     (o->type && o->type->subgroup &&
                      strcmp(o->type->subgroup, target) == 0))) {
                    if (explode)
                        vm_damage_object(vm, o, 100000);
                    else
                        vm_destroy_object(vm, o);
                }
            }
        }
        return 1;
    }
    if (kw_is(cmd, "settimer")) {
        /* Retail arm/clear 0x0043ffc0: N<1 disarms (shipped
         * scripts settimer 0 to cancel), N>=1 arms countdown;
         * HUD draw 0x0043fff0 decrements, displays count/22,
         * red under 220, expiry fails the mission.  Our
         * decrement is in vm_step_frame; expiry in
         * vm_present_step. */
        long n = (long)arg_number(cmd, 0, 0);
        if (n < 1) {
            vm->timer_armed = 0;
        } else {
            vm->timer_armed = 1;
            vm->timer = n;
        }
        return 1;
    }
    if (kw_is(cmd, "gravity")) {
        /* Retail 0x00480e00: sets the gravity global. */
        vm->gravity = arg_number(cmd, 0, vm->gravity);
        return 1;
    }
    if (kw_is(cmd, "drag_coeff")) {
        /* Retail 0x00480e20 also caps every non-gun dynamics
         * record's max_vel at linear_acc/(linear_drag+coeff);
         * types are shared, so the cap is applied here once. */
        int i;
        vm->drag_coeff = arg_number(cmd, 0, vm->drag_coeff);
        if (vm->types)
            for (i = 0; i < vm->types->ntypes; i++) {
                VmType *t = vm->types->types[i];
                double denom;
                if (!t->has_dynamics ||
                    t->dyn.kind == DYN_GUN)
                    continue;
                denom = t->dyn.linear_drag + vm->drag_coeff;
                if (denom > 0 &&
                    t->dyn.linear_acc / denom < t->dyn.max_vel)
                    t->dyn.max_vel =
                        t->dyn.linear_acc / denom;
            }
        return 1;
    }
    if (kw_is(cmd, "set_waypoint")) {
        if (arg_word(cmd, 0) &&
            strcmp(arg_word(cmd, 0), "nearest") == 0) {
            double p[3];
            if (world.closest_position &&
                world.closest_position(world.ctx,
                                       arg_string(cmd, 1), NULL, p)) {
                memcpy(vm->waypoint, p, sizeof p);
                vm->has_waypoint = 1;
            }
        } else if (arg_string(cmd, 0)) {
            double p[3];
            if (world.position_of &&
                world.position_of(world.ctx, arg_string(cmd, 0), p)) {
                memcpy(vm->waypoint, p, sizeof p);
                vm->has_waypoint = 1;
            }
        } else {
            int idx = 0;
            VecPhrase v;
            if (vec_parse_args(cmd->args, cmd->nargs, &idx, &v)) {
                vm_vec_resolve(&v, &world, vm->waypoint);
                vm->has_waypoint = 1;
                vec_phrase_clear(&v);
            }
        }
        return 1;
    }
    if (kw_is(cmd, "clear_waypoint")) {
        vm->has_waypoint = 0;
        return 1;
    }
    if (kw_is(cmd, "switch_hero")) {
        /* Retail 0x00482a40: old hero hitpoints reset to type
         * max, hero pointer and "hero" label record repointed
         * to the new object, invulnerable flag cleared.  An
         * optional following task block attaches to the new
         * hero (compile side).  Camera attached/focus follow
         * the hero swap here (inference). */
        VmObject *o = vm_find_label(vm, arg_string(cmd, 0));
        if (o && o != vm->hero) {
            VmObject *old = vm->hero;
            if (old) {
                if (old->type)
                    old->hitpoints = old->type->hitpoints;
                old->hero = 0;
                if (vm->camera.attached == old)
                    vm->camera.attached = o;
                if (vm->camera.focus == old)
                    vm->camera.focus = o;
            }
            vm->hero = o;
            o->hero = 1;
            /* Retail restores the saved hero body state
             * into the pending global on swap; the next
             * frame's broadcast 0x0042a030 applies it
             * (batch 37, wiring inference). */
            if (o->body_state >= 2 && o->body_state <= 11)
                vm->pending_player_state = o->body_state;
        }
        return 1;
    }
    if (kw_is(cmd, "end_procedure") && arg_string(cmd, 0)) {
        int i;
        for (i = 0; i < vm->nprocs; i++)
            if (strcmp(vm->procs[i].name, arg_string(cmd, 0)) == 0) {
                vm->procs[i].active = 0;
                vm->procs[i].terminated = 1;
            }
        return 1;
    }
    if (kw_is(cmd, "label")) {
        if (object && arg_string(cmd, 0)) {
            free(object->label);
            object->label = xstrdup(arg_string(cmd, 0));
        }
        return 1;
    }
    if (kw_is(cmd, "generation_points")) {
        int i;
        for (i = 0; i < cmd->nchildren; i++) {
            const AscCommand *pos = cmd->children[i];
            int idx = 0;
            VecPhrase v;
            if (!kw_is(pos, "position"))
                continue;
            if (vec_parse_args(pos->args, pos->nargs, &idx, &v)) {
                if (vm->ngen_points == vm->gen_points_cap) {
                    int cap = vm->gen_points_cap
                                  ? vm->gen_points_cap * 2 : 16;
                    vm->gen_points = realloc(
                        vm->gen_points,
                        (size_t)cap * sizeof *vm->gen_points);
                    vm->gen_points_cap = cap;
                }
                vm_vec_resolve(&v, &world,
                               vm->gen_points[vm->ngen_points++]);
                vec_phrase_clear(&v);
            }
        }
        return 1;
    }
    if (kw_is(cmd, "refuel_pads")) {
        /* Retail 0x0048add0 (batch 21): clear flag 0x200 on
         * every pad in the list, then set it on each named
         * pad.  0x200 is the usable bit, so pads become
         * usable/selectable. */
        int i;
        for (i = 0; i < vm->nrefuel_pads; i++) {
            VmObject *pad = vm_find_label(vm, vm->refuel_pads[i]);
            if (pad) {
                pad->team_gate &= ~0x200u;
                pad->usable = 0;
            }
            free(vm->refuel_pads[i]);
        }
        vm->nrefuel_pads = 0;
        for (i = 0; i < cmd->nargs; i++) {
            if (cmd->args[i].kind != ASC_ARG_STRING)
                continue;
            if (vm->nrefuel_pads == vm->refuel_pads_cap) {
                int cap = vm->refuel_pads_cap
                              ? vm->refuel_pads_cap * 2 : 8;
                vm->refuel_pads = realloc(
                    vm->refuel_pads,
                    (size_t)cap * sizeof *vm->refuel_pads);
                vm->refuel_pads_cap = cap;
            }
            vm->refuel_pads[vm->nrefuel_pads++] =
                xstrdup(cmd->args[i].text);
            {
                VmObject *pad =
                    vm_find_label(vm, cmd->args[i].text);
                if (pad) {
                    pad->team_gate |= 0x200u;
                    pad->usable = 1;
                }
            }
        }
        return 1;
    }
    /* Commands acting on the current (most recently created)
     * object: retail create leaves it current and following
     * position/towards/armed_with/... commands apply to it. */
    if (object && kw_is(cmd, "position")) {
        int idx = 0;
        VecPhrase v;
        if (vec_parse_args(cmd->args, cmd->nargs, &idx, &v)) {
            vm_vec_resolve(&v, &world, object->pos);
            vec_phrase_clear(&v);
        }
        return 1;
    }
    if (object && kw_is(cmd, "towards")) {
        double target[3];
        int have = 0;
        if (arg_string(cmd, 0))
            have = world.position_of &&
                   world.position_of(world.ctx, arg_string(cmd, 0),
                                     target);
        else {
            int idx = 0;
            VecPhrase v;
            if (vec_parse_args(cmd->args, cmd->nargs, &idx, &v)) {
                vm_vec_resolve(&v, &world, target);
                vec_phrase_clear(&v);
                have = 1;
            }
        }
        if (have) {
            double dx = target[0] - object->pos[0];
            double dy = target[1] - object->pos[1];
            double dz = target[2] - object->pos[2];
            double len = sqrt(dx * dx + dy * dy + dz * dz);
            if (len > 0) {
                object->forward[0] = dx / len;
                object->forward[1] = dy / len;
                object->forward[2] = dz / len;
                object->has_forward = 1;
            }
        }
        return 1;
    }
    if (object && kw_is(cmd, "armed_with")) {
        free(object->armed_with);
        object->armed_with = xstrdup(arg_string(cmd, 0)
                                         ? arg_string(cmd, 0) : "");
        object->armed_rate = arg_number(cmd, 2, 0);
        return 1;
    }
    if (object && kw_is(cmd, "secondary_armed_with")) {
        free(object->secondary_armed_with);
        object->secondary_armed_with =
            xstrdup(arg_string(cmd, 0) ? arg_string(cmd, 0) : "");
        object->secondary_rate = arg_number(cmd, 2, 0);
        object->secondary_rounds = (long)arg_number(cmd, 4, 0);
        return 1;
    }
    if (kw_is(cmd, "set_operate")) {
        VmObject *o = vm_find_label(vm, arg_string(cmd, 0));
        if (o) {
            free(o->operate);
            o->operate = arg_string(cmd, 1)
                             ? xstrdup(arg_string(cmd, 1)) : NULL;
        } else if (object && arg_string(cmd, 0) &&
                   !arg_string(cmd, 1)) {
            /* Single-argument task form (shipped:
             * set_operate "sink2" on the current object). */
            free(object->operate);
            object->operate = xstrdup(arg_string(cmd, 0));
        }
        return 1;
    }
    if (kw_is(cmd, "set_inert") || kw_is(cmd, "inert")) {
        VmObject *o = arg_string(cmd, 0)
                          ? vm_find_label(vm, arg_string(cmd, 0))
                          : object;
        if (o)
            o->inert = 1;
        return 1;
    }
    if (kw_is(cmd, "mission_critical") ||
        kw_is(cmd, "mission_uncritical")) {
        VmObject *o = arg_string(cmd, 0)
                          ? vm_find_label(vm, arg_string(cmd, 0))
                          : object;
        if (o)
            o->mission_critical =
                kw_is(cmd, "mission_critical");
        return 1;
    }
    if (kw_is(cmd, "reset_hitpoints")) {
        VmObject *o = arg_string(cmd, 0)
                          ? vm_find_label(vm, arg_string(cmd, 0))
                          : object;
        if (o && o->type)
            o->hitpoints = o->type->hitpoints;
        return 1;
    }
    /* Batch 13 create/mission flags (docs/CORE.md).  These
     * were the top remaining stub keywords by shipped-data
     * frequency after the network-only types. */
    if (kw_is(cmd, "auto_aim")) {
        VmObject *o = vm_find_label(vm, arg_string(cmd, 0));
        if (o)
            o->auto_aim = 1;
        return 1;
    }
    if (kw_is(cmd, "set_volatile")) {
        VmObject *o = vm_find_label(vm, arg_string(cmd, 0));
        if (o)
            o->is_volatile = 1;
        return 1;
    }
    if (kw_is(cmd, "usable")) {
        VmObject *o = arg_string(cmd, 0)
                          ? vm_find_label(vm, arg_string(cmd, 0))
                          : object;
        int off = arg_word(cmd, 1) &&
                  (strcmp(arg_word(cmd, 1), "false") == 0 ||
                   strcmp(arg_word(cmd, 1), "FALSE") == 0);
        if (o) {
            /* Retail 0x00489c30: flags = flags & ~0x200 |
             * (arg&1)<<9 — usable FALSE clears the bit. */
            o->usable = !off;
            if (off)
                o->team_gate &= ~0x200u;
            else
                o->team_gate |= 0x200u;
        }
        return 1;
    }
    if (kw_is(cmd, "no_collision") || kw_is(cmd, "nocolide") ||
        kw_is(cmd, "no_colide")) {
        VmObject *o = vm_find_label(vm, arg_string(cmd, 0));
        if (o)
            o->no_collision = 1;
        return 1;
    }
    if (kw_is(cmd, "collision")) {
        /* collision "a" as "b" (retail 0x00485a50, batch
         * 15): exactly a.side = b.side.  Same-side never
         * hits (0x0047afa0), so a becomes friendly to b's
         * side; no no-collision flag is touched.  Args are
         * "a" as "b": strings at 0 and 1. */
        VmObject *o = vm_find_label(vm, arg_string(cmd, 0));
        /* second string arg ("a" as "b": args 0 and 2) */
        const char *bname = NULL;
        VmObject *b;
        int ai, seen = 0;
        for (ai = 0; ai < cmd->nargs; ai++)
            if (cmd->args[ai].kind == ASC_ARG_STRING &&
                ++seen == 2)
                bname = cmd->args[ai].text;
        b = vm_find_label(vm, bname);
        if (o && b)
            o->side_override = vm_object_side(b);
        return 1;
    }
    if (object && kw_is(cmd, "attacking")) {
        /* Retail 0x00483130: orb $0x4 at body+0xcb = flag
         * 0x400, sticky for body life (batch 21). */
        object->attacking = 1;
        object->team_gate |= 0x400u;
        return 1;
    }
    if (object && kw_is(cmd, "globalise")) {
        /* globalise (retail 0x00488920, batch 15): remove
         * body from the 128x128 spatial grid + set flag
         * +0xcb bit3 — large/far bodies (oceanic carriers)
         * always scanned.  NOT phase carry: phasestart
         * reloads nothing, level load resets pools.  Our
         * linear scan already always scans, so the flag is
         * the modelled state. */
        object->globalised = 1;
        return 1;
    }
    if (object && kw_is(cmd, "fixed_to")) {
        int idx = 0;
        VecPhrase v;
        free(object->fixed_to);
        object->fixed_to = xstrdup(arg_string(cmd, 0)
                                       ? arg_string(cmd, 0)
                                       : "");
        /* args: "label" at V */
        while (idx < cmd->nargs &&
               cmd->args[idx].kind != ASC_ARG_NUMBER)
            idx++;
        if (vec_parse_args(cmd->args, cmd->nargs, &idx, &v)) {
            object->fixed_offset[0] = v.v[0];
            object->fixed_offset[1] = v.v[1];
            object->fixed_offset[2] = v.v[2];
            vec_phrase_clear(&v);
        }
        /* fixed_to tail 0x00488600: copy the master's
         * side onto the attached subtree (batch 37). */
        {
            VmObject *master =
                vm_find_label(vm, object->fixed_to);
            if (master && master != object)
                vm_propagate_side(vm, object,
                                  vm_object_side(master));
        }
        return 1;
    }
    if (object && kw_is(cmd, "settrail")) {
        /* settrail at V (0x00488400): trail emitter offset;
         * retail keeps two trail slots per object and warns
         * "oh trail2 taken" on a third.  Emission/rendering
         * is src/env.c + src/render.c (batch 14). */
        int idx = 0;
        VecPhrase v;
        while (idx < cmd->nargs &&
               cmd->args[idx].kind != ASC_ARG_NUMBER)
            idx++;
        if (vec_parse_args(cmd->args, cmd->nargs, &idx, &v)) {
            if (object->ntrails < 2) {
                int t = object->ntrails++;
                object->trail_offset[t][0] = v.v[0];
                object->trail_offset[t][1] = v.v[1];
                object->trail_offset[t][2] = v.v[2];
            }
            vec_phrase_clear(&v);
        }
        return 1;
    }
    if (kw_is(cmd, "animate")) {
        const char *label = arg_string(cmd, 0);
        VmObject *o = label ? vm_find_label(vm, label) : object;
        int i;
        if (o)
            for (i = 0; i < cmd->nargs; i++) {
                const char *w = arg_word(cmd, i);
                if (w && strcmp(w, "forward") == 0)
                    o->anim_dir = 1;
                else if (w && strcmp(w, "backwards") == 0)
                    o->anim_dir = -1;
            }
        return 1;
    }
    if (kw_is(cmd, "set_color")) {
        /* set_color ["label"] R G B (0x00480eb0, not in
         * shipped data): body+0xa4 colour override on the
         * labelled or current object. */
        const char *label = arg_string(cmd, 0);
        VmObject *o = label ? vm_find_label(vm, label)
                            : object;
        int base = label ? 1 : 0, i;
        if (o) {
            for (i = 0; i < 3; i++)
                o->colour[i] =
                    arg_number(cmd, base + i, 0);
            o->has_colour = 1;
        }
        return 1;
    }
    if (kw_is(cmd, "end_animation")) {
        /* 0x00488f60 -> 0x0043c5a0: snap clip parts to
         * their final keyframes (batch 21). */
        if (object)
            vm_anim_end(object);
        return 1;
    }
    {
        int rc = vm_env_command(vm, cmd, object, counter,
                                armed);
        if (rc >= 0)
            return rc;
    }
    {
        int rc = vm_present_command(vm, cmd, object, counter,
                                    armed);
        if (rc >= 0)
            return rc;
    }
    {
        int rc = vm_camera_command(vm, cmd, object);
        if (rc >= 0)
            return rc;
    }
    {
        int rc = vm_net_command(vm, cmd, object);
        if (rc >= 0)
            return rc;
    }
    return -1;
}

/* Step one instruction stream until it blocks, ends, or the
 * per-frame budget runs out.  *pc is updated in place.
 * Returns 1 if the stream reached its end. */
static int step_stream(Vm *vm, int *pc, int end_pc, long budget)
{
    VmWorld world = effective_world(vm);
    while (*pc < end_pc && budget > 0) {
        VmInstruction *ins = &vm->ins[*pc];
        budget--;
        vm->stats.instructions_executed++;
        switch (ins->kind) {
        case INS_JUMP:
            ins->state = 3;
            *pc = ins->target;
            break;
        case INS_IF:
            ins->state = 3;
            if (cond_eval(&ins->cond, &world))
                (*pc)++;
            else
                *pc = ins->target;
            break;
        case INS_PAUSE:
            /* Retail 0x00482f00: state 1 arms the counter and
             * returns 2; state 2 decrements per frame and
             * completes when the counter is already 0. */
            if (ins->pause_remaining < 0) {
                ins->pause_remaining = ins->pause_frames;
                ins->state = 2;
                return 0;
            }
            if (ins->pause_remaining > 0) {
                ins->pause_remaining--;
                return 0;
            }
            ins->state = 3;
            ins->pause_remaining = -1;
            (*pc)++;
            break;
        case INS_WAIT_UNTIL:
            if (!cond_eval(&ins->cond, &world))
                return 0; /* blocked */
            ins->state = 3;
            (*pc)++;
            break;
        case INS_DO_END: {
            int again = 0;
            if (ins->loop_kind == 0) {
                again = 1;
            } else if (ins->loop_kind == 1) {
                again = cond_eval(&ins->cond, &world);
            } else if (ins->loop_kind == 2) {
                again = !cond_eval(&ins->cond, &world);
            } else { /* for: retail counter test-then-decrement */
                long old = ins->loop_count;
                ins->loop_count = old - 1;
                again = old != 0;
                if (!again)
                    ins->loop_count = ins->loop_count_init;
            }
            if (again) {
                reset_range(vm, ins->target, *pc);
                *pc = ins->target;
            } else {
                ins->state = 3;
                (*pc)++;
            }
            break;
        }
        case INS_CREATE:
            execute_create(vm, ins->cmd, 0);
            ins->state = 3;
            (*pc)++;
            break;
        case INS_TASK: {
            const AscCommand *cmd = ins->cmd;
            VmObject *target = vm->current;
            if (kw_is(cmd, "camera_task")) {
                /* Retail 0x00485cc0: the list attaches to the
                 * camera struct, not the hero object. */
                task_list_free(vm->camera_task_head);
                vm->camera_task_head = compile_task_list(
                    vm, cmd->children, body_count(cmd, "end"));
                vm->camera_task = vm->camera_task_head;
                vm->stats.tasks_spawned++;
            } else {
                if (kw_is(cmd, "set_task"))
                    target = vm_find_label(vm,
                                           arg_string(cmd, 0));
                attach_task(vm, target, cmd);
            }
            ins->state = 3;
            (*pc)++;
            break;
        }
        case INS_END_PROCEDURE:
            ins->state = 3;
            (*pc)++;
            return 1;
        case INS_PROCEDURE: {
            VmProcedure *proc = &vm->procs[ins->target];
            int i, active = 0;
            for (i = 0; i < vm->nprocs; i++)
                if (vm->procs[i].active)
                    active++;
            if (active >= 5) {
                /* Retail has 5 instance slots; a sixth spawn
                 * overwrites a slot.  We retire the oldest
                 * active procedure and count it. */
                for (i = 0; i < vm->nprocs; i++)
                    if (vm->procs[i].active) {
                        vm->procs[i].active = 0;
                        vm->procs[i].terminated = 1;
                        break;
                    }
                vm->stats.proc_slot_overflows++;
            }
            proc->spawned = 1;
            proc->active = 1;
            proc->terminated = 0;
            proc->loops_done = 0;
            proc->pc = proc->start;
            reset_range(vm, proc->start, proc->end);
            ins->state = 3;
            *pc = proc->end + 1; /* main stream skips the body */
            break;
        }
        case INS_COMMAND:
        default: {
            int rc = execute_command(vm, ins->cmd, vm->current,
                                     &ins->cmd_counter,
                                     &ins->cmd_armed);
            if (rc < 0)
                rc = call_stub(vm, ins->cmd, vm->current);
            if (!rc)
                return 0; /* stub blocking */
            ins->state = 3;
            (*pc)++;
            break;
        }
        }
    }
    if (*pc < end_pc && budget <= 0)
        vm->stats.budget_overruns++;
    return *pc >= end_pc;
}

/* ------------------------------------------------------------------ */
/* Task execution: one node step per object per frame (inference
 * from the retail state byte: handler returns running/done and
 * the walker advances on done). */

static int step_task_node(Vm *vm, VmObject *obj, VmTaskNode *node,
                          int depth);

static int step_task_list(Vm *vm, VmObject *obj, VmTaskNode **cursor,
                          int depth)
{
    /* Retail task walker 0x00490c10: step the current node;
     * while it returns done (3), advance and step the next node
     * in the same frame.  Afterwards, if the current node's
     * break_task_if condition holds, advance one node (break out
     * of the current task command) and stop for this frame. */
    while (*cursor) {
        VmTaskNode *node = *cursor;
        int rc = step_task_node(vm, obj, node, depth);
        if (rc == 0) {
            if (node->has_break_cond) {
                VmWorld world = effective_world(vm);
                vm->current = obj;
                if (cond_eval(&node->break_cond, &world)) {
                    *cursor = node->next;
                    return *cursor == NULL;
                }
            }
            return 0; /* still on this node next frame */
        }
        if (rc == 3)
            return 0; /* order_end replaced *cursor itself */
        *cursor = node->next;
        if (rc == 2)
            return *cursor == NULL; /* consumed the frame */
    }
    return 1;
}

/* ------------------------------------------------------------------ */
/* Battlescape orders (batch 21): retail order issuer 0x00492640
 * replaces the unit's task node with the order handler plus the
 * 0x004907a0 terminator, saving the script node; the terminator
 * restores it, or re-issues stationary_attack (mode 3) for a
 * usable unit with no script task, else clears the task. */

static VmTaskNode *order_node(const char *keyword, unsigned addr)
{
    AscCommand *cmd = asc_command_new(keyword, addr, 0);
    VmTaskNode *node = task_node_new(cmd);
    node->owned_cmd = cmd;
    return node;
}

static void order_num(VmTaskNode *node, double v)
{
    asc_command_add_arg(node->owned_cmd, ASC_ARG_NUMBER, NULL,
                        v, 0, 1);
}

void vm_issue_order(Vm *vm, VmObject *obj, int mode,
                    VmObject *target, double x, double z)
{
    VmTaskNode *node = NULL, *end;
    int i, is_pad = 0;
    if (!obj || obj->destroyed)
        return;
    if (target && target->label)
        for (i = 0; i < vm->nrefuel_pads; i++)
            if (strcmp(vm->refuel_pads[i], target->label) == 0)
                is_pad = 1;
    switch (mode) {
    case 0: /* move_to clicked point */
        node = order_node("move_to", 0x00493630);
        order_num(node, x);
        order_num(node, vm_ground_height(vm, x, z) - 500);
        order_num(node, z);
        break;
    case 1: /* attack target */
        node = order_node("attack", 0x0048db50);
        if (target) {
            obj->target = target;
            node->move_state = 2;
        }
        break;
    case 2: /* defend, or refuel at a clicked pad */
        if (is_pad) {
            node = order_node("refuel_order", 0x004948d0);
            node->node_target = target;
        } else {
            node = order_node("defend", 0x00492c70);
            node->node_target = target;
            node->home[0] = obj->pos[0];
            node->home[1] = obj->pos[1];
            node->home[2] = obj->pos[2];
            node->has_home = 1;
            node->move_state = 2;
        }
        break;
    case 3:
        node = order_node("stationary_attack", 0x004941d0);
        break;
    case 4:
        node = order_node("refuel_order", 0x004948d0);
        break;
    case 5:
        node = order_node("stop", 0x0048d240);
        break;
    case 6:
        node = order_node("land", 0x0048d0e0);
        order_num(node, x);
        order_num(node, 0);
        order_num(node, z);
        break;
    case 7:
        node = order_node("kamikaze_order", 0x00494c60);
        node->node_target = target;
        break;
    case 8:
        node = order_node("selfdestruct_order", 0x00494e40);
        break;
    default:
        return;
    }
    end = order_node("order_end", 0x004907a0);
    node->next = end;
    task_list_free(obj->retired_order);
    obj->retired_order = NULL;
    if (obj->order_mode < 0) {
        obj->saved_task = obj->task;
        obj->saved_task_head = obj->task_head;
        /* may contain the node the walker is stepping */
        obj->retired_order = obj->order_head;
    } else {
        task_list_free(obj->order_head);
    }
    obj->order_head = node;
    obj->task_head = NULL;
    obj->task = node;
    obj->task_state = 1;
    obj->order_mode = mode;
}

/* Internal order nodes, stepped from step_task_node.  Returns
 * -1 when not an internal keyword. */
static int step_order_node(Vm *vm, VmObject *obj, VmTaskNode *node)
{
    const char *kw = node->cmd ? node->cmd->keyword : NULL;
    if (!kw)
        return -1;
    if (strcmp(kw, "order_end") == 0) {
        /* 0x004907a0: restore saved script task; none + usable
         * re-issues mode 3; not usable clears. */
        VmTaskNode *saved = obj->saved_task;
        VmTaskNode *saved_head = obj->saved_task_head;
        /* order_head freed on next issue / vm_free: the
         * walker still holds this node. */
        obj->saved_task = NULL;
        obj->saved_task_head = NULL;
        obj->order_mode = -1;
        if (saved) {
            obj->task = saved;
            obj->task_head = saved_head;
        } else if (obj->usable) {
            obj->task = NULL;
            obj->task_head = NULL;
            task_list_free(saved_head);
            vm_issue_order(vm, obj, 3, NULL, 0, 0);
        } else {
            obj->task = NULL;
            obj->task_head = NULL;
            task_list_free(saved_head);
        }
        return 3; /* task pointer replaced */
    }
    if (strcmp(kw, "refuel_order") == 0) {
        /* 0x004948d0 simplified: claim nearest usable pad
         * (0x0043c9d0 scan), fly to it, heal/refuel to full,
         * speak "refuelling", done.  Pad claim slots and
         * per-kind hover substates not modelled. */
        VmObject *pad = node->node_target;
        double dx, dy, dz, d;
        if (!pad || pad->destroyed) {
            double best = 1e30;
            int i;
            pad = NULL;
            for (i = 0; i < vm->nrefuel_pads; i++) {
                VmObject *p = vm_find_label(vm, vm->refuel_pads[i]);
                if (!p || p->destroyed || !(p->team_gate & 0x200))
                    continue;
                dx = p->pos[0] - obj->pos[0];
                dz = p->pos[2] - obj->pos[2];
                if (dx * dx + dz * dz < best) {
                    best = dx * dx + dz * dz;
                    pad = p;
                }
            }
            node->node_target = pad;
            if (!pad) {
                obj->throttle = 0;
                return 0; /* retail waits, zeroed controls */
            }
        }
        dx = pad->pos[0] - obj->pos[0];
        dy = pad->pos[1] - obj->pos[1];
        dz = pad->pos[2] - obj->pos[2];
        d = sqrt(dx * dx + dy * dy + dz * dz);
        if (d > 1500) {
            double t[3] = { pad->pos[0], pad->pos[1] - 500,
                            pad->pos[2] };
            vm_steer_to(vm, obj, t);
            return 0;
        }
        obj->throttle = 0;
        if (!node->state_armed) {
            node->state_armed = 1;
            vm_present_event(vm, PRES_SPEECH, 0, 0, "refuelling",
                             NULL, NULL);
        }
        if (obj->type && obj->hitpoints < obj->type->hitpoints)
            obj->hitpoints += 1;
        if (obj->fuel >= 0)
            obj->fuel = 0x7000000;
        if (!obj->type || obj->hitpoints >= obj->type->hitpoints)
            return 1;
        return 0;
    }
    if (strcmp(kw, "kamikaze_order") == 0) {
        /* 0x00494c60 simplified: steer at the target (nearest
         * attacking enemy when none), detonate on contact. */
        VmObject *t = node->node_target;
        double dx, dy, dz;
        if (!t || t->destroyed) {
            VmObject *o;
            double best = 15000.0 * 15000.0;
            t = NULL;
            for (o = vm->objects; o; o = o->next) {
                if (o == obj || o->destroyed || o->morphed_dead ||
                    !(o->team_gate & 0x400))
                    continue;
                dx = o->pos[0] - obj->pos[0];
                dz = o->pos[2] - obj->pos[2];
                if (dx * dx + dz * dz < best) {
                    best = dx * dx + dz * dz;
                    t = o;
                }
            }
            node->node_target = t;
            if (!t)
                return 1;
        }
        dx = t->pos[0] - obj->pos[0];
        dy = t->pos[1] - obj->pos[1];
        dz = t->pos[2] - obj->pos[2];
        if (sqrt(dx * dx + dy * dy + dz * dz) <
            (obj->type ? obj->type->radius : 0) +
            (t->type ? t->type->radius : 0) + 200) {
            obj->is_volatile = 1;
            vm_damage_object(vm, obj, 1e9);
            return 1;
        }
        vm_steer_to(vm, obj, t->pos);
        obj->throttle = 1;
        return 0;
    }
    if (strcmp(kw, "selfdestruct_order") == 0) {
        /* 0x00494e40 delayed detonation; delay unread, 90
         * frames is inference. */
        if (++node->state_counter >= 90) {
            obj->is_volatile = 1;
            vm_damage_object(vm, obj, 1e9);
            return 1;
        }
        return 0;
    }
    return -1;
}

static int step_task_node(Vm *vm, VmObject *obj, VmTaskNode *node,
                          int depth)
{
    const AscCommand *cmd = node->cmd;
    VmWorld world = effective_world(vm);
    vm->current = obj;
    vm->stats.task_nodes_executed++;
    if (depth > 32)
        return 1;
    if (kw_is(cmd, "pause")) {
        if (!node->state_armed) {
            node->state_counter = node->pause_frames;
            node->state_armed = 1;
            return 0; /* arm frame, as retail pause state 1->2 */
        }
        if (node->state_counter > 0) {
            node->state_counter--;
            return 0;
        }
        node->state_armed = 0;
        return 2;
    }
    if (kw_is(cmd, "wait_until")) {
        return cond_eval(&node->cond, &world) ? 2 : 0;
    }
    if (kw_is(cmd, "do")) {
        /* Body runs as a sub-list; loop state lives on the object
         * counter the way retail packs it into object+0x2c. */
        if (!node->state_armed) {
            node->state_counter = node->loop_count_init;
            node->state_armed = 1;
            node->body_cursor = node->body;
        }
        if (step_task_list(vm, obj, &node->body_cursor, depth + 1)) {
            int again = 0;
            if (node->loop_kind == 0)
                again = 1;
            else if (node->loop_kind == 1)
                again = cond_eval(&node->cond, &world);
            else if (node->loop_kind == 2)
                again = !cond_eval(&node->cond, &world);
            else {
                long old = node->state_counter;
                node->state_counter = old - 1;
                again = old != 0;
            }
            if (again) {
                node->body_cursor = node->body;
                return 0;
            }
            node->state_armed = 0;
            node->state_counter = 0;
            return 2;
        }
        return 0;
    }
    if (kw_is(cmd, "if")) {
        if (!node->state_armed) {
            node->state_armed = 1;
            node->body_cursor =
                cond_eval(&node->cond, &world) ? node->body
                                               : node->else_body;
        }
        if (step_task_list(vm, obj, &node->body_cursor, depth + 1)) {
            node->state_armed = 0;
            return 2;
        }
        return 0;
    }
    {
        int rc = step_order_node(vm, obj, node);
        if (rc < 0)
            rc = vm_player_task_handler(vm, obj, node);
        if (rc < 0)
            rc = vm_task_move_handler(vm, obj, node);
        if (rc < 0)
            rc = execute_command(vm, cmd, obj,
                                 &node->state_counter,
                                 &node->state_armed);
        if (rc < 0)
            rc = call_stub(vm, cmd, obj);
        return rc ? 1 : 0;
    }
}

/* ------------------------------------------------------------------ */
/* VM lifecycle */

int vm_select_difficulty(int mode, int menu_difficulty,
                         int hard_flag, int force_hard)
{
    /* 0x004493e0: DAT_004d59bc mode, DAT_004d6994 bit0x40
     * hard flag, DAT_004d699c bit0 force-hard,
     * DAT_004d69b0 menu difficulty.  The companion flag
     * DAT_004efb2c is not modelled (no reader found). */
    if (mode != 1)
        return 1;
    if (hard_flag)
        return 2;
    if (!force_hard) {
        if (menu_difficulty < 0)
            return 0;
        if (menu_difficulty > 2)
            return 2;
        return menu_difficulty;
    }
    return 2;
}

double vm_difficulty_factor(const Vm *vm)
{
    static const double table[3] = { 1.35, 1.1, 1.0 };
    int d = vm->difficulty;
    if (d < 0)
        d = 0;
    if (d > 2)
        d = 2;
    return table[d];
}

void vm_init(Vm *vm, VmTypes *types)
{
    memset(vm, 0, sizeof *vm);
    vm->types = types;
    vm->rand_state = 1;
    vm->next_object_id = 1;
    vm->difficulty = 1; /* retail non-campaign default */
    vm->lives2 = 3;     /* batch 66: same inference as lives */
    vm->lives = 3;      /* inference: initial lives write
                           not located (struct-pointer or
                           config load); EXTRA adds more */
    vm->gravity = 2.2; /* africa_action.mdl value; missions set */
    vm->drag_coeff = 0;
    vm->camera.forward[2] = 1;
    vm->camera.up[1] = 1;
    vm->camera.dolly_speed = 0.025; /* retail default */
    vm->present.hud_on = 1; /* hud off in scripts implies on
                               before the intro (inference) */
    vm->present.music_enabled = 1;
    vm->present.next_level = -1;
    vm->present.map_range = 60000; /* battlescape half-width */
    vm->present.map_pitch = 0.6;
    vm->present.map_dist = 60000;
    vm->present.map_ack_last = -1;
    vm->present.map_menu_row = -1;
}

void vm_free(Vm *vm)
{
    int i;
    VmObject *o = vm->objects;
    while (o) {
        VmObject *next = o->next;
        task_list_free(o->task_head);
        task_list_free(o->saved_task_head);
        task_list_free(o->order_head);
        task_list_free(o->retired_order);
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
    for (i = 0; i < vm->nins; i++) {
        cond_expr_free(&vm->ins[i].cond);
        task_list_free(vm->ins[i].task_head);
        free(vm->ins[i].name);
    }
    free(vm->ins);
    for (i = 0; i < vm->nprocs; i++) {
        free(vm->procs[i].name);
        cond_expr_free(&vm->procs[i].until_cond);
    }
    free(vm->procs);
    for (i = 0; i < vm->nstub_names; i++)
        free(vm->stub_names[i]);
    free(vm->stub_names);
    free(vm->stub_counts);
    task_list_free(vm->camera_task_head);
    free(vm->gen_points);
    for (i = 0; i < vm->nrefuel_pads; i++)
        free(vm->refuel_pads[i]);
    free(vm->refuel_pads);
    for (i = 0; i < VM_EFFECT_POOL; i++)
        vm_effect_free_fragments(&vm->effects[i]);
    vm_terrain_free(vm);
    vm_present_free(vm);
    vm_env_free(vm);
    free(vm->app_root);
    memset(vm, 0, sizeof *vm);
}


/* Player-body state broadcast, retail 0x0042a030
 * (batch 37; called at the head of the per-frame body
 * update 0x0042a410).  A pending state (global
 * 0x00f2dcc8, written from the saved hero state on
 * hero swap) maps 2->2, 3->1, 4->4, 5->5, 6->7,
 * 7->98 (cockpit camera 0x00429e60), 8->11, 9->10,
 * 10->12, 11->99 (state 13) — the 8/9/10/11 arms are
 * gated on options flag bit 0x20 in retail (unmodelled;
 * applied unconditionally here, inference).  The mapped
 * state is applied to every player body whose current
 * state is not 14, 3 or 8, with spin 0.025 (state 13:
 * 0.02, previous state saved unless 9).  Retail's first
 * block (run the VM walker and copy the hero basis to
 * the camera globals when player slot 0 has no state)
 * is subsumed by our frame step, which always steps
 * the VM and camera.  Returns mapped state or -1. */
int vm_player_state_broadcast(Vm *vm, int pending)
{
    int mapped;
    VmObject *o;
    switch (pending) {
    case 2: mapped = 2; break;
    case 3: mapped = 1; break;
    case 4: mapped = 4; break;
    case 5: mapped = 5; break;
    case 6: mapped = 7; break;
    case 7: mapped = 98; break;
    case 8: mapped = 11; break;
    case 9: mapped = 10; break;
    case 10: mapped = 12; break;
    case 11: mapped = 99; break;
    default: return -1;
    }
    for (o = vm->objects; o; o = o->next) {
        if (!o->hero && o->player_index < 0)
            continue;
        if (o->body_state == 14 || o->body_state == 3 ||
            o->body_state == 8)
            continue;
        if (mapped == 98) {
            /* cockpit camera for this body */
            vm->camera.mode = 1;
            vm->camera.attached = o;
        } else if (mapped == 99) {
            if (o->body_state != 13 && o->body_state != 9)
                o->body_state_prev = o->body_state;
            o->body_state = 13;
            o->body_spin = 0.02;
        } else {
            o->body_state = mapped;
            o->body_state_prev = mapped;
            o->body_spin = 0.025;
        }
    }
    return mapped;
}

void vm_step_frame(Vm *vm)
{
    int i;
    VmObject *o;
    const long budget = 100000;
    vm->framecount++;
    vm->stats.frames_run++;
    if (vm->pending_player_state) {
        vm_player_state_broadcast(vm,
                                  vm->pending_player_state);
        vm->pending_player_state = 0;
    }
    vm_present_step(vm);
    vm_env_step(vm); /* lighting/sky transitions + trails */
    if (vm->timer > 0)
        vm->timer--;
    if (!vm->main_done) {
        if (step_stream(vm, &vm->main_pc, vm->nins, budget))
            vm->main_done = 1;
    }
    for (i = 0; i < vm->nprocs; i++) {
        VmProcedure *proc = &vm->procs[i];
        VmWorld world;
        if (!proc->active || proc->terminated)
            continue;
        if (step_stream(vm, &proc->pc, proc->end + 1, budget)) {
            proc->loops_done++;
            if (proc->terminate_after > 0 &&
                proc->loops_done >= proc->terminate_after) {
                proc->terminated = 1;
                proc->active = 0;
                continue;
            }
            /* Retail instance walker 0x00488320 evaluates the
             * do_procedure_until condition at body end (after
             * the wrap decision), not every frame. */
            if (proc->has_until) {
                world = effective_world(vm);
                if (cond_eval(&proc->until_cond, &world)) {
                    proc->terminated = 1;
                    proc->active = 0;
                    continue;
                }
            }
            reset_range(vm, proc->start, proc->end);
            proc->pc = proc->start;
        }
    }
    /* Camera task list (retail walker order not evidenced;
     * ours steps it before object tasks so cam_* state is set
     * for the frame — inference).  Context object is the hero. */
    if (vm->camera_task) {
        vm->current = vm->hero;
        step_task_list(vm, vm->hero, &vm->camera_task, 0);
    }
    for (o = vm->objects; o; o = o->next) {
        if (o->destroyed || o->dying || !o->task)
            continue;
        vm->current = o;
        if (step_task_list(vm, o, &o->task, 0))
            o->task_state = 3;
        else
            o->task_state = 1;
    }
    /* Low-health speech tail of the task walker (0x00490c10):
     * gated in retail on a global flag bit and body flag
     * 0x200 (usable/refuel pad, batch 21); the mechanism is
     * a counter that decrements while health ratio < 0.25 and,
     * below 0, plays a speech line (0x0048b550 builds m_%s /
     * f_%s) when ratio < 0.1, or randomly below 0.25, then
     * resets to 200.  Suppressed while the current task node
     * is the refuel handler 0x004948d0 (batch 21 — earlier
     * playercontrols reading was wrong).  Batch 15: lines
     * are m_/f_"damage levels critical" below 0.1,
     * m_/f_"help us out here" randomly below 0.25, else
     * plain "f_help us out!" (0x0048b550/0x00490c10);
     * emitted as speech events (suppression in sound). */
    for (o = vm->objects; o; o = o->next) {
        double ratio;
        if (o->destroyed || !o->task || !o->type ||
            o->type->hitpoints <= 0 || !o->usable)
            continue;
        ratio = o->hitpoints / o->type->hitpoints;
        if (ratio < 0.25)
            o->damage_counter--;
        if (o->damage_counter < 0 &&
            !(o->task->cmd && o->task->cmd->keyword &&
              strcmp(o->task->cmd->keyword,
                     "refuel_order") == 0)) {
            if (ratio < 0.1) {
                char name[64];
                snprintf(name, sizeof name, "%s_damage levels critical",
                         o->female ? "f" : "m");
                vm->stats.low_health_speech++;
                vm_present_event(vm, PRES_SPEECH, 0, 0, name,
                                 NULL, NULL);
            } else if (ratio < 0.25) {
                char name[64];
                vm->rand_state =
                    (long)((unsigned)vm->rand_state * 1103515245u +
                           12345u);
                if ((vm->rand_state >> 16) & 1)
                    snprintf(name, sizeof name,
                             "%s_help us out here",
                             o->female ? "f" : "m");
                else
                    snprintf(name, sizeof name,
                             "f_help us out!");
                vm->stats.low_health_speech++;
                vm_present_event(vm, PRES_SPEECH, 0, 0, name,
                                 NULL, NULL);
            }
            o->damage_counter = 200;
        }
    }
    /* Dynamics integration (retail per-frame object update
     * 0x0042a410 -> dynamics dispatch 0x00435930), then
     * projectiles (0x00479380; both called from the frame
     * function 0x0043f7d0, order between them inferred). */
    vm_dying_step(vm); /* sink/fall death handlers */
    vm_integrate_all(vm);
    /* Operate callbacks (batch 25; retail scene/grid update
     * order vs dynamics is inferred). */
    vm_operate_step(vm);
    vm_update_projectiles(vm);
    vm_update_effects(vm);
    vm_respawn_step(vm);
    vm_camera_update(vm);
}

/* Cheat/debug F-key toggles 0x0043fd90 (batch 27): F2
 * EASY SHOOT, F3 INVUN, F4 INF LIVES, F5 INF WEPS, F6
 * SMART, F10 FRAME WAIT OFF; banner 30 frames, name on,
 * "OFF" off.  F8/F9 testsave store/reload and F11 store
 * snapshot are not wired (named deviation). */
const char *vm_cheat_toggle(Vm *vm, unsigned bit)
{
    const char *name = "OFF";
    vm->cheats ^= bit;
    if (vm->cheats & bit) {
        switch (bit) {
        case VM_CHEAT_EASY_SHOOT: name = "EASY SHOOT"; break;
        case VM_CHEAT_INVUN:      name = "INVUN"; break;
        case VM_CHEAT_INF_LIVES:  name = "INF LIVES"; break;
        case VM_CHEAT_INF_WEPS:   name = "INF WEPS"; break;
        case VM_CHEAT_SMART:      name = "SMART"; break;
        case VM_CHEAT_FRAME_WAIT: name = "FRAME WAIT OFF"; break;
        default: break;
        }
    }
    free(vm->present.banner_text);
    vm->present.banner_text = xstrdup(name);
    vm->present.banner_frames = 30;
    return name;
}

long vm_run(Vm *vm, long max_frames)
{
    long i;
    for (i = 0; i < max_frames; i++)
        vm_step_frame(vm);
    return max_frames;
}

VmObject *vm_local_hero(Vm *vm)
{
    return vm->local_hero ? vm->local_hero : vm->hero;
}

int vm_attach_task_text(Vm *vm, VmObject *obj, const char *text)
{
    /* Parse "task <text>" through the ordinary .mdl
     * parser so netbaddie AI uses the same task compiler
     * as shipped scripts.  Parsed commands must outlive
     * the task nodes that borrow them, so they are kept
     * in a small process-lifetime cache keyed by text
     * (in practice one entry: "attack end"). */
    static struct {
        char text[128];
        AscResult res;
    } cache[4];
    static int ncache;
    int i;
    for (i = 0; i < ncache; i++)
        if (strcmp(cache[i].text, text) == 0) {
            attach_task(vm, obj, cache[i].res.commands[0]);
            return 0;
        }
    if (ncache >= 4)
        return -1;
    {
        char buf[256];
        AscReader reader;
        snprintf(buf, sizeof buf, "task %s", text);
        asc_result_init(&cache[ncache].res);
        asc_reader_init(&reader, buf, "<netbaddie>");
        if (!asc_parse_mdl(&reader, &cache[ncache].res) ||
            cache[ncache].res.ncommands == 0)
            return -1;
        snprintf(cache[ncache].text, sizeof cache[ncache].text,
                 "%s", text);
        attach_task(vm, obj, cache[ncache].res.commands[0]);
        ncache++;
    }
    return 0;
}

/* Debug stats overlay (retail 0x004213a0, batch 39):
 * debug-flag-gated text lines drawn over the scene
 * (cdtrack / instructions / script labels / script data
 * free / bonus / extra places / new conditions / total
 * bads / build date, plus render and network sections).
 * Ours emits the counters we track, in retail line
 * shape; render/network sections are unmodelled.
 * Side hitpoint totals (retail 0x0047a150, batch 40):
 * sum of body hp over alive typed bodies per side,
 * refreshed every 16 frames in retail; ours computes
 * on demand.  Our side 2 reads as human, side 1 as
 * alien (retail side ids are globals; inference).
 * The "remain" figure is the same live sum; retail's
 * paired total is unmodelled. */
int vm_debug_stats(Vm *vm, char *buf, unsigned long size)
{
    VmObject *o;
    long objects = 0, bads = 0;
    long hp_human = 0, hp_alien = 0;
    int n;
    for (o = vm->objects; o; o = o->next) {
        int side;
        if (o->destroyed)
            continue;
        objects++;
        if (o->team_gate & 0x400)
            bads++;
        side = vm_object_side(o);
        if (o->type && o->hitpoints > 0) {
            if (side == 2)
                hp_human += o->hitpoints;
            else if (side == 1)
                hp_alien += o->hitpoints;
        }
    }
    n = snprintf(buf, size,
                 "cdtrack %d\n"
                 "instructions %ld\n"
                 "human hitpoints %ld remain %ld\n"
                 "alien hitpoints %ld remain %ld\n"
                 "bonus %ld remain %ld\n"
                 "extra places %ld\n"
                 "total bads %ld\n"
                 "objects %ld frame %ld\n"
                 "Tue Apr 14 17:01:06 1998\n",
                 vm->present.cd_track,
                 vm->stats.instructions_executed,
                 hp_human, hp_human,
                 hp_alien, hp_alien,
                 vm->present.score, vm->lives,
                 vm->stats.powerups_collected, bads,
                 objects, vm->framecount);
    return n < 0 ? 0 : n;
}

/* Hero respawn point (retail 0x004849d0, batch 40):
 * called from the per-frame unit update state 8
 * (0x0042a410) when more than one human is present.
 * Centre is the next human slot, re-rolled once when it
 * lands on the respawning player; offset is a random
 * XZ direction (rand - 16384 per axis, normalised)
 * times 7000; y is the wide ground height - 1100.
 * Our human slots are hero objects (batch 36), so the
 * re-roll compares against the local hero. */
int vm_respawn_point(Vm *vm, double out[3])
{
    VmObject *centre = human_next(vm, 0);
    double dx, dz, len;
    if (centre && vm->hero && centre == vm->hero)
        centre = human_next(vm, 0);
    if (!centre || centre == vm->hero)
        return 0;
    dx = (double)w_rand(vm) * 2.0 - 16384.0;
    dz = (double)w_rand(vm) * 2.0 - 16384.0;
    len = sqrt(dx * dx + dz * dz);
    if (len < 1)
        len = 1;
    out[0] = centre->pos[0] + dx / len * 7000.0;
    out[2] = centre->pos[2] + dz / len * 7000.0;
    out[1] = vm_ground_height_wide(vm, out[0], out[2]) - 1100.0;
    return 1;
}

/* Respawn/death flow (batch 55), from destroy cleanup
 * 0x0042ecc0 + per-player update 0x0042a410 case 8
 * (objdump-verified where Ghidra dropped arguments):
 *
 * Death entry (hero body destroyed, or a critical
 * group/subgroup wiped): player state = 8, countdown
 * 0x96 = 150 frames, death position stored, camera
 * orbit radius 600 (0x44160000).  Single player also
 * decrements lives (player +0x4) unless the INF LIVES
 * cheat bit (0x005cd7a0 bit2) is set, and clears the
 * invulnerability timer (+0x6).  The multiplayer hero
 * arms (0x42ef08/0x42f010) touch neither lives nor
 * the timer; the critical-wipe arms decrement then
 * zero lives in multiplayer.
 *
 * Expiry (countdown reaches 0):
 * - single player, lives != 0: snapshot reload
 *   0x00487770 (score/lives preserved across it, hero
 *   hp restored to type max) and return — the phase
 *   restarts from phasestart.  Ours emits
 *   PRES_RESPAWN_RELOAD for the app to restart the
 *   level (own-format snapshot, named deviation).
 * - single player, lives == 0: DAT_004d59bc = 0,
 *   game over.
 * - multiplayer, lives == 0: game-timer globals
 *   0x004d6b28/0x004d6b2c cleared, no respawn.
 * - multiplayer, lives != 0: respawn in place —
 *   roster hitpoint clear 0x004713d0 (net.c), grid
 *   remove 0x00442e10, body re-init 0x0042e840 with
 *   position preserved, alive = 1, state = 2 (chase),
 *   spin 0.025 (0x3ccccccd), operate counter = 0,
 *   weapon restored from the type, then position from
 *   vm_respawn_point when >= 2 humans else the vector
 *   resolve 0x0043a0e0 (generation point here,
 *   inference), basis reset to the .data constants
 *   up (0,1,0) / forward (0,0,1) at 0x004b9910/
 *   0x004b9920, registry apply 0x004812f0, task table
 *   swapped to the player table, alive flags set,
 *   death count (body +0xc0) incremented. */
void vm_respawn_begin(Vm *vm, const double at[3])
{
    VmObject *hero = vm_local_hero(vm);
    if (vm->respawn_active || vm->game_over)
        return;
    vm->respawn_active = 1;
    vm->respawn_timer = 150;
    vm->stats.hero_deaths++;
    if (at) {
        vm->death_pos[0] = at[0];
        vm->death_pos[1] = at[1];
        vm->death_pos[2] = at[2];
    } else if (hero) {
        vm->death_pos[0] = hero->pos[0];
        vm->death_pos[1] = hero->pos[1];
        vm->death_pos[2] = hero->pos[2];
    }
    if (!vm->multiplayer) {
        if (!(vm->cheats & VM_CHEAT_INF_LIVES))
            vm->lives--;
        if (hero)
            hero->invuln_timer = 0;
    } else if (vm->present.fail_death && !vm->split_screen) {
        /* Critical-wipe arm in multiplayer: decrement
         * then zero (net effect lives = 0).  Split-screen
         * keeps both players respawning (inference). */
        vm->lives = 0;
    }
    if (hero)
        hero->body_state = 8;
    /* Split-screen keeps per-player viewports on their
     * heroes (batch 66, inference); single/net uses the
     * retail state-8 orbit camera. */
    if (!vm->split_screen)
        vm->camera.mode = 8;
}

void vm_set_split_screen(Vm *vm, int on)
{
    vm->split_screen = on ? 1 : 0;
    if (on)
        vm->multiplayer = 1; /* DAT_0054bd70 beside toggle */
}

static void respawn_hero_in_place(Vm *vm, VmObject *hero,
                                  long lives)
{
    double pos[3];
    int i;
    if (!hero)
        return;
    /* Body re-init with position preserved, then the
     * respawn point overwrites it (retail order). */
    hero->destroyed = 0;
    hero->dying = 0;
    hero->hitpoints = hero->type ? hero->type->hitpoints : 100;
    hero->vel[0] = hero->vel[1] = hero->vel[2] = 0;
    hero->operate_counter = 0;
    hero->body_state = 2;
    hero->body_spin = 0.025;
    if (human_count(vm) >= 2 &&
        vm_respawn_point(vm, pos)) {
        hero->pos[0] = pos[0];
        hero->pos[1] = pos[1];
        hero->pos[2] = pos[2];
    } else if (vm->ngen_points > 0) {
        /* Vector resolve 0x0043a0e0 arm: generation
         * point (inference). */
        i = vm->gen_point_next % vm->ngen_points;
        hero->pos[0] = vm->gen_points[i][0];
        hero->pos[1] = vm->gen_points[i][1];
        hero->pos[2] = vm->gen_points[i][2];
    }
    hero->up[0] = 0; hero->up[1] = 1; hero->up[2] = 0;
    hero->forward[0] = 0; hero->forward[1] = 0;
    hero->forward[2] = 1;
    hero->has_forward = 1;
    vm->present.fail_death = 0;
    vm->present.mission_failed = 0;
    vm_present_event(vm, PRES_RESPAWN, lives, 0,
                     NULL, NULL, hero->pos);
}

static void respawn2_step(Vm *vm);

void vm_respawn_step(Vm *vm)
{
    VmObject *hero = vm_local_hero(vm);
    respawn2_step(vm); /* batch 66, split-screen only */
    if (!vm->respawn_active) {
        if (!vm->game_over && !vm->reload_pending &&
            ((hero && hero->destroyed) ||
             vm->present.fail_death))
            vm_respawn_begin(vm, hero ? hero->pos : NULL);
        return;
    }
    if (vm->respawn_timer > 0)
        vm->respawn_timer--;
    if (vm->respawn_timer > 0)
        return;
    vm->respawn_active = 0;
    if (!vm->multiplayer) {
        if (vm->lives != 0) {
            vm->reload_pending = 1;
            vm_present_event(vm, PRES_RESPAWN_RELOAD,
                             vm->lives, vm->present.score,
                             NULL, NULL, vm->death_pos);
        } else {
            vm->game_over = 1;
            vm->present.fail_complete = 1;
            vm_present_event(vm, PRES_MISSION_FAIL, 0, 1,
                             NULL, NULL, vm->death_pos);
        }
    } else if (vm->lives == 0) {
        /* Game-timer globals cleared; hero stays dead. */
        vm->game_time_elapsed = 0;
        vm->present.fail_death = 0;
    } else {
        respawn_hero_in_place(vm, vm_local_hero(vm),
                              vm->lives);
    }
}

/* Player-2 death/respawn (batch 66): same state-8 150-frame
 * countdown and in-place respawn as the multiplayer hero
 * arm; lives2 is a gate only (multiplayer arms do not
 * decrement).  Runs only in split-screen; net guest death
 * stays with the net layer. */
static void respawn2_step(Vm *vm)
{
    VmObject *hero2 = vm->hero2;
    if (!vm->split_screen || !hero2)
        return;
    if (!vm->respawn2_active) {
        if (hero2->destroyed && vm->lives2 != 0) {
            vm->respawn2_active = 1;
            vm->respawn2_timer = 150;
            vm->stats.hero2_deaths++;
            vm->death2_pos[0] = hero2->pos[0];
            vm->death2_pos[1] = hero2->pos[1];
            vm->death2_pos[2] = hero2->pos[2];
            hero2->body_state = 8;
        }
        return;
    }
    if (vm->respawn2_timer > 0)
        vm->respawn2_timer--;
    if (vm->respawn2_timer > 0)
        return;
    vm->respawn2_active = 0;
    respawn_hero_in_place(vm, hero2, vm->lives2);
}
