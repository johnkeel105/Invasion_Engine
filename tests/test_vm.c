/* test_vm.c — execution core tests + shipped-mission smoke test.
 *
 * Synthetic programs check pause/wait/if/do/procedure/task/
 * break_task_if semantics.  Then the shipped Africa phase
 * (levels.txt level 0: africa.odl + africa.wdl +
 * africa_action.mdl) is loaded and run for a frame budget against
 * stub callbacks, with reconciled counts printed.  Finally every
 * shipped .mdl is compiled into a VM to validate the compiler
 * over all data.
 *
 * Usage: test_vm <app-dir>
 */
#include "asc.h"
#include "vm.h"

#include <dirent.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

static int failures;
#define CHECK(cond, msg) do { \
    if (!(cond)) { \
        printf("FAIL %s:%d: %s\n", __FILE__, __LINE__, msg); \
        failures++; \
    } \
} while (0)

static char *read_file(const char *path)
{
    FILE *f = fopen(path, "rb");
    long size;
    char *buf;
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    size = ftell(f);
    fseek(f, 0, SEEK_SET);
    buf = malloc((size_t)size + 1);
    if (!buf || fread(buf, 1, (size_t)size, f) != (size_t)size) {
        fclose(f);
        free(buf);
        return NULL;
    }
    fclose(f);
    buf[size] = '\0';
    return buf;
}

/* Run a synthetic .mdl program for n frames; caller frees vm/res. */
static void run_program(const char *text, long frames, Vm *vm,
                        AscResult *res)
{
    AscReader r;
    asc_reader_init(&r, text, "synthetic");
    asc_result_init(res);
    if (!asc_parse_mdl(&r, res)) {
        printf("FAIL synthetic parse: %s\n", r.error);
        failures++;
    }
    vm_init(vm, NULL);
    if (!vm_compile_mdl(vm, res)) {
        printf("FAIL synthetic compile: %s\n", vm->error);
        failures++;
    }
    vm_run(vm, frames);
}

static void synthetic_tests(void)
{
    Vm vm;
    AscResult res;

    /* pause blocks, then flag sets */
    run_program("pause 3\nset_flag 1\n", 2, &vm, &res);
    CHECK(!(vm.flags & (1u << 1)), "pause still blocking");
    vm_run(&vm, 5);
    CHECK(vm.flags & (1u << 1), "pause released");
    vm_free(&vm);
    asc_result_free(&res);

    /* wait_until on flag set by a procedure */
    run_program("procedure \"setter\"\n"
                "  pause 2\n"
                "  set_flag 7\n"
                "end_procedure terminate after 1 loops\n"
                "wait_until flag 7 set\n"
                "set_flag 8\n", 30, &vm, &res);
    CHECK(vm.flags & (1u << 8), "wait_until flag");
    CHECK(vm.nprocs == 1 && vm.procs[0].terminated,
          "procedure terminated after one pass");
    vm_free(&vm);
    asc_result_free(&res);

    /* if / else */
    run_program("set_flag 2\n"
                "if flag 2 set {\n set_flag 3\n} else {\n"
                " set_flag 4\n}\n"
                "if flag 5 set {\n set_flag 6\n} else {\n"
                " set_flag 9\n}\n", 5, &vm, &res);
    CHECK((vm.flags & (1u << 3)) && !(vm.flags & (1u << 4)),
          "if then branch");
    CHECK((vm.flags & (1u << 9)) && !(vm.flags & (1u << 6)),
          "if else branch");
    vm_free(&vm);
    asc_result_free(&res);

    /* do for: retail counter is test-then-decrement, so
     * "for 2 frames" runs the body 3 times (docs/VM.md) */
    run_program("do\n"
                "  create \"thing\"\n"
                "for 2 frames\n", 5, &vm, &res);
    CHECK(vm.nobjects == 3, "do for body count");
    vm_free(&vm);
    asc_result_free(&res);

    /* do until with flag flipped by body */
    run_program("do\n"
                "  pause 1\n"
                "  set_flag 10\n"
                "until flag 10 set\n"
                "set_flag 11\n", 30, &vm, &res);
    CHECK(vm.flags & (1u << 11), "do until exits");
    vm_free(&vm);
    asc_result_free(&res);

    /* do while */
    run_program("set_flag 12\n"
                "do\n"
                "  clear_flag 12\n"
                "  set_flag 13\n"
                "while flag 12 set\n", 5, &vm, &res);
    CHECK(vm.flags & (1u << 13), "do while body ran once");
    vm_free(&vm);
    asc_result_free(&res);

    /* procedure terminate after N loops */
    run_program("procedure \"spawner\"\n"
                "  create \"thing\"\n"
                "  pause 1\n"
                "end_procedure terminate after 3 loops\n",
                60, &vm, &res);
    CHECK(vm.nobjects == 3, "procedure loop count");
    CHECK(vm.procs[0].terminated && vm.procs[0].loops_done == 3,
          "procedure loops_done");
    vm_free(&vm);
    asc_result_free(&res);

    /* create with label/position/task; task pause then flag */
    run_program("create \"thing\"\n"
                "  label \"bob\"\n"
                "  position 100 200 300\n"
                "  task\n"
                "    pause 2\n"
                "    set_flag 14\n"
                "  end\n", 30, &vm, &res);
    {
        VmObject *bob = vm_find_label(&vm, "bob");
        CHECK(bob != NULL, "labelled object exists");
        CHECK(bob && bob->pos[0] == 100 && bob->pos[2] == 300,
              "object position");
        CHECK(vm.flags & (1u << 14), "task ran");
        CHECK(vm.stats.tasks_spawned == 1, "task spawned count");
    }
    vm_free(&vm);
    asc_result_free(&res);

    /* break_task_if abandons the task before later nodes */
    run_program("set_flag 1\n"
                "create \"thing\"\n"
                "  label \"waiter\"\n"
                "  task\n"
                "    wait_until flag 9 set\n"
                "    break_task_if flag 1 set\n"
                "    set_flag 15\n"
                "  end\n", 10, &vm, &res);
    CHECK(vm.flags & (1u << 15),
          "break_task_if advanced past wait to next node");
    vm_free(&vm);
    asc_result_free(&res);

    /* kill by label feeds destroyed condition */
    run_program("create \"thing\"\n"
                "  label \"victim\"\n"
                "kill \"victim\"\n"
                "wait_until \"victim\" destroyed\n"
                "set_flag 16\n", 10, &vm, &res);
    CHECK(vm.flags & (1u << 16), "destroyed condition");
    CHECK(vm.stats.objects_destroyed == 1, "destroyed count");
    vm_free(&vm);
    asc_result_free(&res);

    /* task do forever with pause: no budget overrun, flag set */
    run_program("create \"thing\"\n"
                "  task\n"
                "    do\n"
                "      pause 5\n"
                "      set_flag 17\n"
                "    forever\n"
                "  end\n", 60, &vm, &res);
    CHECK(vm.flags & (1u << 17), "task forever loop");
    CHECK(vm.stats.budget_overruns == 0, "no budget overrun");
    vm_free(&vm);
    asc_result_free(&res);
}

