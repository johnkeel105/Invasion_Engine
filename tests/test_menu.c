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
    /* Batch 63 per-entry stats ride the insert + sort. */
    menu->n_high_scores = 0;
    menu_set_last_stats(menu, 111, 22, 3, 44);
    CHECK(menu_highscore_insert(menu, "STAT", 700) == 0 &&
          menu->high_scores[0].shots == 111 &&
          menu->high_scores[0].missiles == 22 &&
          menu->high_scores[0].deaths == 3 &&
          menu->high_scores[0].kills == 44,
          "highscore stats stored");
    CHECK(menu_highscore_insert_stats(menu, "OLD", 800,
                                      1, 2, 3, 4) == 0 &&
          menu->high_scores[1].shots == 111,
          "highscore stats survive sort");
    printf("batch15 menu helpers ok\n");
}

static void batch41_tests(Menu *menu)
{
    char buf[128];
    int ids[4] = { 0, 1, 2, -1 };
    MenuTextItem item;
    int x, y, w, h, i;
    double origin[3] = { 0, 0, 0 }, right[3] = { 1, 0, 0 };
    double rage[4] = { 40, 42, 44, 46 }, width, pos[3];
    double cam[3] = { 10, 20, 30 }, fwd[3] = { 0, 0, 1 };
    double quad[4];

    /* nth-of-list pick (0x0044d060): id 0 = empty */
    CHECK(menu_text_pick(menu, 0, ids, buf, sizeof buf) &&
          buf[0] == '\0', "pick empty");
    CHECK(menu_text_pick(menu, 1, ids, buf, sizeof buf) &&
          strcmp(buf, menu_text(menu, 1)) == 0, "pick 1");
    CHECK(!menu_text_pick(menu, 5, ids, buf, sizeof buf),
          "pick past end");

    /* font banks (0x0044d640/0x0044d670/0x0044d6a0) */
    menu_font_select(menu, 0x100);
    CHECK(menu->font_bank == 0x100, "bank select");
    CHECK(menu_font_bank_offset(0x100, 0) == 0x100 &&
          menu_font_bank_offset(0x100, 1) == 0x5d8 &&
          menu_font_bank_offset(0x200, 1) == 0x8b0 &&
          menu_font_bank_offset(0, 1) == 0x300, "bank offsets");
    CHECK(menu_font_bank_size(0) == 28 &&
          menu_font_bank_size(0x100) == 15 &&
          menu_font_bank_size(0x200) == 7, "bank sizes");

    /* text-item layout (0x0044d6a0): centre-origin,
     * align 0 centre / 1 right / 2 left */
    memset(&item, 0, sizeof item);
    item.align = 0;
    menu_text_item_layout(&item, 100, &x, &y, &w, &h);
    CHECK(x == 270 && y == 240 && w == 100 && h == 24,
          "layout centre %d %d %d", x, y, h);
    item.align = 1;
    menu_text_item_layout(&item, 100, &x, &y, &w, &h);
    CHECK(x == 220, "layout right %d", x);
    item.align = 2;
    item.flags = 0x100;
    menu_text_item_layout(&item, 100, &x, &y, &w, &h);
    CHECK(x == 320 && h == 11, "layout left %d %d", x, h);
    item.align = 0;
    item.flags = 0;
    CHECK(menu_text_item_cursor_x(&item, "abcd", 2,
                                  glyph8, NULL) ==
              320 - 16 + 16,
          "cursor x");
    CHECK(menu_text_item_cursor_x(&item, "abcd", -1,
                                  glyph8, NULL) == -1,
          "cursor none");

    /* gated debug print (0x0044d460) */
    menu->debug_print = 0;
    CHECK(!menu_debug_print(menu, "hidden %d", 1),
          "debug gated off");
    menu->debug_print = 1;
    menu->n_debug_lines = 0;
    CHECK(menu_debug_print(menu, "line %d", 7) &&
          strcmp(menu->debug_lines[0], "line 7") == 0,
          "debug line");
    for (i = 0; i < 10; i++)
        menu_debug_print(menu, "n%d", i);
    CHECK(menu->n_debug_lines == 8, "debug cap");
    menu->debug_print = 0;
    menu->n_debug_lines = 0;

    /* text ease (0x0044df50): diff/8, min 2, cap 25 */
    CHECK(menu_text_ease(0, 80, 0) == 10.0, "ease step");
    CHECK(menu_text_ease(0, 8, 0) == 2.0, "ease min");
    CHECK(menu_text_ease(0, 1000, 0) == 25.0, "ease cap");
    CHECK(menu_text_ease(5, 5, 0) == 5.0, "ease rest");
    CHECK(menu_text_ease(6.2, 6.2 + 3.141592653589793, 1) <
              6.2 + 0.4, "ease angle cap");

    /* 3D text objects (0x0046cca0/0x0046d170/0x0046d510) */
    CHECK(menu_char_object_width(0xfa, 50.0, &width) &&
          width == 41.0, "rage width %f", width);
    CHECK(!menu_char_object_width('A', 50.0, &width) &&
          width == 0.0, "plain width");
    menu_char_widths_fill(menu, rage);
    menu->n_text_objects = 0;
    CHECK(menu_create_text_object(menu, "A\xfa\xfb" "B",
                                  origin, right, 0) == 2,
          "create text objects");
    CHECK(menu->n_text_objects == 2 &&
          menu->text_objects[0].byte == 0xfa &&
          menu->text_objects[0].pos[0] == -21.0,
          "text object pos %f", menu->text_objects[0].pos[0]);
    menu_text_char_place(pos, cam, fwd, 1.0);
    CHECK(pos[0] == 10 && pos[2] == 170, "char place");

    /* font/rage census (0x0046db30): shipped pages */
    CHECK(menu->font_pages[0] && menu->font_pages[1] &&
          menu->font_pages[5], "font pages present");
    CHECK(!menu->font_pages[2], "jfont absent");

    /* cursor quad (0x0046de70) */
    menu_cursor_set(menu, 320, 240);
    menu_cursor_quad(menu, 192.0, 430.0, 6.0, quad);
    CHECK(quad[0] == 192 && quad[2] == 448 &&
          quad[1] == 174 && quad[3] == 306,
          "cursor quad %f %f", quad[0], quad[1]);
    menu_cursor_set(menu, -1, -1);
    printf("batch41 menu text machinery ok\n");
}

