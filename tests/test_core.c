/* test_core.c — batch 13 core-depth synthetic tests:
 * attack steering/fire geometry, ENERGY-only range gate,
 * player auto-aim gate, effects/sprite pools, death
 * explosion, bomb spark spawner, damage rules (invulnerable,
 * reflect, no_collision, hierarchy), explode vs kill,
 * volatile splash, power_up, dock, bepod/rope state,
 * animate blocking, pitch/yaw/roll/throttle, input core.
 * All synthetic; no retail data. */
#include "asc.h"
#include "demo.h"
#include "fileio.h"
#include "input.h"
#include "snapshot.h"
#include "vm.h"

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

static int failures;
#define CHECK(cond, msg) do { \
    if (!(cond)) { \
        printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, msg); \
        failures++; \
    } \
} while (0)

static const char *ODL_TEXT =
    "type \"fighter\"\n"
    "  group \"aliens\"\n"
    "  hitpoints 30\n"
    "  dynamics \"alien\"\n"
    "    mass 115\n"
    "    max altitude 9000\n"
    "    max vel 80\n"
    "    pitch acc 2.2\n"
    "    yaw acc 1.6\n"
    "    roll acc 3.5\n"
    "    linear drag 40%\n"
    "    angular drag 40%\n"
    "  cannons\n"
    "    pos 0 0 33\n"
    "type \"hero1\"\n"
    "  group \"human\"\n"
    "  hitpoints 200\n"
    "  dynamics \"helicopter\"\n"
    "    mass 200\n"
    "    max vel 80\n"
    "    linear acc 5\n"
    "  cannons\n"
    "    pos 0 0 33\n"
    "type \"turret\"\n"
    "  group \"human\"\n"
    "  subgroup \"gun\"\n"
    "  hitpoints 120\n"
    "  dynamics \"gun\"\n"
    "    mass 100\n"
    "    pitch acc 5.6\n"
    "    yaw acc 8\n"
    "  cannons\n"
    "    pos 0 0 33\n"
    "type \"crate\"\n"
    "  group \"human\"\n"
    "  hitpoints 50\n"
    "type \"PURPLE LASER\"\n"
    "  group \"weapon\"\n"
    "  hitpoints 12\n"
    "  dynamics \"weapon\"\n"
    "    max vel 360\n"
    "    range 50\n"
    "    Fire Angle 8\n"
    "type \"GREEN LASER\"\n"
    "  group \"weapon\"\n"
    "  hitpoints 32\n"
    "  dynamics \"weapon\"\n"
    "    max vel 360\n"
    "    range 50\n"
    "    Fire Angle 8\n"
    "type \"ENERGY 1\"\n"
    "  group \"weapon\"\n"
    "  hitpoints 10\n"
    "  dynamics \"weapon\"\n"
    "    max vel 100\n"
    "    range 10\n"
    "    Fire Angle 8\n"
    "type \"BOMB1\"\n"
    "  group \"weapon\"\n"
    "  hitpoints 20\n"
    "  dynamics \"weapon\"\n"
    "    max vel 60\n"
    "    range 30\n"
    "type \"stack\"\n"
    "  group \"aliens\"\n"
    "  hitpoints 10\n"
    "  nextdestroy \"stackd\"\n"
    "type \"stackd\"\n"
    "  group \"aliens\"\n"
    "  hitpoints 10\n"
    "type \"gearcraft\"\n"
    "  group \"human\"\n"
    "  hitpoints 100\n"
    "  child \"gear\"\n"
    "    position 10 0 0\n"
    "  sibling \"door\"\n"
    "    position -10 0 0\n"
    "parent\n"
    "  animate\n"
    "    \"gear\" position 10 -100 0\n"
    "    wait\n"
    "    \"door\" position -10 -50 0\n"
    "    end\n"
    "type \"trackcraft\"\n"
    "  group \"human\"\n"
    "  hitpoints 100\n"
    "parent\n"
    "  animatemodel\n"
    "    \"crate\"\n"
    "    \"stack\"\n"
    "    end\n"
    "type \"PLASMA BOLT 2\"\n"
    "  group \"weapon\"\n"
    "  hitpoints 16\n"
    "  dynamics \"weapon\"\n"
    "    max vel 180\n"
    "    range 50\n"
    "type \"BIG SHELL\"\n"
    "  group \"weapon\"\n"
    "  hitpoints 20\n"
    "  dynamics \"weapon\"\n"
    "    max vel 180\n"
    "    range 50\n"
    "type \"SPARK3\"\n"
    "  group \"weapon\"\n"
    "  hitpoints 10\n"
    "  dynamics \"weapon\"\n"
    "    max vel 120\n"
    "    range 40\n"
    "type \"TRACER SHOT 1\"\n"
    "  group \"weapon\"\n"
    "  hitpoints 10\n"
    "  dynamics \"weapon\"\n"
    "    max vel 180\n"
    "    range 50\n"
    /* batch 25 operate/oncollision stages: damage types
     * are consecutive top-level types, as shipped. */
    "type \"building\"\n"
    "  group \"human\"\n"
    "  hitpoints 50\n"
    "  oncollision \"newburn1\"\n"
    "type \"buildingd1\"\n"
    "  group \"human\"\n"
    "type \"buildingd2\"\n"
    "  group \"human\"\n"
    "type \"radar25\"\n"
    "  group \"human\"\n"
    "  hitpoints 50\n"
    "  oncollision \"newburn1rad\"\n"
    "type \"radar25d1\"\n"
    "  group \"human\"\n"
    "type \"bang25\"\n"
    "  group \"human\"\n"
    "  hitpoints 50\n"
    "  oncollision \"newjustbang\"\n"
    "type \"bang25d1\"\n"
    "  group \"human\"\n"
    "type \"bang25d2\"\n"
    "  group \"human\"\n"
    "type \"stack25\"\n"
    "  group \"human\"\n"
    "  hitpoints 50\n"
    "  oncollision \"newbang2stack\"\n"
    "type \"stack25d1\"\n"
    "  group \"human\"\n"
    "type \"stack25d2\"\n"
    "  group \"human\"\n"
    "type \"washer\"\n"
    "  group \"human\"\n"
    "  hitpoints 50\n"
    "  operate \"groundeffect\"\n"
    "type \"berg\"\n"
    "  group \"human\"\n"
    "  hitpoints 50\n"
    "  oncollision \"sink2\"\n"
    "type \"mystery\"\n"
    "  group \"human\"\n"
    "  hitpoints 50\n"
    "  oncollision \"bombexplode\"\n"
    /* batch 26 operate remainder. */
    "type \"rotorcraft\"\n"
    "  group \"human\"\n"
    "  hitpoints 100\n"
    "  operate \"update\"\n"
    "  child \"rotor\"\n"
    "    position 0 -10 0\n"
    "    operate \"spin\" 0 0.7 0\n"
    "  sibling \"dish26\"\n"
    "    position 0 0 10\n"
    "    operate \"bradar\"\n"
    "  sibling \"engine26\"\n"
    "    position 5 0 0\n"
    "    operate \"spinengines\"\n"
    "parent\n"
    "type \"lamp26\"\n"
    "  group \"human\"\n"
    "  hitpoints 30\n"
    "  operate \"blamp\"\n"
    "  lamplight 0 -100 0 250 100 50 1200\n"
    "type \"pad26\"\n"
    "  group \"human\"\n"
    "  hitpoints 100\n"
    "  operate \"bhelipad\"\n"
    "type \"eng26\"\n"
    "  group \"human\"\n"
    "  hitpoints 500\n"
    "  operate \"PlaneEngine\"\n"
    "  cannons\n"
    "    pos 0 90 0\n"
    "type \"shield26\"\n"
    "  group \"human\"\n"
    "  hitpoints 100\n"
    "  operate \"bshield\"\n"
    "  hemisphere rad=800 width=9 height=9 repeat=5 5\n"
    "type \"rocket26\"\n"
    "  group \"human\"\n"
    "  hitpoints 100\n"
    "  operate \"brocket\"\n"
    "  cannons\n"
    "    pos -10 0 0\n"
    "    pos 10 0 0\n"
    "type \"flames26\"\n"
    "  group \"human\"\n"
    "  hitpoints 100\n"
    "  operate \"bflames\"\n"
    "  cannons\n"
    "    pos 0 0 0\n"
    "type \"oil26\"\n"
    "  group \"human\"\n"
    "  hitpoints 100\n"
    "  operate \"burnoil\"\n"
    "type \"frag26\"\n"
    "  group \"human\"\n"
    "  hitpoints 50\n"
    "  oncollision \"makefrags\"\n"
    "type \"soil26\"\n"
    "  group \"human\"\n"
    "  hitpoints 50\n"
    "  oncollision \"makefragsoil\"\n"
    "type \"wp26\"\n"
    "  group \"human\"\n"
    "  hitpoints 50\n"
    "  oncollision \"ClearWaypoint\"\n"
    "type \"cloak26\"\n"
    "  group \"human\"\n"
    "  hitpoints 50\n"
    "  operate \"bcloak2\"\n"
    "type \"mob26\"\n"
    "  group \"human\"\n"
    "  hitpoints 50\n"
    "  operate \"mob4frame\"\n"
    "type \"seng26\"\n"
    "  group \"human\"\n"
    "  hitpoints 50\n"
    "  operate \"sengine\" 1 1 1\n"
    /* batch 34 death state. */
    "type \"flame34\"\n"
    "  group \"aliens\"\n"
    "  hitpoints 10\n"
    "  flameout 5\n"
    "type \"sink34\"\n"
    "  group \"aliens\"\n"
    "  hitpoints 10\n"
    "  sinkout1\n"
    /* batch 35 SMART weapon. */
    "type \"SATLASER2\"\n"
    "  group \"weapon\"\n"
    "  hitpoints 20\n"
    "  dynamics \"weapon\"\n"
    "    max vel 100\n"
    "    range 30\n"
    /* batch 39 texture flags / polyline. */
    "type \"tex39\"\n"
    "  group \"human\"\n"
    "  texture \"x\\y.ppm\" transparent alphabright low nomipmap\n"
    "type \"line39\"\n"
    "  group \"human\"\n"
    "  polyline 10 20 30\n"
    "type \"pu39\"\n"
    "  group \"human\"\n"
    "  subgroup \"powerup\"\n"
    "  hitpoints 50\n";

typedef struct {
    VmTypes types;
    VmKeepAlive keep;
    AscResult odl;
    char *odl_buf;
    Vm vm;
    AscResult mdl;
    char *mdl_buf;
} Fixture;

static void fixture_init(Fixture *f)
{
    AscReader r;
    memset(f, 0, sizeof *f);
    f->odl_buf = malloc(strlen(ODL_TEXT) + 1);
    strcpy(f->odl_buf, ODL_TEXT);
    asc_reader_init(&r, f->odl_buf, "synthetic.odl");
    asc_result_init(&f->odl);
    if (!asc_parse_odl(&r, &f->odl)) {
        printf("FAIL odl parse: %s\n", r.error);
        failures++;
    }
    if (!vm_types_load(&f->types, &f->odl, NULL, &f->keep)) {
        printf("FAIL types: %s\n", f->types.error);
        failures++;
    }
    vm_init(&f->vm, &f->types);
    f->vm.drag_coeff = 0.01;
}

static void fixture_run(Fixture *f, const char *text)
{
    AscReader r;
    f->mdl_buf = malloc(strlen(text) + 1);
    strcpy(f->mdl_buf, text);
    asc_reader_init(&r, f->mdl_buf, "synthetic.mdl");
    asc_result_init(&f->mdl);
    if (!asc_parse_mdl(&r, &f->mdl)) {
        printf("FAIL mdl parse: %s\n", r.error);
        failures++;
        return;
    }
    if (!vm_compile_mdl(&f->vm, &f->mdl)) {
        printf("FAIL mdl compile: %s\n", f->vm.error);
        failures++;
    }
}

static void fixture_free(Fixture *f)
{
    vm_free(&f->vm);
    asc_result_free(&f->mdl);
    free(f->mdl_buf);
    vm_types_free(&f->types);
    vm_keepalive_free(&f->keep);
    asc_result_free(&f->odl);
    free(f->odl_buf);
}

static int active_effects(Vm *vm)
{
    int i, n = 0;
    for (i = 0; i < VM_EFFECT_POOL; i++)
        if (vm->effects[i].active)
            n++;
    return n;
}

static int active_projectiles(Vm *vm)
{
    int i, n = 0;
    for (i = 0; i < VM_PROJECTILE_POOL; i++)
        if (vm->projectiles[i].active)
            n++;
    return n;
}

static void input_tests(void)
{
    InputState in;
    memset(&in, 0xaa, sizeof in);
    input_clear(&in);
    CHECK(!input_key_down(&in, 30), "input cleared");
    input_key_event(&in, 30, 1);
    CHECK(input_key_down(&in, 30), "key down");
    CHECK(input_key_pressed(&in, 30), "key pressed edge");
    CHECK(in.last_key == 30, "last key recorded");
    input_frame_end(&in);
    CHECK(input_key_down(&in, 30), "key still down");
    CHECK(!input_key_pressed(&in, 30), "pressed edge cleared");
    input_key_event(&in, 30, 0);
    CHECK(!input_key_down(&in, 30), "key up");
    CHECK(input_joystick_profile("CH Flightstick") == 0,
          "joystick profile 0");
    CHECK(input_joystick_profile("CH Flightstick Pro") == 1,
          "joystick profile 1");
    CHECK(input_joystick_profile("unknown stick") == 17,
          "joystick profile default 17");
    /* batch 15: key repeat (0x0044cf00) + nav bits
     * (0x0044c750): press repeats, then 20f delay, then
     * every 10f; confirm press-only. */
    input_clear(&in);
    input_key_event(&in, 30, 1);
    input_frame_update(&in);
    input_frame_end(&in);
    CHECK(input_key_repeat(&in, 30), "repeat on press");
    CHECK(input_nav_bits(&in, 30, 31, 32, 33, 34, 35) ==
          INPUT_NAV_UP, "nav up press");
    {
        int f, repeats = 0;
        for (f = 0; f < 29; f++) {
            input_frame_update(&in);
            input_frame_end(&in);
            if (input_key_repeat(&in, 30))
                repeats++;
        }
        CHECK(repeats == 1, "repeat delay+interval");
    }
    input_key_event(&in, 34, 1);
    input_frame_update(&in);
    input_frame_end(&in);
    CHECK(input_nav_bits(&in, 30, 31, 32, 33, 34, 35) &
          INPUT_NAV_CONFIRM, "nav confirm press");
    input_frame_update(&in);
    input_frame_end(&in);
    CHECK(!(input_nav_bits(&in, 30, 31, 32, 33, 34, 35) &
            INPUT_NAV_CONFIRM), "nav confirm not held");
    printf("input: clear/event/pressed/profile/repeat/nav ok\n");
}

