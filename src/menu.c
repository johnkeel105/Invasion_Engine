/* menu.c — menu/ui shell (batch 12, docs/MENU.md).
 *
 * Clean-room from behaviour/evidence: menu.txt string table
 * (loader 0x0044a9d0), levels.txt mode groups, s_*.txt
 * briefing sections, incoming.cfg/store.lev/fileN.sav census.
 * Screen layout (row positions, colours) is inference — the
 * retail menu is a 3D setup scene (asc/setup/setup.mdl) with
 * text objects; we draw the setup scene as backdrop in the
 * app and overlay rows in the retail font16 sheet. */
#include "menu.h"
#include "fileio.h"

#include <ctype.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#ifdef _WIN32
#include <direct.h>
#endif

static char *xstrndup(const char *s, size_t n)
{
    char *p = malloc(n + 1);
    if (!p)
        return NULL;
    memcpy(p, s, n);
    p[n] = '\0';
    return p;
}

/* Whole-file read via the batch-45 file layer
 * (retail 0x00448f10 shape: size+1, NUL appended). */
static char *read_file(const char *path, long *size_out)
{
    return fileio_read_all(path, size_out);
}

static void trim(char *s)
{
    char *p = s, *e;
    while (*p && (unsigned char)*p <= ' ')
        p++;
    if (p != s)
        memmove(s, p, strlen(p) + 1);
    e = s + strlen(s);
    while (e > s && (unsigned char)e[-1] <= ' ')
        *--e = '\0';
}

/* Split '#'-separated text into trimmed entries.  Retail
 * loader 0x0044a9d0 does exactly this into a pointer table
 * (cap 226 entries for menu.txt). */
static int split_hash(char *buf, char **out, int cap)
{
    int n = 0;
    char *p = buf;
    while (n < cap) {
        char *hash = strchr(p, '#');
        if (!hash) {
            if (*p) {
                trim(p);
                out[n++] = p;
            }
            break;
        }
        *hash = '\0';
        trim(p);
        out[n++] = p;
        p = hash + 1;
    }
    return n;
}

const char *menu_text(const Menu *menu, int index)
{
    if (index < 0 || index >= menu->ntext ||
        !menu->text[index] || !menu->text[index][0])
        return "?";
    return menu->text[index];
}

int menu_level_for(int mode, int scenario)
{
    /* levels.txt groups.  Action/tactics have 10 scenarios
     * (incl. virus), the rest 6 (Africa..Alien World). */
    static const int base[6] = { 600, 500, 400, 100, 200, 300 };
    static const int count[6] = { 10, 6, 6, 6, 6, 6 };
    if (mode < 0 || mode > 5 || scenario < 0 ||
        scenario >= count[mode])
        return -1;
    return base[mode] + scenario;
}

const char *menu_scenario_name(const Menu *menu, int scenario)
{
    return menu_text(menu, MENU_TXT_AFRICA + scenario);
}

int menu_create_minutes(const Menu *menu)
{
    /* Create-page time-limit minute table 0x004c2ec8. */
    static const int minutes[18] = {
        5, 10, 15, 20, 25, 30, 35, 40, 45, 50, 55,
        60, 70, 80, 90, 100, 110, 120
    };
    int i = menu->create_time;
    if (i < 0 || i >= 18)
        i = 0;
    return minutes[i];
}

static int scenario_count(int mode)
{
    return mode == 0 ? 10 : 6;
}

/* Default bindings: SDL scancode values (platform codes;
 * retail DirectInput defaults not read — inference from
 * the batch-9 control scheme).  Order is the retail
 * keyboard-page row order (labels 37,38,41,42,39,40,
 * 43,44,45,46). */
static const int kb_defaults[MENU_KB_BINDINGS] = {
    44,   /* fire primary: Space */
    224,  /* fire secondary: Left Ctrl */
    80,   /* left: Left arrow */
    79,   /* right: Right arrow */
    82,   /* up: Up arrow */
    81,   /* down: Down arrow */
    26,   /* forward/up: W */
    22,   /* reverse/down: S */
    20,   /* rotate left: Q */
    8     /* rotate right: E */
};
/* Mouse rows (labels 37,38,43,44,45,46): buttons for
 * fire, keys for the rest (retail values >= 0x100 are
 * mouse buttons there; ours >= 256). */
static const int mouse_defaults[MENU_PTR_BINDINGS] = {
    256, 257, 26, 22, 20, 8
};
static const int joy_defaults[MENU_PTR_BINDINGS] = {
    0, 1, 2, 3, 4, 5
};
/* Player-2 keyboard defaults: the batch-66 IJKL cluster
 * as rebindable rows (SDL scancodes).  Row order as
 * kb_defaults: fire RShift, secondary RCtrl, left J,
 * right L, up I, down K, forward [, reverse ],
 * rotate-left U, rotate-right O. */
static const int kb2_defaults[MENU_KB_BINDINGS] = {
    229, 228, 13, 15, 12, 14, 47, 48, 24, 18
};

void menu_reset_options(Menu *menu)
{
    MenuOptions *o = &menu->options;
    /* Retail defaults (options init 0x00449800,
     * batch 60): volume 100, detail high, speaker
     * type 4 (stereo) geometry 180, every video
     * toggle on including lighting/frame scaling/
     * bilinear/trilinear/mip. */
    o->sound = 1; o->music = 1; o->sound3d = 1;
    o->speech = 1; o->sfx_volume = 100;
    o->speaker_type = 4; o->speaker_geometry = 180;
    o->difficulty = 1;
    o->controller = 0; o->detail = 1;
    o->video_lighting = 1; o->video_fog = 1;
    o->video_shadows = 1; o->video_sky = 1;
    o->video_lensflare = 1; o->video_mip = 1;
    o->video_bilinear = 1; o->video_trilinear = 1;
    o->video_frame_scaling = 1;
    o->resolution = 0; o->fullscreen = 0;
    o->gamma_rgb[0] = o->gamma_rgb[1] = o->gamma_rgb[2] = 0;
    o->force_strength = 5;
    o->sensitivity = 5; o->flip_x = 0; o->flip_y = 0;
    memcpy(menu->kb_bindings, kb_defaults,
           sizeof kb_defaults);
    memcpy(menu->mouse_bindings, mouse_defaults,
           sizeof mouse_defaults);
    memcpy(menu->joy_bindings, joy_defaults,
           sizeof joy_defaults);
    menu->controller2 = 0;
    menu->flip2_x = 0; menu->flip2_y = 0;
    memcpy(menu->kb2_bindings, kb2_defaults,
           sizeof kb2_defaults);
    memcpy(menu->mouse2_bindings, mouse_defaults,
           sizeof mouse_defaults);
    memcpy(menu->joy2_bindings, joy_defaults,
           sizeof joy_defaults);
    menu->capturing = -1;
}

static const struct { int w, h; } resolutions[] = {
    { 640, 480 }, { 800, 600 }, { 1024, 768 },
    { 1280, 720 }, { 1280, 960 }, { 1920, 1080 }
};
int menu_resolution_count(void)
{
    return (int)(sizeof resolutions / sizeof resolutions[0]);
}
void menu_resolution(int index, int *w, int *h)
{
    if (index < 0 || index >= menu_resolution_count())
        index = 0;
    *w = resolutions[index].w;
    *h = resolutions[index].h;
}

/* SDL scancode names for the codes a player can plausibly
 * bind; unknown codes print as KEY <n>. */
void menu_binding_name(const Menu *menu, MenuScreen screen,
                       int value, char *buf, size_t buf_size)
{
    static const char *const letters = "ABCDEFGHIJKLMNOPQRSTUVWXYZ";
    (void)menu;
    if (screen == MENU_SCREEN_JOYSTICK) {
        snprintf(buf, buf_size, "%s %d",
                 menu_text(menu, 61), value + 1);
        return;
    }
    if (screen == MENU_SCREEN_MOUSE && value >= 256) {
        snprintf(buf, buf_size, "%s %d",
                 menu_text(menu, MENU_TXT_MOUSE),
                 value - 255);
        return;
    }
    if (value >= 4 && value <= 29) {
        snprintf(buf, buf_size, "%c", letters[value - 4]);
        return;
    }
    if (value >= 30 && value <= 38) {
        snprintf(buf, buf_size, "%c", '1' + value - 30);
        return;
    }
    switch (value) {
    case 39: snprintf(buf, buf_size, "0"); return;
    case 40: snprintf(buf, buf_size, "ENTER"); return;
    case 41: snprintf(buf, buf_size, "ESCAPE"); return;
    case 42: snprintf(buf, buf_size, "BACKSPACE"); return;
    case 43: snprintf(buf, buf_size, "TAB"); return;
    case 44: snprintf(buf, buf_size, "SPACE"); return;
    case 57: snprintf(buf, buf_size, "CAPS LOCK"); return;
    case 75: snprintf(buf, buf_size, "PAGE UP"); return;
    case 76: snprintf(buf, buf_size, "DELETE"); return;
    case 78: snprintf(buf, buf_size, "PAGE DOWN"); return;
    case 79: snprintf(buf, buf_size, "%s",
                 menu_text(menu, 42)); return;
    case 80: snprintf(buf, buf_size, "%s",
                 menu_text(menu, 41)); return;
    case 81: snprintf(buf, buf_size, "%s",
                 menu_text(menu, 40)); return;
    case 82: snprintf(buf, buf_size, "%s",
                 menu_text(menu, 39)); return;
    case 224: snprintf(buf, buf_size, "LEFT CTRL"); return;
    case 225: snprintf(buf, buf_size, "LEFT SHIFT"); return;
    case 226: snprintf(buf, buf_size, "LEFT ALT"); return;
    case 228: snprintf(buf, buf_size, "RIGHT CTRL"); return;
    case 229: snprintf(buf, buf_size, "RIGHT SHIFT"); return;
    case 230: snprintf(buf, buf_size, "RIGHT ALT"); return;
    default:
        if (value >= 58 && value <= 69)
            snprintf(buf, buf_size, "F%d", value - 57);
        else
            snprintf(buf, buf_size, "%s %d",
                     menu_text(menu, 71), value);
        return;
    }
}

int menu_capture(Menu *menu, int code)
{
    int *bindings, n, old;
    if (menu->capturing < 0)
        return 0;
    if (code == 41) {           /* Escape cancels */
        menu->capturing = -1;
        return 1;
    }
    switch (menu->screen) {
    case MENU_SCREEN_KEYBOARD:
        bindings = menu->controls_player
            ? menu->kb2_bindings : menu->kb_bindings;
        n = MENU_KB_BINDINGS;
        break;
    case MENU_SCREEN_MOUSE:
        bindings = menu->controls_player
            ? menu->mouse2_bindings : menu->mouse_bindings;
        n = MENU_PTR_BINDINGS;
        break;
    case MENU_SCREEN_JOYSTICK:
        bindings = menu->controls_player
            ? menu->joy2_bindings : menu->joy_bindings;
        n = MENU_PTR_BINDINGS;
        break;
    default:
        menu->capturing = -1;
        return 0;
    }
    if (menu->capturing >= n) {
        menu->capturing = -1;
        return 0;
    }
    old = bindings[menu->capturing];
    bindings[menu->capturing] = code;
    /* Retail dedupe/swap (0x00468c30): a duplicate of the
     * new value elsewhere takes the old value. */
    menu_binding_dedupe(bindings, n, menu->capturing, old);
    menu->capturing = -1;
    menu_save_config(menu);
    return 1;
}

int menu_init(Menu *menu, const char *app_root,
              const char *save_dir)
{
    char path[1024];
    char *buf;
    int i;
    memset(menu, 0, sizeof *menu);
    snprintf(menu->app_root, sizeof menu->app_root, "%s",
             app_root ? app_root : ".");
    if (save_dir)
        snprintf(menu->save_dir, sizeof menu->save_dir, "%s",
                 save_dir);
    menu_reset_options(menu);
    menu->pending_level = -1;
    menu->pending_slot = -1;
    menu->last_level = -1;
    for (i = 0; i < MENU_SAVE_SLOTS; i++)
        menu->slot_level[i] = -1;
    menu->preview_craft[0] = menu->preview_craft[1] = -1;
    menu->cursor_x = menu->cursor_y = -1;
    menu->cheat_page = menu->cheat_level = -1;
    menu->fps_worst = 1e9;
    /* Modem defaults from .data 0x004c1b78. */
    menu->modem[0] = 0; menu->modem[1] = 11;
    menu->modem[2] = 0; menu->modem[3] = 0;
    menu->modem[4] = 4;
    menu->intro_ease_y = 60.0;
    menu_font_pages_init(menu);

    snprintf(path, sizeof path, "%s/asc/language/menu.txt",
             menu->app_root);
    buf = read_file(path, NULL);
    if (!buf)
        return 0;
    menu->ntext = split_hash(buf, menu->text, MENU_MAX_TEXT);
    /* Entries point into buf; keep it alive via text[0]
     * owner trick: store buf in brief_title slot is wrong,
     * so duplicate each entry and free buf. */
    for (i = 0; i < menu->ntext; i++)
        menu->text[i] = xstrndup(menu->text[i],
                                 strlen(menu->text[i]));
    free(buf);
    snprintf(menu->player_name, sizeof menu->player_name,
             "PLAYER");
    snprintf(menu->net_address, sizeof menu->net_address,
             "127.0.0.1");
    menu->net_port = 26310;
    /* Menu init 0x0044a310 also loads keychar.txt
     * (0x00449c10) after the language select
     * (0x00449db0, stored id 0 = default here). */
    menu_language_select(menu, 0, 0);
    menu_load_keychar(menu);
    menu_load_config(menu);
    menu_refresh_slots(menu);
    menu->screen = MENU_SCREEN_MAIN;
    return menu->ntext > 200;
}

void menu_free(Menu *menu)
{
    int i;
    for (i = 0; i < menu->ntext; i++)
        free(menu->text[i]);
    free(menu->brief_title);
    free(menu->brief_body);
    memset(menu, 0, sizeof *menu);
}

void menu_show_main(Menu *menu)
{
    menu->screen = MENU_SCREEN_MAIN;
    menu->selection = 0;
    menu->in_game = 0;
}

void menu_show_pause(Menu *menu)
{
    menu->screen = MENU_SCREEN_PAUSE;
    menu->selection = 0;
    menu->in_game = 1;
}

void menu_mission_end(Menu *menu, int level, int won,
                      long score)
{
    menu->last_level = level;
    menu->last_won = won;
    menu->last_score = score;
    menu->total_score += score;
    /* High-score entry page idx9: if the score makes the
     * 9-entry table, debrief continue goes to name entry
     * first (flow inference; insert itself is retail
     * 0x0046a250).  Otherwise insert is skipped. */
    menu->pending_highscore =
        (menu->n_high_scores < MENU_HIGH_SCORES ||
         score > menu->high_scores[MENU_HIGH_SCORES - 1].score)
            ? score : -1;
    if (won && level >= 600 && level < 610) {
        int scenario = level - 600;
        if (scenario + 1 > menu->unlocked &&
            scenario + 1 < 10)
            menu->unlocked = scenario + 1;
    }
    menu->screen = MENU_SCREEN_DEBRIEF;
    menu->selection = 0;
    menu->in_game = 0;
    /* Stats snapshot 0x00463220 + outcome flags for the
     * 0x00463330 dispatcher (won = advance 0x10, lost =
     * reset 0x80, qualifying score = high-score 8;
     * flag-to-flow mapping inference). */
    menu_capture_end_stats(menu);
    menu->outcome_flags = (won ? 0x10u : 0x80u) |
        (menu->pending_highscore >= 0 ? 8u : 0u);
    menu_save_config(menu);
}

/* ---------------- rows ---------------- */

int menu_row_count(const Menu *menu, const LevelList *levels)
{
    (void)levels;
    switch (menu->screen) {
    case MENU_SCREEN_MAIN: return 6;    /* retail 4 +
                                         * teamplay/score
                                         * deviation rows */
    case MENU_SCREEN_MODE: return 9;    /* retail 6 +
                                         * bodycount/defence/
                                         * teamplay deviation
                                         * rows */
    case MENU_SCREEN_NET: return 6;     /* name/address/host/join/modem/back */
    case MENU_SCREEN_MODEM: return 7;   /* launch + 5 settings + exit (idx28) */
    case MENU_SCREEN_PHASE:
        return scenario_count(menu->mode) + 1;
    case MENU_SCREEN_OPTIONS: return 7; /* retail 0x4c6040 */
    case MENU_SCREEN_AUDIO: return 8;   /* retail 7 + speech
                                           deviation row */
    case MENU_SCREEN_DIFFICULTY: return 2; /* value + exit */
    case MENU_SCREEN_RESET_CONFIRM: return 2; /* yes/no */
    case MENU_SCREEN_CONTROLS: return 4;
    case MENU_SCREEN_KEYBOARD: return MENU_KB_BINDINGS + 1;
    case MENU_SCREEN_MOUSE: return MENU_PTR_BINDINGS + 3;
    case MENU_SCREEN_JOYSTICK: return MENU_PTR_BINDINGS + 1;
    case MENU_SCREEN_CONTROLLER: return 4;
    case MENU_SCREEN_VIDEO: return 16;  /* retail 14 incl.
                                           exit, + resolution/
                                           fullscreen deviation
                                           rows before Exit */
    case MENU_SCREEN_SCOREBOARD:
        return menu->n_high_scores + 1;
    case MENU_SCREEN_HIGHSCORE: return 2;
    case MENU_SCREEN_INTRO: return 1;
    case MENU_SCREEN_SYSTEM: return 1;
    case MENU_SCREEN_CREATE: return 6; /* type/time/craft/
                                          phase/start/back */
    case MENU_SCREEN_LOAD:
    case MENU_SCREEN_SAVE: return MENU_SAVE_SLOTS + 1;
    case MENU_SCREEN_BRIEFING: return 2; /* start/back */
    case MENU_SCREEN_PAUSE: return 5;
    case MENU_SCREEN_CONFIRM_EXIT: return 2;
    case MENU_SCREEN_DEBRIEF: return 2;
    }
    return 0;
}

static const char *on_off(const Menu *menu, int v)
{
    return menu_text(menu, v ? MENU_TXT_ON : MENU_TXT_OFF);
}

