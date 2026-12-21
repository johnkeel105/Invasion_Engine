/* player.c — player controls, slave racks, hero weapon fire.
 *
 * Retail anchors (docs/PLAYER.md): task handlers playercontrols
 * 0x004911a0 and player2controls 0x004910e0 are identical
 * dual-mode stubs whose execute mode calls the shared control
 * update 0x0042baa0; playercontrolswithrope 0x00490d90 drives
 * the same update through a rope/pod sequence; slave_to
 * 0x0048e440 mirrors a master's aim and fires on its
 * secondary-button flag.  Input lives in the player struct at
 * 0x0054d884 (buttons +0x8d8, axis_x +0x8dc, axis_y +0x8e0);
 * here it is VmInput, fed by tests or a future platform layer.
 * Fire is retail 0x00446070/0x00446410 via the projectile pool,
 * along the body forward (not target-centre: that deviation is
 * AI-only, docs/PROJECTILES.md).
 * Module name is ours; only d3dmain.c is evidenced as original.
 */
#include "vm.h"

#include <math.h>
#include <string.h>

static double clampd(double v, double lo, double hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static const char *arg_string(const AscCommand *cmd, int i)
{
    if (i < cmd->nargs && cmd->args[i].kind == ASC_ARG_STRING)
        return cmd->args[i].text;
    return NULL;
}

/* Fire along the body forward if the cooldown allows.  Retail
 * fire also requires cannon positions (type+0x44, "no cannons
 * on %s") and cycles them; cannon offsets are not yet applied
 * to the spawn point (batch 6 deviation, kept).  No range gate:
 * retail only range-gates the ENERGY weapons in fire, and the
 * player path passes no target range at all. */
static int player_fire(Vm *vm, VmObject *obj, int secondary)
{
    long *cooldown = secondary ? &obj->secondary_cooldown
                               : &obj->fire_cooldown;
    double rate = secondary ? obj->secondary_rate
                            : obj->armed_rate;
    double dir[3];
    if (*cooldown > 0)
        return 0;
    if (obj->type && (secondary ? obj->type->secondary_cannons
                                : obj->type->cannons) <= 0 &&
        !(secondary ? obj->secondary_armed_with
                    : obj->armed_with))
        return 0;
    *cooldown = rate > 0 ? (long)rate : 30;
    if (secondary)
        vm->stats.secondary_shots++;
    else
        vm->stats.shots_fired++;
    /* Orientation y is up; position y is negative-up. */
    dir[0] = obj->forward[0];
    dir[1] = -obj->forward[1];
    dir[2] = obj->forward[2];
    vm_spawn_projectile_dir(vm, obj, dir, obj->target, secondary);
    if (vm->fire)
        vm->fire(vm, obj, obj->target, secondary, vm->fire_ctx);
    return 1;
}

/* Locked target refresh (0x0042baa0 tail + 0x00445dc0):
 * nearest live object of a different faction, invulnerable
 * excluded in retail.  Our side rule is the batch-5 inference
 * from group vocabulary. */
static void refresh_target(Vm *vm, VmObject *obj)
{
    VmObject *o, *best = NULL;
    double best_d = 0;
    int side = vm_object_side(obj);
    for (o = vm->objects; o; o = o->next) {
        double dx, dy, dz, d;
        if (o == obj || o->destroyed || o->inert)
            continue;
        if (side && vm_object_side(o) == side)
            continue;
        if (o->type && o->type->group &&
            strcmp(o->type->group, "weapon") == 0)
            continue;
        dx = o->pos[0] - obj->pos[0];
        dy = o->pos[1] - obj->pos[1];
        dz = o->pos[2] - obj->pos[2];
        d = dx * dx + dy * dy + dz * dz;
        if (!best || d < best_d) {
            best = o;
            best_d = d;
        }
    }
    obj->target = best;
}

/* Aim-error inputs toward a point, in the steering convention
 * (src/move.c steer_to): yaw error is dir.right, pitch error
 * the vertical component.  Used for slave racks and the
 * out-of-bounds steer-back. */
static void aim_inputs(VmObject *obj, const double target[3],
                       double *pitch, double *yaw)
{
    double delta[3], dir[3], right[3], dist, dot;
    int i;
    for (i = 0; i < 3; i++)
        delta[i] = target[i] - obj->pos[i];
    delta[1] = -delta[1]; /* orientation space */
    dist = sqrt(delta[0] * delta[0] + delta[1] * delta[1] +
                delta[2] * delta[2]);
    if (dist < 1) {
        *pitch = *yaw = 0;
        return;
    }
    for (i = 0; i < 3; i++)
        dir[i] = delta[i] / dist;
    right[0] = obj->forward[1] * obj->up[2] -
               obj->forward[2] * obj->up[1];
    right[1] = obj->forward[2] * obj->up[0] -
               obj->forward[0] * obj->up[2];
    right[2] = obj->forward[0] * obj->up[1] -
               obj->forward[1] * obj->up[0];
    dot = dir[0] * obj->forward[0] + dir[1] * obj->forward[1] +
          dir[2] * obj->forward[2];
    *yaw = clampd((dir[0] * right[0] + dir[1] * right[1] +
                   dir[2] * right[2]) * 2, -1, 1);
    *pitch = clampd((dir[1] - obj->forward[1] * dot) * 2,
                    -1, 1);
}

void vm_player_controls(Vm *vm, VmObject *obj, int player_index)
{
    const VmDynamics *d;
    const VmInput *in;
    double axis_x, axis_y, roll;
    int kind;

    if (!obj || obj->destroyed)
        return;
    if (player_index < 0 || player_index > 1)
        player_index = 0;
    obj->player_index = player_index;
    in = &vm->input[player_index];
    d = obj->type && obj->type->has_dynamics ? &obj->type->dyn
                                             : NULL;
    kind = d ? d->kind : DYN_NONE;
    vm->stats.player_frames++;
    obj->slave_fire = 0;

    /* Retail gate 0x005ccde8 bit0 (cutscene/menu lock,
     * inference): inputs zeroed, throttle zeroed except
     * helicopter, no fire, return. */
    if (vm->controls_locked) {
        obj->pitch_in = obj->yaw_in = obj->roll_in = 0;
        if (kind != DYN_HELICOPTER)
            obj->throttle = 0;
        return;
    }

    axis_x = clampd(in->axis_x, -1, 1);
    axis_y = clampd(in->axis_y, -1, 1);
    roll = (in->buttons & VM_BTN_ROLL_POS) ? 1.0 :
           (in->buttons & VM_BTN_ROLL_NEG) ? -1.0 : 0.0;

    /* Out of the play area (retail constants 21000..337400 on
     * x and z): retail steers back to a stored point with the
     * shared steering and ground avoidance, skipping the input
     * switch but still allowing fire.  Ours aims at the area
     * centre at the object's height (inference). */
    if (obj->pos[0] > 337400 || obj->pos[0] < 21000 ||
        obj->pos[2] > 337400 || obj->pos[2] < 21000) {
        double centre[3] = { 179200, obj->pos[1], 179200 };
        aim_inputs(obj, centre, &obj->pitch_in, &obj->yaw_in);
        obj->roll_in = 0;
        if (kind != DYN_GUN && obj->throttle < 0.5)
            obj->throttle = 0.5;
    } else {
        /* Per-kind mapping, read from the 0x0042baa0 switch on
         * the dynamics kind.  axis_x is always yaw; axis_y is
         * pitch except on ground kinds, where it is throttle
         * directly.  Flying kinds adjust a persistent throttle
         * with the speed buttons. */
        switch (kind) {
        case DYN_BIGSHIP: case DYN_HOVERCRAFT:
            obj->yaw_in = axis_x;
            obj->throttle = axis_y;
            obj->roll_in = roll;
            break;
        case DYN_TANK:
            obj->yaw_in = axis_x;
            obj->throttle = axis_y;
            obj->roll_in = 0;
            break;
        case DYN_PLANE: case DYN_VTOL:
            if (in->buttons & VM_BTN_SPEED_UP)
                obj->throttle += 0.05;
            else if (in->buttons & VM_BTN_SPEED_DOWN)
                obj->throttle -= 0.05;
            else
                obj->throttle *= 0.98;
            obj->pitch_in = axis_y;
            obj->yaw_in = axis_x;
            obj->roll_in = roll;
            if (kind == DYN_VTOL) {
                if (obj->throttle < -0.1)
                    obj->throttle = -0.1;
            } else if (d && d->linear_acc > 0) {
                /* Min-vel floor: (drag+coeff)*min_vel/acc. */
                double floor_t = (d->linear_drag +
                                  vm->drag_coeff) *
                                 d->min_vel / d->linear_acc;
                if (obj->throttle < floor_t)
                    obj->throttle = floor_t;
            }
            if (obj->throttle > 1)
                obj->throttle = 1;
            break;
        case DYN_HELICOPTER:
            obj->pitch_in = axis_y;
            obj->yaw_in = axis_x;
            obj->roll_in = roll;
            if (in->buttons & VM_BTN_SPEED_DOWN)
                obj->throttle -= 0.01;
            else if (in->buttons & VM_BTN_SPEED_UP)
                obj->throttle += 0.01;
            obj->throttle = clampd(obj->throttle, 0, 1);
            break;
        case DYN_GUN:
            /* Turret: pitch/yaw only.  This is the Africa
             * phase-0 hero (laser gun). */
            obj->pitch_in = axis_y;
            obj->yaw_in = axis_x;
            obj->roll_in = 0;
            obj->throttle = 0;
            break;
        case DYN_ALIEN: case DYN_COW:
            if (in->buttons & VM_BTN_SPEED_UP)
                obj->throttle += 0.1;
            else if (in->buttons & VM_BTN_SPEED_DOWN)
                obj->throttle -= 0.1;
            else
                obj->throttle *= 0.9;
            obj->pitch_in = axis_y;
            obj->yaw_in = axis_x;
            obj->roll_in = roll;
            obj->throttle = clampd(obj->throttle, -1, 1);
            break;
        default:
            /* Kinds retail does not switch on (gravity,
             * weapon, net, other, none): inputs untouched. */
            break;
        }
    }

    refresh_target(vm, obj);

    if (in->buttons & VM_BTN_FIRE) {
        /* Auto-aim gate, retail 0x0042baa0 (batch 13): led
         * aim at the locked target only for plane/helicopter
         * (or an auto_aim-flagged object, inference) when
         * the lock distance is 1000..10000 and alignment
         * dot > 0.9; otherwise plain forward fire.  The led
         * point uses the aim helper's t = dist*1.1/speed. */
        int aimed = 0;
        if ((kind == DYN_PLANE || kind == DYN_HELICOPTER ||
             obj->auto_aim ||
             (vm->cheats & VM_CHEAT_EASY_SHOOT)) && obj->target &&
            !obj->target->destroyed && obj->fire_cooldown <= 0) {
            double delta[3], dist, dot, dir[3];
            int i;
            for (i = 0; i < 3; i++)
                delta[i] = obj->target->pos[i] - obj->pos[i];
            dist = sqrt(delta[0] * delta[0] +
                        delta[1] * delta[1] +
                        delta[2] * delta[2]);
            if (dist > 1000 && dist < 10000) {
                for (i = 0; i < 3; i++)
                    dir[i] = delta[i] / dist;
                dot = dir[0] * obj->forward[0] -
                      dir[1] * obj->forward[1] +
                      dir[2] * obj->forward[2];
                if (dot > 0.9) {
                    VmType *w = obj->armed_with && vm->types
                        ? vm_types_find(vm->types,
                                        obj->armed_with)
                        : NULL;
                    double speed = w && w->has_dynamics &&
                                   w->dyn.max_vel > 0
                                       ? w->dyn.max_vel : 360;
                    double t = dist * 1.1 / speed;
                    double aim[3], adir[3];
                    for (i = 0; i < 3; i++) {
                        aim[i] = obj->target->pos[i] +
                                 obj->target->vel[i] * t;
                        adir[i] = aim[i] - obj->pos[i];
                    }
                    obj->fire_cooldown =
                        obj->armed_rate > 0
                            ? (long)obj->armed_rate : 30;
                    vm->stats.shots_fired++;
                    vm_spawn_projectile_dir(vm, obj, adir,
                                            obj->target, 0);
                    if (vm->fire)
                        vm->fire(vm, obj, obj->target, 0,
                                 vm->fire_ctx);
                    aimed = 1;
                }
            }
        }
        if (!aimed)
            player_fire(vm, obj, 0);
        if (vm->cheats & VM_CHEAT_SMART) {
            /* SMART: retail also calls splash spawner
             * 0x00479690 on main fire; approximated with a
             * glow sprite + point light at the shooter. */
            vm_spawn_sprite(vm, 0, 14, obj->pos, 220,
                            0xc0ffffffu);
            vm_add_point_light(vm, obj->pos, 400, 400, 400,
                               6000);
        }
    }
    if (in->buttons & VM_BTN_SECONDARY) {
        if (obj->secondary_rate < 1) {
            /* No secondary weapon: raise the flag slaved
             * racks fire on (body +0xca bit1). */
            obj->slave_fire = 1;
        } else if (obj->secondary_rounds >= 1) {
            if (player_fire(vm, obj, 1) &&
                !(vm->cheats & VM_CHEAT_INF_WEPS))
                obj->secondary_rounds--;
        }
        /* Rounds exhausted: retail calls an empty-click
         * routine; nothing fires. */
    }
}

/* slave_to "label" (0x0048e440): the rack mirrors its
 * master's aim (retail computes aim-error inputs toward the
 * master's target, 0x004337a0/0x004127a0) and fires its main
 * weapon when the master's secondary flag is raised, clearing
 * it.  Completes when the master is destroyed.  Blocking. */
static int slave_step(Vm *vm, VmObject *obj, VmTaskNode *node)
{
    if (node->move_state == 0) {
        const char *label = arg_string(node->cmd, 0);
        obj->slave_master = label ? vm_find_label(vm, label)
                                  : NULL;
        node->move_state = 2;
        if (!obj->slave_master)
            return 1; /* retail: Label Not Found at compile */
    }
    if (!obj->slave_master || obj->slave_master->destroyed) {
        obj->slave_master = NULL;
        return 1;
    }
    obj->target = obj->slave_master->target;
    if (obj->target && !obj->target->destroyed)
        aim_inputs(obj, obj->target->pos, &obj->pitch_in,
                   &obj->yaw_in);
    else {
        obj->pitch_in = obj->slave_master->pitch_in;
        obj->yaw_in = obj->slave_master->yaw_in;
    }
    if (obj->slave_master->slave_fire) {
        if (player_fire(vm, obj, 0))
            vm->stats.slave_shots++;
        obj->slave_master->slave_fire = 0;
    }
    return 0;
}

/* playercontrolswithrope from "a" to "b"|V (0x00490d90,
 * batch 13): phase machine in node->steer_substate.
 * Init: rope state 1, 14 verlet nodes at the hero.
 * Phase 0: player controls one frame -> 1.
 * Phase 1: steer to destination until bepod sets rope
 *   state 2 (pod-ready) -> 2.
 * Phase 2: player controls until within 2000 of the
 *   destination -> 3 (release).
 * Phase 3: steer; rope end falls; completes when the end
 *   node reaches terrain-16 (rope sim 0x00443ec0 return).
 * Steering 0x00430610: pitch/roll aim error scaled by
 * distance (0.3 beyond 2600), yaw 0.  Verlet constraint
 * constants are only partly read; segment length and
 * gravity here are inference, named in docs/CORE.md. */
static void rope_steer(Vm *vm, VmObject *obj,
                       const double dest[3])
{
    double delta[3], dist, scale;
    int i;
    (void)vm;
    for (i = 0; i < 3; i++)
        delta[i] = dest[i] - obj->pos[i];
    dist = sqrt(delta[0] * delta[0] + delta[1] * delta[1] +
                delta[2] * delta[2]);
    if (dist < 10) {
        obj->pitch_in = obj->yaw_in = obj->roll_in = 0;
        return;
    }
    scale = dist >= 2600 ? 0.3 : dist / 2600 * 0.6;
    obj->pitch_in = scale * clampd(-delta[1] / dist, -1, 1);
    obj->roll_in = -scale * clampd(
        (delta[0] * obj->forward[2] -
         delta[2] * obj->forward[0]) / dist, -1, 1);
    obj->yaw_in = 0;
    if (obj->type && obj->type->has_dynamics &&
        obj->type->dyn.mass > 0)
        obj->throttle -= ((obj->pos[1] - dest[1]) /
                          obj->type->dyn.mass) * -0.02;
    obj->throttle = clampd(obj->throttle, -1, 1);
}

static int rope_sim(Vm *vm, VmObject *obj)
{
    int i, j;
    /* Node 0 follows the hero; the rest verlet with
     * gravity, distance-constrained to the previous node. */
    for (j = 0; j < 3; j++)
        vm->rope_pos[0][j] = obj->pos[j];
    for (i = 1; i < 14; i++) {
        double prev[3];
        for (j = 0; j < 3; j++) {
            prev[j] = vm->rope_pos[i][j];
            vm->rope_pos[i][j] += vm->rope_vel[i][j];
        }
        vm->rope_pos[i][1] += 0.5; /* gravity, y down-positive
                                      in position space is
                                      negative-up: + is down */
        for (j = 0; j < 3; j++)
            vm->rope_vel[i][j] = vm->rope_pos[i][j] - prev[j];
        /* Segment constraint, length 200 (inference). */
        {
            double d[3], len;
            for (j = 0; j < 3; j++)
                d[j] = vm->rope_pos[i][j] -
                       vm->rope_pos[i - 1][j];
            len = sqrt(d[0] * d[0] + d[1] * d[1] +
                       d[2] * d[2]);
            if (len > 200)
                for (j = 0; j < 3; j++)
                    vm->rope_pos[i][j] =
                        vm->rope_pos[i - 1][j] +
                        d[j] / len * 200;
        }
        if (vm->terrain.loaded) {
            double ground = vm_ground_height(
                vm, vm->rope_pos[i][0], vm->rope_pos[i][2]);
            if (vm->rope_pos[i][1] > ground - 16) {
                vm->rope_pos[i][1] = ground - 16;
                for (j = 0; j < 3; j++)
                    vm->rope_vel[i][j] *= 0.5;
            }
        }
    }
    if (vm->rope_state == 3 && vm->terrain.loaded) {
        double ground = vm_ground_height(vm, vm->rope_pos[13][0],
                                         vm->rope_pos[13][2]);
        if (vm->rope_pos[13][1] >= ground - 16)
            return 1;
    }
    return 0;
}

static int rope_step(Vm *vm, VmObject *obj, VmTaskNode *node)
{
    double dest[3];
    int have = 0, i;
    if (!node->state_armed) {
        int j;
        node->state_armed = 1;
        node->steer_substate = 0;
        vm->rope_state = 1;
        for (i = 0; i < 14; i++)
            for (j = 0; j < 3; j++) {
                vm->rope_pos[i][j] = obj->pos[j];
                vm->rope_vel[i][j] = 0;
            }
    }
    for (i = 0; i < node->cmd->nargs; i++) {
        const char *s = arg_string(node->cmd, i);
        VmObject *o;
        if (!s)
            continue;
        o = vm_find_label(vm, s);
        if (o && o != obj) {
            dest[0] = o->pos[0];
            dest[1] = o->pos[1];
            dest[2] = o->pos[2];
            have = 1; /* last label wins: the "to" end */
        }
    }
    if (!have) {
        int idx = 0;
        VecPhrase v;
        /* Skip "from S to" words/strings to the vector. */
        while (idx < node->cmd->nargs &&
               node->cmd->args[idx].kind != ASC_ARG_NUMBER)
            idx++;
        if (vec_parse_args(node->cmd->args, node->cmd->nargs,
                           &idx, &v)) {
            VmWorld world = vm_default_world(vm);
            vm->current = obj;
            vm_vec_resolve(&v, &world, dest);
            vec_phrase_clear(&v);
            have = 1;
        }
    }
    if (!have)
        return 0;
    if (rope_sim(vm, obj)) {
        vm->rope_state = 0;
        return 1;
    }
    switch (node->steer_substate) {
    case 0:
        vm_player_controls(vm, obj, 0);
        node->steer_substate = 1;
        break;
    case 1:
        rope_steer(vm, obj, dest);
        if (vm->rope_state == 2)
            node->steer_substate = 2;
        break;
    case 2: {
        double dx = dest[0] - obj->pos[0];
        double dy = dest[1] - obj->pos[1];
        double dz = dest[2] - obj->pos[2];
        vm_player_controls(vm, obj, 0);
        if (dx * dx + dy * dy + dz * dz < 2000.0 * 2000.0) {
            node->steer_substate = 3;
            vm->rope_state = 3;
        }
        break;
    }
    default:
        rope_steer(vm, obj, dest);
        break;
    }
    return 0;
}

int vm_player_task_handler(Vm *vm, VmObject *obj,
                           VmTaskNode *node)
{
    const char *kw = node->cmd->keyword;
    if (strcmp(kw, "playercontrols") == 0) {
        vm_player_controls(vm, obj, 0);
        return 0; /* blocks until break_task_if, as retail */
    }
    if (strcmp(kw, "player2controls") == 0) {
        vm_player_controls(vm, obj, 1);
        return 0;
    }
    if (strcmp(kw, "playercontrolswithrope") == 0)
        return rope_step(vm, obj, node);
    if (strcmp(kw, "slave_to") == 0)
        return slave_step(vm, obj, node);
    return -1;
}
