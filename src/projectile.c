/* projectile.c — projectile spawn, flight, collision, damage.
 *
 * Retail anchors (docs/PROJECTILES.md): weapon table 0x004ce040
 * (26 hardcoded entries, stride 0x2c, patched at load from the
 * weapon types by 0x00499520, name lookup 0x004995e0); fire
 * 0x00446070 (main) / 0x00446410 (secondary); spawn 0x0047bda0
 * into a 40-slot body pool (init 0x00477880); per-frame update
 * 0x00479380 calling the weapon behaviour/hit/expire functions
 * in table slots +0x20/+0x24/+0x28; collision search 0x0047b900
 * over the spatial grid, per-body test 0x0047afa0; damage is
 * the weapon type hitpoints subtracted from the victim
 * (death strictly below 0, as in 0x0047ba30).
 *
 * Simplifications, named: retail collision is point-in-model-box
 * per frame; ours is a swept segment against a sphere of the
 * type radius (inferred, see docs) so a 360/frame laser cannot
 * tunnel through a fighter.  Batch 13 adds the effects and
 * sprite pools, hit sparks, bomb/shell spark spawners,
 * satellite splash, death explosions and the reflect /
 * invulnerable / hierarchy damage rules (docs/CORE.md).
 * Module name is ours.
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

static double vlen(const double v[3])
{
    return sqrt(v[0] * v[0] + v[1] * v[1] + v[2] * v[2]);
}

/* Deterministic rand for effects (retail rand()): LCG on
 * vm->rand_state, returns 0..32767. */
static long fx_rand(Vm *vm)
{
    vm->rand_state = (long)((unsigned long)vm->rand_state *
                                1103515245ul + 12345ul);
    return (vm->rand_state >> 16) & 0x7fff;
}

/* ------------------------------------------------------------------ */
/* Effects pool (48) and sprite pool (200), batch 13.
 * Retail: effects init 0x0047c040, update 0x0047ce30
 * (life--, kind switch); sprites 0x0047d730/0x0047d890.
 * Purely visual. */

int vm_spawn_effect(Vm *vm, int kind, long life,
                    const double pos[3], const double vel[3],
                    double scale, unsigned colour)
{
    int i, slot = -1;
    VmEffect *e;
    for (i = 0; i < VM_EFFECT_POOL; i++) {
        int idx = (vm->effect_next + i) % VM_EFFECT_POOL;
        if (!vm->effects[idx].active) {
            slot = idx;
            break;
        }
    }
    if (slot < 0)
        return 0;
    vm->effect_next = (slot + 1) % VM_EFFECT_POOL;
    e = &vm->effects[slot];
    memset(e, 0, sizeof *e);
    e->active = 1;
    e->kind = kind;
    e->life = life;
    for (i = 0; i < 3; i++) {
        e->pos[i] = pos[i];
        e->vel[i] = vel ? vel[i] : 0;
    }
    e->scale = scale;
    e->colour = colour;
    vm->stats.effects_spawned++;
    return 1;
}

int vm_spawn_sprite(Vm *vm, int kind, long life,
                    const double pos[3], double size,
                    unsigned colour)
{
    int i, slot = -1;
    VmSprite *s;
    for (i = 0; i < VM_SPRITE_POOL; i++) {
        int idx = (vm->sprite_next + i) % VM_SPRITE_POOL;
        if (!vm->sprites[idx].active) {
            slot = idx;
            break;
        }
    }
    if (slot < 0)
        return 0;
    vm->sprite_next = (slot + 1) % VM_SPRITE_POOL;
    s = &vm->sprites[slot];
    memset(s, 0, sizeof *s);
    s->active = 1;
    s->kind = kind;
    s->life = life < 0 ? -life : life;
    s->life_init = s->life;
    s->growth = 1;
    for (i = 0; i < 3; i++)
        s->pos[i] = pos[i];
    s->size = size;
    s->colour = colour;
    vm->stats.sprites_spawned++;
    return slot + 1; /* batch 25: caller may set vel/growth */
}

