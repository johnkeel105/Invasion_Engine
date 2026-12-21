/* camera.c — script camera state and commands.
 *
 * Retail anchors (docs/PLAYER.md): camera 0x00485390 (mission
 * level, per-user camera struct), camera_task 0x00485cc0
 * (attaches a task list to the camera struct at 0x0054d884),
 * cam_focus 0x0048f6e0, cam_mode 0x0048f8e0, cam_pos
 * 0x0048fcc0, cam_goto 0x004902b0 (blocking move via
 * 0x0048ffc0, arrival < 50 units), cam_free 0x004905a0,
 * lockcamera 0x0048b1b0.  Mode numbers are the retail ones
 * where evidenced: 1 cockpit, 3 script attached/focus,
 * 6 chase, 14 cockpit of a named object; the per-frame
 * camera update itself lives in the render path and is not
 * yet decompiled, so vm_camera_update is the headless state
 * model (inference where marked).  No FOV appears in the
 * script handlers.  Module name is ours.
 */
#include "vm.h"

#include <math.h>
#include <string.h>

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

static double arg_number(const AscCommand *cmd, int i,
                         double fallback)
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

/* Resolve a label-or-vector argument starting at index 0.
 * Returns 1 and fills out (position space), and sets *obj when
 * the argument named a live object. */
static int resolve_point(Vm *vm, const AscCommand *cmd,
                         VmObject *object, double out[3],
                         VmObject **obj)
{
    const char *label = arg_string(cmd, 0);
    *obj = NULL;
    if (label) {
        VmObject *o = vm_find_label(vm, label);
        if (!o && strcmp(label, "hero") == 0)
            o = vm->hero;
        if (o) {
            *obj = o;
            out[0] = o->pos[0];
            out[1] = o->pos[1];
            out[2] = o->pos[2];
            return 1;
        }
        return 0;
    }
    {
        int idx = 0;
        VecPhrase v;
        VmWorld world = vm_default_world(vm);
        vm->current = object;
        if (vec_parse_args(cmd->args, cmd->nargs, &idx, &v)) {
            vm_vec_resolve(&v, &world, out);
            vec_phrase_clear(&v);
            return 1;
        }
    }
    return 0;
}

/* Offset in the attached object's yaw frame: x right, y as
 * authored (position space, negative up), z forward.  Retail
 * copies a full orientation matrix (cam_pos execute); the
 * yaw-only basis is inference from the authored offsets. */
static void offset_world(const VmObject *attached,
                         const double offset[3], double out[3])
{
    double fx = attached->forward[0], fz = attached->forward[2];
    double len = sqrt(fx * fx + fz * fz);
    double rx, rz;
    if (len < 1e-6) {
        fx = 0; fz = 1; len = 1;
    }
    fx /= len; fz /= len;
    rx = fz; rz = -fx; /* right = forward x up, horizontal */
    out[0] = attached->pos[0] + rx * offset[0] + fx * offset[2];
    out[1] = attached->pos[1] + offset[1];
    out[2] = attached->pos[2] + rz * offset[0] + fz * offset[2];
}

static void face_point(VmCamera *cam, const double point[3])
{
    double d[3], len;
    d[0] = point[0] - cam->pos[0];
    d[1] = -(point[1] - cam->pos[1]); /* orientation space */
    d[2] = point[2] - cam->pos[2];
    len = sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
    if (len < 1)
        return;
    cam->forward[0] = d[0] / len;
    cam->forward[1] = d[1] / len;
    cam->forward[2] = d[2] / len;
    cam->up[0] = 0;
    cam->up[1] = 1;
    cam->up[2] = 0;
}

/* cam_mode cockpit / camera cockpit: retail 0x00429e60 puts a
 * gun hero in mode 1 (cockpit) and anything else in mode 6
 * (chase, positioned behind/above the hero). */
static void camera_cockpit(Vm *vm, VmObject *obj)
{
    VmCamera *cam = &vm->camera;
    if (!obj)
        obj = vm->hero;
    cam->attached = obj;
    if (obj && obj->type && obj->type->has_dynamics &&
        obj->type->dyn.kind != DYN_GUN)
        cam->mode = 6;
    else
        cam->mode = 1;
    cam->dolly = 0;
    if (cam->dolly_speed == 0)
        cam->dolly_speed = 0.025;
}

