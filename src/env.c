/* env.c — mission environment keywords (batch 14,
 * docs/RENDERING.md).  Clean-room C from retail handler
 * behaviour (Ghidra evidence docs/ghidra-evidence/
 * render14-env.c, analysis only):
 *
 *  - fogging 0x0048a7f0: R G B [bounds NEAR FAR], bounds
 *    default 8000/21000 when omitted (not the level-load
 *    13000/22000); immediate, rebuilds the fog table
 *    (0x0040c3a0: 256-entry linear alpha over depth).
 *  - directlighting 0x0048a930: R G B X Y Z [not_unit]
 *    [frames N].  Without not_unit the direction is
 *    normalised (0x00413990).  frames 0/absent = instant;
 *    otherwise per-frame deltas are stored and applied by
 *    the frame step, non-blocking.
 *  - ambientlighting 0x0048ac00: R G B [frames N], same
 *    transition shape.
 *  - sky 0x0048a430: "sky model \"name\"" swaps the model
 *    sky texture immediately; "sky / flat / RGB x8 /
 *    frames N" transitions the 8 gradient stops over N
 *    frames (default 1) and the instruction blocks until
 *    the transition counter reaches 0.
 *  - startwuf 0x004868c0 / startsmoke 0x00486a20: place,
 *    then type size scale degreesrot timeout R G B
 *    (author comment header in shipped .mdl).  Wuf spawns
 *    a rotating sprite (0x0047d4a0, type offset by a
 *    global base), smoke a smoke sprite (0x0047d730).
 *    Degrees are converted to radians at compile.
 *  - settrail is handled in mdl_vm.c (offset recording);
 *    trail ribbon emission is vm_env_step below (retail
 *    trail alloc 0x00445830: 16 trails, 20 nodes each,
 *    two slots per object).
 *
 * Current values live in vm->env and override the level's
 * RenderEnv in the renderer; level load seeds them from
 * the .odl sky block (retail sky load 0x0042ce60 seeds
 * the same globals).  Module name is ours.
 */
#include "vm.h"

#include <math.h>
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

/* Find "frames N" / "bounds N N" style word+numbers. */
static int word_numbers(const AscCommand *cmd, const char *word,
                        double *out, int n)
{
    int i, k;
    for (i = 0; i + n < cmd->nargs; i++) {
        const char *w = arg_word(cmd, i);
        if (!w || strcmp(w, word) != 0)
            continue;
        for (k = 0; k < n; k++)
            out[k] = arg_number(cmd, i + 1 + k, 0);
        return 1;
    }
    return 0;
}

static int has_word(const AscCommand *cmd, const char *word)
{
    int i;
    for (i = 0; i < cmd->nargs; i++) {
        const char *w = arg_word(cmd, i);
        if (w && strcmp(w, word) == 0)
            return 1;
    }
    return 0;
}

/* ------------------------------------------------------------------ */
/* fogging / lighting */

static int env_fogging(Vm *vm, const AscCommand *cmd)
{
    double bounds[2];
    int k;
    for (k = 0; k < 3; k++)
        vm->env.fog[k] = arg_number(cmd, k, 0);
    if (word_numbers(cmd, "bounds", bounds, 2)) {
        vm->env.fog_near = bounds[0];
        vm->env.fog_far = bounds[1];
    } else {
        /* Retail handler defaults (0x0048a7f0). */
        vm->env.fog_near = 8000;
        vm->env.fog_far = 21000;
    }
    vm->env.has_fog = 1;
    return 1;
}

static int env_ambient(Vm *vm, const AscCommand *cmd)
{
    double frames = 0, target[3];
    int k;
    for (k = 0; k < 3; k++)
        target[k] = arg_number(cmd, k, 0);
    word_numbers(cmd, "frames", &frames, 1);
    if (!vm->env.has_ambient || frames <= 0) {
        for (k = 0; k < 3; k++)
            vm->env.ambiance[k] = target[k];
        vm->env.amb_frames = 0;
    } else {
        for (k = 0; k < 3; k++)
            vm->env.amb_delta[k] =
                (target[k] - vm->env.ambiance[k]) / frames;
        vm->env.amb_frames = (long)frames;
    }
    vm->env.has_ambient = 1;
    return 1;
}