static void handler_tests(void)
{
    Fixture f;
    VmObject *o;

    /* pitch/yaw/throttle percent, roll no-arg = 1 */
    fixture_init(&f);
    fixture_run(&f,
        "create \"fighter\"\n"
        "  position 0 -1000 0\n"
        "  label \"f1\"\n"
        "  task\n"
        "    pitch -35%\n"
        "    yaw 100%\n"
        "    throttle 45%\n"
        "    roll\n"
        "    pause 100\n"
        "  end\n");
    vm_run(&f.vm, 3);
    o = vm_find_label(&f.vm, "f1");
    CHECK(o && fabs(o->pitch_in + 0.35) < 1e-9, "pitch -35%");
    CHECK(o && o->yaw_in == 1.0, "yaw 100%");
    CHECK(o && fabs(o->throttle - 0.45) < 1e-9,
          "throttle 45%");
    CHECK(o && o->roll_in == 1.0, "roll no-arg = 1");
    fixture_free(&f);

    /* explode vs kill; invulnerable survives explode */
    fixture_init(&f);
    fixture_run(&f,
        "create \"crate\"\n"
        "  position 0 -100 0\n"
        "  label \"boom\"\n"
        "create \"crate\"\n"
        "  position 5000 -100 0\n"
        "  label \"quiet\"\n"
        "create \"crate\"\n"
        "  position 9000 -100 0\n"
        "  label \"tough\"\n"
        "explode \"boom\"\n"
        "kill \"quiet\"\n");
    vm_run(&f.vm, 2);
    o = vm_find_label(&f.vm, "tough");
    CHECK(o && !o->destroyed, "tough alive");
    if (o)
        o->invulnerable = 1;
    CHECK(vm_damage_object(&f.vm, o, 100000) == 0 &&
          !o->destroyed, "invulnerable survives explode");
    printf("explode/kill: explosions %ld effects %ld\n",
           f.vm.stats.explosions, f.vm.stats.effects_spawned);
    CHECK(f.vm.stats.explosions == 1,
          "explode exploded, kill silent");
    CHECK(f.vm.stats.effects_spawned >= 7,
          "death explosion debris/flash/wreck");
    CHECK(active_effects(&f.vm) > 0, "effects live");
    fixture_free(&f);

    /* Batch 31 wreck fragments: kind 4 face shatter
     * (0x0040cd30/0x0040c720, update 0x0040cee0) and
     * kind 5 vertex explode (0x0040c470/0x0040c680). */
    fixture_init(&f);
    fixture_run(&f,
        "create \"crate\"\n"
        "  position 0 -1000 0\n"
        "  label \"frag\"\n");
    vm_run(&f.vm, 1);
    o = vm_find_label(&f.vm, "frag");
    CHECK(o && o->type, "frag object");
    if (o && o->type) {
        static IanVertex verts[4] = {
            { { -100, -100, 0 }, { 0, 0, 0 }, { 0, 0 } },
            { { 100, -100, 0 }, { 0, 0, 0 }, { 0, 0 } },
            { { 0, -100, 170 }, { 0, 0, 0 }, { 0, 0 } },
            { { 0, 100, 60 }, { 0, 0, 0 }, { 0, 0 } }
        };
        static IanFace faces[4] = {
            { 1, { 0, 1, 2 } }, { 1, { 0, 3, 1 } },
            { 1, { 1, 3, 2 } }, { 1, { 2, 3, 0 } }
        };
        VmEffect *wreck = NULL;
        double before;
        int i;
        o->type->model.verts = verts;
        o->type->model.nverts = 4;
        o->type->model.faces = faces;
        o->type->model.nfaces = 4;
        o->type->has_model = 1;
        o->type->radius = 200;
        vm_explode_object(&f.vm, o);
        for (i = 0; i < VM_EFFECT_POOL; i++)
            if (f.vm.effects[i].active &&
                f.vm.effects[i].kind == 4)
                wreck = &f.vm.effects[i];
        CHECK(wreck && wreck->nfrags > 0 &&
              wreck->nfrags <= 341, "kind4 shatter fragments");
        if (wreck && wreck->nfrags > 0) {
            before = wreck->frags[0].pos[1];
            vm_update_effects(&f.vm);
            CHECK(wreck->frags[0].pos[1] != before,
                  "kind4 fragments integrate");
        }
        /* Big airborne -> kind 5 vertex wreck. */
        o->type->radius = 2000;
        o->pos[1] = -10; /* vy_base -96 arm in vm_explode */
        vm_explode_object(&f.vm, o);
        wreck = NULL;
        for (i = 0; i < VM_EFFECT_POOL; i++)
            if (f.vm.effects[i].active &&
                f.vm.effects[i].kind == 5)
                wreck = &f.vm.effects[i];
        CHECK(wreck && wreck->nfrag_verts == 4 &&
              wreck->nfrag_faces == 4, "kind5 vertex wreck");
        if (wreck) {
            before = wreck->frag_verts[1];
            vm_update_effects(&f.vm);
            CHECK(wreck->frag_verts[1] != before,
                  "kind5 verts fly apart");
        }
        o->type->model.verts = NULL;
        o->type->model.faces = NULL;
        o->type->has_model = 0;
    }
    fixture_free(&f);

    /* volatile splash damages neighbour, not distant */
    fixture_init(&f);
    fixture_run(&f,
        "create \"crate\"\n"
        "  position 0 -100 0\n"
        "  label \"vol\"\n"
        "create \"crate\"\n"
        "  position 1000 -100 0\n"
        "  label \"near\"\n"
        "create \"crate\"\n"
        "  position 20000 -100 0\n"
        "  label \"far\"\n"
        "set_volatile \"vol\"\n");
    vm_run(&f.vm, 2);
    o = vm_find_label(&f.vm, "vol");
    CHECK(o && o->is_volatile, "set_volatile flag");
    {
        VmObject *near = vm_find_label(&f.vm, "near");
        vm_damage_object(&f.vm, o, 100000);
        printf("volatile: near hp %g destroyed %d\n",
               near ? near->hitpoints : 0,
               near ? near->destroyed : -1);
        CHECK(near && near->destroyed,
              "volatile splash killed near");
    }
    o = vm_find_label(&f.vm, "far");
    CHECK(o && !o->destroyed && o->hitpoints == 50,
          "far untouched");
    fixture_free(&f);

    /* animate blocks while animation running */
    fixture_init(&f);
    fixture_run(&f,
        "create \"gearcraft\"\n"
        "  position 0 -100 0\n"
        "  label \"anim\"\n"
        "  task\n"
        "    animate forward\n"
        "    animate backwards\n"
        "    set_flag 3\n"
        "  end\n");
    vm_run(&f.vm, 10);
    o = vm_find_label(&f.vm, "anim");
    CHECK(o && o->anim_dir == 1, "animate forward running");
    CHECK(!(f.vm.flags & (1u << 3)),
          "second animate blocked");
    vm_run(&f.vm, 900);
    CHECK(f.vm.flags & (1u << 3), "animate released");
    /* batch 21: clip entries armed staggered, wait gated
     * the door, backwards returned both parts to their
     * authored placements */
    {
        const struct VmAnimNode *gear =
            vm_anim_node_for(o, vm_types_find(&f.types, "gear"));
        const struct VmAnimNode *door =
            vm_anim_node_for(o, vm_types_find(&f.types, "door"));
        CHECK(gear && fabs(gear->matrix[10]) < 0.001,
              "gear returned to authored y");
        CHECK(door && fabs(door->matrix[10]) < 0.001,
              "door returned to authored y");
        CHECK(o->anim_dir == 0 && o->anim_pos == 0,
              "clip rewound");
        /* end_animation snaps to final keyframes */
        vm_anim_end(o);
        CHECK(gear && fabs(gear->matrix[10] + 100) < 0.001,
              "end_animation gear snapped");
        CHECK(door && fabs(door->matrix[10] + 50) < 0.001,
              "end_animation door snapped");
    }
    {
        VmType *tc = vm_types_find(&f.types, "trackcraft");
        VmType *gc = vm_types_find(&f.types, "gearcraft");
        CHECK(tc && tc->n_anim_models == 2,
              "animatemodel list stored");
        CHECK(gc && gc->n_anim_entries == 3,
              "animate clip entries stored");
    }
    fixture_free(&f);

    /* dock completes and attaches */
    fixture_init(&f);
    fixture_run(&f,
        "create \"crate\"\n"
        "  position 10000 -500 0\n"
        "  label \"dockmaster\"\n"
        "create \"crate\"\n"
        "  position 0 -500 0\n"
        "  label \"docker\"\n"
        "  task\n"
        "    dock to \"dockmaster\" at 0 -60 0 "
        "forward 0 0 1 up 0 1 0 dollyspeed 0.5\n"
        "    set_flag 4\n"
        "  end\n");
    vm_run(&f.vm, 30);
    o = vm_find_label(&f.vm, "docker");
    CHECK(f.vm.flags & (1u << 4), "dock completed");
    CHECK(o && o->fixed_to &&
          strcmp(o->fixed_to, "dockmaster") == 0,
          "dock attached fixed_to");
    fixture_free(&f);
    /* batch 21: setfuel / set_color / move_to /
     * stationary_attack / cam_patrol (not in shipped data) */
    fixture_init(&f);
    fixture_run(&f,
        "create \"fighter\"\n"
        "  position 0 -1000 0\n"
        "  label \"mover\"\n"
        "  armed_with \"PURPLE LASER\" rate 6\n"
        "  task\n"
        "    setfuel 100\n"
        "    move_to 0 -1000 20000\n"
        "    set_flag 5\n"
        "  end\n"
        "set_color \"mover\" 255 0 0\n");
    vm_run(&f.vm, 30);
    o = vm_find_label(&f.vm, "mover");
    CHECK(o && o->has_colour && o->colour[0] == 255,
          "set_color override");
    CHECK(o && o->fuel > 0 && o->fuel < 0x7000000,
          "setfuel burns");
    vm_run(&f.vm, 3000);
    CHECK(f.vm.flags & (1u << 5), "move_to arrived");
    fixture_free(&f);

    fixture_init(&f);
    fixture_run(&f,
        "create \"turret\"\n"
        "  position 0 0 0\n"
        "  label \"gun1\"\n"
        "  armed_with \"PURPLE LASER\" rate 6\n"
        "  task\n"
        "    stationary_attack\n"
        "  end\n"
        "create \"fighter\"\n"
        "  position 0 -600 300\n"
        "  label \"prey\"\n"
        "  attacking\n");
    vm_run(&f.vm, 5);
    o = vm_find_label(&f.vm, "gun1");
    CHECK(o && o->target &&
          strcmp(o->target->label, "prey") == 0,
          "stationary_attack acquired");
    fixture_free(&f);

    fixture_init(&f);
    fixture_run(&f,
        "create \"crate\"\n"
        "  position 0 -100 0\n"
        "  label \"camobj\"\n"
        "  task\n"
        "    cam_patrol 1000 -1000 0\n"
        "    point -1000 -1000 0\n"
        "  end\n");
    vm_run(&f.vm, 2000);
    CHECK(f.vm.camera.pos[0] < 0,
          "cam_patrol reached second point");
    fixture_free(&f);
    printf("handlers: pitch/yaw/roll/throttle, explode/kill, "
           "volatile, animate, dock ok\n");
}

static void damage_tests(void)
{
    Fixture f;
    VmObject *shooter, *victim, *master;
    double dir[3] = { 0, 0, 1 };

    /* hit sparks + invulnerable + no_collision + reflect */
    fixture_init(&f);
    fixture_run(&f,
        "create \"hero1\"\n"
        "  position 0 -1000 0\n"
        "  label \"hero\"\n"
        "  armed_with \"PURPLE LASER\" rate 6\n"
        "create \"fighter\"\n"
        "  position 0 -1000 5000\n"
        "  label \"victim\"\n");
    vm_run(&f.vm, 1);
    shooter = vm_find_label(&f.vm, "hero");
    victim = vm_find_label(&f.vm, "victim");
    shooter->hero = 1;
    f.vm.hero = shooter;
    CHECK(vm_spawn_projectile_dir(&f.vm, shooter, dir,
                                  victim, 0),
          "shot spawned");
    vm_run(&f.vm, 40);
    printf("hit: victim hp %g effects %ld sprites %ld\n",
           victim->hitpoints, f.vm.stats.effects_spawned,
           f.vm.stats.sprites_spawned);
    CHECK(victim->hitpoints == 18, "purple laser damage 12");
    CHECK(f.vm.stats.effects_spawned >= 3, "hit sparks");
    /* invulnerable: hit registers, no damage */
    victim->invulnerable = 1;
    CHECK(vm_spawn_projectile_dir(&f.vm, shooter, dir,
                                  victim, 0), "shot 2");
    vm_run(&f.vm, 40);
    CHECK(victim->hitpoints == 18, "invulnerable no damage");
    CHECK(f.vm.stats.projectiles_hit == 2,
          "invulnerable hit registered");
    victim->invulnerable = 0;
    /* reflect: damage goes to the shooter */
    victim->reflect = 1;
    CHECK(vm_spawn_projectile_dir(&f.vm, shooter, dir,
                                  victim, 0), "shot 3");
    vm_run(&f.vm, 40);
    CHECK(victim->hitpoints == 18, "reflect victim unhurt");
    CHECK(shooter->hitpoints == 188, "reflect shooter hurt");
    victim->reflect = 0;
    /* no_collision: projectile passes through */
    victim->no_collision = 1;
    CHECK(vm_spawn_projectile_dir(&f.vm, shooter, dir,
                                  victim, 0), "shot 4");
    vm_run(&f.vm, 60);
    CHECK(victim->hitpoints == 18, "no_collision pass");
    CHECK(f.vm.stats.projectiles_hit == 3,
          "no_collision no hit");
    fixture_free(&f);

    /* hierarchy: fixed_to child hit damages master too */
    fixture_init(&f);
    fixture_run(&f,
        "create \"hero1\"\n"
        "  position 0 -1000 0\n"
        "  label \"hero\"\n"
        "  armed_with \"PURPLE LASER\" rate 6\n"
        "create \"fighter\"\n"
        "  position 0 -1000 5000\n"
        "  label \"master\"\n"
        "create \"fighter\"\n"
        "  position 0 -1000 4500\n"
        "  label \"child\"\n"
        "  fixed_to \"master\" at 0 0 -500\n");
    vm_run(&f.vm, 1);
    shooter = vm_find_label(&f.vm, "hero");
    victim = vm_find_label(&f.vm, "child");
    master = vm_find_label(&f.vm, "master");
    shooter->hero = 1;
    /* Child sits on the master (fixed_to); the shot hits
     * one of them and the hierarchy tail damages the
     * other: combined hp drops by 2*12. */
    CHECK(vm_spawn_projectile_dir(&f.vm, shooter, dir,
                                  victim, 0), "shot child");
    vm_run(&f.vm, 40);
    printf("hierarchy: child hp %g master hp %g\n",
           victim->hitpoints, master->hitpoints);
    /* Master is alien-side: fixed_to copies its side to
     * the child (0x00488600, batch 37), so the hero shot
     * still registers.  30+30-2*12 = 36. */
    CHECK(victim->hitpoints + master->hitpoints == 36,
          "hierarchy double damage");
    fixture_free(&f);

    /* bomb expire spawns 6 SPARK3 */
    fixture_init(&f);
    fixture_run(&f,
        "create \"fighter\"\n"
        "  position 0 -1000 0\n"
        "  label \"bomber\"\n");
    vm_run(&f.vm, 1);
    shooter = vm_find_label(&f.vm, "bomber");
    {
        double pos[3] = { 0, -1000, 0 };
        double down[3] = { 0, 1, 0 };
        CHECK(vm_spawn_projectile_weapon(&f.vm, shooter,
                                         "BOMB1", pos, down,
                                         NULL),
              "bomb spawned");
    }
    vm_run(&f.vm, 35);
    printf("bomb: projectiles active %d explosions %ld\n",
           active_projectiles(&f.vm), f.vm.stats.explosions);
    CHECK(f.vm.stats.explosions >= 1, "bomb exploded");
    CHECK(active_projectiles(&f.vm) >= 1,
          "spark projectiles flying");
    fixture_free(&f);
    printf("damage: sparks/invuln/reflect/no_collision/"
           "hierarchy/bomb ok\n");
}

static void combat_tests(void)
{
    Fixture f;
    VmObject *o, *hero;

    /* ENERGY 1 range gate vs GREEN LASER at 30000 */
    fixture_init(&f);
    fixture_run(&f,
        "create \"hero1\"\n"
        "  position 0 -1000 30000\n"
        "  label \"hero\"\n"
        "create \"turret\"\n"
        "  position 0 -1000 0\n"
        "  label \"gun1\"\n"
        "  armed_with \"ENERGY 1\" rate 6\n"
        "  task\n"
        "    shoot \"hero\"\n"
        "    pause 100\n"
        "  end\n"
        "create \"turret\"\n"
        "  position 5000 -1000 0\n"
        "  label \"gun2\"\n"
        "  armed_with \"GREEN LASER\" rate 6\n"
        "  task\n"
        "    shoot \"hero\"\n"
        "    pause 100\n"
        "  end\n");
    vm_run(&f.vm, 5);
    printf("range gate: shots %ld spawned %ld\n",
           f.vm.stats.shots_fired,
           f.vm.stats.projectiles_spawned);
    CHECK(f.vm.stats.shots_fired == 1,
          "ENERGY gated, GREEN fired");
    fixture_free(&f);

    /* alien attack steering fires and damages hero */
    fixture_init(&f);
    fixture_run(&f,
        "create \"hero1\"\n"
        "  position 0 -1000 8000\n"
        "  label \"hero\"\n"
        "create \"fighter\"\n"
        "  position 0 -1000 0\n"
        "  label \"alien\"\n"
        "  armed_with \"PURPLE LASER\" rate 6\n"
        "  task\n"
        "    attack \"hero\"\n"
        "  end\n");
    vm_run(&f.vm, 900);
    hero = vm_find_label(&f.vm, "hero");
    o = vm_find_label(&f.vm, "alien");
    printf("attack: shots %ld hit %ld hero hp %g alien "
           "travelled %.0f\n",
           f.vm.stats.shots_fired, f.vm.stats.projectiles_hit,
           hero ? hero->hitpoints : 0,
           o ? o->distance_travelled : 0);
    CHECK(f.vm.stats.shots_fired > 0, "attack fired");
    /* Batch 35 break-off/altitude wiring: the alien now
     * kills the hero outright (label lookup then fails),
     * which is stronger damage evidence. */
    CHECK(!hero || hero->hitpoints < 200, "hero damaged");
    fixture_free(&f);

    /* player auto-aim: helicopter hero aims at led target */
    fixture_init(&f);
    fixture_run(&f,
        "create \"hero1\"\n"
        "  position 0 -1000 0\n"
        "  label \"hero\"\n"
        "  armed_with \"GREEN LASER\" rate 6\n"
        "  task\n"
        "    playercontrols\n"
        "  end\n"
        "create \"fighter\"\n"
        "  position 1500 -1000 4800\n"
        "  label \"alien\"\n");
    vm_run(&f.vm, 1);
    hero = vm_find_label(&f.vm, "hero");
    o = vm_find_label(&f.vm, "alien");
    hero->hero = 1;
    f.vm.hero = hero;
    hero->target = o;
    hero->forward[0] = 0; hero->forward[1] = 0;
    hero->forward[2] = 1;
    f.vm.input[0].buttons = VM_BTN_FIRE;
    vm_run(&f.vm, 3);
    {
        int i, found = 0;
        double vx = 0;
        for (i = 0; i < VM_PROJECTILE_POOL; i++)
            if (f.vm.projectiles[i].active) {
                vx = f.vm.projectiles[i].vel[0];
                found = 1;
            }
        printf("auto-aim: projectile vx %.1f\n", vx);
        CHECK(found && vx > 20, "auto-aim led the target");
    }
    fixture_free(&f);

    /* Obstacle scan (retail 0x00433950, batch 32): an alien
     * attacking past a tall obstacle climbs to clear it. */
    fixture_init(&f);
    fixture_run(&f,
        "create \"hero1\"\n"
        "  position 0 -1000 14000\n"
        "  label \"hero\"\n"
        "create \"crate\"\n"
        "  position 0 -1000 5000\n"
        "  label \"block\"\n"
        "create \"fighter\"\n"
        "  position 0 -1000 0\n"
        "  label \"alien\"\n"
        "  task\n"
        "    attack \"hero\"\n"
        "  end\n");
    vm_run(&f.vm, 1);
    {
        VmObject *block = vm_find_label(&f.vm, "block");
        double min_y = -1000;
        int i;
        CHECK(block != NULL, "obstacle block exists");
        if (block && block->type) {
            block->type->has_bounds = 1;
            block->type->bounds_min[1] = -2500;
            block->type->bounds_max[1] = 0;
            block->type->radius = 600;
        }
        for (i = 0; i < 240; i++) {
            vm_run(&f.vm, 1);
            o = vm_find_label(&f.vm, "alien");
            if (o && o->pos[1] < min_y)
                min_y = o->pos[1];
        }
        printf("obstacle: alien min y %.0f\n", min_y);
        CHECK(min_y < -1800, "alien climbed over obstacle");
    }
    fixture_free(&f);

    /* rotate_gun alignment (retail 0x004337e0, batch 32):
     * completes when pitch/yaw errors are within 0.01. */
    fixture_init(&f);
    fixture_run(&f,
        "create \"hero1\"\n"
        "  position 0 -1000 6000\n"
        "  label \"hero\"\n"
        "create \"turret\"\n"
        "  position 0 -1000 0\n"
        "  label \"gun\"\n"
        "  task\n"
        "    rotate_gun towards \"hero\"\n"
        "    hurt \"gun\" 7\n"
        "  end\n");
    vm_run(&f.vm, 600);
    o = vm_find_label(&f.vm, "gun");
    printf("rotate_gun: gun hp %g pitch_in %g yaw_in %g\n",
           o ? o->hitpoints : 0, o ? o->pitch_in : 0,
           o ? o->yaw_in : 0);
    CHECK(o && o->hitpoints < 120,
          "rotate_gun completed (hurt ran)");
    fixture_free(&f);
    printf("combat: range gate/attack/auto-aim ok\n");
}