void menu_row_label(const Menu *menu, const LevelList *levels,
                    int row, char *buf, size_t buf_size)
{
    const MenuOptions *o = &menu->options;
    (void)levels;
    buf[0] = '\0';
    switch (menu->screen) {
    case MENU_SCREEN_MAIN:
        /* Retail items 0x004c2c78: Start/Load/Options/
         * Exit.  Teamplay/scoreboard have no retail main
         * row and sit after Exit as deviation rows
         * (batch 61) so both stay reachable. */
        snprintf(buf, buf_size, "%s", menu_text(menu,
            row == 0 ? MENU_TXT_START :
            row == 1 ? MENU_TXT_LOAD :
            row == 2 ? MENU_TXT_OPTIONS :
            row == 3 ? MENU_TXT_EXIT :
            row == 4 ? MENU_TXT_TEAMPLAY : MENU_TXT_SCORE));
        break;
    case MENU_SCREEN_NET:
        switch (row) {
        case 0: snprintf(buf, buf_size, "NAME %s%s",
                    menu->editing == 1 ? menu->edit.buf
                                       : menu->player_name,
                    menu->editing == 1 ? "_" : ""); break;
        case 1: snprintf(buf, buf_size, "HOST %s%s",
                    menu->editing == 2 ? menu->edit.buf
                                       : menu->net_address,
                    menu->editing == 2 ? "_" : ""); break;
        case 2: snprintf(buf, buf_size, "HOST GAME"); break;
        case 3: snprintf(buf, buf_size, "JOIN GAME"); break;
        case 4: snprintf(buf, buf_size, "%s",
                    menu_text(menu, 83)); break;
        default: snprintf(buf, buf_size, "%s",
                    menu_text(menu, MENU_TXT_EXIT_MENU)); break;
        }
        break;
    case MENU_SCREEN_MODEM: {
        /* Retail text items 0x004c2b40: menu.txt ids
         * 84 launch, 85 comport, 86 baud rate, 87 stop
         * bits, 88 parity, 89 flow control, 2 exit;
         * values via ': %s' / ': %d' (0x004ccf80/78). */
        static const int ids[7] = {84, 85, 86, 87, 88, 89, 2};
        if (row == 0 || row == 6)
            snprintf(buf, buf_size, "%s",
                     menu_text(menu, ids[row]));
        else {
            char val[32];
            snprintf(buf, buf_size, "%s: %s",
                     menu_text(menu, ids[row]),
                     menu_modem_value(menu, row, val,
                                      sizeof val));
        }
        break;
    }
    case MENU_SCREEN_MODE: {
        /* Retail items 0x004c2d30: arcade/campaign
         * action/campaign tactics/network/split
         * screen/Exit.  Bodycount/defence/teamplay
         * create modes have no retail mode row (they
         * sit behind network/split in retail) and are
         * deviation rows after Exit (batch 61). */
        static const int ids[9] = {
            MENU_TXT_ARCADE, MENU_TXT_CAMPAIGN_ACTION,
            MENU_TXT_CAMPAIGN_TACTICS, MENU_TXT_NETWORK,
            MENU_TXT_SPLIT_SCREEN, MENU_TXT_EXIT_MENU,
            MENU_TXT_BODYCOUNT, MENU_TXT_DEFENCE,
            MENU_TXT_TEAMPLAY
        };
        snprintf(buf, buf_size, "%s",
                 menu_text(menu, ids[row < 9 ? row : 5]));
        break;
    }
    case MENU_SCREEN_PHASE:
        if (row < scenario_count(menu->mode)) {
            int locked = menu->mode == 0 &&
                         row > menu->unlocked;
            snprintf(buf, buf_size, "%s%s",
                     menu_scenario_name(menu, row),
                     locked ? " -" : "");
        } else
            snprintf(buf, buf_size, "%s",
                     menu_text(menu, MENU_TXT_EXIT_MENU));
        break;
    case MENU_SCREEN_OPTIONS:
        /* Retail options page items 0x004c6040 (batch
         * 60): Audio/Video/difficulty/statistics/
         * Controller/reset options/Exit, bank-0. */
        {
            static const int ids[7] = {
                MENU_TXT_AUDIO, MENU_TXT_VIDEO,
                MENU_TXT_DIFFICULTY, MENU_TXT_STATISTICS,
                MENU_TXT_CONTROLLER, MENU_TXT_RESET,
                MENU_TXT_EXIT
            };
            snprintf(buf, buf_size, "%s",
                     menu_text(menu, ids[row < 7 ? row : 6]));
        }
        break;
    case MENU_SCREEN_AUDIO:
        /* Retail audio page items 0x004c6200: Music/Sfx
         * Volume/sound/3D sound/SPEAKER TYPE/SPEAKER
         * GEOMETRY/Exit, dense, values via ': %s' /
         * ': %d' (0x004ccf74/0x004cd2f4 formats).
         * SPEECH is our deviation row (retail has no
         * speech toggle; gate 0x004ba7c8 exists) placed
         * before Exit. */
        switch (row) {
        case 0: snprintf(buf, buf_size, "%s: %s",
                    menu_text(menu, MENU_TXT_MUSIC),
                    on_off(menu, o->music)); break;
        case 1: snprintf(buf, buf_size, "%s: %d",
                    menu_text(menu, MENU_TXT_SFX_VOL),
                    o->sfx_volume); break;
        case 2: snprintf(buf, buf_size, "%s: %s",
                    menu_text(menu, MENU_TXT_SOUND),
                    on_off(menu, o->sound)); break;
        case 3: snprintf(buf, buf_size, "%s: %s",
                    menu_text(menu, MENU_TXT_SOUND3D),
                    on_off(menu, o->sound3d)); break;
        case 4: snprintf(buf, buf_size, "%s: %s",
                    menu_text(menu, MENU_TXT_SPEAKER_TYPE),
                    menu_text(menu,
                        MENU_TXT_SPEAKER_HEADPHONES +
                        o->speaker_type - 1)); break;
        case 5: snprintf(buf, buf_size, "%s: %d %s",
                    menu_text(menu,
                              MENU_TXT_SPEAKER_GEOMETRY),
                    o->speaker_geometry,
                    menu_text(menu, MENU_TXT_DEGREES));
            break;
        case 6: snprintf(buf, buf_size, "SPEECH: %s",
                    on_off(menu, o->speech)); break;
        default: snprintf(buf, buf_size, "%s",
                    menu_text(menu, MENU_TXT_EXIT)); break;
        }
        break;
    case MENU_SCREEN_DIFFICULTY:
        /* Retail difficulty page idx37 (0x00461ca0):
         * value item (easy/medium/hard ids 216-218)
         * + Exit. */
        if (row == 0)
            snprintf(buf, buf_size, "%s",
                     menu_text(menu, MENU_TXT_EASY +
                               o->difficulty));
        else
            snprintf(buf, buf_size, "%s",
                     menu_text(menu, MENU_TXT_EXIT));
        break;
    case MENU_SCREEN_RESET_CONFIRM:
        /* Options reset confirm items 0x004c6158:
         * 'reset options' title, yes, no. */
        snprintf(buf, buf_size, "%s",
                 menu_text(menu, row == 0 ? MENU_TXT_YES
                                          : MENU_TXT_NO));
        break;
    case MENU_SCREEN_CONTROLS:
        /* Hub idx4 (0x004629d0): player / controller type
         * / configure / exit, binding preview below. */
        switch (row) {
        case 0: snprintf(buf, buf_size, "%s %d",
                    menu_text(menu, 80),
                    menu->controls_player + 1); break;
        case 1: snprintf(buf, buf_size, "%s %s %d",
                    menu_text(menu, MENU_TXT_CONTROLLER),
                    menu_text(menu, MENU_TXT_KEYBOARD +
                              (menu->controls_player
                                   ? menu->controller2
                                   : o->controller)),
                    menu->controls_player + 1); break;
        case 2: snprintf(buf, buf_size, "%s",
                    menu_text(menu, MENU_TXT_CONFIGURE));
            break;
        default: snprintf(buf, buf_size, "%s",
                    menu_text(menu, MENU_TXT_EXIT_MENU));
            break;
        }
        break;
    case MENU_SCREEN_KEYBOARD:
    case MENU_SCREEN_MOUSE:
    case MENU_SCREEN_JOYSTICK: {
        /* Retail label orders (batch 15 evidence):
         * keyboard 37,38,41,42,39,40,43,44,45,46;
         * mouse/joystick 37,38,43,44,45,46. */
        static const int kb_labels[MENU_KB_BINDINGS] = {
            37, 38, 41, 42, 39, 40, 43, 44, 45, 46
        };
        static const int ptr_labels[MENU_PTR_BINDINGS] = {
            37, 38, 43, 44, 45, 46
        };
        int n = menu->screen == MENU_SCREEN_KEYBOARD
                    ? MENU_KB_BINDINGS : MENU_PTR_BINDINGS;
        if (row < n) {
            const int *bind = menu->screen ==
                        MENU_SCREEN_KEYBOARD
                    ? (menu->controls_player
                           ? menu->kb2_bindings
                           : menu->kb_bindings)
                    : menu->screen == MENU_SCREEN_MOUSE
                          ? (menu->controls_player
                                 ? menu->mouse2_bindings
                                 : menu->mouse_bindings)
                          : (menu->controls_player
                                 ? menu->joy2_bindings
                                 : menu->joy_bindings);
            char name[48];
            if (menu->capturing == row)
                snprintf(buf, buf_size, "%s ?",
                         menu_text(menu,
                             menu->screen ==
                                     MENU_SCREEN_KEYBOARD
                                 ? kb_labels[row]
                                 : ptr_labels[row]));
            else {
                menu_binding_name(menu, menu->screen,
                                  bind[row], name,
                                  sizeof name);
                snprintf(buf, buf_size, "%s %s",
                         menu_text(menu,
                             menu->screen ==
                                     MENU_SCREEN_KEYBOARD
                                 ? kb_labels[row]
                                 : ptr_labels[row]),
                         name);
            }
        } else if (menu->screen == MENU_SCREEN_MOUSE &&
                   row < n + 2) {
            snprintf(buf, buf_size, "%s %s",
                     menu_text(menu, row == n
                                 ? MENU_TXT_FLIP_X
                                 : MENU_TXT_FLIP_Y),
                     on_off(menu, menu->controls_player
                         ? (row == n ? menu->flip2_x
                                     : menu->flip2_y)
                         : (row == n ? o->flip_x
                                     : o->flip_y)));
        } else
            snprintf(buf, buf_size, "%s",
                     menu_text(menu, MENU_TXT_EXIT_MENU));
        break;
    }
    case MENU_SCREEN_CONTROLLER:
        /* Page idx10 (0x00467980): configure / sensitivity
         * / force strength / exit. */
        switch (row) {
        case 0: snprintf(buf, buf_size, "%s %s",
                    menu_text(menu, MENU_TXT_JOYSTICK),
                    menu_text(menu, MENU_TXT_CONFIGURE));
            break;
        case 1: snprintf(buf, buf_size, "%s %d",
                    menu_text(menu, MENU_TXT_SENSITIVITY),
                    o->sensitivity * 10); break;
        case 2: snprintf(buf, buf_size, "%s %d",
                    menu_text(menu, 56),
                    o->force_strength * 10); break;
        default: snprintf(buf, buf_size, "%s",
                    menu_text(menu, MENU_TXT_EXIT_MENU));
            break;
        }
        break;
    case MENU_SCREEN_VIDEO: {
        /* Retail video page items 0x004c6560 (batch
         * 60), dense: Detail Level/lighting/fog/
         * shadows/sky/lens flare/mip-mapping/bilinear
         * filtering/trilinear/frame scaling/red/green/
         * blue/Exit.  Resolution/fullscreen have no
         * retail row (DirectDraw mode list unread);
         * kept as named deviation rows after the retail
         * set, before Exit. */
        int w, h;
        menu_resolution(o->resolution, &w, &h);
        switch (row) {
        case 0: snprintf(buf, buf_size, "%s: %s",
                    menu_text(menu, MENU_TXT_DETAIL),
                    menu_text(menu, o->detail
                                 ? MENU_TXT_HIGH
                                 : MENU_TXT_NORMAL)); break;
        case 1: snprintf(buf, buf_size, "%s: %s",
                    menu_text(menu, MENU_TXT_LIGHTING),
                    on_off(menu, o->video_lighting)); break;
        case 2: snprintf(buf, buf_size, "%s: %s",
                    menu_text(menu, MENU_TXT_FOG),
                    on_off(menu, o->video_fog)); break;
        case 3: snprintf(buf, buf_size, "%s: %s",
                    menu_text(menu, MENU_TXT_SHADOWS),
                    on_off(menu, o->video_shadows)); break;
        case 4: snprintf(buf, buf_size, "%s: %s",
                    menu_text(menu, MENU_TXT_SKY),
                    on_off(menu, o->video_sky)); break;
        case 5: snprintf(buf, buf_size, "%s: %s",
                    menu_text(menu, MENU_TXT_LENSFLARE),
                    on_off(menu, o->video_lensflare)); break;
        case 6: snprintf(buf, buf_size, "%s: %s",
                    menu_text(menu, MENU_TXT_MIP),
                    on_off(menu, o->video_mip)); break;
        case 7: snprintf(buf, buf_size, "%s: %s",
                    menu_text(menu, MENU_TXT_BILINEAR),
                    on_off(menu, o->video_bilinear)); break;
        case 8: snprintf(buf, buf_size, "%s: %s",
                    menu_text(menu, MENU_TXT_TRILINEAR),
                    on_off(menu, o->video_trilinear)); break;
        case 9: snprintf(buf, buf_size, "%s: %s",
                    menu_text(menu, MENU_TXT_FRAME_SCALING),
                    on_off(menu,
                           o->video_frame_scaling)); break;
        case 10: case 11: case 12:
            snprintf(buf, buf_size, "%s: %d",
                     menu_text(menu,
                               MENU_TXT_RED + row - 10),
                     o->gamma_rgb[row - 10]);
            break;
        case 13: snprintf(buf, buf_size, "RESOLUTION: %dX%d",
                    w, h); break;
        case 14: snprintf(buf, buf_size, "FULLSCREEN: %s",
                    on_off(menu, o->fullscreen)); break;
        default: snprintf(buf, buf_size, "%s",
                    menu_text(menu, MENU_TXT_EXIT)); break;
        }
        break;
    }
    case MENU_SCREEN_SCOREBOARD:
        if (row < menu->n_high_scores)
            /* Columns drawn separately (batch 63). */
            snprintf(buf, buf_size, "%s", "");
        else
            snprintf(buf, buf_size, "%s",
                     menu_text(menu, MENU_TXT_EXIT_MENU));
        break;
    case MENU_SCREEN_HIGHSCORE:
        if (row == 0)
            snprintf(buf, buf_size, "%s %s%s",
                     menu_text(menu, MENU_TXT_ENTER_NAME),
                     menu->editing == 3 ? menu->edit.buf
                                        : menu->player_name,
                     menu->editing == 3 ? "_" : "");
        else
            snprintf(buf, buf_size, "%s",
                     menu_text(menu, MENU_TXT_CONTINUE));
        break;
    case MENU_SCREEN_INTRO:
    case MENU_SCREEN_SYSTEM:
        snprintf(buf, buf_size, "%s",
                 menu_text(menu, MENU_TXT_EXIT_MENU));
        break;
    case MENU_SCREEN_CREATE: {
        /* Create-game page (batch 22, retail 0x00455930 /
         * 0x004572a0): type label menu.txt 94+type, time
         * " %d:00" from the 0x004c2ec8 minute table
         * (extracted .data), craft name from the
         * netbaddietype registry order, phase label
         * 98+phase.  Layout is inference. */
        /* Craft names from the retail preview table
         * 0x004c116c (stride 0x60, batch 33) — replaces the
         * batch-22 netbaddie-registry guess. */
        static const char *const craft[20] = {
            "helicopter", "cobra", "vtol", "plfight",
            "bug", "lance", "advanced_1", "advanced_2",
            "hfighter", "lbomber", "tank1", "tank2",
            "hovertank", "hovercraft", "A-10", "mig29",
            "lfighter2", "lfighter3", "hfighter2",
            "advanced_4"
        };
        switch (row) {
        case 0:
            snprintf(buf, buf_size, "%s",
                     menu_text(menu, MENU_TXT_BODYCOUNT +
                                     menu->create_type));
            break;
        case 1:
            snprintf(buf, buf_size, "%s %d:00",
                     menu_text(menu, 219),
                     menu_create_minutes(menu));
            break;
        case 2:
            snprintf(buf, buf_size, "%s",
                     craft[menu->create_craft]);
            break;
        case 3:
            snprintf(buf, buf_size, "%s",
                     menu_scenario_name(menu,
                                        menu->create_phase));
            break;
        case 4:
            snprintf(buf, buf_size, "%s",
                     menu_text(menu, MENU_TXT_START));
            break;
        default:
            snprintf(buf, buf_size, "%s",
                     menu_text(menu, MENU_TXT_EXIT_MENU));
            break;
        }
        break;
    }
    case MENU_SCREEN_LOAD:
    case MENU_SCREEN_SAVE:
        if (row < MENU_SAVE_SLOTS) {
            if (menu->slot_level[row] >= 0)
                snprintf(buf, buf_size, "%s %d %s %ld",
                         menu_text(menu, MENU_TXT_MISSION),
                         menu->slot_level[row],
                         menu_text(menu, MENU_TXT_SCORE),
                         menu->slot_score[row]);
            else
                snprintf(buf, buf_size, "-");
        } else
            snprintf(buf, buf_size, "%s",
                     menu_text(menu, MENU_TXT_EXIT_MENU));
        break;
    case MENU_SCREEN_BRIEFING:
        snprintf(buf, buf_size, "%s",
                 row == 0 ? menu_text(menu, MENU_TXT_START)
                          : menu_text(menu, MENU_TXT_EXIT_MENU));
        break;
    case MENU_SCREEN_PAUSE:
        snprintf(buf, buf_size, "%s", menu_text(menu,
            row == 0 ? MENU_TXT_CONTINUE :
            row == 1 ? MENU_TXT_SAVE :
            row == 2 ? MENU_TXT_LOAD :
            row == 3 ? MENU_TXT_OPTIONS : MENU_TXT_EXIT_GAME));
        break;
    case MENU_SCREEN_CONFIRM_EXIT:
        snprintf(buf, buf_size, "%s",
                 menu_text(menu, row == 0 ? MENU_TXT_YES
                                          : MENU_TXT_NO));
        break;
    case MENU_SCREEN_DEBRIEF:
        snprintf(buf, buf_size, "%s",
                 row == 0 ? menu_text(menu, MENU_TXT_CONTINUE)
                          : menu_text(menu, MENU_TXT_MAIN));
        break;
    }
}

static void row_geometry(const Menu *menu, int *y, int *h);
static int menu_row_y(const Menu *menu, int row);
static void goto_screen(Menu *menu, MenuScreen screen)
{
    if (screen != menu->screen)
        menu_transition_begin(menu, menu->screen);
    menu->screen = screen;
    menu->selection = 0;
}

static MenuAction activate(Menu *menu, const LevelList *levels)
{
    int row = menu->selection;
    switch (menu->screen) {
    case MENU_SCREEN_MAIN:
        if (row == 0) goto_screen(menu, MENU_SCREEN_MODE);
        else if (row == 1) {
            menu_refresh_slots(menu);
            goto_screen(menu, MENU_SCREEN_LOAD);
        } else if (row == 2)
            goto_screen(menu, MENU_SCREEN_OPTIONS);
        else if (row == 4) goto_screen(menu, MENU_SCREEN_NET);
        else if (row == 5)
            goto_screen(menu, MENU_SCREEN_SCOREBOARD);
        else {
            menu->return_screen = MENU_SCREEN_MAIN;
            goto_screen(menu, MENU_SCREEN_CONFIRM_EXIT);
        }
        break;
    case MENU_SCREEN_NET:
        if (menu->editing) {
            if (menu->editing == 1)
                snprintf(menu->player_name,
                         sizeof menu->player_name, "%.15s",
                         menu->edit.buf);
            else
                snprintf(menu->net_address,
                         sizeof menu->net_address, "%s",
                         menu->edit.buf);
            menu->editing = 0;
            menu_save_config(menu);
        } else if (row == 0) {
            menu_text_edit_init(&menu->edit,
                                menu->player_name, 15, 3);
            menu->editing = 1;
        } else if (row == 1) {
            menu_text_edit_init(&menu->edit,
                                menu->net_address, 63, 2);
            menu->editing = 2;
        } else if (row == 2 || row == 3) {
            menu->pending_level = menu_level_for(5, 0);
            return row == 2 ? MENU_ACTION_NET_HOST
                            : MENU_ACTION_NET_JOIN;
        } else if (row == 4)
            goto_screen(menu, MENU_SCREEN_MODEM);
        else
            goto_screen(menu, MENU_SCREEN_MAIN);
        break;
    case MENU_SCREEN_MODEM:
        /* Launch (0x00452110 case 0) copies the five
         * settings into the DirectPlay modem config and
         * dials; no serial/modem device here, so launch
         * records the attempt only (named deviation).
         * Exit row / back returns to the net page. */
        if (row == 0)
            menu->modem_launched = 1;
        else if (row == 6)
            goto_screen(menu, MENU_SCREEN_NET);
        break;
    case MENU_SCREEN_MODE:
        /* Retail order arcade/action/tactics/network/
         * split/Exit; internal modes stay 0 action,
         * 1 tactics, 2 arcade, 3 bodycount, 4 defence,
         * 5 teamplay.  Network opens the net page;
         * split screen opens the two-player create
         * page and starts local split-screen (batch 66);
         * deviation rows 6-8 open the
         * bodycount/defence/teamplay create pages
         * (batch 22, retail 0x00455930 / 0x004572a0). */
        if (row <= 2) {
            menu->mode = row == 0 ? 2 : row - 1;
            menu->split_screen = 0;
            goto_screen(menu, MENU_SCREEN_PHASE);
        } else if (row == 3) {
            menu->split_screen = 0;
            goto_screen(menu, MENU_SCREEN_NET);
        } else if (row == 4) {
            menu->mode = 5;
            menu->create_type = 2;
            menu->split_screen = 1; /* batch 66 */
            goto_screen(menu, MENU_SCREEN_CREATE);
        } else if (row >= 6) {
            menu->mode = row - 3;
            menu->create_type = row - 6;
            menu->split_screen = 0;
            goto_screen(menu, MENU_SCREEN_CREATE);
        } else
            goto_screen(menu, MENU_SCREEN_MAIN);
        break;
    case MENU_SCREEN_CREATE:
        if (row == 4) {
            /* Start validation (retail): phase beyond the
             * unlocked maximum jumps focus to the phase
             * row and does not start.  On start the score
             * table clears (0x00455740 tail) and the
             * briefing loads. */
            if (menu->create_phase > 5) {
                menu->selection = 3;
                break;
            }
            menu->mode = 3 + menu->create_type;
            menu->pending_level = menu_level_for(
                menu->mode, menu->create_phase);
            menu->total_score = 0;
            if (levels) {
                const LevelEntry *e =
                    levels_find(levels, menu->pending_level);
                if (e)
                    menu_load_briefing(menu, e);
            }
            goto_screen(menu, MENU_SCREEN_BRIEFING);
        } else if (row == 5)
            goto_screen(menu, MENU_SCREEN_MODE);
        else
            return menu_key(menu, levels, MENU_KEY_RIGHT);
        break;
    case MENU_SCREEN_PHASE:
        if (row < scenario_count(menu->mode)) {
            if (menu->mode == 0 && row > menu->unlocked)
                break;      /* locked scenario */
            menu->pending_level = menu_level_for(menu->mode,
                                                 row);
            if (levels) {
                const LevelEntry *e =
                    levels_find(levels, menu->pending_level);
                if (e)
                    menu_load_briefing(menu, e);
            }
            goto_screen(menu, MENU_SCREEN_BRIEFING);
        } else
            goto_screen(menu, MENU_SCREEN_MODE);
        break;
    case MENU_SCREEN_OPTIONS:
        /* Retail select actions (0x004607f0 jump table,
         * batch 60): Audio idx5, Video idx6, difficulty
         * idx37, statistics idx36, Controller idx4,
         * reset confirm state, Exit to main/pause. */
        switch (row) {
        case 0: goto_screen(menu, MENU_SCREEN_AUDIO); break;
        case 1: goto_screen(menu, MENU_SCREEN_VIDEO); break;
        case 2: goto_screen(menu,
                            MENU_SCREEN_DIFFICULTY); break;
        case 3: goto_screen(menu, MENU_SCREEN_SYSTEM); break;
        case 4: goto_screen(menu, MENU_SCREEN_CONTROLS);
            break;
        case 5:
            goto_screen(menu, MENU_SCREEN_RESET_CONFIRM);
            menu->selection = 1;  /* retail defaults no */
            break;
        default:
            goto_screen(menu, menu->in_game
                              ? MENU_SCREEN_PAUSE
                              : MENU_SCREEN_MAIN);
            break;
        }
        break;
    case MENU_SCREEN_AUDIO:
        if (row == 7)
            goto_screen(menu, MENU_SCREEN_OPTIONS);
        else
            return menu_key(menu, levels, MENU_KEY_RIGHT);
        break;
    case MENU_SCREEN_DIFFICULTY:
        if (row == 1)
            goto_screen(menu, MENU_SCREEN_OPTIONS);
        else
            return menu_key(menu, levels, MENU_KEY_RIGHT);
        break;
    case MENU_SCREEN_RESET_CONFIRM:
        if (row == 0) {
            menu_reset_options(menu);
            menu_save_config(menu);
            goto_screen(menu, MENU_SCREEN_OPTIONS);
            return MENU_ACTION_OPTIONS_CHANGED;
        }
        goto_screen(menu, MENU_SCREEN_OPTIONS);
        break;
    case MENU_SCREEN_CONTROLS:
        if (row == 0)
            /* Retail hub row 0 toggles the player index
             * DAT_004efad0 (0x004629d0). */
            menu->controls_player = !menu->controls_player;
        else if (row == 1)
            return menu_key(menu, levels, MENU_KEY_RIGHT);
        else if (row == 2) {
            /* Configure goes to the page for the chosen
             * controller type (retail hub behaviour). */
            int ct = menu->controls_player
                ? menu->controller2 : menu->options.controller;
            goto_screen(menu,
                        ct == 0 ? MENU_SCREEN_KEYBOARD
                        : ct == 2 ? MENU_SCREEN_MOUSE
                                  : MENU_SCREEN_CONTROLLER);
        }
        else if (row == 3)
            goto_screen(menu, MENU_SCREEN_OPTIONS);
        break;
    case MENU_SCREEN_KEYBOARD:
    case MENU_SCREEN_MOUSE:
    case MENU_SCREEN_JOYSTICK: {
        int n = menu->screen == MENU_SCREEN_KEYBOARD
                    ? MENU_KB_BINDINGS : MENU_PTR_BINDINGS;
        if (menu->capturing >= 0)
            break;          /* app feeds menu_capture */
        if (row < n)
            menu->capturing = row;
        else if (menu->screen == MENU_SCREEN_MOUSE &&
                 row < n + 2)
            return menu_key(menu, levels, MENU_KEY_RIGHT);
        else
            goto_screen(menu, MENU_SCREEN_CONTROLS);
        break;
    }
    case MENU_SCREEN_CONTROLLER:
        if (row == 0)
            goto_screen(menu, MENU_SCREEN_JOYSTICK);
        else if (row == 3)
            goto_screen(menu, MENU_SCREEN_CONTROLS);
        else
            return menu_key(menu, levels, MENU_KEY_RIGHT);
        break;
    case MENU_SCREEN_VIDEO:
        if (row == 15)
            goto_screen(menu, MENU_SCREEN_OPTIONS);
        else
            return menu_key(menu, levels, MENU_KEY_RIGHT);
        break;
    case MENU_SCREEN_SCOREBOARD:
        if (row >= menu->n_high_scores)
            goto_screen(menu, MENU_SCREEN_MAIN);
        break;
    case MENU_SCREEN_HIGHSCORE:
        if (menu->editing == 3) {
            snprintf(menu->player_name,
                     sizeof menu->player_name, "%.15s",
                     menu->edit.buf);
            menu->editing = 0;
        } else if (row == 0) {
            menu_text_edit_init(&menu->edit,
                                menu->player_name, 15, 3);
            menu->editing = 3;
        } else {
            if (menu->pending_highscore >= 0) {
                menu_highscore_insert(
                    menu, menu->player_name,
                    menu->pending_highscore);
                menu->pending_highscore = -1;
                menu_save_config(menu);
            }
            goto_screen(menu, MENU_SCREEN_SCOREBOARD);
        }
        break;
    case MENU_SCREEN_INTRO:
        goto_screen(menu, menu->attract_active
                          ? menu->attract_return
                          : MENU_SCREEN_MAIN);
        menu->attract_active = 0;
        break;
    case MENU_SCREEN_SYSTEM:
        goto_screen(menu, MENU_SCREEN_OPTIONS);
        break;
    case MENU_SCREEN_LOAD:
        if (row < MENU_SAVE_SLOTS &&
            menu->slot_level[row] >= 0) {
            menu->pending_slot = row;
            return MENU_ACTION_LOAD_SLOT;
        }
        if (row >= MENU_SAVE_SLOTS)
            goto_screen(menu, menu->in_game
                              ? MENU_SCREEN_PAUSE
                              : MENU_SCREEN_MAIN);
        break;
    case MENU_SCREEN_SAVE:
        if (row < MENU_SAVE_SLOTS) {
            menu->pending_slot = row;
            return MENU_ACTION_SAVE_SLOT;
        }
        goto_screen(menu, MENU_SCREEN_PAUSE);
        break;
    case MENU_SCREEN_BRIEFING:
        if (row == 0)
            return MENU_ACTION_START_LEVEL;
        goto_screen(menu, MENU_SCREEN_PHASE);
        break;
    case MENU_SCREEN_PAUSE:
        if (row == 0) {
            menu->in_game = 1;
            return MENU_ACTION_RESUME;
        }
        if (row == 1) {
            menu_refresh_slots(menu);
            goto_screen(menu, MENU_SCREEN_SAVE);
        } else if (row == 2) {
            menu_refresh_slots(menu);
            goto_screen(menu, MENU_SCREEN_LOAD);
        } else if (row == 3)
            goto_screen(menu, MENU_SCREEN_OPTIONS);
        else {
            menu->return_screen = MENU_SCREEN_PAUSE;
            goto_screen(menu, MENU_SCREEN_CONFIRM_EXIT);
        }
        break;
    case MENU_SCREEN_CONFIRM_EXIT:
        if (row == 0)
            return MENU_ACTION_QUIT;
        goto_screen(menu, menu->return_screen);
        break;
    case MENU_SCREEN_DEBRIEF:
        if (row == 0 && menu->pending_highscore >= 0) {
            goto_screen(menu, MENU_SCREEN_HIGHSCORE);
        } else if (row == 0) {
            /* Continue: next scenario after a win, retry
             * after a defeat (inference). */
            int level = menu->last_level;
            if (menu->last_won && level >= 600 && level < 609)
                level++;
            menu->pending_level = level;
            if (levels) {
                const LevelEntry *e = levels_find(levels, level);
                if (e)
                    menu_load_briefing(menu, e);
            }
            goto_screen(menu, MENU_SCREEN_BRIEFING);
        } else
            menu_show_main(menu);
        break;
    }
    return MENU_ACTION_NONE;
}

