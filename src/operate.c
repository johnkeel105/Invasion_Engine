/* operate.c — operate/oncollision callback dispatch
 * (batch 25, core buckets 0x441000/0x442000).
 *
 * Retail model recovered this batch: a fifth {name, handler}
 * table at 0x004cff30 (39 entries, NULL-terminated before the
 * .odl table at 0x004d0070) resolves both .odl `operate`
 * (handler 0x004074a0, type+0x3c) and `oncollision`
 * (0x004074f0, type+0x40) names to function pointers.  At
 * create/morph the pointers land in the body record:
 * +0xb0 operate (called per frame from the scene/grid update
 * 0x0040fcxx, children first, then the body; global-list
 * bodies likewise), +0xac oncollision (called from the
 * damage paths 0x0047ba30/0x0047afa0 when hitpoints go
 * strictly below 0, instead of the generic death explosion
 * + cleanup; the critical-group cleanup 0x0042ecc0 still
 * runs after it).  Body fields used here: +0 type index
 * (damage-stage advance is index+1 in the type database —
 * the d1/d2 types are defined consecutively), +0x9c stage/
 * burn counter, +0xa4 secondary counter, +0xb8 hitpoints.
 *
 * This file implements the bucket callbacks: the newburn*
 * and newbang* oncollision family, groundeffect operate,
 * and the chained operates they install (burning 0x004410c0,
 * bang smoke 0x00441050, burn smoke 0x00441c20).
 *
 * Batch 26 completes the table: every one of the 39 names
 * now dispatches (spin/update/blamp/bradar/bhelipad/
 * bshield/spinengines/PlaneEngine/dostaticsfx/
 * updatewithsfx/brocket/bflames/bcloak/bcloak2/
 * chimney smoke/sengine/mob4frame operates;
 * bombexplode/makefrags/makefragsdead/makefragsoil/
 * burnoil/ClearWaypoint oncollision/operate).  Child-part
 * operates (spin/spinengines/bradar/blamp on child/sibling
 * types) run through the type hierarchy with per-part
 * matrix state in the anim-node slots, since our children
 * are types, not bodies (named deviation).  Point lights
 * (blamp/brocket/bombexplode via adder 0x0040d3a0) land in
 * the VM 8-entry ring for the renderer.  sengine/bcloak/
 * bcloak2/mob4frame/chimney smoke have no shipped-data
 * usage; they dispatch anyway for completeness.
 * Module name is ours. */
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

static void set_name(char **dst, const char *name)
{
    free(*dst);
    *dst = name ? xstrdup(name) : NULL;
}

static long op_rand(Vm *vm)
{
    vm->rand_state = (long)((unsigned long)vm->rand_state *
                                1103515245ul + 12345ul);
    return (vm->rand_state >> 16) & 0x7fff;
}

/* Retail damage-stage advance: body type index + 1.  Our
 * registry interleaves child types, so advance to the next
 * top-level type (the d1/d2 damage types are top-level and
 * consecutive in shipped .odl). */
static VmType *next_stage_type(Vm *vm, VmObject *obj)
{
    int i;
    if (!vm->types || !obj->type)
        return NULL;
    for (i = 0; i < vm->types->ntypes; i++) {
        if (vm->types->types[i] == obj->type) {
            for (i++; i < vm->types->ntypes; i++)
                if (!vm->types->types[i]->parent)
                    return vm->types->types[i];
            return NULL;
        }
    }
    return NULL;
}

static void advance_stage(Vm *vm, VmObject *obj)
{
    VmType *next = next_stage_type(vm, obj);
    if (next) {
        obj->type = next;
        set_name(&obj->type_name, next->name);
    }
}

/* Sprite with velocity/growth set (retail sprite record
 * +0x90 velocity, +0x8c growth, +0xa4/+0xa8 colours; ours
 * carries one colour).  vm_spawn_sprite returns slot+1. */
static void spawn_sprite_vel(Vm *vm, int kind, long life,
                             const double pos[3],
                             const double vel[3], double size,
                             double growth, unsigned colour)
{
    int slot = vm_spawn_sprite(vm, kind, life, pos, size, colour);
    VmSprite *s;
    if (!slot)
        return;
    s = &vm->sprites[slot - 1];
    if (vel) {
        s->vel[0] = vel[0];
        s->vel[1] = vel[1];
        s->vel[2] = vel[2];
    }
    s->growth = growth;
}

/* The 500-unit sprite every newbang stage spawns
 * (0x0047d730(500), operate 0x00441fb0, not read). */
static void bang_sprite(Vm *vm, VmObject *obj)
{
    vm_spawn_sprite(vm, VM_SPRITE_GENERIC, 14, obj->pos, 500,
                    0x80ffffffu);
}

/* Smoke sprite sized from the type radius (retail
 * 0x0047d730(type radius * factor), velocity x/z in
 * {0,8} from the rand table, vy 24/16, growth ~1.07,
 * white) as in the newbang stage-1 bodies. */
static void bang_smoke_sprite(Vm *vm, VmObject *obj,
                              double factor, double vy)
{
    double vel[3];
    double radius = obj->type && obj->type->radius > 0
                        ? obj->type->radius : 200;
    vel[0] = (op_rand(vm) & 8) ? 8 : 0;
    vel[1] = vy;
    vel[2] = (op_rand(vm) & 8) ? 8 : 0;
    spawn_sprite_vel(vm, VM_SPRITE_SMOKE, 14, obj->pos, vel,
                     radius * factor, 1.07, 0x80ffffffu);
}

static void radar_message(Vm *vm)
{
    /* DAT_0054da64 = 150 (unmodelled global) and
     * phasemessage 94 for 200 frames (0x00465c50(94, 200),
     * register args recovered by objdump). */
    vm_present_phasemessage(vm, 94, 200);
}

/* ------------------------------------------------------------------ */
/* Oncollision callbacks (death, hp < 0).  Each returns 1:
 * the object is handled and must not be generically
 * destroyed by the caller. */

static int burn_common(Vm *vm, VmObject *obj, int advance,
                       int message, int single)
{
    double old_hp = obj->type ? obj->type->hitpoints : 100;
    vm_explode_object(vm, obj);
    if (advance)
        advance_stage(vm, obj);
    obj->hitpoints = single ? 20000 : old_hp;
    set_name(&obj->oncollision,
             single ? NULL : "newburn1single");
    set_name(&obj->operate, "burning");
    obj->operate_counter = single ? 36 : 40;
    if (message)
        radar_message(vm);
    return 1;
}