static void pickup_tests(void)
{
    Fixture f;
    VmObject *hero, *o;

    /* power_up SECONDARY then x5 */
    fixture_init(&f);
    fixture_run(&f,
        "create \"hero1\"\n"
        "  position 0 -1000 0\n"
        "  label \"hero\"\n"
        "  task\n"
        "    playercontrols\n"
        "  end\n"
        "create \"crate\"\n"
        "  position 100 -1000 0\n"
        "  label \"pu1\"\n"
        "  task\n"
        "    power_up SECONDARY\n"
        "  end\n");
    vm_run(&f.vm, 5);
    hero = vm_find_label(&f.vm, "hero");
    printf("power_up: secondary %s rounds %ld collected %ld\n",
           hero && hero->secondary_armed_with
               ? hero->secondary_armed_with : "(none)",
           hero ? hero->secondary_rounds : 0,
           f.vm.stats.powerups_collected);
    CHECK(hero && hero->secondary_armed_with &&
          strcmp(hero->secondary_armed_with, "ROCKET 1") == 0,
          "secondary power-up armed");
    CHECK(hero && hero->secondary_rounds >= 64,
          "secondary rounds raised");
    CHECK(f.vm.stats.powerups_collected == 1, "collected");
    fixture_free(&f);

    /* bepod: rope state 1 + hero near pod -> state 2 */
    fixture_init(&f);
    fixture_run(&f,
        "create \"hero1\"\n"
        "  position 0 -1000 0\n"
        "  label \"hero\"\n"
        "create \"crate\"\n"
        "  position 50 -1000 0\n"
        "  label \"pod\"\n"
        "  task\n"
        "    bepod\n"
        "    set_flag 5\n"
        "  end\n");
    vm_run(&f.vm, 1);
    hero = vm_find_label(&f.vm, "hero");
    hero->hero = 1;
    f.vm.hero = hero;
    f.vm.rope_state = 1;
    vm_run(&f.vm, 5);
    CHECK(f.vm.rope_state == 2, "bepod set pod-ready");
    CHECK(f.vm.flags & (1u << 5), "bepod completed");
    fixture_free(&f);

    /* startwave ring effect */
    fixture_init(&f);
    fixture_run(&f, "startwave 0 -100 0 2\n");
    vm_run(&f.vm, 1);
    CHECK(active_effects(&f.vm) >= 1, "startwave ring");
    o = NULL;
    (void)o;
    fixture_free(&f);
    printf("pickup: power_up/bepod/startwave ok\n");
}

static void batch15_depth_tests(void)
{
    Fixture f;
    VmObject *shooter, *victim;
    double dir[3] = { 0, 0, 1 };

    /* collision "a" as "b" (0x00485a50): a.side = b.side,
     * so b-side shots pass through a. */
    fixture_init(&f);
    fixture_run(&f,
        "create \"hero1\"\n"
        "  position 0 -1000 0\n"
        "  label \"hero\"\n"
        "  armed_with \"PURPLE LASER\" rate 6\n"
        "create \"fighter\"\n"
        "  position 0 -1000 5000\n"
        "  label \"victim\"\n"
        "collision \"victim\" as \"hero\"\n");
    vm_run(&f.vm, 1);
    shooter = vm_find_label(&f.vm, "hero");
    victim = vm_find_label(&f.vm, "victim");
    CHECK(vm_object_side(victim) == 2,
          "collision side copied");
    CHECK(!victim->no_collision, "collision keeps flag");
    shooter->hero = 1;
    CHECK(vm_spawn_projectile_dir(&f.vm, shooter, dir,
                                  victim, 0), "shot");
    vm_run(&f.vm, 60);
    CHECK(victim->hitpoints == 30, "same-side pass");
    CHECK(f.vm.stats.projectiles_hit == 0, "no hit");
    fixture_free(&f);

    /* team gate 0x600 (0x0047afa0): owner flag set + same
     * type side => hit registers, no damage.  Shooter
     * body side overridden alien so the shot can hit the
     * human crate; type sides still match. */
    fixture_init(&f);
    fixture_run(&f,
        "create \"hero1\"\n"
        "  position 0 -1000 0\n"
        "  label \"hero\"\n"
        "  armed_with \"PURPLE LASER\" rate 6\n"
        "create \"crate\"\n"
        "  position 0 -1000 5000\n"
        "  label \"victim\"\n");
    vm_run(&f.vm, 1);
    shooter = vm_find_label(&f.vm, "hero");
    victim = vm_find_label(&f.vm, "victim");
    shooter->hero = 1;
    shooter->side_override = 1;
    shooter->team_gate = 0x200;
    CHECK(vm_spawn_projectile_dir(&f.vm, shooter, dir,
                                  victim, 0), "gated shot");
    vm_run(&f.vm, 40);
    CHECK(f.vm.stats.projectiles_hit == 1, "gated hit");
    CHECK(victim->hitpoints == 50, "gated no damage");
    shooter->team_gate = 0;
    CHECK(vm_spawn_projectile_dir(&f.vm, shooter, dir,
                                  victim, 0), "ungated shot");
    vm_run(&f.vm, 40);
    CHECK(victim->hitpoints == 38, "ungated damage");
    fixture_free(&f);

    /* nextdestroy morph (0x00409130 + 0x0047afa0 tail):
     * first kill swaps type at full HP, second destroys. */
    fixture_init(&f);
    fixture_run(&f,
        "create \"hero1\"\n"
        "  position 0 -1000 0\n"
        "  label \"hero\"\n"
        "  armed_with \"PURPLE LASER\" rate 6\n"
        "create \"stack\"\n"
        "  position 0 -1000 5000\n"
        "  label \"victim\"\n");
    vm_run(&f.vm, 1);
    shooter = vm_find_label(&f.vm, "hero");
    victim = vm_find_label(&f.vm, "victim");
    shooter->hero = 1;
    CHECK(vm_spawn_projectile_dir(&f.vm, shooter, dir,
                                  victim, 0), "morph shot");
    vm_run(&f.vm, 40);
    CHECK(!victim->destroyed, "morph survives");
    CHECK(victim->type &&
          strcmp(victim->type->name, "stackd") == 0,
          "morph type swapped");
    CHECK(victim->hitpoints == 10, "morph full hp");
    CHECK(f.vm.stats.morphs == 1, "morph counted");
    CHECK(vm_spawn_projectile_dir(&f.vm, shooter, dir,
                                  victim, 0), "kill shot");
    vm_run(&f.vm, 40);
    CHECK(victim->destroyed, "second stage destroyed");
    fixture_free(&f);
    printf("batch15 depth: collision/team-gate/morph ok\n");
}

/* Batch 19 low-health smoke (0x0043cb90): fighter at
 * 5/30 hp emits grey smoke sprites; full-hp does not. */
static void batch19_smoke_tests(void)
{
    Fixture f;
    VmObject *o;
    int i, smoke = 0;
    fixture_init(&f);
    fixture_run(&f,
        "create \"fighter\"\n"
        "  position 0 -1000 0\n"
        "  label \"hurt\"\n");
    vm_run(&f.vm, 1);
    o = vm_find_label(&f.vm, "hurt");
    CHECK(o != NULL, "smoke fixture object");
    vm_run(&f.vm, 30);
    for (i = 0; i < VM_SPRITE_POOL; i++)
        smoke += f.vm.sprites[i].active &&
                 f.vm.sprites[i].kind == VM_SPRITE_SMOKE;
    CHECK(smoke == 0, "no smoke at full hp");
    o->hitpoints = 5;
    vm_run(&f.vm, 30);
    smoke = 0;
    for (i = 0; i < VM_SPRITE_POOL; i++)
        smoke += f.vm.sprites[i].active &&
                 f.vm.sprites[i].kind == VM_SPRITE_SMOKE;
    CHECK(smoke > 0, "low-health smoke emitted");
    fixture_free(&f);
    printf("batch19 smoke tests ok\n");
}

static void batch21_order_tests(void)
{
    Fixture f;
    VmObject *o, *pad;
    /* team-gate writers + usable-only selection + orders */
    fixture_init(&f);
    fixture_run(&f,
        "create \"fighter\"\n"
        "  position 0 -1000 0\n"
        "  label \"wing\"\n"
        "  usable\n"
        "  attacking\n"
        "  task\n"
        "    pause 100000\n"
        "  end\n"
        "create \"crate\"\n"
        "  position 500 0 500\n"
        "  label \"pad1\"\n"
        "refuel_pads \"pad1\"\n");
    vm_run(&f.vm, 5);
    o = vm_find_label(&f.vm, "wing");
    pad = vm_find_label(&f.vm, "pad1");
    CHECK(o && o->team_gate == 0x600, "usable+attacking bits");
    CHECK(pad && pad->usable && (pad->team_gate & 0x200),
          "refuel pad usable bit");
    vm_present_map_drag_begin(&f.vm, -5000, -5000);
    vm_present_map_drag_update(&f.vm, 5000, 5000);
    CHECK(vm_present_map_drag_end(&f.vm) == 1,
          "drag select usable dynamics only");
    /* stop order replaces task, terminator restores script */
    vm_present_map_order(&f.vm, 5, NULL, 0, 0);
    CHECK(o->order_mode == 5 && o->saved_task != NULL,
          "order issued, script saved");
    vm_run(&f.vm, 5);
    CHECK(o->order_mode == -1 && o->task == o->saved_task_head,
          "order_end restored script task");
    /* refuel order: damage then heal at pad */
    o->pos[0] = 500; o->pos[1] = -500; o->pos[2] = 500;
    o->hitpoints = 10;
    vm_issue_order(&f.vm, o, 4, NULL, 0, 0);
    vm_run(&f.vm, 300);
    CHECK(o->type && o->hitpoints >= o->type->hitpoints,
          "refuel order healed to full");
    fixture_free(&f);
    printf("batch21 order tests ok\n");
}

static int speech_events(Fixture *f, const char *substr)
{
    int i, n = 0;
    for (i = 0; i < f->vm.present.nevents; i++) {
        VmPresentEvent *ev = &f->vm.present.events[i];
        if (ev->kind == PRES_SPEECH && ev->name &&
            strstr(ev->name, substr))
            n++;
    }
    return n;
}

static void batch22_battlescape_tests(void)
{
    Fixture f;
    VmObject *wing, *wing2, *alien, *gun;
    char status[96];
    int i, last_ack, repeats = 0;
    fixture_init(&f);
    fixture_run(&f,
        "create \"hero1\"\n"
        "  position 0 -1000 0\n"
        "  label \"wing\"\n"
        "  usable\n"
        "  task\n"
        "    pause 100000\n"
        "  end\n"
        "create \"hero1\"\n"
        "  position 2000 -1000 0\n"
        "  label \"wing2\"\n"
        "  usable\n"
        "  task\n"
        "    pause 100000\n"
        "  end\n"
        "create \"fighter\"\n"
        "  position 20000 -1000 20000\n"
        "  label \"alien\"\n"
        "  attacking\n"
        "create \"turret\"\n"
        "  position -2000 0 0\n"
        "  label \"gun\"\n"
        "  usable\n");
    vm_run(&f.vm, 5);
    wing = vm_find_label(&f.vm, "wing");
    wing2 = vm_find_label(&f.vm, "wing2");
    alien = vm_find_label(&f.vm, "alien");
    gun = vm_find_label(&f.vm, "gun");
    CHECK(wing && wing2 && alien && gun, "bs fixture");
    f.vm.present.map_on = 1;
    f.vm.present.map_range = 60000;

    /* Drag-select both usable units (gun included: 3). */
    vm_present_map_drag_begin(&f.vm, -5000, -5000);
    vm_present_map_drag_update(&f.vm, 5000, 5000);
    CHECK(vm_present_map_drag_end(&f.vm) == 3,
          "drag select usable");
    /* Modifier drag toggles wing off, then back on. */
    vm_present_map_drag_begin(&f.vm, -500, -500);
    vm_present_map_drag_update(&f.vm, 500, 500);
    CHECK(vm_present_map_drag_end_mod(&f.vm, 1) == 2,
          "modifier toggle off");
    vm_present_map_drag_begin(&f.vm, -500, -500);
    vm_present_map_drag_update(&f.vm, 500, 500);
    CHECK(vm_present_map_drag_end_mod(&f.vm, 1) == 3,
          "modifier toggle on");
    /* Plain drag replaces. */
    vm_present_map_drag_begin(&f.vm, -500, -500);
    vm_present_map_drag_update(&f.vm, 500, 500);
    CHECK(vm_present_map_drag_end(&f.vm) == 1 &&
          f.vm.present.map_selection[0] == wing,
          "plain drag replaces");

    /* Ground click: move order + marker + speech. */
    CHECK(vm_present_map_click(&f.vm, 30000, 30000, 0) == 1,
          "ground click orders");
    CHECK(wing->order_mode == 0 && wing->saved_task != NULL,
          "move order replaced script task");
    CHECK(f.vm.present.map_marker_frames == 0x7f,
          "destination marker armed");
    CHECK(speech_events(&f, "on my way") == 1,
          "on-my-way speech");
    /* Modifier click belongs to selection, not orders. */
    CHECK(vm_present_map_click(&f.vm, 30000, 30000, 1) == 0,
          "modifier click no order");

    /* Enemy click: attack order + ack. */
    CHECK(vm_present_map_hover(&f.vm, 20000, 20000) == 4,
          "alien hover class 4");
    CHECK(vm_present_map_click(&f.vm, 20000, 20000, 0) == 1,
          "enemy click orders");
    CHECK(wing->order_mode == 1 && wing->target == alien,
          "attack order on alien");
    vm_present_map_status(&f.vm, wing, status,
                          sizeof status);
    CHECK(strstr(status, "ATTACKING") != NULL,
          "status text attacking");

    /* Friendly click: defend order. */
    CHECK(vm_present_map_click(&f.vm, 2000, 0, 0) == 1,
          "friendly click orders");
    CHECK(wing->order_mode == 2, "defend order");

    /* Ack never repeats immediately. */
    last_ack = -1;
    for (i = 0; i < 40; i++) {
        vm_present_map_ack(&f.vm, wing);
        if (f.vm.present.map_ack_last == last_ack)
            repeats++;
        last_ack = f.vm.present.map_ack_last;
    }
    CHECK(repeats == 0, "ack no immediate repeat");

    /* Prev/next usable cycling replaces selection. */
    CHECK(vm_present_map_cycle_unit(&f.vm, 1) == wing2,
          "next unit");
    CHECK(f.vm.present.n_map_selection == 1,
          "cycle single selection");
    CHECK(vm_present_map_cycle_unit(&f.vm, -1) == wing,
          "prev unit");
    /* Attacker cycling recentres, selection untouched. */
    CHECK(vm_present_map_cycle_attacker(&f.vm, 1) == alien,
          "next attacker");
    CHECK(f.vm.present.map_cx == 20000,
          "attacker recentre");

    /* Command menu: refuel row fires mode 4 + speech. */
    CHECK(vm_present_map_menu_open(&f.vm, 0, 0) == 1,
          "menu opens on unit");
    CHECK(vm_present_map_menu_fire(&f.vm, 0) == 1,
          "refuel row fires");
    CHECK(wing->order_mode == 4, "refuel order mode");
    CHECK(speech_events(&f, "refuelling") >= 1,
          "refuelling speech");
    /* Gun loses odd rows. */
    CHECK(vm_present_map_menu_open(&f.vm, -2000, 0) == 1,
          "menu opens on gun");
    CHECK(vm_present_map_menu_fire(&f.vm, 1) == 0,
          "gun odd row blocked");
    /* Kamikaze row arms; enemy click issues mode 7. */
    CHECK(vm_present_map_menu_open(&f.vm, 0, 0) == 1,
          "menu reopens");
    CHECK(vm_present_map_menu_fire(&f.vm, 4) == 1 &&
          f.vm.present.map_kamikaze == 1,
          "kamikaze armed");
    vm_present_map_click(&f.vm, 20000, 20000, 0);
    CHECK(wing->order_mode == 7 &&
          f.vm.present.map_kamikaze == 0,
          "kamikaze order issued");
    CHECK(speech_events(&f, "banzai") >= 1, "banzai speech");

    /* Prune removes dead selection entries. */
    wing->destroyed = 1;
    vm_present_map_prune(&f.vm);
    CHECK(f.vm.present.n_map_selection == 0,
          "prune dead selection");
    fixture_free(&f);
    printf("batch22 battlescape tests ok\n");
}

