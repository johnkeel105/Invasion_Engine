/* move.c — dynamics, steering, integration, task movement and
 * combat handlers, damage.
 *
 * Retail anchors (docs/MOVEMENT.md): dynamics record built by
 * 0x00406a70 (13 kinds, 14-float record at type+0x24, defaults
 * 0x004079a0); steering 0x0042f3a0 writes control inputs
 * (throttle object+0x3c, pitch/yaw/roll +0x68/+0x6c/+0x70) and
 * returns distance to target, 0 on arrival; per-kind dynamics
 * steps dispatched by 0x00435930 (plane 0x00437460, helicopter
 * 0x004366a0, alien 0x00437c20, vtol 0x00436ce0, tank
 * 0x004380f0, hovercraft 0x00438b40, bigship 0x00438930, gun
 * 0x00439440, gravity 0x00436280, cow inline); task handlers
 * goto 0x0048cfd0, patrol 0x0048d320, patrol_towards
 * 0x00494700, attack 0x0048db50, shoot 0x0048e040, defend
 * 0x00492c70, stop 0x0048d240, set_vel 0x0048f370, land
 * 0x0048d0e0, move_towards 0x00492520, take_to 0x00491320,
 * hurt 0x0048f5f0; damage 0x0047ba30; fire 0x00446070.
 *
 * The integration below is parameter-faithful (same record
 * fields, same velocity update shape, same arrival thresholds)
 * but the exact per-kind rotation coupling is simplified and
 * marked inference where it diverges.  Firing spawns a real
 * projectile (src/projectile.c); VmFireFn is presentation only.
 * Module name is ours.
 */
#include "vm.h"

#include <math.h>
#include <stdlib.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static char *xstrdup(const char *s)
{
    size_t n = strlen(s) + 1;
    char *p = malloc(n);
    if (p)
        memcpy(p, s, n);
    return p;
}

static double dist3(const double a[3], const double b[3])
{
    double dx = a[0] - b[0], dy = a[1] - b[1],
           dz = a[2] - b[2];
    return sqrt(dx * dx + dy * dy + dz * dz);
}

/* ------------------------------------------------------------------ */
/* Dynamics kinds and defaults */

static const char *const dyn_names[] = {
    "bigship", "tank", "hovercraft", "plane", "helicopter",
    "gun", "alien", "gravity", "vtol", "weapon", "cow", "net",
    "other", NULL
};

int vm_dynamics_kind(const char *name)
{
    int i;
    if (!name)
        return DYN_NONE;
    for (i = 0; dyn_names[i]; i++)
        if (strcmp(dyn_names[i], name) == 0)
            return i;
    return DYN_NONE;
}

/* Defaults from 0x004079a0, decoded from the float constants it
 * stores.  Fields it leaves zero stay zero. */
void vm_dynamics_defaults(int kind, VmDynamics *d)
{
    memset(d, 0, sizeof *d);
    d->kind = kind;
    d->linear_drag = 1.0; /* record[6] preset before the switch */
    switch (kind) {
    case DYN_BIGSHIP: case DYN_TANK: case DYN_HOVERCRAFT:
        d->bank_stability = 0.5;
        d->mass = 100; d->max_altitude = 100;
        d->max_vel = 60; d->linear_acc = 2;
        d->yaw_acc = 0.0083333338; d->roll_acc = 0.0027777778;
        d->linear_drag = 0.06666667; d->angular_drag = 0.06666667;
        break;
    case DYN_PLANE: case DYN_GRAVITY: case DYN_VTOL: case DYN_COW:
        d->mass = 120; d->max_vel = 85; d->min_vel = 50;
        d->linear_acc = 8; d->max_altitude = 9000;
        d->pitch_acc = 0.0016666667; d->yaw_acc = 0.0016666667;
        d->roll_acc = 0.0055555557; d->bank_stability = 0.025;
        d->linear_drag = 0.0016; d->up_thrust = 2.8235295;
        break;
    case DYN_HELICOPTER:
        d->bank_stability = 1.0;
        d->mass = 75; d->max_vel = 60; d->linear_acc = 10;
        d->max_altitude = 3200;
        d->pitch_acc = 0.019444445; d->yaw_acc = 0.0083333338;
        d->roll_acc = 0.0027777778; d->up_thrust = 2;
        d->linear_drag = 0.05; d->angular_drag = 0.05;
        break;
    case DYN_GUN:
        d->mass = 100; d->max_vel = 0; d->min_vel = 0.1;
        d->pitch_acc = 0.013888889; d->yaw_acc = 0.013888889;
        d->linear_drag = 0.12; d->angular_drag = 0.06666667;
        break;
    case DYN_ALIEN:
        d->mass = 75; d->max_vel = 60; d->linear_acc = 10;
        d->max_altitude = 2500; d->bank_stability = 0;
        d->linear_drag = 0; d->angular_drag = 0.05;
        d->pitch_acc = 0.0083333338; d->yaw_acc = 0.0083333338;
        d->roll_acc = 0.0083333338;
        break;
    default:
        break;
    }
}

/* ------------------------------------------------------------------ */
/* Small vector helpers (orientation space: forward/up as authored;
 * position y is negative-up, so a forward with positive y climbs
 * toward more negative position y — velocity y is negated when
 * integrating, see vm_integrate_object). */

static double clampd(double v, double lo, double hi)
{
    return v < lo ? lo : (v > hi ? hi : v);
}

static double vlen(const double v[3])
{
    return sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}

static void vnorm(double v[3])
{
    double l = vlen(v);
    if (l > 0) {
        v[0] /= l; v[1] /= l; v[2] /= l;
    }
}

static void vcross(const double a[3], const double b[3],
                   double out[3])
{
    out[0] = a[1] * b[2] - a[2] * b[1];
    out[1] = a[2] * b[0] - a[0] * b[2];
    out[2] = a[0] * b[1] - a[1] * b[0];
}

/* Rotate v around unit axis by angle (radians, right-hand rule). */
static void vrotate(double v[3], const double axis[3], double ang)
{
    double c = cos(ang), s = sin(ang);
    double cross[3], dot = v[0] * axis[0] + v[1] * axis[1] +
                           v[2] * axis[2];
    double r[3];
    int i;
    vcross(axis, v, cross);
    for (i = 0; i < 3; i++)
        r[i] = v[i] * c + cross[i] * s +
               axis[i] * dot * (1 - c);
    v[0] = r[0]; v[1] = r[1]; v[2] = r[2];
}

double vm_object_speed(const VmObject *obj)
{
    return obj ? vlen(obj->vel) : 0;
}

/* Damage 0x0047ba30 (batch 13): invulnerable 0x100 skips;
 * death strictly below 0 hp runs the death explosion
 * 0x0047c780 (player slots exempt in retail; our hero is
 * destroyed without exploding) and cleanup.  A volatile
 * object (set_volatile) additionally splashes like the
 * delayed-detonation node 0x00494e40: radius
 * max(3000, type radius*8), damage (radius-dist) to tasked
 * alive non-invulnerable objects — inference tying the
 * keyword to the node, named in docs/CORE.md. */