static void batch42_tests(Menu *menu)
{
    const char *s;
    int i, fired = -1;

    /* language select (0x00449db0) */
    CHECK(menu_language_select(menu, 0, 0) == 0,
          "language default");
    CHECK(menu_language_select(menu, 19, 0) == 3 &&
          strcmp(menu_language_prefix(menu),
                 "English/") == 0, "language dutch id");
    CHECK(menu_language_select(menu, 17, 0) == 8 &&
          menu->japanese, "language japanese flag");
    CHECK(menu_language_select(menu, 10, 3) == 11,
          "language spanish sublang");
    menu_language_select(menu, 0, 0);
    CHECK(menu_cycle_language(menu) == 1, "language cycle");
    menu->language = 8;
    CHECK(menu_cycle_language(menu) == 0,
          "language cycle wraps");

    /* keychar.txt (0x00449c10): shipped names, @ empty */
    CHECK(menu->n_key_names > 80, "keychar count %d",
          menu->n_key_names);
    CHECK(strcmp(menu_key_name(menu, 17), "Q") == 0,
          "keychar Q %s", menu_key_name(menu, 17));
    CHECK(menu_key_name(menu, 0)[0] == '\0',
          "keychar @ empty");

    /* typed cheat codes (0x0044b000): wrong key resets */
    for (s = "HAVEALX"; *s; s++)
        fired = menu_cheat_feed(menu, *s);
    CHECK(fired == -1 && !(menu->cheat_flags & 0x02),
          "cheat wrong key resets");
    for (s = "haveall"; *s; s++)
        fired = menu_cheat_feed(menu, *s);
    CHECK(fired == 8 && (menu->cheat_flags & 0x3f) == 0x3f &&
          menu->unlocked == 9, "HAVEALL fired %d", fired);
    for (s = "FLYMETOTHEMOON"; *s; s++)
        fired = menu_cheat_feed(menu, *s);
    CHECK(fired == 7 && menu->cheat_level == 701,
          "FLYMETOTHEMOON level");
    for (s = "FATWALK"; *s; s++)
        fired = menu_cheat_feed(menu, *s);
    CHECK(fired == 19 && menu->cheat_gravity == 0.0,
          "FATWALK gravity");
    CHECK(strcmp(menu_cheat_code(21),
                 "MASTEROFTHEUNIVERSE") == 0, "cheat table");

    /* attract idle (0x0044bb90): 1200 frames */
    menu->screen = MENU_SCREEN_MAIN;
    menu->in_game = 0;
    menu->idle_frames = 1199;
    menu_frame_step(menu, 0);
    CHECK(menu->attract_active &&
          menu->screen == MENU_SCREEN_INTRO, "attract on");
    /* Sequencer: intro -> scoreboard -> demo ready. */
    {
        int f;
        for (f = 0; f < 600; f++)
            menu_frame_step(menu, 0);
        CHECK(menu->screen == MENU_SCREEN_SCOREBOARD,
              "attract scoreboard step");
        for (f = 0; f < 300; f++)
            menu_frame_step(menu, 0);
        CHECK(menu->attract_demo_ready,
              "attract demo ready");
    }
    menu_frame_step(menu, 1);
    CHECK(!menu->attract_active &&
          menu->screen == MENU_SCREEN_MAIN, "attract off");
    CHECK(menu->cursor_alpha > 0, "cursor fade up");

    /* crosshair (0x0044b0a0) fade + pulse */
    menu->crosshair_alpha = 0;
    menu->crosshair_frame = 0;
    CHECK(menu_crosshair_step(menu, 3, 1) == 1.0 &&
          menu->crosshair_alpha > 0.19, "crosshair step");
    for (i = 0; i < 10; i++)
        menu_crosshair_step(menu, 3, 0);
    CHECK(menu->crosshair_alpha == 0, "crosshair fades out");

    /* FPS meter (0x0044b4b0) */
    menu->fps_start_ticks = 0;
    menu_fps_step(menu, 1000, 0, 1000);
    menu_fps_step(menu, 2000, 30, 1000);
    CHECK(menu->fps_current == 30.0 &&
          menu->fps_best == 30.0 &&
          menu->fps_average == 30.0, "fps meter %.2f",
          menu->fps_current);
    printf("batch42 menu frame tests ok\n");
}