void vm_update_effects(Vm *vm)
{
    int i, j;
    for (i = 0; i < VM_EFFECT_POOL; i++) {
        VmEffect *e = &vm->effects[i];
        if (!e->active)
            continue;
        if (--e->life <= 0) {
            e->active = 0;
            continue;
        }
        switch (e->kind) {
        case 0: case 6: case 1: case 2:
            /* Ballistic debris/fireball; kind 1 leaves a
             * smoke sprite each frame (0x0047ce30). */
            if (e->kind == 1)
                vm_spawn_sprite(vm, 1, 14, e->pos, 128,
                                0x30303030u);
            for (j = 0; j < 3; j++)
                e->pos[j] += e->vel[j];
            if (e->kind == 2)
                e->vel[1] += vm->gravity;
            else
                /* Debris integrate 0x00478ae0: vertical
                 * velocity eases toward terminal 400 at
                 * 7%/frame (y negative-up). */
                e->vel[1] += (400.0 - e->vel[1]) * 0.07;
            break;
        case 7: case 8:
            if (e->kind == 8)
                vm_spawn_sprite(vm, 1, 14, e->pos, 220,
                                0x80a87070u);
            for (j = 0; j < 3; j++)
                e->pos[j] += e->vel[j];
            e->scale *= 0.9;
            break;
        default:
            /* 3 ring, 4/5 wreck, 9 flash: static, fade only. */
            break;
        }
    }
    for (i = 0; i < VM_SPRITE_POOL; i++) {
        VmSprite *s = &vm->sprites[i];
        int j;
        if (!s->active)
            continue;
        if (--s->life <= 0) {
            s->active = 0;
            continue;
        }
        for (j = 0; j < 3; j++)
            s->pos[j] += s->vel[j];
        if (s->growth != 0 && s->growth != 1)
            s->size *= s->growth;
        s->rot += s->rot_rate;
    }
}

/* Startwave ring 0x0047c330: kind 3, life 28, scale 1.2,
 * y clamped to terrain-100.  Wavetype is never read at
 * execute in retail (types 0..3 identical). */
void vm_startwave_ring(Vm *vm, const double pos[3])
{
    double p[3] = { pos[0], pos[1], pos[2] };
    if (vm->terrain.loaded) {
        double ground = vm_ground_height(vm, p[0], p[2]);
        if (p[1] > ground - 100)
            p[1] = ground - 100;
    }
    vm_spawn_effect(vm, 3, 28, p, NULL, 1.2, 0x90f0f0f0u);
}

/* Death explosion 0x0047c780 (batch 13): ring when big,
 * flash kind 9 life 32, wreck kind 4 (life 72) or 5
 * (life 80, big airborne), 5-6 debris kinds cycling
 * 2/0/1 with random velocities, EXPLODE1/2 sfx event.
 * Scale is model radius * 0.6 in retail; ours uses the
 * type radius.  Visual only — no damage radius. */
void vm_explode_object(Vm *vm, VmObject *obj)
{
    double scale = (obj->type && obj->type->radius > 0
                        ? obj->type->radius : 200) * 0.6;
    double ground = vm->terrain.loaded
        ? vm_ground_height(vm, obj->pos[0], obj->pos[2]) : 0;
    double vy_base = obj->pos[1] <= ground - 70 ? -48 : -96;
    int big = scale > 250;
    int count, i;
    vm->stats.explosions++;
    if (big)
        vm_startwave_ring(vm, obj->pos);
    vm_spawn_effect(vm, 9, 32, obj->pos, NULL, 1.08,
                    scale <= 200 ? 0x80c03030u : 0x80e0e0e0u);
    {
        int airborne_big = scale > 600 && vy_base == -96 &&
                           !obj->hero;
        vm_spawn_effect(vm, airborne_big ? 5 : 4,
                        airborne_big ? 80 : 72, obj->pos,
                        obj->vel, scale, 0x80808080u);
        if (!airborne_big)
            vm_spawn_sprite(vm, 1, 10, obj->pos,
                            400 + 3 * scale / 0.6, 0xc0808080u);
    }
    vm_present_event(vm, PRES_DOSOUND, 0, 0,
                     (fx_rand(vm) & 1) ? "EXPLODE2" : "EXPLODE1",
                     obj->label, obj->pos);
    count = scale < 270 ? 5 : 6;
    for (i = 0; i < count; i++) {
        int idx = i + (scale < 270 ? 1 : 0);
        int kind = idx == 0 ? 2 : (idx % 2 == 0 ? 0 : 1);
        double vel[3], pos[3], dir[3], len;
        int j;
        vel[0] = (fx_rand(vm) % 0x60) - 48;
        vel[1] = (fx_rand(vm) % 0x60) + vy_base;
        vel[2] = (fx_rand(vm) % 0x60) - 48;
        for (j = 0; j < 3; j++)
            dir[j] = fx_rand(vm) - 16384;
        len = vlen(dir);
        for (j = 0; j < 3; j++)
            pos[j] = obj->pos[j] +
                     (len > 0 ? dir[j] / len * scale : 0);
        if (pos[1] > -10)
            pos[1] = -10;
        if (!vm_spawn_effect(vm, kind, 64 + (fx_rand(vm) & 0xf),
                             pos, vel, scale, 0x80808080u))
            break;
    }
}