static MenuAction adjust_option(Menu *menu, int dir)
{
    MenuOptions *o = &menu->options;
    if (menu->screen == MENU_SCREEN_CREATE) {
        /* Focus-ring cycling with wrap (retail create
         * page): type 0..2, time index 0..17, craft
         * 0..19, phase 0..5. */
        switch (menu->selection) {
        case 0:
            menu->create_type =
                (menu->create_type + dir + 3) % 3;
            break;
        case 1:
            menu->create_time =
                (menu->create_time + dir + 18) % 18;
            break;
        case 2:
            menu->create_craft =
                (menu->create_craft + dir + 20) % 20;
            break;
        case 3:
            menu->create_phase =
                (menu->create_phase + dir + 6) % 6;
            break;
        }
        return MENU_ACTION_NONE;
    }
    if (menu->screen == MENU_SCREEN_MODEM) {
        /* Ranges from 0x00452110: comport 0..3, baud
         * 0..14, stop 0..2, parity 0..3, flow 0..4,
         * wrapping both ways. */
        static const int ranges[5] = {4, 15, 3, 4, 5};
        int i = menu->selection - 1;
        if (i < 0 || i > 4)
            return MENU_ACTION_NONE;
        menu->modem[i] =
            (menu->modem[i] + dir + ranges[i]) % ranges[i];
        menu_save_config(menu);
        return MENU_ACTION_OPTIONS_CHANGED;
    }
    if (menu->screen == MENU_SCREEN_CONTROLS) {
        if (menu->selection == 0)
            menu->controls_player = !menu->controls_player;
        else if (menu->selection == 1) {
            if (menu->controls_player)
                menu->controller2 =
                    (menu->controller2 + dir + 3) % 3;
            else
                o->controller = (o->controller + dir + 3) % 3;
            /* Conflict resolution (hub 0x004629d0,
             * batch 69): player 2's type is bumped one
             * step in the same direction when it equals
             * player 1's.  Retail also bumps on same
             * parity (both "1"/both "2" sets) and both
             * mouse; our 0/1/2 encoding has no parity
             * sets, so only the equality arm maps. */
            if (o->controller == menu->controller2)
                menu->controller2 =
                    (menu->controller2 + dir + 3) % 3;
        } else
            return MENU_ACTION_NONE;
        menu_save_config(menu);
        return MENU_ACTION_OPTIONS_CHANGED;
    }
    if (menu->screen == MENU_SCREEN_CONTROLLER) {
        if (menu->selection == 1) {
            o->sensitivity += dir;
            if (o->sensitivity < 0) o->sensitivity = 0;
            if (o->sensitivity > 10) o->sensitivity = 10;
        } else if (menu->selection == 2) {
            o->force_strength += dir;
            if (o->force_strength < 0) o->force_strength = 0;
            if (o->force_strength > 10)
                o->force_strength = 10;
        } else
            return MENU_ACTION_NONE;
        menu_save_config(menu);
        return MENU_ACTION_OPTIONS_CHANGED;
    }
    if (menu->screen == MENU_SCREEN_MOUSE) {
        if (menu->selection == MENU_PTR_BINDINGS) {
            if (menu->controls_player)
                menu->flip2_x = !menu->flip2_x;
            else
                o->flip_x = !o->flip_x;
        } else if (menu->selection == MENU_PTR_BINDINGS + 1) {
            if (menu->controls_player)
                menu->flip2_y = !menu->flip2_y;
            else
                o->flip_y = !o->flip_y;
        }
        else
            return MENU_ACTION_NONE;
        menu_save_config(menu);
        return MENU_ACTION_OPTIONS_CHANGED;
    }
    if (menu->screen == MENU_SCREEN_AUDIO) {
        /* Retail audio adjust (0x00460e50, batch 60):
         * music toggles the CD pause state (ours gates
         * music), volume 0..100 step 1, sound/3D
         * toggles (capability-gated in retail; software
         * supports both), speaker type 1..5, geometry
         * 5..180 step 5 (row skipped when type is
         * stereo).  Speech is our deviation row. */
        switch (menu->selection) {
        case 0: o->music = !o->music; break;
        case 1:
            o->sfx_volume += dir;
            if (o->sfx_volume < 0) o->sfx_volume = 0;
            if (o->sfx_volume > 100) o->sfx_volume = 100;
            break;
        case 2: o->sound = !o->sound; break;
        case 3: o->sound3d = !o->sound3d; break;
        case 4:
            o->speaker_type += dir;
            if (o->speaker_type < 1) o->speaker_type = 1;
            if (o->speaker_type > 5) o->speaker_type = 5;
            break;
        case 5:
            o->speaker_geometry += dir * 5;
            if (o->speaker_geometry < 5)
                o->speaker_geometry = 5;
            if (o->speaker_geometry > 180)
                o->speaker_geometry = 180;
            break;
        case 6: o->speech = !o->speech; break;
        default: return MENU_ACTION_NONE;
        }
        menu_save_config(menu);
        return MENU_ACTION_OPTIONS_CHANGED;
    }
    if (menu->screen == MENU_SCREEN_DIFFICULTY) {
        if (menu->selection != 0)
            return MENU_ACTION_NONE;
        o->difficulty = (o->difficulty + dir + 3) % 3;
        menu_save_config(menu);
        return MENU_ACTION_OPTIONS_CHANGED;
    }
    if (menu->screen == MENU_SCREEN_VIDEO) {
        /* Retail video adjust (0x00461f40, batch 60):
         * detail/lighting clamp 0..1 in the adjust
         * direction, the rest toggle; mip/bilinear/
         * trilinear interact (mip on + bilinear on, or
         * bilinear on + mip on, sets trilinear when the
         * device can; trilinear on sets bilinear+mip).
         * Capability row-skipping is not modelled:
         * the software renderer supports every row.
         * RGB -250..250 step 10 shown as percent =
         * stored percent step 4. */
        switch (menu->selection) {
        case 0:
            o->detail = dir > 0 ? 1 : 0;
            break;
        case 1:
            o->video_lighting = dir > 0 ? 1 : 0;
            break;
        case 2: o->video_fog = !o->video_fog; break;
        case 3: o->video_shadows = !o->video_shadows;
            break;
        case 4: o->video_sky = !o->video_sky; break;
        case 5: o->video_lensflare = !o->video_lensflare;
            break;
        case 6:
            o->video_mip = !o->video_mip;
            if (o->video_mip && o->video_bilinear)
                o->video_trilinear = 1;
            break;
        case 7:
            o->video_bilinear = !o->video_bilinear;
            if (o->video_bilinear && o->video_mip)
                o->video_trilinear = 1;
            break;
        case 8:
            o->video_trilinear = !o->video_trilinear;
            if (o->video_trilinear) {
                o->video_bilinear = 1;
                o->video_mip = 1;
            }
            break;
        case 9:
            o->video_frame_scaling =
                !o->video_frame_scaling;
            break;
        case 10: case 11: case 12: {
            int *g = &o->gamma_rgb[menu->selection - 10];
            *g += dir * 4;
            if (*g < -100) *g = -100;
            if (*g > 100) *g = 100;
            break;
        }
        case 13:
            o->resolution = (o->resolution + dir +
                             menu_resolution_count()) %
                            menu_resolution_count();
            break;
        case 14: o->fullscreen = !o->fullscreen; break;
        default: return MENU_ACTION_NONE;
        }
        menu_save_config(menu);
        return MENU_ACTION_OPTIONS_CHANGED;
    }
    if (menu->screen != MENU_SCREEN_OPTIONS)
        return MENU_ACTION_NONE;
    /* Options page itself has no adjustable rows in
     * retail; left/right do nothing there. */
    return MENU_ACTION_NONE;
}

MenuAction menu_key(Menu *menu, const LevelList *levels,
                    MenuKey key)
{
    if (menu->screen == MENU_SCREEN_INTRO) {
        /* Retail intro: any input skips (0x00469220);
         * attract returns to the saved page. */
        goto_screen(menu, menu->attract_active
                          ? menu->attract_return
                          : MENU_SCREEN_MAIN);
        menu->attract_active = 0;
        return MENU_ACTION_NONE;
    }
    int rows = menu_row_count(menu, levels);
    if (rows <= 0)
        return MENU_ACTION_NONE;
    switch (key) {
    case MENU_KEY_UP:
        menu->selection = (menu->selection + rows - 1) % rows;
        /* Retail audio page skips SPEAKER GEOMETRY when
         * speaker type is stereo (0x00460e50). */
        if (menu->screen == MENU_SCREEN_AUDIO &&
            menu->selection == 5 &&
            menu->options.speaker_type == 4)
            menu->selection = 4;
        break;
    case MENU_KEY_DOWN:
        menu->selection = (menu->selection + 1) % rows;
        if (menu->screen == MENU_SCREEN_AUDIO &&
            menu->selection == 5 &&
            menu->options.speaker_type == 4)
            menu->selection = 6;
        break;
    case MENU_KEY_LEFT:
    case MENU_KEY_RIGHT:
        if (menu->screen == MENU_SCREEN_OPTIONS ||
            menu->screen == MENU_SCREEN_AUDIO ||
            menu->screen == MENU_SCREEN_DIFFICULTY ||
            menu->screen == MENU_SCREEN_CONTROLS ||
            menu->screen == MENU_SCREEN_CONTROLLER ||
            menu->screen == MENU_SCREEN_MOUSE ||
            menu->screen == MENU_SCREEN_CREATE ||
            menu->screen == MENU_SCREEN_VIDEO ||
            menu->screen == MENU_SCREEN_MODEM)
            return adjust_option(menu,
                                 key == MENU_KEY_RIGHT ? 1 : -1);
        break;
    case MENU_KEY_ENTER:
        return activate(menu, levels);
    case MENU_KEY_BACK:
        switch (menu->screen) {
        case MENU_SCREEN_MAIN:
            menu->return_screen = MENU_SCREEN_MAIN;
            goto_screen(menu, MENU_SCREEN_CONFIRM_EXIT);
            break;
        case MENU_SCREEN_MODE:
        case MENU_SCREEN_OPTIONS:
        case MENU_SCREEN_LOAD:
            goto_screen(menu, menu->in_game &&
                              menu->screen != MENU_SCREEN_MODE
                              ? MENU_SCREEN_PAUSE
                              : MENU_SCREEN_MAIN);
            break;
        case MENU_SCREEN_PHASE:
        case MENU_SCREEN_CREATE:
            goto_screen(menu, MENU_SCREEN_MODE);
            break;
        case MENU_SCREEN_MODEM:
            goto_screen(menu, MENU_SCREEN_NET);
            break;
        case MENU_SCREEN_NET:
            if (menu->editing)
                menu->editing = 0;
            else
                goto_screen(menu, MENU_SCREEN_MAIN);
            break;
        case MENU_SCREEN_BRIEFING:
            goto_screen(menu, menu->mode >= 3
                                  ? MENU_SCREEN_CREATE
                                  : MENU_SCREEN_PHASE);
            break;
        case MENU_SCREEN_SAVE:
            goto_screen(menu, MENU_SCREEN_PAUSE);
            break;
        case MENU_SCREEN_PAUSE:
            return MENU_ACTION_RESUME;
        case MENU_SCREEN_CONFIRM_EXIT:
            goto_screen(menu, menu->return_screen);
            break;
        case MENU_SCREEN_CONTROLS:
            goto_screen(menu, MENU_SCREEN_OPTIONS);
            break;
        case MENU_SCREEN_KEYBOARD:
        case MENU_SCREEN_MOUSE:
        case MENU_SCREEN_JOYSTICK:
        case MENU_SCREEN_CONTROLLER:
            if (menu->capturing >= 0)
                menu->capturing = -1;
            else
                goto_screen(menu, MENU_SCREEN_CONTROLS);
            break;
        case MENU_SCREEN_VIDEO:
        case MENU_SCREEN_AUDIO:
        case MENU_SCREEN_DIFFICULTY:
        case MENU_SCREEN_RESET_CONFIRM:
        case MENU_SCREEN_SYSTEM:
            goto_screen(menu, MENU_SCREEN_OPTIONS);
            break;
        case MENU_SCREEN_INTRO:
            goto_screen(menu, menu->attract_active
                              ? menu->attract_return
                              : MENU_SCREEN_MAIN);
            menu->attract_active = 0;
            break;
        case MENU_SCREEN_SCOREBOARD:
            goto_screen(menu, MENU_SCREEN_MAIN);
            break;
        case MENU_SCREEN_HIGHSCORE:
            if (menu->editing == 3)
                menu->editing = 0;
            else
                goto_screen(menu, MENU_SCREEN_DEBRIEF);
            break;
        case MENU_SCREEN_DEBRIEF:
            menu_show_main(menu);
            break;
        }
        break;
    }
    return MENU_ACTION_NONE;
}

/* Row whose row_y is the largest at or above y, or -1.
 * Rows are not always monotonic (create page, rebind
 * exit above generated rows). */
static int menu_row_at_y(const Menu *menu,
                         const LevelList *levels, int y)
{
    int rows = menu_row_count(menu, levels);
    int row, best = -1, best_y = -1;
    for (row = 0; row < rows; row++) {
        int ry = menu_row_y(menu, row);
        if (ry <= y && ry > best_y) {
            best_y = ry;
            best = row;
        }
    }
    return best;
}

MenuAction menu_click(Menu *menu, const LevelList *levels,
                      int x, int y, int activate_row)
{
    int row;
    (void)x;
    row = menu_row_at_y(menu, levels, y);
    if (row < 0)
        return MENU_ACTION_NONE;
    menu->selection = row;
    if (activate_row)
        return activate(menu, levels);
    return MENU_ACTION_NONE;
}

int menu_hover(Menu *menu, const LevelList *levels, int y)
{
    /* Retail 0x0044ed40 (batch 40), called by 17 menu
     * pages: when no fade is running (DAT_004d74bc == 0)
     * and the mouse is present, the text item whose
     * 25 px row contains mouse_y - 240 takes the
     * highlight colour bytes, every other item the
     * normal colour.  Selection-as-highlight is our
     * model, so hover moves the selection. */
    int rows = menu_row_count(menu, levels);
    int row;
    if (menu->transition_active || rows <= 0)
        return 0;
    row = menu_row_at_y(menu, levels, y);
    if (row < 0 || row >= rows || row == menu->selection)
        return 0;
    menu->selection = row;
    return 1;
}

int menu_text_input(Menu *menu, int key)
{
    if (!menu->editing)
        return 0;
    /* editing 1/2 = net name/address, 3 = high-score name */
    return menu_text_edit_key(&menu->edit, key), 1;
}

/* ---------------- briefing ---------------- */

/* Level id -> briefing file.  Inference from file names and
 * levels.txt scenario order; virus levels carry sv_*.txt in
 * scenario_text, which wins when present. */
static const char *briefing_file(int level, int tactics)
{
    static const char *const action[6] = {
        "s_africa.txt", "s_arctic.txt", "s_atlantic.txt",
        "s_USA.txt", "s_moon.txt", "s_alien.txt"
    };
    static const char *const tact[6] = {
        "s_africa_tactics.txt", "s_arctic_tactics.txt",
        "s_atlantic_tactics.txt", "s_USA_tactics.txt",
        "s_moon_tactics.txt", "s_alien_tactics.txt"
    };
    int scenario = level % 100;
    if (scenario < 0 || scenario > 5)
        return NULL;
    return tactics ? tact[scenario] : action[scenario];
}

int menu_load_briefing(Menu *menu, const LevelEntry *entry)
{
    char path[1024];
    char *buf, *sections[16];
    int n, i;
    size_t total = 0;
    const char *file = NULL;
    free(menu->brief_title);
    free(menu->brief_body);
    menu->brief_title = NULL;
    menu->brief_body = NULL;
    if (entry->scenario_text &&
        strcmp(entry->scenario_text, "generic.txt") != 0)
        file = entry->scenario_text;
    if (!file)
        file = briefing_file(entry->level,
                             entry->level >= 500 &&
                             entry->level < 600);
    if (!file)
        file = "generic.txt";
    snprintf(path, sizeof path, "%s/asc/language/%s",
             menu->app_root, file);
    buf = read_file(path, NULL);
    if (!buf)
        return 0;
    n = split_hash(buf, sections, 16);
    if (n > 0)
        menu->brief_title = xstrndup(sections[0],
                                     strlen(sections[0]));
    for (i = 1; i < n && i < 5; i++)
        total += strlen(sections[i]) + 2;
    menu->brief_body = malloc(total + 1);
    if (menu->brief_body) {
        menu->brief_body[0] = '\0';
        for (i = 1; i < n && i < 5; i++) {
            strcat(menu->brief_body, sections[i]);
            strcat(menu->brief_body, "\n\n");
        }
    }
    free(buf);
    /* Retail scroll init 480.0 (0x004c690c / 0x004c6af8). */
    menu->brief_scroll_y = 480.0;
    return n > 0;
}

/* ---------------- persistence ---------------- */

static void config_path(const Menu *menu, char *buf,
                        size_t size)
{
    snprintf(buf, size, "%s/incoming.cfg", menu->save_dir);
}