/* ------------------------------------------------------------------ */
/* Shipped data: compile every .mdl, then run Africa phase 0 */

static long compile_files, compile_ins, compile_procs;
static void compile_one_mdl(const char *path)
{
    char *buf = read_file(path);
    AscReader r;
    AscResult res;
    Vm vm;
    if (!buf) {
        printf("FAIL %s: cannot read\n", path);
        failures++;
        return;
    }
    asc_reader_init(&r, buf, path);
    asc_result_init(&res);
    if (!asc_parse_mdl(&r, &res)) {
        printf("FAIL %s: parse %s\n", path, r.error);
        failures++;
    } else {
        vm_init(&vm, NULL);
        if (!vm_compile_mdl(&vm, &res)) {
            printf("FAIL %s: compile %s\n", path, vm.error);
            failures++;
        }
        compile_files++;
        compile_ins += vm.nins;
        compile_procs += vm.nprocs;
        vm_free(&vm);
    }
    asc_result_free(&res);
    free(buf);
}

static void walk_mdl(const char *dir)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    if (!d)
        return;
    while ((e = readdir(d)) != NULL) {
        char path[1024];
        struct stat st;
        const char *dot;
        if (e->d_name[0] == '.')
            continue;
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        if (stat(path, &st) != 0)
            continue;
        if (S_ISDIR(st.st_mode)) {
            walk_mdl(path);
            continue;
        }
        dot = strrchr(e->d_name, '.');
        if (dot && strcmp(dot, ".mdl") == 0)
            compile_one_mdl(path);
    }
    closedir(d);
}

static int parse_file(const char *path, int (*parse)(AscReader *,
                                                     AscResult *),
                      AscResult *res, char **buf_out)
{
    AscReader r;
    *buf_out = read_file(path);
    if (!*buf_out)
        return 0;
    asc_reader_init(&r, *buf_out, path);
    asc_result_init(res);
    if (!parse(&r, res)) {
        printf("FAIL %s:%d: %s\n", path, r.error_line, r.error);
        failures++;
        return 0;
    }
    return 1;
}

/* ---- batch 5: movement/combat synthetic tests ---- */

static int load_synthetic_types(VmTypes *types, VmKeepAlive *keep,
                                AscResult *odl, char **buf)
{
    static const char *text =
        "type \"fighter\"\n"
        "  group \"aliens\"\n"
        "  hitpoints 30\n"
        "  dynamics \"alien\"\n"
        "    mass 115\n"
        "    max altitude 9000\n"
        "    min altitude 500\n"
        "    max vel 80\n"
        "    min vel 0\n"
        "    pitch acc 2.2\n"
        "    yaw acc 1.6\n"
        "    roll acc 3.5\n"
        "    linear acc 5\n"
        "    bank stability 60%\n"
        "    linear drag 40%\n"
        "    angular drag 40%\n"
        "  cannons\n"
        "    pos -124 37 -6\n"
        "    pos 124 37 -6\n"
        "type \"hero1\"\n"
        "  group \"human\"\n"
        "  hitpoints 25\n"
        "  dynamics \"helicopter\"\n"
        "    mass 200\n"
        "    max vel 80\n"
        "    linear acc 5\n"
        "type \"PURPLE LASER\"\n"
        "  group \"weapon\"\n"
        "  hitpoints 12\n"
        "  dynamics \"weapon\"\n"
        "    max vel 360\n"
        "    range 50\n"
        "    size 64\n"
        "    Fire Angle 8\n"
        "type \"turret\"\n"
        "  group \"human\"\n"
        "  subgroup \"gun\"\n"
        "  hitpoints 120\n"
        "  dynamics \"gun\"\n"
        "    mass 100\n"
        "    pitch acc 5.6\n"
        "    yaw acc 8\n"
        "    max ang 90\n"
        "    min ang 5\n"
        "    linear drag 207%\n"
        "  cannons\n"
        "    pos 0 0 33\n"
        "type \"rack1\"\n"
        "  group \"human\"\n"
        "  subgroup \"gun\"\n"
        "  hitpoints 50\n"
        "  dynamics \"gun\"\n"
        "    mass 75\n"
        "    pitch acc 10\n"
        "    yaw acc 17\n"
        "  cannons\n"
        "    pos 0 0 33\n"
        "type \"plane1\"\n"
        "  group \"human\"\n"
        "  hitpoints 100\n"
        "  dynamics \"plane\"\n"
        "    mass 120\n"
        "    max vel 85\n"
        "    min vel 50\n"
        "    linear acc 8\n"
        "    max altitude 9000\n"
        "type \"tank1\"\n"
        "  group \"human\"\n"
        "  hitpoints 100\n"
        "  dynamics \"tank\"\n"
        "    mass 100\n"
        "    max vel 60\n"
        "    linear acc 2\n";
    AscReader r;
    *buf = malloc(strlen(text) + 1);
    strcpy(*buf, text);
    asc_reader_init(&r, *buf, "synthetic.odl");
    asc_result_init(odl);
    if (!asc_parse_odl(&r, odl)) {
        printf("FAIL synthetic odl parse: %s\n", r.error);
        failures++;
        return 0;
    }
    memset(types, 0, sizeof *types);
    memset(keep, 0, sizeof *keep);
    if (!vm_types_load(types, odl, NULL, keep)) {
        printf("FAIL synthetic types: %s\n", types->error);
        failures++;
        return 0;
    }
    return 1;
}