int vm_oncollision_death(Vm *vm, VmObject *obj)
{
    const char *name = obj->oncollision;
    if (!name || obj->hero)
        return 0;
    vm->stats.oncollision_calls++;

    /* newburn1 0x00441b70: explode, stage+1, hp = old type
     * hitpoints, next death is newburn1single, burning
     * operate for 40 frames. */
    if (strcmp(name, "newburn1") == 0)
        return burn_common(vm, obj, 1, 0, 0);
    /* newburn1rad 0x00441a50 / newburn1pic 0x00441af0:
     * as newburn1 plus child clear; rad also phasemessage
     * 94.  Child clear has no separate body here (children
     * are type hierarchy), so it is a no-op for us. */
    if (strcmp(name, "newburn1rad") == 0)
        return burn_common(vm, obj, 1, 1, 0);
    if (strcmp(name, "newburn1pic") == 0)
        return burn_common(vm, obj, 1, 0, 0);
    /* newburn1single 0x004419e0: explode, stage+1,
     * hp 20000, oncollision cleared, burning 36 frames. */
    if (strcmp(name, "newburn1single") == 0)
        return burn_common(vm, obj, 1, 0, 1);
    /* newburn1singlerad 0x004412d0: no stage advance. */
    if (strcmp(name, "newburn1singlerad") == 0)
        return burn_common(vm, obj, 0, 1, 1);
    /* newburn1singleradremove 0x00441340: as singlerad,
     * then unlink from grid/global list and clear the
     * hierarchy alive bits — our destroyed flag (the
     * burning operate is unreachable once unlinked, as in
     * retail). */
    if (strcmp(name, "newburn1singleradremove") == 0) {
        burn_common(vm, obj, 0, 1, 1);
        obj->destroyed = 1;
        obj->task = NULL;
        obj->task_state = 3;
        vm->stats.objects_destroyed++;
        return 1;
    }
    /* newbangandremove 0x004422e0: hp reset, operate
     * cleared, object sfx stopped (0x0048c690; our sound
     * sync retires loops of destroyed objects), explode,
     * grid remove. */
    if (strcmp(name, "newbangandremove") == 0) {
        obj->hitpoints = obj->type ? obj->type->hitpoints : 100;
        set_name(&obj->operate, NULL);
        vm_explode_object(vm, obj);
        obj->destroyed = 1;
        obj->task = NULL;
        obj->task_state = 3;
        vm->stats.objects_destroyed++;
        return 1;
    }
    /* newjustbang 0x004427b0: stage counter +0x9c.
     * 0: explode, stage type+1.  1: explode, smoke sprite,
     * burn-smoke operate (counter 100, counter2 20).
     * else: explode, destroyed bit (+0xca bit7).  Every
     * stage resets hp to the (old) type hitpoints and
     * spawns the 500 sprite. */
    if (strcmp(name, "newjustbang") == 0) {
        obj->hitpoints = obj->type ? obj->type->hitpoints : 100;
        set_name(&obj->operate, NULL);
        if (obj->operate_counter == 0) {
            vm_explode_object(vm, obj);
            advance_stage(vm, obj);
            obj->operate_counter = 1;
        } else if (obj->operate_counter == 1) {
            vm_explode_object(vm, obj);
            bang_smoke_sprite(vm, obj, 0.2, 16);
            set_name(&obj->operate, "burnsmoke");
            obj->operate_counter = 100;
            obj->operate_counter2 = 20;
        } else {
            vm_explode_object(vm, obj);
            obj->destroyed = 1;
            obj->task = NULL;
            obj->task_state = 3;
            vm->stats.objects_destroyed++;
        }
        bang_sprite(vm, obj);
        return 1;
    }
    /* newbang2stack 0x004420b0: 0: explode, bang-smoke
     * operate (0x00441050), stage type+1.  1: explode,
     * stage type+1, smoke sprite, burn-smoke operate
     * (100/20).  else: operate cleared. */
    if (strcmp(name, "newbang2stack") == 0) {
        obj->hitpoints = obj->type ? obj->type->hitpoints : 100;
        if (obj->operate_counter == 0) {
            vm_explode_object(vm, obj);
            set_name(&obj->operate, "bangsmoke");
            advance_stage(vm, obj);
            obj->operate_counter = 1;
        } else if (obj->operate_counter == 1) {
            vm_explode_object(vm, obj);
            advance_stage(vm, obj);
            bang_smoke_sprite(vm, obj, 0.2, 27);
            set_name(&obj->operate, "burnsmoke");
            obj->operate_counter = 100;
            obj->operate_counter2 = 20;
        } else {
            set_name(&obj->operate, NULL);
        }
        bang_sprite(vm, obj);
        return 1;
    }
    /* newbang2other 0x00442330: as stack without the
     * operates; final stage sets the destroyed bit. */
    if (strcmp(name, "newbang2other") == 0) {
        obj->hitpoints = obj->type ? obj->type->hitpoints : 100;
        set_name(&obj->operate, NULL);
        if (obj->operate_counter == 0) {
            vm_explode_object(vm, obj);
            advance_stage(vm, obj);
            obj->operate_counter = 1;
        } else if (obj->operate_counter == 1) {
            vm_explode_object(vm, obj);
            advance_stage(vm, obj);
            bang_smoke_sprite(vm, obj, 0.2, 16);
            obj->operate_counter = 2;
            obj->operate_counter2 = 20;
        } else {
            obj->destroyed = 1;
            obj->task = NULL;
            obj->task_state = 3;
            vm->stats.objects_destroyed++;
        }
        bang_sprite(vm, obj);
        return 1;
    }
    /* newbang2radar 0x00442580: phasemessage 94 every
     * stage.  0: explode, child type index +3 (child body
     * not modelled separately; no own advance).
     * 1: explode, stage type+1, smoke sprite (radius
     * *0.4), operate cleared, no 500 sprite.
     * else: operate cleared, destroyed bit. */
    if (strcmp(name, "newbang2radar") == 0) {
        obj->hitpoints = obj->type ? obj->type->hitpoints : 100;
        radar_message(vm);
        if (obj->operate_counter == 0) {
            vm_explode_object(vm, obj);
            obj->operate_counter = 1;
        } else if (obj->operate_counter == 1) {
            vm_explode_object(vm, obj);
            advance_stage(vm, obj);
            obj->operate_counter = 2;
            set_name(&obj->operate, NULL);
            bang_smoke_sprite(vm, obj, 0.4, 16);
        } else {
            set_name(&obj->operate, NULL);
            obj->destroyed = 1;
            obj->task = NULL;
            obj->task_state = 3;
            vm->stats.objects_destroyed++;
        }
        return 1;
    }
    /* bombexplode 0x00477c60: oncollision cleared, operate
     * becomes the delayed-detonation operate 0x00477b70,
     * counter = rand & 7 (batch 26).  The body stays alive
     * until the counter runs out in vm_operate_step. */
    if (strcmp(name, "bombexplode") == 0) {
        set_name(&obj->oncollision, NULL);
        set_name(&obj->operate, "bombexplode");
        obj->operate_counter = op_rand(vm) & 7;
        return 1;
    }
    /* makefrags 0x0047c780: death explosion (flash, wreck,
     * debris, ring, EXPLODE sfx — vm_explode_object, batch
     * 13).  Retail leaves the body for the critical-group
     * cleanup; ours destroys it here (deviation, same
     * visible outcome).  makefragsdead 0x0047c510 is
     * makefrags + cleanup 0x0042ecc0 explicitly. */
    if (strcmp(name, "makefrags") == 0 ||
        strcmp(name, "makefragsdead") == 0) {
        vm_explode_object(vm, obj);
        obj->destroyed = 1;
        obj->task = NULL;
        obj->task_state = 3;
        vm->stats.objects_destroyed++;
        return 1;
    }
    /* makefragsoil 0x0047c540 (gap function): one startwave
     * ring, scale 1.1 (0x0047c330 kind 3, life 28, colour
     * 0x90f0f0f0) at the body position — no fragments
     * despite the name.  Destroyed here as makefrags. */
    if (strcmp(name, "makefragsoil") == 0) {
        vm_startwave_ring(vm, obj->pos);
        obj->destroyed = 1;
        obj->task = NULL;
        obj->task_state = 3;
        vm->stats.objects_destroyed++;
        return 1;
    }
    /* ClearWaypoint 0x00495d70: clears the waypoint, then
     * retargets it via 0x00495da0 when 0x00430be0 returns
     * non-zero (gate unmodelled; retarget always runs,
     * batch 39). */
    if (strcmp(name, "ClearWaypoint") == 0) {
        vm_waypoint_retarget(vm, obj);
        vm_explode_object(vm, obj);
        obj->destroyed = 1;
        obj->task = NULL;
        obj->task_state = 3;
        vm->stats.objects_destroyed++;
        return 1;
    }
    /* sink1 0x004414a0 / sink2 0x00441510 (gap functions):
     * dynamics-body sink state — counter 420, operate and
     * oncollision cleared, random velocity, dead flag.
     * Also reached via set_operate "sink2" (oceanic
     * icebergs).  Sink rate is inference (dynamics
     * integration of the state was not read). */
    if (strcmp(name, "sink1") == 0 ||
        strcmp(name, "sink2") == 0) {
        obj->sink_mode = name[4] == '1' ? 1 : 2;
        obj->operate_counter = 420;
        set_name(&obj->operate, NULL);
        set_name(&obj->oncollision, NULL);
        obj->vel[0] = (op_rand(vm) / 32768.0 - 0.5) * 4;
        obj->vel[2] = (op_rand(vm) / 32768.0 - 0.5) * 4;
        return 1;
    }
    /* damageall 0x004419a0 (gap) via 0x00441960: morph
     * every hierarchy part to its next type (0x0047af20).
     * Our parts are not bodies, so the whole object
     * advances one stage instead — named deviation. */
    if (strcmp(name, "damageall") == 0) {
        double old_hp = obj->type ? obj->type->hitpoints : 100;
        vm_explode_object(vm, obj);
        advance_stage(vm, obj);
        obj->hitpoints = old_hp;
        set_name(&obj->operate,
                 obj->type ? obj->type->operate : NULL);
        set_name(&obj->oncollision,
                 obj->type ? obj->type->oncollision : NULL);
        obj->operate_counter = 0;
        obj->operate_counter2 = 0;
        return 1;
    }
    /* newsmoke1 0x00441bf0 (gap): pure setter — burn-smoke
     * operate, counter 40. */
    if (strcmp(name, "newsmoke1") == 0) {
        set_name(&obj->operate, "burnsmoke");
        obj->operate_counter = 40;
        obj->operate_counter2 = 0;
        return 1;
    }
    vm->stats.oncollision_calls--;
    return 0;
}

