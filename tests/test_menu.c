/* test_menu.c — batch 12 menu/ui tests.
 * Usage: test_menu <app_root> <images_dir> */
#include "menu.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#define test_mkdir(p) _mkdir(p)
#else
#define test_mkdir(p) mkdir(p, 0777)
#endif

static int failures;
#define CHECK(cond, ...) do { \
    if (!(cond)) { \
        printf("FAIL %s:%d: ", __FILE__, __LINE__); \
        printf(__VA_ARGS__); printf("\n"); failures++; \
    } \
} while (0)

static void shot(Menu *menu, const LevelList *levels,
                 const char *dir, const char *name)
{
    RenderImage img;
    MenuRenderStats st;
    char path[1024];
    if (!render_image_alloc(&img, 640, 480)) {
        CHECK(0, "alloc %s", name);
        return;
    }
    menu_render(menu, levels, NULL, &img, &st);
    snprintf(path, sizeof path, "%s/%s", dir, name);
    CHECK(render_ppm_save(path, &img), "save %s", path);
    printf("%s: background %ld text %ld rows %ld\n", name,
           st.background_pixels, st.text_pixels,
           st.rows_drawn);
    CHECK(st.text_pixels > 500, "%s text pixels %ld", name,
          st.text_pixels);
    render_image_free(&img);
}

static int glyph8(void *ctx, char c)
{
    (void)ctx; (void)c;
    return 8;
}

static void batch15_tests(Menu *menu)
{
    MenuTextItem items[2];
    MenuTextEdit edit;
    MenuScoreEntry scores[3];
    int bindings[4] = { 10, 20, 10, 30 };
    int w = -1, idx, i;

    /* fade byte / list fade (0x0044d120 / 0x004657a0) */
    CHECK(menu_fade_byte(0, 100, 30) == 30, "fade up");
    CHECK(menu_fade_byte(90, 100, 30) == 100, "fade clamp");
    CHECK(menu_fade_byte(100, 0, 30) == 70, "fade down");
    memset(items, 0, sizeof items);
    items[0].target[0] = 200; items[1].cur[3] = 255;
    menu_text_items_fade(items, 2, 50);
    CHECK(items[0].cur[0] == 50, "list fade");
    CHECK(items[1].cur[3] == 205, "list fade alpha");

    /* word-wrap measure (0x00465890), 8px glyphs */
    CHECK(menu_wrap_measure("hello world", 48, glyph8,
                            NULL, &w) == 5 && w == 40,
          "wrap at space %d", w);
    CHECK(menu_wrap_measure("abcdefghij", 32, glyph8,
                            NULL, &w) == 4 && w == 32,
          "wrap hard break");
    CHECK(menu_wrap_measure("hi", 100, glyph8, NULL, &w) == 2
          && w == 16, "wrap fits");

    /* text editor (0x0046c440) */
    menu_text_edit_init(&edit, "AB", 5, 0);
    CHECK(menu_text_edit_key(&edit, 'C'), "edit alpha");
    CHECK(!menu_text_edit_key(&edit, '1'), "edit alpha rejects digit");
    CHECK(strcmp(edit.buf, "ABC") == 0, "edit buf %s", edit.buf);
    menu_text_edit_key(&edit, MENU_EDIT_HOME);
    menu_text_edit_key(&edit, 'Z');
    CHECK(strcmp(edit.buf, "ZABC") == 0, "edit insert %s", edit.buf);
    menu_text_edit_key(&edit, MENU_EDIT_BACKSPACE);
    CHECK(strcmp(edit.buf, "ABC") == 0, "edit backspace");
    menu_text_edit_key(&edit, MENU_EDIT_END);
    menu_text_edit_key(&edit, 'D');
    menu_text_edit_key(&edit, 'E');
    CHECK(!menu_text_edit_key(&edit, 'F'), "edit maxlen");
    CHECK(strcmp(edit.buf, "ABCDE") == 0, "edit full %s", edit.buf);
    menu_text_edit_init(&edit, "", 4, 1);
    CHECK(!menu_text_edit_key(&edit, 'a'), "edit digit rejects alpha");
    CHECK(menu_text_edit_key(&edit, '7'), "edit digit");

    /* binding dedupe (0x00468c30): duplicate of changed
     * index 2 (value 10) takes the old value 99 */
    menu_binding_dedupe(bindings, 4, 2, 99);
    CHECK(bindings[0] == 99 && bindings[2] == 10,
          "dedupe swap");

    /* score sort (0x00469900) + high-score insert
     * (0x0046a250) */
    memset(scores, 0, sizeof scores);
    scores[0].score = 100; scores[1].score = 300;
    scores[2].score = 200;
    menu_score_sort(scores, 3);
    CHECK(scores[0].score == 300 && scores[2].score == 100,
          "score sort desc");
    menu->n_high_scores = 0;
    CHECK(menu_highscore_insert(menu, "AAA", 500) == 0,
          "highscore first");
    CHECK(menu_highscore_insert(menu, "BBB", 900) == 0,
          "highscore top");
    CHECK(menu_highscore_insert(menu, "CCC", 100) == 2,
          "highscore third");
    for (i = 0; i < 7; i++)
        menu_highscore_insert(menu, "DDD", 1000 + i);
    CHECK(menu->n_high_scores == MENU_HIGH_SCORES,
          "highscore cap 9");
    idx = menu_highscore_insert(menu, "EEE", 1);
    CHECK(idx == -1, "highscore rejects low %d", idx);
    printf("batch15 menu helpers ok\n");
}

