/* test_present.c — presentation keywords / mission-flow
 * state tests (batch 10, docs/PRESENTATION.md).
 *
 * Synthetic programs check phasemessage reveal timing,
 * levelmessage, hud/map/objective/critical state, speech
 * blocking, CD track cycling, dosound/startwave events,
 * mission_fail countdown and do_procedure_until closing a
 * procedure definition.  Shipped-data checks reconcile the
 * language files and the Africa presentation event order
 * against africa_action.mdl, then render an Africa HUD
 * screenshot (hud forced on for the shot: the script turns
 * it off during the intro, so this is a presentation check,
 * not script state).
 *
 * Usage: test_present <app-dir> <repo-dir>
 */
#include "asc.h"
#include "level.h"
#include "render.h"
#include "vm.h"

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

static const char *app_dir;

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
    vm_present_load_language(vm, app_dir);
    if (!vm_compile_mdl(vm, res)) {
        printf("FAIL synthetic compile: %s\n", vm->error);
        failures++;
    }
    vm_run(vm, frames);
}

static int count_kind(Vm *vm, int kind)
{
    int i, n = 0;
    for (i = 0; i < vm->present.nevents; i++)
        if (vm->present.events[i].kind == kind)
            n++;
    return n;
}

static void language_tests(void)
{
    Vm vm;
    vm_init(&vm, NULL);
    CHECK(vm_present_load_language(&vm, app_dir),
          "language files load");
    CHECK(vm_phase_text(&vm, 10) &&
          strcmp(vm_phase_text(&vm, 10), "Phase complete") == 0,
          "phase 10 text");
    CHECK(vm_phase_text(&vm, 26) &&
          strcmp(vm_phase_text(&vm, 26),
                 "Incoming alien fighters") == 0,
          "phase 26 text");
    CHECK(vm_phase_text(&vm, 85) &&
          strcmp(vm_phase_text(&vm, 85),
                 "Red arrow locates nearest enemy") == 0,
          "phase 85 text");
    CHECK(vm_phase_text(&vm, 100) &&
          strcmp(vm_phase_text(&vm, 100), "Level") == 0,
          "phase 100 text");
    CHECK(vm.present.nlang == 128, "langref/langlocal pairs");
    CHECK(vm_local_name(&vm, "lfighter") &&
          strcmp(vm_local_name(&vm, "lfighter"),
                 "light fighter") == 0,
          "localised object name");
    printf("language: phase texts ok, %d name pairs\n",
           vm.present.nlang);
    vm_free(&vm);
}

static void message_timing_tests(void)
{
    Vm vm;
    int i;
    vm_init(&vm, NULL);
    vm_present_load_language(&vm, app_dir);
    /* Retail draw 0x00465d10: reveal one char per frame,
     * then age counts to duration and stops at duration+1. */
    vm_present_phasemessage(&vm, 23, 5); /* "Incoming!" */
    CHECK(vm.present.message.revealed == 0, "reveal starts 0");
    for (i = 0; i < 9; i++)
        vm_present_step(&vm);
    CHECK(vm.present.message.revealed == 9, "reveal 1/frame");
    CHECK(vm.present.message.age == 0, "age waits for reveal");
    for (i = 0; i < 10; i++)
        vm_present_step(&vm);
    CHECK(vm.present.message.age == 6, "age stops duration+1");
    vm_present_phasemessage(&vm, 999, 5);
    CHECK(vm.present.warnings == 1, "out of range warns");
    CHECK(vm.present.message.id == 23, "out of range dropped");
    /* Per-player slot 0x00465bb0: other player writes
     * slot 2, id range 1..0x70, aged like slot 1. */
    vm_present_phasemessage_player(&vm, 23, 5, 1);
    CHECK(vm.present.message2.id == 23, "slot2 written");
    CHECK(vm.present.message.id == 23, "slot1 untouched id");
    vm_present_phasemessage_player(&vm, 0x71, 5, 1);
    CHECK(vm.present.warnings == 2, "slot2 range warns");
    for (i = 0; i < 9; i++)
        vm_present_step(&vm);
    CHECK(vm.present.message2.revealed == 9,
          "slot2 reveal 1/frame");
    vm_free(&vm);
}