/* ------------------------------------------------------------------ */
/* Operate callbacks (per frame). */

static void operate_burning(Vm *vm, VmObject *obj)
{
    /* 0x004410c0 (gap function, not in census): smoke/fire
     * sprite at a random offset within 0.3*radius xz /
     * 1.2*radius y every frame (colour 0x80787878 life 14
     * every 4th frame, else a generic sprite), counter
     * +0x9c decrements and clears the operate at 0. */
    double pos[3], radius = obj->type && obj->type->radius > 0
                                ? obj->type->radius : 200;
    pos[0] = obj->pos[0] +
             ((op_rand(vm) / 32768.0) - 0.5) * 0.6 * radius;
    pos[1] = obj->pos[1] - (op_rand(vm) / 32768.0) * 1.2 * radius;
    pos[2] = obj->pos[2] +
             ((op_rand(vm) / 32768.0) - 0.5) * 0.6 * radius;
    if ((vm->framecount & 3) == 0)
        vm_spawn_sprite(vm, VM_SPRITE_SMOKE, 14, pos, radius,
                        0x80787878u);
    else
        vm_spawn_sprite(vm, VM_SPRITE_GENERIC, 14, pos, radius,
                        0x80787878u);
    if (--obj->operate_counter <= 0)
        set_name(&obj->operate, NULL);
}

static void operate_bangsmoke(Vm *vm, VmObject *obj)
{
    /* 0x00441050: every 8th frame a 250-unit sprite,
     * life 42, colour 0x80387878. */
    if ((vm->framecount & 7) == 0)
        vm_spawn_sprite(vm, VM_SPRITE_SMOKE, 42, obj->pos, 250,
                        0x80387878u);
}