static int spawn_internal(Vm *vm, VmObject *shooter,
                          const char *name,
                          const double *pos_override,
                          const double dir_in[3],
                          VmObject *target, int secondary)
{
    VmType *weapon = name && vm->types
                         ? vm_types_find(vm->types, name) : NULL;
    /* Fallbacks when the armed name has no weapon type in the
     * registry: a light-laser-shaped shot (inference).  Retail
     * is fatal here ("weapon %s not found", 0x00499520). */
    double speed = 360, lifetime = 50, damage = 12;
    double dir[3], dist;
    int i, slot = -1;
    VmProjectile *p;

    if (weapon && weapon->has_dynamics) {
        if (weapon->dyn.max_vel > 0)
            speed = weapon->dyn.max_vel;
        if (weapon->dyn.min_vel > 0)
            lifetime = weapon->dyn.min_vel; /* range = frames */
    }
    if (weapon && weapon->hitpoints > 0)
        damage = weapon->hitpoints;

    /* Retail pool search: round-robin from the last slot, first
     * record with lifetime 0, at most 40 probes (0x0047bda0). */
    for (i = 0; i < VM_PROJECTILE_POOL; i++) {
        int idx = (vm->projectile_next + i) % VM_PROJECTILE_POOL;
        if (!vm->projectiles[idx].active) {
            slot = idx;
            break;
        }
    }
    if (slot < 0)
        return 0;
    vm->projectile_next = (slot + 1) % VM_PROJECTILE_POOL;
    p = &vm->projectiles[slot];

    for (i = 0; i < 3; i++)
        dir[i] = dir_in[i];
    dist = vlen(dir);
    if (dist < 1) {
        /* Point blank: fire along the body forward.  Forward y
         * is up; position y is negative-up. */
        dir[0] = shooter ? shooter->forward[0] : 0;
        dir[1] = shooter ? -shooter->forward[1] : 1;
        dir[2] = shooter ? shooter->forward[2] : 0;
        dist = vlen(dir);
        if (dist < 1) {
            dir[0] = 0; dir[1] = 0; dir[2] = 1;
            dist = 1;
        }
    }
    memset(p, 0, sizeof *p);
    p->active = 1;
    for (i = 0; i < 3; i++)
        p->vel[i] = dir[i] / dist * speed;
    /* Spawn at the cannon offset, cycling per shot (retail
     * fire 0x00446070 transforms type+0x44/+0x4c cannon
     * positions through the body basis 0x00412860).  Types
     * without authored cannons spawn at the centre. */
    if (pos_override) {
        for (i = 0; i < 3; i++)
            p->pos[i] = pos_override[i];
    } else {
        int nc = 0;
        const double *off = NULL;
        if (shooter && shooter->type) {
            if (secondary && shooter->type->secondary_cannons > 0) {
                nc = shooter->type->secondary_cannons;
                off = shooter->type->secondary_cannon_pos
                          [shooter->secondary_cannon_index %
                           (nc < 16 ? nc : 16)];
                shooter->secondary_cannon_index++;
            } else if (!secondary && shooter->type->cannons > 0) {
                nc = shooter->type->cannons;
                off = shooter->type->cannon_pos
                          [shooter->cannon_index %
                           (nc < 16 ? nc : 16)];
                shooter->cannon_index++;
            }
        }
        if (off)
            vm_object_local_to_world(shooter, off, p->pos);
        else
            for (i = 0; i < 3; i++)
                p->pos[i] = shooter ? shooter->pos[i] : 0;
    }
    p->lifetime = (long)lifetime;
    p->damage = damage;
    p->weapon = weapon;
    p->shooter = shooter;
    p->target = target;
    p->side = shooter ? vm_object_side(shooter) : 0;
    p->secondary = secondary;
    vm->stats.projectiles_spawned++;
    return 1;
}