static void script_tests(void)
{
    Vm vm;
    AscResult res;
    run_program("phasestart\n"
                "phasemessage 26 30\n"
                "levelmessage 60\n"
                "hud off\n"
                "hud on\n"
                "critical_group \"aliens\"\n"
                "uncritical_group \"aliens\"\n"
                "bonuspoints 500\n"
                "playcdtrack 4\n"
                "map_on\n"
                "map_off\n"
                "dosound \"nowhere\" \"explode1\"\n"
                "startwave 100 0 200 0\n"
                "message \"hello\" 30\n"
                "goto_level 7\n",
                5, &vm, &res);
    CHECK(vm.present.phase_count == 1, "phasestart count");
    CHECK(vm.camera.locked == 99, "phasestart lockcamera 99");
    CHECK(vm.present.message.id == 100, "levelmessage id 100");
    CHECK(vm.present.message.text &&
          strcmp(vm.present.message.text, "Level 1 ") == 0,
          "levelmessage text");
    CHECK(vm.present.hud_on == 1, "hud on");
    CHECK(!vm_group_critical(&vm, "aliens"),
          "uncritical_group clears");
    CHECK(vm.present.score == 500, "bonuspoints score");
    CHECK(vm.present.cd_track == 4, "playcdtrack");
    CHECK(vm.present.map_on == 0 && !vm.controls_locked,
          "map_off unlocks");
    CHECK(count_kind(&vm, PRES_DOSOUND) == 1, "dosound event");
    CHECK(count_kind(&vm, PRES_STARTWAVE) == 1,
          "startwave event");
    CHECK(vm.present.waves[0].active, "wave active");
    CHECK(vm.present.banner_text &&
          strcmp(vm.present.banner_text, "hello") == 0,
          "banner message");
    CHECK(vm.present.next_level == 7, "goto_level");
    CHECK(vm.stats.stub_calls == 0, "no stubs in script test");
    vm_free(&vm);
    asc_result_free(&res);

    /* CD fast/slow cycle (0x00487120): 4,3 then 6,5 then
     * 8,7 then wraps to 4. */
    run_program("playcdfast\nplaycdslow\nplaycdfast\n"
                "playcdslow\nplaycdfast\nplaycdslow\n"
                "playcdfast\n",
                5, &vm, &res);
    {
        static const int want[7] = { 4, 3, 6, 5, 8, 7, 4 };
        int i, seen = 0;
        for (i = 0; i < vm.present.nevents; i++)
            if (vm.present.events[i].kind == PRES_CDTRACK) {
                CHECK(seen < 7 &&
                      vm.present.events[i].value == want[seen],
                      "cd cycle order");
                seen++;
            }
        CHECK(seen == 7, "cd cycle count");
    }
    vm_free(&vm);
    asc_result_free(&res);
}

static void speech_tests(void)
{
    Vm vm;
    AscResult res;
    /* play_speech blocks while the channel is busy
     * (0x00489ad0); duration from the shipped wav header. */
    run_program("play_speech \"incoming alien fighters\"\n"
                "set_flag 1\n"
                "play_speech \"phase complete\"\n"
                "set_flag 2\n",
                5, &vm, &res);
    CHECK(vm.flags & (1u << 1), "first speech started");
    CHECK(!(vm.flags & (1u << 2)), "second speech blocks");
    CHECK(vm.present.speech_active, "speech channel busy");
    printf("speech: first clip %ld frames\n",
           vm.present.events[0].value);
    vm_run(&vm, 120);
    CHECK(vm.flags & (1u << 2), "second speech after first");
    CHECK(vm.stats.speech_started == 2, "two speeches");
    vm_free(&vm);
    asc_result_free(&res);

    /* speech_ended condition reflects channel state. */
    run_program("play_speech \"phase complete\"\n"
                "wait_until speech_ended\n"
                "set_flag 3\n",
                5, &vm, &res);
    CHECK(!(vm.flags & (1u << 3)), "speech_ended waits");
    vm_run(&vm, 120);
    CHECK(vm.flags & (1u << 3), "speech_ended releases");
    vm_free(&vm);
    asc_result_free(&res);
}

static void fail_tests(void)
{
    Vm vm;
    AscResult res;
    run_program("mission_fail 10\nset_flag 1\n", 3, &vm, &res);
    CHECK(vm.present.mission_failed, "mission_fail starts");
    CHECK(!(vm.flags & (1u << 1)), "mission_fail blocks");
    vm_run(&vm, 30);
    CHECK(vm.flags & (1u << 1), "mission_fail completes");
    CHECK(vm.present.fail_complete, "fail complete flag");
    CHECK(vm.camera.mode == 8, "fail camera mode 8");
    vm_free(&vm);
    asc_result_free(&res);
}