static void operate_burnsmoke(Vm *vm, VmObject *obj)
{
    /* 0x00441c20: counter +0x9c decrements (operate
     * cleared at 0); while counter2 +0xa4 runs, a smoke
     * sprite every 2nd frame (size 64, vy 16, growth
     * 1.12, grey), else every 4th (size 128, vy 16,
     * growth 1.12); plus a size-64 sprite every 16th. */
    double vel[3] = { 0, 16, 0 };
    if (--obj->operate_counter <= 0)
        set_name(&obj->operate, NULL);
    if (obj->operate_counter2 > 0) {
        obj->operate_counter2--;
        if ((vm->framecount & 1) == 0) {
            vel[0] = (op_rand(vm) & 8) ? 8 : 0;
            vel[2] = (op_rand(vm) & 8) ? 8 : 0;
            spawn_sprite_vel(vm, VM_SPRITE_SMOKE, 14, obj->pos,
                             vel, 64, 1.12, 0x80a0a0a0u);
        }
    } else if ((vm->framecount & 3) == 0) {
        vel[0] = (op_rand(vm) & 8) ? 8 : 0;
        vel[2] = (op_rand(vm) & 8) ? 8 : 0;
        spawn_sprite_vel(vm, VM_SPRITE_SMOKE, 14, obj->pos, vel,
                         128, 1.12, 0x80ffffffu);
    }
    if ((vm->framecount & 15) == 0) {
        vel[0] = (op_rand(vm) & 8) ? 8 : 0;
        vel[1] = 10;
        vel[2] = (op_rand(vm) & 8) ? 8 : 0;
        spawn_sprite_vel(vm, VM_SPRITE_SMOKE, 14, obj->pos, vel,
                         64, 1.05, 0x80ffffffu);
    }
}

static void operate_groundeffect(Vm *vm, VmObject *obj)
{
    /* 0x00441750: helicopter ground wash.  Within 10000
     * xz of the camera and within 700 above the terrain,
     * spawn a 42-unit sprite (life 24, colour 0x80484848)
     * at a random point in the type bounds, velocity
     * outward xz at 10/frame and vy -1 (y negative-up:
     * downward).  Bounds lerp uses type bounds_min/max;
     * the retail basis transform of the offset is
     * approximated by the object forward/up basis. */
    double dx = obj->pos[0] - vm->camera.pos[0];
    double dz = obj->pos[2] - vm->camera.pos[2];
    double ground, local[3], pos[3], vel[3], len;
    /* Retail distance test is dx*dx + 2*dz (asm
     * 0x44176a), not dx*dx + dz*dz — evidenced quirk,
     * kept. */
    if (dx * dx + 2 * dz >= 100000000.0)
        return;
    ground = vm->terrain.loaded
                 ? vm_ground_height(vm, obj->pos[0], obj->pos[2])
                 : 0;
    if (obj->pos[1] <= ground - 700)
        return;
    if (obj->type && obj->type->has_bounds) {
        int i;
        for (i = 0; i < 3; i++) {
            double r = op_rand(vm) / 32768.0;
            local[i] = obj->type->bounds_min[i] * (1 - r) +
                       obj->type->bounds_max[i] * r;
        }
    } else {
        local[0] = local[2] = 0;
        local[1] = 0;
    }
    vm_object_local_to_world(obj, local, pos);
    len = sqrt(local[0] * local[0] + local[2] * local[2]);
    vel[0] = len > 0 ? local[0] / len * 10 : 0;
    vel[1] = -1;
    vel[2] = len > 0 ? local[2] / len * 10 : 0;
    spawn_sprite_vel(vm, VM_SPRITE_SMOKE, 24, pos, vel, 42, 1,
                     0x80484848u);
}

/* ------------------------------------------------------------------ */
/* Batch 26: remaining operate callbacks. */

void vm_add_point_light(Vm *vm, const double pos[3],
                            double r, double g, double b,
                            double range)
{
    VmPointLight *pl =
        &vm->point_lights[vm->point_light_next];
    pl->pos[0] = pos[0];
    pl->pos[1] = pos[1];
    pl->pos[2] = pos[2];
    pl->colour[0] = r;
    pl->colour[1] = g;
    pl->colour[2] = b;
    pl->range = range;
    pl->intensity = range > 0 ? 1.0 / (range * range) : 0;
    vm->point_light_next = (vm->point_light_next + 1) & 7;
    if (vm->npoint_lights < 8)
        vm->npoint_lights++;
    vm->stats.point_lights++;
}

static void cannon_world(VmObject *obj, int idx, double out[3])
{
    if (obj->type && obj->type->cannons > 0) {
        int n = obj->type->cannons < 16
                    ? obj->type->cannons : 16;
        vm_object_local_to_world(
            obj, obj->type->cannon_pos[idx % n], out);
    } else {
        out[0] = obj->pos[0];
        out[1] = obj->pos[1];
        out[2] = obj->pos[2];
    }
}

static double rand_centred(Vm *vm)
{
    /* Retail rand-float table 0..32768, centred by -16384
     * in the sprite velocity code. */
    return (double)op_rand(vm) - 16384.0;
}

static void norm3(double v[3])
{
    double len = sqrt(v[0] * v[0] + v[1] * v[1] +
                      v[2] * v[2]);
    if (len > 0) {
        v[0] /= len;
        v[1] /= len;
        v[2] /= len;
    }
}

/* Shear-rotate basis rows (right/up/forward) as retail
 * spin helpers 0x00446770/0x004467f0/0x00446870: each
 * nonzero parameter shears one row toward another,
 * renormalises, and rebuilds the third by cross product
 * — an exact rotation by atan(k) in that plane per call.
 * a: forward += a*up; b: forward += b*right;
 * c: up += c*right. */
static void shear_rotate(double m[12], double a, double b,
                         double c)
{
    int i;
    if (a != 0) {
        for (i = 0; i < 3; i++)
            m[6 + i] += a * m[3 + i];
        norm3(&m[6]);
        m[0] = m[4] * m[8] - m[5] * m[7];
        m[1] = m[5] * m[6] - m[3] * m[8];
        m[2] = m[3] * m[7] - m[4] * m[6];
    }
    if (b != 0) {
        for (i = 0; i < 3; i++)
            m[6 + i] += b * m[0 + i];
        norm3(&m[6]);
        m[3] = m[7] * m[2] - m[8] * m[1];
        m[4] = m[8] * m[0] - m[6] * m[2];
        m[5] = m[6] * m[1] - m[7] * m[0];
    }
    if (c != 0) {
        for (i = 0; i < 3; i++)
            m[3 + i] += c * m[0 + i];
        norm3(&m[3]);
        m[6] = m[1] * m[5] - m[2] * m[4];
        m[7] = m[2] * m[3] - m[0] * m[5];
        m[8] = m[0] * m[4] - m[1] * m[3];
    }
}