static void run_mdl_text(Vm *vm, const char *text, AscResult *res,
                         char **buf)
{
    AscReader r;
    *buf = malloc(strlen(text) + 1);
    strcpy(*buf, text);
    asc_reader_init(&r, *buf, "synthetic.mdl");
    asc_result_init(res);
    if (!asc_parse_mdl(&r, res)) {
        printf("FAIL synthetic mdl parse: %s\n", r.error);
        failures++;
        return;
    }
    if (!vm_compile_mdl(vm, res)) {
        printf("FAIL synthetic mdl compile: %s\n", vm->error);
        failures++;
    }
}

static VmObject *find_type_object(Vm *vm, const char *type_name)
{
    VmObject *o;
    for (o = vm->objects; o; o = o->next)
        if (o->type && strcmp(o->type->name, type_name) == 0)
            return o;
    return NULL;
}

static void movement_tests(void)
{
    VmTypes types;
    VmKeepAlive keep;
    AscResult odl, mdl;
    char *odl_buf = NULL, *mdl_buf = NULL;
    Vm vm;
    VmType *fighter;
    VmObject *obj, *hero;
    long frames;

    if (!load_synthetic_types(&types, &keep, &odl, &odl_buf))
        return;
    fighter = vm_types_find(&types, "fighter");
    CHECK(fighter && fighter->has_dynamics, "fighter dynamics");
    if (fighter) {
        /* retail scaling: linear drag 115*0.0013333*0.4,
         * bank 1-0.6, alien linear acc derived */
        printf("fighter dyn: kind %d mass %g max_vel %g "
               "linear_acc %.3f linear_drag %.5f bank %.2f "
               "cannons %d\n",
               fighter->dyn.kind, fighter->dyn.mass,
               fighter->dyn.max_vel, fighter->dyn.linear_acc,
               fighter->dyn.linear_drag,
               fighter->dyn.bank_stability, fighter->cannons);
        CHECK(fighter->dyn.kind == DYN_ALIEN, "alien kind");
        CHECK(fighter->dyn.linear_drag > 0.061 &&
              fighter->dyn.linear_drag < 0.062, "drag scaling");
        CHECK(fighter->dyn.bank_stability > 0.39 &&
              fighter->dyn.bank_stability < 0.41, "bank 1-v");
        CHECK(fighter->cannons == 2, "cannon count");
    }

    /* goto arrival */
    vm_init(&vm, &types);
    vm.drag_coeff = 0.01;
    run_mdl_text(&vm,
        "create \"fighter\"\n"
        "  position 0 -1000 0\n"
        "  task\n"
        "    goto 0 -1000 20000\n"
        "    stop\n"
        "  end\n", &mdl, &mdl_buf);
    vm_step_frame(&vm); /* main stream creates the object */
    obj = find_type_object(&vm, "fighter");
    CHECK(obj != NULL, "goto object created");
    frames = 0;
    while (obj && frames < 3000) {
        double dx, dy, dz;
        vm_step_frame(&vm);
        frames++;
        dx = obj->pos[0]; dy = obj->pos[1] + 1000;
        dz = obj->pos[2] - 20000;
        if (dx * dx + dy * dy + dz * dz < 1000.0 * 1000.0)
            break;
    }
    printf("goto: arrived within 1000 after %ld frames, "
           "travelled %.0f, pos %.0f %.0f %.0f\n",
           frames, obj ? obj->distance_travelled : 0,
           obj ? obj->pos[0] : 0, obj ? obj->pos[1] : 0,
           obj ? obj->pos[2] : 0);
    CHECK(frames < 3000, "goto arrived");
    CHECK(obj && obj->distance_travelled > 15000,
          "goto travelled");
    vm_free(&vm);
    asc_result_free(&mdl);
    free(mdl_buf); mdl_buf = NULL;

    /* patrol loop: two points, index advances, object moves */
    vm_init(&vm, &types);
    vm.drag_coeff = 0.01;
    run_mdl_text(&vm,
        "create \"fighter\"\n"
        "  position 0 -1000 0\n"
        "  task\n"
        "    patrol\n"
        "      point 0 -1000 15000\n"
        "      point 15000 -1000 15000\n"
        "      point 15000 -1000 0\n"
        "  end\n", &mdl, &mdl_buf);
    vm_step_frame(&vm);
    obj = find_type_object(&vm, "fighter");
    vm_run(&vm, 1800);
    printf("patrol: 1800 frames, travelled %.0f, pos %.0f %.0f "
           "%.0f, point index %d\n",
           obj ? obj->distance_travelled : 0,
           obj ? obj->pos[0] : 0, obj ? obj->pos[1] : 0,
           obj ? obj->pos[2] : 0,
           obj && obj->task ? obj->task->point_index : -1);
    CHECK(obj && obj->distance_travelled > 20000,
          "patrol travelled");
    CHECK(obj && obj->task && obj->task->npoints == 3,
          "patrol points collected");
    vm_free(&vm);
    asc_result_free(&mdl);
    free(mdl_buf); mdl_buf = NULL;

    /* attack: approach + real projectiles kill the hero
     * (25 hp, PURPLE LASER damage 12: three hits, death < 0) */
    vm_init(&vm, &types);
    vm.drag_coeff = 0.01;
    run_mdl_text(&vm,
        "create \"hero1\"\n"
        "  position 0 -1000 25000\n"
        "  label \"hero\"\n"
        "create \"fighter\"\n"
        "  position 0 -1000 0\n"
        "  armed_with \"PURPLE LASER\" rate 6\n"
        "  task\n"
        "    attack \"hero\"\n"
        "  end\n", &mdl, &mdl_buf);
    vm_step_frame(&vm);
    hero = find_type_object(&vm, "hero1");
    obj = find_type_object(&vm, "fighter");
    frames = 0;
    while (hero && !hero->destroyed && frames < 3000) {
        vm_step_frame(&vm);
        frames++;
    }
    printf("attack: hero destroyed after %ld frames, shots %ld, "
           "projectiles spawned %ld hit %ld kills %ld, "
           "fighter travelled %.0f\n",
           frames, vm.stats.shots_fired,
           vm.stats.projectiles_spawned, vm.stats.projectiles_hit,
           vm.stats.projectile_kills,
           obj ? obj->distance_travelled : 0);
    CHECK(hero && hero->destroyed, "attack killed hero");
    CHECK(vm.stats.shots_fired >= 3, "attack fired");
    CHECK(vm.stats.projectiles_hit >= 3, "projectiles hit");
    CHECK(vm.stats.projectile_kills == 1, "projectile kill");
    vm_free(&vm);
    asc_result_free(&mdl);
    free(mdl_buf); mdl_buf = NULL;

    /* set_vel / stop / hurt */
    vm_init(&vm, &types);
    run_mdl_text(&vm,
        "create \"fighter\"\n"
        "  position 0 -1000 0\n"
        "  label \"victim\"\n"
        "  task\n"
        "    set_vel 40\n"
        "    pause 10\n"
        "    stop\n"
        "    hurt \"victim\" 10\n"
        "  end\n", &mdl, &mdl_buf);
    vm_step_frame(&vm);
    obj = find_type_object(&vm, "fighter");
    vm_run(&vm, 60);
    printf("set_vel/stop/hurt: travelled %.0f speed %.1f hp %g\n",
           obj ? obj->distance_travelled : 0,
           obj ? vm_object_speed(obj) : 0,
           obj ? obj->hitpoints : 0);
    CHECK(obj && obj->distance_travelled > 100, "set_vel moved");
    CHECK(obj && vm_object_speed(obj) < 1, "stop halted");
    CHECK(obj && obj->hitpoints == 20, "hurt damaged");
    vm_free(&vm);
    asc_result_free(&mdl);
    free(mdl_buf);
    mdl_buf = NULL;

    /* projectiles: flight, lifetime expiry, radius miss,
     * friendly-fire side rule, damage/death */
    vm_init(&vm, &types);
    run_mdl_text(&vm,
        "create \"fighter\"\n"
        "  position 0 -1000 0\n"
        "  label \"shooter\"\n"
        "  armed_with \"PURPLE LASER\" rate 6\n"
        "create \"hero1\"\n"
        "  position 0 -1000 10000\n"
        "  label \"victim\"\n"
        "create \"fighter\"\n"
        "  position 5000 -1000 10000\n"
        "  label \"friend\"\n", &mdl, &mdl_buf);
    vm_step_frame(&vm);
    obj = vm_find_label(&vm, "shooter");
    hero = vm_find_label(&vm, "victim");
    CHECK(obj && hero, "projectile test objects");
    /* hit: 10000 units at 360/frame, damage 12 of 25 hp */
    CHECK(vm_spawn_projectile(&vm, obj, hero, 0),
          "projectile spawned");
    vm_run(&vm, 60);
    printf("projectile hit: victim hp %g, spawned %ld hit %ld "
           "expired %ld\n",
           hero ? hero->hitpoints : 0,
           vm.stats.projectiles_spawned, vm.stats.projectiles_hit,
           vm.stats.projectiles_expired);
    CHECK(hero && hero->hitpoints == 13, "projectile damage 12");
    CHECK(vm.stats.projectiles_hit == 1, "one hit");
    /* miss by radius: sidestep the victim after firing */
    vm_spawn_projectile(&vm, obj, hero, 0);
    hero->pos[0] += 2000;
    vm_run(&vm, 80);
    CHECK(hero->hitpoints == 13, "sidestepped shot missed");
    CHECK(vm.stats.projectiles_expired >= 1,
          "missed shot expired by lifetime");
    hero->pos[0] -= 2000;
    /* friendly fire: same side never hits */
    {
        VmObject *friend = vm_find_label(&vm, "friend");
        double hp = friend ? friend->hitpoints : 0;
        vm_spawn_projectile(&vm, obj, friend, 0);
        vm_run(&vm, 80);
        CHECK(friend && friend->hitpoints == hp,
              "friendly fire blocked by side");
    }
    /* death strictly below 0: 13 hp, two more 12-damage hits */
    vm_spawn_projectile(&vm, obj, hero, 0);
    vm_run(&vm, 60);
    CHECK(hero && !hero->destroyed && hero->hitpoints == 1,
          "1 hp survives");
    vm_spawn_projectile(&vm, obj, hero, 0);
    vm_run(&vm, 60);
    printf("projectile kill: destroyed %d, kills %ld, hits %ld\n",
           hero ? hero->destroyed : 0, vm.stats.projectile_kills,
           vm.stats.projectiles_hit);
    CHECK(hero && hero->destroyed, "projectile killed victim");
    CHECK(vm.stats.projectile_kills == 1, "kill counted");
    vm_free(&vm);
    asc_result_free(&mdl);
    free(mdl_buf);

    asc_result_free(&odl);
    free(odl_buf);
    vm_keepalive_free(&keep);
    vm_types_free(&types);
}