int vm_spawn_projectile_dir(Vm *vm, VmObject *shooter,
                            const double dir_in[3],
                            VmObject *target, int secondary)
{
    const char *name = secondary ? shooter->secondary_armed_with
                                 : shooter->armed_with;
    return spawn_internal(vm, shooter, name, NULL, dir_in,
                          target, secondary);
}

int vm_spawn_projectile_weapon(Vm *vm, VmObject *shooter,
                               const char *weapon_name,
                               const double pos[3],
                               const double dir[3],
                               VmObject *target)
{
    return spawn_internal(vm, shooter, weapon_name, pos, dir,
                          target, 1);
}

int vm_spawn_projectile(Vm *vm, VmObject *shooter,
                        VmObject *target, int secondary)
{
    double dir[3];
    int i;
    if (!target)
        return 0;
    for (i = 0; i < 3; i++)
        dir[i] = target->pos[i] - shooter->pos[i];
    return vm_spawn_projectile_dir(vm, shooter, dir, target,
                                   secondary);
}

/* Swept segment vs sphere: does the segment a->b pass within
 * radius of centre?  Returns the segment parameter of closest
 * approach, or -1. */
static double segment_sphere(const double a[3], const double b[3],
                             const double centre[3], double radius)
{
    double ab[3], ac[3], t, d2;
    int i;
    for (i = 0; i < 3; i++) {
        ab[i] = b[i] - a[i];
        ac[i] = centre[i] - a[i];
    }
    t = ab[0] * ab[0] + ab[1] * ab[1] + ab[2] * ab[2];
    t = t > 0 ? (ac[0] * ab[0] + ac[1] * ab[1] +
                 ac[2] * ab[2]) / t : 0;
    if (t < 0)
        t = 0;
    if (t > 1)
        t = 1;
    d2 = 0;
    for (i = 0; i < 3; i++) {
        double d = a[i] + ab[i] * t - centre[i];
        d2 += d * d;
    }
    return d2 <= radius * radius ? t : -1;
}

/* Swept segment vs an object's effective collision boxes
 * (batch 8): endpoints are transformed into model space and
 * slab-tested against each box expanded by 8 (retail table
 * size field).  Retail tests the endpoint only; the sweep is
 * the named deviation that stops 360/frame lasers tunnelling.
 * Returns segment parameter of entry, or -1. */
static double segment_object_boxes(const double a[3],
                                   const double b[3],
                                   const VmObject *o)
{
    IanBox boxes[32];
    int n, bi, i;
    double axis[3][3], la[3], lb[3], best = -1;
    if (!o->type || !o->type->has_model)
        return -1;
    n = ian_effective_boxes(&o->type->model, boxes, 32);
    if (n > 32)
        n = 32;
    for (i = 0; i < 3; i++) {
        double unit[3] = { 0, 0, 0 }, world[3];
        unit[i] = 1;
        vm_object_local_to_world(o, unit, world);
        axis[i][0] = world[0] - o->pos[0];
        axis[i][1] = world[1] - o->pos[1];
        axis[i][2] = world[2] - o->pos[2];
    }
    for (i = 0; i < 3; i++) {
        la[i] = (a[0] - o->pos[0]) * axis[i][0] +
                (a[1] - o->pos[1]) * axis[i][1] +
                (a[2] - o->pos[2]) * axis[i][2];
        lb[i] = (b[0] - o->pos[0]) * axis[i][0] +
                (b[1] - o->pos[1]) * axis[i][1] +
                (b[2] - o->pos[2]) * axis[i][2];
    }
    for (bi = 0; bi < n; bi++) {
        double t0 = 0, t1 = 1;
        int ok = 1;
        for (i = 0; i < 3 && ok; i++) {
            double lo = boxes[bi].min[i] - 8;
            double hi = boxes[bi].max[i] + 8;
            double d = lb[i] - la[i];
            if (d > -1e-12 && d < 1e-12) {
                if (la[i] < lo || la[i] > hi)
                    ok = 0;
            } else {
                double ta = (lo - la[i]) / d;
                double tb = (hi - la[i]) / d;
                if (ta > tb) {
                    double tmp = ta; ta = tb; tb = tmp;
                }
                if (ta > t0) t0 = ta;
                if (tb < t1) t1 = tb;
                if (t0 > t1)
                    ok = 0;
            }
        }
        if (ok && (best < 0 || t0 < best))
            best = t0;
    }
    return best;
}