int menu_save_config(const Menu *menu)
{
    char path[1024];
    FILE *f;
    const MenuOptions *o = &menu->options;
    if (!menu->save_dir[0])
        return 0;
#ifdef _WIN32
    _mkdir(menu->save_dir);
#else
    mkdir(menu->save_dir, 0777);
#endif
    config_path(menu, path, sizeof path);
    f = fopen(path, "w");
    if (!f)
        return 0;
    /* Batch 60 scale changes keep legacy keys first
     * (sfx_volume 0..10, gamma_* -10..10, video_filter
     * enum) so older builds still read a sane config;
     * the *_pct / split keys after them win on load. */
    fprintf(f, "incoming-cleanroom-config 1\n"
               "sound %d\nmusic %d\nsound3d %d\nspeech %d\n"
               "sfx_volume %d\nsfx_volume_pct %d\n"
               "speaker_type %d\nspeaker_geometry %d\n"
               "difficulty %d\ncontroller %d\n"
               "detail %d\nunlocked %d\ntotal_score %ld\n",
            o->sound, o->music, o->sound3d, o->speech,
            o->sfx_volume / 10, o->sfx_volume,
            o->speaker_type, o->speaker_geometry,
            o->difficulty, o->controller,
            o->detail, menu->unlocked, menu->total_score);
    fprintf(f, "player_name %s\nnet_address %s\nnet_port %d\n",
            menu->player_name, menu->net_address,
            menu->net_port);
    fprintf(f, "video_fog %d\nvideo_mip %d\n"
               "video_shadows %d\nvideo_sky %d\n"
               "video_filter %d\nvideo_lensflare %d\n"
               "video_lighting %d\nvideo_bilinear %d\n"
               "video_trilinear %d\n"
               "video_frame_scaling %d\n"
               "resolution %d\nfullscreen %d\n"
               "gamma_r %d\ngamma_g %d\ngamma_b %d\n"
               "gamma_r_pct %d\ngamma_g_pct %d\n"
               "gamma_b_pct %d\n"
               "sensitivity %d\nflip_x %d\nflip_y %d\n"
               "force_strength %d\ntotal_frames %ld\n",
            o->video_fog, o->video_mip, o->video_shadows,
            o->video_sky,
            o->video_trilinear ? 2
                : o->video_bilinear ? 1 : 0,
            o->video_lensflare, o->video_lighting,
            o->video_bilinear, o->video_trilinear,
            o->video_frame_scaling, o->resolution,
            o->fullscreen, o->gamma_rgb[0] / 10,
            o->gamma_rgb[1] / 10, o->gamma_rgb[2] / 10,
            o->gamma_rgb[0], o->gamma_rgb[1],
            o->gamma_rgb[2],
            o->sensitivity, o->flip_x, o->flip_y,
            o->force_strength, menu->total_frames);
    {
        int i;
        fprintf(f, "kb_bindings");
        for (i = 0; i < MENU_KB_BINDINGS; i++)
            fprintf(f, " %d", menu->kb_bindings[i]);
        fprintf(f, "\nmouse_bindings");
        for (i = 0; i < MENU_PTR_BINDINGS; i++)
            fprintf(f, " %d", menu->mouse_bindings[i]);
        fprintf(f, "\njoy_bindings");
        for (i = 0; i < MENU_PTR_BINDINGS; i++)
            fprintf(f, " %d", menu->joy_bindings[i]);
        /* Batch 67 player-2 config. */
        fprintf(f, "\ncontroller2 %d\nflip2_x %d\n"
                   "flip2_y %d\nkb2_bindings",
                menu->controller2, menu->flip2_x,
                menu->flip2_y);
        for (i = 0; i < MENU_KB_BINDINGS; i++)
            fprintf(f, " %d", menu->kb2_bindings[i]);
        fprintf(f, "\nmouse2_bindings");
        for (i = 0; i < MENU_PTR_BINDINGS; i++)
            fprintf(f, " %d", menu->mouse2_bindings[i]);
        fprintf(f, "\njoy2_bindings");
        for (i = 0; i < MENU_PTR_BINDINGS; i++)
            fprintf(f, " %d", menu->joy2_bindings[i]);
        fprintf(f, "\nmodem %d %d %d %d %d\n",
                menu->modem[0], menu->modem[1],
                menu->modem[2], menu->modem[3],
                menu->modem[4]);
    }
    {
        int i;
        for (i = 0; i < menu->n_high_scores; i++)
            fprintf(f, "highscore %ld %ld %ld %ld %ld %s\n",
                    menu->high_scores[i].score,
                    menu->high_scores[i].shots,
                    menu->high_scores[i].missiles,
                    menu->high_scores[i].deaths,
                    menu->high_scores[i].kills,
                    menu->high_scores[i].name);
    }
    fclose(f);
    return 1;
}

int menu_load_config(Menu *menu)
{
    char path[1024], line[256], key[64];
    long value;
    FILE *f;
    if (!menu->save_dir[0])
        return 0;
    config_path(menu, path, sizeof path);
    f = fopen(path, "r");
    if (!f)
        return 0;
    while (fgets(line, sizeof line, f)) {
        char sval[64];
        if (sscanf(line, "%63s %63s", key, sval) == 2 &&
            !strcmp(key, "player_name")) {
            snprintf(menu->player_name,
                     sizeof menu->player_name, "%.15s", sval);
            continue;
        }
        if (sscanf(line, "%63s %63s", key, sval) == 2 &&
            !strcmp(key, "net_address")) {
            snprintf(menu->net_address,
                     sizeof menu->net_address, "%s", sval);
            continue;
        }
        if (!strcmp(key, "modem")) {
            int m[5], i;
            static const int ranges[5] = {4, 15, 3, 4, 5};
            if (sscanf(line, "%*s %d %d %d %d %d", &m[0],
                       &m[1], &m[2], &m[3], &m[4]) == 5)
                for (i = 0; i < 5; i++)
                    menu->modem[i] = m[i] < 0 ? 0
                        : m[i] >= ranges[i] ? ranges[i] - 1
                                            : m[i];
            continue;
        }
        if (sscanf(line, "%63s %ld", key, &value) != 2)
            continue;
        if (!strcmp(key, "sound")) menu->options.sound = !!value;
        else if (!strcmp(key, "music"))
            menu->options.music = !!value;
        else if (!strcmp(key, "sound3d"))
            menu->options.sound3d = !!value;
        else if (!strcmp(key, "speech"))
            menu->options.speech = !!value;
        else if (!strcmp(key, "sfx_volume"))
            /* Legacy 0..10 scale (pre-batch-60). */
            menu->options.sfx_volume =
                value < 0 ? 0
                : value > 10 ? 100 : (int)value * 10;
        else if (!strcmp(key, "sfx_volume_pct"))
            menu->options.sfx_volume =
                value < 0 ? 0
                : value > 100 ? 100 : (int)value;
        else if (!strcmp(key, "speaker_type"))
            menu->options.speaker_type =
                value < 1 ? 1 : value > 5 ? 5 : (int)value;
        else if (!strcmp(key, "speaker_geometry"))
            menu->options.speaker_geometry =
                value < 5 ? 5
                : value > 180 ? 180 : (int)value;
        else if (!strcmp(key, "difficulty"))
            menu->options.difficulty = (int)value % 3;
        else if (!strcmp(key, "controller"))
            menu->options.controller = (int)value % 3;
        else if (!strcmp(key, "detail"))
            menu->options.detail = !!value;
        else if (!strcmp(key, "unlocked"))
            menu->unlocked =
                value < 0 ? 0 : value > 9 ? 9 : (int)value;
        else if (!strcmp(key, "total_score"))
            menu->total_score = value;
        else if (!strcmp(key, "net_port"))
            menu->net_port = (int)value;
        else if (!strcmp(key, "video_fog"))
            menu->options.video_fog = !!value;
        else if (!strcmp(key, "video_mip"))
            menu->options.video_mip = !!value;
        else if (!strcmp(key, "video_shadows"))
            menu->options.video_shadows = !!value;
        else if (!strcmp(key, "video_sky"))
            menu->options.video_sky = !!value;
        else if (!strcmp(key, "video_filter")) {
            /* Legacy enum 0 none / 1 bilinear /
             * 2 trilinear (pre-batch-60). */
            menu->options.video_bilinear = value >= 1;
            menu->options.video_trilinear = value >= 2;
        }
        else if (!strcmp(key, "video_lighting"))
            menu->options.video_lighting = !!value;
        else if (!strcmp(key, "video_bilinear"))
            menu->options.video_bilinear = !!value;
        else if (!strcmp(key, "video_trilinear"))
            menu->options.video_trilinear = !!value;
        else if (!strcmp(key, "video_frame_scaling"))
            menu->options.video_frame_scaling = !!value;
        else if (!strcmp(key, "video_lensflare"))
            menu->options.video_lensflare = !!value;
        else if (!strcmp(key, "resolution"))
            menu->options.resolution =
                value < 0 || value >= menu_resolution_count()
                    ? 0 : (int)value;
        else if (!strcmp(key, "fullscreen"))
            menu->options.fullscreen = !!value;
        else if (!strcmp(key, "gamma_r") ||
                 !strcmp(key, "gamma_g") ||
                 !strcmp(key, "gamma_b"))
            /* Legacy -10..10 shown x10 percent. */
            menu->options.gamma_rgb[key[6] == 'r' ? 0
                                    : key[6] == 'g' ? 1 : 2] =
                value < -10 ? -100
                : value > 10 ? 100 : (int)value * 10;
        else if (!strcmp(key, "gamma_r_pct") ||
                 !strcmp(key, "gamma_g_pct") ||
                 !strcmp(key, "gamma_b_pct"))
            menu->options.gamma_rgb[key[6] == 'r' ? 0
                                    : key[6] == 'g' ? 1 : 2] =
                value < -100 ? -100
                : value > 100 ? 100 : (int)value;
        else if (!strcmp(key, "sensitivity"))
            menu->options.sensitivity =
                value < 0 ? 0 : value > 10 ? 10 : (int)value;
        else if (!strcmp(key, "flip_x"))
            menu->options.flip_x = !!value;
        else if (!strcmp(key, "flip_y"))
            menu->options.flip_y = !!value;
        else if (!strcmp(key, "force_strength"))
            menu->options.force_strength =
                value < 0 ? 0 : value > 10 ? 10 : (int)value;
        else if (!strcmp(key, "total_frames"))
            menu->total_frames = value;
        else if (!strcmp(key, "controller2"))
            menu->controller2 = (int)value % 3;
        else if (!strcmp(key, "flip2_x"))
            menu->flip2_x = !!value;
        else if (!strcmp(key, "flip2_y"))
            menu->flip2_y = !!value;
        else if (!strcmp(key, "kb_bindings") ||
                 !strcmp(key, "mouse_bindings") ||
                 !strcmp(key, "joy_bindings") ||
                 !strcmp(key, "kb2_bindings") ||
                 !strcmp(key, "mouse2_bindings") ||
                 !strcmp(key, "joy2_bindings")) {
            int p2 = strstr(key, "2_") != NULL;
            int *bind = key[0] == 'k'
                        ? (p2 ? menu->kb2_bindings
                              : menu->kb_bindings)
                        : key[0] == 'm'
                          ? (p2 ? menu->mouse2_bindings
                                : menu->mouse_bindings)
                          : (p2 ? menu->joy2_bindings
                                : menu->joy_bindings);
            int n = key[0] == 'k' ? MENU_KB_BINDINGS
                                  : MENU_PTR_BINDINGS;
            const char *q = line + strlen(key);
            int i;
            for (i = 0; i < n; i++) {
                char *end;
                long v = strtol(q, &end, 10);
                if (end == q)
                    break;
                bind[i] = (int)v;
                q = end;
            }
        }
        else if (!strcmp(key, "highscore")) {
            char name[16] = "PLAYER";
            long sh, mi, de, ki;
            if (sscanf(line, "%*s %*d %ld %ld %ld %ld %15s",
                       &sh, &mi, &de, &ki, name) == 5)
                menu_highscore_insert_stats(
                    menu, name, value, sh, mi, de, ki);
            else {
                sscanf(line, "%*s %*d %15s", name);
                menu_highscore_insert_stats(
                    menu, name, value, 0, 0, 0, 0);
            }
        }
    }
    fclose(f);
    return 1;
}

void menu_slot_path(const Menu *menu, int slot, char *buf,
                    size_t buf_size)
{
    snprintf(buf, buf_size, "%s/file%d.sav", menu->save_dir,
             slot);
}

void menu_store_path(const Menu *menu, char *buf,
                     size_t buf_size)
{
    snprintf(buf, buf_size, "%s/store.lev", menu->save_dir);
}

int menu_snapshot_write(const char *path,
                        const MenuSnapshot *snap)
{
    FILE *f = fopen(path, "w");
    if (!f)
        return 0;
    fprintf(f, "incoming-cleanroom-snapshot 1\n"
               "level %d\nphase_count %ld\nscore %ld\n"
               "frame %ld\nhero_hp %.3f\n"
               "hero_pos %.3f %.3f %.3f\n",
            snap->level, snap->phase_count, snap->score,
            snap->frame, snap->hero_hp, snap->hero_pos[0],
            snap->hero_pos[1], snap->hero_pos[2]);
    fclose(f);
    return 1;
}

int menu_snapshot_read(const char *path, MenuSnapshot *snap)
{
    char line[256], key[64];
    FILE *f = fopen(path, "r");
    int seen_level = 0;
    if (!f)
        return 0;
    memset(snap, 0, sizeof *snap);
    snap->level = -1;
    while (fgets(line, sizeof line, f)) {
        double a, b, c;
        long v;
        if (sscanf(line, "%63s", key) != 1)
            continue;
        if (!strcmp(key, "level") &&
            sscanf(line, "%*s %ld", &v) == 1) {
            snap->level = (int)v;
            seen_level = 1;
        } else if (!strcmp(key, "phase_count") &&
                   sscanf(line, "%*s %ld", &v) == 1)
            snap->phase_count = v;
        else if (!strcmp(key, "score") &&
                 sscanf(line, "%*s %ld", &v) == 1)
            snap->score = v;
        else if (!strcmp(key, "frame") &&
                 sscanf(line, "%*s %ld", &v) == 1)
            snap->frame = v;
        else if (!strcmp(key, "hero_hp") &&
                 sscanf(line, "%*s %lf", &a) == 1)
            snap->hero_hp = a;
        else if (!strcmp(key, "hero_pos") &&
                 sscanf(line, "%*s %lf %lf %lf", &a, &b, &c) == 3) {
            snap->hero_pos[0] = a;
            snap->hero_pos[1] = b;
            snap->hero_pos[2] = c;
        }
    }
    fclose(f);
    return seen_level;
}

void menu_refresh_slots(Menu *menu)
{
    int i;
    for (i = 0; i < MENU_SAVE_SLOTS; i++) {
        char path[1024];
        MenuSnapshot snap;
        menu->slot_level[i] = -1;
        menu->slot_score[i] = 0;
        if (!menu->save_dir[0])
            continue;
        menu_slot_path(menu, i, path, sizeof path);
        if (menu_snapshot_read(path, &snap)) {
            menu->slot_level[i] = snap.level;
            menu->slot_score[i] = snap.score;
        }
    }
}

/* ---------------- rendering ---------------- */

/* Same font16 sheet geometry as the HUD (batch 10):
 * 15x4 cells of 17x19 px, no lowercase. */
/* Pitch 17x19; row 3 measured from the sheet (batch 12):
 * ! % ( ) - , ; : ' ? _ / in cells 0..11 (no space cell). */
static const char *const font_rows[4] = {
    "0123456789.*-  ",
    "ABCDEFGHIJKLM. ",
    "NOPQRSTUVWXYZ  ",
    "!%()-,;:'?_/   "
};

typedef struct {
    RenderImage *out;
    const RenderImage *font;  /* font16 sheet (fallback) */
    const RenderImage *atlas; /* n_font bank atlas */
    MenuRenderStats *stats;
} MenuDraw;

static void px(MenuDraw *d, int x, int y, int r, int g, int b)
{
    unsigned char *p;
    if (x < 0 || y < 0 || x >= d->out->w || y >= d->out->h)
        return;
    p = d->out->rgb + ((size_t)y * d->out->w + x) * 3;
    p[0] = (unsigned char)r;
    p[1] = (unsigned char)g;
    p[2] = (unsigned char)b;
    if (d->stats)
        d->stats->text_pixels++;
}

static int glyph(const RenderImage *font, char c, int *col,
                 int *row, int *x0, int *x1)
{
    int i, j, lo = 17, hi = -1;
    if (c >= 'a' && c <= 'z')
        c = (char)(c - 'a' + 'A');
    *row = 3;
    *col = 9; /* ? */
    for (i = 0; i < 4; i++)
        for (j = 0; j < 15; j++)
            if (font_rows[i][j] == c && c != ' ') {
                *row = i;
                *col = j;
                i = 4;
                break;
            }
    if (font) {
        int x, y;
        for (y = 0; y < 19; y++)
            for (x = 0; x < 17; x++) {
                int fx = *col * 17 + x, fy = *row * 19 + y;
                const unsigned char *p;
                if (fx >= font->w || fy >= font->h)
                    continue;
                p = font->rgb + ((size_t)fy * font->w + fx) * 3;
                if (p[0] + p[1] + p[2] > 60) {
                    if (x < lo) lo = x;
                    if (x > hi) hi = x;
                }
            }
    }
    if (hi < 0) {
        lo = 0;
        hi = 7;
    }
    *x0 = lo;
    *x1 = hi;
    return hi - lo + 3;
}

static int text_width(const RenderImage *font, const char *s,
                      int n)
{
    int w = 0, i;
    for (i = 0; s[i] && (n < 0 || i < n); i++) {
        int col, row, x0, x1;
        if (s[i] == ' ') {
            w += 8;
            continue;
        }
        w += glyph(font, s[i], &col, &row, &x0, &x1);
    }
    return w;
}

static void draw_text(MenuDraw *d, int x, int y, const char *s,
                      int r, int g, int b)
{
    int i;
    for (i = 0; s[i]; i++) {
        int col, row, x0, x1, adv, gx, gy;
        if (s[i] == ' ') {
            x += 8;
            continue;
        }
        if (s[i] == '@') {   /* briefing line-break marker */
            continue;
        }
        adv = glyph(d->font, s[i], &col, &row, &x0, &x1);
        for (gy = 0; gy < 19; gy++)
            for (gx = x0; gx <= x1; gx++) {
                int fx = col * 17 + gx, fy = row * 19 + gy;
                const unsigned char *p;
                int lum;
                if (!d->font) {
                    px(d, x + gx - x0, y + gy, r, g, b);
                    continue;
                }
                if (fx >= d->font->w || fy >= d->font->h)
                    continue;
                p = d->font->rgb +
                    ((size_t)fy * d->font->w + fx) * 3;
                lum = p[0] + p[1] + p[2];
                if (lum <= 60)
                    continue;
                if (lum > 255)
                    lum = 255;
                px(d, x + gx - x0, y + gy, r * lum / 255,
                   g * lum / 255, b * lum / 255);
            }
        x += adv;
    }
}

static void draw_centred(MenuDraw *d, int y, const char *s,
                         int r, int g, int b)
{
    int w = text_width(d->font, s, -1);
    draw_text(d, (d->out->w - w) / 2, y, s, r, g, b);
}


/* Bank text (batch 61): retail glyph table 0x004ba818
 * over ppm/menu/n_font.ppm; banks 0 / 0x100 dense /
 * 0x200 tiny share UVs, quad sizes 31x24 / 15x12 / 7x6,
 * advance w + 1.  Without the atlas, fall back to the
 * font16 sheet so text still renders. */
static void bank_pixel(void *ctx, int x, int y,
                       int r, int g, int b)
{
    px((MenuDraw *)ctx, x, y, r, g, b);
}

static int bank_text_width(MenuDraw *d, int bank,
                           const char *s)
{
    if (!d->atlas)
        return text_width(d->font, s, -1);
    return render_font_text_width(bank, s, -1);
}

static void draw_text_bank(MenuDraw *d, int bank, int x,
                           int y, const char *s,
                           int r, int g, int b)
{
    if (!d->atlas) {
        draw_text(d, x, y, s, r, g, b);
        return;
    }
    render_font_draw(d->atlas, bank, x, y, s, -1,
                     r, g, b, bank_pixel, d);
}

static void draw_centred_bank(MenuDraw *d, int bank, int y,
                              const char *s,
                              int r, int g, int b)
{
    int w = bank_text_width(d, bank, s);
    draw_text_bank(d, bank, (d->out->w - w) / 2, y, s,
                   r, g, b);
}

/* Font bank for one menu row (batch 59 item flags):
 * dense pages/rows are bank 0x100, the rest bank 0.
 * Modem launch/exit are bank-0, settings dense. */
static int menu_row_bank(const Menu *menu, int row)
{
    switch (menu->screen) {
    case MENU_SCREEN_VIDEO:
    case MENU_SCREEN_AUDIO:
    case MENU_SCREEN_HIGHSCORE:
    case MENU_SCREEN_KEYBOARD:
    case MENU_SCREEN_MOUSE:
    case MENU_SCREEN_JOYSTICK:
    case MENU_SCREEN_PHASE:
    case MENU_SCREEN_LOAD:
    case MENU_SCREEN_SAVE:
    case MENU_SCREEN_SCOREBOARD:
        return 0x100;
    case MENU_SCREEN_MODEM:
        return (row == 0 || row >= 6) ? 0 : 0x100;
    default:
        return 0;
    }
}

static void draw_wrapped(MenuDraw *d, int x, int y, int max_w,
                         const char *s, int r, int g, int b)
{
    /* Briefing body: dense bank lines (batch 59 items
     * y=-100/-85/-70, step 15).  Word wrap at max_w
     * pixels; '\n' breaks, '@' breaks
     * (briefing header marker). */
    char line[256];
    int linelen = 0;
    /* Per-line fade (retail 0x00463df0 constants
     * 240/467): full grey above y=240, fading to 0 at
     * y=467; exact curve inference. */
#define WRAP_FADE(yy) ((yy) <= 240 ? 255 : \
    ((yy) >= 467 ? 0 : 255 * (467 - (yy)) / 227))
    const char *p = s;
    /* Retail rect (batch 65, caller 0x00464954): x=0,
     * width 640, lines centred in the rect. */
#define WRAP_X ((x) + ((max_w) - \
    bank_text_width(d, 0x100, line)) / 2)
    line[0] = '\0';
    while (*p) {
        char word[64];
        int wl = 0;
        while (*p == ' ' || *p == '\t' || *p == '\r')
            p++;
        if (*p == '\n' || *p == '@') {
            draw_text_bank(d, 0x100, WRAP_X, y, line, r * WRAP_FADE(y) / 255, g * WRAP_FADE(y) / 255, b * WRAP_FADE(y) / 255);
            y += 15;
            linelen = 0;
            line[0] = '\0';
            p++;
            if (y > 482)
                return;
            continue;
        }
        if (!*p)
            break;
        while (*p && *p != ' ' && *p != '\n' && *p != '\r' &&
               *p != '@' &&
               wl < 63)
            word[wl++] = *p++;
        word[wl] = '\0';
        if (linelen > 0 &&
            bank_text_width(d, 0x100, line) +
                bank_text_width(d, 0x100, word) + 8 > max_w) {
            draw_text_bank(d, 0x100, WRAP_X, y, line, r * WRAP_FADE(y) / 255, g * WRAP_FADE(y) / 255, b * WRAP_FADE(y) / 255);
            y += 15;
            linelen = 0;
            line[0] = '\0';
            if (y > 482)
                return;
        }
        if (linelen > 0)
            strcat(line, " ");
        strcat(line, word);
        linelen = (int)strlen(line);
    }
    if (linelen > 0)
        draw_text_bank(d, 0x100, WRAP_X, y, line, r * WRAP_FADE(y) / 255, g * WRAP_FADE(y) / 255, b * WRAP_FADE(y) / 255);
}