/* Every shipped .bin is either a 513x513 int16 height grid
 * (526,338 bytes) or a 128x128 uint16 tile grid (32,768). */
static long bin_height_files, bin_tile_files, bin_other_files;
static void walk_bin(const char *dir)
{
    DIR *d = opendir(dir);
    struct dirent *e;
    if (!d)
        return;
    while ((e = readdir(d)) != NULL) {
        char path[1024];
        struct stat st;
        const char *dot;
        if (e->d_name[0] == '.')
            continue;
        snprintf(path, sizeof path, "%s/%s", dir, e->d_name);
        if (stat(path, &st) != 0)
            continue;
        if (S_ISDIR(st.st_mode)) {
            walk_bin(path);
            continue;
        }
        dot = strrchr(e->d_name, '.');
        if (dot && strcmp(dot, ".bin") == 0) {
            if (st.st_size == 513L * 513 * 2)
                bin_height_files++;
            else if (st.st_size == 128L * 128 * 2)
                bin_tile_files++;
            else
                bin_other_files++;
        }
    }
    closedir(d);
}

/* ---- batch 7: player controls + camera synthetic tests ---- */

/* Test-harness pilot (not game AI): aim-error axes toward a
 * target in the steering convention, fire when aligned and
 * in range.  Returns alignment dot. */