/* Per-part matrix state for child operates, in the
 * anim-node slots (renderer already honours them). */
static struct VmAnimNode *part_node(VmObject *obj,
                                    const VmType *part)
{
    int i;
    struct VmAnimNode *n;
    double pos[3] = { 0, 0, 0 };
    double fwd[3] = { 0, 0, 1 }, up[3] = { 0, 1, 0 };
    double right[3];
    for (i = 0; i < obj->n_anim_nodes; i++)
        if (obj->anim_nodes[i].part_type == part)
            return &obj->anim_nodes[i];
    if (obj->n_anim_nodes == obj->anim_nodes_cap) {
        int cap = obj->anim_nodes_cap
                      ? obj->anim_nodes_cap * 2 : 8;
        obj->anim_nodes = realloc(
            obj->anim_nodes,
            (size_t)cap * sizeof *obj->anim_nodes);
        obj->anim_nodes_cap = cap;
    }
    n = &obj->anim_nodes[obj->n_anim_nodes++];
    memset(n, 0, sizeof *n);
    n->part_type = part;
    if (part->has_position &&
        part->position.kind == VEC_ABSOLUTE)
        for (i = 0; i < 3; i++)
            pos[i] = part->position.v[i];
    if (part->has_forward)
        for (i = 0; i < 3; i++) {
            fwd[i] = part->forward[i];
            up[i] = part->up[i];
        }
    norm3(fwd);
    norm3(up);
    right[0] = up[1] * fwd[2] - up[2] * fwd[1];
    right[1] = up[2] * fwd[0] - up[0] * fwd[2];
    right[2] = up[0] * fwd[1] - up[1] * fwd[0];
    norm3(right);
    up[0] = fwd[1] * right[2] - fwd[2] * right[1];
    up[1] = fwd[2] * right[0] - fwd[0] * right[2];
    up[2] = fwd[0] * right[1] - fwd[1] * right[0];
    for (i = 0; i < 3; i++) {
        n->matrix[i] = right[i];
        n->matrix[3 + i] = up[i];
        n->matrix[6 + i] = fwd[i];
        n->matrix[9 + i] = pos[i];
    }
    memcpy(n->from, n->matrix, sizeof n->from);
    return n;
}

static void operate_spin_basis(double m[12],
                               const VmType *type)
{
    /* spin 0x004908c0 (gap function): operate vec is the
     * three shear parameters (type+0x6c/0x70/0x74). */
    if (type && type->has_operate_vec)
        shear_rotate(m, type->operate_vec[0],
                     type->operate_vec[1],
                     type->operate_vec[2]);
}

static void operate_object_spin(VmObject *obj)
{
    double m[12], right[3];
    int i;
    right[0] = obj->up[1] * obj->forward[2] -
               obj->up[2] * obj->forward[1];
    right[1] = obj->up[2] * obj->forward[0] -
               obj->up[0] * obj->forward[2];
    right[2] = obj->up[0] * obj->forward[1] -
               obj->up[1] * obj->forward[0];
    norm3(right);
    for (i = 0; i < 3; i++) {
        m[i] = right[i];
        m[3 + i] = obj->up[i];
        m[6 + i] = obj->forward[i];
        m[9 + i] = obj->pos[i];
    }
    operate_spin_basis(m, obj->type);
    for (i = 0; i < 3; i++) {
        obj->up[i] = m[3 + i];
        obj->forward[i] = m[6 + i];
    }
}

static void operate_blamp(Vm *vm, VmObject *obj,
                          const VmType *type,
                          const double offset[3])
{
    /* blamp 0x00445020: point light at the lamplight
     * record position (type+0x44; missing record is the
     * retail fatal "lamplight has not been in conjunction
     * with blamp"), colour/range from the record, via
     * adder 0x0040d3a0. */
    double local[3], pos[3];
    int i;
    if (!type || !type->has_lamp)
        return;
    for (i = 0; i < 3; i++)
        local[i] = type->lamp_pos[i] +
                   (offset ? offset[i] : 0);
    vm_object_local_to_world(obj, local, pos);
    vm_add_point_light(vm, pos, type->lamp_colour[0],
                    type->lamp_colour[1],
                    type->lamp_colour[2], type->lamp_range);
}

/* Child/sibling part operates: spin, spinengines, bradar,
 * blamp.  Retail runs these on hierarchy bodies; ours
 * walks the type tree (deviation: shared type state is
 * per-object via part nodes, but part hitpoints/tasks do
 * not exist). */
static void operate_parts(Vm *vm, VmObject *obj,
                          const VmType *type)
{
    const VmType *child;
    if (!type)
        return;
    for (child = type->first_child; child;
         child = child->next_sibling) {
        if (child->operate) {
            if (strcmp(child->operate, "spin") == 0) {
                vm->stats.operate_calls++;
                operate_spin_basis(
                    part_node(obj, child)->matrix, child);
            } else if (strcmp(child->operate,
                              "spinengines") == 0) {
                /* spinengines 0x004466b0: rows normalised,
                 * forward row scaled by 2 + 0.2*(frame&3)
                 * (diag(1,1,k) multiply) — engine glow
                 * stretch flicker. */
                struct VmAnimNode *n = part_node(obj, child);
                double k = 2.0 + 0.2 * (vm->framecount & 3);
                int i;
                vm->stats.operate_calls++;
                for (i = 0; i < 3; i++) {
                    n->matrix[i] = n->from[i];
                    n->matrix[3 + i] = n->from[3 + i];
                    n->matrix[6 + i] = n->from[6 + i] * k;
                }
            } else if (strcmp(child->operate, "bradar") == 0) {
                /* bradar 0x004456a0: dish basis sheared by
                 * -0.03 (forward += 0.03*right), hierarchy
                 * update; sfx loop via sound sync. */
                vm->stats.operate_calls++;
                shear_rotate(part_node(obj, child)->matrix,
                             0, 0.03, 0);
            } else if (strcmp(child->operate, "blamp") == 0) {
                double offset[3] = { 0, 0, 0 };
                vm->stats.operate_calls++;
                if (child->has_position &&
                    child->position.kind == VEC_ABSOLUTE) {
                    int i;
                    for (i = 0; i < 3; i++)
                        offset[i] = child->position.v[i];
                }
                operate_blamp(vm, obj, child, offset);
            }
        }
        operate_parts(vm, obj, child);
    }
}