static const char *screen_title(const Menu *menu)
{
    switch (menu->screen) {
    case MENU_SCREEN_MAIN: return menu_text(menu, MENU_TXT_MAIN);
    case MENU_SCREEN_MODE:
    case MENU_SCREEN_PHASE:
        return menu_text(menu, MENU_TXT_SCENARIO);
    case MENU_SCREEN_OPTIONS:
        return menu_text(menu, MENU_TXT_OPTIONS);
    case MENU_SCREEN_AUDIO:
        return menu_text(menu, MENU_TXT_AUDIO);
    case MENU_SCREEN_DIFFICULTY:
        return menu_text(menu, MENU_TXT_DIFFICULTY);
    case MENU_SCREEN_RESET_CONFIRM:
        return menu_text(menu, MENU_TXT_RESET);
    case MENU_SCREEN_CONTROLS:
        return menu_text(menu, MENU_TXT_CONTROLS);
    case MENU_SCREEN_LOAD: return menu_text(menu, MENU_TXT_LOAD);
    case MENU_SCREEN_SAVE: return menu_text(menu, MENU_TXT_SAVE);
    case MENU_SCREEN_BRIEFING:
        return menu_text(menu, MENU_TXT_BRIEFING);
    case MENU_SCREEN_PAUSE:
        return menu_text(menu, MENU_TXT_MAIN);
    case MENU_SCREEN_CONFIRM_EXIT:
        return menu_text(menu, MENU_TXT_EXIT_Q);
    case MENU_SCREEN_DEBRIEF:
        return menu_text(menu, MENU_TXT_DEBRIEFING);
    case MENU_SCREEN_NET:
        return menu_text(menu, MENU_TXT_TEAMPLAY);
    case MENU_SCREEN_MODEM:
        return menu_text(menu, 83); /* modem number */
    case MENU_SCREEN_KEYBOARD:
        return menu_text(menu, MENU_TXT_KEYBOARD);
    case MENU_SCREEN_MOUSE:
        return menu_text(menu, MENU_TXT_MOUSE);
    case MENU_SCREEN_JOYSTICK:
        return menu_text(menu, MENU_TXT_JOYSTICK);
    case MENU_SCREEN_CONTROLLER:
        return menu_text(menu, MENU_TXT_CONTROLLER);
    case MENU_SCREEN_VIDEO:
        return menu_text(menu, MENU_TXT_VIDEO);
    case MENU_SCREEN_SCOREBOARD:
        return menu_text(menu, MENU_TXT_SCORE);
    case MENU_SCREEN_HIGHSCORE:
        return menu_text(menu, MENU_TXT_ENTER_NAME);
    case MENU_SCREEN_INTRO:
        return menu_text(menu, MENU_TXT_PRESENTS);
    case MENU_SCREEN_SYSTEM:
        return menu_text(menu, MENU_TXT_CPU_TYPE);
    case MENU_SCREEN_CREATE:
        return menu_text(menu, MENU_TXT_BODYCOUNT +
                               menu->create_type);
    }
    return "";
}

/* Row geometry (batch 59 per-page mapping; retail
 * text-item structs in .data, stride 0x28, centre-origin
 * y, screen y = y + 240, flags bank 0 = 28px font,
 * 0x100 = 15px dense, 0x200 = 7px):
 *  main 0x4c2c78 / mode 0x4c2d30 / pause 0x4c6c00:
 *    bank-0 rows y=-44.5 step 35 (screen 196)
 *  confirm-exit 0x4c68b0: y=-9.5 step 35 (231;
 *    retail order cancel/confirm, ours yes/no)
 *  controls hub 0x4c67d0: items y=-114.5..25.5 step 35;
 *    our 4 rows start at the Controller item (161)
 *  controller 0x4c6db0: configure y=-62 step 35 (178)
 *  video 0x4c6560: dense y=-52 step 15 (188), retail
 *    exit 383; our resolution/fullscreen deviation
 *    rows take 383/398, Exit 413
 *  options 0x4c6040: bank-0 y=-62 step 35 (178)
 *  audio 0x4c6200: dense y=-7 step 15 (233); speech
 *    deviation row 323, Exit 338
 *  difficulty 0x4c6500: bank-0 value y=8 (248),
 *    exit y=43 (283)
 *  reset confirm 0x4c6158: title y=-27 (213), yes
 *    y=8 (248), no y=43 (283)
 *  modem 0x4c2b18: launch y=-62 bank-0 (178), dense
 *    settings y=-7..53 step 15 (233..293), exit y=113
 *    bank-0 (353) -- non-uniform, see menu_row_y
 *  net host/join 0x4c2240: y=-27/8/43 step 35; our
 *    6-row page starts 178 (inference)
 *  highscore 0x4c7da0: dense y=-42 step 15 (198),
 *    exit y=148 (388)
 *  generated rows (batch 62, row functions read):
 *    keyboard 0x004685f0 y=79 step 15 (319/15, border
 *    40,319..600,469), mouse 0x00466b10 y=132 step 16
 *    (372/16), joystick 0x00467750 y=134 step 16
 *    (374/16), phase 0x004549c0 y=50 step 16 (290/16,
 *    border 200,290..440,414), scoreboard 0x00469a40
 *    rows y=80-7*occupied step 15 (320-7n/15) with
 *    human/alien x=+-180 headers 75 above, shots/
 *    deaths columns x=-80/150, missiles/kills x=35/265.
 *    Rebind exit item y=8 (248).
 *  load/save slots (batch 63, page idx19 0x0046af00,
 *    items 0x4c7da0 ptr list 0x4c7f58): 10 dense rows
 *    y=-42 step 15 (198/15), exit id2 y=148 (388).
 *  create (batch 63, 0x00455930 items 0x4c3358): phase
 *    y=-224 (16), time id97 y=-171 (69), player craft
 *    dense x=-156 y=-105 (135), type y=198 (438);
 *    start/exit dense left items x=-300 y=52/67
 *    (292/307, batch 64; ours centred).
 *  mouse flip (batch 63): retail flip x/y are sequential
 *    capture steps 6/7 on page idx38, shown on the
 *    static label/value items y=-62/-27 (178/213), not
 *    generated rows; our list rows take those positions,
 *    exit 248.
 * Title item y=-27 (screen 213) on row pages;
 * briefing 0x4c6b00 / debrief 0x4c6930 titles y=-226
 * (screen 14). */
static void row_geometry(const Menu *menu, int *y, int *h)
{
    switch (menu->screen) {
    case MENU_SCREEN_MAIN:
    case MENU_SCREEN_PAUSE:
        *y = 196; *h = 35;
        break;
    case MENU_SCREEN_MODE:
        /* Retail 6 rows 196 step 35; our 3 deviation
         * rows after Exit need step 28 to stay on
         * screen (196 + 8*28 + 24 = 444). */
        *y = 196; *h = 28;
        break;
    case MENU_SCREEN_CONFIRM_EXIT:
        *y = 231; *h = 35;
        break;
    case MENU_SCREEN_CONTROLS:
        *y = 161; *h = 35;
        break;
    case MENU_SCREEN_CONTROLLER:
    case MENU_SCREEN_NET:
        *y = 178; *h = 35;
        break;
    case MENU_SCREEN_VIDEO:
        *y = 188; *h = 15;
        break;
    case MENU_SCREEN_OPTIONS:
        *y = 178; *h = 35;
        break;
    case MENU_SCREEN_AUDIO:
        *y = 233; *h = 15;
        break;
    case MENU_SCREEN_DIFFICULTY:
    case MENU_SCREEN_RESET_CONFIRM:
        *y = 248; *h = 35;
        break;
    case MENU_SCREEN_HIGHSCORE:
        *y = 198; *h = 15;
        break;
    case MENU_SCREEN_MODEM:
        *y = 178; *h = 15;
        break;
    case MENU_SCREEN_KEYBOARD:
        *y = 319; *h = 15;
        break;
    case MENU_SCREEN_MOUSE:
        *y = 372; *h = 16;
        break;
    case MENU_SCREEN_JOYSTICK:
        *y = 374; *h = 16;
        break;
    case MENU_SCREEN_PHASE:
        *y = 290; *h = 16;
        break;
    case MENU_SCREEN_SCOREBOARD:
        *y = 320 - 7 * menu->n_high_scores; *h = 15;
        break;
    case MENU_SCREEN_LOAD:
    case MENU_SCREEN_SAVE:
        *y = 198; *h = 15;
        break;
    default:
        *y = 248; *h = 35;
        break;
    }
}

/* Screen y of one row; modem rows are non-uniform in
 * retail (launch/exit bank-0, settings dense). */
static int menu_row_y(const Menu *menu, int row)
{
    int y, h;
    if (menu->screen == MENU_SCREEN_MODEM) {
        if (row == 0)
            return 178;
        if (row >= 6)
            return 353;
        return 233 + (row - 1) * 15;
    }
    /* Rebind exit item at y=8 (screen 248), above the
     * generated binding rows (batch 62). */
    if ((menu->screen == MENU_SCREEN_KEYBOARD &&
         row == MENU_KB_BINDINGS) ||
        (menu->screen == MENU_SCREEN_MOUSE &&
         row == MENU_PTR_BINDINGS + 2) ||
        (menu->screen == MENU_SCREEN_JOYSTICK &&
         row == MENU_PTR_BINDINGS))
        return 248;
    if (menu->screen == MENU_SCREEN_MOUSE &&
        row >= MENU_PTR_BINDINGS)
        return 178 + (row - MENU_PTR_BINDINGS) * 35;
    if ((menu->screen == MENU_SCREEN_LOAD ||
         menu->screen == MENU_SCREEN_SAVE) &&
        row >= MENU_SAVE_SLOTS)
        return 388;
    if (menu->screen == MENU_SCREEN_CREATE) {
        static const int create_y[6] =
            { 438, 69, 135, 16, 292, 307 };
        if (row >= 0 && row < 6)
            return create_y[row];
    }
    row_geometry(menu, &y, &h);
    return y + row * h;
}

/* Create-page preview craft update (retail 0x00453610,
 * batch 33): per player slot, a changed craft selection
 * destroys the preview body (0x00453480) and recreates it
 * from the 0x004c116c table entry; preview angles start at
 * the authored base (x 0.2618 for aircraft, 0 for tanks)
 * and accumulate the authored rate (y +0.04/frame for all
 * 20 craft).  Slot 1 mirrors slot 0's y angle (negated)
 * when both show the same craft.  Numpad offset nudges
 * (DIK 0x47-0x50) and preview body spawn/draw unmodelled. */
static void menu_preview_update(Menu *menu)
{
    static const double base_x[20] = {
        0.2618, 0.2618, 0.2618, 0.2618, 0.2618, 0.2618,
        0.2618, 0.2618, 0.2618, 0.2618, 0, 0, 0.2618,
        0.2618, 0.2618, 0.2618, 0.2618, 0.2618, 0.2618,
        0.2618
    };
    int slot;
    if (menu->screen != MENU_SCREEN_CREATE) {
        menu->preview_craft[0] = menu->preview_craft[1] = -1;
        return;
    }
    for (slot = 0; slot < 2; slot++) {
        int want = slot == 0 ? menu->create_craft
                             : menu->preview_craft[1] >= 0
                                   ? menu->preview_craft[1]
                                   : menu->create_craft;
        if (menu->preview_craft[slot] != want) {
            menu->preview_craft[slot] = want;
            menu->preview_angle[slot][0] = base_x[want];
            menu->preview_angle[slot][1] = 0;
            menu->preview_angle[slot][2] = 0;
            menu->preview_recreates++;
        }
        if (slot == 1 &&
            menu->preview_craft[1] == menu->preview_craft[0]) {
            menu->preview_angle[1][0] =
                menu->preview_angle[0][0];
            menu->preview_angle[1][1] =
                -menu->preview_angle[0][1];
            menu->preview_angle[1][2] =
                menu->preview_angle[0][2];
        } else {
            menu->preview_angle[slot][1] += 0.04;
        }
    }
}

int menu_render(Menu *menu, const LevelList *levels,
                const RenderImage *backdrop,
                RenderImage *out, MenuRenderStats *stats)
{
    MenuDraw d;
    RenderImage font_img, logo_img, atlas_img;
    char path[1024];
    int x, y, rows, i;
    memset(&font_img, 0, sizeof font_img);
    memset(&logo_img, 0, sizeof logo_img);
    memset(&atlas_img, 0, sizeof atlas_img);
    if (stats)
        memset(stats, 0, sizeof *stats);
    menu->session_frames++;
    menu->total_frames++;
    menu_preview_update(menu);
    d.out = out;
    d.stats = stats;

    /* Background: backdrop scene (setup attract scene in
     * the app) darkened, else black with the retail
     * menu/loading.ppm logo. */
    for (y = 0; y < out->h; y++)
        for (x = 0; x < out->w; x++) {
            unsigned char *p =
                out->rgb + ((size_t)y * out->w + x) * 3;
            if (backdrop && backdrop->rgb) {
                int bx = x * backdrop->w / out->w;
                int by = y * backdrop->h / out->h;
                const unsigned char *s =
                    backdrop->rgb +
                    ((size_t)by * backdrop->w + bx) * 3;
                p[0] = (unsigned char)(s[0] * 2 / 5);
                p[1] = (unsigned char)(s[1] * 2 / 5);
                p[2] = (unsigned char)(s[2] * 2 / 5);
            } else {
                p[0] = p[1] = 0;
                p[2] = 24;
            }
            if (stats)
                stats->background_pixels++;
        }
    if (!backdrop) {
        snprintf(path, sizeof path, "%s/ppm/menu/loading.ppm",
                 menu->app_root);
        if (render_ppm_load(path, &logo_img)) {
            int lx = (out->w - logo_img.w) / 2;
            for (y = 0; y < logo_img.h && y < 114; y++)
                for (x = 0; x < logo_img.w; x++) {
                    const unsigned char *s =
                        logo_img.rgb +
                        ((size_t)y * logo_img.w + x) * 3;
                    if (s[0] + s[1] + s[2] > 30)
                        px(&d, lx + x, 8 + y, s[0], s[1], s[2]);
                }
            render_image_free(&logo_img);
        }
    }

    snprintf(path, sizeof path, "%s/ppm/menu/font16.ppm",
             menu->app_root);
    d.font = render_ppm_load(path, &font_img) ? &font_img : NULL;
    /* Bank atlas (batch 61): retail "newfont" page is
     * ppm/menu/n_font.ppm. */
    snprintf(path, sizeof path, "%s/ppm/menu/n_font.ppm",
             menu->app_root);
    d.atlas = render_ppm_load(path, &atlas_img)
                  ? &atlas_img : NULL;

    /* Title item centre-origin y=-27 (screen 213) on
     * row pages; briefing/debrief titles y=-226
     * (screen 14, items 0x4c6b00/0x4c6930, batch 59);
     * intro/system/highscore title inference. */
    if (menu->screen == MENU_SCREEN_BRIEFING ||
        menu->screen == MENU_SCREEN_DEBRIEF)
        draw_centred_bank(&d, 0, 14, screen_title(menu),
                          64, 255, 0);
    else if (menu->screen == MENU_SCREEN_INTRO)
        ; /* retail intro has no text items (batch 59);
           * the logo path is the title (batch 68) */
    else if (menu->screen == MENU_SCREEN_SYSTEM ||
             menu->screen == MENU_SCREEN_HIGHSCORE)
        draw_centred_bank(&d, 0, backdrop ? 40 : 120,
                          screen_title(menu), 64, 255, 0);
    else if (menu->screen == MENU_SCREEN_OPTIONS ||
             menu->screen == MENU_SCREEN_AUDIO ||
             menu->screen == MENU_SCREEN_VIDEO ||
             menu->screen == MENU_SCREEN_DIFFICULTY)
        /* Batch 60: these retail pages draw only their
         * text items, no title item. */
        ;
    else {
        /* Title item y=-27 (213) sampled batch 58 sits
         * one bank-0 row step above rows starting at
         * 248; pages whose rows start higher (main/mode
         * 196) would overlap, so place the title one
         * step above the first row (inference). */
        int ty, th;
        row_geometry(menu, &ty, &th);
        draw_centred_bank(&d, 0, ty - 35, screen_title(menu),
                          64, 255, 0);
    }

    if (menu->screen == MENU_SCREEN_BRIEFING) {
        /* Briefing items 0x4c6b00 (batch 59): MISSION
         * dense y=-80 (160), dynamic bank-0 y=-56 (184),
         * dense lines y=-100/-85/-70 (140/155/170).
         * Brief title at the bank-0 item; body wrap
         * below it is inference. */
        if (menu->brief_title)
            draw_centred_bank(&d, 0, 184, menu->brief_title,
                              255, 255, 0);
        if (menu->brief_body)
            /* Retail body rect x=0 width 640 centred
             * (batch 65); y scrolls 480 -> 240 at
             * 0.5/frame then resets (batch 67). */
            draw_wrapped(&d, 0, (int)menu->brief_scroll_y,
                         out->w,
                         menu->brief_body, 200, 255, 200);
    } else if (menu->screen == MENU_SCREEN_INTRO) {
        /* Intro/attract page idx13 (0x00469220, states
         * 0-5 + camera-path advance 0x00468c70): backdrop
         * scene runs behind; we overlay presents/credits
         * role strings (29-34, 197-199).  Sequence/layout
         * inference. */
        static const int credits[] = {
            29, 30, 33, 34, 31, 32, 197, 198, 199
        };
        int ci;
        menu->intro_frame++;
        /* Animated text ease (0x0044df50): title block
         * eases up to its rest position. */
        menu->intro_ease_y = menu_text_ease(
            menu->intro_ease_y, 0.0, 0);
        draw_centred(&d, 150 + (int)menu->intro_ease_y,
                     "RAGE SOFTWARE", 255, 255, 0);
        draw_centred(&d, 178 + (int)menu->intro_ease_y,
                     menu_text(menu, MENU_TXT_PRESENTS),
                     200, 255, 200);
        /* Batch 69: the 3D RAGE logo (rage0..3 models)
         * is placed camera-relative in the backdrop
         * scene by main_sdl, following the waypoint
         * path stepped in menu_frame_step. */
        for (ci = 0; ci < 9; ci++)
            draw_centred(&d,
                         238 + ci * 19 +
                             (int)menu->intro_ease_y,
                         menu_text(menu, credits[ci]),
                         160, 220, 160);
    } else if (menu->screen == MENU_SCREEN_SYSTEM) {
        /* System-info page idx36 (0x004614a0): retail
         * shows CPU/MHz/video memory/caches/time from the
         * CPU-id cluster; we have no such probe, so values
         * are the live display/config state or "-"
         * (inference). */
        char buf[160];
        int w, h, ly = 150; /* item 0x4c64d0: dense
                             * left x=-280 (40), y=-90
                             * (150); step inference */
        menu_resolution(menu->options.resolution, &w, &h);
        snprintf(buf, sizeof buf, "%s -",
                 menu_text(menu, MENU_TXT_CPU_TYPE));
        draw_text_bank(&d, 0x100, 40, ly, buf,
                           200, 255, 200); ly += 15;
        snprintf(buf, sizeof buf, "%s -",
                 menu_text(menu, MENU_TXT_CPU_SPEED));
        draw_text_bank(&d, 0x100, 40, ly, buf,
                           200, 255, 200); ly += 15;
        snprintf(buf, sizeof buf, "%s -",
                 menu_text(menu, 187));
        draw_text_bank(&d, 0x100, 40, ly, buf,
                           200, 255, 200); ly += 15;
        snprintf(buf, sizeof buf, "%s -",
                 menu_text(menu, MENU_TXT_MEMORY));
        draw_text_bank(&d, 0x100, 40, ly, buf,
                           200, 255, 200); ly += 15;
        (void)w; (void)h;
        snprintf(buf, sizeof buf, "%s %ld:%02ld:%02ld",
                 menu_text(menu, 195),
                 menu->total_frames / 108000,
                 menu->total_frames / 1800 % 60,
                 menu->total_frames / 30 % 60);
        draw_text_bank(&d, 0x100, 40, ly, buf,
                           200, 255, 200); ly += 15;
        snprintf(buf, sizeof buf, "%s %ld:%02ld:%02ld",
                 menu_text(menu, 196),
                 menu->session_frames / 108000,
                 menu->session_frames / 1800 % 60,
                 menu->session_frames / 30 % 60);
        draw_text_bank(&d, 0x100, 40, ly, buf,
                       200, 255, 200);
    } else if (menu->screen == MENU_SCREEN_HIGHSCORE) {
        char buf[160];
        snprintf(buf, sizeof buf, "%s %ld",
                 menu_text(menu, MENU_TXT_SCORE),
                 menu->pending_highscore);
        draw_centred_bank(&d, 0x100, 161, buf, 255, 255, 0); /* dynamic
                             * title y=-79 (161) */
    } else if (menu->screen == MENU_SCREEN_PHASE) {
        /* Phase-select page 0x004549c0: 8 high-score
         * rows for the selected phase/mode at centre-
         * origin y=50 stepping -16 (screen y 290..178
         * in retail coords; ours top-down list under
         * the title, layout inference), rank/score/name
         * columns, plus the mode label.  Retail tables
         * are per phase/mode; ours is the single table
         * (named deviation, batch 12). */
        char buf[160];
        int hi;
        snprintf(buf, sizeof buf, "%s %s",
                 menu_text(menu, MENU_TXT_PHASE),
                 menu_scenario_name(menu,
                                    menu->selection <
                                    scenario_count(menu->mode)
                                        ? menu->selection : 0));
        draw_centred(&d, backdrop ? 68 : 144, buf,
                     255, 255, 0);
        for (hi = 0; hi < menu->n_high_scores && hi < 8;
             hi++) {
            snprintf(buf, sizeof buf, "%d %ld %s", hi + 1,
                     menu->high_scores[hi].score,
                     menu->high_scores[hi].name);
            draw_text_bank(&d, 0x100, out->w - 210,
                           (backdrop ? 92 : 168) + hi * 15,
                           buf, 160, 220, 160);
        }
        if (menu->fps_on) {
            snprintf(buf, sizeof buf,
                     "FPS %.2f WORST %.2f BEST %.2f",
                     menu->fps_current,
                     menu->fps_worst > 1e8 ? 0.0
                                           : menu->fps_worst,
                     menu->fps_best);
            draw_text_bank(&d, 0x200, 8, 8, buf,
                           255, 255, 255);
        }
    } else if (menu->screen == MENU_SCREEN_DEBRIEF) {
        char buf[160];
        /* Debrief items 0x4c6930 (batch 59): title
         * y=-226 (14, above), six dense left lines
         * x=-288 (32), y=-176..-96 step 16 (64..144).
         * Our three stats take the first three lines;
         * retail line contents are the six debrief
         * counters (ids 22/25/26/28 cluster). */
        draw_text_bank(&d, 0x100, 32, 64,
                  menu_text(menu, menu->last_won
                                  ? MENU_TXT_VICTORY
                                  : MENU_TXT_DEFEAT),
                  menu->last_won ? 64 : 255,
                  menu->last_won ? 255 : 64, 0);
        snprintf(buf, sizeof buf, "%s %ld",
                 menu_text(menu, MENU_TXT_SCENARIO_SCORE),
                 menu->last_score);
        draw_text_bank(&d, 0x100, 32, 80, buf,
                       255, 255, 0);
        snprintf(buf, sizeof buf, "%s %ld",
                 menu_text(menu, MENU_TXT_TOTAL_SCORE),
                 menu->total_score);
        draw_text_bank(&d, 0x100, 32, 96, buf,
                       255, 255, 0);
    } else if (menu->screen == MENU_SCREEN_SCOREBOARD) {
        /* Stat columns (batch 63, retail 0x00469a40):
         * headers 75/60/30/15 above the first row,
         * shots/missiles/deaths/kills at centre-origin
         * x=-80/35/150/265 (screen 240/355/470/585),
         * human/alien headers x=+-180 (140/500).
         * Header ids: shots 136, missiles 137, kills
         * 138, deaths 139, human 224, alien 225. */
        static const int col_x[4] = { 240, 355, 470, 585 };
        static const int col_id[4] = { 136, 137, 139, 138 };
        static const int col_dy[4] = { -60, -30, -15, -30 };
        int top = menu_row_y(menu, 0);
        int c, hi;
        draw_text_bank(&d, 0x100, 140, top - 75,
                       menu_text(menu, 224), 255, 255, 0);
        draw_text_bank(&d, 0x100, 500, top - 75,
                       menu_text(menu, 225), 255, 255, 0);
        for (c = 0; c < 4; c++) {
            const char *hdr = menu_text(menu, col_id[c]);
            /* Kills header item is right-aligned at
             * x=305 (flags 0x101). */
            int hx = c == 3
                ? 625 - bank_text_width(&d, 0x100, hdr)
                : col_x[c];
            draw_text_bank(&d, 0x100, hx, top + col_dy[c],
                           hdr, 160, 220, 160);
        }
        for (hi = 0; hi < menu->n_high_scores; hi++) {
            long vals[4];
            char buf[32];
            int yy = menu_row_y(menu, hi);
            vals[0] = menu->high_scores[hi].shots;
            vals[1] = menu->high_scores[hi].missiles;
            vals[2] = menu->high_scores[hi].deaths;
            vals[3] = menu->high_scores[hi].kills;
            /* Rank x=-294, name x=-276 left-aligned
             * (retail items 0x4c7b60/0x4c7b88); score at
             * the human column (inference). */
            snprintf(buf, sizeof buf, "%d", hi + 1);
            draw_text_bank(&d, 0x100, 26, yy, buf,
                           255, 255, 0);
            draw_text_bank(&d, 0x100, 44, yy,
                           menu->high_scores[hi].name,
                           200, 255, 200);
            snprintf(buf, sizeof buf, "%ld",
                     menu->high_scores[hi].score);
            draw_text_bank(&d, 0x100, 140, yy, buf,
                           255, 255, 0);
            for (c = 0; c < 4; c++) {
                snprintf(buf, sizeof buf, "%ld", vals[c]);
                draw_text_bank(&d, 0x100, col_x[c], yy,
                               buf, 200, 255, 200);
            }
        }
    }

    rows = menu_row_count(menu, levels);
    {
        int row_y, row_h;
        row_geometry(menu, &row_y, &row_h);
        if (menu->screen == MENU_SCREEN_BRIEFING ||
            menu->screen == MENU_SCREEN_DEBRIEF ||
            menu->screen == MENU_SCREEN_INTRO ||
            menu->screen == MENU_SCREEN_SYSTEM)
            row_y = out->h - 70;
        for (i = 0; i < rows; i++) {
            char label[160];
            int yy = (menu->screen == MENU_SCREEN_BRIEFING ||
                      menu->screen == MENU_SCREEN_DEBRIEF ||
                      menu->screen == MENU_SCREEN_INTRO ||
                      menu->screen == MENU_SCREEN_SYSTEM)
                         ? row_y + i * row_h
                         : menu_row_y(menu, i);
            menu_row_label(menu, levels, i, label,
                           sizeof label);
            {
                int bank = menu_row_bank(menu, i);
            if (i == menu->selection) {
                /* Selection box from the central text-item
                 * layout (0x0044d6a0 bounds arm). */
                MenuTextItem item;
                int lx, ly, lw, lh, j;
                memset(&item, 0, sizeof item);
                item.x = out->w / 2 - 320;
                item.y = yy - 240;
                item.align = 0;
                item.flags = bank;
                menu_text_item_layout(
                    &item, bank_text_width(&d, bank, label),
                    &lx, &ly, &lw, &lh);
                /* Bordered rectangle 0x00453da0: 8 quads,
                 * 8 px border (cells 0..7); drawn as
                 * outlines, glyph texture unmodelled. */
                {
                    MenuQuad quads[8];
                    int qi, qx, qy;
                    menu_border_quads(lx - 6, ly + 5,
                                      lx + lw + 6,
                                      ly + lh - 2, quads);
                    for (qi = 0; qi < 8; qi++)
                        for (qy = 0; qy < (int)quads[qi].h;
                             qy++)
                            for (qx = 0;
                                 qx < (int)quads[qi].w;
                                 qx++)
                                if (qx == 0 || qy == 0 ||
                                    qx == (int)quads[qi].w - 1 ||
                                    qy == (int)quads[qi].h - 1)
                                    px(&d,
                                       (int)quads[qi].x + qx,
                                       (int)quads[qi].y + qy,
                                       0, 120, 0);
                }
                (void)j;
                draw_centred_bank(&d, bank, yy, label,
                                  255, 255, 0);
            } else {
                draw_centred_bank(&d, bank, yy, label,
                                  0, 220, 0);
            }
            }
            if (stats)
                stats->rows_drawn++;
        }
    }
    /* Gated debug print lines (0x0044d460): 18 px step
     * from the top-left, white on the backdrop. */
    if (menu->debug_print)
        for (i = 0; i < menu->n_debug_lines; i++)
            draw_text_bank(&d, 0x100, 8, 8 + i * 18,
                           menu->debug_lines[i],
                           255, 255, 255);
    /* Mouse cursor quad (0x0046de70): 128x59 half-extents
     * around the pointer, grey 192; the retail quad is
     * textured (UV arm), ours is an outline (inference). */
    if (menu->cursor_x >= 0) {
        double quad[4];
        int j;
        menu_cursor_quad(menu, 192.0, 430.0, 6.0, quad);
        for (j = (int)quad[0]; j <= (int)quad[2]; j++) {
            px(&d, j, (int)quad[1], 192, 192, 192);
            px(&d, j, (int)quad[3], 192, 192, 192);
        }
        for (j = (int)quad[1]; j <= (int)quad[3]; j++) {
            px(&d, (int)quad[0], j, 192, 192, 192);
            px(&d, (int)quad[2], j, 192, 192, 192);
        }
    }
    /* Transition fade overlay (0x0046d940): darken the
     * finished frame by the triangular alpha, then step. */
    if (menu->transition_active) {
        int alpha = menu_transition_alpha(menu);
        if (alpha > 0)
            for (y = 0; y < out->h; y++)
                for (x = 0; x < out->w; x++) {
                    unsigned char *p = out->rgb +
                        ((size_t)y * out->w + x) * 3;
                    p[0] = (unsigned char)(p[0] *
                                           (255 - alpha) / 255);
                    p[1] = (unsigned char)(p[1] *
                                           (255 - alpha) / 255);
                    p[2] = (unsigned char)(p[2] *
                                           (255 - alpha) / 255);
                }
        menu_transition_step(menu);
    }
    if (d.font)
        render_image_free(&font_img);
    if (d.atlas)
        render_image_free(&atlas_img);
    return 1;
}