static double pilot_aim(Vm *vm, VmObject *hero, VmObject *target,
                        double range)
{
    double delta[3], dir[3], right[3], dist, dot;
    int i;
    vm->input[0].axis_x = 0;
    vm->input[0].axis_y = 0;
    vm->input[0].buttons = 0;
    if (!hero || !target || target->destroyed)
        return 0;
    for (i = 0; i < 3; i++)
        delta[i] = target->pos[i] - hero->pos[i];
    delta[1] = -delta[1];
    dist = sqrt(delta[0] * delta[0] + delta[1] * delta[1] +
                delta[2] * delta[2]);
    if (dist < 1)
        return 0;
    for (i = 0; i < 3; i++)
        dir[i] = delta[i] / dist;
    right[0] = hero->forward[1] * hero->up[2] -
               hero->forward[2] * hero->up[1];
    right[1] = hero->forward[2] * hero->up[0] -
               hero->forward[0] * hero->up[2];
    right[2] = hero->forward[0] * hero->up[1] -
               hero->forward[1] * hero->up[0];
    dot = dir[0] * hero->forward[0] + dir[1] * hero->forward[1] +
          dir[2] * hero->forward[2];
    vm->input[0].axis_x =
        (dir[0] * right[0] + dir[1] * right[1] +
         dir[2] * right[2]) * 2;
    if (vm->input[0].axis_x > 1)
        vm->input[0].axis_x = 1;
    if (vm->input[0].axis_x < -1)
        vm->input[0].axis_x = -1;
    vm->input[0].axis_y = (dir[1] - hero->forward[1] * dot) * 2;
    if (vm->input[0].axis_y > 1)
        vm->input[0].axis_y = 1;
    if (vm->input[0].axis_y < -1)
        vm->input[0].axis_y = -1;
    if (dot > 0.995 && dist < range)
        vm->input[0].buttons |= VM_BTN_FIRE;
    return dot;
}

static void player_tests(void)
{
    VmTypes types;
    VmKeepAlive keep;
    AscResult odl, mdl;
    char *odl_buf = NULL, *mdl_buf = NULL;
    Vm vm;
    VmObject *hero, *obj;
    long frames;

    if (!load_synthetic_types(&types, &keep, &odl, &odl_buf))
        return;

    /* turret aim + fire kills a stationary fighter:
     * PURPLE LASER damage 12, fighter 30 hp, death below 0 */
    vm_init(&vm, &types);
    vm.drag_coeff = 0.01;
    run_mdl_text(&vm,
        "create hero \"turret\"\n"
        "  label \"hero\"\n"
        "  position 50000 0 50000\n"
        "  forward 0 0 1 up 0 1 0\n"
        "  armed_with \"PURPLE LASER\" rate 2\n"
        "  task\n"
        "    playercontrols\n"
        "  end\n"
        "create \"fighter\"\n"
        "  label \"target\"\n"
        "  position 53000 -1500 59000\n", &mdl, &mdl_buf);
    vm_step_frame(&vm);
    hero = vm_find_label(&vm, "hero");
    obj = vm_find_label(&vm, "target");
    frames = 0;
    while (obj && !obj->destroyed && frames < 3000) {
        pilot_aim(&vm, hero, obj, 18000);
        vm_step_frame(&vm);
        frames++;
    }
    printf("turret: target destroyed %d after %ld frames, "
           "shots %ld hits %ld kills %ld player_frames %ld\n",
           obj ? obj->destroyed : 0, frames, vm.stats.shots_fired,
           vm.stats.projectiles_hit, vm.stats.projectile_kills,
           vm.stats.player_frames);
    CHECK(obj && obj->destroyed, "turret aim+fire killed target");
    CHECK(vm.stats.shots_fired >= 3, "turret fired");
    CHECK(vm.stats.player_frames > 0, "playercontrols ran");
    vm_free(&vm);
    asc_result_free(&mdl);
    free(mdl_buf); mdl_buf = NULL;

    /* slave rack fires on the hero secondary button (hero has
     * no secondary weapon, retail flag bit1 path) */
    vm_init(&vm, &types);
    vm.drag_coeff = 0.01;
    run_mdl_text(&vm,
        "create hero \"turret\"\n"
        "  label \"hero\"\n"
        "  position 50000 0 50000\n"
        "  forward 0 0 1 up 0 1 0\n"
        "  armed_with \"PURPLE LASER\" rate 2\n"
        "  task\n"
        "    playercontrols\n"
        "  end\n"
        "create \"rack1\"\n"
        "  label \"rack\"\n"
        "  position 50500 0 50000\n"
        "  forward 0 0 1 up 0 1 0\n"
        "  armed_with \"PURPLE LASER\" rate 2\n"
        "  task\n"
        "    slave_to \"hero\"\n"
        "  end\n"
        "create \"fighter\"\n"
        "  label \"target\"\n"
        "  position 50000 -500 58000\n", &mdl, &mdl_buf);
    vm_step_frame(&vm);
    hero = vm_find_label(&vm, "hero");
    obj = vm_find_label(&vm, "target");
    frames = 0;
    while (frames < 600) {
        pilot_aim(&vm, hero, obj, 18000);
        vm.input[0].buttons |= VM_BTN_SECONDARY;
        vm_step_frame(&vm);
        frames++;
        if (vm.stats.slave_shots > 0)
            break;
    }
    printf("slave: rack shots %ld after %ld frames\n",
           vm.stats.slave_shots, frames);
    CHECK(vm.stats.slave_shots > 0, "slave rack fired");
    vm_free(&vm);
    asc_result_free(&mdl);
    free(mdl_buf); mdl_buf = NULL;

    /* vehicle control: plane throttle buttons + pitch/yaw,
     * tank axis_y is throttle directly */
    vm_init(&vm, &types);
    vm.drag_coeff = 0.01;
    run_mdl_text(&vm,
        "create hero \"plane1\"\n"
        "  label \"hero\"\n"
        "  position 50000 -2000 50000\n"
        "  forward 0 0 1 up 0 1 0\n"
        "  task\n"
        "    playercontrols\n"
        "  end\n", &mdl, &mdl_buf);
    vm_step_frame(&vm);
    hero = vm_find_label(&vm, "hero");
    vm.input[0].buttons = VM_BTN_SPEED_UP;
    vm_run(&vm, 300);
    printf("plane: throttle %.2f travelled %.0f pos %.0f %.0f "
           "%.0f speed %.1f\n",
           hero ? hero->throttle : 0,
           hero ? hero->distance_travelled : 0,
           hero ? hero->pos[0] : 0, hero ? hero->pos[1] : 0,
           hero ? hero->pos[2] : 0,
           hero ? vm_object_speed(hero) : 0);
    CHECK(hero && hero->throttle > 0.9, "plane throttle up");
    CHECK(hero && hero->distance_travelled > 5000,
          "plane moved under player control");
    vm_free(&vm);
    asc_result_free(&mdl);
    free(mdl_buf); mdl_buf = NULL;

    vm_init(&vm, &types);
    vm.drag_coeff = 0.01;
    run_mdl_text(&vm,
        "create hero \"tank1\"\n"
        "  label \"hero\"\n"
        "  position 50000 0 50000\n"
        "  forward 0 0 1 up 0 1 0\n"
        "  task\n"
        "    playercontrols\n"
        "  end\n", &mdl, &mdl_buf);
    vm_step_frame(&vm);
    hero = vm_find_label(&vm, "hero");
    vm.input[0].axis_y = 1;
    vm_run(&vm, 300);
    printf("tank: throttle %.2f travelled %.0f\n",
           hero ? hero->throttle : 0,
           hero ? hero->distance_travelled : 0);
    CHECK(hero && hero->throttle == 1, "tank axis throttle");
    CHECK(hero && hero->distance_travelled > 1000,
          "tank moved under player control");
    /* controls lock gate zeroes inputs */
    vm.controls_locked = 1;
    vm_step_frame(&vm);
    CHECK(hero && hero->throttle == 0 && hero->yaw_in == 0,
          "controls lock zeroes inputs");
    vm_free(&vm);
    asc_result_free(&mdl);
    free(mdl_buf); mdl_buf = NULL;

    /* camera task: cam_pos attached + cam_focus + dolly,
     * cam_goto blocking move, cam_mode cockpit, cam_free */
    vm_init(&vm, &types);
    run_mdl_text(&vm,
        "create hero \"turret\"\n"
        "  label \"hero\"\n"
        "  position 10000 0 10000\n"
        "  forward 0 0 1 up 0 1 0\n"
        "camera_task\n"
        "  cam_pos 600 -200 -600 attached_to \"hero\"\n"
        "  cam_focus \"hero\"\n"
        "  dolly 0\n"
        "  pause 5\n"
        "  cam_goto -600 -200 -600\n"
        "  set_flag 20\n"
        "  cam_mode cockpit\n"
        "  pause 5\n"
        "  cam_free\n"
        "  set_flag 21\n"
        "end\n", &mdl, &mdl_buf);
    vm_step_frame(&vm);
    printf("camera: mode %d pos %.0f %.0f %.0f forward %.2f "
           "%.2f %.2f\n",
           vm.camera.mode, vm.camera.pos[0], vm.camera.pos[1],
           vm.camera.pos[2], vm.camera.forward[0],
           vm.camera.forward[1], vm.camera.forward[2]);
    CHECK(vm.camera.mode == 3, "cam_pos/focus mode 3");
    CHECK(vm.camera.attached != NULL, "camera attached");
    frames = 0;
    while (!(vm.flags & (1u << 20)) && frames < 3000) {
        vm_step_frame(&vm);
        frames++;
    }
    printf("camera goto: done after %ld frames, offset %.0f "
           "%.0f %.0f\n",
           frames, vm.camera.offset[0], vm.camera.offset[1],
           vm.camera.offset[2]);
    CHECK(vm.flags & (1u << 20), "cam_goto completed");
    vm_run(&vm, 60);
    CHECK(vm.flags & (1u << 21), "camera task finished");
    CHECK(vm.camera.mode == 0, "cam_free mode");
    CHECK(vm.stats.camera_updates > 0, "camera updated");
    vm_free(&vm);
    asc_result_free(&mdl);
    free(mdl_buf); mdl_buf = NULL;

    asc_result_free(&odl);
    free(odl_buf);
    vm_keepalive_free(&keep);
    vm_types_free(&types);
}