static int env_direct(Vm *vm, const AscCommand *cmd)
{
    double frames = 0, target[6], len;
    int k;
    for (k = 0; k < 6; k++)
        target[k] = arg_number(cmd, k, 0);
    if (!has_word(cmd, "not_unit")) {
        len = sqrt(target[3] * target[3] + target[4] * target[4] +
                   target[5] * target[5]);
        if (len > 0)
            for (k = 3; k < 6; k++)
                target[k] /= len;
    }
    word_numbers(cmd, "frames", &frames, 1);
    if (!vm->env.has_direct || frames <= 0) {
        for (k = 0; k < 3; k++) {
            vm->env.direct[k] = target[k];
            vm->env.direct_from[k] = target[k + 3];
        }
        vm->env.dir_frames = 0;
    } else {
        for (k = 0; k < 3; k++) {
            vm->env.dir_delta[k] =
                (target[k] - vm->env.direct[k]) / frames;
            vm->env.dir_delta[k + 3] =
                (target[k + 3] - vm->env.direct_from[k]) / frames;
        }
        vm->env.dir_frames = (long)frames;
    }
    vm->env.has_direct = 1;
    return 1;
}

/* ------------------------------------------------------------------ */
/* sky */

static int env_sky(Vm *vm, const AscCommand *cmd,
                   long *counter, int *armed)
{
    int i, k, flat = 0;
    long frames = 1;
    double stops[8][3];
    int nstops = 0;
    const char *model = NULL;

    if (arg_word(cmd, 0) && strcmp(arg_word(cmd, 0), "model") == 0)
        model = arg_string(cmd, 1);
    for (i = 0; i < cmd->nchildren; i++) {
        const AscCommand *sub = cmd->children[i];
        if (kw_is(sub, "flat"))
            flat = 1;
        else if (kw_is(sub, "model"))
            model = arg_string(sub, 0);
        else if (kw_is(sub, "RGB") && nstops < 8) {
            for (k = 0; k < 3; k++)
                stops[nstops][k] = arg_number(sub, k, 0);
            nstops++;
        } else if (kw_is(sub, "frames"))
            frames = (long)arg_number(sub, 0, 1);
        else if (kw_is(sub, "fog")) {
            /* Sky-block fog child: same state as fogging. */
            double bounds[2];
            for (k = 0; k < 3; k++)
                vm->env.fog[k] = arg_number(sub, k, 0);
            if (word_numbers(sub, "bounds", bounds, 2)) {
                vm->env.fog_near = bounds[0];
                vm->env.fog_far = bounds[1];
            }
            vm->env.has_fog = 1;
        }
    }
    if (model && !flat) {
        /* Model sky: texture swap, immediate (0x0048a430
         * resolves the name in the type database; ours is
         * the texture path the renderer resolves). */
        free(vm->env.sky_texture);
        vm->env.sky_texture = xstrdup(model);
        vm->env.sky_flat = 0;
        vm->env.has_sky = 1;
        vm->env.sky_frames = 0;
        return 1;
    }
    if (!*armed) {
        *armed = 1;
        vm->env.sky_flat = 1;
        vm->env.has_sky = 1;
        if (vm->env.nsky_rgb == 0 || frames <= 1) {
            for (i = 0; i < nstops; i++)
                for (k = 0; k < 3; k++)
                    vm->env.sky_rgb[i][k] = stops[i][k];
            vm->env.nsky_rgb = nstops;
            vm->env.sky_frames = 0;
            vm->env.cloud_grey = 64;
            vm->env.cloud_grey_delta = 0;
            vm->env.has_cloud_grey = 1;
            *armed = 0;
            return 1;
        }
        /* Cloud grey (batch 63): retail resets
         * DAT_0054d978 to 0 at sky-change start and steps
         * (64-grey)/frames per frame alongside the stops;
         * first transition starts from the reset 0. */
        if (!vm->env.has_cloud_grey) {
            vm->env.cloud_grey = 0;
            vm->env.has_cloud_grey = 1;
        }
        vm->env.cloud_grey_delta =
            (64 - vm->env.cloud_grey) / frames;
        for (i = 0; i < 8; i++)
            for (k = 0; k < 3; k++) {
                double cur = i < vm->env.nsky_rgb
                                 ? vm->env.sky_rgb[i][k] : 0;
                double tgt = i < nstops ? stops[i][k] : cur;
                vm->env.sky_delta[i][k] = (tgt - cur) / frames;
            }
        vm->env.nsky_rgb = nstops > 0 ? nstops : vm->env.nsky_rgb;
        vm->env.sky_frames = frames;
        *counter = frames;
        return 0; /* blocks until transition done (retail) */
    }
    if (vm->env.sky_frames > 0)
        return 0;
    *armed = 0;
    return 1;
}