/* Hit sparks 0x00479ae0: 3 kind-7 effects, life 10,
 * vel 120*normalised(rand).  Variants (batch 13):
 * PLASMA BOLT 4 sparks twice + sprite; ROCKET 2 sparks +
 * ring; SATLASER sparks twice + ring + sprite. */
static void hit_sparks(Vm *vm, const double pos[3], int sets)
{
    int s, i, j;
    for (s = 0; s < sets; s++)
        for (i = 0; i < 3; i++) {
            double vel[3], len;
            for (j = 0; j < 3; j++)
                vel[j] = fx_rand(vm) - 16383;
            len = vlen(vel);
            for (j = 0; j < 3; j++)
                vel[j] = len > 0 ? vel[j] / len * 120 : 0;
            vm_spawn_effect(vm, 7, 10, pos, vel, 64,
                            0x80808080u);
        }
}

static const char *weapon_name_of(const VmProjectile *p)
{
    return p->weapon && p->weapon->name ? p->weapon->name : "";
}

/* Bomb/shell explode 0x00477ca0/0x00477d80 (hit and
 * expire): sprite, 6 SPARK3/SPARK4 projectiles (bomb in
 * an upward cone, shell all-random), light/explosion.
 * Splash damage is the spark projectiles; no radius. */
static void bomb_explode(Vm *vm, VmProjectile *p, int shell)
{
    int i, j;
    vm_spawn_sprite(vm, 0, 14, p->pos, 220, 0xc0808080u);
    for (i = 0; i < 6; i++) {
        double dir[3];
        dir[0] = fx_rand(vm) - 16384;
        dir[1] = shell ? fx_rand(vm) - 16384 : -250;
        dir[2] = fx_rand(vm) - 16384;
        vm_spawn_projectile_weapon(vm, p->shooter,
                                   shell ? "SPARK4" : "SPARK3",
                                   p->pos, dir, NULL);
    }
    for (j = 0; j < 3; j++)
        (void)j;
    {
        double pos[3] = { p->pos[0], p->pos[1] - 100, p->pos[2] };
        vm_spawn_effect(vm, 9, 32, pos, NULL, 1.08,
                        0x80e0e0e0u);
    }
    vm->stats.explosions++;
    vm_present_event(vm, PRES_DOSOUND, 0, 0, "EXPLODE2",
                     NULL, p->pos);
}

/* Satellite splash 0x00479510: victims within 2001 XZ get
 * a SATLASER2 spawned above them pointing down, max 7.
 * DESIGNATOR hit 0x00479750 calls it. */
static void satellite_splash(Vm *vm, VmProjectile *p)
{
    VmObject *o;
    int spawned = 0;
    double down[3] = { 0, 1, 0 };
    for (o = vm->objects; o && spawned < 7; o = o->next) {
        double dx, dz, pos[3];
        if (o->destroyed || o->inert || o->invulnerable)
            continue;
        dx = o->pos[0] - p->pos[0];
        dz = o->pos[2] - p->pos[2];
        if (dx * dx + dz * dz >= 2001.0 * 2001.0)
            continue;
        pos[0] = o->pos[0];
        pos[1] = spawned * 260 - 7500;
        pos[2] = o->pos[2];
        if (vm_spawn_projectile_weapon(vm, NULL, "SATLASER2",
                                       pos, down, o))
            spawned++;
    }
}

static void projectile_hit_effects(Vm *vm, VmProjectile *p)
{
    const char *name = weapon_name_of(p);
    if (strcmp(name, "BOMB1") == 0) {
        bomb_explode(vm, p, 0);
    } else if (strcmp(name, "BIG SHELL") == 0) {
        bomb_explode(vm, p, 1);
    } else if (strcmp(name, "DESIGNATOR") == 0) {
        satellite_splash(vm, p);
        hit_sparks(vm, p->pos, 1);
    } else if (strcmp(name, "PLASMA BOLT 4") == 0) {
        hit_sparks(vm, p->pos, 2);
        vm_spawn_sprite(vm, 1, 14, p->pos, 128, 0xc0808080u);
    } else if (strcmp(name, "ROCKET 2") == 0) {
        hit_sparks(vm, p->pos, 1);
        vm_spawn_effect(vm, 3, 20, p->pos, NULL, 1.2,
                        0x90f0f0f0u);
    } else if (strcmp(name, "SATLASER") == 0 ||
               strcmp(name, "SATLASER2") == 0) {
        hit_sparks(vm, p->pos, 2);
        vm_spawn_effect(vm, 3, 20, p->pos, NULL, 1.2,
                        0x90f0f0f0u);
        vm_spawn_sprite(vm, 1, 14, p->pos, 128, 0xc0808080u);
    } else {
        hit_sparks(vm, p->pos, 1);
    }
    /* Hit flash sprite + EXPLODE2 at the victim
     * (0x0047afa0 order). */
    vm_spawn_sprite(vm, 1, -14, p->pos, 120, 0x40707070u);
    vm_present_event(vm, PRES_DOSOUND, 0, 0, "EXPLODE2",
                     NULL, p->pos);
}