int main(int argc, char **argv)
{
    const char *app = argc > 1 ? argv[1] : "data/extracted/app";
    const char *images = argc > 2 ? argv[2] : "docs/images";
    LevelList levels;
    Menu menu;
    char err[256], buf[256], path[1024];
    MenuAction act;
    int i;

    CHECK(levels_load(app, &levels, err, sizeof err),
          "levels: %s", err);
    CHECK(levels.nentries == 58, "levels %d", levels.nentries);

    test_mkdir("/tmp/incoming-menu-test");
    /* Isolate from previous runs' persisted config. */
    remove("/tmp/incoming-menu-test/incoming.cfg");
    CHECK(menu_init(&menu, app, "/tmp/incoming-menu-test"),
          "menu_init");
    printf("menu.txt entries %d\n", menu.ntext);
    CHECK(menu.ntext == 226, "menu entries %d", menu.ntext);
    CHECK(strcmp(menu_text(&menu, MENU_TXT_MAIN),
                 "Main Menu") == 0, "main text");
    CHECK(strcmp(menu_text(&menu, MENU_TXT_START),
                 "Start Game") == 0, "start text");
    CHECK(strcmp(menu_text(&menu, MENU_TXT_BRIEFING),
                 "MISSION BRIEFING") == 0, "briefing text");
    CHECK(strcmp(menu_scenario_name(&menu, 0), "Africa") == 0,
          "scenario 0");
    CHECK(menu_level_for(0, 0) == 600, "action africa");
    CHECK(menu_level_for(1, 0) == 500, "tactics africa");
    CHECK(menu_level_for(2, 5) == 405, "arcade alien");
    CHECK(menu_level_for(0, 10) == -1, "out of range");

    /* Main -> mode -> phase (locked check) -> briefing ->
     * start Africa campaign action. */
    menu.unlocked = 0;
    shot(&menu, &levels, images, "menu-main.ppm");
    act = menu_key(&menu, &levels, MENU_KEY_ENTER);
    CHECK(act == MENU_ACTION_NONE &&
          menu.screen == MENU_SCREEN_MODE, "to mode");
    act = menu_key(&menu, &levels, MENU_KEY_ENTER);
    CHECK(menu.screen == MENU_SCREEN_PHASE, "to phase");
    shot(&menu, &levels, images, "menu-phase.ppm");
    /* Scenario 1 locked at unlocked=0. */
    menu_key(&menu, &levels, MENU_KEY_DOWN);
    menu_key(&menu, &levels, MENU_KEY_ENTER);
    CHECK(menu.screen == MENU_SCREEN_PHASE,
          "locked scenario stays");
    menu_key(&menu, &levels, MENU_KEY_UP);
    menu_key(&menu, &levels, MENU_KEY_ENTER);
    CHECK(menu.screen == MENU_SCREEN_BRIEFING,
          "to briefing");
    CHECK(menu.pending_level == 600, "pending %d",
          menu.pending_level);
    CHECK(menu.brief_title &&
          strstr(menu.brief_title, "Africa") != NULL,
          "brief title %s",
          menu.brief_title ? menu.brief_title : "(null)");
    CHECK(menu.brief_body &&
          strstr(menu.brief_body, "ADATA") != NULL,
          "brief body has ADATA");
    shot(&menu, &levels, images, "menu-briefing.ppm");
    act = menu_key(&menu, &levels, MENU_KEY_ENTER);
    CHECK(act == MENU_ACTION_START_LEVEL, "start action");

    /* Pause flow + options gates. */
    menu_show_pause(&menu);
    menu.in_game = 1;
    shot(&menu, &levels, images, "menu-pause.ppm");
    menu.selection = 3;
    menu_key(&menu, &levels, MENU_KEY_ENTER);
    CHECK(menu.screen == MENU_SCREEN_OPTIONS, "pause options");
    CHECK(menu.options.music == 1, "music default on");
    menu.selection = 1;
    act = menu_key(&menu, &levels, MENU_KEY_RIGHT);
    CHECK(act == MENU_ACTION_OPTIONS_CHANGED &&
          menu.options.music == 0, "music toggled off");
    menu_key(&menu, &levels, MENU_KEY_RIGHT);
    CHECK(menu.options.music == 1, "music toggled on");
    menu.selection = 4;
    for (i = 0; i < 5; i++)
        menu_key(&menu, &levels, MENU_KEY_RIGHT);
    CHECK(menu.options.sfx_volume == 10, "volume clamp %d",
          menu.options.sfx_volume);
    menu.selection = 5;
    menu_row_label(&menu, &levels, 5, buf, sizeof buf);
    printf("difficulty row: %s\n", buf);
    menu_key(&menu, &levels, MENU_KEY_BACK);
    CHECK(menu.screen == MENU_SCREEN_PAUSE, "back to pause");
    act = menu_key(&menu, &levels, MENU_KEY_BACK);
    CHECK(act == MENU_ACTION_RESUME, "resume action");

    /* Config persistence round-trip. */
    menu.options.difficulty = 2;
    menu.unlocked = 3;
    menu.total_score = 12345;
    CHECK(menu_save_config(&menu), "save config");
    {
        Menu again;
        CHECK(menu_init(&again, app,
                        "/tmp/incoming-menu-test"),
              "re-init");
        CHECK(again.options.difficulty == 2,
              "difficulty persisted %d",
              again.options.difficulty);
        CHECK(again.unlocked == 3, "unlocked persisted");
        CHECK(again.total_score == 12345,
              "score persisted");
        menu_free(&again);
    }
    menu.unlocked = 0;
    menu.total_score = 0;
    menu.options.difficulty = 1;
    menu_save_config(&menu);

    /* Snapshot round-trip + slot census. */
    {
        MenuSnapshot snap, back;
        memset(&snap, 0, sizeof snap);
        snap.level = 600;
        snap.phase_count = 2;
        snap.score = 777;
        snap.frame = 2758;
        snap.hero_hp = 150;
        snap.hero_pos[0] = 55941;
        snap.hero_pos[1] = -2446;
        snap.hero_pos[2] = 202292;
        menu_slot_path(&menu, 3, path, sizeof path);
        CHECK(menu_snapshot_write(path, &snap), "write slot");
        CHECK(menu_snapshot_read(path, &back), "read slot");
        CHECK(back.level == 600 && back.score == 777 &&
              back.phase_count == 2 && back.frame == 2758,
              "snapshot fields");
        CHECK(back.hero_pos[0] == 55941 &&
              back.hero_hp == 150, "snapshot hero");
        menu_refresh_slots(&menu);
        CHECK(menu.slot_level[3] == 600, "slot census");
        CHECK(menu.slot_level[0] == -1, "empty slot");
        menu_store_path(&menu, path, sizeof path);
        CHECK(menu_snapshot_write(path, &snap), "write store");
    }

    /* Mission end: victory unlocks next, debrief shown. */
    menu_mission_end(&menu, 600, 1, 500);
    CHECK(menu.screen == MENU_SCREEN_DEBRIEF, "debrief");
    CHECK(menu.unlocked == 1, "unlock next %d", menu.unlocked);
    CHECK(menu.total_score == 500, "total score");
    /* Batch 18: qualifying score -> high-score entry
     * (idx9) -> scoreboard (idx32). */
    menu_key(&menu, &levels, MENU_KEY_ENTER);
    CHECK(menu.screen == MENU_SCREEN_HIGHSCORE,
          "highscore entry");
    menu.selection = 0;
    menu_key(&menu, &levels, MENU_KEY_ENTER);
    CHECK(menu.editing == 3, "editing hs name");
    menu_text_input(&menu, 'Z');
    menu_key(&menu, &levels, MENU_KEY_ENTER);
    menu.selection = 1;
    menu_key(&menu, &levels, MENU_KEY_ENTER);
    CHECK(menu.screen == MENU_SCREEN_SCOREBOARD,
          "scoreboard after entry");
    CHECK(menu.n_high_scores >= 1 &&
          menu.high_scores[0].score == 500,
          "hs inserted %ld",
          menu.n_high_scores ? menu.high_scores[0].score : -1L);
    shot(&menu, &levels, images, "menu-scoreboard.ppm");
    menu_key(&menu, &levels, MENU_KEY_BACK);
    CHECK(menu.screen == MENU_SCREEN_MAIN,
          "scoreboard back to main");
    menu_mission_end(&menu, 601, 0, 50);
    CHECK(menu.unlocked == 1, "defeat keeps unlock");
    menu.selection = 1;
    menu_key(&menu, &levels, MENU_KEY_ENTER);
    CHECK(menu.screen == MENU_SCREEN_MAIN, "debrief to main");

    /* Network screen: name/address edit + host action. */
    menu_show_main(&menu);
    menu.selection = 2;
    menu_key(&menu, &levels, MENU_KEY_ENTER);
    CHECK(menu.screen == MENU_SCREEN_NET, "net screen");
    CHECK(menu_level_for(5, 0) == 300, "teamplay level");
    menu.selection = 0;
    menu_key(&menu, &levels, MENU_KEY_ENTER);
    CHECK(menu.editing == 1, "editing name");
    menu_text_input(&menu, MENU_EDIT_BACKSPACE);
    menu_text_input(&menu, 'X');
    menu_key(&menu, &levels, MENU_KEY_ENTER);
    CHECK(menu.editing == 0 &&
          menu.player_name[strlen(menu.player_name) - 1] == 'X',
          "name edited %s", menu.player_name);
    menu.selection = 2;
    act = menu_key(&menu, &levels, MENU_KEY_ENTER);
    CHECK(act == MENU_ACTION_NET_HOST &&
          menu.pending_level == 300, "host action");
    menu_show_main(&menu);

    /* Confirm exit. */
    menu.selection = 5;
    menu_key(&menu, &levels, MENU_KEY_ENTER);
    CHECK(menu.screen == MENU_SCREEN_CONFIRM_EXIT,
          "confirm exit");
    menu.selection = 1;
    menu_key(&menu, &levels, MENU_KEY_ENTER);
    CHECK(menu.screen == MENU_SCREEN_MAIN, "cancel exit");
    menu.selection = 5;
    menu_key(&menu, &levels, MENU_KEY_ENTER);
    act = menu_key(&menu, &levels, MENU_KEY_ENTER);
    CHECK(act == MENU_ACTION_QUIT, "quit action");

    /* Mouse click selects + activates. */
    menu_show_main(&menu);
    act = menu_click(&menu, &levels, 320, MENU_ROW_Y + 3 * 26,
                     1);
    CHECK(menu.screen == MENU_SCREEN_OPTIONS,
          "click options row");

    /* ---- Batch 18 page screens ---- */
    {
        char label[160];
        Menu again;
        /* Options -> controls hub -> keyboard rebind. */
        menu_show_main(&menu);
        menu.in_game = 0;
        menu.selection = 3;
        menu_key(&menu, &levels, MENU_KEY_ENTER);
        CHECK(menu.screen == MENU_SCREEN_OPTIONS, "b18 options");
        menu.selection = 8;
        menu_key(&menu, &levels, MENU_KEY_ENTER);
        CHECK(menu.screen == MENU_SCREEN_CONTROLS, "b18 hub");
        menu_row_label(&menu, &levels, 1, label, sizeof label);
        printf("hub row: %s\n", label);
        menu.selection = 2;
        menu_key(&menu, &levels, MENU_KEY_ENTER);
        CHECK(menu.screen == MENU_SCREEN_KEYBOARD,
              "b18 keyboard page");
        menu_row_label(&menu, &levels, 0, label, sizeof label);
        printf("kb row0: %s\n", label);
        CHECK(strstr(label, "fire primary") != NULL,
              "kb label order");
        shot(&menu, &levels, images, "menu-rebind.ppm");
        /* Capture fire = G (scancode 10); dedupe swap:
         * binding G to left (row2) swaps old left value
         * into fire row. */
        menu.selection = 0;
        menu_key(&menu, &levels, MENU_KEY_ENTER);
        CHECK(menu.capturing == 0, "capturing fire");
        CHECK(menu_capture(&menu, 10), "capture G");
        CHECK(menu.kb_bindings[0] == 10, "fire=G");
        menu.selection = 2;
        menu_key(&menu, &levels, MENU_KEY_ENTER);
        menu_capture(&menu, 10);
        CHECK(menu.kb_bindings[2] == 10 &&
              menu.kb_bindings[0] == 80,
              "dedupe swap fire=%d left=%d",
              menu.kb_bindings[0], menu.kb_bindings[2]);
        /* Escape cancels capture. */
        menu.selection = 1;
        menu_key(&menu, &levels, MENU_KEY_ENTER);
        menu_capture(&menu, 41);
        CHECK(menu.capturing == -1 &&
              menu.kb_bindings[1] == 224, "capture cancel");
        menu_key(&menu, &levels, MENU_KEY_BACK);
        CHECK(menu.screen == MENU_SCREEN_CONTROLS,
              "kb back to hub");
        /* Controller type cycle -> mouse page + flip. */
        menu.selection = 1;
        menu_key(&menu, &levels, MENU_KEY_RIGHT);
        menu_key(&menu, &levels, MENU_KEY_RIGHT);
        CHECK(menu.options.controller == 2, "mouse controller");
        menu.selection = 2;
        menu_key(&menu, &levels, MENU_KEY_ENTER);
        CHECK(menu.screen == MENU_SCREEN_MOUSE, "mouse page");
        menu.selection = MENU_PTR_BINDINGS;
        act = menu_key(&menu, &levels, MENU_KEY_RIGHT);
        CHECK(act == MENU_ACTION_OPTIONS_CHANGED &&
              menu.options.flip_x == 1, "flip x");
        menu.selection = 0;
        menu_key(&menu, &levels, MENU_KEY_ENTER);
        menu_capture(&menu, 258);
        CHECK(menu.mouse_bindings[0] == 258, "mouse bind btn3");
        menu_key(&menu, &levels, MENU_KEY_BACK);
        /* Joystick via controller page. */
        menu.selection = 1;
        menu_key(&menu, &levels, MENU_KEY_RIGHT);
        CHECK(menu.options.controller == 0, "cycle to keyboard");
        menu_key(&menu, &levels, MENU_KEY_RIGHT);
        CHECK(menu.options.controller == 1, "joystick type");
        menu.selection = 2;
        menu_key(&menu, &levels, MENU_KEY_ENTER);
        CHECK(menu.screen == MENU_SCREEN_CONTROLLER,
              "controller page");
        menu.selection = 1;
        menu_key(&menu, &levels, MENU_KEY_RIGHT);
        CHECK(menu.options.sensitivity == 6, "sensitivity");
        menu.selection = 2;
        menu_key(&menu, &levels, MENU_KEY_RIGHT);
        CHECK(menu.options.force_strength == 6, "force");
        menu.selection = 0;
        menu_key(&menu, &levels, MENU_KEY_ENTER);
        CHECK(menu.screen == MENU_SCREEN_JOYSTICK, "joy page");
        menu.selection = 0;
        menu_key(&menu, &levels, MENU_KEY_ENTER);
        menu_capture(&menu, 7);
        CHECK(menu.joy_bindings[0] == 7, "joy bind");
        menu_key(&menu, &levels, MENU_KEY_BACK);
        menu_key(&menu, &levels, MENU_KEY_BACK);
        CHECK(menu.screen == MENU_SCREEN_OPTIONS,
              "back to options");
        /* Video page. */
        menu.selection = 9;
        menu_key(&menu, &levels, MENU_KEY_ENTER);
        CHECK(menu.screen == MENU_SCREEN_VIDEO, "video page");
        shot(&menu, &levels, images, "menu-video.ppm");
        menu.selection = 0;
        menu_key(&menu, &levels, MENU_KEY_RIGHT);
        CHECK(menu.options.resolution == 1, "resolution up");
        menu.selection = 3;
        menu_key(&menu, &levels, MENU_KEY_RIGHT);
        CHECK(menu.options.video_fog == 0, "fog off");
        menu.selection = 9;
        menu_key(&menu, &levels, MENU_KEY_RIGHT);
        CHECK(menu.options.gamma_rgb[0] == 1, "gamma r");
        menu_key(&menu, &levels, MENU_KEY_BACK);
        CHECK(menu.screen == MENU_SCREEN_OPTIONS,
              "video back");
        /* System info + intro. */
        menu.selection = 10;
        menu_key(&menu, &levels, MENU_KEY_ENTER);
        CHECK(menu.screen == MENU_SCREEN_SYSTEM, "system page");
        shot(&menu, &levels, images, "menu-system.ppm");
        menu_key(&menu, &levels, MENU_KEY_BACK);
        menu.selection = 11;
        menu_key(&menu, &levels, MENU_KEY_ENTER);
        CHECK(menu.screen == MENU_SCREEN_INTRO, "intro page");
        shot(&menu, &levels, images, "menu-intro.ppm");
        menu_key(&menu, &levels, MENU_KEY_DOWN);
        CHECK(menu.screen == MENU_SCREEN_OPTIONS,
              "intro any-key skip");
        /* Persistence round-trip for bindings/video. */
        menu_save_config(&menu);
        CHECK(menu_init(&again, app, "/tmp/incoming-menu-test"),
              "b18 re-init");
        CHECK(again.kb_bindings[0] == 80 &&
              again.kb_bindings[2] == 10 &&
              again.mouse_bindings[0] == 258 &&
              again.joy_bindings[0] == 7,
              "bindings persisted");
        CHECK(again.options.resolution == 1 &&
              again.options.video_fog == 0 &&
              again.options.gamma_rgb[0] == 1 &&
              again.options.flip_x == 1 &&
              again.options.sensitivity == 6 &&
              again.options.force_strength == 6,
              "video/controller persisted");
        menu_free(&again);
        /* Reset options restores defaults. */
        menu.selection = 12;
        act = menu_key(&menu, &levels, MENU_KEY_ENTER);
        CHECK(act == MENU_ACTION_OPTIONS_CHANGED &&
              menu.options.resolution == 0 &&
              menu.options.video_fog == 1 &&
              menu.kb_bindings[0] == 44,
              "reset options");
        printf("batch18 page tests ok\n");
    }
    /* Batch 19 screen transition (0x0046d8d0/0x0046d940):
     * begin guarded, midpoint reported once, alpha
     * triangular, completes after MENU_TRANSITION_FRAMES. */
    {
        int i, mid = 0, max_alpha = 0;
        menu.transition_active = 0;
        menu_transition_begin(&menu, MENU_SCREEN_MAIN);
        CHECK(menu.transition_active, "transition begins");
        menu_transition_begin(&menu, MENU_SCREEN_OPTIONS);
        CHECK(menu.transition_from == MENU_SCREEN_MAIN,
              "transition begin guarded");
        for (i = 0; i < MENU_TRANSITION_FRAMES; i++) {
            int a = menu_transition_alpha(&menu);
            if (a > max_alpha) max_alpha = a;
            mid += menu_transition_step(&menu);
        }
        CHECK(mid == 1, "transition midpoint once");
        CHECK(max_alpha > 150, "transition alpha peaks");
        CHECK(!menu.transition_active &&
              menu_transition_alpha(&menu) == 0,
              "transition completes");
        printf("batch19 transition tests ok\n");
    }
    /* Batch 22 create-game page (retail 0x00455930 /
     * 0x004572a0): bodycount mode opens it, rows cycle
     * with wrap, start loads the briefing. */
    {
        char buf[128];
        menu.screen = MENU_SCREEN_MODE;
        menu.selection = 3;      /* bodycount */
        menu_key(&menu, &levels, MENU_KEY_ENTER);
        CHECK(menu.screen == MENU_SCREEN_CREATE &&
              menu.create_type == 0, "create page opens");
        menu_row_label(&menu, &levels, 1, buf, sizeof buf);
        CHECK(strstr(buf, "5:00") != NULL,
              "create time label");
        menu.selection = 1;
        menu_key(&menu, &levels, MENU_KEY_LEFT);
        CHECK(menu.create_time == 17, "time wraps low");
        menu_key(&menu, &levels, MENU_KEY_RIGHT);
        CHECK(menu.create_time == 0, "time wraps high");
        menu.selection = 0;
        menu_key(&menu, &levels, MENU_KEY_RIGHT);
        CHECK(menu.create_type == 1, "type cycles");
        menu_key(&menu, &levels, MENU_KEY_LEFT);
        menu.selection = 3;
        menu_key(&menu, &levels, MENU_KEY_RIGHT);
        CHECK(menu.create_phase == 1, "phase cycles");
        menu.selection = 4;
        menu_key(&menu, &levels, MENU_KEY_ENTER);
        CHECK(menu.screen == MENU_SCREEN_BRIEFING &&
              menu.pending_level == 101,
              "create start briefing");
        menu_key(&menu, &levels, MENU_KEY_BACK);
        CHECK(menu.screen == MENU_SCREEN_CREATE,
              "briefing back to create");
        menu_key(&menu, &levels, MENU_KEY_BACK);
        CHECK(menu.screen == MENU_SCREEN_MODE,
              "create back to mode");
        printf("batch22 create tests ok\n");
    }
    batch15_tests(&menu);
    menu_free(&menu);
    levels_free(&levels);
    printf(failures ? "FAILURES %d\n" : "all menu tests passed\n",
           failures);
    return failures ? 1 : 0;
}