/* ------------------------------------------------------------------ */
/* startwuf / startsmoke */

/* Resolve the place phrase at the head of the command and
 * return the index of the first numeric tail argument.
 * Places in shipped data: "label", V relative|local to
 * "label", at generation point [N], radial to "label" at N.
 * Retail place parse is 0x004399d0, resolve 0x0043a0e0. */
static int resolve_place(Vm *vm, const AscCommand *cmd,
                         VmObject *object, double pos[3])
{
    int i;
    pos[0] = pos[1] = pos[2] = 0;
    if (arg_string(cmd, 0)) {
        VmObject *o = vm_find_label(vm, arg_string(cmd, 0));
        if (o)
            for (i = 0; i < 3; i++)
                pos[i] = o->pos[i];
        return 1;
    }
    if (has_word(cmd, "generation")) {
        /* at generation point [N]: index selects the point
         * when authored, else round-robin (inference). */
        int idx = -1;
        for (i = 0; i < cmd->nargs; i++)
            if (arg_word(cmd, i) &&
                strcmp(arg_word(cmd, i), "point") == 0 &&
                i + 1 < cmd->nargs &&
                cmd->args[i + 1].kind == ASC_ARG_NUMBER)
                idx = (int)arg_number(cmd, i + 1, -1);
        if (vm->ngen_points > 0) {
            int p = idx >= 0 ? idx % vm->ngen_points
                             : vm->gen_point_next %
                                   vm->ngen_points;
            for (i = 0; i < 3; i++)
                pos[i] = vm->gen_points[p][i];
            vm->gen_point_next++;
        }
        /* Tail starts after the generation index if present. */
        for (i = 0; i < cmd->nargs; i++)
            if (arg_word(cmd, i) &&
                strcmp(arg_word(cmd, i), "point") == 0)
                return i + (idx >= 0 ? 2 : 1);
        return 3;
    }
    if (has_word(cmd, "radial")) {
        /* radial to "label" at N */
        const char *label = NULL;
        double radius = 0;
        for (i = 0; i < cmd->nargs; i++) {
            if (arg_string(cmd, i))
                label = arg_string(cmd, i);
            if (arg_word(cmd, i) &&
                strcmp(arg_word(cmd, i), "at") == 0)
                radius = arg_number(cmd, i + 1, 0);
        }
        {
            VmObject *o = label ? vm_find_label(vm, label) : NULL;
            double ang = (vm->framecount % 360) *
                         3.14159265358979 / 180.0;
            if (o)
                for (i = 0; i < 3; i++)
                    pos[i] = o->pos[i];
            pos[0] += cos(ang) * radius;
            pos[2] += sin(ang) * radius;
        }
        for (i = 0; i < cmd->nargs; i++)
            if (arg_word(cmd, i) &&
                strcmp(arg_word(cmd, i), "at") == 0)
                return i + 2;
        return cmd->nargs;
    }
    /* V [relative|local to "label"]: leading numbers are
     * the offset, tail follows the label when present. */
    {
        int n = 0;
        while (n < cmd->nargs && n < 3 &&
               cmd->args[n].kind == ASC_ARG_NUMBER) {
            pos[n] = arg_number(cmd, n, 0);
            n++;
        }
        for (i = n; i < cmd->nargs; i++) {
            if (arg_string(cmd, i)) {
                VmObject *o = vm_find_label(vm, arg_string(cmd, i));
                if (o) {
                    int k;
                    for (k = 0; k < 3; k++)
                        pos[k] += o->pos[k];
                }
                return i + 1;
            }
        }
        (void)object;
        return n;
    }
}

