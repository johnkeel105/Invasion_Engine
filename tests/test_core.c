/* test_core.c — batch 13 core-depth synthetic tests:
 * attack steering/fire geometry, ENERGY-only range gate,
 * player auto-aim gate, effects/sprite pools, death
 * explosion, bomb spark spawner, damage rules (invulnerable,
 * reflect, no_collision, hierarchy), explode vs kill,
 * volatile splash, power_up, dock, bepod/rope state,
 * animate blocking, pitch/yaw/roll/throttle, input core.
 * All synthetic; no retail data. */
#include "asc.h"
#include "input.h"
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
    "  operate \"sengine\" 1 1 1\n";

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
    vm_run(&f.vm, 120);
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
        "  label \"prey\"\n");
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
        "create \"crate\"\n"
        "  position 0 -1000 5000\n"
        "  label \"master\"\n"
        "create \"fighter\"\n"
        "  position 0 -1000 5000\n"
        "  label \"child\"\n"
        "  fixed_to \"master\" at 0 0 0\n");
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
    CHECK(victim->hitpoints + master->hitpoints == 56,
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
    CHECK(hero && hero->hitpoints < 200, "hero damaged");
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

    /* PlaneEngine smoke below 490, hp=-1 below 450. */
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
    if (failures) {
        printf("test_core: %d failures\n", failures);
        return 1;
    }
    printf("test_core: all ok\n");
    return 0;
}