static void africa_smoke(const char *app)
{
    char path[1024];
    AscResult odl, wdl, mdl;
    char *odl_buf = NULL, *wdl_buf = NULL, *mdl_buf = NULL;
    VmTypes types;
    VmKeepAlive keep;
    Vm vm;
    int i, wdl_creates = 0, alive = 0, active_tasks = 0;
    int procs_active = 0, procs_terminated = 0;
    VmObject *o;

    memset(&types, 0, sizeof types);
    memset(&keep, 0, sizeof keep);

    snprintf(path, sizeof path, "%s/asc/africa/africa.odl", app);
    if (!parse_file(path, asc_parse_odl, &odl, &odl_buf))
        return;
    if (!vm_types_load(&types, &odl, app, &keep))
        printf("note: type load reported: %s\n", types.error);
    printf("africa types: %d (includes followed %d, missing %d, "
           "duplicates %d)\n", types.ntypes, types.includes_followed,
           types.includes_missing, types.duplicates);
    CHECK(types.ntypes > 100, "type registry populated");
    CHECK(vm_types_find(&types, "helicopter") != NULL,
          "helicopter type found");
    {
        VmType *heli = vm_types_find(&types, "helicopter");
        if (heli)
            printf("  helicopter: group=%s hitpoints=%g objfile=%s\n",
                   heli->group ? heli->group : "(none)",
                   heli->hitpoints,
                   heli->objfile ? heli->objfile : "(none)");
    }

    vm_init(&vm, &types);
    CHECK(vm_terrain_load_land(&vm, &odl, app),
          "africa terrain loaded");
    printf("africa terrain: loaded %d offset %g tiles %s, "
           "ground at hero (37200,42201) %g, at giraffe "
           "(-82375,-75554) %g\n",
           vm.terrain.loaded, vm.terrain.offset,
           vm.terrain.tiles ? "yes" : "no",
           vm_ground_height(&vm, 37200, 42201),
           vm_ground_height(&vm, -82375, -75554));
    CHECK(vm.terrain.offset == 145600, "terrain offset");
    CHECK(vm.terrain.tiles != NULL, "tile grid loaded");
    {
        VmType *lf = vm_types_find(&types, "lfighter");
        if (lf)
            printf("  lfighter dyn: kind %d max_vel %g "
                   "linear_acc %.3f linear_drag %.5f bank %.2f "
                   "cannons %d\n",
                   lf->dyn.kind, lf->dyn.max_vel,
                   lf->dyn.linear_acc, lf->dyn.linear_drag,
                   lf->dyn.bank_stability, lf->cannons);
        CHECK(lf && lf->has_dynamics, "lfighter dynamics");
    }

    snprintf(path, sizeof path, "%s/asc/africa/africa.wdl", app);
    if (!parse_file(path, asc_parse_wdl, &wdl, &wdl_buf))
        return;
    for (i = 0; i < wdl.ncommands; i++)
        if (strcmp(wdl.commands[i]->keyword, "create") == 0)
            wdl_creates++;
    vm_load_wdl(&vm, &wdl);
    printf("africa wdl: %d create commands, %d objects placed\n",
           wdl_creates, vm.nobjects);
    CHECK(vm.nobjects == wdl_creates, "wdl objects reconcile");

    snprintf(path, sizeof path, "%s/asc/africa/africa_action.mdl",
             app);
    if (!parse_file(path, asc_parse_mdl, &mdl, &mdl_buf))
        return;
    if (!vm_compile_mdl(&vm, &mdl)) {
        printf("FAIL africa compile: %s\n", vm.error);
        failures++;
        return;
    }
    printf("africa mdl: %d instructions, %d procedures\n",
           vm.nins, vm.nprocs);
    if (vm.error[0])
        printf("  compile note: %s\n", vm.error);

    /* Scripted pilot (test harness bot, not game AI): aim the
     * hero turret at the nearest live alien, fire when aligned
     * and inside GREEN LASER range (360 x 50 = 18000), hold
     * secondary so the slaved guided-missile rack can fire.
     * 10,800 frames = 6 minutes at 30 fps. */
    {
        long frame;
        int gate_frame = -1;
        for (frame = 0; frame < 10800; frame++) {
            VmObject *best = NULL;
            double best_d = 0;
            for (o = vm.objects; o; o = o->next) {
                double dx, dy, dz, d;
                if (o->destroyed || !o->type || !o->type->group ||
                    strcmp(o->type->group, "aliens") != 0)
                    continue;
                if (!vm.hero)
                    break;
                dx = o->pos[0] - vm.hero->pos[0];
                dy = o->pos[1] - vm.hero->pos[1];
                dz = o->pos[2] - vm.hero->pos[2];
                d = dx * dx + dy * dy + dz * dz;
                if (!best || d < best_d) {
                    best = o;
                    best_d = d;
                }
            }
            pilot_aim(&vm, vm.hero, best, 18000);
            if (best && best_d < 18000.0 * 18000.0)
                vm.input[0].buttons |= VM_BTN_SECONDARY;
            vm_step_frame(&vm);
            if (gate_frame < 0 && vm.main_pc > 34)
                gate_frame = (int)frame;
        }
        printf("africa pilot: main passed pc 34 at frame %d; "
               "camera mode %d pos %.0f %.0f %.0f\n",
               gate_frame, vm.camera.mode, vm.camera.pos[0],
               vm.camera.pos[1], vm.camera.pos[2]);
        CHECK(vm.stats.shots_fired > 0, "pilot fired");
        CHECK(vm.stats.projectile_kills > 0, "pilot killed");
        CHECK(gate_frame >= 0, "main advanced past wave gate");
    }
    for (o = vm.objects; o; o = o->next) {
        if (!o->destroyed)
            alive++;
        if (o->task)
            active_tasks++;
    }
    for (i = 0; i < vm.nprocs; i++) {
        if (vm.procs[i].terminated)
            procs_terminated++;
        else if (vm.procs[i].active)
            procs_active++;
    }
    printf("smoke 10800 frames: instructions executed %ld, "
           "task nodes %ld, tasks spawned %ld\n",
           vm.stats.instructions_executed,
           vm.stats.task_nodes_executed, vm.stats.tasks_spawned);
    printf("  objects created %ld (alive %d, destroyed %ld), "
           "active tasks %d\n", vm.stats.objects_created, alive,
           vm.stats.objects_destroyed, active_tasks);
    printf("  procedures: %d active, %d terminated; main %s "
           "(pc %d of %d)\n", procs_active, procs_terminated,
           vm.main_done ? "done" : "blocked", vm.main_pc, vm.nins);
    if (!vm.main_done && vm.main_pc < vm.nins) {
        VmInstruction *ins = &vm.ins[vm.main_pc];
        printf("  main blocked on %s line %d", ins->cmd->keyword,
               ins->line);
        if (ins->has_cond) {
            char *desc = cond_expr_describe(&ins->cond);
            printf(" [%s]", desc);
            free(desc);
        }
        printf("\n");
    }
    printf("  stub calls %ld across %d keywords:",
           vm.stats.stub_calls, vm.nstub_names);
    for (i = 0; i < vm.nstub_names; i++)
        printf(" %s=%ld", vm.stub_names[i], vm.stub_counts[i]);
    printf("\n  budget overruns %ld\n", vm.stats.budget_overruns);
    {
        int moved = 0;
        double max_travel = 0;
        for (o = vm.objects; o; o = o->next) {
            if (o->distance_travelled > 100)
                moved++;
            if (o->distance_travelled > max_travel)
                max_travel = o->distance_travelled;
            if (o->type && strcmp(o->type->name,
                                  "lfighter") == 0)
                printf("  lfighter pos %.0f %.0f %.0f travelled "
                       "%.0f destroyed %d\n",
                       o->pos[0], o->pos[1], o->pos[2],
                       o->distance_travelled, o->destroyed);
        }
        printf("  movement: %d objects travelled >100, max %.0f, "
               "shots %ld, damage events %ld, gravity %g "
               "drag_coeff %g\n",
               moved, max_travel, vm.stats.shots_fired,
               vm.stats.damage_events, vm.gravity,
               vm.drag_coeff);
        printf("  projectiles: spawned %ld hit %ld expired %ld "
               "terrain %ld kills %ld; hero %s hp %g; "
               "aliens alive %ld; low-health speech %ld\n",
               vm.stats.projectiles_spawned,
               vm.stats.projectiles_hit,
               vm.stats.projectiles_expired,
               vm.stats.projectiles_terrain,
               vm.stats.projectile_kills,
               vm.hero ? (vm.hero->destroyed ? "destroyed"
                                             : "alive")
                       : "none",
               vm.hero ? vm.hero->hitpoints : 0,
               vm_count_group(&vm, "aliens"),
               vm.stats.low_health_speech);
        CHECK(moved > 0, "africa objects move");
    }
    CHECK(vm.stats.instructions_executed > 0, "smoke executed");
    CHECK(vm.stats.objects_created > wdl_creates,
          "mission created objects beyond placement");
    CHECK(vm.stats.budget_overruns == 0, "smoke budget");

    vm_free(&vm);
    asc_result_free(&mdl);
    asc_result_free(&wdl);
    asc_result_free(&odl);
    free(mdl_buf);
    free(wdl_buf);
    free(odl_buf);
    vm_keepalive_free(&keep);
    vm_types_free(&types);
}