static int glyph_w(void *ctx, char c)
{
    (void)ctx; (void)c;
    return 10;
}

static void batch43_tests(Menu *menu, const LevelList *levels)
{
    MenuQuad quads[8];
    MenuBackdropPreset preset;
    char buf[256], wrapped[512];
    double uv[4], pos[3], focus[3];
    int i;

    /* Border quads 0x00453da0 + cell UVs 0x00453b00. */
    CHECK(menu_border_quads(116, 464, 16, 368, quads) == 8,
          "border quad count");
    CHECK(quads[0].x == 8 && quads[0].y == 360 &&
          quads[0].w == 8 && quads[0].cell == 0,
          "border TL normalised");
    CHECK(quads[1].x == 16 && quads[1].w == 100 &&
          quads[3].h == 96 && quads[7].x == 116,
          "border edges");
    CHECK(menu_quad_cell(3, uv) && uv[1] == 0.8125,
          "quad cell uv");
    CHECK(!menu_quad_cell(8, uv), "quad cell range");

    /* Error format 0x0043cd20 + text drawf 0x0043ced0. */
    CHECK(menu_error_format(buf, sizeof buf,
                            "too many %s", "rrects") > 0 &&
          strcmp(buf, "too many rrects\r\n") == 0,
          "error format crlf");
    menu->debug_print = 0;
    menu->n_debug_lines = 0;
    CHECK(menu_text_drawf(menu, "score %d", 42) &&
          menu->n_debug_lines == 1 &&
          strcmp(menu->debug_lines[0], "score 42") == 0 &&
          menu->debug_print == 0, "text drawf ungated");

    /* Briefing wrap 0x00463df0: '@' blank, lines. */
    i = menu_briefing_wrap("alpha beta@gamma delta",
                           110, glyph_w, NULL,
                           wrapped, sizeof wrapped);
    CHECK(i >= 2 && strchr(wrapped, '@') == NULL &&
          strchr(wrapped, '\n') != NULL, "briefing wrap");

    /* Modem page 0x00452110: defaults, labels, cycle,
     * launch, exit; reachable from net page. */
    CHECK(menu->modem[0] == 0 && menu->modem[1] == 11 &&
          menu->modem[4] == 4, "modem defaults");
    menu->screen = MENU_SCREEN_NET;
    menu->selection = 4;
    menu_key(menu, levels, MENU_KEY_ENTER);
    CHECK(menu->screen == MENU_SCREEN_MODEM &&
          menu_row_count(menu, levels) == 7, "modem page");
    menu_row_label(menu, levels, 2, buf, sizeof buf);
    CHECK(strstr(buf, "57600") != NULL, "modem baud label");
    menu->selection = 2;
    menu_key(menu, levels, MENU_KEY_RIGHT);
    CHECK(menu->modem[1] == 12, "modem baud cycle");
    menu_key(menu, levels, MENU_KEY_LEFT);
    menu->selection = 1;
    menu_key(menu, levels, MENU_KEY_LEFT);
    CHECK(menu->modem[0] == 3, "modem comport wrap");
    menu_key(menu, levels, MENU_KEY_RIGHT);
    menu->selection = 0;
    menu_key(menu, levels, MENU_KEY_ENTER);
    CHECK(menu->modem_launched, "modem launch recorded");
    menu->selection = 6;
    menu_key(menu, levels, MENU_KEY_ENTER);
    CHECK(menu->screen == MENU_SCREEN_NET, "modem exit");

    /* End stats 0x00463220 + outcome 0x00463330. */
    menu_mission_end(menu, 600, 1, 1234);
    CHECK(menu->end_stats.level == 600 &&
          menu->end_stats.score == 1234 &&
          menu->end_stats.total == menu->total_score,
          "end stats snapshot");
    CHECK(menu_mission_outcome(menu, 0x10) == 0x10 &&
          menu->pending_level == 601 &&
          menu->screen == MENU_SCREEN_BRIEFING,
          "outcome advance");
    CHECK(menu_mission_outcome(menu, 8) == 8 &&
          menu->screen == MENU_SCREEN_HIGHSCORE,
          "outcome highscore");
    CHECK(menu_mission_outcome(menu, 0x40) == 0x40 &&
          menu->outcome_flags == 0, "outcome clear");
    CHECK(menu_mission_outcome(menu, 0x80) == 0x80 &&
          menu->screen == MENU_SCREEN_MAIN,
          "outcome reset");

    /* Backdrop presets 0x00454070. */
    CHECK(menu_backdrop_preset(0, &preset) &&
          preset.centre[0] == 72909 &&
          preset.sky[0] == 18 && preset.sky[2] == 69,
          "backdrop preset 0");
    CHECK(menu_backdrop_preset(4, &preset) &&
          preset.ambient[0] == 2, "backdrop preset dark");
    CHECK(!menu_backdrop_preset(6, &preset),
          "backdrop preset range");
    menu_backdrop_preset(0, &preset);
    menu_backdrop_camera(&preset, 0.0, pos, focus);
    CHECK(pos[0] == 72909 && pos[2] == 199000 - 9000 &&
          focus[2] == 199000 - 12000, "backdrop camera");

    /* Modem screen renders (screenshot local-only). */
    {
        RenderImage img;
        MenuRenderStats st;
        menu->screen = MENU_SCREEN_MODEM;
        menu->selection = 1;
        render_image_alloc(&img, 640, 480);
        menu_render(menu, levels, NULL, &img, &st);
        CHECK(st.rows_drawn == 7 && st.text_pixels > 500,
              "modem render");
        render_ppm_save("docs/images/menu-modem.ppm", &img);
        render_image_free(&img);
    }
    menu->screen = MENU_SCREEN_MAIN;
    printf("batch43 menu tests ok\n");
}