/* ---------------- batch 15 text/score machinery -------- */

int menu_fade_byte(int cur, int target, int step)
{
    if (step < 0)
        step = -step;
    if (cur < target) {
        cur += step;
        if (cur > target)
            cur = target;
    } else if (cur > target) {
        cur -= step;
        if (cur < target)
            cur = target;
    }
    if (cur < 0) cur = 0;
    if (cur > 255) cur = 255;
    return cur;
}

void menu_text_items_fade(MenuTextItem *items, int n, int step)
{
    int i, c;
    if (!items)
        return;
    for (i = 0; i < n; i++)
        for (c = 0; c < 4; c++)
            items[i].cur[c] = (unsigned char)menu_fade_byte(
                items[i].cur[c], items[i].target[c], step);
}

/* Word-wrap measure (retail 0x00465890): consume chars
 * while they fit max_width; remember the last break
 * opportunity (space/comma/@/tab) and break there when
 * the next word would overflow.  A single word longer
 * than max_width is hard-broken.  Returns chars consumed
 * (excluding the break char itself when breaking at one);
 * *width_out gets the line's pixel width. */
int menu_wrap_measure(const char *s, int max_width,
                      MenuGlyphWidthFn width, void *ctx,
                      int *width_out)
{
    int i = 0, w = 0, last_break = -1, last_break_w = 0;
    if (!s || !s[0] || max_width <= 0) {
        if (width_out) *width_out = 0;
        return 0;
    }
    while (s[i] && s[i] != '\n') {
        int cw = width ? width(ctx, s[i]) : 8;
        if (s[i] == ' ' || s[i] == ',' || s[i] == '@' ||
            s[i] == '\t') {
            if (w + cw > max_width && last_break > 0)
                break;
            last_break = i;
            last_break_w = w;
        }
        if (w + cw > max_width) {
            if (last_break > 0) {
                if (width_out) *width_out = last_break_w;
                return last_break;
            }
            if (i == 0) {          /* one glyph too wide */
                if (width_out) *width_out = cw;
                return 1;
            }
            break;                 /* hard break mid-word */
        }
        w += cw;
        i++;
    }
    if (width_out) *width_out = w;
    return i;
}

void menu_text_edit_init(MenuTextEdit *edit,
                         const char *initial, int maxlen,
                         int mode)
{
    memset(edit, 0, sizeof *edit);
    if (maxlen < 1) maxlen = 1;
    if (maxlen > 63) maxlen = 63;
    edit->maxlen = maxlen;
    edit->mode = mode;
    if (initial) {
        snprintf(edit->buf, sizeof edit->buf, "%s", initial);
        edit->buf[maxlen] = '\0';
    }
    edit->cursor = (int)strlen(edit->buf);
}

static int edit_char_ok(int mode, int key)
{
    if (key < 32 || key > 126)
        return 0;
    switch (mode) {
    case 0: return isalpha(key) != 0;
    case 1: return isdigit(key) != 0;
    case 3: case 5:
        return isalnum(key) || key == ' ';
    default: return 1;             /* printable */
    }
}

int menu_text_edit_key(MenuTextEdit *edit, int key)
{
    int len = (int)strlen(edit->buf);
    switch (key) {
    case MENU_EDIT_BACKSPACE:
        if (edit->cursor <= 0) return 0;
        memmove(edit->buf + edit->cursor - 1,
                edit->buf + edit->cursor,
                (size_t)(len - edit->cursor + 1));
        edit->cursor--;
        return 1;
    case MENU_EDIT_DELETE:
        if (edit->cursor >= len) return 0;
        memmove(edit->buf + edit->cursor,
                edit->buf + edit->cursor + 1,
                (size_t)(len - edit->cursor));
        return 1;
    case MENU_EDIT_HOME:
        if (!edit->cursor) return 0;
        edit->cursor = 0;
        return 1;
    case MENU_EDIT_END:
        if (edit->cursor == len) return 0;
        edit->cursor = len;
        return 1;
    case MENU_EDIT_LEFT:
        if (edit->cursor <= 0) return 0;
        edit->cursor--;
        return 1;
    case MENU_EDIT_RIGHT:
        if (edit->cursor >= len) return 0;
        edit->cursor++;
        return 1;
    default:
        break;
    }
    if (!edit_char_ok(edit->mode, key) ||
        len >= edit->maxlen)
        return 0;
    memmove(edit->buf + edit->cursor + 1,
            edit->buf + edit->cursor,
            (size_t)(len - edit->cursor + 1));
    edit->buf[edit->cursor] = (char)key;
    edit->cursor++;
    return 1;
}

void menu_binding_dedupe(int *bindings, int n, int changed,
                         int old_value)
{
    int i;
    if (!bindings || changed < 0 || changed >= n)
        return;
    for (i = 0; i < n; i++)
        if (i != changed &&
            bindings[i] == bindings[changed])
            bindings[i] = old_value;
}

void menu_score_sort(MenuScoreEntry *entries, int n)
{
    int i, j;
    if (!entries)
        return;
    for (i = 0; i < n; i++)
        for (j = i + 1; j < n; j++)
            if (entries[j].score > entries[i].score) {
                MenuScoreEntry tmp = entries[i];
                entries[i] = entries[j];
                entries[j] = tmp;
            }
}

void menu_set_last_stats(Menu *menu, long shots,
                         long missiles, long deaths,
                         long kills)
{
    if (!menu)
        return;
    menu->last_shots = shots;
    menu->last_missiles = missiles;
    menu->last_deaths = deaths;
    menu->last_kills = kills;
}

int menu_highscore_insert(Menu *menu, const char *name,
                          long score)
{
    return menu_highscore_insert_stats(
        menu, name, score, menu ? menu->last_shots : 0,
        menu ? menu->last_missiles : 0,
        menu ? menu->last_deaths : 0,
        menu ? menu->last_kills : 0);
}

int menu_highscore_insert_stats(Menu *menu, const char *name,
                                long score, long shots,
                                long missiles, long deaths,
                                long kills)
{
    int i, pos = -1;
    if (!menu)
        return -1;
    if (menu->n_high_scores < MENU_HIGH_SCORES) {
        pos = menu->n_high_scores++;
    } else {
        /* Full: only insert if it beats the lowest row. */
        int lowest = 0;
        for (i = 1; i < MENU_HIGH_SCORES; i++)
            if (menu->high_scores[i].score <
                menu->high_scores[lowest].score)
                lowest = i;
        if (score <= menu->high_scores[lowest].score)
            return -1;
        pos = lowest;
    }
    snprintf(menu->high_scores[pos].name,
             sizeof menu->high_scores[pos].name, "%s",
             name && name[0] ? name : "PLAYER");
    menu->high_scores[pos].score = score;
    menu->high_scores[pos].team = 0;
    menu->high_scores[pos].shots = shots;
    menu->high_scores[pos].missiles = missiles;
    menu->high_scores[pos].deaths = deaths;
    menu->high_scores[pos].kills = kills;
    menu_score_sort(menu->high_scores, menu->n_high_scores);
    for (i = 0; i < menu->n_high_scores; i++)
        if (menu->high_scores[i].score == score &&
            strcmp(menu->high_scores[i].name,
                   name && name[0] ? name : "PLAYER") == 0)
            return i;
    return pos;
}

/* Screen transition (batch 19): begin 0x0046d8d0 clears
 * fade state and arms the timer (guarded: no restart
 * while one is active); update 0x0046d940 runs the swap
 * callback at the midpoint and reports completion.  Ours:
 * swap already happened in goto_screen, midpoint is
 * reported, overlay alpha is triangular over
 * MENU_TRANSITION_FRAMES. */
void menu_transition_begin(Menu *menu, MenuScreen from)
{
    if (menu->transition_active)
        return; /* retail guard DAT_004d74bc */
    menu->transition_active = 1;
    menu->transition_timer = 0;
    menu->transition_from = from;
}

int menu_transition_step(Menu *menu)
{
    if (!menu->transition_active)
        return 0;
    menu->transition_timer++;
    if (menu->transition_timer >= MENU_TRANSITION_FRAMES) {
        menu->transition_active = 0;
        menu->transition_timer = 0;
        return 0;
    }
    return menu->transition_timer ==
           MENU_TRANSITION_FRAMES / 2;
}

int menu_transition_alpha(const Menu *menu)
{
    int t, half = MENU_TRANSITION_FRAMES / 2;
    if (!menu->transition_active)
        return 0;
    t = menu->transition_timer;
    if (t > half)
        t = MENU_TRANSITION_FRAMES - t;
    return t * 200 / half;
}

/* ---------------- batch 41 menu text machinery ------- */

/* Nth-of-list menu.txt pick (retail 0x0044d060, sole
 * caller video page 0x00461f40): walk the -1-terminated
 * id list; the nth entry's string is copied out, id 0
 * meaning the empty string.  Returns 1 when found. */
int menu_text_pick(const Menu *menu, int nth,
                   const int *ids, char *buf, size_t size)
{
    int i;
    if (!menu || !ids || !buf || size == 0)
        return 0;
    buf[0] = '\0';
    for (i = 0; ids[i] != -1; i++) {
        if (i == nth) {
            snprintf(buf, size, "%s",
                     ids[i] ? menu_text(menu, ids[i]) : "");
            return 1;
        }
    }
    return 0;
}

/* Font-bank select (retail 0x0044d640 bank 0x100,
 * 0x0044d670 bank 0x200): the glyph offset is the bank
 * plus a japanese shift (0x4d8 / 0x6b0, so 0x5d8 /
 * 0x8b0); bank 0 shifts by 0x300 when japanese
 * (0x0044d6a0).  Glyph sizes 28 / 15 / 7. */
void menu_font_select(Menu *menu, int bank)
{
    if (menu)
        menu->font_bank = bank;
}

int menu_font_bank_offset(int bank, int japanese)
{
    if (!japanese)
        return bank;
    if (bank == 0x100)
        return 0x100 + 0x4d8;
    if (bank == 0x200)
        return 0x200 + 0x6b0;
    return 0x300;
}

int menu_font_bank_size(int bank)
{
    if (bank == 0x100)
        return 15;
    if (bank == 0x200)
        return 7;
    return 28;
}

/* Central text-item layout (retail 0x0044d6a0): item
 * coords are centre-origin; align 0 centres the text
 * on x, 1 right-aligns to x, 2 left-aligns from x.
 * Height is the bank glyph size minus 4 (the retail
 * bounds arm). */
void menu_text_item_layout(const MenuTextItem *item,
                           int text_width,
                           int *x, int *y, int *w, int *h)
{
    int sx = item->x + 320, sy = item->y + 240;
    if (item->align == 1)
        sx -= text_width;
    else if (item->align != 2)
        sx -= text_width / 2;
    if (x) *x = sx;
    if (y) *y = sy;
    if (w) *w = text_width;
    if (h) *h = menu_font_bank_size(item->flags & 0xff00) - 4;
}

/* Cursor x at a char index (retail 0x0044d6a0 cursor
 * arm: the global char index records the pen position
 * before that glyph; -1 = none, past-end = line end). */
int menu_text_item_cursor_x(const MenuTextItem *item,
                            const char *text, int index,
                            MenuGlyphWidthFn width,
                            void *ctx)
{
    int total = 0, pen = 0, i, lx, ly, lw, lh;
    if (!text || index < 0)
        return -1;
    for (i = 0; text[i]; i++)
        total += width ? width(ctx, text[i]) : 8;
    menu_text_item_layout(item, total, &lx, &ly, &lw, &lh);
    for (i = 0; text[i] && i < index; i++)
        pen += width ? width(ctx, text[i]) : 8;
    return lx + pen;
}

/* Gated debug print (retail 0x0044d460): when the debug
 * gate is on, format into the line list (retail draws
 * immediately at the debug cursor, stepping 18 px per
 * line, white 0x80ffffff, bank 0x100).  Returns 1 when
 * the line was taken. */
int menu_debug_print(Menu *menu, const char *fmt, ...)
{
    va_list ap;
    if (!menu || !menu->debug_print || !fmt)
        return 0;
    if (menu->n_debug_lines >= 8) {
        memmove(menu->debug_lines, menu->debug_lines + 1,
                sizeof menu->debug_lines -
                    sizeof menu->debug_lines[0]);
        menu->n_debug_lines = 7;
    }
    va_start(ap, fmt);
    vsnprintf(menu->debug_lines[menu->n_debug_lines],
              sizeof menu->debug_lines[0], fmt, ap);
    va_end(ap);
    menu->n_debug_lines++;
    return 1;
}

/* Animated text ease (retail 0x0044df50): one frame of
 * pos/angle easing toward target — step is diff/8,
 * with a minimum step (2 px / pi/64) when the diff is
 * at least that large, capped at 25 px / pi/8; angles
 * wrap by 2pi.  Returns the new value. */
double menu_text_ease(double cur, double target, int angle)
{
    double diff = target - cur, step;
    if (diff == 0.0)
        return cur;
    if (angle) {
        /* Retail angle arm is 0x0044e4c0 (batch 44). */
        menu_angle_ease(&cur, &target);
        return cur;
    }
    step = diff * 0.125;
    if (fabs(step) < 2.0)
        step = fabs(diff) >= 2.0
                   ? (step >= 0 ? 2.0 : -2.0)
                   : diff;
    if (fabs(step) > 25.0)
        step = step >= 0 ? 25.0 : -25.0;
    return cur + step;
}

/* 3D text glyph width (retail 0x0046cca0 LenTextObject
 * / 0x0046d5f0): bytes 0xfa-0xfd name the rage0-3
 * logo models; width is the model bbox width + 1 - 10
 * (the +1 is 0x0046cca0 alone, the -10 the table
 * fill).  Other bytes have width 0. */
int menu_char_object_width(unsigned char byte,
                           double model_width,
                           double *width_out)
{
    if (byte < 0xfa || byte > 0xfd) {
        if (width_out)
            *width_out = 0.0;
        return 0;
    }
    if (width_out)
        *width_out = model_width + 1.0 - 10.0;
    return 1;
}

/* Char-width table fill (retail 0x0046d510): all 256
 * entries, 0 except the rage glyphs. */
void menu_char_widths_fill(Menu *menu,
                           const double rage_widths[4])
{
    int i;
    if (!menu)
        return;
    for (i = 0; i < 256; i++)
        menu->char_widths[i] = 0.0;
    for (i = 0; i < 4; i++)
        menu->char_widths[0xfa + i] =
            rage_widths ? rage_widths[i] : 0.0;
}