int vm_damage_object(Vm *vm, VmObject *obj, double amount)
{
    if (!obj || obj->destroyed || obj->invulnerable)
        return 0;
    obj->hitpoints -= amount;
    vm->stats.damage_events++;
    if (obj->hitpoints < 0) {
        int volatile_obj = obj->is_volatile;
        double pos[3] = { obj->pos[0], obj->pos[1], obj->pos[2] };
        double radius = obj->type && obj->type->radius > 0
                            ? obj->type->radius * 8 : 0;
        if (radius < 3000)
            radius = 3000;
        /* Batch 25: an implemented oncollision callback
         * replaces the generic explode+destroy (retail
         * 0x0047ba30); the critical-group cleanup still
         * runs after it.  Unimplemented names fall back. */
        if (vm_oncollision_death(vm, obj))
            vm_present_object_destroyed(vm, obj);
        else {
            if (!obj->hero)
                vm_explode_object(vm, obj);
            vm_destroy_object(vm, obj);
        }
        if (volatile_obj) {
            VmObject *o;
            for (o = vm->objects; o; o = o->next) {
                double d;
                if (o == obj || o->destroyed || o->invulnerable)
                    continue;
                d = dist3(pos, o->pos);
                if (d < radius)
                    vm_damage_object(vm, o, radius - d);
            }
        }
        return 1;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* Steering: retail 0x0042f3a0.  Writes control inputs, returns
 * distance to target or 0 when arrived (within the per-kind
 * threshold).  Throttle is distance/(max_vel*30) capped at 1,
 * scaled by alignment, with the min-vel floor
 * (linear_drag+drag_coeff)*min_vel/linear_acc. */

static double arrival_threshold(int kind)
{
    switch (kind) {
    case DYN_BIGSHIP: case DYN_TANK: case DYN_HOVERCRAFT:
        return 750;
    case DYN_HELICOPTER:
        return 500;
    case DYN_PLANE: case DYN_ALIEN: case DYN_VTOL: case DYN_COW:
        return 1000;
    default:
        return 500; /* kinds retail does not steer: inference */
    }
}

static double min_throttle(Vm *vm, const VmDynamics *d)
{
    if (d->linear_acc <= 0)
        return 0;
    return (d->linear_drag + vm->drag_coeff) * d->min_vel /
           d->linear_acc;
}

static double steer_to(Vm *vm, VmObject *obj, const double target[3])
{
    const VmDynamics *d = obj->type && obj->type->has_dynamics
                              ? &obj->type->dyn : NULL;
    double delta[3], dir[3], dist, dot, throttle;
    int i;
    for (i = 0; i < 3; i++)
        delta[i] = target[i] - obj->pos[i];
    /* Position y is negative-up; orientation y is up.  Work in
     * orientation space for direction: flip delta y. */
    delta[1] = -delta[1];
    dist = vlen(delta);
    if (!d) {
        /* No dynamics: retail handlers error at compile time
         * ("Object %s has no dynamics"); here, no motion. */
        obj->throttle = 0;
        return dist;
    }
    if (dist < arrival_threshold(d->kind)) {
        obj->pitch_in = obj->yaw_in = obj->roll_in = 0;
        if (d->kind != DYN_HELICOPTER)
            obj->throttle = min_throttle(vm, d);
        return 0;
    }
    for (i = 0; i < 3; i++)
        dir[i] = delta[i] / dist;
    dot = dir[0] * obj->forward[0] + dir[1] * obj->forward[1] +
          dir[2] * obj->forward[2];

    throttle = d->max_vel > 0 ? dist / (d->max_vel * 30) : 1;
    if (throttle > 1)
        throttle = 1;
    if (dot > 0)
        throttle *= dot;
    else if (vm_object_speed(obj) > d->max_vel * 0.15)
        throttle = -throttle; /* facing away at speed: brake */
    else
        throttle *= dot;
    if (throttle > 0 && throttle < min_throttle(vm, d))
        throttle = min_throttle(vm, d);
    obj->throttle = throttle;

    /* Yaw/pitch errors in orientation space. */
    {
        double right[3], yaw_err, pitch_err;
        vcross(obj->forward, obj->up, right);
        vnorm(right);
        yaw_err = dir[0] * right[0] + dir[1] * right[1] +
                  dir[2] * right[2];
        pitch_err = dir[1] - obj->forward[1] * dot;
        obj->yaw_in = clampd(yaw_err * 2, -1, 1);
        obj->pitch_in = clampd(pitch_err * 2, -1, 1);
        /* Bank into the turn for flying kinds (retail roll
         * input + bank stability coupling; simplified). */
        if (d->kind == DYN_PLANE || d->kind == DYN_ALIEN ||
            d->kind == DYN_VTOL || d->kind == DYN_COW)
            obj->roll_in = clampd(-yaw_err * 1.5, -1, 1);
        else
            obj->roll_in = 0;
    }
    return dist;
}

/* Face a point without translating (turret/shoot aiming). */
static void face_to(VmObject *obj, const double target[3],
                    double max_step)
{
    double delta[3], dir[3], axis[3], ang, dot;
    int i;
    for (i = 0; i < 3; i++)
        delta[i] = target[i] - obj->pos[i];
    delta[1] = -delta[1];
    if (vlen(delta) < 1)
        return;
    for (i = 0; i < 3; i++)
        dir[i] = delta[i];
    vnorm(dir);
    dot = clampd(obj->forward[0] * dir[0] +
                 obj->forward[1] * dir[1] +
                 obj->forward[2] * dir[2], -1, 1);
    ang = acos(dot);
    if (ang < 1e-6)
        return;
    vcross(obj->forward, dir, axis);
    if (vlen(axis) < 1e-9)
        return;
    vnorm(axis);
    if (ang > max_step)
        ang = max_step;
    vrotate(obj->forward, axis, ang);
    vrotate(obj->up, axis, ang);
    vnorm(obj->forward);
    vnorm(obj->up);
}

/* ------------------------------------------------------------------ */
/* Integration: one frame (1/30 s) of dynamics for one object.
 * Velocity update shape is the retail one (alien 0x00437c20,
 * plane 0x00437460, cow inline in 0x00435930):
 *   vel += forward*throttle*linear_acc
 *          - (linear_drag + drag_coeff)*vel
 *   clamp |vel| to max_vel; pos += vel
 * Angular rates: rate += acc*input - (angular_drag+coeff)*rate,
 * clamped to +-0.2 rad/frame, then orientation rotates.
 * Gravity applies to gravity/weapon/cow kinds (and as a stall
 * term for plane, simplified away here — inference). */

/* ------------------------------------------------------------------ */
/* Keyframe animation (batch 21).  Retail: controller
 * 0x0043c2a0, forward stepper 0x0043c030, reverse stepper
 * 0x0043c160, node lookup 0x0043c6c0 (preorder countdown),
 * end_animation snap 0x0043c5a0, matrix interpolation
 * 0x0042b8f0 (lerp translation + basis rows, renormalise,
 * cross for the third row), clip built by .odl animate
 * handler 0x00409560 (src/object.c).  The controller arms
 * one clip entry per frame, so parts stagger by a frame;
 * a wait entry blocks arming until the last armed part
 * finishes; each part timer runs 1 -> 0 at 0.05/frame
 * (20 frames per keyframe).  Reverse arms entries in
 * reverse order toward the part's authored placement
 * matrix (retail: previous keyframe / type base matrix;
 * shipped clips carry one keyframe per part, so the base
 * is the authored child position). */

static const VmType *anim_find_part(const VmType *type,
                                    const char *name)
{
    const VmType *child;
    if (!type || !name)
        return NULL;
    if (strcmp(type->name, name) == 0)
        return type;
    for (child = type->first_child; child;
         child = child->next_sibling) {
        const VmType *hit = anim_find_part(child, name);
        if (hit)
            return hit;
    }
    return NULL;
}

static void anim_authored_matrix(const VmType *part,
                                 double m[12])
{
    double pos[3] = { 0, 0, 0 };
    double fwd[3] = { 0, 0, 1 }, up[3] = { 0, 1, 0 };
    double right[3], len;
    int c;
    if (part && part->has_position &&
        part->position.kind == VEC_ABSOLUTE)
        for (c = 0; c < 3; c++)
            pos[c] = part->position.v[c];
    if (part && part->has_forward)
        for (c = 0; c < 3; c++) {
            fwd[c] = part->forward[c];
            up[c] = part->up[c];
        }
    len = sqrt(fwd[0] * fwd[0] + fwd[1] * fwd[1] +
               fwd[2] * fwd[2]);
    if (len > 0)
        for (c = 0; c < 3; c++)
            fwd[c] /= len;
    len = sqrt(up[0] * up[0] + up[1] * up[1] + up[2] * up[2]);
    if (len > 0)
        for (c = 0; c < 3; c++)
            up[c] /= len;
    right[0] = up[1] * fwd[2] - up[2] * fwd[1];
    right[1] = up[2] * fwd[0] - up[0] * fwd[2];
    right[2] = up[0] * fwd[1] - up[1] * fwd[0];
    len = sqrt(right[0] * right[0] + right[1] * right[1] +
               right[2] * right[2]);
    if (len > 0)
        for (c = 0; c < 3; c++)
            right[c] /= len;
    up[0] = fwd[1] * right[2] - fwd[2] * right[1];
    up[1] = fwd[2] * right[0] - fwd[0] * right[2];
    up[2] = fwd[0] * right[1] - fwd[1] * right[0];
    for (c = 0; c < 3; c++) {
        m[c] = right[c];
        m[3 + c] = up[c];
        m[6 + c] = fwd[c];
        m[9 + c] = pos[c];
    }
}

static struct VmAnimNode *anim_node(VmObject *obj,
                                    const VmType *part)
{
    int i;
    for (i = 0; i < obj->n_anim_nodes; i++)
        if (obj->anim_nodes[i].part_type == part)
            return &obj->anim_nodes[i];
    if (obj->n_anim_nodes == obj->anim_nodes_cap) {
        int cap = obj->anim_nodes_cap
                      ? obj->anim_nodes_cap * 2
                      : 8;
        obj->anim_nodes = realloc(
            obj->anim_nodes,
            (size_t)cap * sizeof *obj->anim_nodes);
        obj->anim_nodes_cap = cap;
    }
    {
        struct VmAnimNode *n =
            &obj->anim_nodes[obj->n_anim_nodes++];
        memset(n, 0, sizeof *n);
        n->part_type = part;
        anim_authored_matrix(part, n->matrix);
        return n;
    }
}

const struct VmAnimNode *vm_anim_node_for(const VmObject *obj,
                                          const VmType *part)
{
    int i;
    if (!obj || !part)
        return NULL;
    for (i = 0; i < obj->n_anim_nodes; i++)
        if (obj->anim_nodes[i].part_type == part)
            return &obj->anim_nodes[i];
    return NULL;
}

static int anim_any_armed(const VmObject *obj)
{
    int i;
    for (i = 0; i < obj->n_anim_nodes; i++)
        if (obj->anim_nodes[i].armed)
            return 1;
    return 0;
}

static void anim_arm(VmObject *obj, const VmAnimEntry *e,
                     int forward)
{
    const VmType *part =
        anim_find_part(obj->type, e->part);
    struct VmAnimNode *n;
    if (!part)
        return; /* retail: "Anim obj %s not found" fatal */
    n = anim_node(obj, part);
    memcpy(n->from, n->matrix, sizeof n->from);
    if (forward)
        memcpy(n->target, e->matrix, sizeof n->target);
    else
        anim_authored_matrix(part, n->target);
    n->timer = 1.0;
    n->armed = 1;
}

void vm_anim_step(VmObject *obj)
{
    const VmType *type = obj->type;
    int i;
    if (!obj->anim_dir || !type || type->n_anim_entries == 0) {
        /* No clip: retail controller returns at once and the
         * direction never clears; ours clears so task
         * animate on a clip-less type cannot deadlock
         * (named deviation). */
        if (obj->anim_dir && (!type ||
                              type->n_anim_entries == 0))
            obj->anim_dir = 0;
        return;
    }
    obj->anim_frame += obj->anim_dir;
    /* Controller: arm at most one entry this frame. */
    if (obj->anim_dir > 0) {
        if (obj->anim_pos < type->n_anim_entries) {
            const VmAnimEntry *e =
                &type->anim_entries[(int)obj->anim_pos];
            if (!e->part) { /* wait */
                if (!anim_any_armed(obj))
                    obj->anim_pos += 1;
            } else {
                anim_arm(obj, e, 1);
                obj->anim_pos += 1;
            }
        }
    } else {
        if (obj->anim_pos > 0) {
            const VmAnimEntry *e =
                &type->anim_entries[(int)obj->anim_pos - 1];
            if (!e->part) {
                if (!anim_any_armed(obj))
                    obj->anim_pos -= 1;
            } else {
                anim_arm(obj, e, 0);
                obj->anim_pos -= 1;
            }
        }
    }
    /* Steppers: advance every armed part. */
    for (i = 0; i < obj->n_anim_nodes; i++) {
        struct VmAnimNode *n = &obj->anim_nodes[i];
        double t;
        int c;
        if (!n->armed)
            continue;
        n->timer -= 0.05;
        if (n->timer <= 0) {
            memcpy(n->matrix, n->target, sizeof n->matrix);
            n->armed = 0;
            continue;
        }
        t = 1.0 - n->timer;
        for (c = 0; c < 12; c++)
            n->matrix[c] =
                n->from[c] + (n->target[c] - n->from[c]) * t;
        /* Renormalise basis rows, third row = cross
         * (0x0042b8f0 with 0x00413990/0x00412750). */
        {
            double len = sqrt(n->matrix[0] * n->matrix[0] +
                              n->matrix[1] * n->matrix[1] +
                              n->matrix[2] * n->matrix[2]);
            if (len > 0)
                for (c = 0; c < 3; c++)
                    n->matrix[c] /= len;
            len = sqrt(n->matrix[3] * n->matrix[3] +
                       n->matrix[4] * n->matrix[4] +
                       n->matrix[5] * n->matrix[5]);
            if (len > 0)
                for (c = 0; c < 3; c++)
                    n->matrix[3 + c] /= len;
            n->matrix[6] = n->matrix[1] * n->matrix[5] -
                           n->matrix[2] * n->matrix[4];
            n->matrix[7] = n->matrix[2] * n->matrix[3] -
                           n->matrix[0] * n->matrix[5];
            n->matrix[8] = n->matrix[0] * n->matrix[4] -
                           n->matrix[1] * n->matrix[3];
        }
    }
    if (!anim_any_armed(obj) &&
        ((obj->anim_dir > 0 &&
          obj->anim_pos >= type->n_anim_entries) ||
         (obj->anim_dir < 0 && obj->anim_pos <= 0)))
        obj->anim_dir = 0;
}

void vm_anim_end(VmObject *obj)
{
    /* end_animation 0x0043c5a0: snap every clip part to its
     * final keyframe, position to the clip end.  Retail
     * does not clear the direction here; the controller
     * clears it next step (steppers idle at terminator). */
    const VmType *type = obj->type;
    int i;
    if (!type)
        return;
    for (i = 0; i < type->n_anim_entries; i++) {
        const VmAnimEntry *e = &type->anim_entries[i];
        const VmType *part;
        struct VmAnimNode *n;
        if (!e->part)
            continue;
        part = anim_find_part(type, e->part);
        if (!part)
            continue;
        n = anim_node(obj, part);
        memcpy(n->matrix, e->matrix, sizeof n->matrix);
        n->armed = 0;
    }
    obj->anim_pos = type->n_anim_entries;
}

void vm_integrate_object(Vm *vm, VmObject *obj)
{
    const VmDynamics *d;
    double drag, adrag, speed;
    int i, flying;
    if (obj->destroyed || obj->inert)
        return;
    vm_anim_step(obj);
    if (obj->fuel > 0) {
        obj->fuel -= obj->fuel_rate;
        if (obj->fuel < 0)
            obj->fuel = 0;
    }
    if (obj->invuln_timer > 0 && --obj->invuln_timer == 0)
        obj->invulnerable = 0;
    if (obj->mirror_timer > 0 && --obj->mirror_timer == 0)
        obj->mirror = 0;
    /* Low-health smoke (retail 0x0043cb90, batch 19):
     * below the difficulty-indexed threshold a damaged
     * object emits grey smoke sprites (colour 0x80787878);
     * kind-specific death/detach arms not modelled.
     * Threshold 25% and 6-frame cadence are inference
     * (retail counter caps at 200). */
    if (obj->type && obj->type->hitpoints > 0 &&
        obj->hitpoints > 0 &&
        obj->hitpoints < obj->type->hitpoints * 0.25 &&
        (vm->framecount + obj->id) % 6 == 0)
        vm_spawn_sprite(vm, VM_SPRITE_SMOKE, 40, obj->pos,
                        160, 0x80787878u);
    if (obj->fire_cooldown > 0)
        obj->fire_cooldown--;
    if (obj->secondary_cooldown > 0)
        obj->secondary_cooldown--;
    d = obj->type && obj->type->has_dynamics ? &obj->type->dyn
                                             : NULL;
    if (!d) {
        if (vm_object_speed(obj) > 0) {
            for (i = 0; i < 3; i++)
                obj->pos[i] += obj->vel[i];
            obj->distance_travelled += vm_object_speed(obj);
            vm->stats.objects_moved++;
        }
        return;
    }
    drag = d->linear_drag + vm->drag_coeff;
    adrag = d->angular_drag + vm->drag_coeff;
    flying = d->kind == DYN_PLANE || d->kind == DYN_ALIEN ||
             d->kind == DYN_VTOL || d->kind == DYN_HELICOPTER ||
             d->kind == DYN_COW;

    /* Angular rates and orientation.  Gun kind included since
     * batch 7: retail gun step 0x00439440 integrates pitch/yaw
     * rates the same way (rate += acc*input - drag*rate, then
     * rotate), with max/min angle and yaw limits zeroing the
     * rate at the stops — the limit checks are simplified to
     * the pitch clamp below (docs/PLAYER.md). */
    {
        double roll_in = d->kind == DYN_GUN ? 0 : obj->roll_in;
        double right[3];
        obj->ang_rate[0] += d->pitch_acc * obj->pitch_in -
                            adrag * obj->ang_rate[0];
        obj->ang_rate[1] += d->yaw_acc * obj->yaw_in -
                            adrag * obj->ang_rate[1];
        obj->ang_rate[2] += d->roll_acc * roll_in -
                            adrag * obj->ang_rate[2];
        for (i = 0; i < 3; i++)
            obj->ang_rate[i] =
                clampd(obj->ang_rate[i], -0.2, 0.2);
        vcross(obj->forward, obj->up, right);
        vnorm(right);
        vrotate(obj->forward, obj->up, -obj->ang_rate[1]);
        vrotate(right, obj->up, -obj->ang_rate[1]);
        vrotate(obj->forward, right, obj->ang_rate[0]);
        vrotate(obj->up, right, obj->ang_rate[0]);
        vrotate(obj->up, obj->forward, obj->ang_rate[2]);
        /* Bank stability: ease up back toward world up when
         * not deliberately rolling. */
        if (obj->roll_in == 0 && d->bank_stability > 0) {
            double world_up[3] = { 0, 1, 0 };
            double k = clampd(d->bank_stability, 0, 1) * 0.05;
            for (i = 0; i < 3; i++)
                obj->up[i] += (world_up[i] - obj->up[i]) * k;
        }
        vnorm(obj->forward);
        vnorm(obj->up);

        /* Gun stops (batch 8): retail gun step 0x00439440
         * zeroes pitch/yaw rates at the authored max/min
         * angle (record[2]/[3] cosines) and max/min yaw
         * (record[9]/[10] radians) against the child turret
         * body.  Our hierarchy is flat, so elevation stops
         * are against world horizontal and yaw stops against
         * the forward the gun first integrated with — named
         * deviation, docs/IAN.md. */
        if (d->kind == DYN_GUN && d->has_gun_stops) {
            double elev, lo, hi;
            if (!obj->has_gun_home) {
                for (i = 0; i < 3; i++)
                    obj->gun_home[i] = obj->forward[i];
                obj->has_gun_home = 1;
            }
            elev = asin(clampd(obj->forward[1], -1, 1));
            lo = (d->has_gun_stops & 2)
                     ? asin(clampd(d->gun_elev_min_cos, -1, 1))
                     : -1.5707963;
            hi = (d->has_gun_stops & 1)
                     ? asin(clampd(d->gun_elev_max_cos, -1, 1))
                     : 1.5707963;
            if (elev < lo || elev > hi) {
                double target = elev < lo ? lo : hi;
                double delta = target - elev;
                vcross(obj->forward, obj->up, right);
                vnorm(right);
                vrotate(obj->forward, right, delta);
                vrotate(obj->up, right, delta);
                vnorm(obj->forward);
                vnorm(obj->up);
                obj->ang_rate[0] = 0;
            }
            if ((d->has_gun_stops & 12) == 12 &&
                d->gun_yaw_max - d->gun_yaw_min < 3.14159265) {
                double home_yaw = atan2(obj->gun_home[0],
                                        obj->gun_home[2]);
                double yaw = atan2(obj->forward[0],
                                   obj->forward[2]);
                double rel = yaw - home_yaw;
                while (rel > 3.14159265) rel -= 6.2831853;
                while (rel < -3.14159265) rel += 6.2831853;
                if (rel < d->gun_yaw_min || rel > d->gun_yaw_max) {
                    double target = rel < d->gun_yaw_min
                                        ? d->gun_yaw_min
                                        : d->gun_yaw_max;
                    double world_up[3] = { 0, 1, 0 };
                    vrotate(obj->forward, world_up,
                            -(target - rel));
                    vrotate(obj->up, world_up, -(target - rel));
                    vnorm(obj->forward);
                    vnorm(obj->up);
                    obj->ang_rate[1] = 0;
                }
            }
        }
    }

    /* Velocity.  Orientation y is up; position y is
     * negative-up, so the y component flips sign. */
    obj->vel[0] += obj->forward[0] * obj->throttle *
                       d->linear_acc -
                   drag * obj->vel[0];
    obj->vel[2] += obj->forward[2] * obj->throttle *
                       d->linear_acc -
                   drag * obj->vel[2];
    obj->vel[1] += -obj->forward[1] * obj->throttle *
                       d->linear_acc -
                   drag * obj->vel[1];
    if (d->kind == DYN_GRAVITY || d->kind == DYN_WEAPON ||
        d->kind == DYN_COW)
        obj->vel[1] += vm->gravity;
    if (d->kind == DYN_HELICOPTER || d->kind == DYN_VTOL)
        obj->vel[1] -= d->up_thrust * obj->throttle * 0.1;
    speed = vm_object_speed(obj);
    if (d->max_vel > 0 && speed > d->max_vel) {
        double s = d->max_vel / speed;
        for (i = 0; i < 3; i++)
            obj->vel[i] *= s;
        speed = d->max_vel;
    }

    for (i = 0; i < 3; i++)
        obj->pos[i] += obj->vel[i];
    if (speed > 0.01) {
        obj->distance_travelled += speed;
        vm->stats.objects_moved++;
    }

    /* Altitude and ground.  y negative-up: ceiling is
     * -max_altitude, floor is ground height. */
    if (flying && d->max_altitude > 0 &&
        obj->pos[1] < -d->max_altitude)
        obj->pos[1] = -d->max_altitude;
    if (obj->pos[1] > 0 && d->kind != DYN_GRAVITY &&
        d->kind != DYN_WEAPON)
        obj->pos[1] = 0;
    if (vm->terrain.loaded) {
        double ground = vm_ground_height(vm, obj->pos[0],
                                         obj->pos[2]);
        if (d->kind == DYN_TANK) {
            obj->pos[1] = ground;
            obj->vel[1] = 0;
        } else if (obj->pos[1] > ground) {
            obj->pos[1] = ground;
            if (obj->vel[1] > 0)
                obj->vel[1] = 0;
        }
    }
}

void vm_integrate_all(Vm *vm)
{
    VmObject *o;
    for (o = vm->objects; o; o = o->next)
        vm_integrate_object(vm, o);
    /* fixed_to "label" at V (0x00488650, batch 13): rigid
     * offset in the master's basis — e.g. the hero twin-gun
     * fixed to the battleship.  Offset y is authored up
     * (negative in data), applied in position space. */
    for (o = vm->objects; o; o = o->next) {
        VmObject *m;
        double right[3], off[3];
        if (!o->fixed_to || o->destroyed)
            continue;
        m = vm_find_label(vm, o->fixed_to);
        if (!m || m == o)
            continue;
        vcross(m->forward, m->up, right);
        vnorm(right);
        off[0] = right[0] * o->fixed_offset[0] +
                 m->forward[0] * o->fixed_offset[2];
        off[2] = right[2] * o->fixed_offset[0] +
                 m->forward[2] * o->fixed_offset[2];
        off[1] = o->fixed_offset[1];
        o->pos[0] = m->pos[0] + off[0];
        o->pos[1] = m->pos[1] + off[1];
        o->pos[2] = m->pos[2] + off[2];
        o->vel[0] = m->vel[0];
        o->vel[1] = m->vel[1];
        o->vel[2] = m->vel[2];
    }
    /* Hero docked on a pad/pod (0x00429d50, batch 28):
     * rigid attach at the captured offset; player axis
     * input undocks (retail undock arm unread). */
    for (o = vm->objects; o; o = o->next) {
        VmObject *m = o->docked_to;
        if (o->dock_cooldown > 0)
            o->dock_cooldown--;
        int pi = o->player_index;
        if (!m)
            continue;
        if (o->destroyed || m->destroyed ||
            (pi >= 0 && pi < 2 &&
             (vm->input[pi].axis_x != 0 ||
              vm->input[pi].axis_y != 0))) {
            o->docked_to = NULL;
            o->dock_cooldown = 30;
            continue;
        }
        o->pos[0] = m->pos[0] + o->dock_offset[0];
        o->pos[1] = m->pos[1] + o->dock_offset[1];
        o->pos[2] = m->pos[2] + o->dock_offset[2];
        o->vel[0] = m->vel[0];
        o->vel[1] = m->vel[1];
        o->vel[2] = m->vel[2];
    }
}

/* ------------------------------------------------------------------ */
/* Target acquisition (attack/shoot/defend compile + execute).
 * Retail: label argument resolves a label record; group argument
 * picks a group member (0x004909b0); no argument picks the
 * closest enemy (0x00479fd0 / 0x00445dc0 hero fallback), with
 * side determined by the object's group flags.  Our side rule
 * is inference from data vocabulary: aliens vs human/allies. */

int vm_object_side(const VmObject *o)
{
    const char *g;
    if (o->side_override >= 0)
        return o->side_override;
    g = o->type ? o->type->group : NULL;
    if (!g)
        return 0;
    if (strcmp(g, "aliens") == 0 || strcmp(g, "alien") == 0)
        return 1;
    if (strcmp(g, "human") == 0 || strcmp(g, "humans") == 0 ||
        strcmp(g, "allies") == 0)
        return 2;
    return 0;
}

static VmObject *closest_enemy(Vm *vm, VmObject *obj)
{
    VmObject *o, *best = NULL;
    double best_d = 0;
    int side = vm_object_side(obj);
    for (o = vm->objects; o; o = o->next) {
        double dx, dy, dz, dist;
        if (o == obj || o->destroyed || o->inert)
            continue;
        if (side && vm_object_side(o) && vm_object_side(o) == side)
            continue;
        if (!side && !o->hero)
            continue;
        dx = o->pos[0] - obj->pos[0];
        dy = o->pos[1] - obj->pos[1];
        dz = o->pos[2] - obj->pos[2];
        dist = dx * dx + dy * dy + dz * dz;
        if (!best || dist < best_d) {
            best = o;
            best_d = dist;
        }
    }
    if (!best && vm->hero && vm->hero != obj &&
        !vm->hero->destroyed)
        best = vm->hero;
    return best;
}

static VmObject *first_group_member(Vm *vm, const char *group,
                                    VmObject *exclude)
{
    VmObject *o;
    for (o = vm->objects; o; o = o->next) {
        if (o == exclude || o->destroyed)
            continue;
        if ((o->label && strcmp(o->label, group) == 0) ||
            (o->type && o->type->group &&
             strcmp(o->type->group, group) == 0) ||
            (o->type && o->type->subgroup &&
             strcmp(o->type->subgroup, group) == 0))
            return o;
    }
    return NULL;
}

/* Resolve an attack/shoot argument: "label", group "name", or
 * nothing (closest enemy).  Returns NULL when no target. */
static VmObject *acquire_target(Vm *vm, VmObject *obj,
                                const AscCommand *cmd)
{
    int i;
    for (i = 0; i < cmd->nargs; i++) {
        if (cmd->args[i].kind == ASC_ARG_WORD &&
            cmd->args[i].text &&
            strcmp(cmd->args[i].text, "group") == 0 &&
            i + 1 < cmd->nargs &&
            cmd->args[i + 1].kind == ASC_ARG_STRING)
            return first_group_member(vm,
                                      cmd->args[i + 1].text, obj);
        if (cmd->args[i].kind == ASC_ARG_STRING) {
            VmObject *o = vm_find_label(vm, cmd->args[i].text);
            if (o)
                return o;
            return first_group_member(vm, cmd->args[i].text, obj);
        }
    }
    return closest_enemy(vm, obj);
}

static int has_group_or_no_arg(const AscCommand *cmd)
{
    /* Retail attack re-acquires after a kill only when the
     * argument was absent or a group (node+0xc == 0 and
     * node+0x14 == 0); a label target ends the task. */
    int i;
    for (i = 0; i < cmd->nargs; i++)
        if (cmd->args[i].kind == ASC_ARG_STRING)
            return 0;
    return 1;
}

/* Weapon table fields for the armed weapon (batch 13,
 * docs/CORE.md): speed = dynamics max vel, lifetime =
 * dynamics range field, fire-angle cos = dynamics record[6]
 * (linear_drag slot for weapon kind), as patched into the
 * retail table by 0x00499520. */
#define FIRE_RANGE 15000.0
static VmType *weapon_type(Vm *vm, VmObject *obj, int secondary)
{
    const char *name = secondary ? obj->secondary_armed_with
                                 : obj->armed_with;
    return name && vm->types ? vm_types_find(vm->types, name)
                             : NULL;
}

static void weapon_fields(Vm *vm, VmObject *obj, int secondary,
                          double *speed, double *lifetime,
                          double *fire_cos)
{
    VmType *w = weapon_type(vm, obj, secondary);
    *speed = 360; *lifetime = 50; *fire_cos = 0;
    if (w && w->has_dynamics) {
        if (w->dyn.max_vel > 0) *speed = w->dyn.max_vel;
        if (w->dyn.min_vel > 0) *lifetime = w->dyn.min_vel;
        *fire_cos = w->dyn.linear_drag;
    }
}

static double weapon_range(Vm *vm, VmObject *obj, int secondary)
{
    double speed, lifetime, cos_;
    weapon_fields(vm, obj, secondary, &speed, &lifetime, &cos_);
    return speed * lifetime;
}

/* Retail fire 0x00446070 / 0x00446410 (batch 13): cooldown
 * and cannon list gate the shot; the range check runs ONLY
 * for weapon indices 12/20 (ENERGY 1 / ENERGY 2) against the
 * target distance.  Every other weapon fires whenever the
 * caller decides — AI range discipline is the aim helper's
 * 0.75*range fire bit, not fire itself.  This drops the
 * batch-6 all-weapon range-gate deviation.  Direction is the
 * aim point when given (main), else body forward; secondary
 * always fires along forward.  Returns 1 if a shot fired. */
static int fire_at(Vm *vm, VmObject *obj, VmObject *target,
                   const double *aim, int secondary)
{
    long *cooldown = secondary ? &obj->secondary_cooldown
                               : &obj->fire_cooldown;
    double rate = secondary ? obj->secondary_rate
                            : obj->armed_rate;
    const char *name = secondary ? obj->secondary_armed_with
                                 : obj->armed_with;
    double dir[3];
    int i;
    if (*cooldown > 0 || !name)
        return 0;
    if (name && (strcmp(name, "ENERGY 1") == 0 ||
                 strcmp(name, "ENERGY 2") == 0)) {
        double dx, dy, dz;
        if (!target || target->destroyed)
            return 0;
        dx = target->pos[0] - obj->pos[0];
        dy = target->pos[1] - obj->pos[1];
        dz = target->pos[2] - obj->pos[2];
        if (sqrt(dx * dx + dy * dy + dz * dz) >
            weapon_range(vm, obj, secondary))
            return 0;
    }
    *cooldown = rate > 0 ? (long)rate : 30;
    if (secondary)
        vm->stats.secondary_shots++;
    else
        vm->stats.shots_fired++;
    if (aim && !secondary) {
        for (i = 0; i < 3; i++)
            dir[i] = aim[i] - obj->pos[i];
    } else {
        dir[0] = obj->forward[0];
        dir[1] = -obj->forward[1];
        dir[2] = obj->forward[2];
    }
    vm_spawn_projectile_dir(vm, obj, dir, target, secondary);
    if (vm->fire)
        vm->fire(vm, obj, target, secondary, vm->fire_ctx);
    return 1;
}

static int try_fire(Vm *vm, VmObject *obj, VmObject *target,
                    int secondary)
{
    if (!target || target->destroyed)
        return 0;
    return fire_at(vm, obj, target, target->pos, secondary);
}

/* Aim/fire decision helper, retail 0x00430c30 (batch 13):
 * lead t = dist*1.1/mainSpeed, aim point = target pos +
 * target vel*t; main bit when dist < range*0.75 and
 * alignment dot > fire-angle cos (point blank <1000: only
 * dot > 0.5); secondary bit when rounds remain, dist <
 * secRange, dot > sec fire cos, and a rounds-scaled random
 * draw or dot >= 0.9995.  Callers fire secondary instead of
 * main when both bits are set. */
static int aim_decision(Vm *vm, VmObject *obj, VmObject *target,
                        double aim[3], double *range_out,
                        double *dot_out)
{
    double speed, lifetime, fire_cos, range, dist, dot;
    double delta[3], dir[3];
    int bits = 0, i;
    weapon_fields(vm, obj, 0, &speed, &lifetime, &fire_cos);
    range = speed * lifetime;
    for (i = 0; i < 3; i++)
        delta[i] = target->pos[i] - obj->pos[i];
    dist = vlen(delta);
    for (i = 0; i < 3; i++)
        dir[i] = dist > 0 ? delta[i] / dist : 0;
    /* Alignment in orientation space (forward y up). */
    dot = dir[0] * obj->forward[0] - dir[1] * obj->forward[1] +
          dir[2] * obj->forward[2];
    {
        double t = speed > 0 ? dist * 1.1 / speed : 0;
        for (i = 0; i < 3; i++)
            aim[i] = target->pos[i] + target->vel[i] * t;
    }
    if (range_out) *range_out = range;
    if (dot_out) *dot_out = dot;
    if (dist >= 1000) {
        if (dist < range * 0.75 && dot > fire_cos)
            bits |= 1;
    } else if (dot > 0.5) {
        bits |= 1;
    }
    if (obj->secondary_rounds != 0 && obj->secondary_armed_with) {
        double ss, sl, sc;
        weapon_fields(vm, obj, 1, &ss, &sl, &sc);
        if (dist < ss * sl && dot > sc) {
            /* Retail: randByte < rounds*0.05*32, i.e. a
             * per-frame probability of rounds/160. */
            double p = obj->secondary_rounds * 0.05 * 32 / 256.0;
            vm->rand_state = (long)((unsigned)vm->rand_state *
                                    1103515245u + 12345u);
            if (((vm->rand_state >> 16) & 0x7fff) / 32768.0 < p ||
                dot >= 0.9995)
                bits |= 2;
        }
    }
    return bits;
}

/* Fire per the aim-decision bits: secondary pre-empts main. */
static void fire_bits(Vm *vm, VmObject *obj, VmObject *target,
                      const double aim[3], int bits)
{
    if (bits > 1) {
        if (fire_at(vm, obj, target, NULL, 1) &&
            obj->secondary_rounds > 0 &&
            !(vm->cheats & VM_CHEAT_INF_WEPS))
            obj->secondary_rounds--;
    } else if (bits == 1) {
        fire_at(vm, obj, target, aim, 0);
    }
}

/* Ground avoidance 0x004351e0 / altitude hold 0x00430790 /
 * roll levelling 0x00430990, simplified shapes (batch 13):
 * pitch up when clearance is low, pitch toward a hold
 * height, roll back upright when inverted. */
static void ground_avoid(Vm *vm, VmObject *obj)
{
    double ground, clearance;
    if (!vm->terrain.loaded)
        return;
    ground = vm_ground_height(vm, obj->pos[0], obj->pos[2]);
    clearance = ground - obj->pos[1];
    if (clearance < 1000) {
        double p = clampd((1000 - clearance) / 1000, 0, 1);
        if (p > obj->pitch_in)
            obj->pitch_in = p;
    }
}

static void altitude_hold(VmObject *obj, double height)
{
    /* Hold at y = -height (negative-up). */
    obj->pitch_in = clampd((obj->pos[1] + height) / 2000,
                           -1, 1);
}

static void roll_level(VmObject *obj)
{
    if (obj->up[1] <= 0)
        obj->roll_in = obj->up[0] > 0 ? -1 : 1;
}

static double horiz_dist(const VmObject *a, const double p[3])
{
    double dx = p[0] - a->pos[0], dz = p[2] - a->pos[2];
    return sqrt(dx * dx + dz * dz);
}

/* Per-kind attack steering (batch 13): dispatch 0x00433070
 * to ground 0x00432300, plane/vtol 0x00431090, helicopter
 * 0x00431750, alien/cow 0x00431b40.  Substate 0 engage,
 * 1 break-off to the stored point, 2 ground detour.  The
 * shapes and constants are the evidenced ones; helper
 * semantics (ground check, stored-point steering, ground
 * steering) are simplified and marked in docs/CORE.md. */
static void attack_steer(Vm *vm, VmObject *obj,
                         VmTaskNode *node, VmObject *target)
{
    const VmDynamics *d = obj->type && obj->type->has_dynamics
                              ? &obj->type->dyn : NULL;
    int kind = d ? d->kind : DYN_NONE;
    double aim[3], range, dot, hd;
    int bits = aim_decision(vm, obj, target, aim, &range, &dot);
    double tradius = target->type && target->type->radius > 0
                         ? target->type->radius : 200;
    hd = horiz_dist(obj, target->pos);
    fire_bits(vm, obj, target, aim, bits);

    if (kind == DYN_BIGSHIP || kind == DYN_TANK ||
        kind == DYN_HOVERCRAFT) {
        /* 0x00432300 */
        if (!(bits & 1) && obj->throttle == 0) {
            if (++node->steer_counter >= 3) {
                node->stored[0] = obj->pos[0] +
                    obj->forward[0] * 1500;
                node->stored[1] = obj->pos[1];
                node->stored[2] = obj->pos[2] +
                    obj->forward[2] * 1500;
                node->has_stored = 1;
                node->steer_substate = 1;
                node->steer_counter = 0;
            }
        } else if (bits & 1) {
            if (++node->steer_counter > 6) {
                if (obj->throttle == 0) {
                    node->stored[0] = obj->pos[0] +
                        obj->forward[0] * 1500;
                    node->stored[1] = obj->pos[1];
                    node->stored[2] = obj->pos[2] +
                        obj->forward[2] * 1500;
                    node->has_stored = 1;
                    node->steer_substate = 1;
                }
                node->steer_counter = 0;
            }
        }
        if (node->steer_substate == 1) {
            if (hd >= 8000 ||
                steer_to(vm, obj, node->stored) == 0)
                node->steer_substate = 0;
            return;
        }
        if (hd >= 3000) {
            steer_to(vm, obj, aim);
        } else if (hd >= 2000 && hd >= 2 * tradius) {
            /* 2000-3000 band: stop and shoot. */
            steer_to(vm, obj, aim);
            obj->throttle = 0;
        } else {
            /* Close: sidestep if the target is active. */
            double activity = hd <= 2 * tradius ? 1.0
                : (target->type && target->type->has_dynamics &&
                   target->type->dyn.kind == DYN_HELICOPTER
                       ? target->pitch_in : target->throttle);
            if (activity > 0.25) {
                double right[3];
                vcross(obj->forward, obj->up, right);
                vnorm(right);
                node->stored[0] = obj->pos[0] +
                    right[0] * (dot < 0 ? -2000 : 2000);
                node->stored[1] = obj->pos[1];
                node->stored[2] = obj->pos[2] +
                    right[2] * (dot < 0 ? -2000 : 2000);
                node->has_stored = 1;
                node->steer_substate = 1;
            } else {
                steer_to(vm, obj, aim);
                obj->throttle = 0;
            }
        }
        return;
    }

    if (kind == DYN_HELICOPTER) {
        /* 0x00431750 */
        if (bits & 1) {
            if (++node->steer_counter > 31) {
                node->steer_counter = 0;
                if (obj->pitch_in == 0 &&
                    fabs(obj->pos[1] - aim[1]) < 300) {
                    node->stored[0] = target->pos[0] +
                        obj->forward[0] * 3000;
                    node->stored[1] = obj->pos[1];
                    node->stored[2] = target->pos[2] +
                        obj->forward[2] * 3000;
                    node->has_stored = 1;
                    node->steer_substate = 1;
                }
            }
        }
        if (node->steer_substate == 1) {
            if (hd >= range * 0.4) {
                node->steer_substate = 0;
            } else {
                if (steer_to(vm, obj, node->stored) == 0)
                    node->steer_substate = 0;
                altitude_hold(obj, -target->pos[1]);
                obj->pitch_in = 1;
                roll_level(obj);
            }
        } else if (node->steer_substate == 2) {
            node->stored[0] = aim[0];
            node->stored[2] = aim[2];
            if (steer_to(vm, obj, node->stored) == 0)
                node->steer_substate = 0;
        } else {
            aim[1] -= obj->forward[1] *
                      sqrt((aim[0] - obj->pos[0]) *
                           (aim[0] - obj->pos[0]) +
                           (aim[1] - obj->pos[1]) *
                           (aim[1] - obj->pos[1]) +
                           (aim[2] - obj->pos[2]) *
                           (aim[2] - obj->pos[2]));
            steer_to(vm, obj, aim);
            if (hd < range * 0.3)
                obj->pitch_in = 0; /* hover and shoot */
        }
        ground_avoid(vm, obj);
        return;
    }

    /* Plane/vtol 0x00431090 and alien/cow 0x00431b40 share
     * the shape; constants differ. */
    {
        int alien = kind == DYN_ALIEN || kind == DYN_COW;
        double alt_off = alien ? 2000 : 750;
        double break_dist = alien
            ? (4000 > 2 * tradius ? 4000 : 2 * tradius)
            : (4000 > 3 * tradius ? 4000 : 3 * tradius);
        double roll_thresh = alien ? 0.009722 : 0.004444;
        if (bits & 1) {
            if (++node->steer_counter > 15) {
                node->steer_counter = 0;
                if (obj->throttle == 0 &&
                    fabs(obj->pos[1] - aim[1]) < 300) {
                    double back = alien ? 4000 : -3000;
                    node->stored[0] = target->pos[0] +
                        obj->forward[0] * back;
                    node->stored[1] = obj->pos[1];
                    node->stored[2] = target->pos[2] +
                        obj->forward[2] * back;
                    node->has_stored = 1;
                    node->steer_substate = 1;
                }
            }
        }
        if (node->steer_substate == 1) {
            double limit = alien ? range * 0.4 : range * 0.5;
            if (hd >= limit) {
                node->steer_substate = 0;
            } else {
                if (steer_to(vm, obj, node->stored) == 0)
                    node->steer_substate = 0;
                altitude_hold(obj, 2000);
                roll_level(obj);
                if (alien)
                    obj->throttle = 1;
            }
            ground_avoid(vm, obj);
            return;
        }
        if (node->steer_substate == 2) {
            if (alien) {
                if (++node->steer_counter > 2 ||
                    steer_to(vm, obj, node->stored) == 0) {
                    node->steer_substate = 0;
                    node->steer_counter = 0;
                }
                roll_level(obj);
            } else {
                if (steer_to(vm, obj, node->stored) == 0)
                    node->steer_substate = 0;
            }
            ground_avoid(vm, obj);
            return;
        }
        /* Engage: approach from above a low target. */
        if (aim[1] > -2000 && hd > range * 0.5) {
            aim[1] -= alt_off;
            if (d && aim[1] < -d->max_altitude)
                aim[1] = -d->max_altitude;
        }
        if (vm->terrain.loaded &&
            aim[1] > vm_ground_height(vm, aim[0], aim[2]) - 500) {
            node->stored[0] = aim[0];
            node->stored[1] = aim[1];
            node->stored[2] = aim[2];
            node->has_stored = 1;
            node->steer_substate = 2;
            if (alien)
                node->steer_counter = 0;
        }
        {
            double arrived = steer_to(vm, obj, aim);
            if (hd < break_dist || (alien && arrived == 0)) {
                /* Break off sideways. */
                double right[3], side = alien ? range : 2000;
                vcross(obj->forward, obj->up, right);
                vnorm(right);
                node->stored[0] = obj->pos[0] +
                    right[0] * (dot < 0 ? -side : side);
                node->stored[1] = obj->pos[1];
                node->stored[2] = obj->pos[2] +
                    right[2] * (dot < 0 ? -side : side);
                node->has_stored = 1;
                node->steer_substate = 1;
            } else if (hd < range * 0.4) {
                /* Throttle matching with the target. */
                double tspeed = vm_object_speed(target);
                if (!alien || (tspeed > 10 &&
                    !(target->type && target->type->has_dynamics &&
                      target->type->dyn.kind == DYN_GUN))) {
                    if (d && d->linear_acc > 0)
                        obj->throttle = clampd(
                            (d->linear_drag + 0.5) * tspeed /
                                d->linear_acc, 0, 1);
                    if (alien && obj->throttle == 0)
                        node->steer_substate = 0;
                }
                /* Roll evasion/jink. */
                if (d && fabs(aim[1] - obj->pos[1]) < 600 &&
                    dot > 0.9 && d->roll_acc >= roll_thresh &&
                    (alien ? obj->throttle != 0
                           : obj->throttle >= 0.75)) {
                    obj->roll_in =
                        ((vm->framecount & 0x1ff) < 0x100)
                            ? 2.0 : -2.0;
                    ground_avoid(vm, obj);
                    return;
                }
            }
        }
        ground_avoid(vm, obj);
    }
}

/* Turret aim, retail 0x00432890 (batch 13): pitch/yaw inputs
 * from aim error toward the led target point; fire main
 * when alignment > 0.9 and dist < speed*lifetime; in-range
 * flag when dist < 12000.  The friendly-obstruction grid is
 * not implemented (polarity ambiguous in evidence). */
static void turret_aim(Vm *vm, VmObject *obj, VmObject *target)
{
    double aim[3], range, dot, dist, delta[3], dir[3], right[3];
    int i;
    aim_decision(vm, obj, target, aim, &range, &dot);
    for (i = 0; i < 3; i++)
        delta[i] = aim[i] - obj->pos[i];
    dist = vlen(delta);
    obj->in_range = dist < 12000;
    obj->throttle = 0;
    if (dist < 1)
        return;
    for (i = 0; i < 3; i++)
        dir[i] = delta[i] / dist;
    dir[1] = -dir[1]; /* orientation space */
    vcross(obj->forward, obj->up, right);
    vnorm(right);
    obj->yaw_in = clampd((dir[0] * right[0] + dir[1] * right[1] +
                          dir[2] * right[2]) * 2, -1, 1);
    obj->pitch_in = clampd((dir[1] - obj->forward[1] * dot) * 2,
                           -1, 1);
    if (dot > 0.9 && dist < range)
        fire_at(vm, obj, target, aim, 0);
}

/* ------------------------------------------------------------------ */
/* Task movement/combat handlers.  Return: -1 not handled here,
 * 0 still blocking, 1 done (chain next node this frame). */

static const char *cmd_string(const AscCommand *cmd, int i)
{
    if (i < cmd->nargs && cmd->args[i].kind == ASC_ARG_STRING)
        return cmd->args[i].text;
    return NULL;
}

static int resolve_cmd_target(Vm *vm, VmObject *obj,
                              const AscCommand *cmd,
                              double out[3])
{
    VmWorld world = vm_default_world(vm);
    const char *label = cmd_string(cmd, 0);
    vm->current = obj;
    if (label) {
        VmObject *o = vm_find_label(vm, label);
        if (!o)
            o = first_group_member(vm, label, obj);
        if (o) {
            out[0] = o->pos[0]; out[1] = o->pos[1];
            out[2] = o->pos[2];
            return 1;
        }
        return 0;
    }
    {
        int idx = 0;
        VecPhrase v;
        if (vec_parse_args(cmd->args, cmd->nargs, &idx, &v)) {
            vm_vec_resolve(&v, &world, out);
            vec_phrase_clear(&v);
            return 1;
        }
    }
    return 0;
}

int vm_steer_to(Vm *vm, VmObject *obj, const double target[3])
{
    double t[3] = { target[0], target[1], target[2] };
    return steer_to(vm, obj, t);
}

int vm_task_move_handler(Vm *vm, VmObject *obj, VmTaskNode *node)
{
    const AscCommand *cmd = node->cmd;
    const char *kw = cmd->keyword;
    double target[3];

    if (strcmp(kw, "goto") == 0 || strcmp(kw, "take_to") == 0) {
        if (!resolve_cmd_target(vm, obj, cmd, target))
            return 1; /* target gone: retail errors at compile */
        return steer_to(vm, obj, target) == 0 ? 1 : 0;
    }
    if (strcmp(kw, "move_towards") == 0) {
        /* Retail: one steering step, then done regardless;
         * on arrival controls zero. */
        if (resolve_cmd_target(vm, obj, cmd, target)) {
            if (steer_to(vm, obj, target) == 0) {
                obj->throttle = 0;
                obj->pitch_in = obj->yaw_in = obj->roll_in = 0;
                obj->ang_rate[0] = obj->ang_rate[1] =
                    obj->ang_rate[2] = 0;
            }
        }
        return 1;
    }
    if (strcmp(kw, "patrol") == 0 ||
        strcmp(kw, "patrol_towards") == 0) {
        /* Retail patrol loops its points forever (state 2,
         * point index in object+0x51); patrol_towards steps
         * one frame toward the current point and completes,
         * keeping the index for the next call. */
        VmWorld world = vm_default_world(vm);
        if (node->npoints == 0)
            return 1;
        vm->current = obj;
        vm_vec_resolve(&node->points[node->point_index], &world,
                       target);
        if (steer_to(vm, obj, target) == 0) {
            node->point_index =
                (node->point_index + 1) % node->npoints;
        }
        return strcmp(kw, "patrol_towards") == 0 ? 1 : 0;
    }
    if (strcmp(kw, "point") == 0)
        return 1; /* consumed into patrol at compile; stray */
    if (strcmp(kw, "stop") == 0) {
        obj->vel[0] = obj->vel[1] = obj->vel[2] = 0;
        obj->throttle = 0;
        obj->pitch_in = obj->yaw_in = obj->roll_in = 0;
        if (!obj->type || !obj->type->has_dynamics ||
            obj->type->dyn.kind != DYN_HELICOPTER)
            obj->ang_rate[0] = obj->ang_rate[1] =
                obj->ang_rate[2] = 0;
        return 1;
    }
    if (strcmp(kw, "set_vel") == 0) {
        double v = cmd->nargs > 0 && cmd->args[0].has_num
                       ? cmd->args[0].num : 0;
        obj->vel[0] = obj->forward[0] * v;
        obj->vel[1] = -obj->forward[1] * v;
        obj->vel[2] = obj->forward[2] * v;
        return 1;
    }
    if (strcmp(kw, "land") == 0) {
        /* Retail 0x0048d0e0: steer to the point, descend to
         * ground (0x0042fba0), done when settled.  Simplified:
         * steer horizontally, then sink to ground height. */
        double ground;
        if (!resolve_cmd_target(vm, obj, cmd, target))
            return 1;
        ground = vm_ground_height(vm, target[0], target[2]);
        target[1] = ground;
        if (steer_to(vm, obj, target) != 0)
            return 0;
        obj->throttle = 0;
        obj->pitch_in = obj->yaw_in = obj->roll_in = 0;
        if (obj->pos[1] < ground - 5) {
            obj->vel[1] = 5; /* descend (y negative-up) */
            return 0;
        }
        obj->pos[1] = ground;
        obj->vel[0] = obj->vel[1] = obj->vel[2] = 0;
        return 1;
    }
    if (strcmp(kw, "attack") == 0) {
        int is_gun = obj->type && obj->type->has_dynamics &&
                     obj->type->dyn.kind == DYN_GUN;
        if (node->move_state == 0) {
            obj->target = acquire_target(vm, obj, cmd);
            if (!obj->target) {
                /* Retail 0x0048db50 state 1: retry acquisition
                 * 10 frames then done — except gun kind, which
                 * retries forever. */
                if (++node->retry > 10) {
                    node->retry = 0;
                    if (!is_gun)
                        return 1;
                }
                return 0;
            }
            node->retry = 0;
            node->move_state = 2;
            node->steer_substate = 0;
            node->steer_counter = 0;
        }
        if (!obj->target || obj->target->destroyed) {
            obj->target = NULL;
            obj->in_range = 0;
            node->move_state = 0;
            return has_group_or_no_arg(cmd) ? 0 : 1;
        }
        /* Engage (batch 13): per-kind attack steering
         * dispatch 0x00433070, turret 0x00432890 for guns.
         * A gun with no label re-acquires closest enemy
         * every frame in retail. */
        if (is_gun) {
            if (has_group_or_no_arg(cmd)) {
                VmObject *t = closest_enemy(vm, obj);
                if (t)
                    obj->target = t;
            }
            turret_aim(vm, obj, obj->target);
        } else {
            attack_steer(vm, obj, node, obj->target);
        }
        return 0;
    }
    if (strcmp(kw, "shoot") == 0) {
        VmObject *t = acquire_target(vm, obj, cmd);
        if (!t)
            return 1;
        obj->target = t;
        face_to(obj, t->pos, 1.0);
        try_fire(vm, obj, t, 0);
        return 1;
    }
    if (strcmp(kw, "fire_main") == 0) {
        if (obj->target)
            try_fire(vm, obj, obj->target, 0);
        return 1;
    }
    if (strcmp(kw, "fire_secondary") == 0) {
        VmObject *t = obj->target;
        const char *label = cmd_string(cmd, 0);
        if (!label && cmd->nargs > 1)
            label = cmd_string(cmd, 1);
        if (label) {
            VmObject *o = vm_find_label(vm, label);
            if (o)
                t = o;
        }
        if (t)
            try_fire(vm, obj, t, 1);
        return 1;
    }
    if (strcmp(kw, "defend") == 0) {
        /* Retail 0x00492c70 + defend steering 0x00433190
         * (batch 13): every frame rescan for the enemy
         * nearest the defended body; engage it with the
         * per-kind attack steering when within effective
         * range (max of main/secondary speed*lifetime);
         * otherwise hold at max(3*defended radius, 5000)
         * from it.  Completes when the defended object is
         * destroyed. */
        VmObject *defended, *enemy = NULL, *o;
        double range, best_d = 88000.0 * 88000.0;
        int is_gun;
        if (node->move_state == 0) {
            const char *label = cmd_string(cmd, 0);
            node->node_target = label
                ? vm_find_label(vm, label) : NULL;
            node->home[0] = obj->pos[0];
            node->home[1] = obj->pos[1];
            node->home[2] = obj->pos[2];
            node->has_home = 1;
            node->move_state = 2;
            node->steer_substate = 0;
            node->steer_counter = 0;
        }
        defended = node->node_target;
        if (defended && defended->destroyed)
            return 1;
        if (!defended)
            defended = obj;
        range = weapon_range(vm, obj, 0);
        if (obj->secondary_rounds > 0) {
            double sr = weapon_range(vm, obj, 1);
            if (sr > range)
                range = sr;
        }
        for (o = vm->objects; o; o = o->next) {
            double dx, dy, dz, d2;
            if (o == obj || o == defended || o->destroyed ||
                o->inert || o->no_collision)
                continue;
            if (vm_object_side(obj) &&
                vm_object_side(o) == vm_object_side(obj))
                continue;
            if (o->type && o->type->group &&
                strcmp(o->type->group, "weapon") == 0)
                continue;
            dx = o->pos[0] - defended->pos[0];
            dy = o->pos[1] - defended->pos[1];
            dz = o->pos[2] - defended->pos[2];
            d2 = dx * dx + dy * dy + dz * dz;
            if (d2 < best_d) {
                best_d = d2;
                enemy = o;
            }
        }
        is_gun = obj->type && obj->type->has_dynamics &&
                 obj->type->dyn.kind == DYN_GUN;
        if (enemy && sqrt(best_d) < range) {
            obj->target = enemy;
            if (is_gun)
                turret_aim(vm, obj, enemy);
            else
                attack_steer(vm, obj, node, enemy);
            return 0;
        }
        /* Hold position. */
        {
            double dradius = defended->type &&
                             defended->type->radius > 0
                                 ? defended->type->radius : 200;
            double desired = 3 * dradius > 5000
                                 ? 3 * dradius : 5000;
            double hd = horiz_dist(obj, defended->pos);
            if (is_gun) {
                /* Aim at the defended body, never fire. */
                double delta[3], dir[3], right[3], dist, dot;
                int i;
                for (i = 0; i < 3; i++)
                    delta[i] = defended->pos[i] - obj->pos[i];
                dist = vlen(delta);
                if (dist > 1) {
                    for (i = 0; i < 3; i++)
                        dir[i] = delta[i] / dist;
                    dir[1] = -dir[1];
                    dot = dir[0] * obj->forward[0] +
                          dir[1] * obj->forward[1] +
                          dir[2] * obj->forward[2];
                    vcross(obj->forward, obj->up, right);
                    vnorm(right);
                    obj->yaw_in = clampd(
                        (dir[0] * right[0] + dir[1] * right[1] +
                         dir[2] * right[2]) * 2, -1, 1);
                    obj->pitch_in = clampd(
                        (dir[1] - obj->forward[1] * dot) * 2,
                        -1, 1);
                    if (fabs(obj->yaw_in) < 0.01 &&
                        fabs(obj->pitch_in) < 0.01)
                        obj->pitch_in = obj->yaw_in =
                            obj->roll_in = obj->throttle = 0;
                }
            } else if (obj->type && obj->type->has_dynamics &&
                       (obj->type->dyn.kind == DYN_BIGSHIP ||
                        obj->type->dyn.kind == DYN_TANK ||
                        obj->type->dyn.kind == DYN_HOVERCRAFT)) {
                if (hd <= desired) {
                    obj->throttle = 0;
                    obj->pitch_in = obj->yaw_in =
                        obj->roll_in = 0;
                } else {
                    steer_to(vm, obj, defended->pos);
                    roll_level(obj);
                }
            } else {
                /* Flying: loose orbit — stored point refreshed
                 * to defended XZ + right*desired on arrival. */
                if (!node->has_stored ||
                    steer_to(vm, obj, node->stored) == 0) {
                    double right[3];
                    vcross(obj->forward, obj->up, right);
                    vnorm(right);
                    node->stored[0] = defended->pos[0] +
                        right[0] * desired;
                    node->stored[1] = obj->pos[1];
                    node->stored[2] = defended->pos[2] +
                        right[2] * desired;
                    node->has_stored = 1;
                }
                altitude_hold(obj, 2500);
                roll_level(obj);
                ground_avoid(vm, obj);
            }
            return 0;
        }
    }
    if (strcmp(kw, "hurt") == 0) {
        const char *label = cmd_string(cmd, 0);
        double amount = cmd->nargs > 1 && cmd->args[1].has_num
                            ? cmd->args[1].num : 0;
        VmObject *o = label ? vm_find_label(vm, label) : NULL;
        if (o)
            vm_damage_object(vm, o, amount);
        return 1;
    }
    if (strcmp(kw, "pitch") == 0 || strcmp(kw, "yaw") == 0 ||
        strcmp(kw, "roll") == 0 || strcmp(kw, "throttle") == 0) {
        /* Task input setters 0x00493f50/0x00493eb0/0x00493e10/
         * 0x00493ff0 (batch 13): argument is a percent in
         * shipped data (pitch -35%, throttle 100%); set the
         * control input and complete.  The next steering/
         * player node overwrites it, as in retail.  roll
         * 0x00493e10 takes no argument: roll input = 1.0. */
        double v = strcmp(kw, "roll") == 0 && cmd->nargs == 0
                       ? 1.0
                       : cmd->nargs > 0 && cmd->args[0].has_num
                             ? cmd->args[0].num : 0;
        if (cmd->nargs > 0 && cmd->args[0].percent)
            v /= 100.0;
        v = clampd(v, -1, 1);
        if (strcmp(kw, "pitch") == 0) obj->pitch_in = v;
        else if (strcmp(kw, "yaw") == 0) obj->yaw_in = v;
        else if (strcmp(kw, "roll") == 0) obj->roll_in = v;
        else obj->throttle = v;
        return 1;
    }
    if (strcmp(kw, "rotate_gun") == 0) {
        /* rotate_gun towards "label" 0x0048da70: aim the gun
         * at the labelled object (turret aim without fire);
         * completes when aligned. */
        const char *label = cmd_string(cmd, 1);
        VmObject *t = label ? vm_find_label(vm, label) : NULL;
        double delta[3], dir[3], dot;
        int i;
        if (!t || t->destroyed)
            return 1;
        for (i = 0; i < 3; i++)
            delta[i] = t->pos[i] - obj->pos[i];
        if (vlen(delta) < 1)
            return 1;
        for (i = 0; i < 3; i++)
            dir[i] = delta[i] / vlen(delta);
        dot = dir[0] * obj->forward[0] -
              dir[1] * obj->forward[1] +
              dir[2] * obj->forward[2];
        {
            double right[3];
            double odir[3] = { dir[0], -dir[1], dir[2] };
            vcross(obj->forward, obj->up, right);
            vnorm(right);
            obj->yaw_in = clampd((odir[0] * right[0] +
                                  odir[1] * right[1] +
                                  odir[2] * right[2]) * 2,
                                 -1, 1);
            obj->pitch_in = clampd(
                (odir[1] - obj->forward[1] * dot) * 2, -1, 1);
        }
        return dot > 0.999 ? 1 : 0;
    }
    if (strcmp(kw, "animate") == 0) {
        /* animate ["label"] forward|backwards 0x004934b0:
         * blocks until the target's anim direction (+0x84)
         * is 0, then sets it (1 forward / 2 backwards in
         * retail) and completes.  The controller/steppers
         * (vm_anim_step, batch 21) clear the direction when
         * the clip finishes. */
        const char *label = cmd_string(cmd, 0);
        VmObject *t = label ? vm_find_label(vm, label) : obj;
        int i, dir = 0;
        if (!t)
            t = obj;
        for (i = 0; i < cmd->nargs; i++) {
            const char *w = cmd->args[i].kind == ASC_ARG_WORD
                                ? cmd->args[i].text : NULL;
            if (w && strcmp(w, "forward") == 0)
                dir = 1;
            else if (w && strcmp(w, "backwards") == 0)
                dir = -1;
        }
        if (t->anim_dir != 0)
            return 0;
        t->anim_dir = dir;
        return 1;
    }
    if (strcmp(kw, "explode") == 0) {
        /* Task explode 0x0048f440: 100000 damage to self. */
        vm_damage_object(vm, obj, 100000);
        return 1;
    }
    if (strcmp(kw, "kill") == 0) {
        /* Task kill 0x0048e800: silent self removal. */
        vm_destroy_object(vm, obj);
        return 1;
    }
    if (strcmp(kw, "bepod") == 0) {
        /* bepod 0x00491260 / 0x00444630: blocks until the
         * hero is within 100 of the pod point, then sets
         * rope state 2 (pod-ready) so the rope phase
         * machine can advance.  Compile sets state 0;
         * the rope handler sets 1 on init. */
        if (vm->rope_state == 0)
            return 0;
        if (vm->hero && !vm->hero->destroyed &&
            dist3(vm->hero->pos, obj->pos) < 100) {
            vm->rope_state = 2;
            if (!vm->hero->docked_to &&
                vm->hero->dock_cooldown == 0) {
                int j;
                vm->hero->docked_to = obj;
                for (j = 0; j < 3; j++)
                    vm->hero->dock_offset[j] =
                        vm->hero->pos[j] - obj->pos[j];
            }
            return 1;
        }
        return 0;
    }
    if (strcmp(kw, "power_up") == 0) {
        /* power_up [kind] 0x004954b0 (batch 13): blocks
         * until a player-controlled object is within 600,
         * then applies the kind and removes itself.
         * Kinds: PRIMARY SECONDARY x5 RATE 100%SHIELD
         * 20%SHIELD INVUN MIRROR SMART EXTRA AUTO; bare
         * is kind 10 (primary advance, inference).
         * Uncollected it decays: hp-- every 50 frames,
         * despawn below 2. */
        const char *kind = cmd->nargs > 0 &&
                           cmd->args[0].kind == ASC_ARG_WORD
                               ? cmd->args[0].text : NULL;
        VmObject *o, *player = NULL;
        double best = 600;
        for (o = vm->objects; o; o = o->next) {
            double d;
            if (o == obj || o->destroyed || o->player_index < 0)
                continue;
            d = dist3(obj->pos, o->pos);
            if (d < best) {
                best = d;
                player = o;
            }
        }
        if (!player) {
            if (++node->state_counter % 50 == 0)
                obj->hitpoints -= 1;
            if (obj->hitpoints < 2) {
                vm_destroy_object(vm, obj);
                return 1;
            }
            return 0;
        }
        if (!kind || strcmp(kind, "PRIMARY") == 0) {
            static const char *table[] = {
                "PLASMA BOLT 3", "PLASMA BOLT 2",
                "PLASMA BOLT 1", "PURPLE LASER",
                "BLUE LASER", "RED LASER", "GREEN LASER",
                "GREEN ENERGY"
            };
            int i, next = 0;
            for (i = 0; i < 8; i++)
                if (player->armed_with &&
                    strcmp(player->armed_with, table[i]) == 0)
                    next = (i + 1) % 8;
            free(player->armed_with);
            player->armed_with = xstrdup(table[next]);
        } else if (strcmp(kind, "SECONDARY") == 0) {
            static const char *table[] = {
                "ROCKET 1", "TRACER 1", "GUIDED MISSILE",
                "ENERGY 2", "ENERGY 1"
            };
            int i, next = 0;
            for (i = 0; i < 5; i++)
                if (player->secondary_armed_with &&
                    strcmp(player->secondary_armed_with,
                           table[i]) == 0)
                    next = (i + 1) % 5;
            free(player->secondary_armed_with);
            player->secondary_armed_with = xstrdup(table[next]);
            if (player->secondary_rounds < 64)
                player->secondary_rounds = 64;
        } else if (strcmp(kind, "x5") == 0) {
            if (player->secondary_armed_with)
                player->secondary_rounds += 5;
        } else if (strcmp(kind, "RATE") == 0) {
            if (player->armed_rate > 2)
                player->armed_rate -= 2;
            if (player->secondary_rate > 16)
                player->secondary_rate -= 4;
        } else if (strcmp(kind, "100%SHIELD") == 0) {
            player->hitpoints = player->type
                                    ? player->type->hitpoints
                                    : player->hitpoints;
        } else if (strcmp(kind, "20%SHIELD") == 0) {
            double maxhp = player->type
                               ? player->type->hitpoints : 100;
            player->hitpoints += maxhp * 0.2;
            if (player->hitpoints > maxhp)
                player->hitpoints = maxhp;
        } else if (strcmp(kind, "INVUN") == 0) {
            player->invulnerable = 1;
            player->invuln_timer = 450;
        } else if (strcmp(kind, "MIRROR") == 0) {
            player->mirror = 1;
            player->mirror_timer = 1350;
        } else if (strcmp(kind, "SMART") == 0) {
            VmObject *o2;
            for (o2 = vm->objects; o2; o2 = o2->next) {
                if (o2 == obj || o2 == player || o2->destroyed ||
                    !o2->task)
                    continue;
                if (obj->type && o2->type &&
                    obj->type->subgroup && o2->type->subgroup &&
                    strcmp(obj->type->subgroup,
                           o2->type->subgroup) == 0)
                    continue;
                vm_damage_object(vm, o2, 100000);
            }
        } else if (strcmp(kind, "EXTRA") == 0) {
            vm->lives++;
        } else if (strcmp(kind, "AUTO") == 0) {
            player->auto_aim = 1;
        }
        vm->stats.powerups_collected++;
        vm_present_event(vm, PRES_MESSAGE, 0, 0,
                         kind ? kind : "power_up", NULL,
                         obj->pos);
        vm_destroy_object(vm, obj);
        return 1;
    }
    if (strcmp(kw, "dock") == 0) {
        /* dock to "label" at V forward V up V
         * [dollyspeed f] 0x00495f00: fade 1.0 -> 0 at
         * dollyspeed per frame (shipped 0.0004, ~2500
         * frames), interpolating position toward the
         * dock transform, then rigidly attached
         * (fixed_to).  Basis detail is inference. */
        const char *label = cmd_string(cmd, 1);
        VmObject *master = label ? vm_find_label(vm, label)
                                 : NULL;
        double off[3] = { 0, 0, 0 }, dolly = 0.001;
        int i;
        if (!master || master->destroyed)
            return 1;
        for (i = 0; i < cmd->nargs; i++) {
            if (i + 3 < cmd->nargs &&
                cmd->args[i].kind == ASC_ARG_WORD &&
                cmd->args[i].text &&
                strcmp(cmd->args[i].text, "at") == 0 &&
                cmd->args[i + 1].has_num) {
                off[0] = cmd->args[i + 1].num;
                off[1] = cmd->args[i + 2].num;
                off[2] = cmd->args[i + 3].num;
            }
            if (i + 1 < cmd->nargs &&
                cmd->args[i].kind == ASC_ARG_WORD &&
                cmd->args[i].text &&
                strcmp(cmd->args[i].text, "dollyspeed") == 0 &&
                cmd->args[i + 1].has_num)
                dolly = cmd->args[i + 1].num;
        }
        if (!node->state_armed) {
            node->state_armed = 1;
            node->state_counter = 0;
            node->home[0] = obj->pos[0];
            node->home[1] = obj->pos[1];
            node->home[2] = obj->pos[2];
            node->has_home = 1;
        }
        node->state_counter++;
        {
            double fade = 1.0 - node->state_counter * dolly;
            double target[3];
            int j;
            if (fade < 0)
                fade = 0;
            for (j = 0; j < 3; j++)
                target[j] = master->pos[j] + off[j];
            for (j = 0; j < 3; j++)
                obj->pos[j] = node->home[j] * fade +
                              target[j] * (1 - fade);
            if (fade <= 0) {
                free(obj->fixed_to);
                obj->fixed_to = xstrdup(label);
                obj->fixed_offset[0] = off[0];
                obj->fixed_offset[1] = off[1];
                obj->fixed_offset[2] = off[2];
                return 1;
            }
        }
        return 0;
    }
    if (strcmp(kw, "setfuel") == 0) {
        /* setfuel N (0x0048ec70, not in shipped data): fuel
         * fixed-point 0x7000000, burn rate fuel/N per frame;
         * a non-numeric argument means unlimited (-1). */
        if (cmd->nargs > 0 && cmd->args[0].has_num &&
            cmd->args[0].num > 0) {
            obj->fuel = 0x7000000;
            obj->fuel_rate = obj->fuel / cmd->args[0].num;
        } else {
            obj->fuel = -1;
            obj->fuel_rate = 0;
        }
        return 1;
    }
    if (strcmp(kw, "cam_patrol") == 0) {
        /* cam_patrol V [point V ...] (0x004903e0, not in
         * shipped data): cycle cam_goto through the points
         * forever (retail state 2, point index object+0x51;
         * arrival via 0x0048ffc0 < 50 units).  First point
         * is the command vector, the rest are point lines
         * compiled into the node like patrol. */
        VmCamera *cam = &vm->camera;
        double *cur = (cam->attached && cam->has_offset)
                          ? cam->offset
                          : cam->pos;
        double delta[3], dist, step;
        int total = 1 + node->npoints, i;
        if (node->point_index == 0) {
            target[0] = cmd->nargs > 0 && cmd->args[0].has_num
                            ? cmd->args[0].num : 0;
            target[1] = cmd->nargs > 1 && cmd->args[1].has_num
                            ? cmd->args[1].num : 0;
            target[2] = cmd->nargs > 2 && cmd->args[2].has_num
                            ? cmd->args[2].num : 0;
        } else {
            VmWorld world = vm_default_world(vm);
            vm->current = obj;
            vm_vec_resolve(
                &node->points[node->point_index - 1], &world,
                target);
        }
        for (i = 0; i < 3; i++)
            delta[i] = target[i] - cur[i];
        dist = sqrt(delta[0] * delta[0] + delta[1] * delta[1] +
                    delta[2] * delta[2]);
        if (dist < 50) {
            for (i = 0; i < 3; i++)
                cur[i] = target[i];
            node->point_index =
                (node->point_index + 1) % total;
            return 0;
        }
        step = cam->dolly_speed > 0.025 ? cam->dolly_speed
                                        : 0.025;
        for (i = 0; i < 3; i++)
            cur[i] += delta[i] * step;
        return 0;
    }
    if (strcmp(kw, "move_to") == 0) {
        /* move_to V (0x00493630, not in shipped data):
         * attack-move.  Steer to the point; an enemy within
         * 6x type radius (0x00494490 scan) that lies toward
         * the destination is engaged with the per-kind
         * attack steering until dead, then movement
         * resumes.  Gun kind acquires within 4000 and
         * turret-aims.  Simplified from the evidence;
         * ground-avoidance substates not modelled. */
        int is_gun = obj->type && obj->type->has_dynamics &&
                     obj->type->dyn.kind == DYN_GUN;
        if (!resolve_cmd_target(vm, obj, cmd, target))
            return 1;
        if (obj->target && obj->target->destroyed)
            obj->target = NULL;
        if (!obj->target) {
            VmObject *e = closest_enemy(vm, obj);
            double scan = is_gun ? 4000
                                 : (obj->type
                                        ? obj->type->radius * 6
                                        : 1200);
            if (e && dist3(obj->pos, e->pos) < scan)
                obj->target = e;
        }
        if (obj->target) {
            if (is_gun)
                turret_aim(vm, obj, obj->target);
            else
                attack_steer(vm, obj, node, obj->target);
            return 0;
        }
        return steer_to(vm, obj, target) == 0 ? 1 : 0;
    }
    if (strcmp(kw, "stationary_attack") == 0) {
        /* stationary_attack (0x004941d0, not in shipped
         * data): acquire an airborne enemy within 4x type
         * radius, engage without moving (gun: turret aim;
         * else attack steering with throttle zeroed) while
         * it stays alive within 3x radius, then re-acquire.
         * Never completes. */
        int is_gun = obj->type && obj->type->has_dynamics &&
                     obj->type->dyn.kind == DYN_GUN;
        double radius = obj->type ? obj->type->radius : 200;
        if (node->move_state == 0) {
            VmObject *e = closest_enemy(vm, obj);
            obj->target = NULL;
            if (e && dist3(obj->pos, e->pos) < radius * 4 &&
                e->pos[1] <
                    vm_ground_height(vm, e->pos[0],
                                     e->pos[2]) - 400) {
                obj->target = e;
                node->move_state = 2;
            }
            return 0;
        }
        if (!obj->target || obj->target->destroyed ||
            dist3(obj->pos, obj->target->pos) > radius * 3) {
            obj->target = NULL;
            node->move_state = 0;
            obj->pitch_in = obj->yaw_in = obj->roll_in = 0;
            obj->throttle = 0;
            return 0;
        }
        if (is_gun)
            turret_aim(vm, obj, obj->target);
        else {
            attack_steer(vm, obj, node, obj->target);
            obj->throttle = 0;
        }
        return 0;
    }
    if (strcmp(kw, "wingman") == 0) {
        /* wingman to "label" at V: hold formation offset.
         * Retail handler 0x00492e80 not yet read; behaviour
         * here is inference from the argument shape. */
        const char *label = cmd_string(cmd, 0);
        VmObject *leader = label ? vm_find_label(vm, label)
                                 : NULL;
        int idx = 0;
        VecPhrase v;
        if (!leader)
            return 1;
        /* args: to "label" at V — vector starts after "at" */
        while (idx < cmd->nargs &&
               !(cmd->args[idx].kind == ASC_ARG_WORD &&
                 cmd->args[idx].text &&
                 strcmp(cmd->args[idx].text, "at") == 0))
            idx++;
        idx++;
        if (vec_parse_args(cmd->args, cmd->nargs, &idx, &v)) {
            double off[3];
            VmWorld world = vm_default_world(vm);
            vm->current = obj;
            vm_vec_resolve(&v, &world, off);
            vec_phrase_clear(&v);
            target[0] = leader->pos[0] + off[0];
            target[1] = leader->pos[1] + off[1];
            target[2] = leader->pos[2] + off[2];
            steer_to(vm, obj, target);
        }
        return 0;
    }
    return -1;
}