static int projectile_collide(Vm *vm, VmProjectile *p,
                              const double from[3])
{
    VmObject *o, *best = NULL;
    double best_t = 2;
    for (o = vm->objects; o; o = o->next) {
        double radius, t;
        if (o == p->shooter || o->destroyed || o->inert ||
            o->no_collision)
            continue;
        /* Retail 0x0047afa0: same side short (+200) never hits;
         * pool/effect bodies carry flag 0x80 and are skipped —
         * here that is the weapon group. */
        if (p->side && vm_object_side(o) == p->side)
            continue;
        if (o->type && o->type->group &&
            strcmp(o->type->group, "weapon") == 0)
            continue;
        radius = o->type && o->type->radius > 0
                     ? o->type->radius : 200;
        /* Broad phase: retail type+0x94 radius (now the real
         * model radius).  Narrow phase: effective collision
         * boxes when the type has a model; sphere fallback
         * for model-less types (synthetic tests). */
        t = segment_sphere(from, p->pos, o->pos, radius + 8);
        if (t >= 0 && o->type && o->type->has_model)
            t = segment_object_boxes(from, p->pos, o);
        if (t >= 0 && t < best_t) {
            best_t = t;
            best = o;
        }
    }
    if (!best)
        return 0;
    if (p->net_visual) {
        /* Peer shot replica: effects only, the shooter's
         * simulation claims damage to the owner. */
        vm->stats.projectiles_hit++;
        projectile_hit_effects(vm, p);
        return 1;
    }
    if (vm->damage_hook &&
        vm->damage_hook(vm, best, p->shooter, p->damage,
                        vm->damage_ctx)) {
        vm->stats.projectiles_hit++;
        projectile_hit_effects(vm, p);
        return 1;
    }
    vm->stats.projectiles_hit++;
    projectile_hit_effects(vm, p);
    /* Damage rules 0x0047afa0 (batches 13/15): invulnerable
     * 0x100 registers the hit, no damage.  Reflect 0x2000
     * and the team gate run only for player-owned shots
     * (retail side < 0x20 with owner task): team gate
     * (batch 15) — if shooter-owner body flags 0x600 are
     * set and owner/victim type sides match, the hit
     * registers but no HP is subtracted and reflect does
     * not trigger.  Reflect sends damage to the shooter.
     * Hierarchy tail: fixed_to child also damages master
     * unless mirror bit set.  Morph (batch 15): a body
     * killed by projectile collision with a nextdestroy
     * type swaps to that type at full HP instead of
     * unlinking (scripted damage never morphs). */
    if ((vm->cheats & VM_CHEAT_INVUN) && best->hero) {
        /* INVUN cheat: retail zeroes projectile damage
         * when the victim is the player body. */
    } else if (!best->invulnerable) {
        int player_owned = p->shooter &&
            (p->shooter->hero || p->shooter->player_index >= 0);
        /* Gate compares type sides (retail type+0x60 both),
         * not the body side short collision overrides. */
        int team_gated = player_owned && p->shooter->team_gate &&
            p->shooter->type && best->type &&
            p->shooter->type->group && best->type->group &&
            strcmp(p->shooter->type->group,
                   best->type->group) == 0;
        if (team_gated) {
            /* hit registered above; no damage/reflect */
        } else if (player_owned && best->reflect) {
            p->shooter->hitpoints -= p->damage;
            vm->stats.damage_events++;
            if (p->shooter->hitpoints < 0 &&
                !p->shooter->destroyed)
                vm_destroy_object(vm, p->shooter);
        } else {
            VmType *next = NULL;
            if (best->type && best->type->next_destroy &&
                best->hitpoints - p->damage < 0 && vm->types)
                next = vm_types_find(vm->types,
                                     best->type->next_destroy);
            if (next) {
                /* Morph tail 0x0047afa0 (batch 21): cleanup
                 * clears the alive bit and it is NOT restored
                 * — the wreck is dead-flagged (not counted,
                 * not targeted, no second score), though
                 * further hits can morph it again.  HP
                 * restored is the OLD type's max. */
                double old_hp = best->type->hitpoints;
                best->hitpoints -= p->damage;
                vm->stats.damage_events++;
                if (!best->hero && !best->morphed_dead)
                    vm_explode_object(vm, best);
                best->type = next;
                free(best->type_name);
                best->type_name = xstrdup(next->name);
                /* Retail morph tail copies the new type's
                 * operate/oncollision into the body
                 * (+0x3c -> +0xb0, +0x40 -> +0xac). */
                free(best->operate);
                best->operate = next->operate
                                    ? xstrdup(next->operate) : NULL;
                free(best->oncollision);
                best->oncollision = next->oncollision
                                        ? xstrdup(next->oncollision)
                                        : NULL;
                best->hitpoints = old_hp;
                best->morphed_dead = 1;
                vm->stats.morphs++;
            } else if (vm_damage_object(vm, best, p->damage)) {
                vm->stats.projectile_kills++;
            }
        }
        if (best->fixed_to && !best->mirror) {
            VmObject *master = vm_find_label(vm, best->fixed_to);
            if (master && master != best && !master->destroyed &&
                !master->invulnerable &&
                vm_damage_object(vm, master, p->damage))
                vm->stats.projectile_kills++;
        }
    }
    return 1;
}