static void operate_bhelipad(Vm *vm, VmObject *obj)
{
    /* bhelipad 0x004450b0: every 4th frame, four short
     * sprites (alloc 0x0047d600, life 3; position args
     * register-dropped, pad position here — inference),
     * then player-slot scan: within 500 the pad is
     * occupied; within 250 it claims the slot, refuels
     * (+0x380000, cap 0x7000000), repairs (+2 hp toward
     * type max) and rearms (secondary count +1 to 20;
     * slot-field mapping inference).  Camera-move and
     * claim-release arms simplified. */
    VmObject *o;
    int i;
    if ((vm->framecount & 3) != 0)
        return;
    for (i = 0; i < 4; i++)
        vm_spawn_sprite(vm, VM_SPRITE_GENERIC, 3, obj->pos,
                        100, 0x80ffffffu);
    for (o = vm->objects; o; o = o->next) {
        double dx, dy, dz, dist;
        if (o->destroyed ||
            !(o->hero || o->player_index >= 0))
            continue;
        dx = o->pos[0] - obj->pos[0];
        dy = o->pos[1] - obj->pos[1];
        dz = o->pos[2] - obj->pos[2];
        dist = sqrt(dx * dx + dy * dy + dz * dz);
        if (dist >= 500)
            continue;
        obj->operate_counter2 = 1;
        if (dist >= 250)
            continue;
        obj->operate_counter = o->id;
        if (!o->docked_to && o->dock_cooldown == 0) {
            int j;
            o->docked_to = obj;
            for (j = 0; j < 3; j++)
                o->dock_offset[j] = o->pos[j] - obj->pos[j];
        }
        if (o->fuel >= 0) {
            o->fuel += 0x380000;
            if (o->fuel > 0x7000000)
                o->fuel = 0x7000000;
        }
        if (o->type && o->hitpoints < o->type->hitpoints) {
            o->hitpoints += 2;
            if (o->hitpoints > o->type->hitpoints)
                o->hitpoints = o->type->hitpoints;
        }
        if (o->secondary_armed_with &&
            o->secondary_rounds < 20)
            o->secondary_rounds++;
    }
}

static void operate_plane_engine(Vm *vm, VmObject *obj)
{
    /* PlaneEngine 0x0043cb90: difficulty-indexed hp
     * thresholds (table 0x004b8e60 via
     * vm_difficulty_factor, batch 38).  Below factor*450:
     * dynamics kind 12 (other) detaches from its parent
     * (0x0043cac0, batch 40: reparent upward preserving
     * world position, flag 0x40 cleared — our flat
     * hierarchy keeps world pos on the body, so clearing
     * fixed_to/docked is the observable arm), kind 10
     * (cow) writes -80 x a global into its slot record
     * (unmodelled), then hp = -1.  Below factor*490:
     * counter++ and a size-45 grey smoke sprite (life
     * 42, 0x80787878) at the cannon position.  Batch 19
     * read this as generic low-health smoke; it is the
     * PlaneEngine operate. */
    double pos[3];
    if (obj->hitpoints < vm_difficulty_factor(vm) * 450) {
        if (obj->type && obj->type->has_dynamics &&
            obj->type->dyn.kind == DYN_OTHER) {
            free(obj->fixed_to);
            obj->fixed_to = NULL;
            obj->docked_to = NULL;
        }
        obj->hitpoints = -1;
        return;
    }
    if (obj->hitpoints < vm_difficulty_factor(vm) * 490) {
        obj->operate_counter++;
        cannon_world(obj, 0, pos);
        vm_spawn_sprite(vm, VM_SPRITE_SMOKE, 42, pos, 45,
                        0x80787878u);
        return;
    }
    obj->operate_counter = 0;
}

static void operate_bshield(Vm *vm, VmObject *obj)
{
    /* bshield 0x00440e80 (gap function): pulsing uniform
     * scale (target 0.8/1.0 toggling every 32 frames,
     * eased by 1/31 per call; retail globals shared by
     * all shields), yaw 1 degree per call, sfx via sound
     * sync.  Owner-death and texture-cycle arms not
     * modelled.  Renderer scales the sphere radius. */
    double target = ((vm->framecount >> 5) & 1) ? 1.0 : 0.8;
    double cur = obj->operate_scale > 0
                     ? obj->operate_scale : 1.0;
    double m[12], right[3];
    int i;
    cur += (target - cur) / 31.0;
    obj->operate_scale = cur;
    obj->operate_angle += 0.0174533;
    right[0] = obj->up[1] * obj->forward[2] -
               obj->up[2] * obj->forward[1];
    right[1] = obj->up[2] * obj->forward[0] -
               obj->up[0] * obj->forward[2];
    right[2] = obj->up[0] * obj->forward[1] -
               obj->up[1] * obj->forward[0];
    norm3(right);
    for (i = 0; i < 3; i++) {
        m[i] = right[i];
        m[3 + i] = obj->up[i];
        m[6 + i] = obj->forward[i];
        m[9 + i] = obj->pos[i];
    }
    shear_rotate(m, 0, 0.0174533, 0);
    for (i = 0; i < 3; i++) {
        obj->up[i] = m[3 + i];
        obj->forward[i] = m[6 + i];
    }
}

static void operate_brocket(Vm *vm, VmObject *obj)
{
    /* brocket 0x00444ce0: exhaust point light (colour
     * 700+rand*0.0032, 400, 250; range 8000) plus two
     * sprites at cannon positions.  Below 2000 altitude
     * (pos y > -2000): size 280, life 42, 0x80cccccc,
     * velocity random xz normalised x152, vy -80.  Above:
     * size 400, 0x80ddddcc, velocity mostly downward
     * (vy 250000 pre-normalise) x288. */
    double pos[3];
    int i;
    cannon_world(obj, 0, pos);
    vm_add_point_light(vm, pos,
                    700 + (double)op_rand(vm) * 0.0032,
                    400, 250, 8000);
    for (i = 0; i < 2; i++) {
        double vel[3];
        cannon_world(obj, i, pos);
        if (obj->pos[1] > -2000) {
            vel[0] = rand_centred(vm);
            vel[1] = -1;
            vel[2] = rand_centred(vm);
            norm3(vel);
            vel[0] *= 152;
            vel[1] = -80;
            vel[2] *= 152;
            spawn_sprite_vel(vm, VM_SPRITE_SMOKE, 42, pos,
                             vel, 280, 1, 0x80ccccccu);
        } else {
            vel[0] = rand_centred(vm);
            vel[1] = 250000;
            vel[2] = rand_centred(vm);
            norm3(vel);
            vel[0] *= 288;
            vel[1] *= 288;
            vel[2] *= 288;
            spawn_sprite_vel(vm, VM_SPRITE_SMOKE, 14, pos,
                             vel, 400, 1, 0x80ddddccu);
        }
    }
}

