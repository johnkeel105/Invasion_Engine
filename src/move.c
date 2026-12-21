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

static double horiz_dist(const VmObject *a, const double p[3]);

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
/* Death install 0x00491850 (batch 34): a type with
 * flameout/sinkout1 (type+0x66) does not explode at once;
 * the unit update replaces its task with the sink handler
 * 0x00491410 (counter = flameout frames) or, for the
 * 0x4000/0x8000 mode bits, the fall handler 0x00491510
 * (counter 420, fall velocity 0.09, random spin rates
 * (rand-16384)*5e-7 clamped to +-0.004 and
 * (rand-16384)*1e-7; smoke trail unless mode 0x8000).
 * Already-dying is a no-op (retail sentinel name check).
 * Returns 1 when the death state was installed. */
static int start_dying(Vm *vm, VmObject *obj)
{
    int i;
    if (obj->dying || !obj->type ||
        (!obj->type->death_mode && obj->type->death_frames <= 0))
        return 0;
    obj->dying = obj->type->death_mode ? 2 : 1;
    obj->dying_counter = obj->type->death_mode
                             ? 420 : obj->type->death_frames;
    obj->dying_fall_vel = 0.09;
    obj->dying_smoke = obj->type->death_mode == 1;
    for (i = 0; i < 2; i++) {
        double r;
        vm->rand_state = (long)((unsigned)vm->rand_state *
                                1103515245u + 12345u);
        r = (double)((vm->rand_state >> 16) & 0x7fff);
        obj->dying_spin[i] = (r - 16384.0) *
                             (i == 0 ? 5e-7 : 1e-7);
    }
    if (obj->dying_spin[0] < -0.004)
        obj->dying_spin[0] = -0.004;
    if (obj->dying_spin[0] > 0.004)
        obj->dying_spin[0] = 0.004;
    obj->task = NULL;
    obj->task_state = 3;
    return 1;
}

/* Sink 0x00491410 / fall 0x00491510 step.  Sink: grey
 * smoke sprite (0x00444930, size type radius*0.3*1.2)
 * each frame, velocity damped 0.9, cleanup when the
 * counter expires or the wide ground height is within
 * 300 below.  Fall: smoke sprite (size 90, life 14,
 * colour 0x60606060) while above ground, fall velocity
 * +0.025/frame capped at 20, basis spin; cleanup on
 * counter expiry only.  Cleanup is the retail
 * hp = -999999 path: death explosion + destroy (group
 * counts decrement only then, so a dying object still
 * counts for number_of). */
void vm_dying_step(Vm *vm)
{
    VmObject *o;
    for (o = vm->objects; o; o = o->next) {
        if (!o->dying || o->destroyed)
            continue;
        if (o->dying == 1) {
            double ground = vm->terrain.loaded
                                ? vm_ground_height_wide(
                                      vm, o->pos[0], o->pos[2])
                                : 0;
            o->dying_counter--;
            if (o->dying_counter < 0 ||
                (vm->terrain.loaded &&
                 ground - 300.0 < o->pos[1])) {
                o->dying = 0;
                vm_explode_object(vm, o);
                vm_destroy_object(vm, o);
                continue;
            }
            /* Death smoke 0x00444930: size type radius
             * *0.3*1.2; every fourth frame a sized grey
             * sprite (life 14, 0x80787878), other frames
             * the default sprite spawn (type-table size
             * inference: same size, generic kind). */
            vm_spawn_sprite(
                vm,
                (vm->framecount & 3) == 0 ? VM_SPRITE_SMOKE
                                          : VM_SPRITE_GENERIC,
                14, o->pos,
                (o->type && o->type->radius > 0
                     ? o->type->radius : 200) * 0.36,
                0x80787878u);
            o->vel[0] *= 0.9;
            o->vel[1] *= 0.9;
            o->vel[2] *= 0.9;
            o->pos[0] += o->vel[0];
            o->pos[1] += o->vel[1];
            o->pos[2] += o->vel[2];
        } else {
            double ground = vm->terrain.loaded
                                ? vm_ground_height(
                                      vm, o->pos[0], o->pos[2])
                                : 0;
            double right[3];
            if (o->dying_smoke && vm->terrain.loaded &&
                ground < o->pos[1])
                vm_spawn_sprite(vm, VM_SPRITE_SMOKE, 14,
                                o->pos, 90.0, 0x60606060u);
            o->dying_counter--;
            if (o->dying_counter < 0) {
                o->dying = 0;
                vm_explode_object(vm, o);
                vm_destroy_object(vm, o);
                continue;
            }
            o->pos[1] += o->dying_fall_vel;
            if (o->dying_fall_vel < 20.0)
                o->dying_fall_vel += 0.025;
            /* Basis spin 0x00446770/0x00446870 by the two
             * random rates; axis assignment inference. */
            vcross(o->forward, o->up, right);
            vnorm(right);
            vrotate(o->forward, right, o->dying_spin[0]);
            vrotate(o->up, right, o->dying_spin[0]);
            vrotate(o->up, o->forward, o->dying_spin[1]);
            vnorm(o->forward);
            vnorm(o->up);
        }
    }
}