static void batch25_operate_tests(void)
{
    Fixture f;
    VmObject *b, *r, *bang, *stack, *washer, *berg, *mys;
    long sprites;
    fixture_init(&f);
    fixture_run(&f,
        "create \"building\"\n"
        "  position 0 0 0\n"
        "  label \"b\"\n"
        "create \"radar25\"\n"
        "  position 5000 0 0\n"
        "  label \"r\"\n"
        "create \"bang25\"\n"
        "  position 10000 0 0\n"
        "  label \"bang\"\n"
        "create \"stack25\"\n"
        "  position 15000 0 0\n"
        "  label \"stack\"\n"
        "create \"washer\"\n"
        "  position 0 -100 0\n"
        "  label \"washer\"\n"
        "create \"berg\"\n"
        "  position 20000 -523 0\n"
        "  label \"berg\"\n"
        "create \"mystery\"\n"
        "  position 25000 0 0\n"
        "  label \"mys\"\n");
    vm_run(&f.vm, 2);
    b = vm_find_label(&f.vm, "b");
    r = vm_find_label(&f.vm, "r");
    bang = vm_find_label(&f.vm, "bang");
    stack = vm_find_label(&f.vm, "stack");
    washer = vm_find_label(&f.vm, "washer");
    berg = vm_find_label(&f.vm, "berg");
    mys = vm_find_label(&f.vm, "mys");
    CHECK(b && r && bang && stack && washer && berg && mys,
          "batch25 fixture");
    CHECK(b->oncollision &&
              strcmp(b->oncollision, "newburn1") == 0,
          "oncollision from type");

    /* newburn1: stage advance, hp restored to old type,
     * burning operate 40, next death newburn1single. */
    CHECK(vm_damage_object(&f.vm, b, 60) == 1, "burn death");
    CHECK(!b->destroyed && b->type &&
              strcmp(b->type->name, "buildingd1") == 0,
          "newburn1 stage+1");
    CHECK(b->hitpoints == 50, "newburn1 hp = old type hp");
    CHECK(b->operate && strcmp(b->operate, "burning") == 0 &&
              b->operate_counter == 40,
          "burning operate armed");
    CHECK(b->oncollision &&
              strcmp(b->oncollision, "newburn1single") == 0,
          "next death newburn1single");
    sprites = f.vm.stats.sprites_spawned;
    vm_run(&f.vm, 45);
    CHECK(b->operate == NULL, "burning expires after counter");
    CHECK(f.vm.stats.sprites_spawned > sprites,
          "burning spawns sprites");
    /* newburn1single: stage+1, hp 20000, no oncollision. */
    CHECK(vm_damage_object(&f.vm, b, 60) == 1, "single death");
    CHECK(b->type && strcmp(b->type->name, "buildingd2") == 0 &&
              b->hitpoints == 20000 && !b->oncollision &&
              b->operate_counter == 36,
          "newburn1single stage/hp");
    CHECK(vm_damage_object(&f.vm, b, 30000) == 1 &&
              b->destroyed,
          "no callback left: generic destroy");

    /* newburn1rad: phasemessage 94. */
    CHECK(vm_damage_object(&f.vm, r, 60) == 1, "rad death");
    CHECK(f.vm.present.message.id == 94 &&
              f.vm.present.message.duration == 200,
          "radar phasemessage 94/200");
    CHECK(r->type && strcmp(r->type->name, "radar25d1") == 0,
          "newburn1rad stage+1");

    /* newjustbang stages 0 -> 1 -> destroyed. */
    CHECK(vm_damage_object(&f.vm, bang, 60) == 1, "bang s0");
    CHECK(bang->type &&
              strcmp(bang->type->name, "bang25d1") == 0 &&
              bang->operate_counter == 1 && !bang->destroyed,
          "newjustbang stage0");
    CHECK(vm_damage_object(&f.vm, bang, 60) == 1, "bang s1");
    CHECK(bang->operate &&
              strcmp(bang->operate, "burnsmoke") == 0 &&
              bang->operate_counter == 100 &&
              bang->operate_counter2 == 20,
          "newjustbang stage1 burnsmoke");
    CHECK(vm_damage_object(&f.vm, bang, 160) == 1 &&
              bang->destroyed,
          "newjustbang final stage destroys");

    /* newbang2stack: bangsmoke operate, then burnsmoke. */
    CHECK(vm_damage_object(&f.vm, stack, 60) == 1, "stack s0");
    CHECK(stack->operate &&
              strcmp(stack->operate, "bangsmoke") == 0 &&
              stack->type &&
              strcmp(stack->type->name, "stack25d1") == 0,
          "newbang2stack stage0");
    sprites = f.vm.stats.sprites_spawned;
    vm_run(&f.vm, 16);
    CHECK(f.vm.stats.sprites_spawned > sprites,
          "bangsmoke spawns every 8 frames");
    CHECK(vm_damage_object(&f.vm, stack, 60) == 1, "stack s1");
    CHECK(stack->operate &&
              strcmp(stack->operate, "burnsmoke") == 0 &&
              stack->type &&
              strcmp(stack->type->name, "stack25d2") == 0,
          "newbang2stack stage1");

    /* groundeffect: near camera + low spawns; far/high
     * does not.  Camera defaults to origin.  Clear other
     * operates so sprite counts are washer-only. */
    {
        VmObject *o;
        for (o = f.vm.objects; o; o = o->next)
            if (o != washer) {
                free(o->operate);
                o->operate = NULL;
            }
    }
    vm_run(&f.vm, 60); /* let explosion effects expire */
    f.vm.camera.pos[0] = 0;
    f.vm.camera.pos[1] = 0;
    f.vm.camera.pos[2] = 0;
    washer->pos[0] = 0;
    washer->pos[1] = -100;
    washer->pos[2] = 0;
    sprites = f.vm.stats.sprites_spawned;
    vm_run(&f.vm, 3);
    CHECK(f.vm.stats.sprites_spawned > sprites,
          "groundeffect near/low spawns");
    f.vm.camera.pos[0] = 50000;
    sprites = f.vm.stats.sprites_spawned;
    vm_run(&f.vm, 3);
    CHECK(f.vm.stats.sprites_spawned == sprites,
          "groundeffect far camera silent");
    f.vm.camera.pos[0] = 0;
    washer->pos[1] = -5000;
    sprites = f.vm.stats.sprites_spawned;
    vm_run(&f.vm, 3);
    CHECK(f.vm.stats.sprites_spawned == sprites,
          "groundeffect high silent");

    /* sink2 oncollision: 420-frame sinking state. */
    CHECK(vm_damage_object(&f.vm, berg, 60) == 1, "sink death");
    CHECK(berg->sink_mode == 2 && berg->operate_counter == 420 &&
              !berg->destroyed && !berg->operate,
          "sink state armed");
    {
        double y = berg->pos[1];
        vm_run(&f.vm, 10);
        CHECK(berg->pos[1] > y, "berg descends");
        vm_run(&f.vm, 420);
        CHECK(berg->destroyed, "berg retires after counter");
    }

    /* bombexplode (batch 26): delayed detonation, not
     * an immediate destroy. */
    CHECK(vm_damage_object(&f.vm, mys, 60) == 1 &&
              !mys->destroyed && mys->operate &&
              strcmp(mys->operate, "bombexplode") == 0 &&
              mys->operate_counter >= 0 &&
              mys->operate_counter <= 7,
          "bombexplode arms delayed detonation");
    vm_run(&f.vm, 12);
    CHECK(mys->destroyed, "bombexplode detonates");
    CHECK(f.vm.stats.oncollision_calls >= 9,
          "oncollision dispatch counted");
    fixture_free(&f);
    printf("batch25 operate/oncollision tests ok\n");
}

static void batch26_operate_tests(void)
{
    Fixture f;
    VmObject *rc, *lamp, *pad, *hero, *eng, *shield;
    VmObject *rocket, *flames, *oil, *frag, *soil, *wp;
    VmObject *cloak, *mob, *seng;
    long sprites, calls;
    fixture_init(&f);
    fixture_run(&f,
        "create \"rotorcraft\"\n"
        "  position 0 -500 0\n"
        "  label \"rc\"\n"
        "create \"lamp26\"\n"
        "  position 1000 0 0\n"
        "  label \"lamp\"\n"
        "create \"pad26\"\n"
        "  position 5000 0 0\n"
        "  label \"pad\"\n"
        "create \"hero1\"\n"
        "  position 5000 0 0\n"
        "  label \"hero\"\n"
        "create \"eng26\"\n"
        "  position 10000 -1000 0\n"
        "  label \"eng\"\n"
        "create \"shield26\"\n"
        "  position 15000 -500 0\n"
        "  label \"shield\"\n"
        "create \"rocket26\"\n"
        "  position 20000 -1000 0\n"
        "  label \"rocket\"\n"
        "create \"flames26\"\n"
        "  position 25000 0 0\n"
        "  label \"flames\"\n"
        "create \"oil26\"\n"
        "  position 30000 0 0\n"
        "  label \"oil\"\n"
        "create \"frag26\"\n"
        "  position 35000 0 0\n"
        "  label \"frag\"\n"
        "create \"soil26\"\n"
        "  position 40000 0 0\n"
        "  label \"soil\"\n"
        "create \"wp26\"\n"
        "  position 45000 0 0\n"
        "  label \"wp\"\n"
        "create \"cloak26\"\n"
        "  position 50000 0 0\n"
        "  label \"cloak\"\n"
        "create \"mob26\"\n"
        "  position 55000 0 0\n"
        "  label \"mob\"\n"
        "create \"seng26\"\n"
        "  position 60000 0 0\n"
        "  label \"seng\"\n");
    vm_run(&f.vm, 2);
    rc = vm_find_label(&f.vm, "rc");
    lamp = vm_find_label(&f.vm, "lamp");
    pad = vm_find_label(&f.vm, "pad");
    hero = vm_find_label(&f.vm, "hero");
    eng = vm_find_label(&f.vm, "eng");
    shield = vm_find_label(&f.vm, "shield");
    rocket = vm_find_label(&f.vm, "rocket");
    flames = vm_find_label(&f.vm, "flames");
    oil = vm_find_label(&f.vm, "oil");
    frag = vm_find_label(&f.vm, "frag");
    soil = vm_find_label(&f.vm, "soil");
    wp = vm_find_label(&f.vm, "wp");
    cloak = vm_find_label(&f.vm, "cloak");
    mob = vm_find_label(&f.vm, "mob");
    seng = vm_find_label(&f.vm, "seng");
    CHECK(rc && lamp && pad && hero && eng && shield &&
              rocket && flames && oil && frag && soil && wp &&
              cloak && mob && seng,
          "batch26 fixture");

    /* spin/bradar/spinengines part matrices + update. */
    calls = f.vm.stats.operate_calls;
    vm_run(&f.vm, 4);
    CHECK(f.vm.stats.operate_calls > calls,
          "operate dispatch counted");
    {
        const VmType *rotor =
            vm_types_find(&f.types, "rotor");
        const struct VmAnimNode *an =
            rotor ? vm_anim_node_for(rc, rotor) : NULL;
        CHECK(an && an->matrix[6] > 0.3,
              "spin shears rotor forward toward right");
    }

    /* blamp point light from lamplight record. */
    CHECK(f.vm.npoint_lights >= 1, "blamp light present");
    {
        int i, found = 0;
        for (i = 0; i < f.vm.npoint_lights; i++)
            if (f.vm.point_lights[i].range == 1200 &&
                f.vm.point_lights[i].colour[0] == 250)
                found = 1;
        CHECK(found, "blamp colour/range from record");
    }

    /* bhelipad refuel/repair. */
    hero->hero = 1;
    hero->hitpoints = 100;
    hero->fuel = 0;
    hero->pos[0] = pad->pos[0];
    hero->pos[1] = pad->pos[1];
    hero->pos[2] = pad->pos[2];
    vm_run(&f.vm, 12);
    CHECK(hero->hitpoints > 100, "bhelipad repairs");
    CHECK(hero->fuel > 0, "bhelipad refuels");
    CHECK(pad->operate_counter == hero->id,
          "bhelipad claims slot");
    /* batch28: claim docks hero rigidly (0x00429d50). */
    CHECK(hero->docked_to == pad, "bhelipad docks hero");
    pad->pos[0] += 500;
    vm_run(&f.vm, 1);
    CHECK(hero->pos[0] == pad->pos[0],
          "docked hero follows pad");
    hero->player_index = 0;
    f.vm.input[0].axis_y = 1;
    vm_run(&f.vm, 1);
    CHECK(hero->docked_to == NULL,
          "player axis input undocks");
    f.vm.input[0].axis_y = 0;
    hero->player_index = -1;

    /* Difficulty select 0x004493e0 + factor table. */
    CHECK(vm_select_difficulty(3, 0, 0, 0) == 1,
          "difficulty non-campaign default");
    CHECK(vm_select_difficulty(1, 0, 0, 0) == 0,
          "difficulty menu easy");
    CHECK(vm_select_difficulty(1, 0, 1, 0) == 2,
          "difficulty hard flag");
    CHECK(vm_select_difficulty(1, 0, 0, 1) == 2,
          "difficulty force-hard");
    f.vm.difficulty = 0;
    CHECK(vm_difficulty_factor(&f.vm) == 1.35,
          "difficulty factor easy");
    f.vm.difficulty = 2;
    CHECK(vm_difficulty_factor(&f.vm) == 1.0,
          "difficulty factor hard");

    /* PlaneEngine smoke below factor*490, hp=-1 below
     * factor*450 (difficulty 2: factor 1.0). */
    eng->hitpoints = 480;
    sprites = f.vm.stats.sprites_spawned;
    vm_run(&f.vm, 3);
    CHECK(eng->operate_counter > 0 &&
              f.vm.stats.sprites_spawned > sprites,
          "PlaneEngine smoke");
    eng->hitpoints = 400;
    vm_run(&f.vm, 1);
    CHECK(eng->hitpoints == -1, "PlaneEngine flameout hp");

    /* bshield pulse + rotation. */
    vm_run(&f.vm, 40);
    CHECK(shield->operate_scale > 0.7 &&
              shield->operate_scale < 1.05,
          "bshield pulse scale");
    CHECK(shield->operate_angle > 0.5,
          "bshield rotates 1deg/frame");

    /* brocket light + sprites; bflames counter. */
    sprites = f.vm.stats.sprites_spawned;
    vm_run(&f.vm, 4);
    CHECK(f.vm.stats.sprites_spawned > sprites,
          "brocket/bflames sprites");
    CHECK(flames->operate_counter > 0 &&
              flames->operate_counter <= 400,
          "bflames counter rises");
    {
        int i, found = 0;
        for (i = 0; i < f.vm.npoint_lights; i++)
            if (f.vm.point_lights[i].range == 8000)
                found = 1;
        CHECK(found, "brocket exhaust light");
    }

    /* burnoil countdown. */
    {
        long c;
        vm_run(&f.vm, 2);
        c = oil->operate_counter;
        CHECK(c > 50 && c <= 331, "burnoil init counter");
        vm_run(&f.vm, 4);
        CHECK(oil->operate_counter == c - 4,
              "burnoil decrements");
    }

    /* makefrags/makefragsoil/ClearWaypoint deaths. */
    f.vm.has_waypoint = 1;
    CHECK(vm_damage_object(&f.vm, frag, 60) == 1 &&
              frag->destroyed, "makefrags destroys");
    CHECK(vm_damage_object(&f.vm, soil, 60) == 1 &&
              soil->destroyed, "makefragsoil destroys");
    CHECK(vm_damage_object(&f.vm, wp, 60) == 1 &&
              wp->destroyed && !f.vm.has_waypoint,
          "ClearWaypoint clears waypoint");

    /* bcloak2 self-clears; mob4frame cycles; sengine
     * glow colour. */
    vm_run(&f.vm, 40);
    CHECK(cloak->operate == NULL, "bcloak2 self-clears");
    CHECK(mob->operate_counter >= 0 &&
              mob->operate_counter < 4,
          "mob4frame frame cycle");
    seng->vel[0] = 30;
    vm_run(&f.vm, 2);
    CHECK(seng->has_colour, "sengine glow colour");
    fixture_free(&f);
    printf("batch26 operate tests ok\n");
}


/* Batch 27: cheat toggles 0x0043fd90, per-weapon projectile
 * behaviours (0x00478050 plasma trail light/spin,
 * 0x00478d00 big-shell smoke), debris integrate
 * 0x00478ae0 terminal velocity. */