int vm_camera_command(Vm *vm, const AscCommand *cmd,
                      VmObject *object)
{
    VmCamera *cam = &vm->camera;
    double point[3];
    VmObject *obj = NULL;
    int i;

    if (kw_is(cmd, "cam_focus")) {
        if (resolve_point(vm, cmd, object, point, &obj)) {
            cam->focus = obj;
            cam->has_focus_point = obj == NULL;
            if (!obj) {
                cam->focus_point[0] = point[0];
                cam->focus_point[1] = point[1];
                cam->focus_point[2] = point[2];
            }
        }
        cam->mode = 3;
        return 1;
    }
    if (kw_is(cmd, "cam_pos")) {
        const char *attached_label = NULL;
        for (i = 0; i + 1 < cmd->nargs; i++)
            if (arg_word(cmd, i) &&
                strcmp(arg_word(cmd, i), "attached_to") == 0)
                attached_label = arg_string(cmd, i + 1);
        if (arg_word(cmd, 0) &&
            strcmp(arg_word(cmd, 0), "waypoint") == 0) {
            cam->attached = NULL;
            cam->has_offset = 0;
            if (vm->has_waypoint) {
                cam->pos[0] = vm->waypoint[0];
                cam->pos[1] = vm->waypoint[1];
                cam->pos[2] = vm->waypoint[2];
            }
        } else if (attached_label) {
            VmObject *attached = vm_find_label(vm, attached_label);
            if (!attached && strcmp(attached_label, "hero") == 0)
                attached = vm->hero;
            cam->attached = attached;
            cam->offset[0] = arg_number(cmd, 0, 0);
            cam->offset[1] = arg_number(cmd, 1, 0);
            cam->offset[2] = arg_number(cmd, 2, 0);
            cam->has_offset = 1;
            if (attached)
                offset_world(attached, cam->offset, cam->pos);
        } else if (resolve_point(vm, cmd, object, point, &obj)) {
            cam->attached = obj;
            cam->has_offset = 0;
            cam->pos[0] = point[0];
            cam->pos[1] = point[1];
            cam->pos[2] = point[2];
        }
        cam->mode = 3;
        return 1;
    }
    if (kw_is(cmd, "cam_goto")) {
        /* Blocking: move the offset (attached) or position
         * toward the authored point; retail arrival < 50
         * units (0x0048ffc0 constant), throttle scaled by
         * distance.  Our step is the dolly-speed fraction of
         * the remaining distance (inference). */
        double target[3], *cur, delta[3], dist, step;
        target[0] = arg_number(cmd, 0, 0);
        target[1] = arg_number(cmd, 1, 0);
        target[2] = arg_number(cmd, 2, 0);
        cur = (cam->attached && cam->has_offset) ? cam->offset
                                                 : cam->pos;
        for (i = 0; i < 3; i++)
            delta[i] = target[i] - cur[i];
        dist = sqrt(delta[0] * delta[0] + delta[1] * delta[1] +
                    delta[2] * delta[2]);
        if (dist < 50) {
            for (i = 0; i < 3; i++)
                cur[i] = target[i];
            return 1;
        }
        step = cam->dolly_speed > 0.025 ? cam->dolly_speed
                                        : 0.025;
        for (i = 0; i < 3; i++)
            cur[i] += delta[i] * step;
        return 0;
    }
    if (kw_is(cmd, "cam_free")) {
        /* Retail re-points the camera at its embedded body,
         * keeping the current transform. */
        cam->attached = NULL;
        cam->has_offset = 0;
        cam->mode = 0;
        return 1;
    }
    if (kw_is(cmd, "cam_mode")) {
        if (arg_word(cmd, 0) &&
            strcmp(arg_word(cmd, 0), "last") == 0) {
            cam->mode = cam->saved_mode ? cam->saved_mode : 2;
        } else if (arg_word(cmd, 0) &&
                   strcmp(arg_word(cmd, 0), "cockpit") == 0) {
            const char *of = NULL;
            for (i = 0; i + 1 < cmd->nargs; i++)
                if (arg_word(cmd, i) &&
                    strcmp(arg_word(cmd, i), "of") == 0)
                    of = arg_string(cmd, i + 1);
            if (of) {
                cam->attached = vm_find_label(vm, of);
                cam->mode = 14;
            } else {
                camera_cockpit(vm, vm->hero);
            }
        }
        if (cam->saved_mode == 0)
            cam->saved_mode = 2;
        return 1;
    }
    if (kw_is(cmd, "dolly")) {
        cam->dolly = arg_number(cmd, 0, 0);
        return 1;
    }
    if (kw_is(cmd, "dollyspeed")) {
        cam->dolly_speed = arg_number(cmd, 0, 0.025);
        return 1;
    }
    if (kw_is(cmd, "lockcamera")) {
        cam->locked = (long)arg_number(cmd, 0, 0);
        return 1;
    }
    if (kw_is(cmd, "camera")) {
        /* Mission-level camera: optional cockpit/last arg,
         * then attached_to/position/pointing_at/dolly/
         * dollyspeed/frames children. */
        int cockpit = 0;
        for (i = 0; i < cmd->nargs; i++)
            if (arg_word(cmd, i) &&
                strcmp(arg_word(cmd, i), "cockpit") == 0)
                cockpit = 1;
        if (cockpit) {
            camera_cockpit(vm, vm->hero);
            return 1;
        }
        for (i = 0; i < cmd->nchildren; i++) {
            const AscCommand *sub = cmd->children[i];
            if (kw_is(sub, "attached_to")) {
                const char *label = arg_string(sub, 0);
                cam->attached = label
                    ? vm_find_label(vm, label) : NULL;
                if (!cam->attached && label &&
                    strcmp(label, "hero") == 0)
                    cam->attached = vm->hero;
            } else if (kw_is(sub, "position")) {
                cam->offset[0] = arg_number(sub, 0, 0);
                cam->offset[1] = arg_number(sub, 1, 0);
                cam->offset[2] = arg_number(sub, 2, 0);
                cam->has_offset = cam->attached != NULL;
                if (cam->attached)
                    offset_world(cam->attached, cam->offset,
                                 cam->pos);
                else {
                    cam->pos[0] = cam->offset[0];
                    cam->pos[1] = cam->offset[1];
                    cam->pos[2] = cam->offset[2];
                }
            } else if (kw_is(sub, "pointing_at")) {
                if (resolve_point(vm, sub, object, point, &obj)) {
                    cam->focus = obj;
                    cam->has_focus_point = obj == NULL;
                    if (!obj) {
                        cam->focus_point[0] = point[0];
                        cam->focus_point[1] = point[1];
                        cam->focus_point[2] = point[2];
                    }
                }
            } else if (kw_is(sub, "dolly")) {
                cam->dolly = arg_number(sub, 0, 0);
            } else if (kw_is(sub, "dollyspeed")) {
                cam->dolly_speed = arg_number(sub, 0, 0.025);
            }
            /* frames: transition length, presentation only */
        }
        cam->mode = 3;
        return 1;
    }
    return -1;
}