static void operate_bflames(Vm *vm, VmObject *obj)
{
    /* bflames 0x00479890: counter +0x9c rises to 400;
     * spawn interval counter +0xa0 resets to
     * (400-counter)/80, so flames accelerate.  Sprite
     * size 50 at the cannon position, 0x80ccccaa,
     * velocity random xz / vy -14000 normalised x22. */
    double pos[3], vel[3];
    if (obj->operate_counter < 400)
        obj->operate_counter++;
    if (--obj->operate_counter2 >= 0)
        return;
    obj->operate_counter2 =
        (400 - obj->operate_counter) / 80;
    cannon_world(obj, 0, pos);
    vel[0] = rand_centred(vm);
    vel[1] = -14000;
    vel[2] = rand_centred(vm);
    norm3(vel);
    vel[0] *= 22;
    vel[1] *= 22;
    vel[2] *= 22;
    spawn_sprite_vel(vm, VM_SPRITE_SMOKE, 14, pos, vel, 50,
                     1, 0x80ccccaaU);
}

static void operate_burnoil(Vm *vm, VmObject *obj)
{
    /* burnoil 0x0047c560: timed oil fire.  Init counter
     * 300+(rand&31), gate (rand+1)&15.  Above 50: odd
     * frames a sprite of size counter/2, 0x80ddddcc,
     * velocity xz x180 / vy x150 after normalising
     * (rand, -130000, rand); counter decrements.  Below
     * 50 retail stops decrementing (evidenced quirk):
     * size-160 sprites, life 64, 0x80cccccc, vy -20, on
     * odd-or-multiple-of-8 counters; counter 0 ends at
     * -1.  Tail call is dostaticsfx (sound sync). */
    double vel[3];
    if (obj->operate_counter2 == 0) {
        obj->operate_counter = 300 + (op_rand(vm) & 31);
        obj->operate_counter2 = (op_rand(vm) + 1) & 15;
    }
    if (obj->operate_counter < 50) {
        long c = obj->operate_counter;
        if (((c & 1) && c != 0) || (c & 7) == 0) {
            vel[0] = rand_centred(vm);
            vel[1] = -2000;
            vel[2] = rand_centred(vm);
            norm3(vel);
            vel[1] = -20;
            spawn_sprite_vel(vm, VM_SPRITE_SMOKE, 64,
                             obj->pos, vel, 160, 1,
                             0x80ccccccu);
        }
        if (obj->operate_counter == 0)
            obj->operate_counter = -1;
        return;
    }
    if (obj->operate_counter & 1) {
        vel[0] = rand_centred(vm);
        vel[1] = -130000;
        vel[2] = rand_centred(vm);
        norm3(vel);
        vel[0] *= 180;
        vel[1] *= 150;
        vel[2] *= 180;
        spawn_sprite_vel(vm, VM_SPRITE_SMOKE, 14, obj->pos,
                         vel, obj->operate_counter / 2.0, 1,
                         0x80ddddccu);
    }
    obj->operate_counter--;
}

static void operate_bombexplode(Vm *vm, VmObject *obj)
{
    /* Delayed detonation 0x00477b70 (installed by
     * bombexplode oncollision): counter decrements while
     * nonzero; at 0 it detonates — size-220 sprite, six
     * debris projectiles (weapon 23, approximated by the
     * explosion debris here), point light (350,10,10,
     * range 8000) 100 above the body, makefrags, cleanup. */
    double pos[3];
    if (obj->operate_counter != 0) {
        obj->operate_counter--;
        return;
    }
    vm_spawn_sprite(vm, VM_SPRITE_GENERIC, 14, obj->pos, 220,
                    0x80ffffffu);
    pos[0] = obj->pos[0];
    pos[1] = obj->pos[1] - 100;
    pos[2] = obj->pos[2];
    vm_add_point_light(vm, pos, 350, 10, 10, 8000);
    vm_explode_object(vm, obj);
    obj->destroyed = 1;
    obj->task = NULL;
    obj->task_state = 3;
    vm->stats.objects_destroyed++;
}