static void batch27_core_tests(void)
{
    Fixture f;
    VmObject *hero, *shooter;
    long lights, sprites;
    fixture_init(&f);
    fixture_run(&f,
        "create \"hero1\"\n"
        "  position 0 -1000 0\n"
        "  label \"hero\"\n"
        "create \"fighter\"\n"
        "  position 0 -1000 3000\n"
        "  label \"shooter\"\n");
    vm_run(&f.vm, 1);
    hero = vm_find_label(&f.vm, "hero");
    shooter = vm_find_label(&f.vm, "shooter");
    CHECK(hero && shooter, "batch27 fixture");
    hero->hero = 1;

    /* Cheat toggle: banner name on, OFF off. */
    CHECK(strcmp(vm_cheat_toggle(&f.vm, VM_CHEAT_INVUN),
                 "INVUN") == 0, "invun banner on");
    CHECK(f.vm.present.banner_frames == 30, "banner 30f");
    /* INVUN: projectile hit on hero does no damage. */
    {
        double hp = hero->hitpoints;
        double pos[3] = { 0, -1000, 2500 };
        double dir[3] = { 0, 0, -1 };
        CHECK(vm_spawn_projectile_weapon(&f.vm, shooter,
                                         "PURPLE LASER", pos,
                                         dir, hero),
              "invun shot spawned");
        vm_run(&f.vm, 10);
        CHECK(hero->hitpoints == hp, "invun hero undamaged");
    }
    CHECK(strcmp(vm_cheat_toggle(&f.vm, VM_CHEAT_INVUN),
                 "OFF") == 0, "invun banner off");

    /* Plasma bolt 2: trail point light + spin advance. */
    lights = f.vm.stats.point_lights;
    {
        double pos[3] = { 5000, -1000, 0 };
        double dir[3] = { 1, 0, 0 };
        int i;
        CHECK(vm_spawn_projectile_weapon(&f.vm, shooter,
                                         "PLASMA BOLT 2", pos,
                                         dir, NULL),
              "plasma spawned");
        vm_update_projectiles(&f.vm);
        CHECK(f.vm.stats.point_lights > lights,
              "plasma trail light");
        for (i = 0; i < VM_PROJECTILE_POOL; i++)
            if (f.vm.projectiles[i].active &&
                f.vm.projectiles[i].weapon &&
                strcmp(f.vm.projectiles[i].weapon->name,
                       "PLASMA BOLT 2") == 0)
                CHECK(f.vm.projectiles[i].spin > 0.4,
                      "plasma spin advanced");
    }

    /* Big shell: smoke sprites in first frames. */
    sprites = f.vm.stats.sprites_spawned;
    {
        double pos[3] = { -5000, -1000, 0 };
        double dir[3] = { 1, 0, 0 };
        CHECK(vm_spawn_projectile_weapon(&f.vm, shooter,
                                         "BIG SHELL", pos, dir,
                                         NULL),
              "shell spawned");
        vm_update_projectiles(&f.vm);
        CHECK(f.vm.stats.sprites_spawned >= sprites + 2,
              "shell smoke sprites");
    }

    /* Debris integrate: vel_y eases toward terminal 400. */
    {
        double pos[3] = { 0, -5000, 0 };
        double vel[3] = { 0, 0, 0 };
        int i, found = 0;
        CHECK(vm_spawn_effect(&f.vm, 0, 100, pos, vel, 1.0,
                              0x80808080u), "debris spawned");
        vm_update_effects(&f.vm);
        for (i = 0; i < VM_EFFECT_POOL; i++)
            if (f.vm.effects[i].active &&
                f.vm.effects[i].kind == 0) {
                found = 1;
                CHECK(f.vm.effects[i].vel[1] > 27 &&
                      f.vm.effects[i].vel[1] < 29,
                      "debris vel_y 7% toward 400");
            }
        CHECK(found, "debris active");
    }
    fixture_free(&f);
    printf("batch27 core tests ok\n");
}

static void batch29_core_tests(void)
{
    Fixture f;
    VmObject *shooter;
    fixture_init(&f);
    fixture_run(&f,
        "create \"fighter\"\n"
        "  position 0 -1000 3000\n"
        "  label \"shooter\"\n"
        "create \"building\"\n"
        "  position 5000 -50 0\n"
        "  label \"block\"\n");
    vm_run(&f.vm, 1);
    shooter = vm_find_label(&f.vm, "shooter");
    CHECK(shooter, "batch29 fixture");

    /* Bomb behaviour 0x00477ae0: gravity while vy < 400. */
    {
        double pos[3] = { 0, -1000, 0 };
        double dir[3] = { 1, 0, 0 };
        int i;
        CHECK(vm_spawn_projectile_weapon(&f.vm, shooter,
                                         "BOMB1", pos, dir,
                                         NULL),
              "bomb spawned");
        vm_update_projectiles(&f.vm);
        for (i = 0; i < VM_PROJECTILE_POOL; i++)
            if (f.vm.projectiles[i].active &&
                f.vm.projectiles[i].weapon &&
                strcmp(f.vm.projectiles[i].weapon->name,
                       "BOMB1") == 0)
                CHECK(f.vm.projectiles[i].vel[1] > 0,
                      "bomb gravity applied");
    }

    /* Spark behaviour 0x00477e60: spin advance. */
    {
        double pos[3] = { -5000, -1000, 0 };
        double dir[3] = { 1, 0, 0 };
        int i;
        CHECK(vm_spawn_projectile_weapon(&f.vm, shooter,
                                         "SPARK3", pos, dir,
                                         NULL),
              "spark spawned");
        vm_update_projectiles(&f.vm);
        for (i = 0; i < VM_PROJECTILE_POOL; i++)
            if (f.vm.projectiles[i].active &&
                f.vm.projectiles[i].weapon &&
                strcmp(f.vm.projectiles[i].weapon->name,
                       "SPARK3") == 0)
                CHECK(f.vm.projectiles[i].spin > 0.1,
                      "spark spin advanced");
    }

    /* Tracer behaviour 0x004784c0/0x004779c0: direction
     * rotates, speed preserved, trail light. */
    {
        double pos[3] = { 0, -3000, 0 };
        double dir[3] = { 1, 0, 0 };
        long lights = f.vm.stats.point_lights;
        int i;
        CHECK(vm_spawn_projectile_weapon(&f.vm, shooter,
                                         "TRACER SHOT 1", pos,
                                         dir, NULL),
              "tracer spawned");
        vm_update_projectiles(&f.vm);
        CHECK(f.vm.stats.point_lights > lights,
              "tracer trail light");
        for (i = 0; i < VM_PROJECTILE_POOL; i++)
            if (f.vm.projectiles[i].active &&
                f.vm.projectiles[i].weapon &&
                strcmp(f.vm.projectiles[i].weapon->name,
                       "TRACER SHOT 1") == 0) {
                double v = f.vm.projectiles[i].vel[0] *
                               f.vm.projectiles[i].vel[0] +
                           f.vm.projectiles[i].vel[1] *
                               f.vm.projectiles[i].vel[1] +
                           f.vm.projectiles[i].vel[2] *
                               f.vm.projectiles[i].vel[2];
                CHECK(f.vm.projectiles[i].vel[1] != 0,
                      "tracer direction rotated");
                CHECK(v > 180.0 * 180.0 * 0.99 &&
                      v < 180.0 * 180.0 * 1.01,
                      "tracer speed preserved");
            }
    }

    /* Ground with objects 0x00477170: roof raises surface
     * (more negative) over the building, plain terrain
     * elsewhere.  No terrain loaded: base height 0. */
    {
        VmObject *block = vm_find_label(&f.vm, "block");
        double over, away;
        CHECK(block && block->type, "block fixture");
        if (block && block->type)
            block->type->radius = 500;
        over = vm_ground_height_objects(&f.vm, 5000, 0);
        away = vm_ground_height_objects(&f.vm, -9000, 0);
        CHECK(over < -500, "roof surface raised");
        CHECK(away == 0, "plain ground unchanged");
        CHECK(vm_ground_height_wide(&f.vm, 6400, 1400) < -500,
              "wide ground samples corners");
    }
    fixture_free(&f);
    printf("batch29 core tests ok\n");
}

/* Batch 30 sprite tick 0x0047daa0: animated sprite cell
 * advances every frame_period frames; static (period 0)
 * never advances. */
static void batch30_core_tests(void)
{
    Fixture f;
    double pos[3] = { 0, -1000, 0 };
    int slot;
    fixture_init(&f);
    slot = vm_spawn_sprite(&f.vm, VM_SPRITE_GENERIC, 100, pos,
                           100, 0x80808080u);
    CHECK(slot > 0, "batch30 sprite spawned");
    f.vm.sprites[slot - 1].frame_period = 3;
    f.vm.sprites[slot - 1].frame_timer = 3;
    vm_update_effects(&f.vm);
    vm_update_effects(&f.vm);
    CHECK(f.vm.sprites[slot - 1].cell == 0,
          "no advance before period");
    vm_update_effects(&f.vm);
    CHECK(f.vm.sprites[slot - 1].cell == 1,
          "cell advanced at period");
    vm_update_effects(&f.vm);
    vm_update_effects(&f.vm);
    vm_update_effects(&f.vm);
    CHECK(f.vm.sprites[slot - 1].cell == 2,
          "cell advanced again");
    f.vm.sprites[slot - 1].frame_period = 0;
    vm_update_effects(&f.vm);
    vm_update_effects(&f.vm);
    vm_update_effects(&f.vm);
    CHECK(f.vm.sprites[slot - 1].cell == 2,
          "static sprite does not advance");
    fixture_free(&f);
    printf("batch30 core tests ok\n");
}

/* Batch 33: body collision push-out + damage, cannon
 * recoil on the anim node. */
static void batch33_core_tests(void)
{
    Fixture f;
    VmObject *o;
    VmType *ft, *ct;
    int i;
    fixture_init(&f);
    fixture_run(&f,
        "create \"fighter\"\n"
        "  position 0 -1000 0\n"
        "  label \"rammer\"\n"
        "create \"crate\"\n"
        "  position 150 -1000 0\n"
        "  label \"wall\"\n");
    vm_run(&f.vm, 1);
    o = vm_find_label(&f.vm, "rammer");
    CHECK(vm_find_label(&f.vm, "wall") != NULL, "wall created");
    ft = vm_types_find(&f.types, "fighter");
    ct = vm_types_find(&f.types, "crate");
    for (i = 0; i < 3; i++) {
        ft->bounds_min[i] = ct->bounds_min[i] = -100;
        ft->bounds_max[i] = ct->bounds_max[i] = 100;
    }
    ft->has_bounds = ct->has_bounds = 1;
    o->vel[0] = 10;
    vm_integrate_object(&f.vm, o);
    CHECK(f.vm.stats.body_collisions >= 1,
          "body collision pushed out");
    CHECK(o->pos[0] < -40 && o->vel[0] < 0,
          "push-out along least axis, velocity reversed");
    CHECK(o->hitpoints == 20,
          "collision impulse damage (alien table -10)");
    /* Same side: no collision. */
    fixture_free(&f);
    fixture_init(&f);
    fixture_run(&f,
        "create \"fighter\"\n"
        "  position 0 -1000 0\n"
        "  label \"a\"\n"
        "create \"fighter\"\n"
        "  position 150 -1000 0\n"
        "  label \"b\"\n");
    vm_run(&f.vm, 1);
    o = vm_find_label(&f.vm, "a");
    ft = vm_types_find(&f.types, "fighter");
    for (i = 0; i < 3; i++) {
        ft->bounds_min[i] = -100;
        ft->bounds_max[i] = 100;
    }
    ft->has_bounds = 1;
    o->vel[0] = 10;
    vm_integrate_object(&f.vm, o);
    CHECK(f.vm.stats.body_collisions == 0,
          "same-side bodies do not collide");
    fixture_free(&f);

    /* Recoil: stationary gun with an anim node fires and
     * the node tz pulls back with timer armed. */
    fixture_init(&f);
    fixture_run(&f,
        "create \"hero1\"\n"
        "  position 0 -1000 8000\n"
        "  label \"hero\"\n"
        "create \"fighter\"\n"
        "  position 0 -1000 0\n"
        "  label \"alien\"\n"
        "  armed_with \"PURPLE LASER\" rate 6\n"
        "  task\n"
        "    attack \"hero\"\n"
        "  end\n");
    vm_run(&f.vm, 1);
    o = vm_find_label(&f.vm, "alien");
    o->anim_nodes = calloc(1, sizeof *o->anim_nodes);
    o->n_anim_nodes = o->anim_nodes_cap = 1;
    o->anim_nodes[0].matrix[0] = o->anim_nodes[0].matrix[4] =
        o->anim_nodes[0].matrix[8] = 1;
    memcpy(o->anim_nodes[0].target, o->anim_nodes[0].matrix,
           sizeof o->anim_nodes[0].target);
    f.vm.stats.shots_fired = 0;
    o->fire_cooldown = 0;
    for (i = 0; i < 900 && f.vm.stats.shots_fired == 0; i++)
        vm_run(&f.vm, 1);
    CHECK(f.vm.stats.shots_fired > 0, "gun fired for recoil");
    CHECK(o->anim_nodes[0].matrix[11] < -1 ||
          o->anim_nodes[0].armed,
          "recoil pulled node tz back");
    fixture_free(&f);
    printf("batch33 core tests ok\n");
}

static void batch34_core_tests(void)
{
    Fixture f;
    VmObject *o, *near_o, *far_o, *atk;
    int i;

    /* flameout: hp < 0 installs the sink death state
     * (0x00491850/0x00491410) instead of exploding at
     * once; still counts for its group until the counter
     * expires, then explodes + destroys. */
    fixture_init(&f);
    fixture_run(&f,
        "create \"flame34\"\n"
        "  position 0 -1000 0\n"
        "  label \"victim\"\n");
    vm_run(&f.vm, 1);
    o = vm_find_label(&f.vm, "victim");
    CHECK(o && o->type && o->type->death_frames == 5 &&
          o->type->death_mode == 0, "flameout parsed");
    CHECK(vm_damage_object(&f.vm, o, 1000) == 1 &&
          o->dying == 1 && !o->destroyed,
          "flameout death installs sink state");
    CHECK(vm_count_group(&f.vm, "aliens") == 1,
          "dying object still counts for group");
    CHECK(vm_damage_object(&f.vm, o, 1000) == 0,
          "dying object takes no more damage");
    for (i = 0; i < 10 && !o->destroyed; i++)
        vm_run(&f.vm, 1);
    CHECK(o->destroyed && f.vm.stats.explosions > 0,
          "sink expiry explodes and destroys");
    CHECK(vm_count_group(&f.vm, "aliens") == 0,
          "group count drops at cleanup");
    fixture_free(&f);

    /* sinkout1: fall death state, counter 420, fall
     * velocity grows 0.025/frame from 0.09. */
    fixture_init(&f);
    fixture_run(&f,
        "create \"sink34\"\n"
        "  position 0 -5000 0\n"
        "  label \"faller\"\n");
    vm_run(&f.vm, 1);
    o = vm_find_label(&f.vm, "faller");
    CHECK(o && o->type && o->type->death_mode == 1 &&
          o->type->death_frames == 1800, "sinkout1 parsed");
    CHECK(vm_damage_object(&f.vm, o, 1000) == 1 &&
          o->dying == 2 && o->dying_counter == 420 &&
          o->dying_smoke, "sinkout1 installs fall state");
    vm_run(&f.vm, 10);
    CHECK(!o->destroyed && o->pos[1] > -5000 &&
          o->dying_fall_vel > 0.09,
          "falling body descends and accelerates");
    fixture_free(&f);

    /* Nearest group member (0x004909b0): attack group
     * picks the member nearest 1000 ahead, not the
     * first created. */
    fixture_init(&f);
    fixture_run(&f,
        "create \"fighter\"\n"
        "  position 0 -1000 5000\n"
        "  label \"far\"\n"
        "create \"fighter\"\n"
        "  position 0 -1000 900\n"
        "  label \"near\"\n"
        "create \"turret\"\n"
        "  position 0 -1000 0\n"
        "  label \"atk\"\n"
        "  armed_with \"PURPLE LASER\" rate 6\n"
        "  task\n"
        "    attack group \"aliens\"\n"
        "  end\n");
    vm_run(&f.vm, 2);
    atk = vm_find_label(&f.vm, "atk");
    near_o = vm_find_label(&f.vm, "near");
    far_o = vm_find_label(&f.vm, "far");
    CHECK(atk && atk->target == near_o && atk->target != far_o,
          "attack group picks nearest member ahead");
    fixture_free(&f);
    printf("batch34 core tests ok\n");
}