void vm_camera_update(Vm *vm)
{
    VmCamera *cam = &vm->camera;
    vm->stats.camera_updates++;
    if (cam->mode == 1 || cam->mode == 14) {
        /* Cockpit: at the attached/hero object, looking along
         * its forward (eye offset not evidenced; inference). */
        VmObject *o = cam->attached ? cam->attached : vm->hero;
        if (o) {
            cam->pos[0] = o->pos[0];
            cam->pos[1] = o->pos[1] - 100;
            cam->pos[2] = o->pos[2];
            cam->forward[0] = o->forward[0];
            cam->forward[1] = o->forward[1];
            cam->forward[2] = o->forward[2];
            cam->up[0] = o->up[0];
            cam->up[1] = o->up[1];
            cam->up[2] = o->up[2];
        }
        return;
    }
    if (cam->mode == 6) {
        /* Chase (0x00429e60 constants: 2500 behind, 1400
         * above in position space; sign convention inference). */
        VmObject *o = cam->attached ? cam->attached : vm->hero;
        if (o) {
            cam->pos[0] = o->pos[0] - o->forward[0] * 2500;
            cam->pos[1] = o->pos[1] - 1400;
            cam->pos[2] = o->pos[2] - o->forward[2] * 2500;
            face_point(cam, o->pos);
        }
        return;
    }
    /* Script/free camera: attached offset tracks the object,
     * focus orients. */
    if (cam->attached && cam->has_offset)
        offset_world(cam->attached, cam->offset, cam->pos);
    if (cam->focus && !cam->focus->destroyed)
        face_point(cam, cam->focus->pos);
    else if (cam->has_focus_point)
        face_point(cam, cam->focus_point);
    if (cam->dolly != 0) {
        /* Pull back along the view direction (inference). */
        cam->pos[0] -= cam->forward[0] * cam->dolly;
        cam->pos[1] += cam->forward[1] * cam->dolly;
        cam->pos[2] -= cam->forward[2] * cam->dolly;
    }
}