static void procedure_until_tests(void)
{
    Vm vm;
    AscResult res;
    /* do_procedure_until closes the definition (retail
     * 0x004862c0); it must not execute as a body stub. */
    run_program("procedure \"watcher\"\n"
                "  pause 2\n"
                "do_procedure_until flag 5 set\n"
                "pause 6\n"
                "set_flag 5\n",
                60, &vm, &res);
    CHECK(vm.nprocs == 1 && vm.procs[0].has_until,
          "until condition compiled");
    CHECK(vm.procs[0].terminated, "procedure terminated");
    CHECK(vm.stats.stub_calls == 0, "no do_procedure_until stub");
    vm_free(&vm);
    asc_result_free(&res);

    run_program("procedure \"watcher\"\n"
                "  pause 2\n"
                "do_procedure_until terminate after 2 loops "
                "flag 5 set\n",
                60, &vm, &res);
    CHECK(vm.procs[0].terminated, "terminate-after form");
    CHECK(vm.stats.stub_calls == 0, "terminate form no stub");
    vm_free(&vm);
    asc_result_free(&res);
}

static void africa_tests(const char *repo_dir)
{
    LevelList list;
    LevelInstance inst;
    char err[256];
    const LevelEntry *entry;
    Vm *vm;
    int i;
    static const int want_first[] = {
        PRES_OBJECTIVE, PRES_PHASESTART, PRES_SAVE_SNAPSHOT,
        PRES_PHASEMESSAGE, PRES_CDTRACK, PRES_CRITICAL,
        PRES_HUD
    };

    if (!levels_load(app_dir, &list, err, sizeof err)) {
        printf("FAIL levels: %s\n", err);
        failures++;
        return;
    }
    entry = levels_find(&list, 0);
    if (!entry || !level_load(app_dir, entry, &inst, err,
                              sizeof err)) {
        printf("FAIL africa load: %s\n", err);
        failures++;
        levels_free(&list);
        return;
    }
    vm = &inst.vm;
    CHECK(vm->present.scenario_text != NULL,
          "scenario_text loaded");
    vm_run(vm, 2000);
    printf("africa present events (first 2000 frames):\n");
    for (i = 0; i < vm->present.nevents && i < 24; i++) {
        VmPresentEvent *ev = &vm->present.events[i];
        printf("  frame %ld %s %ld %ld%s%s%s%s\n", ev->frame,
               vm_present_kind_name(ev->kind), ev->value,
               ev->value2, ev->name ? " name=" : "",
               ev->name ? ev->name : "",
               ev->text ? " text=" : "",
               ev->text ? ev->text : "");
    }
    CHECK(vm->present.nevents >= 7, "africa events present");
    for (i = 0; i < 7 && i < vm->present.nevents; i++)
        CHECK(vm->present.events[i].kind == want_first[i],
              "africa event order matches mdl");
    CHECK(vm->present.events[3].value == 85,
          "africa first message 85");
    CHECK(vm->present.events[4].value == 4,
          "africa cd track 4");
    CHECK(vm->present.objective != NULL,
          "africa objective resolved");
    CHECK(vm_group_critical(vm, "adata"),
          "africa critical group adata");
    CHECK(vm->stats.stub_calls == 0,
          "africa no stub calls in 2000 frames");
    printf("africa: %d events, stub calls %ld, phase %ld, "
           "hud %d\n",
           vm->present.nevents, vm->stats.stub_calls,
           vm->present.phase_count, vm->present.hud_on);

    /* HUD screenshot: force hud on + a revealed message
     * (presentation check; script has hud off here). */
    vm->present.hud_on = 1;
    vm_present_phasemessage(vm, 26, 300);
    vm_run(vm, 40);
    {
        RenderImage img;
        RenderStats stats;
        char path[1024];
        memset(&img, 0, sizeof img);
        img.w = 640;
        img.h = 480;
        img.rgb = calloc((size_t)img.w * img.h, 3);
        CHECK(render_scene(vm, app_dir, &inst.env,
                           vm->camera.pos, vm->camera.forward,
                           vm->camera.up, NULL, NULL, &img,
                           &stats),
              "hud render");
        printf("hud screenshot: hud pixels %ld sky %ld terrain "
               "%ld object %ld\n",
               stats.hud_pixels, stats.sky_pixels,
               stats.terrain_pixels, stats.object_pixels);
        CHECK(stats.hud_pixels > 500, "hud pixels drawn");
        snprintf(path, sizeof path, "%s/docs/images/africa-hud.ppm",
                 repo_dir);
        CHECK(render_ppm_save(path, &img), "hud screenshot saved");
        printf("wrote %s\n", path);
        render_image_free(&img);
    }
    level_free(&inst);
    levels_free(&list);
}