/* Create 3D text objects for a string (retail
 * 0x0046d170, with the 0x0046ccf0/0x0046d6e0 alloc
 * arms inlined there): only rage-glyph bytes allocate
 * from the 50-slot pool; every byte advances the pen
 * by its table width.  Align 0 centres, 1 right, 2
 * left (the +100 field).  Returns objects created. */
int menu_create_text_object(Menu *menu, const char *text,
                            const double origin[3],
                            const double right[3],
                            int align)
{
    double total = 0.0, pen;
    int i, made = 0;
    if (!menu || !text || !origin || !right)
        return 0;
    for (i = 0; text[i]; i++)
        total += menu->char_widths[(unsigned char)text[i]];
    pen = align == 1 ? -total : align == 2 ? 0.0
                                           : -total * 0.5;
    for (i = 0; text[i]; i++) {
        unsigned char b = (unsigned char)text[i];
        double w = menu->char_widths[b];
        pen += w * 0.5;
        if (b >= 0xfa && b <= 0xfd &&
            menu->n_text_objects < 50) {
            int s = menu->n_text_objects++;
            menu->text_objects[s].byte = b;
            menu->text_objects[s].pos[0] =
                origin[0] + right[0] * pen;
            menu->text_objects[s].pos[1] =
                origin[1] + right[1] * pen;
            menu->text_objects[s].pos[2] =
                origin[2] + right[2] * pen;
            menu->text_objects[s].angle[0] =
                menu->text_objects[s].angle[1] =
                menu->text_objects[s].angle[2] = 0.0;
            menu->text_objects[s].width = w;
            made++;
        }
        pen += w * 0.5;
    }
    return made;
}

/* Camera-relative char placement (retail 0x0046cdc0 /
 * 0x0046cfa0): the char body sits 140 units ahead of
 * the camera (the -140 forward offset), scaled by the
 * caller's factor in the 0x0046cdc0 arm.  Basis copy
 * is the camera basis in retail; ours records pos. */
void menu_text_char_place(double out_pos[3],
                          const double cam_pos[3],
                          const double cam_fwd[3],
                          double scale)
{
    int i;
    for (i = 0; i < 3; i++)
        out_pos[i] = cam_pos[i] + cam_fwd[i] * 140.0 * scale;
}

/* Font/rage page census (retail 0x0046db30): resolve
 * newfont/font16 (+ jfont1-3 when japanese, else the
 * newfont page repeats) and rage0-4 texture/sfx
 * numbers.  Ours records which shipped pages exist
 * under ppm/menu/ (n_font/font16/ragelotp); the sfx
 * numbers have no registry equivalent and stay -1
 * (named gap).  Returns pages found. */
int menu_font_pages_init(Menu *menu)
{
    static const char *const pages[6] = {
        "ppm/menu/n_font.ppm", "ppm/menu/font16.ppm",
        "ppm/menu/jfont1.ppm", "ppm/menu/jfont2.ppm",
        "ppm/menu/jfont3.ppm", "ppm/menu/ragelotp.ppm"
    };
    int i, found = 0;
    if (!menu)
        return 0;
    for (i = 0; i < 6; i++) {
        char path[1024];
        struct stat st;
        snprintf(path, sizeof path, "%s/%s",
                 menu->app_root, pages[i]);
        menu->font_pages[i] = stat(path, &st) == 0;
        found += menu->font_pages[i];
    }
    for (i = 0; i < 5; i++)
        menu->rage_sfx[i] = -1;
    return found;
}

/* Mouse cursor (retail 0x0046de70): record the pointer;
 * the quad is 128x59 half-extents around it in grey,
 * with a cos spin on the UV arm once the frame counter
 * passes 500 (decay 0.19635/frame, wrap at 4pi). */
void menu_cursor_set(Menu *menu, int x, int y)
{
    if (!menu)
        return;
    menu->cursor_x = x;
    menu->cursor_y = y;
}

void menu_cursor_quad(Menu *menu, double grey,
                      double uv_y, double uv_h,
                      double out[4])
{
    (void)grey;
    if (!menu || !out)
        return;
    menu->cursor_frames++;
    if (menu->cursor_frames > 500) {
        menu->cursor_spin -= 0.19634954631328583;
        if (menu->cursor_spin < -12.566370964050293)
            menu->cursor_spin = 0.0;
    }
    out[0] = menu->cursor_x - 128.0;
    out[2] = menu->cursor_x + 128.0;
    out[1] = menu->cursor_y - 59.0;
    out[3] = menu->cursor_y + 59.0;
    if (uv_y == 430.0) {
        double c = cos(menu->cursor_spin);
        out[1] = menu->cursor_y - c * 66.0;
        out[3] = menu->cursor_y + c * 66.0;
    } else {
        out[1] = menu->cursor_y - uv_h * 66.0;
        out[3] = menu->cursor_y + uv_h * 66.0;
    }
}

/* ---------------- batch 42 menu frame/init ----------------
 * Bucket functions 0x449000/0x44a000/0x44b000 plus the
 * phase-select page 0x004549c0 draw additions in
 * menu_render.  Evidence docs/ghidra-evidence/
 * batch42-menu.c + batch42-ctx.c. */

/* Language prefix table 0x004c0818 (retail paths use
 * backslashes; ours forward).  Index 0 is the shipped
 * tree itself. */
static const char *const menu_language_dirs[9] = {
    "./", "Brazilian Portuguese/", "Dutch/", "English/",
    "French/", "German/", "Italian/", "LA Spanish/",
    "Swedish/"
};

/* Language select 0x00449db0: switch on the stored
 * language id (0 = unset -> default), sublanguage only
 * consulted for id 10 (retail reads it from
 * GetUserDefaultLangID >> 10).  Ids 4/17/18 also set
 * the double-byte (japanese) flag.  The exact index
 * mapping is retail's, including ids that land past
 * the 9-entry prefix table (9/10/11/12) — those keep
 * the default prefix here (named deviation; retail
 * would read past the table into joystick names). */
int menu_language_select(Menu *menu, int stored_id,
                         int sublanguage)
{
    if (!menu)
        return 0;
    menu->japanese = 0;
    switch (stored_id == 0 ? -1 : stored_id) {
    case 4:  menu->language = 2; menu->japanese = 1; break;
    case 7:  menu->language = 6; break;
    case 9:  menu->language = 4; break;
    case 10: menu->language = (sublanguage == 3) + 10; break;
    case 12: menu->language = 5; break;
    case 16: menu->language = 7; break;
    case 17: menu->language = 8; menu->japanese = 1; break;
    case 18: menu->language = 9; menu->japanese = 1; break;
    case 19: menu->language = 3; break;
    case 22: menu->language = 1; break;
    case 29: menu->language = 12; break;
    default: menu->language = 0; break;
    }
    return menu->language;
}

const char *menu_language_prefix(const Menu *menu)
{
    if (!menu || menu->language < 0 || menu->language > 8)
        return menu_language_dirs[0];
    return menu_language_dirs[menu->language];
}

/* Language cycle key (menu frame 0x00449030 tail):
 * index increments, wraps past 8 to 0, then keychar
 * and menu text reload from the new prefix.  Ours
 * reloads keychar always and menu.txt only when the
 * prefixed file exists (shipped tree has just the
 * default), keeping the old text otherwise. */
int menu_cycle_language(Menu *menu)
{
    char path[1024];
    char *buf;
    if (!menu)
        return 0;
    menu->language++;
    if (menu->language > 8)
        menu->language = 0;
    menu_load_keychar(menu);
    snprintf(path, sizeof path, "%s/asc/language/%smenu.txt",
             menu->app_root, menu_language_prefix(menu));
    buf = read_file(path, NULL);
    if (buf) {
        char *entries[MENU_MAX_TEXT];
        int n = split_hash(buf, entries, MENU_MAX_TEXT);
        int i;
        if (n > 200) {
            for (i = 0; i < menu->ntext; i++)
                free(menu->text[i]);
            menu->ntext = n;
            for (i = 0; i < n; i++)
                menu->text[i] = xstrndup(entries[i],
                                         strlen(entries[i]));
        }
        free(buf);
    }
    return menu->language;
}

/* keychar.txt load 0x00449c10: '#'-separated key
 * names in DirectInput-code order under
 * asc/language/<prefix>keychar.txt; an entry starting
 * with '@' is empty (retail zeroes the previous
 * entry's first byte when '@' follows it — the shipped
 * file's '@' rows are the empty slots).  Retail caps
 * the read at 0x2000 bytes and the table at 256. */
int menu_load_keychar(Menu *menu)
{
    char path[1024];
    char *buf, *p;
    int n = 0;
    if (!menu)
        return 0;
    menu->n_key_names = 0;
    memset(menu->key_names, 0, sizeof menu->key_names);
    snprintf(path, sizeof path,
             "%s/asc/language/%skeychar.txt",
             menu->app_root, menu_language_prefix(menu));
    buf = read_file(path, NULL);
    if (!buf && menu->language != 0) {
        snprintf(path, sizeof path,
                 "%s/asc/language/keychar.txt",
                 menu->app_root);
        buf = read_file(path, NULL);
    }
    if (!buf)
        return 0;
    p = buf;
    while (n < 256 && *p) {
        char *hash = strchr(p, '#');
        size_t len = hash ? (size_t)(hash - p) : strlen(p);
        while (len > 0 && (p[len - 1] == '\n' ||
                           p[len - 1] == '\r' ||
                           p[len - 1] == ' ' ||
                           p[len - 1] == '\t'))
            len--;
        while (len > 0 && (*p == '\n' || *p == '\r' ||
                           *p == ' ' || *p == '\t')) {
            p++;
            len--;
        }
        if (len == 1 && p[0] == '@')
            len = 0;
        if (len >= sizeof menu->key_names[0])
            len = sizeof menu->key_names[0] - 1;
        snprintf(menu->key_names[n],
                 sizeof menu->key_names[n], "%.*s",
                 (int)len, p);
        n++;
        if (!hash)
            break;
        p = hash + 1;
    }
    free(buf);
    menu->n_key_names = n;
    return n;
}

const char *menu_key_name(const Menu *menu, int dik)
{
    if (!menu || dik < 0 || dik >= menu->n_key_names)
        return "";
    return menu->key_names[dik];
}

/* Typed cheat codes 0x0044b000, table 0x004c1e90
 * {code, progress, callback}.  Retail scans the whole
 * 256-key state each frame: a pressed key matching the
 * next code char (via the 0x004c1a78 key map) advances
 * progress, any other pressed key resets it to 0;
 * completing a code fires its callback and resets.
 * Ours is fed typed chars, same semantics.  Callbacks
 * are the tiny cluster 0x0044ab10..0x0044af80 (only
 * 0x0044ab10 is a census row; the other 21 were missed
 * by the census — noted, no rows invented).  Effects:
 * cheat flag bits are retail 0x005cd7a0 (HAVEALL/
 * MASTEROFTHEUNIVERSE set the F-key set + cheatkeys,
 * unlock phase max 5; SUPERDAISY craft count 23). */
static const char *const menu_cheat_codes[22] = {
    "NUMBERONEDACRESTREET", "WIREWEWAITING",
    "WHATSTHEPOINT", "SOLIDASAROCK", "FLATBROKE",
    "GOURAUD", "OLDMACDONALD", "FLYMETOTHEMOON",
    "HAVEALL", "SUPERDAISY", "INVUNERABILITY",
    "INFINITELIVES", "INFINITEWEAPONS", "SUPERSHOOT",
    "EASYSHOOT", "CHEATKEYS", "NOSTRAPLINE", "CATWALK",
    "IWEIGHNORMAL", "FATWALK", "TANKSALOT",
    "MASTEROFTHEUNIVERSE"
};

const char *menu_cheat_code(int index)
{
    if (index < 0 || index >= 22)
        return "";
    return menu_cheat_codes[index];
}

static void menu_cheat_apply(Menu *menu, int index)
{
    switch (index) {
    case 0: /* NUMBERONEDACRESTREET 0x0044ab10: from
               page 1/2 jump to page 0x15 (credits page
               identity inference: our intro screen) */
        menu->cheat_page = 0x15;
        if (menu->screen == MENU_SCREEN_MAIN ||
            menu->screen == MENU_SCREEN_MODE)
            goto_screen(menu, MENU_SCREEN_INTRO);
        break;
    case 1: menu->cheat_render_mode = 2; break; /* wire */
    case 2: menu->cheat_render_mode = 1; break;
    case 3: menu->cheat_render_mode = 3; break;
    case 4: menu->cheat_shading = 1; break;     /* flat */
    case 5: menu->cheat_shading = 2; break;     /* gouraud */
    case 6: menu->cheat_level = 700; break;     /* farm */
    case 7: menu->cheat_level = 701; break;     /* moon */
    case 8: /* HAVEALL */
        menu->cheat_flags |= 0x3f;
        menu->unlocked = 9;
        break;
    case 9: /* SUPERDAISY: craft count 0x17 */
        menu->create_craft = 0;
        break;
    case 10: menu->cheat_flags |= 0x02; break;  /* invun */
    case 11: menu->cheat_flags |= 0x04; break;  /* lives */
    case 12: menu->cheat_flags |= 0x08; break;  /* weps */
    case 13: menu->cheat_flags |= 0x10; break;  /* smart */
    case 14: /* EASYSHOOT: retail clears then sets bit0
                (net toggle on) */
        menu->cheat_flags |= 0x01;
        break;
    case 15: menu->cheat_flags |= 0x20; break;  /* keys */
    case 16: menu->cheat_strapline = 1; break;
    case 17: menu->cheat_catwalk = 1; break;
    case 18: menu->cheat_gravity = 0.5; break;
    case 19: menu->cheat_gravity = 0.0; break;
    case 20: menu->cheat_tanks = 1;
             menu->cheat_gravity = 5.0; break;
    case 21: /* MASTEROFTHEUNIVERSE: HAVEALL + flags */
        menu->cheat_flags |= 0x3f;
        menu->unlocked = 9;
        menu->cheat_strapline = 1;
        menu->cheat_tanks = 1;
        break;
    }
}

int menu_cheat_feed(Menu *menu, int ch)
{
    int i, fired = -1;
    if (!menu || ch <= 0)
        return -1;
    if (ch >= 'a' && ch <= 'z')
        ch -= 'a' - 'A';
    for (i = 0; i < 22; i++) {
        const char *code = menu_cheat_codes[i];
        if (code[menu->cheat_progress[i]] == ch) {
            menu->cheat_progress[i]++;
            if (code[menu->cheat_progress[i]] == '\0') {
                menu->cheat_progress[i] = 0;
                menu_cheat_apply(menu, i);
                fired = i;
            }
        } else {
            menu->cheat_progress[i] = 0;
        }
    }
    return fired;
}

/* Menu frame step 0x00449030 + tail 0x0044bb90:
 * attract idle — after 1200 frames (0x4b0, set in
 * menu init 0x0044a310) without input on a menu page,
 * retail enters the attract/demo state saving the
 * page; any input exits back.  Pages 9 (high-score
 * entry) and 0x17 never attract.  Ours shows the intro
 * screen as the attract page (inference).  Cursor
 * fade: alpha rises 0.2/frame on cursor pages, falls
 * otherwise (retail page list 7/15/16/18/22/23/29 +
 * intro early frames; ours: all menu screens except
 * intro/system). */
void menu_frame_step(Menu *menu, int any_input)
{
    int cursor_page;
    if (!menu)
        return;
    if (any_input) {
        menu->idle_frames = 0;
        if (menu->attract_active) {
            menu->attract_active = 0;
            menu->attract_step = 0;
            menu->attract_demo_ready = 0;
            goto_screen(menu, menu->attract_return);
        }
    } else {
        menu->idle_frames++;
        if (!menu->attract_active &&
            menu->idle_frames >= 1200 &&
            menu->screen != MENU_SCREEN_HIGHSCORE &&
            menu->screen != MENU_SCREEN_INTRO &&
            !menu->in_game) {
            /* Attract sequencer page 20 (0x0044c170,
             * batch 69): intro -> credits -> high
             * scores -> demo, then repeat.  Credits
             * ride our intro screen; step timings are
             * inference (retail intro/credits end on
             * their own sequences, high-score page
             * ~61 frames per entry). */
            menu->attract_active = 1;
            menu->attract_return = menu->screen;
            menu->attract_step = 1;
            menu->attract_frames = 0;
            menu->attract_demo_ready = 0;
            goto_screen(menu, MENU_SCREEN_INTRO);
        } else if (menu->attract_active) {
            menu->attract_frames++;
            if (menu->attract_step == 1 &&
                menu->attract_frames >= 600) {
                menu->attract_step = 2;
                menu->attract_frames = 0;
                goto_screen(menu, MENU_SCREEN_SCOREBOARD);
            } else if (menu->attract_step == 2 &&
                       menu->attract_frames >= 300) {
                menu->attract_step = 3;
                menu->attract_frames = 0;
                menu->attract_demo_ready = 1;
            }
        }
    }
    /* Briefing scroll (retail 0x00464a85 / 0x004652e2):
     * y -= frame_delta * 0.5 (delta clamped 0.2..8 in
     * 0x0043f7d0, nominal 1 at 30 fps), reset to 480
     * when y < 240.  Ours steps per rendered frame. */
    if (menu->screen == MENU_SCREEN_INTRO)
        menu_intro_step(menu);
    if (menu->screen == MENU_SCREEN_BRIEFING) {
        menu->brief_scroll_y -= 0.5;
        if (menu->brief_scroll_y < 240.0)
            menu->brief_scroll_y = 480.0;
    }
    cursor_page = menu->screen != MENU_SCREEN_INTRO &&
                  menu->screen != MENU_SCREEN_SYSTEM;
    if (cursor_page) {
        menu->cursor_alpha += 0.2;
        if (menu->cursor_alpha > 1.0)
            menu->cursor_alpha = 1.0;
    } else {
        menu->cursor_alpha -= 0.2;
        if (menu->cursor_alpha < 0.0)
            menu->cursor_alpha = 0.0;
    }
}

/* Crosshair 0x0044b0a0: alpha fades 0.2/frame toward
 * active; bracket half-size pulses with a 32-frame
 * counter — hover class 3 counts up, others down,
 * half = counter/2 px around the 16 px base.  Returns
 * the bracket half-size. */
double menu_crosshair_step(Menu *menu, int hover_class,
                           int active)
{
    long u;
    if (!menu)
        return 16.0;
    if (active) {
        menu->crosshair_alpha += 0.2;
        if (menu->crosshair_alpha > 1.0)
            menu->crosshair_alpha = 1.0;
    } else {
        menu->crosshair_alpha -= 0.2;
        if (menu->crosshair_alpha < 0.0)
            menu->crosshair_alpha = 0.0;
        if (menu->crosshair_alpha == 0.0)
            return 16.0;
    }
    menu->crosshair_frame =
        (menu->crosshair_frame + 1) & 0x1f;
    u = hover_class == 3 ? menu->crosshair_frame
                         : 0x1f - menu->crosshair_frame;
    return (double)(u >> 1) + 1.0;
}

/* FPS meter 0x0044b4b0: current = frames/elapsed over
 * the last interval, worst/best track it (values
 * above 2.0 only, retail gate), average = total
 * frames / total elapsed.  Retail also writes fps.txt
 * on the benchmark page — not modelled.  Ticks are
 * caller-supplied (retail rdtsc). */
void menu_fps_step(Menu *menu, long now_ticks,
                   long frame_count, long ticks_per_sec)
{
    double elapsed;
    if (!menu || ticks_per_sec <= 0)
        return;
    if (menu->fps_start_ticks == 0) {
        menu->fps_start_ticks = now_ticks;
        menu->fps_last_ticks = now_ticks;
        menu->fps_last_frame = frame_count;
        return;
    }
    elapsed = (double)(now_ticks - menu->fps_last_ticks) /
              (double)ticks_per_sec;
    if (elapsed > 0 && frame_count > menu->fps_last_frame) {
        menu->fps_current =
            (double)(frame_count - menu->fps_last_frame) /
            elapsed;
        if (menu->fps_current > 2.0) {
            if (menu->fps_current < menu->fps_worst)
                menu->fps_worst = menu->fps_current;
            if (menu->fps_current > menu->fps_best)
                menu->fps_best = menu->fps_current;
        }
        menu->fps_last_ticks = now_ticks;
        menu->fps_last_frame = frame_count;
    }
    elapsed = (double)(now_ticks - menu->fps_start_ticks) /
              (double)ticks_per_sec;
    if (elapsed > 0)
        menu->fps_average = (double)frame_count / elapsed;
}

/* ---------------- batch 43 menu singles ---------------- */

/* Quad cell UVs (retail 0x00453b00 submit reads the
 * 0x004c2e40 table, stride 16: u, v, w, h per cell;
 * first 8 cells are the border corners/edges). */
int menu_quad_cell(int cell, double uv[4])
{
    static const double cells[8][4] = {
        {0.0, 0.7575, 0.0625, 0.0545},
        {0.0625, 0.7575, 0.0625, 0.0545},
        {0.125, 0.7575, 0.0625, 0.0545},
        {0.0, 0.8125, 0.0625, 0.039},
        {0.125, 0.8125, 0.0625, 0.039},
        {0.1875, 0.7575, 0.0625, 0.0545},
        {0.25, 0.7575, 0.0625, 0.0545},
        {0.3125, 0.7575, 0.0625, 0.0545}
    };
    if (!uv || cell < 0 || cell > 7)
        return 0;
    memcpy(uv, cells[cell], sizeof cells[0]);
    return 1;
}

/* Bordered rectangle (retail 0x00453da0): corners are
 * normalised, then 8 quads with an 8 px border
 * (0x004ac818) in cell order 0..7: TL, top, TR, left,
 * right, BL, bottom, BR.  Retail submits textured
 * quads through 0x00453b00 (pool cap 0x100, blend
 * modes 0..5); ours returns the geometry. */
int menu_border_quads(double x0, double y0, double x1,
                      double y1, MenuQuad out[8])
{
    double t;
    if (!out)
        return 0;
    if (x1 < x0) { t = x0; x0 = x1; x1 = t; }
    if (y1 < y0) { t = y0; y0 = y1; y1 = t; }
    out[0] = (MenuQuad){x0 - 8, y0 - 8, 8, 8, 0};
    out[1] = (MenuQuad){x0, y0 - 8, x1 - x0, 8, 1};
    out[2] = (MenuQuad){x1, y0 - 8, 8, 8, 2};
    out[3] = (MenuQuad){x0 - 8, y0, 8, y1 - y0, 3};
    out[4] = (MenuQuad){x1, y0, 8, y1 - y0, 4};
    out[5] = (MenuQuad){x0 - 8, y1, 8, 8, 5};
    out[6] = (MenuQuad){x0, y1, x1 - x0, 8, 6};
    out[7] = (MenuQuad){x1, y1, 8, 8, 7};
    return 8;
}