static void batch44_tests(Menu *menu)
{
    const double pi = 3.141592653589793;
    double basis[12], cur, tgt;
    double a[3] = {2, 0, 0}, b[3] = {0, 3, 0};
    double c[3] = {0, 0, 0}, pos[3] = {10, 20, 30};
    MenuCamPath path;
    MenuCamWaypoint wp[4] = {
        {{0, 0, 0}, {0, 0, 0}},
        {{5, 5, 5}, {0.01, 0, 0}},
        {{500, 0, 0}, {0, 0, 0}},
        {{1234, 0, 0}, {0, 0, 0}}
    };

    /* Basis 0x00446ab0: rows normalised, zero row kept. */
    menu_basis_from_vectors(basis, a, b, c, pos);
    CHECK(basis[0] == 1 && basis[4] == 1 && basis[8] == 0 &&
          basis[9] == 10 && basis[11] == 30, "basis rows");

    /* Angle ease 0x0044e4c0: min/cap/wrap both. */
    cur = 0; tgt = 0.2;
    menu_angle_ease(&cur, &tgt);
    CHECK(cur == pi / 64.0, "angle ease min step");
    cur = 0; tgt = 10;
    menu_angle_ease(&cur, &tgt);
    CHECK(cur == pi / 8.0, "angle ease cap");
    cur = 2 * pi - 0.01; tgt = 2 * pi + 0.5;
    menu_angle_ease(&cur, &tgt);
    CHECK(cur < 0.1 && tgt < 0.6 && tgt > 0.4,
          "angle ease wraps both");
    cur = 1; tgt = 1;
    menu_angle_ease(&cur, &tgt);
    CHECK(cur == 1, "angle ease equal no-op");

    /* Anchor 0x00459c70. */
    menu_battlescape_anchor(menu, 400, 300, 0);
    CHECK(menu->anchor_x == 80 && menu->anchor_y == 60,
          "anchor offset");
    menu_battlescape_anchor(menu, 400, 300, 1);
    CHECK(menu->anchor_x == 400 &&
          menu->anchor_centred_x == 400 &&
          menu->anchor_centred_y == 300, "anchor centred");

    /* Cam path 0x00468c70: seed, close advance, sentinel. */
    memset(&path, 0, sizeof path);
    menu_cam_path_advance(&path, wp);
    CHECK(path.idx == 2 && path.tgt_pos[0] == 5,
          "cam path seed+advance");
    path.cur_pos[0] = 500;
    path.cur_pos[1] = path.cur_pos[2] = 0;
    path.cur_ang[0] = path.cur_ang[1] = path.cur_ang[2] = 0;
    menu_cam_path_advance(&path, wp);
    CHECK(path.idx == 0, "cam path sentinel loops");

    /* Fade quads 0x0046e270: retail caller values. */
    menu_fade_quads(menu, 1.0, 0, 0x60, 0, 0xc0);
    CHECK(menu->fade_quad_colour[0][0] == 0xc0006000u &&
          menu->fade_quad_colour[0][2] == 0xc0000000u &&
          menu->fade_quad_colour[1][0] == 0xc0000000u &&
          menu->fade_quad_colour[1][2] == 0xc0006000u,
          "fade quad colours");
    menu_fade_quads(menu, 0.5, 0, 0x60, 0, 0xc0);
    CHECK(menu->fade_quad_colour[0][0] == 0x60003000u,
          "fade quad alpha scale");

    /* Player banner 0x004762a0: once only. */
    menu->n_debug_lines = 0;
    CHECK(menu_player_banner(menu, "tank1", "bug") == 2 &&
          strcmp(menu->debug_lines[0],
                 "PLAYER 1 tank1") == 0 &&
          strcmp(menu->debug_lines[1],
                 "PLAYER 2 bug") == 0, "player banner");
    CHECK(menu_player_banner(menu, "tank1", NULL) == 0,
          "player banner once");
    printf("batch44 menu tests ok\n");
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
    /* Batch 61: retail mode order arcade/campaign
     * action/campaign tactics/network/split/Exit, then
     * bodycount/defence/teamplay deviation rows. */
    menu_row_label(&menu, &levels, 0, buf, sizeof buf);
    CHECK(strstr(buf, "rcade") != NULL, "mode row0 %s", buf);
    menu_row_label(&menu, &levels, 3, buf, sizeof buf);
    CHECK(strstr(buf, "etwork") != NULL, "mode row3 %s", buf);
    menu_row_label(&menu, &levels, 6, buf, sizeof buf);
    CHECK(strstr(buf, "ody") != NULL, "mode row6 %s", buf);
    CHECK(menu_row_count(&menu, &levels) == 9,
          "mode rows %d", menu_row_count(&menu, &levels));
    /* Batch 66: split row (4) opens create with the
     * split-screen flag set; action row clears it. */
    menu.selection = 4;
    menu_key(&menu, &levels, MENU_KEY_ENTER);
    CHECK(menu.screen == MENU_SCREEN_CREATE &&
          menu.split_screen == 1,
          "split row -> create + split flag");
    menu_key(&menu, &levels, MENU_KEY_BACK);
    menu.screen = MENU_SCREEN_MODE;
    menu.selection = 1;
    menu_key(&menu, &levels, MENU_KEY_ENTER);
    CHECK(menu.split_screen == 0,
          "action row clears split flag");
    menu.screen = MENU_SCREEN_MODE;
    menu.selection = 0;
    menu_key(&menu, &levels, MENU_KEY_DOWN);
    act = menu_key(&menu, &levels, MENU_KEY_ENTER);
    CHECK(menu.screen == MENU_SCREEN_PHASE &&
          menu.mode == 0, "to phase action mode %d",
          menu.mode);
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
    /* Batch 60: Audio is options row 0; Music is audio
     * row 0, Sfx Volume row 1 (0..100). */
    menu.selection = 0;
    menu_key(&menu, &levels, MENU_KEY_ENTER);
    CHECK(menu.screen == MENU_SCREEN_AUDIO, "audio page");
    shot(&menu, &levels, images, "menu-audio.ppm");
    menu.selection = 0;
    act = menu_key(&menu, &levels, MENU_KEY_RIGHT);
    CHECK(act == MENU_ACTION_OPTIONS_CHANGED &&
          menu.options.music == 0, "music toggled off");
    menu_key(&menu, &levels, MENU_KEY_RIGHT);
    CHECK(menu.options.music == 1, "music toggled on");
    menu.options.sfx_volume = 95;
    menu.selection = 1;
    for (i = 0; i < 10; i++)
        menu_key(&menu, &levels, MENU_KEY_RIGHT);
    CHECK(menu.options.sfx_volume == 100,
          "volume clamp %d", menu.options.sfx_volume);
    menu_key(&menu, &levels, MENU_KEY_BACK);
    CHECK(menu.screen == MENU_SCREEN_OPTIONS,
          "audio back to options");
    shot(&menu, &levels, images, "menu-options.ppm");
    /* Difficulty is its own page (options row 2). */
    menu.selection = 2;
    menu_key(&menu, &levels, MENU_KEY_ENTER);
    CHECK(menu.screen == MENU_SCREEN_DIFFICULTY,
          "difficulty page");
    menu_row_label(&menu, &levels, 0, buf, sizeof buf);
    printf("difficulty row: %s\n", buf);
    menu_key(&menu, &levels, MENU_KEY_BACK);
    CHECK(menu.screen == MENU_SCREEN_OPTIONS,
          "difficulty back");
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
    menu.selection = 4; /* teamplay deviation row */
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
    menu.selection = 3; /* retail Exit row */
    menu_key(&menu, &levels, MENU_KEY_ENTER);
    CHECK(menu.screen == MENU_SCREEN_CONFIRM_EXIT,
          "confirm exit");
    menu.selection = 1;
    menu_key(&menu, &levels, MENU_KEY_ENTER);
    CHECK(menu.screen == MENU_SCREEN_MAIN, "cancel exit");
    menu.selection = 3;
    menu_key(&menu, &levels, MENU_KEY_ENTER);
    act = menu_key(&menu, &levels, MENU_KEY_ENTER);
    CHECK(act == MENU_ACTION_QUIT, "quit action");

    /* Mouse click selects + activates. */
    menu_show_main(&menu);
    act = menu_click(&menu, &levels, 320, MENU_ROW_Y + 2 * MENU_ROW_H,
                     1);
    CHECK(menu.screen == MENU_SCREEN_OPTIONS,
          "click options row");

    /* Mouse hover highlight (0x0044ed40, batch 40) +
     * create-page minutes table. */
    menu_show_main(&menu);
    menu.transition_active = 0;
    CHECK(menu_hover(&menu, &levels,
                     MENU_ROW_Y + 2 * MENU_ROW_H + 1) == 1 &&
          menu.selection == 2, "hover moves selection");
    CHECK(menu_hover(&menu, &levels,
                     MENU_ROW_Y + 2 * MENU_ROW_H + 1) == 0,
          "hover same row no change");
    CHECK(menu_hover(&menu, &levels, 0) == 0 &&
          menu.selection == 2, "hover above rows ignored");
    menu.create_time = 0;
    CHECK(menu_create_minutes(&menu) == 5,
          "create minutes first");
    menu.create_time = 17;
    CHECK(menu_create_minutes(&menu) == 120,
          "create minutes last");
    menu.create_time = 0;

    /* ---- Batch 18 page screens ---- */
    {
        char label[160];
        Menu again;
        /* Options -> controls hub -> keyboard rebind. */
        menu_show_main(&menu);
        menu.in_game = 0;
        menu.selection = 2; /* retail Options row */
        menu_key(&menu, &levels, MENU_KEY_ENTER);
        CHECK(menu.screen == MENU_SCREEN_OPTIONS, "b18 options");
        menu.selection = 4;  /* Controller (batch 60) */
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
        /* Video page (options row 1, batch 60 retail
         * order: fog row 2, red row 10, resolution
         * deviation row 13). */
        menu.selection = 1;
        menu_key(&menu, &levels, MENU_KEY_ENTER);
        CHECK(menu.screen == MENU_SCREEN_VIDEO, "video page");
        shot(&menu, &levels, images, "menu-video.ppm");
        menu.selection = 13;
        menu_key(&menu, &levels, MENU_KEY_RIGHT);
        CHECK(menu.options.resolution == 1, "resolution up");
        menu.selection = 2;
        menu_key(&menu, &levels, MENU_KEY_RIGHT);
        CHECK(menu.options.video_fog == 0, "fog off");
        menu.selection = 10;
        menu_key(&menu, &levels, MENU_KEY_RIGHT);
        CHECK(menu.options.gamma_rgb[0] == 4, "gamma r pct");
        menu_key(&menu, &levels, MENU_KEY_BACK);
        CHECK(menu.screen == MENU_SCREEN_OPTIONS,
              "video back");
        /* Statistics (options row 3) + intro.  Retail
         * options has no presents row (batch 60); intro
         * is reached by attract idle, shown directly. */
        menu.selection = 3;
        menu_key(&menu, &levels, MENU_KEY_ENTER);
        CHECK(menu.screen == MENU_SCREEN_SYSTEM, "system page");
        shot(&menu, &levels, images, "menu-system.ppm");
        menu_key(&menu, &levels, MENU_KEY_BACK);
        menu.screen = MENU_SCREEN_INTRO;
        menu.selection = 0;
        shot(&menu, &levels, images, "menu-intro.ppm");
        menu_key(&menu, &levels, MENU_KEY_DOWN);
        CHECK(menu.screen == MENU_SCREEN_MAIN,
              "intro any-key skip to main");
        menu.selection = 2;
        menu_key(&menu, &levels, MENU_KEY_ENTER);
        CHECK(menu.screen == MENU_SCREEN_OPTIONS,
              "back to options for persistence");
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
              again.options.gamma_rgb[0] == 4 &&
              again.options.flip_x == 1 &&
              again.options.sensitivity == 6 &&
              again.options.force_strength == 6,
              "video/controller persisted");
        menu_free(&again);
        /* Batch 67: per-player config.  Hub row 0 toggles
         * player; P2 keyboard capture edits kb2 only and
         * persists; P1 bindings untouched. */
        menu.selection = 4;
        menu_key(&menu, &levels, MENU_KEY_ENTER);
        CHECK(menu.screen == MENU_SCREEN_CONTROLS &&
              menu.controls_player == 0, "b67 hub p1");
        menu.selection = 0;
        menu_key(&menu, &levels, MENU_KEY_ENTER);
        CHECK(menu.controls_player == 1, "b67 hub p2");
        menu_row_label(&menu, &levels, 0, label,
                       sizeof label);
        CHECK(strstr(label, "2") != NULL, "b67 label p2");
        menu.controller2 = 0; /* bump may have moved it */
        menu.selection = 2;
        menu_key(&menu, &levels, MENU_KEY_ENTER);
        CHECK(menu.screen == MENU_SCREEN_KEYBOARD,
              "b67 p2 keyboard page");
        CHECK(menu.kb2_bindings[0] == 229,
              "b67 p2 fire default RShift");
        menu.selection = 0;
        menu_key(&menu, &levels, MENU_KEY_ENTER);
        menu_capture(&menu, 11);
        CHECK(menu.kb2_bindings[0] == 11 &&
              menu.kb_bindings[0] == 80,
              "b67 p2 capture isolated");
        menu_key(&menu, &levels, MENU_KEY_BACK);
        menu.selection = 1;
        menu_key(&menu, &levels, MENU_KEY_RIGHT);
        /* Batch 69 conflict bump: P2 stepped into
         * P1's type, so P2 bumps again (hub
         * 0x004629d0 equality arm). */
        CHECK(menu.controller2 == 2 &&
              menu.options.controller == 1,
              "b69 p2 type bumped off p1");
        menu_save_config(&menu);
        CHECK(menu_init(&again, app,
                        "/tmp/incoming-menu-test"),
              "b67 re-init");
        CHECK(again.kb2_bindings[0] == 11 &&
              again.controller2 == 2,
              "b67 p2 config persisted");
        menu_free(&again);
        menu.controls_player = 0;
        menu_key(&menu, &levels, MENU_KEY_BACK);
        CHECK(menu.screen == MENU_SCREEN_OPTIONS,
              "b67 back to options");
        /* Briefing scroll: 480 -> -0.5/frame, reset
         * below 240. */
        menu.screen = MENU_SCREEN_BRIEFING;
        menu.brief_scroll_y = 480.0;
        menu_frame_step(&menu, 1);
        CHECK(menu.brief_scroll_y == 479.5,
              "b67 briefing scroll step");
        menu.brief_scroll_y = 240.0;
        menu_frame_step(&menu, 1);
        CHECK(menu.brief_scroll_y == 480.0,
              "b67 briefing scroll reset");
        menu.screen = MENU_SCREEN_OPTIONS;
        /* Intro waypoint tables. */
        {
            int n = 0;
            const MenuCamWaypoint *wp =
                menu_intro_waypoints(1, &n);
            CHECK(wp && n == 10 &&
                  wp[0].pos[2] == 560 &&
                  wp[7].ang[2] > 6.28 &&
                  wp[9].pos[0] == 1234,
                  "b67 intro path 1");
            wp = menu_intro_waypoints(0, &n);
            CHECK(wp && n == 5 && wp[4].pos[0] == 1234,
                  "b67 intro path 0");
            CHECK(menu_intro_waypoints(4, &n) == NULL,
                  "b67 intro path range");
        }
        /* Intro step (batch 68): seeds at waypoint 0,
         * eases toward waypoint 1, cycle advances on
         * loop. */
        {
            int f, saw_cycle2 = 0;
            menu.intro_cycle = 1;
            menu.intro_cam_idx = 0;
            menu_intro_step(&menu);
            CHECK(menu.intro_cam_pos[2] < 560 &&
                  menu.intro_cam_pos[2] > 500,
                  "b68 intro seed+ease");
            for (f = 0; f < 4000; f++) {
                menu_intro_step(&menu);
                if (menu.intro_cycle == 2)
                    saw_cycle2 = 1;
            }
            CHECK(saw_cycle2, "b68 intro cycle advances");
        }
        /* Reset options asks first (batch 60 confirm
         * page, default no), then restores defaults. */
        menu.selection = 5;
        menu_key(&menu, &levels, MENU_KEY_ENTER);
        CHECK(menu.screen == MENU_SCREEN_RESET_CONFIRM &&
              menu.selection == 1, "reset confirm default no");
        menu_key(&menu, &levels, MENU_KEY_ENTER);
        CHECK(menu.screen == MENU_SCREEN_OPTIONS &&
              menu.options.resolution == 1,
              "reset cancelled keeps options");
        menu.selection = 5;
        menu_key(&menu, &levels, MENU_KEY_ENTER);
        menu.selection = 0;
        act = menu_key(&menu, &levels, MENU_KEY_ENTER);
        CHECK(act == MENU_ACTION_OPTIONS_CHANGED &&
              menu.screen == MENU_SCREEN_OPTIONS &&
              menu.options.resolution == 0 &&
              menu.options.video_fog == 1 &&
              menu.kb_bindings[0] == 44,
              "reset options");
        printf("batch18 page tests ok\n");
    }
    /* Batch 60 options/audio/video alignment: retail
     * defaults, row order, speaker geometry skip,
     * filter interactions, legacy config migration. */
    {
        char label[160];
        Menu again;
        FILE *f;
        /* Defaults after the reset above. */
        CHECK(menu.options.detail == 1 &&
              menu.options.video_lighting == 1 &&
              menu.options.video_frame_scaling == 1 &&
              menu.options.video_bilinear == 1 &&
              menu.options.video_trilinear == 1 &&
              menu.options.video_mip == 1 &&
              menu.options.sfx_volume == 100 &&
              menu.options.speaker_type == 4 &&
              menu.options.speaker_geometry == 180,
              "batch60 retail defaults");
        menu.screen = MENU_SCREEN_OPTIONS;
        menu.selection = 0;
        menu_row_label(&menu, &levels, 0, label,
                       sizeof label);
        CHECK(strstr(label, "Audio") != NULL,
              "options row0 Audio: %s", label);
        menu_row_label(&menu, &levels, 3, label,
                       sizeof label);
        CHECK(strstr(label, "statistics") != NULL,
              "options row3 statistics: %s", label);
        CHECK(menu_row_count(&menu, &levels) == 7,
              "options 7 rows");
        /* Audio: geometry row skipped while stereo. */
        menu_key(&menu, &levels, MENU_KEY_ENTER);
        CHECK(menu.screen == MENU_SCREEN_AUDIO &&
              menu_row_count(&menu, &levels) == 8,
              "audio 8 rows incl speech deviation");
        menu.selection = 4;
        menu_key(&menu, &levels, MENU_KEY_DOWN);
        CHECK(menu.selection == 6,
              "geometry skipped for stereo, sel %d",
              menu.selection);
        menu.selection = 4;
        menu_key(&menu, &levels, MENU_KEY_RIGHT);
        CHECK(menu.options.speaker_type == 5,
              "speaker surround");
        menu_key(&menu, &levels, MENU_KEY_DOWN);
        CHECK(menu.selection == 5,
              "geometry reachable for surround");
        menu_key(&menu, &levels, MENU_KEY_LEFT);
        CHECK(menu.options.speaker_geometry == 175,
              "geometry step 5: %d",
              menu.options.speaker_geometry);
        menu_row_label(&menu, &levels, 4, label,
                       sizeof label);
        printf("audio speaker row: %s\n", label);
        menu_key(&menu, &levels, MENU_KEY_BACK);
        /* Video interactions. */
        menu.selection = 1;
        menu_key(&menu, &levels, MENU_KEY_ENTER);
        CHECK(menu_row_count(&menu, &levels) == 16,
              "video 16 rows");
        menu_row_label(&menu, &levels, 1, label,
                       sizeof label);
        CHECK(strstr(label, "lighting") != NULL,
              "video row1 lighting: %s", label);
        menu.selection = 1;
        menu_key(&menu, &levels, MENU_KEY_LEFT);
        CHECK(menu.options.video_lighting == 0,
              "lighting off");
        menu_key(&menu, &levels, MENU_KEY_RIGHT);
        CHECK(menu.options.video_lighting == 1,
              "lighting on");
        menu.selection = 9;
        menu_key(&menu, &levels, MENU_KEY_RIGHT);
        CHECK(menu.options.video_frame_scaling == 0,
              "frame scaling off");
        menu_key(&menu, &levels, MENU_KEY_RIGHT);
        CHECK(menu.options.video_frame_scaling == 1,
              "frame scaling on");
        /* Trilinear off, bilinear off, mip off; then
         * bilinear on with mip on re-sets trilinear. */
        menu.selection = 8;
        menu_key(&menu, &levels, MENU_KEY_RIGHT);
        CHECK(menu.options.video_trilinear == 0 &&
              menu.options.video_bilinear == 1 &&
              menu.options.video_mip == 1,
              "trilinear off keeps bilinear/mip");
        menu.selection = 7;
        menu_key(&menu, &levels, MENU_KEY_RIGHT);
        CHECK(menu.options.video_bilinear == 0 &&
              menu.options.video_trilinear == 0,
              "bilinear off");
        menu_key(&menu, &levels, MENU_KEY_RIGHT);
        CHECK(menu.options.video_bilinear == 1 &&
              menu.options.video_trilinear == 1,
              "bilinear on + mip on sets trilinear");
        menu.selection = 0;
        menu_key(&menu, &levels, MENU_KEY_LEFT);
        CHECK(menu.options.detail == 0, "detail normal");
        menu_key(&menu, &levels, MENU_KEY_RIGHT);
        CHECK(menu.options.detail == 1, "detail high");
        menu_key(&menu, &levels, MENU_KEY_BACK);
        /* Legacy config migration: 0..10 volume,
         * -10..10 gamma, filter enum. */
        f = fopen("/tmp/incoming-menu-test/incoming.cfg",
                  "w");
        CHECK(f != NULL, "legacy cfg write");
        if (f) {
            fprintf(f, "incoming-cleanroom-config 1\n"
                       "sfx_volume 8\nvideo_filter 0\n"
                       "gamma_r 1\ngamma_g -2\n");
            fclose(f);
        }
        CHECK(menu_init(&again, app,
                        "/tmp/incoming-menu-test"),
              "legacy re-init");
        CHECK(again.options.sfx_volume == 80 &&
              again.options.video_bilinear == 0 &&
              again.options.video_trilinear == 0 &&
              again.options.gamma_rgb[0] == 10 &&
              again.options.gamma_rgb[1] == -20,
              "legacy scales migrated vol %d gamma %d %d",
              again.options.sfx_volume,
              again.options.gamma_rgb[0],
              again.options.gamma_rgb[1]);
        menu_free(&again);
        menu_save_config(&menu);
        printf("batch60 options tests ok\n");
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
        menu.selection = 6;      /* bodycount deviation row */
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
        /* Batch 33 preview craft: render on the create
         * page spawns/rotates the preview, changing craft
         * recreates it, leaving destroys it. */
        {
            RenderImage img;
            MenuRenderStats st;
            long rec;
            menu.screen = MENU_SCREEN_CREATE;
            menu.create_craft = 0;
            render_image_alloc(&img, 640, 480);
            menu_render(&menu, &levels, NULL, &img, &st);
            CHECK(menu.preview_craft[0] == 0 &&
                  menu.preview_angle[0][1] > 0.03,
                  "preview spawned and rotating");
            CHECK(menu.preview_angle[1][1] < 0,
                  "preview slot 1 mirrors same craft");
            rec = menu.preview_recreates;
            menu.create_craft = 10;
            menu_render(&menu, &levels, NULL, &img, &st);
            CHECK(menu.preview_craft[0] == 10 &&
                  menu.preview_recreates > rec &&
                  menu.preview_angle[0][0] == 0,
                  "preview recreated on craft change");
            menu_row_label(&menu, &levels, 2, buf, sizeof buf);
            CHECK(strcmp(buf, "tank1") == 0,
                  "craft name from retail table");
            menu.screen = MENU_SCREEN_MAIN;
            menu_render(&menu, &levels, NULL, &img, &st);
            CHECK(menu.preview_craft[0] == -1,
                  "preview destroyed on leaving page");
            render_image_free(&img);
            printf("batch33 preview tests ok\n");
        }
    }
    batch15_tests(&menu);
    batch41_tests(&menu);
    batch42_tests(&menu);
    batch43_tests(&menu, &levels);
    batch44_tests(&menu);
    menu_free(&menu);
    levels_free(&levels);
    printf(failures ? "FAILURES %d\n" : "all menu tests passed\n",
           failures);
    return failures ? 1 : 0;
}