static void batch35_core_tests(void)
{
    Fixture f;
    VmObject *o, *o2, *o3;
    double target[3], mn[3], mx[3], state;
    int i;

    /* Horizontal steer 0x0042ff60 + break-off steer
     * 0x0042fd30 + vertical settle 0x0042fba0 +
     * altitude hold 0x00430790. */
    fixture_init(&f);
    fixture_run(&f,
        "create \"fighter\"\n"
        "  position 0 -1000 0\n"
        "  label \"alien\"\n"
        "create \"hero1\"\n"
        "  position 0 -1000 0\n"
        "  label \"heli\"\n");
    vm_run(&f.vm, 1);
    o = vm_find_label(&f.vm, "alien");
    o2 = vm_find_label(&f.vm, "heli");
    CHECK(o && o2, "batch35 fixture");
    o->forward[0] = 0; o->forward[1] = 0; o->forward[2] = 1;
    o->up[0] = 0; o->up[1] = 1; o->up[2] = 0;
    target[0] = 0; target[1] = -1000; target[2] = 4800;
    CHECK(vm_steer_horizontal(o, target) == 4800 &&
          o->throttle > 0.9 && o->yaw_in == 0,
          "horizontal steer ahead full factor");
    target[2] = 30;
    CHECK(vm_steer_horizontal(o, target) == 0 &&
          o->pitch_in == 0 && o->yaw_in == 0,
          "horizontal steer arrival under 50");
    target[0] = 4800; target[2] = 0;
    vm_steer_horizontal(o, target);
    CHECK(o->yaw_in != 0, "horizontal steer yaws to side");
    target[0] = 0; target[2] = 4000;
    CHECK(vm_steer_breakoff(o, target) == 4000 &&
          o->throttle > 0.9,
          "break-off steer factor dist/(maxvel*50)");
    target[2] = 500;
    CHECK(vm_steer_breakoff(o, target) == 0,
          "break-off arrival under 1000");
    /* Vertical settle: alien sinks to target height. */
    state = 0;
    o->pos[1] = -1000;
    for (i = 0; i < 2000 &&
                !vm_vertical_settle(o, 0, &state); i++)
        ;
    CHECK(i < 2000 && fabs(o->pos[1]) < 100,
          "vertical settle converges to height");
    /* Helicopter settle nudges throttle, settles <5. */
    o2->pos[1] = -1000;
    o2->throttle = 0.5;
    CHECK(!vm_vertical_settle(o2, 0, &state) &&
          o2->throttle != 0.5,
          "helicopter settle throttle nudge");
    o2->pos[1] = -3;
    CHECK(vm_vertical_settle(o2, 0, &state),
          "helicopter settle within 5");
    /* Altitude hold: too low pitches up, too high down. */
    o->pos[1] = -500;
    vm_altitude_hold(&f.vm, o, 2000, 9000);
    CHECK(o->pitch_in > 0, "altitude hold low pitches up");
    o->pos[1] = -4000;
    o->forward[1] = 0;
    vm_altitude_hold(&f.vm, o, 2000, 9000);
    CHECK(o->pitch_in == 0,
          "altitude hold above band only levels");
    o->pos[1] = -2000;
    vm_altitude_hold(&f.vm, o, 2000, 9000);
    CHECK(fabs(o->pitch_in) < 0.001,
          "altitude hold level at height");
    /* World AABB 0x00430a80 + slot index 0x00430be0. */
    o->type->has_bounds = 1;
    o->type->bounds_min[0] = -100;
    o->type->bounds_min[1] = -50;
    o->type->bounds_min[2] = -200;
    o->type->bounds_max[0] = 100;
    o->type->bounds_max[1] = 50;
    o->type->bounds_max[2] = 200;
    o->pos[0] = 1000; o->pos[1] = -1000; o->pos[2] = 2000;
    vm_object_world_aabb(o, mn, mx);
    CHECK(mn[0] < 1000 && mx[0] > 1000 &&
          mn[1] < -1000 && mx[1] > -1000 &&
          mn[2] < 2000 && mx[2] > 2000,
          "world AABB spans object");
    CHECK(vm_object_slot_index(&f.vm, o) == 0 &&
          vm_object_slot_index(&f.vm, o2) == 1,
          "slot index creation order");
    fixture_free(&f);

    /* Nearest projectile 0x004792c0 + SMART 0x00479690. */
    fixture_init(&f);
    fixture_run(&f,
        "create \"hero1\"\n"
        "  position 0 -1000 0\n"
        "  label \"hero\"\n"
        "create \"fighter\"\n"
        "  position 3000 -1000 0\n"
        "  label \"a1\"\n"
        "create \"fighter\"\n"
        "  position -3000 -1000 0\n"
        "  label \"a2\"\n"
        "create \"turret\"\n"
        "  position 500 -1000 0\n"
        "  label \"friend\"\n");
    vm_run(&f.vm, 1);
    o = vm_find_label(&f.vm, "hero");
    {
        double pos[3] = { 100, -1000, 0 };
        double dir[3] = { 0, 1, 0 };
        VmProjectile *p;
        CHECK(vm_spawn_projectile_weapon(&f.vm, o,
                                         "SATLASER2", pos,
                                         dir, NULL),
              "spawn projectile for nearest");
        pos[0] = 5000;
        vm_spawn_projectile_weapon(&f.vm, o, "SATLASER2",
                                   pos, dir, NULL);
        target[0] = 0; target[1] = -1000; target[2] = 0;
        p = vm_nearest_projectile(&f.vm, target);
        CHECK(p && p->pos[0] == 100,
              "nearest projectile picks closest live");
        p->lifetime = 0;
        p = vm_nearest_projectile(&f.vm, target);
        CHECK(p && p->pos[0] == 5000,
              "nearest projectile skips dead lifetime");
    }
    {
        long before = f.vm.stats.projectiles_spawned;
        int found = 0;
        vm_smart_fire(&f.vm, o);
        CHECK(f.vm.stats.projectiles_spawned == before + 2,
              "SMART spawns on enemies only");
        for (i = 0; i < VM_PROJECTILE_POOL; i++) {
            VmProjectile *p = &f.vm.projectiles[i];
            if (p->active && p->pos[1] == -1500 &&
                p->vel[1] > 0)
                found++;
        }
        CHECK(found == 2,
              "SMART spawns 500 above, falling down");
    }
    fixture_free(&f);

    /* take_to carry 0x00444710: pod follows rope end,
     * releases near destination, rope 2 -> 3. */
    fixture_init(&f);
    fixture_run(&f,
        "create \"crate\"\n"
        "  position 0 -1000 0\n"
        "  label \"pod\"\n"
        "  task\n"
        "    take_to 0 -1000 5000\n"
        "    set_flag 7\n"
        "  end\n");
    /* bepod has already set rope state 2 in retail flow. */
    f.vm.rope_state = 2;
    f.vm.rope_pos[13][0] = 100;
    f.vm.rope_pos[13][1] = -1200;
    f.vm.rope_pos[13][2] = 200;
    vm_run(&f.vm, 1);
    o = vm_find_label(&f.vm, "pod");
    CHECK(o && o->pos[0] == 100 && o->pos[1] == -1200 &&
          o->pos[2] == 200, "take_to pod follows rope end");
    f.vm.rope_pos[13][0] = 0;
    f.vm.rope_pos[13][2] = 4900;
    f.vm.rope_vel[13][0] = 3;
    vm_run(&f.vm, 3);
    CHECK(f.vm.rope_state == 3 &&
          (f.vm.flags & (1u << 7)) != 0,
          "take_to releases and completes");
    fixture_free(&f);

    /* land 0x0048d0e0 via horizontal steer + settle. */
    fixture_init(&f);
    fixture_run(&f,
        "create \"fighter\"\n"
        "  position 0 -1000 0\n"
        "  label \"lander\"\n"
        "  task\n"
        "    land 0 0 3000\n"
        "    set_flag 9\n"
        "  end\n");
    for (i = 0; i < 3000 &&
                !(f.vm.flags & (1u << 9)); i++)
        vm_run(&f.vm, 1);
    o = vm_find_label(&f.vm, "lander");
    CHECK((f.vm.flags & (1u << 9)) != 0 && o &&
          fabs(o->pos[2] - 3000) < 500 &&
          fabs(o->pos[1]) < 500,
          "land steers, settles, completes");
    fixture_free(&f);

    /* Closest-enemy grid 0x00479fd0: invulnerable near
     * enemy skipped. */
    fixture_init(&f);
    fixture_run(&f,
        "create \"fighter\"\n"
        "  position 0 -1000 900\n"
        "  label \"near\"\n"
        "create \"fighter\"\n"
        "  position 0 -1000 4000\n"
        "  label \"far\"\n"
        "create \"turret\"\n"
        "  position 0 -1000 0\n"
        "  label \"atk\"\n"
        "  armed_with \"PURPLE LASER\" rate 6\n"
        "  task\n"
        "    attack\n"
        "  end\n");
    vm_run(&f.vm, 1);
    o = vm_find_label(&f.vm, "near");
    o2 = vm_find_label(&f.vm, "far");
    o3 = vm_find_label(&f.vm, "atk");
    if (o)
        o->invulnerable = 1;
    vm_run(&f.vm, 2);
    CHECK(o3 && o3->target == o2,
          "closest enemy skips invulnerable");
    fixture_free(&f);
    printf("batch35 core tests ok\n");
}

static void batch36_core_tests(void)
{
    Fixture f;
    VmObject *o;
    VmWorld w;
    VecPhrase v;
    double out[3];
    AscArg args[5];
    int idx;

    /* Pitch override (0x004351e0 sets 15): altitude hold
     * decrements instead of writing pitch. */
    fixture_init(&f);
    fixture_run(&f,
        "create \"fighter\"\n"
        "  position 100000 -500 100000\n"
        "  label \"alien\"\n"
        "  settrail at 0 0 -50\n"
        "create \"hero1\"\n"
        "  position 100000 -1000 100000\n"
        "  label \"hero\"\n");
    vm_run(&f.vm, 1);
    o = vm_find_label(&f.vm, "alien");
    CHECK(o != NULL, "batch36 fixture");
    o->pitch_override = 15;
    o->pitch_in = 0.5;
    vm_altitude_hold(&f.vm, o, 2000, 9000);
    CHECK(o->pitch_override == 14 && o->pitch_in == 0.5,
          "pitch override decrements, pitch untouched");
    o->pitch_override = 0;
    vm_altitude_hold(&f.vm, o, 2000, 9000);
    CHECK(o->pitch_in != 0.5,
          "altitude hold writes pitch at override 0");

    /* Single trail 0x00435440: head size 7 white, older
     * nodes fade 0xdc/256 per shift. */
    o->ntrails = 1;
    o->trail_hist_n[0] = 0;
    vm_env_step(&f.vm);
    CHECK(o->trail_hist_n[0] == 1 &&
          o->trail_size[0][0] == 7.0 &&
          o->trail_col[0][0] == 0xffffffu,
          "trail head node size 7 white");
    o->pos[0] += 100;
    vm_env_step(&f.vm);
    CHECK(o->trail_hist_n[0] == 2 &&
          o->trail_col[0][1] == 0xdbdbdbu,
          "trail node colour fades 0xdc/256");

    /* Generation point RAND (case 11 + human scans
     * 0x00471210/0x00471360): radius 7000 from the hero,
     * clamped into [27000,331400], y = ground - 700. */
    o = vm_find_label(&f.vm, "hero");
    if (o)
        o->hero = 1;
    memset(args, 0, sizeof args);
    args[0].kind = ASC_ARG_WORD; args[0].text = "at";
    args[1].kind = ASC_ARG_WORD; args[1].text = "generation";
    args[2].kind = ASC_ARG_WORD; args[2].text = "point";
    args[3].kind = ASC_ARG_WORD; args[3].text = "RAND";
    idx = 0;
    memset(&v, 0, sizeof v);
    CHECK(vec_parse_args(args, 4, &idx, &v) &&
          v.kind == VEC_GENERATION_RAND,
          "generation point RAND parses as RAND kind");
    w = vm_default_world(&f.vm);
    CHECK(vm_vec_resolve(&v, &w, out) &&
          out[0] >= 27000 && out[0] <= 331400 &&
          out[2] >= 27000 && out[2] <= 331400 &&
          out[1] <= -700,
          "generation RAND clamped, ground-700");
    vec_phrase_clear(&v);
    fixture_free(&f);
    printf("batch36 core tests ok\n");
}


static void batch37_core_tests(void)
{
    Fixture f;
    VmObject *o, *crate;
    double target[3];
    VmTaskNode node;
    FILE *tf;
    int i;

    /* Terrain normals 0x0042de60 + cutland/waterfill
     * 0x00405950/0x00405d10: slope heights h = -10*x. */
    fixture_init(&f);
    tf = fopen("/tmp/incoming-test-heights.bin", "wb");
    CHECK(tf != NULL, "batch37 height temp file");
    if (tf) {
        int x, z;
        for (x = 0; x < 513; x++)
            for (z = 0; z < 513; z++) {
                short h = (short)(-10 * x);
                fwrite(&h, 2, 1, tf);
            }
        fclose(tf);
        CHECK(vm_terrain_load(&f.vm,
                              "/tmp/incoming-test-heights.bin",
                              NULL, NULL),
              "batch37 terrain load");
        CHECK(f.vm.terrain.normals != NULL,
              "terrain normal table built");
        if (f.vm.terrain.normals) {
            const float *n =
                &f.vm.terrain.normals[(256 * 513 + 256) * 3];
            double len = sqrt((double)n[0] * n[0] +
                              (double)n[1] * n[1] +
                              (double)n[2] * n[2]);
            CHECK(len > 0.99 && len < 1.01 && n[0] > 0 &&
                  n[1] < 0 && fabs(n[2]) < 0.01,
                  "slope normal unit, +x tilt, -y up");
        }
        f.vm.terrain.tiles = calloc(128 * 128, 2);
        /* Square range from x alone: x 0..22400 ->
         * tiles 0..3 (22400/2800=8, >>1 = 4).  Heights
         * at tile 0 samples 0..4: 0..-40, all >= -100,
         * so cutland sets bit 0x10; level 10: none
         * above, waterfill clears 0x20. */
        vm_terrain_mark_tiles(&f.vm, 0, 0, 0, 22400, 99999,
                              -100);
        CHECK((f.vm.terrain.tiles[0] & 0x10) != 0,
              "cutland sets bit 0x10 above level");
        vm_terrain_mark_tiles(&f.vm, 1, 0, 0, 22400, 0, 10);
        CHECK((f.vm.terrain.tiles[0] & 0x20) == 0,
              "waterfill clears bit 0x20 below level");
        vm_terrain_mark_tiles(&f.vm, 1, 0, 0, 22400, 0, -100);
        CHECK((f.vm.terrain.tiles[0] & 0x20) != 0,
              "waterfill sets bit 0x20 any above level");
        vm_terrain_mark_tiles(&f.vm, 0, 0, 0, 22400, 0, 10);
        CHECK((f.vm.terrain.tiles[0] & 0x10) == 0,
              "cutland clears bit 0x10 below level");
    }
    fixture_free(&f);

    /* Player-state broadcast 0x0042a030 mapping + skips,
     * side propagation 0x00488600 via fixed_to, ground
     * detour 0x004343e0. */
    fixture_init(&f);
    fixture_run(&f,
        "create \"hero1\"\n"
        "  position 100000 0 100000\n"
        "  label \"hero\"\n"
        "create \"crate\"\n"
        "  position 101000 -1000 100000\n"
        "  label \"block\"\n"
        "create \"fighter\"\n"
        "  position 100500 -500 100000\n"
        "  label \"attached\"\n"
        "  fixed_to \"block\" at 0 0 0\n");
    vm_run(&f.vm, 1);
    o = vm_find_label(&f.vm, "hero");
    crate = vm_find_label(&f.vm, "block");
    CHECK(o && crate, "batch37 fixture objects");
    o->hero = 1;
    o->body_state = 0;
    CHECK(vm_player_state_broadcast(&f.vm, 3) == 1 &&
          o->body_state == 1 && o->body_spin == 0.025,
          "broadcast pending 3 -> state 1 spin 0.025");
    o->body_state = 8;
    vm_player_state_broadcast(&f.vm, 2);
    CHECK(o->body_state == 8,
          "broadcast skips state 8 bodies");
    o->body_state = 5;
    CHECK(vm_player_state_broadcast(&f.vm, 11) == 99 &&
          o->body_state == 13 && o->body_state_prev == 5 &&
          o->body_spin == 0.02,
          "broadcast pending 11 -> state 13");
    CHECK(vm_player_state_broadcast(&f.vm, 42) == -1,
          "broadcast unknown pending rejected");
    /* fixed_to copied the crate's side (human) onto the
     * fighter (aliens). */
    {
        VmObject *att = vm_find_label(&f.vm, "attached");
        CHECK(att && crate &&
              vm_object_side(att) == vm_object_side(crate),
              "fixed_to propagates master side");
    }
    /* Detour: crate top (-1000) blocks the +x path. */
    memset(&node, 0, sizeof node);
    target[0] = 104000;
    target[1] = 0;
    target[2] = 100000;
    o->pos[0] = 100000;
    o->pos[1] = 0;
    o->pos[2] = 100000;
    CHECK(vm_ground_detour_steer(&f.vm, o, &node,
                                 target) > 0 &&
          node.has_stored,
          "detour waypoint stored when blocked");
    crate->pos[1] = 5000; /* top below body: clear */
    {
        VmObject *att = vm_find_label(&f.vm, "attached");
        if (att)
            att->pos[1] = 5000;
    }
    CHECK(vm_ground_detour_steer(&f.vm, o, &node,
                                 target) > 0 &&
          !node.has_stored,
          "detour clear path, no waypoint");
    target[0] = 100500;
    CHECK(vm_ground_detour_steer(&f.vm, o, &node,
                                 target) == 0 &&
          o->throttle == 0,
          "detour arrival within 750 zeroes inputs");
    (void)i;
    fixture_free(&f);
    printf("batch37 core tests ok\n");
}