static void critical_wipe_test(void)
{
    LevelList list;
    LevelInstance inst;
    char err[256];
    const LevelEntry *entry;
    Vm *vm;
    VmObject *o;
    int destroyed = 0;

    if (!levels_load(app_dir, &list, err, sizeof err))
        return;
    entry = levels_find(&list, 0);
    if (!entry || !level_load(app_dir, entry, &inst, err,
                              sizeof err)) {
        levels_free(&list);
        return;
    }
    vm = &inst.vm;
    vm_run(vm, 5);
    CHECK(vm_group_critical(vm, "adata"), "adata critical");
    for (o = vm->objects; o; o = o->next)
        if (!o->destroyed && o->type &&
            ((o->type->group &&
              strcmp(o->type->group, "adata") == 0) ||
             (o->type->subgroup &&
              strcmp(o->type->subgroup, "adata") == 0))) {
            vm_destroy_object(vm, o);
            destroyed++;
        }
    printf("critical wipe: destroyed %d adata objects\n",
           destroyed);
    CHECK(destroyed > 0, "adata objects existed");
    CHECK(vm->present.mission_failed, "critical wipe fails");
    CHECK(vm->present.message.id == 96,
          "critical group message 96");
    level_free(&inst);
    levels_free(&list);
}

/* Batch 19: mission timer arm/clear/expiry-fail
 * (0x0043ffc0/0x0043fff0) and battlescape pan/orbit/
 * drag-select (0x0045c3b0/0x0045c770/0x0045bc90). */
static void batch19_tests(void)
{
    Vm vm;
    AscResult res;
    run_program("settimer 10\n", 5, &vm, &res);
    CHECK(vm.timer_armed && vm.timer <= 10,
          "settimer arms countdown");
    vm_run(&vm, 30);
    CHECK(vm.present.mission_failed,
          "timer expiry fails mission");
    CHECK(vm.present.message.id == 98,
          "timer expiry message 98");
    vm_free(&vm);
    asc_result_free(&res);

    run_program("settimer 10\nsettimer 0\n", 60, &vm, &res);
    CHECK(!vm.timer_armed && !vm.present.mission_failed,
          "settimer 0 disarms");
    /* Battlescape view state. */
    vm.present.map_cx = 100000;
    vm.present.map_cz = 100000;
    vm_present_map_pan(&vm, 1000000, 0);
    CHECK(vm.present.map_cx == 343400, "pan clamps high");
    vm_present_map_pan(&vm, -1000000, 0);
    CHECK(vm.present.map_cx == 15000, "pan clamps low");
    vm_present_map_orbit(&vm, 0, 10, 0);
    CHECK(vm.present.map_pitch == 1.178, "pitch clamp high");
    vm_present_map_orbit(&vm, 0, -10, -1000000);
    CHECK(vm.present.map_pitch == 0.0245 &&
          vm.present.map_dist == 5000, "pitch/dist clamp low");
    /* Battlescape toolbar (0x0045e600, batch 42). */
    vm.present.map_on = 1;
    vm.present.map_dist = 60000;
    CHECK(vm_present_map_toolbar(&vm, 12, 1) &&
          vm.present.map_zoom_pct == 102, "toolbar zoom+");
    CHECK(vm_present_map_toolbar(&vm, 13, 0) &&
          vm.present.map_zoom_pct == 0, "toolbar zoom jump");
    CHECK(vm_present_map_toolbar(&vm, 16, 0) &&
          vm.present.map_zoom_pct == 100, "toolbar zoom reset");
    CHECK(vm_present_map_toolbar(&vm, 0, 0) &&
          vm.present.map_dist == 6000, "toolbar height");
    CHECK(vm_present_map_toolbar(&vm, 7, 0) &&
          (vm.present.map_toggles & 8), "toolbar toggle");
    CHECK(!vm_present_map_toolbar(&vm, 99, 0),
          "toolbar unknown icon");
    {
        long usable = -1, attacking = -1;
        vm_present_map_counts(&vm, &usable, &attacking);
        CHECK(usable >= 0 && attacking >= 0, "map counts");
    }
    CHECK(vm_present_map_toolbar(&vm, 2, 0) &&
          !vm.present.map_on, "toolbar launch closes");
    vm_free(&vm);
    asc_result_free(&res);
    printf("batch19 present tests ok\n");
}

int main(int argc, char **argv)
{
    if (argc < 3) {
        printf("usage: test_present <app-dir> <repo-dir>\n");
        return 1;
    }
    app_dir = argv[1];
    language_tests();
    message_timing_tests();
    script_tests();
    speech_tests();
    fail_tests();
    procedure_until_tests();
    africa_tests(argv[2]);
    critical_wipe_test();
    batch19_tests();
    if (failures) {
        printf("test_present: %d failures\n", failures);
        return 1;
    }
    printf("test_present: all ok\n");
    return 0;
}