static int env_start_sprite(Vm *vm, const AscCommand *cmd,
                            VmObject *object, int smoke)
{
    double pos[3], tail[8];
    int i, base, ntail = 0;
    long type, timeout;
    double size, scale, degrees;
    unsigned colour;
    VmSprite *s = NULL;

    base = resolve_place(vm, cmd, object, pos);
    for (i = base; i < cmd->nargs && ntail < 8; i++)
        if (cmd->args[i].kind == ASC_ARG_NUMBER &&
            cmd->args[i].has_num)
            tail[ntail++] = cmd->args[i].num;
    /* Tail: type size scale degreesrot timeout R G B.
     * The radial startsmoke form carries one extra leading
     * number in shipped data (9 tail numbers, first is 2);
     * when 8 remain after dropping it the shape matches. */
    if (ntail == 8 && smoke && has_word(cmd, "radial")) {
        /* keep as-is: type is the extra 2 */
    }
    type = ntail > 0 ? (long)tail[0] : 0;
    size = ntail > 1 ? tail[1] : 1000;
    scale = ntail > 2 ? tail[2] : 1;
    degrees = ntail > 3 ? tail[3] : 0;
    timeout = ntail > 4 ? (long)tail[4] : 30;
    colour = 0xff000000u;
    if (ntail >= 8)
        colour |= ((unsigned)(tail[5] < 0 ? 0 :
                              tail[5] > 255 ? 255 : tail[5]) << 16) |
                  ((unsigned)(tail[6] < 0 ? 0 :
                              tail[6] > 255 ? 255 : tail[6]) << 8) |
                  (unsigned)(tail[7] < 0 ? 0 :
                             tail[7] > 255 ? 255 : tail[7]);
    else
        colour |= 0xffffffu;

    if (!vm_spawn_sprite(vm, smoke ? VM_SPRITE_SMOKE
                                   : VM_SPRITE_WUF,
                         timeout > 0 ? timeout : 1, pos,
                         size * (scale > 0 ? scale : 1), colour))
        return 1;
    for (i = 0; i < VM_SPRITE_POOL; i++)
        if (vm->sprites[i].active &&
            vm->sprites[i].life_init == (timeout > 0 ? timeout : 1) &&
            vm->sprites[i].kind ==
                (smoke ? VM_SPRITE_SMOKE : VM_SPRITE_WUF))
            s = &vm->sprites[i];
    if (s) {
        /* Type indexes the retail sprite-type table
         * (0x004996f0, base 0x502564): effects/flack/
         * fireglo/lens ranges; renderer maps ranges to
         * sheets. */
        s->cell = (int)type;
        s->rot_rate = degrees * 3.14159265358979 / 180.0;
        s->growth = smoke ? 1.02 : 1.0;
        if (smoke)
            s->vel[1] = -8; /* rises (negative-up) */
    }
    if (smoke)
        vm->stats.smoke_spawned++;
    else
        vm->stats.wuf_spawned++;
    return 1;
}

/* ------------------------------------------------------------------ */

int vm_env_command(Vm *vm, const AscCommand *cmd,
                   VmObject *object, long *counter, int *armed)
{
    if (kw_is(cmd, "fogging"))
        return env_fogging(vm, cmd);
    if (kw_is(cmd, "ambientlighting"))
        return env_ambient(vm, cmd);
    if (kw_is(cmd, "directlighting"))
        return env_direct(vm, cmd);
    if (kw_is(cmd, "sky"))
        return env_sky(vm, cmd, counter, armed);
    if (kw_is(cmd, "createsky"))
        return 1; /* not in shipped data; sky object rebuild */
    if (kw_is(cmd, "startwuf"))
        return env_start_sprite(vm, cmd, object, 0);
    if (kw_is(cmd, "startsmoke"))
        return env_start_sprite(vm, cmd, object, 1);
    return -1;
}