static void batch39_core_tests(void)
{
    Fixture f;
    VmObject *hero, *o, *near_o;
    VmType *t;
    char buf[512];
    double pos[3] = { 0, -1000, 0 };

    /* Texture flag word + polyline record (0x00480520 /
     * 0x00406580). */
    fixture_init(&f);
    t = vm_types_find(&f.types, "tex39");
    CHECK(t && t->texture_flags == (8u | 2u),
          "texture transparent|alphabright, nomipmap clears");
    CHECK(t && t->texture_level == 0xff, "texture low level");
    t = vm_types_find(&f.types, "line39");
    CHECK(t && t->has_polyline &&
          t->polyline_point[0] == 10 &&
          t->polyline_point[2] == 30 &&
          t->polyline_colour[0] == 0x80808080u,
          "polyline point + default colour");
    fixture_free(&f);

    /* Closest attacker / usable scans (0x00494490 /
     * 0x00494610) and debug stats (0x004213a0). */
    fixture_init(&f);
    fixture_run(&f,
        "create \"hero1\"\n"
        "  position 0 -1000 0\n"
        "  label \"hero\"\n"
        "create \"fighter\"\n"
        "  position 500 -1000 0\n"
        "  label \"far\"\n"
        "  attacking\n"
        "create \"fighter\"\n"
        "  position 100 -1000 0\n"
        "  label \"near\"\n"
        "create \"pad26\"\n"
        "  position 200 -1000 0\n"
        "  label \"pad\"\n"
        "  usable\n");
    vm_run(&f.vm, 2);
    hero = vm_find_label(&f.vm, "hero");
    near_o = vm_find_label(&f.vm, "near");
    if (near_o)
        near_o->team_gate |= 0x400;
    o = vm_closest_attacker(&f.vm, hero, 1000);
    CHECK(o == near_o, "closest attacker is nearest 0x400");
    CHECK(vm_closest_attacker(&f.vm, hero, 50) == NULL,
          "closest attacker range gate");
    o = vm_closest_usable(&f.vm, pos);
    CHECK(o && o->label && strcmp(o->label, "pad") == 0,
          "closest usable pad");
    CHECK(vm_debug_stats(&f.vm, buf, sizeof buf) > 0 &&
          strstr(buf, "total bads") != NULL,
          "debug stats text");
    fixture_free(&f);

    /* Power-up generate: bare kind resolves, colour set,
     * waypoint placed, collect retargets waypoint to the
     * nearest same-subgroup body (0x00495120/0x00495da0). */
    fixture_init(&f);
    fixture_run(&f,
        "create \"hero1\"\n"
        "  position 0 -1000 0\n"
        "  label \"hero\"\n"
        "  task\n"
        "    playercontrols\n"
        "  end\n"
        "create \"pu39\"\n"
        "  position 5000 -1000 0\n"
        "  label \"pu\"\n"
        "  task\n"
        "    power_up EXTRA\n"
        "  end\n"
        "create \"pu39\"\n"
        "  position 6000 -1000 0\n"
        "  label \"next\"\n");
    vm_run(&f.vm, 3);
    o = vm_find_label(&f.vm, "pu");
    CHECK(o && o->has_colour, "power_up colour set");
    CHECK(f.vm.has_waypoint && f.vm.waypoint[0] == 5000,
          "waypoint on power_up");
    hero = vm_find_label(&f.vm, "hero");
    if (hero) {
        hero->pos[0] = 5000;
        hero->player_index = 0;
    }
    vm_run(&f.vm, 3);
    CHECK(f.vm.stats.powerups_collected == 1,
          "power_up collected");
    CHECK(f.vm.has_waypoint && f.vm.waypoint[0] == 6000,
          "waypoint retargeted to next subgroup body");
    fixture_free(&f);
    printf("batch39: texture/polyline/scans/powerup/debug ok\n");
}

static void batch40_core_tests(void)
{
    Fixture f;
    VmObject *hero, *mate, *alien, *eng;
    char buf[1024];
    double pt[3], dx, dz;

    /* Debug side hitpoint totals 0x0047a150, respawn
     * point 0x004849d0, PlaneEngine detach 0x0043cac0,
     * timed-mode countdown 0x0045de90. */
    fixture_init(&f);
    fixture_run(&f,
        "create \"hero1\"\n"
        "  position 50000 -1000 50000\n"
        "  label \"hero\"\n"
        "create \"hero1\"\n"
        "  position 60000 -1000 60000\n"
        "  label \"mate\"\n"
        "create \"fighter\"\n"
        "  position 70000 -1000 70000\n"
        "  label \"alien\"\n"
        "create \"eng26\"\n"
        "  position 51000 -1000 51000\n"
        "  label \"eng\"\n");
    vm_run(&f.vm, 1);
    hero = vm_find_label(&f.vm, "hero");
    mate = vm_find_label(&f.vm, "mate");
    alien = vm_find_label(&f.vm, "alien");
    eng = vm_find_label(&f.vm, "eng");
    CHECK(hero && mate && alien && eng, "batch40 fixture");
    if (!hero || !mate || !alien || !eng) {
        fixture_free(&f);
        return;
    }
    hero->hero = 1;
    mate->hero = 1;
    f.vm.hero = hero;
    CHECK(vm_debug_stats(&f.vm, buf, sizeof buf) > 0 &&
          strstr(buf, "human hitpoints 900") != NULL &&
          strstr(buf, "alien hitpoints 30") != NULL,
          "debug side hitpoint totals");
    CHECK(vm_respawn_point(&f.vm, pt) == 1,
          "respawn point found");
    dx = pt[0] - mate->pos[0];
    dz = pt[2] - mate->pos[2];
    CHECK(fabs(sqrt(dx * dx + dz * dz) - 7000.0) < 1.0,
          "respawn radius 7000 from other human");
    mate->hero = 0;
    CHECK(vm_respawn_point(&f.vm, pt) == 0,
          "respawn needs another human");
    mate->hero = 1;

    /* Detach: kind other + fixed_to, hp below 450. */
    eng->type->has_dynamics = 1;
    eng->type->dyn.kind = DYN_OTHER;
    eng->fixed_to = malloc(5);
    strcpy(eng->fixed_to, "hero");
    eng->docked_to = hero;
    f.vm.difficulty = 2;
    eng->hitpoints = 400;
    vm_run(&f.vm, 2);
    CHECK(eng->fixed_to == NULL && eng->docked_to == NULL,
          "PlaneEngine detaches kind other");
    CHECK(eng->hitpoints == -1, "detach flameout hp");

    /* Timed-mode countdown: format, warning, expiry. */
    vm_set_game_time_limit(&f.vm, 65);
    vm_format_game_time(&f.vm, buf, sizeof buf);
    CHECK(strcmp(buf, "1:05:00") == 0, "game time h:mm:ss");
    vm_set_game_time_limit(&f.vm, 1);
    vm_format_game_time(&f.vm, buf, sizeof buf);
    CHECK(strcmp(buf, "1:00") == 0, "game time m:ss");
    CHECK(vm_game_time_remaining_sec(&f.vm) == 60,
          "game time remaining");
    vm_set_game_time_limit(&f.vm, 2);
    f.vm.game_time_elapsed = f.vm.game_time_limit - 61 * 30;
    vm_run(&f.vm, 61);
    CHECK(f.vm.present.speech_name &&
          strcmp(f.vm.present.speech_name, "time low") == 0,
          "time low warning below 60 s");
    f.vm.game_time_elapsed = f.vm.game_time_limit - 1;
    vm_run(&f.vm, 2);
    CHECK(f.vm.game_time_expired == 1 &&
          f.vm.present.speech_name &&
          strcmp(f.vm.present.speech_name, "time out") == 0,
          "time out expiry");
    vm_set_game_time_limit(&f.vm, 0);
    CHECK(vm_game_time_remaining_sec(&f.vm) == 0 &&
          !f.vm.game_time_expired, "game time disarm");
    fixture_free(&f);
    printf("batch40: debug hp/respawn/detach/countdown ok\n");
}

static void batch45_input_fileio_tests(void)
{
    InputState in;
    unsigned char btn[INPUT_JOY_BUTTONS];
    int povs[INPUT_JOY_POVS] = { -1, -1, -1, -1 };
    /* retail binding order: fire, secondary, speed-up,
     * speed-down, roll+, roll-; codes >=256 are buttons */
    int bindings[6] = { 256, 257, 258, 259, 260, 261 };
    unsigned bits;
    memset(btn, 0, sizeof btn);
    memset(&in, 0xaa, sizeof in);
    CHECK(input_init(&in) == 1 && in.ready &&
          in.joystick_count == 0, "input init");
    CHECK(input_joystick_register(&in, "CH Flightstick",
                                  8, 1, 1) == 0,
          "joystick register");
    CHECK(in.joystick_profile == 0, "profile from device");
    CHECK(input_joystick_prepare(&in, 0) == 1 &&
          in.joystick[0].acquired, "joystick prepare");
    CHECK(input_joystick_prepare(&in, 3) == 0,
          "prepare absent slot");
    /* axis normalise: centre/deadzone/ends (0x0043e460) */
    CHECK(fabs(input_axis_normalize(0, -1000, 1000, 0.2)) <
          1e-9, "axis centre");
    CHECK(fabs(input_axis_normalize(100, -1000, 1000, 0.2)) <
          1e-9, "axis inside deadzone");
    CHECK(fabs(input_axis_normalize(1000, -1000, 1000, 0.2) -
               1.0) < 1e-9, "axis full +");
    CHECK(fabs(input_axis_normalize(-1000, -1000, 1000, 0.2) +
               1.0) < 1e-9, "axis full -");
    CHECK(fabs(input_axis_normalize(600, -1000, 1000, 0.2) -
               0.5) < 1e-9, "axis rescale");
    /* poll: fire+roll- buttons, POV up-right diagonal,
     * full right / full up (raw y negated) */
    btn[0] = 1; btn[5] = 1;
    povs[0] = 4500;
    bits = input_joystick_poll(&in, 0, 1000, -1000, btn,
                               povs, bindings);
    CHECK(bits == (INPUT_JOY_FIRE | INPUT_JOY_ROLL_NEG |
                   INPUT_JOY_SPEED_UP),
          "poll bits fire/roll-/pov diagonal");
    CHECK(in.joystick[0].buttons[0] == 0x80,
          "button new-press byte");
    CHECK(fabs(in.joystick[0].axis_x - 1.0) < 1e-9 &&
          fabs(in.joystick[0].axis_y - 1.0) < 1e-9,
          "poll axes");
    bits = input_joystick_poll(&in, 0, 0, 0, btn, povs,
                               bindings);
    CHECK(in.joystick[0].buttons[0] == 0x81,
          "button held byte");
    btn[0] = 0;
    povs[0] = -1;
    bits = input_joystick_poll(&in, 0, 0, 0, btn, povs,
                               bindings);
    CHECK(!(bits & INPUT_JOY_FIRE) &&
          in.joystick[0].buttons[0] == 0, "button released");
    /* keyboard binding code <256 */
    {
        int kb[6] = { 30, -1, -1, -1, -1, -1 };
        input_key_event(&in, 30, 1);
        bits = input_joystick_poll(&in, 0, 0, 0, btn,
                                   povs, kb);
        CHECK(bits == INPUT_JOY_FIRE, "keyboard binding");
        input_key_event(&in, 30, 0);
    }
    /* keyboard acquire clears keys (0x0043d6c0) */
    input_key_event(&in, 31, 1);
    CHECK(input_keyboard_acquire(&in) == 1 &&
          !input_key_down(&in, 31), "keyboard acquire clears");
    CHECK(input_keyboard_unacquire(&in) == 0,
          "keyboard unacquire");
    /* force gain + play + dispatcher */
    CHECK(input_force_set_gain(&in, 5000) == 5000,
          "force gain");
    CHECK(input_force_set_gain(&in, 99999) == 10000,
          "force gain clamp");
    CHECK(input_force_play(&in, 4, 60, 0) == 1 &&
          in.joystick[0].force_magnitude == 6000,
          "force play magnitude x100");
    CHECK(input_force_play(&in, 0x10, 500, 0) == 1 &&
          in.joystick[0].force_magnitude == 100,
          "force constant clamp quirk");
    CHECK(input_force_play(&in, 3, 10, 0) == 0,
          "force unknown case");
    CHECK(input_force_trigger(&in, 1, 0, 0, 1) == 0,
          "trigger case1 no-op");
    CHECK(input_force_trigger(&in, 2, 0, 0, 1) == 1 &&
          in.joystick[0].force_magnitude == 10000,
          "trigger case2 magnitude 100");
    CHECK(input_force_trigger(&in, 4, 0, 2, 1) == 1 &&
          in.joystick[0].force_magnitude == 10000,
          "trigger table magnitude");
    CHECK(input_force_trigger(&in, 4, 0, 2, 0) == 0,
          "trigger gated off");
    input_shutdown(&in);
    CHECK(!in.ready && in.joystick_count == 0 &&
          input_force_play(&in, 4, 60, 0) == 0,
          "shutdown clears registry");

    /* file/io cluster (0x00448xxx) */
    {
        const char *path = "batch45-fileio.tmp";
        char buf[16];
        char *all;
        long n = -2;
        FILE *f;
        CHECK(fileio_write_all(path, "hello world", 11) == 1,
              "write_all");
        f = fopen(path, "rb");
        CHECK(f != NULL, "reopen");
        if (f) {
            CHECK(fgetc(f) == 'h', "first byte");
            CHECK(fileio_size(f) == 11, "fileio_size");
            CHECK(ftell(f) == 1, "size restores position");
            fclose(f);
        }
        memset(buf, 0, sizeof buf);
        CHECK(fileio_read_into(path, buf, 5) == 5 &&
              memcmp(buf, "hello", 5) == 0, "read_into cap");
        memset(buf, 0, sizeof buf);
        CHECK(fileio_read_into(path, buf, 16) == 11 &&
              memcmp(buf, "hello world", 11) == 0,
              "read_into whole");
        memset(buf, 0, sizeof buf);
        CHECK(fileio_read_exact(path, buf, 5) == 5 &&
              memcmp(buf, "hello", 5) == 0, "read_exact");
        all = fileio_read_all(path, &n);
        CHECK(all && n == 11 &&
              strcmp(all, "hello world") == 0,
              "read_all + NUL");
        free(all);
        CHECK(fileio_read_all("batch45-no-such-file.tmp",
                              NULL) == NULL,
              "read_all missing");
        CHECK(fileio_read_into("batch45-no-such-file.tmp",
                               buf, 4) == -1,
              "read_into missing");
        remove(path);
    }
    printf("batch45: input registry/poll/force + fileio ok\n");
}

static void batch46_fileio_tests(void)
{
    const char *path = "batch46-fileio.tmp";
    char buf[64];
    FILE *f;
    FileioGlobal g;
    FileioConfigToggles t;
    AscReader r;
    AscIncludeStack st;
    char tok[32];
    int i;

    /* fopen/fclose wrappers + formatted write */
    CHECK(fileio_writef(path, "fps %d %.1f", 30, 29.5) == 1,
          "writef");
    memset(buf, 0, sizeof buf);
    CHECK(fileio_read_into(path, buf, sizeof buf) == 11 &&
          strcmp(buf, "fps 30 29.5") == 0, "writef content");
    f = fileio_open(path, "rb");
    CHECK(f != NULL && fileio_close(f) == 0, "open/close");
    CHECK(fileio_open("batch46-no-such.tmp", "rb") == NULL,
          "open missing");
    remove(path);

    /* debug xcopy gate: no shell, gate reported */
    CHECK(fileio_debug_copy("wavs/x.wav", 0) == 0, "xcopy off");
    CHECK(fileio_debug_copy("wavs/x.wav", 0x02000000u) == 1,
          "xcopy gate");

    /* global.dat flush: dirty rewrites header at 0 */
    g.fp = fopen(path, "w+b");
    g.dirty = 1;
    CHECK(g.fp != NULL, "global open");
    if (g.fp) {
        fwrite("0123456789", 1, 10, g.fp);
        CHECK(fileio_global_flush(&g, "HDR!", 4) == 1 &&
              g.fp == NULL, "global flush dirty");
        memset(buf, 0, sizeof buf);
        CHECK(fileio_read_into(path, buf, sizeof buf) == 10 &&
              memcmp(buf, "HDR!456789", 10) == 0,
              "global header rewritten");
    }
    g.fp = fopen(path, "w+b");
    g.dirty = 0;
    CHECK(g.fp && fileio_global_flush(&g, "XXXX", 4) == 0,
          "global flush clean");
    memset(buf, 0, sizeof buf);
    CHECK(fileio_read_into(path, buf, sizeof buf) == 0,
          "global clean no write");
    remove(path);

    /* config bitfield translate */
    fileio_config_translate(0x7001fu | 0x80u, 0, 0, &t);
    for (i = 0; i < 9; i++)
        CHECK(t.toggle[i] == 1, "config all on");
    fileio_config_translate(0, 0, 0, &t);
    for (i = 0; i < 9; i++)
        CHECK(t.toggle[i] == 0, "config all off");
    CHECK(t.extra_efa74 == 1 && t.extra_efaf0 == 1 &&
          t.extra_efaec == 0, "config extras default");
    fileio_config_translate(0x7001fu, 0x337u, 0x200u, &t);
    CHECK(t.toggle[0] == 0 && t.toggle[1] == 0 &&
          t.toggle[2] == 0 && t.toggle[3] == 0 &&
          t.toggle[4] == 1, "config flags2 clears");
    CHECK(t.extra_efaec == 1 && t.extra_efa74 == 0 &&
          t.extra_efaf0 == 0, "config extras set");
    CHECK(t.extra_ec014 == 1 && t.extra_ec010 == 1 &&
          t.extra_ba7d0_clear == 1, "config flags3 arm");

    /* nested include push/pop, cap 4 */
    CHECK(fileio_write_all(path, "included_token rest", 19) == 1,
          "include file");
    asc_reader_init(&r, "  # comment\nparent_token", "parent");
    memset(&st, 0, sizeof st);
    CHECK(asc_include_push(&r, &st, path) == 1 && st.depth == 1,
          "include push");
    CHECK(asc_get_token(&r, tok, sizeof tok) &&
          strcmp(tok, "included_token") == 0, "include token");
    CHECK(asc_include_pop(&r, &st) == 1 && st.depth == 0,
          "include pop");
    CHECK(asc_get_token(&r, tok, sizeof tok) &&
          strcmp(tok, "parent_token") == 0, "parent restored");
    for (i = 0; i < ASC_INCLUDE_MAX; i++)
        CHECK(asc_include_push(&r, &st, path) == 1,
              "include nest");
    CHECK(asc_include_push(&r, &st, path) == 0,
          "include cap 4");
    while (asc_include_pop(&r, &st)) {
    }
    CHECK(asc_include_push(&r, &st, "batch46-no-such.tmp") == 0,
          "include missing");
    remove(path);
    printf("batch46: fileio remainder + include stack ok\n");
}