/* Split-screen player 2 (batch 66): hero2 tracked,
 * input[1] drives only hero2, death respawns in place
 * after the 150-frame state-8 countdown. */
static void split_tests(void)
{
    VmTypes types;
    VmKeepAlive keep;
    AscResult odl, mdl;
    char *odl_buf = NULL, *mdl_buf = NULL;
    Vm vm;
    VmObject *hero, *hero2;
    double fwd1[3];
    long frames, shots0;

    if (!load_synthetic_types(&types, &keep, &odl, &odl_buf))
        return;
    vm_init(&vm, &types);
    vm.drag_coeff = 0.01;
    vm_set_split_screen(&vm, 1);
    CHECK(vm.split_screen && vm.multiplayer,
          "split implies multiplayer");
    run_mdl_text(&vm,
        "generation_points\n"
        "  position 51000 -1000 51000\n"
        "create hero \"turret\"\n"
        "  label \"hero\"\n"
        "  position 50000 0 50000\n"
        "  forward 0 0 1 up 0 1 0\n"
        "  armed_with \"PURPLE LASER\" rate 2\n"
        "  task\n"
        "    playercontrols\n"
        "  end\n"
        "create hero2 \"turret\"\n"
        "  label \"hero2\"\n"
        "  position 52000 0 50000\n"
        "  forward 0 0 1 up 0 1 0\n"
        "  armed_with \"PURPLE LASER\" rate 2\n"
        "  task\n"
        "    player2controls\n"
        "  end\n", &mdl, &mdl_buf);
    vm_step_frame(&vm);
    hero = vm.hero;
    hero2 = vm.hero2;
    CHECK(hero && hero->hero == 1, "hero tracked");
    CHECK(hero2 && hero2->hero == 2, "hero2 tracked");
    CHECK(hero2 == vm_find_label(&vm, "hero2"),
          "hero2 is the labelled object");
    if (!hero || !hero2) {
        vm_free(&vm);
        asc_result_free(&mdl);
        free(mdl_buf);
        vm_keepalive_free(&keep);
        vm_types_free(&types);
        asc_result_free(&odl);
        free(odl_buf);
        return;
    }
    memcpy(fwd1, hero->forward, sizeof fwd1);
    shots0 = vm.stats.shots_fired;
    for (frames = 0; frames < 60; frames++) {
        vm.input[0].axis_x = 0;
        vm.input[0].axis_y = 0;
        vm.input[0].buttons = 0;
        vm.input[1].axis_x = 1;
        vm.input[1].axis_y = 0;
        vm.input[1].buttons = VM_BTN_FIRE;
        vm_step_frame(&vm);
    }
    printf("split: hero2 fwd %.3f %.3f shots %ld\n",
           hero2->forward[0], hero2->forward[2],
           vm.stats.shots_fired - shots0);
    CHECK(hero2->player_index == 1, "hero2 player index 1");
    CHECK(fabs(hero2->forward[0]) > 0.1,
          "input[1] yawed hero2");
    CHECK(memcmp(fwd1, hero->forward, sizeof fwd1) == 0,
          "hero untouched by input[1]");
    CHECK(vm.stats.shots_fired > shots0,
          "hero2 fired on input[1]");

    /* P2 death -> 150-frame countdown -> respawn in
     * place, lives2 gate untouched. */
    hero2->destroyed = 1;
    hero2->hitpoints = -5;
    for (frames = 0; frames < 200; frames++)
        vm_step_frame(&vm);
    printf("split respawn: destroyed %d hp %.0f deaths %ld "
           "lives2 %ld\n", hero2->destroyed,
           hero2->hitpoints, vm.stats.hero2_deaths,
           vm.lives2);
    CHECK(vm.stats.hero2_deaths == 1, "hero2 death counted");
    CHECK(!hero2->destroyed, "hero2 respawned in place");
    CHECK(hero2->hitpoints > 0, "hero2 hp restored");
    CHECK(vm.lives2 == 3, "lives2 not decremented");
    CHECK(!vm.game_over && !vm.reload_pending,
          "no single-player death flow in split");
    vm_free(&vm);
    asc_result_free(&mdl);
    free(mdl_buf);
    vm_keepalive_free(&keep);
    vm_types_free(&types);
    asc_result_free(&odl);
    free(odl_buf);
}