void vm_operate_step(Vm *vm)
{
    VmObject *o;
    /* Point lights are rebuilt per frame (retail ring is
     * rewritten by the operate pass each frame). */
    vm->npoint_lights = 0;
    vm->point_light_next = 0;
    for (o = vm->objects; o; o = o->next) {
        if (o->destroyed || o->dying)
            continue;
        if (o->sink_mode) {
            /* Sinking state (sink1/sink2): descend
             * (y negative-up) for the 420-frame counter,
             * then retire.  Rate inference. */
            o->pos[1] += 5;
            o->pos[0] += o->vel[0];
            o->pos[2] += o->vel[2];
            if (--o->operate_counter <= 0) {
                o->sink_mode = 0;
                o->destroyed = 1;
                o->task = NULL;
                o->task_state = 3;
                vm->stats.objects_destroyed++;
            }
            continue;
        }
        /* Child-part operates run regardless of the root
         * operate name (retail hierarchy bodies). */
        operate_parts(vm, o, o->type);
        if (!o->operate)
            continue;
        if (strcmp(o->operate, "sink1") == 0 ||
            strcmp(o->operate, "sink2") == 0) {
            vm->stats.operate_calls++;
            o->sink_mode = o->operate[4] == '1' ? 1 : 2;
            o->operate_counter = 420;
            set_name(&o->operate, NULL);
            set_name(&o->oncollision, NULL);
            continue;
        }
        if (strcmp(o->operate, "newsmoke1") == 0) {
            vm->stats.operate_calls++;
            set_name(&o->operate, "burnsmoke");
            o->operate_counter = 40;
            o->operate_counter2 = 0;
            continue;
        }
        if (strcmp(o->operate, "burning") == 0) {
            vm->stats.operate_calls++;
            operate_burning(vm, o);
        } else if (strcmp(o->operate, "bangsmoke") == 0) {
            vm->stats.operate_calls++;
            operate_bangsmoke(vm, o);
        } else if (strcmp(o->operate, "burnsmoke") == 0) {
            vm->stats.operate_calls++;
            operate_burnsmoke(vm, o);
        } else if (strcmp(o->operate, "groundeffect") == 0) {
            vm->stats.operate_calls++;
            operate_groundeffect(vm, o);
        } else if (strcmp(o->operate, "spin") == 0) {
            vm->stats.operate_calls++;
            operate_object_spin(o);
        } else if (strcmp(o->operate, "update") == 0 ||
                   strcmp(o->operate, "updatewithsfx") == 0 ||
                   strcmp(o->operate, "dostaticsfx") == 0) {
            /* update 0x0040d910 / updatewithsfx 0x0040da20:
             * propagate parent matrix/pos to hierarchy
             * children (plus sfx play every 4th frame for
             * updatewithsfx/dostaticsfx 0x00440e50).  Our
             * renderer recomputes child transforms rigidly
             * every frame and sound sync runs the loops
             * keyed off these names, so dispatch is the
             * state change; names must survive for sound. */
            vm->stats.operate_calls++;
        } else if (strcmp(o->operate, "blamp") == 0) {
            vm->stats.operate_calls++;
            operate_blamp(vm, o, o->type, NULL);
        } else if (strcmp(o->operate, "bradar") == 0) {
            /* Root bradar: shear own basis as the part
             * form does. */
            double m[12], right[3];
            int i;
            vm->stats.operate_calls++;
            right[0] = o->up[1] * o->forward[2] -
                       o->up[2] * o->forward[1];
            right[1] = o->up[2] * o->forward[0] -
                       o->up[0] * o->forward[2];
            right[2] = o->up[0] * o->forward[1] -
                       o->up[1] * o->forward[0];
            norm3(right);
            for (i = 0; i < 3; i++) {
                m[i] = right[i];
                m[3 + i] = o->up[i];
                m[6 + i] = o->forward[i];
                m[9 + i] = o->pos[i];
            }
            shear_rotate(m, 0, 0.03, 0);
            for (i = 0; i < 3; i++) {
                o->up[i] = m[3 + i];
                o->forward[i] = m[6 + i];
            }
        } else if (strcmp(o->operate, "bhelipad") == 0) {
            vm->stats.operate_calls++;
            operate_bhelipad(vm, o);
        } else if (strcmp(o->operate, "PlaneEngine") == 0) {
            vm->stats.operate_calls++;
            operate_plane_engine(vm, o);
        } else if (strcmp(o->operate, "bshield") == 0) {
            vm->stats.operate_calls++;
            operate_bshield(vm, o);
        } else if (strcmp(o->operate, "brocket") == 0) {
            vm->stats.operate_calls++;
            operate_brocket(vm, o);
        } else if (strcmp(o->operate, "bflames") == 0) {
            vm->stats.operate_calls++;
            operate_bflames(vm, o);
        } else if (strcmp(o->operate, "burnoil") == 0) {
            vm->stats.operate_calls++;
            operate_burnoil(vm, o);
        } else if (strcmp(o->operate, "bombexplode") == 0) {
            vm->stats.operate_calls++;
            operate_bombexplode(vm, o);
        } else if (strcmp(o->operate, "chimney smoke") == 0) {
            /* chimney smoke 0x00440fe0: every 4th frame a
             * size-72 sprite, life 42, 0x8038a838.  No
             * shipped-data usage. */
            vm->stats.operate_calls++;
            if ((vm->framecount & 3) == 0)
                vm_spawn_sprite(vm, VM_SPRITE_SMOKE, 42,
                                o->pos, 72, 0x8038a838u);
        } else if (strcmp(o->operate, "sengine") == 0) {
            /* sengine 0x004415f0 (gap): speed-driven grey
             * glow colour with sine flicker; operate vec
             * coefficients.  No shipped-data usage. */
            double d2 = o->vel[0] * o->vel[0] +
                        o->vel[2] * o->vel[2];
            double v, a = 0, b = 0, c = 0;
            long n;
            vm->stats.operate_calls++;
            if (d2 > 2000)
                d2 = 2000;
            if (o->type && o->type->has_operate_vec) {
                a = o->type->operate_vec[0];
                b = o->type->operate_vec[1];
                c = o->type->operate_vec[2];
            }
            o->operate_angle += a * d2 * 3.490658e-6;
            v = b * d2 + 5.0 * sin(o->operate_angle) + 28.0;
            if (v > 28.0)
                v = 28.0;
            n = (long)(c * v) >> 1;
            if (n < 32)
                n = 32;
            if (n > 255)
                n = 255;
            o->colour[0] = o->colour[1] = o->colour[2] =
                (double)n;
            o->has_colour = 1;
        } else if (strcmp(o->operate, "bcloak") == 0 ||
                   strcmp(o->operate, "bcloak2") == 0) {
            /* bcloak 0x00445560 (gap) / bcloak2 0x00445600:
             * fade counter to 0x100 (bcloak +1 every 8th
             * frame, bcloak2 +8 per call), grey colour =
             * counter, operate self-clears past 0xff.
             * No shipped-data usage. */
            long grey;
            vm->stats.operate_calls++;
            if (o->operate[6] == '2')
                o->operate_counter += 8;
            else if ((vm->framecount & 7) == 7)
                o->operate_counter++;
            grey = o->operate_counter & 0xff;
            o->colour[0] = o->colour[1] = o->colour[2] =
                (double)grey;
            o->has_colour = 1;
            if (o->operate_counter > 0xff)
                set_name(&o->operate, NULL);
        } else if (strcmp(o->operate, "mob4frame") == 0) {
            /* mob4frame 0x00440db0 (gap): 4-frame model
             * cycle; frame duration from the type record
             * (unmodelled, 4 here — inference).  No
             * shipped-data usage. */
            vm->stats.operate_calls++;
            if (--o->operate_counter2 < 0) {
                o->operate_counter2 = 4;
                o->operate_counter =
                    (o->operate_counter + 1) & 3;
            }
        }
        /* All 39 table names now dispatch. */
    }
}