static void batch55_respawn_tests(void)
{
    Fixture f;
    VmObject *hero, *mate;
    int i, saw_reload;

    /* Single player: hero death -> state 8 for 150
     * frames, lives--, then snapshot reload request. */
    fixture_init(&f);
    fixture_run(&f,
        "create \"hero1\"\n"
        "  position 50000 -1000 50000\n"
        "  label \"hero\"\n"
        "create \"hero1\"\n"
        "  position 60000 -1000 60000\n"
        "  label \"mate\"\n");
    vm_run(&f.vm, 1);
    hero = vm_find_label(&f.vm, "hero");
    mate = vm_find_label(&f.vm, "mate");
    CHECK(hero && mate, "batch55 fixture");
    if (!hero || !mate) {
        fixture_free(&f);
        return;
    }
    hero->hero = 1;
    mate->hero = 1;
    f.vm.hero = hero;
    f.vm.lives = 2;
    vm_damage_object(&f.vm, hero, 100000);
    CHECK(hero->destroyed, "hero destroyed by damage");
    vm_run(&f.vm, 1);
    CHECK(f.vm.respawn_active && f.vm.respawn_timer == 150,
          "state-8 countdown starts at 150");
    CHECK(f.vm.lives == 1, "single-player death lives--");
    CHECK(hero->body_state == 8, "player state 8");
    saw_reload = 0;
    for (i = 0; i < 200 && !f.vm.reload_pending; i++) {
        int e;
        vm_run(&f.vm, 1);
        for (e = 0; e < f.vm.present.nevents; e++)
            if (f.vm.present.events[e].kind ==
                PRES_RESPAWN_RELOAD)
                saw_reload = 1;
        vm_present_clear_events(&f.vm);
    }
    CHECK(f.vm.reload_pending && saw_reload,
          "lives remain: snapshot reload requested");
    CHECK(!f.vm.game_over, "not game over with lives left");
    fixture_free(&f);

    /* Single player, last life: game over, no reload. */
    fixture_init(&f);
    fixture_run(&f,
        "create \"hero1\"\n"
        "  position 50000 -1000 50000\n"
        "  label \"hero\"\n");
    vm_run(&f.vm, 1);
    hero = vm_find_label(&f.vm, "hero");
    hero->hero = 1;
    f.vm.hero = hero;
    f.vm.lives = 1;
    vm_damage_object(&f.vm, hero, 100000);
    vm_run(&f.vm, 200);
    CHECK(f.vm.lives == 0 && f.vm.game_over &&
          !f.vm.reload_pending,
          "lives exhausted: game over");
    CHECK(f.vm.present.fail_complete,
          "game over completes fail flow");
    fixture_free(&f);

    /* INF LIVES cheat: no decrement. */
    fixture_init(&f);
    fixture_run(&f,
        "create \"hero1\"\n"
        "  position 50000 -1000 50000\n"
        "  label \"hero\"\n");
    vm_run(&f.vm, 1);
    hero = vm_find_label(&f.vm, "hero");
    hero->hero = 1;
    f.vm.hero = hero;
    f.vm.lives = 1;
    f.vm.cheats |= VM_CHEAT_INF_LIVES;
    vm_damage_object(&f.vm, hero, 100000);
    vm_run(&f.vm, 1);
    CHECK(f.vm.lives == 1, "INF LIVES: no decrement");
    fixture_free(&f);

    /* Multiplayer: death does not decrement; expiry
     * respawns in place near the other human with hp
     * and basis reset. */
    fixture_init(&f);
    fixture_run(&f,
        "create \"hero1\"\n"
        "  position 50000 -1000 50000\n"
        "  label \"hero\"\n"
        "create \"hero1\"\n"
        "  position 60000 -1000 60000\n"
        "  label \"mate\"\n");
    vm_run(&f.vm, 1);
    hero = vm_find_label(&f.vm, "hero");
    mate = vm_find_label(&f.vm, "mate");
    hero->hero = 1;
    mate->hero = 1;
    f.vm.hero = hero;
    f.vm.multiplayer = 1;
    f.vm.lives = 1;
    vm_damage_object(&f.vm, hero, 100000);
    vm_run(&f.vm, 1);
    CHECK(f.vm.respawn_active && f.vm.lives == 1,
          "multiplayer death keeps lives");
    vm_run(&f.vm, 200);
    CHECK(!hero->destroyed && hero->hitpoints > 0,
          "multiplayer respawn revives hero");
    CHECK(hero->body_state == 2 &&
          hero->forward[2] == 1 && hero->up[1] == 1,
          "respawn state/basis reset");
    {
        double dx = hero->pos[0] - mate->pos[0];
        double dz = hero->pos[2] - mate->pos[2];
        CHECK(fabs(sqrt(dx * dx + dz * dz) - 7000.0) < 1.0,
              "respawn radius 7000 from other human");
    }
    fixture_free(&f);

    /* Multiplayer, no lives: timer cleared, stays dead. */
    fixture_init(&f);
    fixture_run(&f,
        "create \"hero1\"\n"
        "  position 50000 -1000 50000\n"
        "  label \"hero\"\n");
    vm_run(&f.vm, 1);
    hero = vm_find_label(&f.vm, "hero");
    hero->hero = 1;
    f.vm.hero = hero;
    f.vm.multiplayer = 1;
    f.vm.lives = 0;
    f.vm.game_time_elapsed = 1234;
    vm_damage_object(&f.vm, hero, 100000);
    vm_run(&f.vm, 200);
    CHECK(hero->destroyed && f.vm.game_time_elapsed == 0,
          "multiplayer no lives: timer cleared, dead");
    fixture_free(&f);
    printf("batch55: respawn flow ok\n");
}

/* Batch 57: mid-phase snapshot fidelity.  Run a mission
 * with a spawning procedure, attacking alien, pause/
 * wait_until main stream and score/flags; snapshot at
 * frame 300, continue the reference run 600 frames, then
 * restore into a fresh VM and step the same 600: final
 * state must match exactly (doubles are %.17g). */
static const char *SNAP_MDL =
    "phasestart\n"
    "bonuspoints 250\n"
    "create \"hero1\"\n"
    "  position 0 -1000 8000\n"
    "  label \"hero\"\n"
    "  armed_with \"PURPLE LASER\" rate 6\n"
    "create \"fighter\"\n"
    "  position 0 -1000 0\n"
    "  label \"alien\"\n"
    "  armed_with \"PURPLE LASER\" rate 6\n"
    "  task\n"
    "    attack \"hero\"\n"
    "  end\n"
    "procedure \"spawner\"\n"
    "  pause 90\n"
    "  create \"fighter\"\n"
    "    position 3000 -1200 1000\n"
    "    label \"wave\"\n"
    "    armed_with \"PURPLE LASER\" rate 6\n"
    "    task\n"
    "      attack \"hero\"\n"
    "    end\n"
    "  set_flag 7\n"
    "end_procedure terminate after 3 loops\n"
    "pause 120\n"
    "set_flag 3\n"
    "wait_until framecount > 700\n"
    "bonuspoints 100\n"
    "set_flag 4\n";

static void batch57_snapshot_tests(void)
{
    Fixture a, b;
    const char *path = "batch57-snapshot.tmp";
    VmObject *oa, *ob;
    int level = -1, nins = -1, nprocs = -1, compared = 0;

    fixture_init(&a);
    fixture_run(&a, SNAP_MDL);
    a.vm.hero = vm_find_label(&a.vm, "hero");
    vm_run(&a.vm, 300);
    CHECK(vm_snapshot_write(path, &a.vm, 600),
          "snapshot write");
    CHECK(vm_snapshot_peek(path, &level, &nins, &nprocs) &&
          level == 600 && nins == a.vm.nins &&
          nprocs == a.vm.nprocs, "snapshot peek");
    vm_run(&a.vm, 600);

    fixture_init(&b);
    fixture_run(&b, SNAP_MDL);
    CHECK(vm_snapshot_read(path, &b.vm, &level) &&
          level == 600, "snapshot restore fresh vm");
    CHECK(b.vm.framecount == 300, "restored framecount");
    vm_run(&b.vm, 600);

    CHECK(a.vm.framecount == b.vm.framecount &&
          a.vm.main_pc == b.vm.main_pc &&
          a.vm.flags == b.vm.flags &&
          a.vm.present.score == b.vm.present.score &&
          a.vm.present.phase_count ==
              b.vm.present.phase_count &&
          a.vm.rand_state == b.vm.rand_state &&
          a.vm.nobjects == b.vm.nobjects,
          "snapshot determinism scalars");
    CHECK(a.vm.stats.shots_fired == b.vm.stats.shots_fired &&
          a.vm.stats.projectiles_hit ==
              b.vm.stats.projectiles_hit &&
          a.vm.stats.objects_created ==
              b.vm.stats.objects_created &&
          a.vm.stats.instructions_executed ==
              b.vm.stats.instructions_executed,
          "snapshot determinism stats");
    for (oa = a.vm.objects, ob = b.vm.objects; oa && ob;
         oa = oa->next, ob = ob->next) {
        compared++;
        CHECK(oa->id == ob->id &&
              oa->destroyed == ob->destroyed &&
              oa->hitpoints == ob->hitpoints &&
              oa->pos[0] == ob->pos[0] &&
              oa->pos[1] == ob->pos[1] &&
              oa->pos[2] == ob->pos[2] &&
              oa->vel[0] == ob->vel[0] &&
              oa->vel[1] == ob->vel[1] &&
              oa->vel[2] == ob->vel[2],
              "snapshot determinism object state");
        CHECK((oa->task == NULL) == (ob->task == NULL),
              "snapshot determinism task cursor");
        if (oa->task && ob->task)
            CHECK(strcmp(oa->task->cmd->keyword,
                         ob->task->cmd->keyword) == 0,
                  "snapshot determinism task keyword");
    }
    CHECK(compared == a.vm.nobjects && compared >= 4,
          "snapshot compared all objects");
    printf("batch57: snapshot frame %ld objects %d "
           "shots %ld hits %ld score %ld flags %u\n",
           a.vm.framecount, compared,
           a.vm.stats.shots_fired,
           a.vm.stats.projectiles_hit,
           a.vm.present.score, a.vm.flags);
    remove(path);
    fixture_free(&a);
    fixture_free(&b);

    /* Mismatched program: restore refuses before mutating. */
    fixture_init(&a);
    fixture_run(&a, SNAP_MDL);
    vm_run(&a.vm, 10);
    CHECK(vm_snapshot_write(path, &a.vm, 600),
          "snapshot write mismatch setup");
    fixture_init(&b);
    fixture_run(&b, "pause 5\nset_flag 1\n");
    CHECK(!vm_snapshot_read(path, &b.vm, NULL),
          "snapshot count mismatch refused");
    CHECK(b.vm.framecount == 0 && b.vm.nobjects == 0,
          "mismatch left vm untouched");
    remove(path);
    fixture_free(&a);
    fixture_free(&b);
    printf("batch57: snapshot fidelity ok\n");
}

/* Batch 59: textual .odl includes. */
static int batch59_resolve(void *ctx, const char *inc,
                           char *path, size_t path_size)
{
    (void)ctx;
    snprintf(path, path_size, "%s", inc);
    return 1;
}

static void batch59_include_tests(void)
{
    AscReader r;
    AscResult res;
    int inlined = -1, i, types = 0, spanned = 0;
    const char *inner = "batch59-inner.tmp";
    const char *mid = "batch59-mid.tmp";
    const char *body = "batch59-body.tmp";
    char text[512];

    /* Nested top-level splice: outer -> mid -> inner,
     * types land in textual order, include marked. */
    CHECK(fileio_write_all(inner,
              "type \"inner_t\" hitpoints 5\n", 27) == 1,
          "b59 inner file");
    snprintf(text, sizeof text,
             "include \"%s\"\ntype \"mid_t\" hitpoints 6\n",
             inner);
    CHECK(fileio_write_all(mid, text, strlen(text)) == 1,
          "b59 mid file");
    snprintf(text, sizeof text,
             "include \"%s\"\ntype \"outer_t\" hitpoints 7\n",
             mid);
    asc_reader_init(&r, text, "outer");
    asc_result_init(&res);
    CHECK(asc_parse_odl_with_includes(&r, &res, batch59_resolve,
                                      NULL, &inlined) == 1,
          "b59 nested parse");
    CHECK(inlined == 2, "b59 inlined count");
    for (i = 0; i < res.ncommands; i++)
        if (strcmp(res.commands[i]->keyword, "type") == 0)
            types++;
    CHECK(types == 3, "b59 three types spliced");
    CHECK(res.ncommands > 2 &&
          strcmp(res.commands[2]->keyword, "type") == 0 &&
          res.commands[2]->nargs > 0 &&
          strcmp(res.commands[2]->args[0].text, "inner_t") == 0,
          "b59 textual order");
    asc_result_free(&res);

    /* Type body spans the include boundary. */
    CHECK(fileio_write_all(body, "hitpoints 42\n", 13) == 1,
          "b59 body file");
    snprintf(text, sizeof text,
             "type \"span_t\" include \"%s\" points 3\n"
             "type \"next_t\" hitpoints 1\n", body);
    asc_reader_init(&r, text, "span");
    asc_result_init(&res);
    CHECK(asc_parse_odl_with_includes(&r, &res, batch59_resolve,
                                      NULL, &inlined) == 1,
          "b59 span parse");
    if (res.ncommands >= 1)
        for (i = 0; i < res.commands[0]->nchildren; i++)
            if (strcmp(res.commands[0]->children[i]->keyword,
                       "hitpoints") == 0)
                spanned = 1;
    CHECK(spanned && res.ncommands == 2, "b59 body spanned");
    asc_result_free(&res);

    /* Missing include fails; plain parse still records. */
    asc_reader_init(&r, "include \"batch59-no-such.tmp\"\n",
                    "missing");
    asc_result_init(&res);
    CHECK(asc_parse_odl_with_includes(&r, &res, batch59_resolve,
                                      NULL, NULL) == 0,
          "b59 missing fails");
    asc_result_free(&res);
    asc_reader_init(&r, "include \"batch59-no-such.tmp\"\n",
                    "record");
    asc_result_init(&res);
    CHECK(asc_parse_odl(&r, &res) == 1 && res.ncommands == 1,
          "b59 plain records");
    asc_result_free(&res);
    remove(inner);
    remove(mid);
    remove(body);
    printf("batch59: textual odl includes ok\n");
}


int main(void)
{
    input_tests();
    handler_tests();
    damage_tests();
    combat_tests();
    pickup_tests();
    batch15_depth_tests();
    batch19_smoke_tests();
    batch21_order_tests();
    batch22_battlescape_tests();
    batch25_operate_tests();
    batch26_operate_tests();
    batch27_core_tests();
    batch29_core_tests();
    batch30_core_tests();
    batch33_core_tests();
    batch34_core_tests();
    batch35_core_tests();
    batch36_core_tests();
    batch37_core_tests();
    batch39_core_tests();
    batch40_core_tests();
    batch45_input_fileio_tests();
    batch46_fileio_tests();
    batch55_respawn_tests();
    batch57_snapshot_tests();
    batch59_include_tests();
    /* Batch 64 demo PAD roundtrip. */
    {
        Demo d, e;
        VmInput in, out;
        int i;
        demo_init(&d); demo_init(&e);
        for (i = 0; i < 100; i++) {
            memset(&in, 0, sizeof in);
            in.axis_x = i / 100.0 - 0.5;
            in.axis_y = 0.25;
            in.buttons = (i % 3) ? VM_BTN_FIRE : 0;
            CHECK(demo_record(&d, &in), "demo record");
        }
        CHECK(demo_save(&d, "test_demo.pad"), "demo save");
        CHECK(demo_load(&e, "test_demo.pad") == 100, "demo load");
        for (i = 0; i < 100; i++) {
            CHECK(demo_play_next(&e, &out), "demo play");
            CHECK(out.buttons ==
                  ((i % 3) ? VM_BTN_FIRE : 0),
                  "demo buttons");
            CHECK(out.axis_y == 0.25, "demo axis");
        }
        CHECK(!demo_play_next(&e, &out), "demo end");
        CHECK(out.buttons == 0 && out.axis_x == 0, "demo zero");
        demo_free(&d); demo_free(&e);
        remove("test_demo.pad");
    }
    if (failures) {
        printf("test_core: %d failures\n", failures);
        return 1;
    }
    printf("test_core: all ok\n");
    return 0;
}