int main(int argc, char **argv)
{
    char asc_dir[1024];
    if (argc < 2) {
        printf("usage: test_vm <app-dir>\n");
        return 2;
    }
    synthetic_tests();
    movement_tests();
    player_tests();
    split_tests(); /* batch 66 */
    {
        char asc_path[1024];
        snprintf(asc_path, sizeof asc_path, "%s/asc", argv[1]);
        walk_bin(asc_path);
        printf("shipped .bin: %ld height grids, %ld tile grids, "
               "%ld other\n",
               bin_height_files, bin_tile_files, bin_other_files);
        CHECK(bin_height_files > 0 && bin_tile_files > 0,
              "terrain grids present");
        CHECK(bin_other_files == 0, "all .bin sizes reconciled");
    }
    snprintf(asc_dir, sizeof asc_dir, "%s/asc", argv[1]);
    walk_mdl(asc_dir);
    printf("compiled %ld shipped .mdl: %ld instructions, "
           "%ld procedures\n",
           compile_files, compile_ins, compile_procs);
    CHECK(compile_files == 41, "all shipped mdl compiled");
    africa_smoke(argv[1]);
    printf(failures ? "test_vm: %d failures\n"
                    : "test_vm: all ok\n", failures);
    return failures ? 1 : 0;
}