void vm_env_step(Vm *vm)
{
    VmEnv *e = &vm->env;
    VmObject *o;
    int i, k;
    if (e->amb_frames > 0) {
        for (k = 0; k < 3; k++)
            e->ambiance[k] += e->amb_delta[k];
        e->amb_frames--;
    }
    if (e->dir_frames > 0) {
        for (k = 0; k < 3; k++) {
            e->direct[k] += e->dir_delta[k];
            e->direct_from[k] += e->dir_delta[k + 3];
        }
        e->dir_frames--;
    }
    if (e->sky_frames > 0) {
        for (i = 0; i < e->nsky_rgb && i < 8; i++)
            for (k = 0; k < 3; k++)
                e->sky_rgb[i][k] += e->sky_delta[i][k];
        e->cloud_grey += e->cloud_grey_delta;
        e->sky_frames--;
    }
    /* Trail ribbons (batch 36, evidenced emitters).
     * Single trail 0x00435440 (dynamics kind != 0, called
     * from integrate 0x00435930 per settrail slot): shift
     * the 20 nodes down, fading each colour channel by
     * 0xdc/256, head node at the emitter world position
     * with size 7 and the caller colour (dropped by the
     * decompiler; white here, inference).  Twin trail
     * 0x004355a0 (bigship): two 10-node ribbons generated
     * behind the ship each frame, spacing from speed
     * capped at 45 (x2.2), head size ~80, grey head colour
     * randomised per ribbon; lateral offset shape is
     * inference from the basis-row arithmetic. */
    for (o = vm->objects; o; o = o->next) {
        int t;
        if (o->destroyed || o->ntrails == 0)
            continue;
        for (t = 0; t < o->ntrails && t < 2; t++) {
            double world[3];
            int n;
            vm_object_local_to_world(o, o->trail_offset[t],
                                     world);
            if (o->type && o->type->has_dynamics &&
                o->type->dyn.kind == DYN_BIGSHIP) {
                double sp = vm_object_speed(o);
                double right[3], grey;
                int i;
                if (sp > 45)
                    sp = 45;
                right[0] = o->forward[1] * o->up[2] -
                           o->forward[2] * o->up[1];
                right[1] = o->forward[2] * o->up[0] -
                           o->forward[0] * o->up[2];
                right[2] = o->forward[0] * o->up[1] -
                           o->forward[1] * o->up[0];
                vm->rand_state = (long)((unsigned)vm->rand_state *
                                                1103515245u +
                                        12345u);
                grey = 24 + ((vm->rand_state >> 16) & 0x1f);
                for (i = 0; i < 10; i++) {
                    double lat = (t == 0 ? 0.4 : -0.4) * 100.0;
                    for (k = 0; k < 3; k++)
                        o->trail_hist[t][i][k] =
                            world[k] + right[k] * lat -
                            o->forward[k] * sp * 2.2 * i;
                    o->trail_hist[t][i][1] += 1.2 * sp * i * 0.45;
                    o->trail_size[t][i] = 80.0 + i * 30.0;
                    o->trail_col[t][i] =
                        ((unsigned)(grey * (10 - i) / 10) << 16) |
                        ((unsigned)(grey * (10 - i) / 10) << 8) |
                        (unsigned)(grey * (10 - i) / 10);
                }
                o->trail_hist_n[t] = 10;
                vm->stats.trail_nodes++;
                continue;
            }
            n = o->trail_hist_n[t];
            memmove(&o->trail_hist[t][1], &o->trail_hist[t][0],
                    19 * sizeof o->trail_hist[t][0]);
            memmove(&o->trail_size[t][1], &o->trail_size[t][0],
                    19 * sizeof o->trail_size[t][0]);
            for (k = 19; k >= 1; k--) {
                unsigned c = o->trail_col[t][k - 1];
                o->trail_col[t][k] =
                    ((((c >> 16) & 0xff) * 0xdc >> 8) << 16) |
                    ((((c >> 8) & 0xff) * 0xdc >> 8) << 8) |
                    ((c & 0xff) * 0xdc >> 8);
            }
            for (k = 0; k < 3; k++)
                o->trail_hist[t][0][k] = world[k];
            o->trail_size[t][0] = 7.0;
            o->trail_col[t][0] = 0xffffffu;
            if (n < 20)
                o->trail_hist_n[t] = n + 1;
            vm->stats.trail_nodes++;
        }
    }
}

void vm_env_free(Vm *vm)
{
    free(vm->env.sky_texture);
    vm->env.sky_texture = NULL;
}