void vm_update_projectiles(Vm *vm)
{
    int i;
    for (i = 0; i < VM_PROJECTILE_POOL; i++) {
        VmProjectile *p = &vm->projectiles[i];
        double from[3];
        int j;
        if (!p->active)
            continue;
        p->age++;

        /* Weapon behaviour slot (table +0x20): the common case
         * (laser/plasma/rocket/guided) checks terrain and, on
         * ground contact, sets lifetime 1 and snaps to just
         * above the ground (e.g. 0x00478580).  Guided missile
         * (0x004790f0) additionally steers after 11 frames. */
        if (p->weapon && p->weapon->name &&
            strcmp(p->weapon->name, "GUIDED MISSILE") == 0 &&
            p->age > 11 && p->target && !p->target->destroyed) {
            double dir[3], dist, speed = vlen(p->vel);
            for (j = 0; j < 3; j++)
                dir[j] = p->target->pos[j] - p->pos[j];
            dist = vlen(dir);
            if (dist > 1 && speed > 0) {
                /* Turn-rate limit is inference; retail rotates
                 * the body by pitch/yaw inputs. */
                for (j = 0; j < 3; j++)
                    p->vel[j] += (dir[j] / dist * speed -
                                  p->vel[j]) * 0.2;
                dist = vlen(p->vel);
                for (j = 0; j < 3; j++)
                    p->vel[j] *= speed / dist;
            }
        }
        /* Per-weapon behaviour slot (batch 27, table at
         * 0x004ce040 resolved through ILT thunks): trail
         * point lights via adder 0x0040d3a0, ground snap
         * offsets, debris/smoke spawns.  Generic weapons
         * keep the common terrain check (0x00478580). */
        {
            const char *wn = weapon_name_of(p);
            double ground = vm->terrain.loaded
                ? vm_ground_height(vm, p->pos[0], p->pos[2])
                : 1e18;
            int grounded = p->pos[1] > ground;
            if (strcmp(wn, "PLASMA BOLT 2") == 0 ||
                strcmp(wn, "SPARK1") == 0) {
                /* 0x00478050 */
                p->spin += 0.41887903;
                if (grounded) {
                    p->pos[1] = ground - 10;
                    p->lifetime = 1;
                    vm_add_point_light(vm, p->pos, 400, 550,
                                       150, 5000);
                } else
                    vm_add_point_light(vm, p->pos, 80, 400,
                                       350, 4000);
            } else if (strcmp(wn, "PLASMA BOLT 3") == 0) {
                /* 0x00478400 */
                p->spin += 0.10471976;
                if (grounded) {
                    p->pos[1] = ground - 10;
                    p->lifetime = 1;
                    vm_add_point_light(vm, p->pos, 200, 250,
                                       550, 5000);
                } else
                    vm_add_point_light(vm, p->pos, 60, 60,
                                       550, 4000);
            } else if (strcmp(wn, "SATLASER") == 0) {
                /* 0x00478110 + debris spawner 0x00478190:
                 * retail spawns a 48-pool effect body, life
                 * 7, random direction * 36; ours is an
                 * effect record (kind 6) + trail light. */
                if (grounded) {
                    p->pos[1] = ground - 10;
                    p->lifetime = 1;
                    vm_add_point_light(vm, p->pos, 400, 550,
                                       550, 13500);
                } else {
                    double dir[3], len;
                    int j;
                    vm_add_point_light(vm, p->pos, 200, 200,
                                       400, 6000);
                    for (j = 0; j < 3; j++)
                        dir[j] = fx_rand(vm) - 16383;
                    len = vlen(dir);
                    if (len > 0)
                        for (j = 0; j < 3; j++)
                            dir[j] = dir[j] / len * 36;
                    vm_spawn_effect(vm, 6, 7, p->pos, dir,
                                    1.0, 0x80808080u);
                }
            } else if (strcmp(wn, "SATLASER2") == 0) {
                /* 0x00478370 */
                if (grounded) {
                    p->pos[1] = ground - 30;
                    vm_spawn_sprite(vm, 0, 14, p->pos, 400,
                                    0xc0808080u);
                    p->lifetime = 1;
                    vm_add_point_light(vm, p->pos, 400, 500,
                                       550, 5000);
                }
            } else if (strcmp(wn, "GREEN ENERGY LASER") == 0) {
                /* 0x00478a20 */
                if (grounded) {
                    p->pos[1] = ground - 10;
                    vm_spawn_sprite(vm, 0, 14, p->pos, 100,
                                    0x80687868u);
                    p->lifetime = 1;
                    vm_add_point_light(vm, p->pos, 100, 250,
                                       50, 3000);
                } else
                    vm_add_point_light(vm, p->pos, 100, 500,
                                       100, 6000);
            } else if (strcmp(wn, "BIG SHELL") == 0 ||
                       strcmp(wn, "SUN") == 0) {
                /* 0x00478d00 + smoke spawner 0x00478b70:
                 * ground explosion; else fading trail light
                 * (25-age)*190 range for age<24 and two
                 * smoke sprites (size 100/72, life 18) for
                 * the first 3 frames.  Retail smoke vel is
                 * random-normalised*8 - forward*0.16 approx;
                 * ours uses -vel*0.16 (inference). */
                if (grounded) {
                    p->pos[1] = ground - 32;
                    p->lifetime = 1;
                    vm_spawn_sprite(vm, 0, 14, p->pos, 400,
                                    0xc0ffffffu);
                    vm_add_point_light(vm, p->pos, 400, 400,
                                       400, 8000);
                } else {
                    if (p->age < 24)
                        vm_add_point_light(
                            vm, p->pos, 256, 128, 128,
                            (25 - p->age) * 190.0);
                    if (p->age < 3) {
                        int slot, j;
                        slot = vm_spawn_sprite(
                            vm, 1, 18, p->pos, 100,
                            0x80eeeeeeu);
                        if (slot > 0)
                            for (j = 0; j < 3; j++)
                                vm->sprites[slot - 1].vel[j] =
                                    -p->vel[j] * 0.16;
                        slot = vm_spawn_sprite(
                            vm, 1, 18, p->pos, 72,
                            0x80eeeeeeu);
                        if (slot > 0)
                            for (j = 0; j < 3; j++)
                                vm->sprites[slot - 1].vel[j] =
                                    -p->vel[j] * 0.16;
                    }
                }
            } else if (grounded) {
                p->lifetime = 1;
            }
            if (grounded)
                vm->stats.projectiles_terrain++;
        }

        /* Retail order: behaviour, lifetime--, expire below 1
         * without moving; otherwise move, then collide. */
        if (--p->lifetime < 1) {
            /* Expire 0x004794b0: one sprite size 128;
             * bomb/shell expire explodes (hit=expire). */
            const char *name = weapon_name_of(p);
            if (strcmp(name, "BOMB1") == 0)
                bomb_explode(vm, p, 0);
            else if (strcmp(name, "BIG SHELL") == 0)
                bomb_explode(vm, p, 1);
            else
                vm_spawn_sprite(vm, 1, 14, p->pos, 128,
                                0xc0808080u);
            p->active = 0;
            vm->stats.projectiles_expired++;
            continue;
        }
        for (j = 0; j < 3; j++) {
            from[j] = p->pos[j];
            p->pos[j] += p->vel[j];
        }
        if (projectile_collide(vm, p, from))
            p->active = 0;
    }
}