/* Formatted text draw (retail 0x0043ced0): vsprintf
 * into a 256-byte buffer, then draw (0x00416030).
 * Ours queues the line with the debug-print lines
 * (drawn by menu_render); unlike 0x0044d460 it is
 * not gated on the debug flag. */
int menu_text_drawf(Menu *menu, const char *fmt, ...)
{
    va_list ap;
    int was;
    if (!menu || !fmt)
        return 0;
    was = menu->debug_print;
    menu->debug_print = 1;
    va_start(ap, fmt);
    if (menu->n_debug_lines >= 8) {
        memmove(menu->debug_lines, menu->debug_lines + 1,
                sizeof menu->debug_lines -
                    sizeof menu->debug_lines[0]);
        menu->n_debug_lines = 7;
    }
    vsnprintf(menu->debug_lines[menu->n_debug_lines],
              sizeof menu->debug_lines[0], fmt, ap);
    va_end(ap);
    menu->n_debug_lines++;
    menu->debug_print = was;
    return 1;
}

/* Fatal error report (retail 0x0043cd20): format the
 * message, append "\r\n" (0x004b958c), log it, show
 * "Incoming Error Report." message boxes (twice),
 * warn on low memory, dump MEMORYSTATUS, exit(-1).
 * Ours: format helper + stderr + exit(-1); the
 * message-box/memory dump is platform UI (deviation). */
int menu_error_format(char *buf, size_t size,
                      const char *fmt, ...)
{
    va_list ap;
    int n;
    if (!buf || size < 4 || !fmt)
        return 0;
    va_start(ap, fmt);
    n = vsnprintf(buf, size - 2, fmt, ap);
    va_end(ap);
    if (n < 0)
        return 0;
    if ((size_t)n > size - 3)
        n = (int)size - 3;
    buf[n] = '\r';
    buf[n + 1] = '\n';
    buf[n + 2] = '\0';
    return n + 2;
}

void menu_error_report(const char *fmt, ...)
{
    char buf[1024];
    va_list ap;
    int n = 0;
    if (fmt) {
        va_start(ap, fmt);
        n = vsnprintf(buf, sizeof buf - 2, fmt, ap);
        va_end(ap);
    }
    if (n < 0)
        n = 0;
    if (n > (int)sizeof buf - 3)
        n = (int)sizeof buf - 3;
    buf[n] = '\r';
    buf[n + 1] = '\n';
    buf[n + 2] = '\0';
    fprintf(stderr, "Incoming Error Report.\n%s", buf);
    exit(-1);
}

/* Wrapped briefing/objective text (retail 0x00463df0,
 * caller loading page 0x004651b0): lines are measured
 * by 0x00465890 (menu_wrap_measure), '@' becomes a
 * blank, each line's grey fades by its y position
 * (constants 0x004accd0..f4).  Ours produces the
 * wrapped text with '\n' line breaks; the fade is
 * applied by the renderer layout (inference). */
int menu_briefing_wrap(const char *text, int max_width,
                       MenuGlyphWidthFn width, void *ctx,
                       char *out, size_t out_size)
{
    size_t used = 0;
    int lines = 0;
    const char *p = text;
    if (!text || !out || out_size == 0)
        return 0;
    out[0] = '\0';
    while (*p) {
        int w = 0, n, i;
        while (*p == ' ' || *p == '\t')
            p++;
        if (!*p)
            break;
        if (*p == '\n' || *p == '@') {
            p++;
            if (used + 2 < out_size) {
                out[used++] = '\n';
                out[used] = '\0';
            }
            lines++;
            continue;
        }
        n = menu_wrap_measure(p, max_width, width, ctx,
                              &w);
        if (n <= 0)
            n = 1;
        if (used + (size_t)n + 2 >= out_size)
            break;
        for (i = 0; i < n; i++)
            out[used++] = p[i] == '@' ? ' ' : p[i];
        out[used++] = '\n';
        out[used] = '\0';
        lines++;
        p += n;
    }
    return lines;
}

/* End-of-mission stats snapshot (retail 0x00463220:
 * copies 16 fields from the mission state block to
 * the debrief block).  Ours snapshots the fields the
 * debrief screen shows. */
void menu_capture_end_stats(Menu *menu)
{
    if (!menu)
        return;
    menu->end_stats.level = menu->last_level;
    menu->end_stats.won = menu->last_won;
    menu->end_stats.score = menu->last_score;
    menu->end_stats.total = menu->total_score;
    menu->end_stats.unlocked = menu->unlocked;
}

/* Mission-outcome dispatcher (retail 0x00463330, the
 * page host: font-page ids, battlescape dispatch,
 * countdown, then the outcome switch on
 * DAT_004d6994 & 0xf8).  Cases: 8 = high-score entry
 * page, 0x10/0x20 = advance (phase+1, unlock, next
 * briefing), 0x40 = clear outcome, 0x80 = reset to
 * phase 0 / main.  Returns the case handled or 0.
 * Screen mapping is inference; state changes match
 * the evidenced arms. */
int menu_mission_outcome(Menu *menu, unsigned flags)
{
    unsigned outcome = flags & 0xf8u;
    if (!menu)
        return 0;
    menu->outcome_flags = flags;
    menu_capture_end_stats(menu);
    switch (outcome) {
    case 8:
        goto_screen(menu, MENU_SCREEN_HIGHSCORE);
        return 8;
    case 0x10:
    case 0x20:
        if (menu->last_won && menu->last_level >= 600 &&
            menu->last_level < 609)
            menu->pending_level = menu->last_level + 1;
        else
            menu->pending_level = menu->last_level;
        goto_screen(menu, MENU_SCREEN_BRIEFING);
        return (int)outcome;
    case 0x40:
        menu->outcome_flags = 0;
        return 0x40;
    case 0x80:
        menu->pending_level = -1;
        menu_show_main(menu);
        return 0x80;
    default:
        return 0;
    }
}

/* Modem page values (retail 0x00452110 tables:
 * comport "1".."4" 0x004c2a90, baud 110..256000
 * 0x004c2aa0, stop "1"/"1.5"/"2" 0x004c2af0, parity
 * none/odd/even/mark 0x004c2ae0, flow none/xon-xoff/
 * rts/dtr/rts-dtr 0x004c2b00).  Row is the page row
 * (1..5). */
const char *menu_modem_value(const Menu *menu, int row,
                             char *buf, size_t size)
{
    static const char *const comport[4] = {
        "1", "2", "3", "4"
    };
    static const int baud[15] = {
        110, 300, 600, 1200, 2400, 4800, 9600, 14400,
        19200, 38400, 56000, 57600, 115200, 128000,
        256000
    };
    static const char *const stop[3] = {"1", "1.5", "2"};
    static const char *const parity[4] = {
        "none", "odd", "even", "mark"
    };
    static const char *const flow[5] = {
        "none", "xon/xoff", "rts", "dtr", "rts/dtr"
    };
    int v;
    if (!menu || !buf || size == 0 || row < 1 || row > 5)
        return "";
    v = menu->modem[row - 1];
    switch (row) {
    case 1:
        snprintf(buf, size, "%s",
                 comport[v < 0 ? 0 : v > 3 ? 3 : v]);
        break;
    case 2:
        snprintf(buf, size, "%d",
                 baud[v < 0 ? 0 : v > 14 ? 14 : v]);
        break;
    case 3:
        snprintf(buf, size, "%s",
                 stop[v < 0 ? 0 : v > 2 ? 2 : v]);
        break;
    case 4:
        snprintf(buf, size, "%s",
                 parity[v < 0 ? 0 : v > 3 ? 3 : v]);
        break;
    default:
        snprintf(buf, size, "%s",
                 flow[v < 0 ? 0 : v > 4 ? 4 : v]);
        break;
    }
    return buf;
}

/* Attract/backdrop presets (retail 0x00454070, called
 * by the phase/create pages): 6-entry table on the
 * stack — orbit centre, sky colour bytes, ambient,
 * fog triple, light direction; camera orbits the
 * centre at radius 9000 (0x004ac8dc) looking at a
 * point 12000 out (0x004ac8e0), angle stepping
 * -0.003068/frame (0x004ac8d8).  All six entries
 * carry the terrain flag word 1 (flat-sky arm
 * 0x00413990 not taken by this table). */
int menu_backdrop_preset(int index,
                         MenuBackdropPreset *out)
{
    static const MenuBackdropPreset presets[6] = {
        {{72909, 199000}, {18, 42, 69},
         {40, 18, 14}, {200, 128, 110},
         {-2.0, -0.7, -1.7}, 1},
        {{182734, 199000}, {238, 225, 200},
         {64, 64, 72}, {96, 120, 158},
         {-4.0, -0.6, -2.2}, 1},
        {{177267, 91000}, {55, 52, 36},
         {56, 86, 70}, {90, 56, 23},
         {2.8, -1.2, -1.2}, 1},
        {{287056, 199000}, {71, 117, 98},
         {105, 105, 105}, {105, 105, 105},
         {-2.0, -0.2, -0.1}, 1},
        {{72033, 91000}, {0, 0, 0},
         {2, 2, 2}, {96, 96, 150},
         {-5.0, -0.2, -3.0}, 1},
        {{290878, 91000}, {70, 94, 134},
         {88, 53, 39}, {115, 107, 72},
         {2.8, -1.2, -1.2}, 1}
    };
    if (!out || index < 0 || index > 5)
        return 0;
    *out = presets[index];
    return 1;
}

void menu_backdrop_camera(const MenuBackdropPreset *p,
                          double angle, double pos[3],
                          double focus[3])
{
    if (!p || !pos || !focus)
        return;
    pos[0] = p->centre[0] - sin(angle) * 9000.0;
    pos[2] = p->centre[1] - cos(angle) * 9000.0;
    pos[1] = 0;
    focus[0] = p->centre[0] - sin(angle) * 12000.0;
    focus[2] = p->centre[1] - cos(angle) * 12000.0;
    focus[1] = 0;
}

/* ---- Batch 44 menu finish ---- */

/* Orientation basis from three vectors (retail
 * 0x00446ab0, sole caller char placement 0x0046cdc0):
 * each row normalised (0x00413990: zero length treated
 * as 1), copied to a 3x3, translation stored in the
 * 0x004d70d8 column globals, then 0x00412220 composes
 * 3x3s.  Ours records normalised rows + translation;
 * the compose step is unmodelled (flat basis). */
void menu_basis_from_vectors(double out[12],
                             const double a[3],
                             const double b[3],
                             const double c[3],
                             const double pos[3])
{
    const double *rows[3];
    int i, j;
    if (!out || !a || !b || !c || !pos)
        return;
    rows[0] = a; rows[1] = b; rows[2] = c;
    for (i = 0; i < 3; i++) {
        double len = sqrt(rows[i][0] * rows[i][0] +
                          rows[i][1] * rows[i][1] +
                          rows[i][2] * rows[i][2]);
        if (len == 0.0)
            len = 1.0;
        for (j = 0; j < 3; j++)
            out[i * 3 + j] = rows[i][j] / len;
    }
    out[9] = pos[0];
    out[10] = pos[1];
    out[11] = pos[2];
}

/* Angle ease-with-wrap (retail 0x0044e4c0, caller text
 * ease 0x0044df50): step is diff/8; below pi/64 the
 * step is pi/64 signed when |diff| >= pi/64, else the
 * whole diff; capped at pi/8.  Crossing +-2pi wraps
 * both current and target by 2pi (constants
 * 0x004ac6a8..0x004ac6dc). */
void menu_angle_ease(double *cur, double *target)
{
    const double pi = 3.141592653589793;
    double diff, step;
    if (!cur || !target || *cur == *target)
        return;
    diff = *target - *cur;
    step = diff * 0.125;
    if (fabs(step) < pi / 64.0)
        step = fabs(diff) >= pi / 64.0
                   ? (step >= 0 ? pi / 64.0 : -pi / 64.0)
                   : diff;
    if (fabs(step) > pi / 8.0)
        step = step >= 0 ? pi / 8.0 : -pi / 8.0;
    *cur += step;
    if (*cur >= 2.0 * pi) {
        *cur -= 2.0 * pi;
        *target -= 2.0 * pi;
    } else if (*cur <= -2.0 * pi) {
        *cur += 2.0 * pi;
        *target += 2.0 * pi;
    }
}

/* Battlescape mouse anchor sync (retail 0x00459c70,
 * caller hover 0x0045a820): in centred mode
 * (DAT_005cd918 & 2) the mouse copies to both anchor
 * pairs (0x004d69d0 / 0x004ec024); otherwise the
 * anchor is mouse - (320,240) (0x005cecc4/0x005cecc0). */
void menu_battlescape_anchor(Menu *menu, int mouse_x,
                             int mouse_y, int centred)
{
    if (!menu)
        return;
    if (centred) {
        menu->anchor_x = mouse_x;
        menu->anchor_y = mouse_y;
        menu->anchor_centred_x = mouse_x;
        menu->anchor_centred_y = mouse_y;
    } else {
        menu->anchor_x = mouse_x - 320;
        menu->anchor_y = mouse_y - 240;
    }
}

/* Intro camera-path waypoint advance (retail
 * 0x00468c70, sole caller intro page 0x00469220):
 * index 0 seeds current pos/ang from waypoint 0 and
 * steps to 1; target pos/ang copy from the indexed
 * waypoint; when current is within 10 (pos, per axis)
 * and 0.05 (ang, per axis) of target the index
 * advances, and a next waypoint with pos.x == 1234
 * (sentinel) loops back to 0.  Waypoint tables read
 * batch 67 (menu_intro_waypoints). */
void menu_cam_path_advance(MenuCamPath *path,
                           const MenuCamWaypoint *waypoints)
{
    int i, close = 1;
    if (!path || !waypoints)
        return;
    if (path->idx == 0) {
        for (i = 0; i < 3; i++) {
            path->cur_pos[i] = waypoints[0].pos[i];
            path->cur_ang[i] = waypoints[0].ang[i];
        }
        path->idx = 1;
    }
    for (i = 0; i < 3; i++) {
        path->tgt_pos[i] = waypoints[path->idx].pos[i];
        path->tgt_ang[i] = waypoints[path->idx].ang[i];
    }
    for (i = 0; i < 3; i++) {
        if (fabs(path->cur_pos[i] - path->tgt_pos[i]) >= 10.0)
            close = 0;
        if (fabs(path->cur_ang[i] - path->tgt_ang[i]) >= 0.05)
            close = 0;
    }
    if (close) {
        path->idx++;
        if (waypoints[path->idx].pos[0] == 1234.0)
            path->idx = 0;
    }
}

/* Intro waypoint tables (batch 67, .data pointer table
 * 0x004c7948 -> arrays 0x004c78b8/8d0/8f8/920 of
 * waypoint pointers; values are pos xyz + ang xyz).
 * Path 0 is short (4 + sentinel); paths 1..3 share the
 * head and differ only in which angle axis spins
 * 2pi at waypoint 7 (z/y/x).  Intro page cycles the
 * path index 1..3 (0x00469220 case 2). */
const MenuCamWaypoint *menu_intro_waypoints(int path,
                                            int *count)
{
    static const MenuCamWaypoint short_path[] = {
        {{-10, 0, 560}, {3.14159265, 3.14159265,
                         3.14159265}},
        {{-10, 0, -40}, {0, 0, 0}},
        {{-10, 0, 5}, {0, -1.04719755, 0}},
        {{-10, 0, -290}, {0, 0, 0}},
        {{1234, 0, 0}, {0, 0, 0}}
    };
    static const MenuCamWaypoint spin_z[] = {
        {{-10, 0, 560}, {3.14159265, 3.14159265,
                         3.14159265}},
        {{-10, 0, -40}, {0, 0, 0}},
        {{-10, 0, 5}, {0, -1.04719755, 0}},
        {{-35, 0, 5}, {0.78539819, 0, 0}},
        {{15, 0, 5}, {-0.78539819, 0, 0}},
        {{-10, -25, 5}, {0.78539819, 0, 0}},
        {{-10, 0, 5}, {0, 1.04719755, 0}},
        {{-10, 0, 5}, {0, 0, 6.28318531}},
        {{-10, 0, -290}, {0, 0, 0}},
        {{1234, 0, 0}, {0, 0, 0}}
    };
    static const MenuCamWaypoint spin_y[] = {
        {{-10, 0, 560}, {3.14159265, 3.14159265,
                         3.14159265}},
        {{-10, 0, -40}, {0, 0, 0}},
        {{-10, 0, 5}, {0, -1.04719755, 0}},
        {{-35, 0, 5}, {0.78539819, 0, 0}},
        {{15, 0, 5}, {-0.78539819, 0, 0}},
        {{-10, -25, 5}, {0.78539819, 0, 0}},
        {{-10, 0, 5}, {0, 1.04719755, 0}},
        {{-10, 0, 5}, {0, 6.28318531, 0}},
        {{-10, 0, -290}, {0, 0, 0}},
        {{1234, 0, 0}, {0, 0, 0}}
    };
    static const MenuCamWaypoint spin_x[] = {
        {{-10, 0, 560}, {3.14159265, 3.14159265,
                         3.14159265}},
        {{-10, 0, -40}, {0, 0, 0}},
        {{-10, 0, 5}, {0, -1.04719755, 0}},
        {{-35, 0, 5}, {0.78539819, 0, 0}},
        {{15, 0, 5}, {-0.78539819, 0, 0}},
        {{-10, -25, 5}, {0.78539819, 0, 0}},
        {{-10, 0, 5}, {0, 1.04719755, 0}},
        {{-10, 0, 5}, {6.28318531, 0, 0}},
        {{-10, 0, -290}, {0, 0, 0}},
        {{1234, 0, 0}, {0, 0, 0}}
    };
    const MenuCamWaypoint *table;
    int n;
    switch (path) {
    case 0: table = short_path; n = 5; break;
    case 1: table = spin_z; n = 10; break;
    case 2: table = spin_y; n = 10; break;
    case 3: table = spin_x; n = 10; break;
    default: return NULL;
    }
    if (count)
        *count = n;
    return table;
}

/* One intro frame (retail 0x00469220 case 1): waypoint
 * advance 0x00468c70, then the logo pos/ang ease toward
 * target in 0x0044df50 (pos diff/8 clamp 2..25, angle
 * ease 0x0044e4c0).  When the path loops (idx back to
 * 0) case 2 advances the cycle 1..3, selecting the
 * next spin-axis path.  Retail then draws the 3D rage
 * logo at that pos/ang; ours draws scaled/rotated text
 * (named deviation, see intro draw). */
void menu_intro_step(Menu *menu)
{
    MenuCamPath path;
    const MenuCamWaypoint *wp;
    int i;
    if (!menu)
        return;
    if (menu->intro_cycle < 1 || menu->intro_cycle > 3)
        menu->intro_cycle = 1;
    wp = menu_intro_waypoints(menu->intro_cycle, NULL);
    if (!wp)
        return;
    memset(&path, 0, sizeof path);
    for (i = 0; i < 3; i++) {
        path.cur_pos[i] = menu->intro_cam_pos[i];
        path.cur_ang[i] = menu->intro_cam_ang[i];
    }
    path.idx = menu->intro_cam_idx;
    menu_cam_path_advance(&path, wp);
    for (i = 0; i < 3; i++) {
        path.cur_pos[i] = menu_text_ease(path.cur_pos[i],
                                         path.tgt_pos[i], 0);
        path.cur_ang[i] = menu_text_ease(path.cur_ang[i],
                                         path.tgt_ang[i], 1);
        menu->intro_cam_pos[i] = path.cur_pos[i];
        menu->intro_cam_ang[i] = path.cur_ang[i];
    }
    menu->intro_cam_idx = path.idx;
    if (path.idx == 0) {
        menu->intro_cycle++;
        if (menu->intro_cycle > 3)
            menu->intro_cycle = 1;
    }
}

/* Loading-page fade quads (retail 0x0046e270, caller
 * loading page 0x004651b0 with cl=0, dl=0x60, stack
 * 0, 0xc0 and the fade alpha): two 640x240 half-screen
 * rects (0,0) and (0,240); each colour byte scales by
 * alpha (ftol truncation) and packs
 * ((a<<8|r)<<8|g)<<8|b; the per-rect gradient flag
 * (entry0 0, entry1 1) swaps which corners take the
 * full colour vs alpha-only (a<<24).  Corner order
 * here: TL, TR, BL, BR (retail vertex order is
 * submission machinery, unmodelled).  The textured
 * submit (0x00414940 queue) is rendering, not here. */
void menu_fade_quads(Menu *menu, double alpha,
                     int r, int g, int b, int a)
{
    unsigned full, alpha_only;
    int q;
    if (!menu)
        return;
    r = (int)((r & 0xff) * alpha);
    g = (int)((g & 0xff) * alpha);
    b = (int)((b & 0xff) * alpha);
    a = (int)((a & 0xff) * alpha);
    full = ((unsigned)a << 24) | ((unsigned)r << 16) |
           ((unsigned)g << 8) | (unsigned)b;
    alpha_only = (unsigned)a << 24;
    for (q = 0; q < 2; q++) {
        /* q=1 is the gradient-flagged rect. */
        menu->fade_quad_colour[q][0] = q ? alpha_only : full;
        menu->fade_quad_colour[q][1] = q ? alpha_only : full;
        menu->fade_quad_colour[q][2] = q ? full : alpha_only;
        menu->fade_quad_colour[q][3] = q ? full : alpha_only;
    }
}

/* Player banner (retail 0x004762a0, caller nethostgo
 * execute 0x004891c0): once only (DAT_00502a40), when
 * the compile gate DAT_004d59b4 is set, prints
 * "PLAYER 1 %s\n" / "PLAYER 2 %s\n" with each present
 * player's craft name (19-byte name table) when the
 * 0x4000000 flag is set.  Ours queues the lines via
 * the ungated text draw; NULL name = player absent.
 * Returns lines queued. */
int menu_player_banner(Menu *menu, const char *player1,
                       const char *player2)
{
    int n = 0;
    if (!menu || menu->player_banner_done)
        return 0;
    menu->player_banner_done = 1;
    if (player1)
        n += menu_text_drawf(menu, "PLAYER 1 %s", player1);
    if (player2)
        n += menu_text_drawf(menu, "PLAYER 2 %s", player2);
    return n;
}