int vm_damage_object(Vm *vm, VmObject *obj, double amount)
{
    if (!obj || obj->destroyed || obj->dying ||
        obj->invulnerable)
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
        else if (!obj->hero && start_dying(vm, obj)) {
            /* flameout/sinkout1 death state (batch 34);
             * explosion + group cleanup at expiry. */
        } else {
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
/* Batch 35 steering helpers.  Retail writes control inputs
 * throttle +0x3c, pitch/yaw/roll +0x68/+0x6c/+0x70 against
 * its basis rows (right +0x18, up +0x24, forward +0x30);
 * our right = forward x up is the negated retail right, so
 * yaw/roll/pitch signs flip on write (basis convention). */

static void horiz_dir(const VmObject *obj,
                      const double target[3], double *dist,
                      double *fwd_dot, double *yaw_dot)
{
    double dx = target[0] - obj->pos[0];
    double dz = target[2] - obj->pos[2];
    double right[3];
    *dist = sqrt(dx * dx + dz * dz);
    if (*dist < 1e-9) {
        *fwd_dot = 0;
        *yaw_dot = 0;
        return;
    }
    dx /= *dist;
    dz /= *dist;
    *fwd_dot = obj->forward[0] * dx + obj->forward[2] * dz;
    vcross(obj->forward, obj->up, right);
    vnorm(right);
    *yaw_dot = -(right[0] * dx + right[2] * dz);
}

static double yaw_input(double fwd_dot, double yaw_dot)
{
    /* Retail: aligned/ahead takes the dot, behind takes a
     * full-rate turn toward the nearer side. */
    if (fwd_dot >= 0)
        return -yaw_dot;
    return yaw_dot <= 0 ? 1.0 : -1.0;
}

/* Horizontal steer 0x0042ff60 (land 0x0048d0e0, refuel
 * 0x004948d0): throttle factor dist/(max_vel*60) capped
 * at 1, per-kind shaping, arrival 50 (helicopter/vtol
 * 100) returning 0 with inputs zeroed and throttle at
 * the min-vel floor (linear_drag+0.5)*min_vel/linear_acc
 * (helicopter arrival leaves throttle alone). */
double vm_steer_horizontal(VmObject *obj,
                           const double target[3])
{
    const VmDynamics *d = obj->type && obj->type->has_dynamics
                              ? &obj->type->dyn : NULL;
    double dist, fwd_dot, yaw_dot, factor, floor_v, speed;
    if (!d)
        return horiz_dist(obj, target);
    horiz_dir(obj, target, &dist, &fwd_dot, &yaw_dot);
    factor = d->max_vel > 0 ? dist / (d->max_vel * 60) : 1;
    if (factor > 1)
        factor = 1;
    floor_v = d->linear_acc > 0
                  ? (d->linear_drag + 0.5) * d->min_vel /
                        d->linear_acc
                  : 0;
    speed = vm_object_speed(obj);
    switch (d->kind) {
    case DYN_BIGSHIP: case DYN_TANK: case DYN_HOVERCRAFT:
        if (dist < 50)
            goto arrived;
        obj->roll_in = 0;
        obj->throttle = factor * fwd_dot;
        obj->yaw_in = yaw_input(fwd_dot, yaw_dot);
        break;
    case DYN_PLANE:
        if (dist < 50)
            goto arrived;
        obj->roll_in = 0;
        if (fwd_dot > 0)
            factor *= fwd_dot;
        obj->throttle = factor;
        obj->yaw_in = fwd_dot < 0 && yaw_dot == 0
                          ? 1.0 : -yaw_dot;
        break;
    case DYN_HELICOPTER:
        if (dist < 100) {
            obj->pitch_in = obj->yaw_in = obj->roll_in = 0;
            return 0;
        }
        if (fwd_dot >= 0)
            obj->pitch_in = speed >= d->max_vel * 0.5 ||
                                    fwd_dot >= 0.9
                                ? -factor * fwd_dot : 0;
        else {
            obj->pitch_in = -factor * fwd_dot;
            if (speed >= d->max_vel * 0.5)
                obj->pitch_in = -obj->pitch_in;
        }
        if (target[0] == obj->pos[0] &&
            target[2] == obj->pos[2])
            obj->pitch_in = 0;
        obj->roll_in = 0;
        obj->yaw_in = yaw_input(fwd_dot, yaw_dot);
        break;
    case DYN_ALIEN:
        if (dist < 50)
            goto arrived;
        obj->roll_in = 0;
        if (speed < d->max_vel * 0.25 && fwd_dot < 0)
            factor = -factor;
        if (fabs(target[0] - obj->pos[0]) >= 0.01 ||
            fabs(target[2] - obj->pos[2]) >= 0.01) {
            if (fwd_dot > 0)
                factor *= fwd_dot;
            obj->throttle = factor;
        } else
            obj->throttle = 0;
        obj->yaw_in = yaw_input(fwd_dot, yaw_dot);
        break;
    case DYN_VTOL:
        if (dist < 100)
            goto arrived;
        obj->roll_in = 0;
        if (speed < d->max_vel * 0.2 && fwd_dot < 0)
            factor *= -0.1;
        if (fabs(target[0] - obj->pos[0]) >= 0.01 ||
            fabs(target[2] - obj->pos[2]) >= 0.01) {
            if (fwd_dot > 0)
                factor *= fwd_dot;
            obj->throttle = factor;
        } else
            obj->throttle = 0;
        obj->yaw_in = yaw_input(fwd_dot, yaw_dot);
        break;
    default:
        break;
    }
    if (obj->throttle > 0 && obj->throttle < floor_v)
        obj->throttle = floor_v;
    return dist;
arrived:
    obj->pitch_in = obj->yaw_in = obj->roll_in = 0;
    obj->throttle = floor_v;
    return 0;
}

/* Break-off steer 0x0042fd30 (attack/defend substate 1):
 * horizontal steer to the stored point, factor
 * dist/(max_vel*50), arrival under 1000; plane/vtol roll
 * from the bank (right.y*0.25), helicopter pitch is the
 * factor, throttle floored at min_vel/max_vel. */
double vm_steer_breakoff(VmObject *obj,
                         const double target[3])
{
    const VmDynamics *d = obj->type && obj->type->has_dynamics
                              ? &obj->type->dyn : NULL;
    double dist, fwd_dot, yaw_dot, factor, floor_v;
    if (!d)
        return horiz_dist(obj, target);
    horiz_dir(obj, target, &dist, &fwd_dot, &yaw_dot);
    floor_v = d->max_vel > 0 ? d->min_vel / d->max_vel : 0;
    if (dist < 1000) {
        obj->pitch_in = obj->yaw_in = obj->roll_in = 0;
        if (d->kind != DYN_HELICOPTER)
            obj->throttle = floor_v;
        return 0;
    }
    factor = d->max_vel > 0 ? dist / (d->max_vel * 50) : 1;
    if (factor > 1)
        factor = 1;
    obj->yaw_in = fwd_dot < 0 && yaw_dot == 0 ? 1.0
                                              : -yaw_dot;
    switch (d->kind) {
    case DYN_BIGSHIP: case DYN_TANK: case DYN_HOVERCRAFT:
    case DYN_ALIEN: case DYN_COW:
        obj->throttle = factor;
        obj->roll_in = 0;
        break;
    case DYN_PLANE: case DYN_VTOL: {
        double right[3];
        vcross(obj->forward, obj->up, right);
        vnorm(right);
        obj->throttle = factor;
        obj->roll_in = -right[1] * 0.25;
        break;
    }
    case DYN_HELICOPTER:
        obj->pitch_in = -factor;
        obj->roll_in = 0;
        break;
    default:
        break;
    }
    if (obj->throttle < floor_v)
        obj->throttle = floor_v;
    return dist;
}

/* Vertical settle 0x0042fba0 (land/refuel descent):
 * helicopter nudges throttle by height error over
 * max_altitude and settles within 5; other kinds zero
 * throttle and integrate a damped vertical velocity
 * (state, retail task +0x60) toward the target height,
 * settling when the scaled error is within 0.02. */
int vm_vertical_settle(VmObject *obj, double target_y,
                       double *state)
{
    const VmDynamics *d = obj->type && obj->type->has_dynamics
                              ? &obj->type->dyn : NULL;
    double delta = target_y - obj->pos[1];
    obj->pitch_in = obj->yaw_in = obj->roll_in = 0;
    if (!d)
        return fabs(delta) < 5;
    if (d->kind == DYN_HELICOPTER) {
        if (d->max_altitude > 0)
            obj->throttle -=
                ((obj->pos[1] - target_y) / d->max_altitude) *
                -0.01;
        return fabs(delta) < 5;
    }
    obj->throttle = 0;
    if (delta > -2500 && delta < 2500)
        delta *= 0.0005;
    delta = clampd(delta, -0.5, 0.5);
    *state = d->linear_acc * delta -
             (d->linear_drag + 0.5) * *state + *state;
    *state = clampd(*state, -d->max_vel, d->max_vel);
    obj->pos[1] += *state;
    if (delta <= -0.02)
        return 0;
    return delta < 0.02;
}

/* Altitude hold 0x00430790: ground kinds return at once;
 * helicopter throttle toward the mid height between the
 * requested height and the ceiling above lookahead
 * ground (radius*10 ahead, object tops included); other
 * kinds pitch by the height ratio (0 at the requested
 * height), levelling against forward.y outside the band.
 * While the pitch-override counter (task +0x40, set 15
 * by ground avoidance) is nonzero it decrements by 1
 * and pitch is not written (batch 36). */
void vm_altitude_hold(Vm *vm, VmObject *obj, double height,
                      double ceiling)
{
    const VmDynamics *d = obj->type && obj->type->has_dynamics
                              ? &obj->type->dyn : NULL;
    double radius, ground, f;
    if (!d || d->kind == DYN_BIGSHIP || d->kind == DYN_TANK ||
        d->kind == DYN_HOVERCRAFT)
        return;
    radius = obj->type->radius > 0 ? obj->type->radius : 200;
    ground = vm->terrain.loaded
                 ? vm_ground_height_objects(
                       vm,
                       obj->pos[0] + obj->forward[0] * radius * 10,
                       obj->pos[2] + obj->forward[2] * radius * 10)
                 : 0;
    if (d->kind != DYN_HELICOPTER && obj->pitch_override != 0) {
        obj->pitch_override -= 1;
        return;
    }
    if (d->kind == DYN_HELICOPTER) {
        if (ceiling > 0)
            obj->throttle -=
                ((obj->pos[1] -
                  (ground - (height + ceiling) * 0.5)) /
                 ceiling) *
                -0.01;
        return;
    }
    if (ground - height <= obj->pos[1] ||
        obj->pos[1] <= ground - ceiling) {
        if (ground - ceiling <= obj->pos[1]) {
            double denom = ground - height;
            f = denom != 0
                    ? (obj->pos[1] / denom - 1) * 0.1
                    : 0;
        } else
            f = obj->forward[1] * 0.5;
    } else
        f = -obj->forward[1];
    obj->pitch_in = -f;
}

/* World AABB 0x00430a80: basis-transform the two type
 * bound corners (type +0x7c/+0x88) and take component
 * min/max.  Our bounds are model-space (y down). */
void vm_object_world_aabb(const VmObject *obj, double mn[3],
                          double mx[3])
{
    double a[3], b[3];
    int i;
    if (!obj->type || !obj->type->has_bounds) {
        for (i = 0; i < 3; i++)
            mn[i] = mx[i] = obj->pos[i];
        return;
    }
    vm_object_local_to_world(obj, obj->type->bounds_min, a);
    vm_object_local_to_world(obj, obj->type->bounds_max, b);
    for (i = 0; i < 3; i++) {
        mn[i] = a[i] < b[i] ? a[i] : b[i];
        mx[i] = a[i] < b[i] ? b[i] : a[i];
    }
}

/* Slot header lookup 0x00430be0: index of a body in the
 * 31 player slots, NULL outside.  Ours is creation order
 * in the object list. */
int vm_object_slot_index(Vm *vm, const VmObject *obj)
{
    VmObject *o;
    int i = 0;
    for (o = vm->objects; o; o = o->next, i++) {
        if (o == obj)
            return i < 31 ? i : -1;
    }
    return -1;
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
        memcpy(n->target, n->matrix, sizeof n->target);
        memcpy(n->from, n->matrix, sizeof n->from);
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
         * (named deviation).  Armed nodes still step below
         * so cannon recoil (0x0043c730) recovers. */
        if (obj->anim_dir && (!type ||
                              type->n_anim_entries == 0))
            obj->anim_dir = 0;
        if (!anim_any_armed(obj))
            return;
    } else {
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

/* Body collision (retail 0x0047a870 + recursive box test
 * 0x0047a210, batch 33): after the dynamics step, a moving
 * body is pushed out of other-side bodies' collision boxes
 * and (flying kinds) out of terrain at its box corners.
 * Retail tests the mover's 8 basis-transformed box corners
 * against each authored DEAF box (min at box+0, max at
 * box+0xc0), recursing the hierarchy, gated on flag 0x80
 * clear on both and side shorts differing; broad phase is
 * centre distance < radii sum + 300.  Push-out is along
 * the least-penetration axis, velocity becomes
 * -0.5 * penetration vector, and a downward (y) push
 * halves the horizontal velocity again.  Terrain corners:
 * pos.y lifted by the penetration, vel x/z halved,
 * vel.y = 0.1 - 0.25 * penetration.  Impulse length > 20
 * damages: hp += trunc(difficulty_table[side] *
 * (len <= 32 ? -25 : -10)) with the 0x004b8e60 table
 * (alien 1.0, human 0.6 at medium difficulty; menu
 * difficulty is not wired into the VM).  Ours uses one
 * world-axis-aligned box per type (bounds half-extents)
 * instead of basis-transformed authored boxes, and only
 * runs for a mover with velocity — named deviations.
 * Hero shake/collision sound (0x0047acxx tail) unmodelled:
 * no shake state exists yet. */
static void body_collision(Vm *vm, VmObject *obj,
                           const VmDynamics *d, int flying)
{
    double half[3], impulse[3] = { 0, 0, 0 };
    VmObject *o;
    int i, hit = 0;
    if (!obj->type || !obj->type->has_bounds ||
        obj->no_collision || obj->morphed_dead ||
        obj->docked_to || vm_object_speed(obj) <= 0)
        return;
    if (d->kind == DYN_GUN || d->kind == DYN_WEAPON ||
        d->kind == DYN_NET || d->kind == DYN_OTHER)
        return;
    for (i = 0; i < 3; i++) {
        double a = fabs(obj->type->bounds_min[i]);
        double b = fabs(obj->type->bounds_max[i]);
        half[i] = a > b ? a : b;
        /* Retail boxes are per-part authored boxes; our
         * type bounds include child placements and can span
         * thousands of units, so cap the half-extent. */
        if (half[i] > 500)
            half[i] = 500;
    }
    for (o = vm->objects; o; o = o->next) {
        double oh[3], pen[3], delta[3];
        int axis = 0;
        if (o == obj || o->destroyed || o->inert ||
            o->no_collision || o->morphed_dead || !o->type ||
            !o->type->has_bounds ||
            vm_object_side(o) == vm_object_side(obj))
            continue;
        for (i = 0; i < 3; i++) {
            double a = fabs(o->type->bounds_min[i]);
            double b = fabs(o->type->bounds_max[i]);
            oh[i] = a > b ? a : b;
            if (oh[i] > 500)
                oh[i] = 500;
            delta[i] = obj->pos[i] - o->pos[i];
            pen[i] = half[i] + oh[i] - fabs(delta[i]);
            if (pen[i] <= 0)
                break;
        }
        if (i < 3)
            continue;
        if (pen[1] < pen[axis])
            axis = 1;
        if (pen[2] < pen[axis])
            axis = 2;
        {
            double push = (delta[axis] < 0 ? -pen[axis]
                                           : pen[axis]);
            obj->pos[axis] += push;
            impulse[axis] += push;
            obj->vel[axis] = push * 0.5;
            if (axis == 1 && push > 0) {
                obj->vel[0] *= 0.5;
                obj->vel[2] *= 0.5;
            }
            hit = 1;
            vm->stats.body_collisions++;
        }
    }
    if (flying && vm->terrain.loaded) {
        int cx, cz;
        for (cx = -1; cx <= 1; cx += 2)
            for (cz = -1; cz <= 1; cz += 2) {
                double ground = vm_ground_height(
                    vm, obj->pos[0] + cx * half[0],
                    obj->pos[2] + cz * half[2]);
                double bottom = obj->pos[1] + half[1];
                if (ground < bottom) {
                    double pen = bottom - ground;
                    obj->pos[1] -= pen;
                    impulse[1] -= pen;
                    obj->vel[0] *= 0.5;
                    obj->vel[2] *= 0.5;
                    obj->vel[1] = 0.1 - pen * 0.25;
                    hit = 1;
                    vm->stats.body_collisions++;
                }
            }
    }
    if (hit) {
        double len = sqrt(impulse[0] * impulse[0] +
                          impulse[1] * impulse[1] +
                          impulse[2] * impulse[2]);
        if (len > 20 && obj->hitpoints > 0) {
            double table = vm_object_side(obj) == 1 ? 1.0
                                                    : 0.6;
            double factor = len <= 32 ? -25.0 : -10.0;
            obj->hitpoints += (long)(table * factor);
        }
    }
}

void vm_integrate_object(Vm *vm, VmObject *obj)
{
    const VmDynamics *d;
    double drag, adrag, speed;
    int i, flying;
    if (obj->destroyed || obj->inert || obj->dying)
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
    body_collision(vm, obj, d, flying);
}


/* Side propagation, retail 0x00488600 (batch 37): the
 * fixed_to handler 0x00488650 and dock 0x00495f00 copy
 * the master's side short (body+200) onto the attached
 * body and recursively its hierarchy children/siblings.
 * Our hierarchy is the flat object list, so the subtree
 * is approximated by objects fixed to this object's
 * label (inference); depth-capped against cycles. */
static void propagate_side_rec(Vm *vm, VmObject *obj,
                               int side, int depth)
{
    VmObject *o;
    if (!obj || depth > 16)
        return;
    obj->side_override = side;
    if (!obj->label)
        return;
    for (o = vm->objects; o; o = o->next)
        if (o != obj && o->fixed_to &&
            strcmp(o->fixed_to, obj->label) == 0)
            propagate_side_rec(vm, o, side, depth + 1);
}

void vm_propagate_side(Vm *vm, VmObject *obj, int side)
{
    propagate_side_rec(vm, obj, side, 0);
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

/* Closest enemy: grid search 0x00479fd0 scans the 7x7
 * spatial-grid cells (2800 each) around the point for a
 * live, non-invulnerable body of the wanted faction
 * (type +0x60/+0x62), nearest squared distance under
 * 1e8; the caller 0x00490960 falls back to the hero.
 * Our flat list replaces the grid; side stands in for
 * the faction short. */
static VmObject *closest_enemy(Vm *vm, VmObject *obj)
{
    VmObject *o, *best = NULL;
    double best_d = 1e8;
    int side = vm_object_side(obj);
    for (o = vm->objects; o; o = o->next) {
        double dx, dy, dz, dist;
        if (o == obj || o->destroyed || o->dying || o->inert ||
            o->invulnerable)
            continue;
        if (side && vm_object_side(o) && vm_object_side(o) == side)
            continue;
        if (!side && !o->hero)
            continue;
        dx = o->pos[0] - obj->pos[0];
        dy = o->pos[1] - obj->pos[1];
        dz = o->pos[2] - obj->pos[2];
        if (fabs(dx) > 3 * 2800 || fabs(dz) > 3 * 2800)
            continue;
        dist = dx * dx + dy * dy + dz * dz;
        if (dist < best_d) {
            best = o;
            best_d = dist;
        }
    }
    if (!best && vm->hero && vm->hero != obj &&
        !vm->hero->destroyed)
        best = vm->hero;
    return best;
}

/* Closest attacking body (retail 0x00494490, batch 39):
 * scan all bodies, keep alive (not destroyed/dying),
 * team_gate 0x400 attacking, not 0x100, and not of the
 * seeker's side (retail compares type group/subgroup ids
 * against the side id; ours uses vm_object_side), nearest
 * by squared distance, returned only within range.
 * Callers: battlescape order issuer, move_to,
 * stationary_attack. */
VmObject *vm_closest_attacker(Vm *vm, VmObject *obj, double range)
{
    VmObject *o, *best = NULL;
    double best_d = 0;
    int side = vm_object_side(obj);
    for (o = vm->objects; o; o = o->next) {
        double dx, dy, dz, d;
        if (o == obj || o->destroyed || o->dying ||
            !(o->team_gate & 0x400) || (o->team_gate & 0x100))
            continue;
        if (side && vm_object_side(o) == side)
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
    if (best && sqrt(best_d) < range)
        return best;
    return NULL;
}

/* Closest usable/refuel body (retail 0x00494610, batch
 * 39): alive, team_gate 0x200, not 0x100, nearest to a
 * point.  Retail caller is the attack handler; ours also
 * serves the refuel order pad scan. */
VmObject *vm_closest_usable(Vm *vm, const double pos[3])
{
    VmObject *o, *best = NULL;
    double best_d = 0;
    for (o = vm->objects; o; o = o->next) {
        double dx, dy, dz, d;
        if (o->destroyed || o->dying ||
            !(o->team_gate & 0x200) || (o->team_gate & 0x100))
            continue;
        dx = o->pos[0] - pos[0];
        dy = o->pos[1] - pos[1];
        dz = o->pos[2] - pos[2];
        d = dx * dx + dy * dy + dz * dz;
        if (!best || d < best_d) {
            best = o;
            best_d = d;
        }
    }
    return best;
}

/* Waypoint retarget (retail 0x00495da0, batch 39): after a
 * power_up is collected or expires (and from
 * ClearWaypoint), the waypoint moves to the nearest body
 * with hp > 1 whose type subgroup matches the excluded
 * body's subgroup (retail DAT_004f2414, set at power_up
 * generate); no match clears the waypoint. */
void vm_waypoint_retarget(Vm *vm, VmObject *exclude)
{
    VmObject *o, *best = NULL;
    double best_d = 0;
    const char *sub = exclude && exclude->type
                          ? exclude->type->subgroup : NULL;
    vm->has_waypoint = 0;
    if (!sub)
        return;
    for (o = vm->objects; o; o = o->next) {
        double dx, dy, dz, d;
        if (o == exclude || o->destroyed || o->dying ||
            o->hitpoints <= 1 || !o->type ||
            !o->type->subgroup ||
            strcmp(o->type->subgroup, sub) != 0)
            continue;
        dx = o->pos[0] - exclude->pos[0];
        dy = o->pos[1] - exclude->pos[1];
        dz = o->pos[2] - exclude->pos[2];
        d = dx * dx + dy * dy + dz * dz;
        if (!best || d < best_d) {
            best = o;
            best_d = d;
        }
    }
    if (best) {
        vm->waypoint[0] = best->pos[0];
        vm->waypoint[1] = best->pos[1];
        vm->waypoint[2] = best->pos[2];
        vm->has_waypoint = 1;
    }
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

/* Nearest group/subgroup member (retail 0x004909b0,
 * batch 34): scan all bodies, type group or subgroup id
 * matches, dead-flag bodies skipped, nearest to a point
 * 1000 units along the attacker's basis column (read as
 * its forward axis; inference). */
static VmObject *nearest_group_member(Vm *vm, VmObject *obj,
                                      const char *group)
{
    VmObject *o, *best = NULL;
    double px = obj->pos[0] + obj->forward[0] * 1000.0;
    double py = obj->pos[1] - obj->forward[1] * 1000.0;
    double pz = obj->pos[2] + obj->forward[2] * 1000.0;
    double best_d = 0;
    for (o = vm->objects; o; o = o->next) {
        double dx, dy, dz, dist;
        if (o == obj || o->destroyed || o->dying)
            continue;
        if (!o->type ||
            !((o->type->group &&
               strcmp(o->type->group, group) == 0) ||
              (o->type->subgroup &&
               strcmp(o->type->subgroup, group) == 0)))
            continue;
        dx = o->pos[0] - px;
        dy = o->pos[1] - py;
        dz = o->pos[2] - pz;
        dist = dx * dx + dy * dy + dz * dz;
        if (!best || dist < best_d) {
            best = o;
            best_d = dist;
        }
    }
    return best;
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
            return nearest_group_member(vm, obj,
                                        cmd->args[i + 1].text);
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
    /* Cannon recoil (retail 0x0043c730, called from fire
     * 0x00446070 per cannon): the cannon's hierarchy node
     * timer is set to 1.0 and its matrix tz pulled back to
     * min(tz, rest_tz - 3 * amount); the animation stepper
     * then eases it back over 20 frames.  Retail's amount
     * field (dynamics record +0x10) is unread, so 10 units
     * (30 pullback) is inference.  Objects without animated
     * parts have no node to recoil. */
    if (obj->n_anim_nodes > 0) {
        struct VmAnimNode *n = &obj->anim_nodes[
            (obj->cannon_index > 0 ? obj->cannon_index - 1 : 0) %
            obj->n_anim_nodes];
        double rest = n->target[11];
        if (n->matrix[11] > rest - 30)
            n->matrix[11] = rest - 30;
        memcpy(n->from, n->matrix, sizeof n->from);
        n->timer = 1.0;
        n->armed = 1;
    }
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

/* Ground avoidance 0x004351e0 (batch 36, evidenced;
 * batch 13 had a simplified clearance shape).  Ground
 * kinds (bigship/tank/hovercraft) skip.  Probe the
 * velocity projection at t = 0,15,30,45,60 frames against
 * ground-with-objects height (0x00477170): trigger when
 * ground <= projected y, or ground - min_altitude <
 * projected y.  Helicopter: throttle adjusted by
 * ((pos_y - (lowest_ground - radius*10)) / max_altitude)
 * * 0.05 and pitch clamped to [0,1].  Other kinds:
 * pitch_in = normalised velocity y (dot argument dropped
 * by the decompiler; sign is our pitch-up-positive
 * convention, inference) and the pitch-override counter
 * (task +0x40) is set to 15, during which altitude hold
 * decrements it instead of writing pitch. */
static void ground_avoid(Vm *vm, VmObject *obj)
{
    const VmDynamics *d = obj->type && obj->type->has_dynamics
                              ? &obj->type->dyn : NULL;
    double lowest = 0;
    int t, trigger = 0;
    if (!d || d->kind == DYN_BIGSHIP || d->kind == DYN_TANK ||
        d->kind == DYN_HOVERCRAFT)
        return;
    for (t = 0; t < 75; t += 15) {
        double py = obj->pos[1] + obj->vel[1] * t;
        double g = vm_ground_height_objects(
            vm, obj->pos[0] + obj->vel[0] * t,
            obj->pos[2] + obj->vel[2] * t);
        if (g < lowest)
            lowest = g;
        if (g <= py || g - d->min_altitude < py)
            trigger = 1;
    }
    if (!trigger)
        return;
    if (d->kind == DYN_HELICOPTER) {
        double radius = obj->type->radius;
        if (d->max_altitude != 0)
            obj->throttle -=
                ((obj->pos[1] - (lowest - radius * 10.0)) /
                 d->max_altitude) *
                -0.05;
        if (obj->pitch_in < 0)
            obj->pitch_in = 0;
        else if (obj->pitch_in > 1)
            obj->pitch_in = 1;
        return;
    }
    {
        double sp = vm_object_speed(obj);
        if (sp > 0)
            obj->pitch_in = obj->vel[1] / sp;
        obj->pitch_override = 15;
    }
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

/* Obstacle scan, retail 0x00433950 (batch 32): probe ahead
 * of the attacker in 2800-unit steps (7 probes, grid query
 * 0x00442ee0) for a body other than self/target whose
 * vertical span blocks the flight path; on a hit the aim
 * point's y is raised to clear the obstacle top by 750
 * (capped at the dynamics ceiling, record[9]) and the
 * obstacle distance is returned, else 0.  Callers
 * (plane/alien/heli attack, defend, wingman, refuel) enter
 * avoid substate 2 on a nonzero return.  Our flat object
 * list replaces the retail grid; lateral tolerance is the
 * obstacle radius (probe point through its footprint,
 * inference; wider tolerance disturbed the Africa
 * pilot baseline, radius-only leaves it exact);
 * span overlap uses type bounds (retail type+0x80/+0x8c
 * scaled 1.5 on the own-ship side). */
static double obstacle_scan(Vm *vm, VmObject *obj,
                            VmObject *target, double aim[3])
{
    double fx = obj->forward[0], fz = obj->forward[2];
    double fl = sqrt(fx * fx + fz * fz);
    double best = 0, best_top = 0;
    VmObject *o;
    if (fl < 0.01)
        return 0;
    fx /= fl;
    fz /= fl;
    for (o = vm->objects; o; o = o->next) {
        double dx, dz, along, lat, dist, top, bottom, rad;
        if (o == obj || o == target || o->destroyed || !o->type)
            continue;
        dx = o->pos[0] - obj->pos[0];
        dz = o->pos[2] - obj->pos[2];
        along = dx * fx + dz * fz;
        if (along <= 0 || along > 2800 * 6)
            continue;
        lat = fabs(dx * fz - dz * fx);
        rad = o->type->radius > 0 ? o->type->radius : 200;
        if (lat > rad)
            continue;
        /* Ahead-ness gate: retail dot > 0.75 of the
         * obstacle direction against heading. */
        dist = sqrt(dx * dx + dz * dz);
        if (dist < 1 || along / dist <= 0.75)
            continue;
        {
            /* Vertical span from the world AABB
             * (0x00430a80, batch 35). */
            double mn[3], mx[3];
            vm_object_world_aabb(o, mn, mx);
            top = o->type->has_bounds ? mn[1]
                                      : o->pos[1] - rad;
            bottom = o->type->has_bounds ? mx[1]
                                         : o->pos[1] + rad;
        }
        /* Blocked only if we are below the top (y is
         * negative-up) and not already under the span. */
        if (obj->pos[1] <= top || obj->pos[1] > bottom + 750)
            continue;
        if (!best || dist < best) {
            best = dist;
            best_top = top;
        }
    }
    if (!best)
        return 0;
    /* Retail tail gate: an obstacle more than 100 frames
     * of travel away (speed > 5) does not trigger yet. */
    {
        double speed = vlen(obj->vel);
        if (speed > 5 && best / speed > 100)
            return 0;
    }
    aim[1] = best_top - 750;
    if (obj->type && obj->type->has_dynamics &&
        obj->type->dyn.max_altitude > 0 &&
        aim[1] < -obj->type->dyn.max_altitude)
        aim[1] = -obj->type->dyn.max_altitude;
    return best;
}


/* Ground obstacle-detour steer, retail 0x004343e0 with
 * grid walk 0x004340a0 (batch 37; callers ground attack
 * 0x00432300, move_to 0x00493630, refuel 0x004948d0).
 * Retail builds a 17x17 grid of obstacle-top heights
 * (cell 200, centre = own cell) from bodies in the 7x7
 * spatial-grid neighbourhood whose faction short is not
 * -1, then ray-marches from the centre toward the
 * target in max-component-normalised steps.  A cell
 * whose obstacle top is above the body (top < body y,
 * y negative-up) blocks; the walk then steps around the
 * obstacle edge (neighbour-height comparisons, at most
 * 4 direction reversals, stopping on a clear cell more
 * than 750 from the centre) and the resulting cell
 * becomes the stored waypoint.  Throttle is
 * dist/(max_vel*30) capped at 1, signed by alignment
 * (retail tail); yaw is the alignment dot shape.
 * Ours scans the flat object list instead of the
 * spatial grid and uses type-radius footprints
 * (inference); arrival/steer inputs reuse steer_to
 * toward the waypoint or target.  Returns horizontal
 * distance to the target, 0 within 750 (retail
 * arrival: inputs zeroed). */
static void detour_grid_walk(const double grid[17][17],
                             double body_y, int step_x,
                             int step_z, int *cx, int *cz,
                             const double target_cell[2])
{
    int axis = 1, reversals = 0;
    for (;;) {
        int x = *cx, z = *cz;
        int bits = 0;
        if (x + step_x >= 0 && x + step_x <= 16 &&
            z >= 0 && z <= 16 &&
            grid[x + step_x][z] < body_y)
            bits |= 2;
        if (z + step_z >= 0 && z + step_z <= 16 &&
            x >= 0 && x <= 16 &&
            grid[x][z + step_z] < body_y)
            bits |= 4;
        if (x + step_x >= 0 && x + step_x <= 16 &&
            z + step_z >= 0 && z + step_z <= 16 &&
            grid[x + step_x][z + step_z] < body_y)
            bits |= 1;
        if (x < 0 || x > 16 || z < 0 || z > 16)
            bits = 99;
        if (target_cell &&
            (int)(target_cell[0] + 0.5) == x &&
            (int)(target_cell[1] + 0.5) == z)
            bits = 99;
        switch (bits) {
        case 0:
            bits = 99;
            break;
        case 1:
            bits = 99;
            *cz += step_z;
            axis = 1;
            break;
        case 2:
            bits = 99;
            *cx += step_x;
            axis = 2;
            break;
        case 3:
        case 7:
            if (axis == 1) {
                axis = 2;
                step_x = -step_x;
            } else {
                axis = 1;
                step_z = -step_z;
            }
            if (++reversals == 4)
                return;
            break;
        case 4:
            if (target_cell) {
                if (fabs(target_cell[0]) <=
                    fabs(target_cell[1])) {
                    axis = 1;
                    *cz += step_z;
                } else {
                    axis = 2;
                    *cx += step_x;
                }
            } else
                *cx += step_x;
            break;
        case 5:
            axis = 1;
            *cz += step_z;
            break;
        case 6:
            axis = 2;
            *cx += step_x;
            break;
        default:
            break;
        }
        if (bits == 99) {
            double dx = (*cx - 8) * 200.0;
            double dz = (*cz - 8) * 200.0;
            if (sqrt(dx * dx + dz * dz) >= 750.0)
                return;
            *cz += step_z;
            *cx += step_x;
        }
        if (*cx < -2 || *cx > 18 || *cz < -2 || *cz > 18)
            return;
    }
}

double vm_ground_detour_steer(Vm *vm, VmObject *obj,
                              VmTaskNode *node,
                              const double target[3])
{
    static double grid[17][17];
    double dx = target[0] - obj->pos[0];
    double dz = target[2] - obj->pos[2];
    double dist = sqrt(dx * dx + dz * dz);
    double step_x, step_z, mx, mz;
    int cx, cz, blocked = 0;
    VmObject *o;
    int i, j;
    if (dist < 750.0) {
        obj->throttle = 0;
        obj->pitch_in = obj->yaw_in = obj->roll_in = 0;
        if (node)
            node->has_stored = 0;
        return 0;
    }
    for (i = 0; i < 17; i++)
        for (j = 0; j < 17; j++)
            grid[i][j] = 0;
    for (o = vm->objects; o; o = o->next) {
        double mn[3], mxv[3], rad;
        int x0, x1, z0, z1, gx, gz;
        if (o == obj || o->destroyed || !o->type)
            continue;
        if (fabs(o->pos[0] - obj->pos[0]) > 8400 ||
            fabs(o->pos[2] - obj->pos[2]) > 8400)
            continue;
        vm_object_world_aabb(o, mn, mxv);
        rad = o->type->radius > 0 ? o->type->radius : 200;
        x0 = (int)floor((o->pos[0] - rad - obj->pos[0]) /
                        200.0) + 8;
        x1 = (int)floor((o->pos[0] + rad - obj->pos[0]) /
                        200.0) + 8;
        z0 = (int)floor((o->pos[2] - rad - obj->pos[2]) /
                        200.0) + 8;
        z1 = (int)floor((o->pos[2] + rad - obj->pos[2]) /
                        200.0) + 8;
        for (gx = x0; gx <= x1; gx++) {
            for (gz = z0; gz <= z1; gz++) {
                if (gx < 0 || gx > 16 || gz < 0 || gz > 16)
                    continue;
                if (mn[1] < grid[gx][gz])
                    grid[gx][gz] = mn[1];
            }
        }
    }
    /* March from centre toward target, steps normalised
     * by the larger component (retail ratio shape). */
    mx = fabs(dx) / 200.0;
    mz = fabs(dz) / 200.0;
    if (mx >= mz && mx > 0) {
        step_x = dx < 0 ? -1 : 1;
        step_z = (mz / mx) * (dz < 0 ? -1 : 1);
    } else if (mz > 0) {
        step_z = dz < 0 ? -1 : 1;
        step_x = (mx / mz) * (dx < 0 ? -1 : 1);
    } else {
        step_x = step_z = 0;
    }
    {
        double px = 8, pz = 8;
        double tcx = 8 + dx / 200.0, tcz = 8 + dz / 200.0;
        int guard;
        cx = 8;
        cz = 8;
        for (guard = 0; guard < 64; guard++) {
            cx = (int)(px + 0.5);
            cz = (int)(pz + 0.5);
            if (cx < 0 || cx > 16 || cz < 0 || cz > 16)
                break;
            if (cx == (int)(tcx + 0.5) &&
                cz == (int)(tcz + 0.5))
                break;
            if (grid[cx][cz] < obj->pos[1]) {
                blocked = 1;
                break;
            }
            px += step_x;
            pz += step_z;
        }
        if (blocked) {
            double tcell[2];
            int sx = step_x < 0 ? -1 : 1;
            int sz = step_z < 0 ? -1 : 1;
            /* Back off along the march to the last clear
             * cell (retail tail loop), then walk the
             * obstacle edge. */
            while (cx >= 0 && cx <= 16 && cz >= 0 &&
                   cz <= 16 && grid[cx][cz] < obj->pos[1]) {
                cx -= sx;
                cz -= sz;
            }
            tcell[0] = tcx - 8;
            tcell[1] = tcz - 8;
            detour_grid_walk((const double (*)[17])grid,
                             obj->pos[1], sx, sz, &cx, &cz,
                             tcell);
            if (node) {
                node->stored[0] =
                    obj->pos[0] + (cx - 8) * 200.0;
                node->stored[1] = obj->pos[1];
                node->stored[2] =
                    obj->pos[2] + (cz - 8) * 200.0;
                node->has_stored = 1;
            }
            {
                double wp[3];
                wp[0] = obj->pos[0] + (cx - 8) * 200.0;
                wp[1] = obj->pos[1];
                wp[2] = obj->pos[2] + (cz - 8) * 200.0;
                steer_to(vm, obj, wp);
            }
            return dist;
        }
    }
    if (node)
        node->has_stored = 0;
    steer_to(vm, obj, target);
    return dist;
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
                /* Break-off steer 0x0042fd30 + altitude
                 * hold 0x00430790 (batch 35); retail then
                 * forces pitch input 1.0 (nose-down in
                 * retail sign, flipped here). */
                if (vm_steer_breakoff(obj, node->stored) == 0)
                    node->steer_substate = 0;
                vm_altitude_hold(vm, obj, -target->pos[1],
                                 d ? d->max_altitude : 0);
                obj->pitch_in = -1;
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
                /* Break-off steer 0x0042fd30 + altitude
                 * hold 0x00430790 (batch 35): plane height
                 * 2000, alien 2500, ceiling record[9]. */
                if (vm_steer_breakoff(obj, node->stored) == 0)
                    node->steer_substate = 0;
                vm_altitude_hold(vm, obj,
                                 alien ? 2500 : 2000,
                                 d ? d->max_altitude : 0);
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
        if (obstacle_scan(vm, obj, target, aim) != 0) {
            /* Retail 0x00433950 hit: avoid substate 2,
             * steer for the raised aim point. */
            node->stored[0] = aim[0];
            node->stored[1] = aim[1];
            node->stored[2] = aim[2];
            node->has_stored = 1;
            node->steer_substate = 2;
            node->steer_counter = 0;
            steer_to(vm, obj, aim);
            ground_avoid(vm, obj);
            return;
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

    if (strcmp(kw, "goto") == 0) {
        if (!resolve_cmd_target(vm, obj, cmd, target))
            return 1; /* target gone: retail errors at compile */
        return steer_to(vm, obj, target) == 0 ? 1 : 0;
    }
    if (strcmp(kw, "take_to") == 0) {
        /* Carry 0x00444710 (batch 35), always after bepod
         * in shipped data: the pod body follows the rope
         * end (retail global vec, inference), sway inputs
         * yaw sin(frame*0.01) and pitch +-0.1 by forward
         * alignment; within 250 horizontal of the
         * destination, or when the rope goes idle, it
         * releases with the rope-end XZ velocity and
         * zeroed inputs, then rope state 2 -> 3 and the
         * task completes next frame. */
        if (!resolve_cmd_target(vm, obj, cmd, target))
            return 1;
        if (node->steer_substate == 1) {
            if (vm->rope_state == 2)
                vm->rope_state = 3;
            return 1;
        }
        if (node->steer_substate == 3)
            return 0; /* rope idle at entry: retail blocks */
        obj->pos[0] = vm->rope_pos[13][0];
        obj->pos[1] = vm->rope_pos[13][1];
        obj->pos[2] = vm->rope_pos[13][2];
        obj->yaw_in = -sin((double)vm->framecount * 0.01);
        obj->pitch_in = obj->forward[1] >= 0 ? 0.1 : -0.1;
        if (horiz_dist(obj, target) < 250 ||
            vm->rope_state == 0) {
            node->steer_substate =
                vm->rope_state == 0 ? 3 : 1;
            obj->vel[0] = vm->rope_vel[13][0];
            obj->vel[1] = 0;
            obj->vel[2] = vm->rope_vel[13][2];
            obj->throttle = 0;
            obj->pitch_in = obj->yaw_in = obj->roll_in = 0;
            obj->ang_rate[0] = obj->ang_rate[1] =
                obj->ang_rate[2] = 0;
        }
        return 0;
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
        /* Retail 0x0048d0e0 (batch 35): horizontal steer
         * 0x0042ff60 to the point; on arrival vertical
         * settle 0x0042fba0 to the point height, done
         * when settled.  Retail then applies a bank
         * correction 0x00439750 (unmodelled). */
        if (!resolve_cmd_target(vm, obj, cmd, target))
            return 1;
        obj->pitch_in = obj->yaw_in = obj->roll_in = 0;
        if (vm_steer_horizontal(obj, target) != 0)
            return 0;
        return vm_vertical_settle(obj, target[1],
                                  &node->settle_vel);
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
                vm_altitude_hold(
                    vm, obj, 2500,
                    obj->type && obj->type->has_dynamics
                        ? obj->type->dyn.max_altitude : 0);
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
            /* Aim-error inputs + alignment, retail
             * 0x004337e0 (batch 32): pitch/yaw inputs are
             * the unscaled dot errors (body +0x68/+0x6c),
             * aligned when both are within 0.01; a target
             * dead astern (forward dot -1, yaw error 0)
             * gets yaw input 0.7 so the gun swings round
             * instead of sitting on the singularity. */
            double right[3];
            double odir[3] = { dir[0], -dir[1], dir[2] };
            vcross(obj->forward, obj->up, right);
            vnorm(right);
            obj->yaw_in = clampd(odir[0] * right[0] +
                                     odir[1] * right[1] +
                                     odir[2] * right[2],
                                 -1, 1);
            obj->pitch_in = clampd(
                odir[1] - obj->forward[1] * dot, -1, 1);
            if (dot <= -0.999 && fabs(obj->yaw_in) < 0.001)
                obj->yaw_in = 0.7;
        }
        return fabs(obj->pitch_in) < 0.01 &&
                       fabs(obj->yaw_in) < 0.01
                   ? 1
                   : 0;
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
         * Kinds 0..9 PRIMARY SECONDARY x5 RATE
         * 100%SHIELD 20%SHIELD INVUN MIRROR SMART EXTRA,
         * 99 AUTO (name order inference from the collect
         * switch).  Generate state 0x00495120 (batch 39):
         * bare is kind 10, resolved rand % 8; kind 7
         * (MIRROR) becomes 0 when the retail gate
         * 0x004d59b4 is set (unmodelled, always clear
         * here); the body colour bytes are set from the
         * kind table and the waypoint is placed on the
         * power-up.  Collect/expire clears the waypoint
         * and retargets it (0x00495da0).  Uncollected it
         * decays: hp-- every 50 frames, despawn below 2. */
        static const char *kind_names[] = {
            "PRIMARY", "SECONDARY", "x5", "RATE",
            "100%SHIELD", "20%SHIELD", "INVUN", "MIRROR",
            "SMART", "EXTRA"
        };
        /* Body colour bytes +0xa4/+0xa5/+0xa6 per kind
         * (0x00495120); kind 8 also sets +0xa8..aa. */
        static const unsigned char kind_colour[10][3] = {
            { 0, 0, 0xff }, { 0, 0xff, 0 }, { 0xff, 0, 0 },
            { 0, 0, 0 }, { 0, 0xff, 0xff }, { 0xff, 0xff, 0xff },
            { 0xff, 0, 0xff }, { 0xff, 0xff, 0 },
            { 0x40, 0x80, 0xff }, { 0x36, 0xc0, 0xfc }
        };
        const char *kind = cmd->nargs > 0 &&
                           cmd->args[0].kind == ASC_ARG_WORD
                               ? cmd->args[0].text : NULL;
        VmObject *o, *player = NULL;
        double best = 600;
        if (node->powerup_kind < 0) {
            int k = 10, i;
            if (kind && strcmp(kind, "AUTO") == 0)
                k = 99;
            else if (kind)
                for (i = 0; i < 10; i++)
                    if (strcmp(kind, kind_names[i]) == 0)
                        k = i;
            if (k == 10) {
                vm->rand_state = (long)(
                    (unsigned long)vm->rand_state *
                        1103515245ul + 12345ul);
                k = (int)(((vm->rand_state >> 16) & 0x7fff) % 8);
            }
            node->powerup_kind = k;
            if (k < 10) {
                obj->colour[0] = kind_colour[k][0] / 255.0;
                obj->colour[1] = kind_colour[k][1] / 255.0;
                obj->colour[2] = kind_colour[k][2] / 255.0;
                obj->has_colour = 1;
            } else if (k == 99) {
                obj->colour[0] = 10 / 255.0;
                obj->colour[1] = 0x5c / 255.0;
                obj->colour[2] = 0x54 / 255.0;
                obj->has_colour = 1;
            }
            vm->waypoint[0] = obj->pos[0];
            vm->waypoint[1] = obj->pos[1];
            vm->waypoint[2] = obj->pos[2];
            vm->has_waypoint = 1;
        }
        kind = node->powerup_kind < 10
                   ? kind_names[node->powerup_kind] : "AUTO";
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
                vm_waypoint_retarget(vm, obj);
                vm_destroy_object(vm, obj);
                return 1;
            }
            return 0;
        }
        if (strcmp(kind, "PRIMARY") == 0) {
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
        vm_present_event(vm, PRES_MESSAGE, 0, 0, kind, NULL,
                         obj->pos);
        vm_waypoint_retarget(vm, obj);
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
                /* dock tail calls 0x00488600: side copy
                 * from the master (batch 37). */
                vm_propagate_side(vm, obj,
                                  vm_object_side(master));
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
         * turret-aims.  Ground kinds steer via the
         * obstacle-detour 0x004343e0 (batch 37, retail
         * caller); other substates simplified. */
        int is_gun = obj->type && obj->type->has_dynamics &&
                     obj->type->dyn.kind == DYN_GUN;
        if (!resolve_cmd_target(vm, obj, cmd, target))
            return 1;
        if (obj->target && obj->target->destroyed)
            obj->target = NULL;
        if (!obj->target) {
            double scan = is_gun ? 4000
                                 : (obj->type
                                        ? obj->type->radius * 6
                                        : 1200);
            obj->target = vm_closest_attacker(vm, obj, scan);
        }
        if (obj->target) {
            if (is_gun)
                turret_aim(vm, obj, obj->target);
            else
                attack_steer(vm, obj, node, obj->target);
            return 0;
        }
        if (obj->type && obj->type->has_dynamics &&
            (obj->type->dyn.kind == DYN_BIGSHIP ||
             obj->type->dyn.kind == DYN_TANK ||
             obj->type->dyn.kind == DYN_HOVERCRAFT))
            return vm_ground_detour_steer(vm, obj, node,
                                          target) == 0
                       ? 1 : 0;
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
            VmObject *e = vm_closest_attacker(vm, obj,
                                              radius * 4);
            obj->target = NULL;
            if (e &&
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
