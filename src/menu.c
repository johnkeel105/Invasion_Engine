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

#include <ctype.h>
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

static char *read_file(const char *path, long *size_out)
{
    FILE *f = fopen(path, "rb");
    long n;
    char *buf;
    if (!f)
        return NULL;
    fseek(f, 0, SEEK_END);
    n = ftell(f);
    fseek(f, 0, SEEK_SET);
    buf = malloc((size_t)n + 1);
    if (!buf) {
        fclose(f);
        return NULL;
    }
    if (n > 0 && fread(buf, 1, (size_t)n, f) != (size_t)n) {
        free(buf);
        fclose(f);
        return NULL;
    }
    fclose(f);
    buf[n] = '\0';
    if (size_out)
        *size_out = n;
    return buf;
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

void menu_reset_options(Menu *menu)
{
    MenuOptions *o = &menu->options;
    o->sound = 1; o->music = 1; o->sound3d = 1;
    o->speech = 1; o->sfx_volume = 8; o->difficulty = 1;
    o->controller = 0; o->detail = 0;
    o->video_fog = 1; o->video_mip = 1;
    o->video_shadows = 1; o->video_sky = 1;
    o->video_filter = 1; o->video_lensflare = 1;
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
        bindings = menu->kb_bindings;
        n = MENU_KB_BINDINGS;
        break;
    case MENU_SCREEN_MOUSE:
        bindings = menu->mouse_bindings;
        n = MENU_PTR_BINDINGS;
        break;
    case MENU_SCREEN_JOYSTICK:
        bindings = menu->joy_bindings;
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
    menu_save_config(menu);
}

/* ---------------- rows ---------------- */

int menu_row_count(const Menu *menu, const LevelList *levels)
{
    (void)levels;
    switch (menu->screen) {
    case MENU_SCREEN_MAIN: return 6;    /* +scoreboard (batch18) */
    case MENU_SCREEN_MODE: return 7;    /* 6 modes + back */
    case MENU_SCREEN_NET: return 5;     /* name/address/host/join/back */
    case MENU_SCREEN_PHASE:
        return scenario_count(menu->mode) + 1;
    case MENU_SCREEN_OPTIONS: return 14;
    case MENU_SCREEN_CONTROLS: return 4;
    case MENU_SCREEN_KEYBOARD: return MENU_KB_BINDINGS + 1;
    case MENU_SCREEN_MOUSE: return MENU_PTR_BINDINGS + 3;
    case MENU_SCREEN_JOYSTICK: return MENU_PTR_BINDINGS + 1;
    case MENU_SCREEN_CONTROLLER: return 4;
    case MENU_SCREEN_VIDEO: return 13;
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
        if (row == 2)
            snprintf(buf, buf_size, "%s",
                     menu_text(menu, MENU_TXT_TEAMPLAY));
        else if (row == 4)
            snprintf(buf, buf_size, "%s",
                     menu_text(menu, MENU_TXT_SCORE));
        else
            snprintf(buf, buf_size, "%s", menu_text(menu,
                row == 0 ? MENU_TXT_START :
                row == 1 ? MENU_TXT_LOAD :
                row == 3 ? MENU_TXT_OPTIONS : MENU_TXT_EXIT));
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
        default: snprintf(buf, buf_size, "%s",
                    menu_text(menu, MENU_TXT_EXIT_MENU)); break;
        }
        break;
    case MENU_SCREEN_MODE: {
        static const int ids[6] = {
            MENU_TXT_CAMPAIGN_ACTION, MENU_TXT_CAMPAIGN_TACTICS,
            MENU_TXT_ARCADE, MENU_TXT_BODYCOUNT,
            MENU_TXT_DEFENCE, MENU_TXT_TEAMPLAY
        };
        if (row < 6)
            snprintf(buf, buf_size, "%s",
                     menu_text(menu, ids[row]));
        else
            snprintf(buf, buf_size, "%s",
                     menu_text(menu, MENU_TXT_EXIT_MENU));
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
        switch (row) {
        case 0: snprintf(buf, buf_size, "%s %s",
                    menu_text(menu, MENU_TXT_SOUND),
                    on_off(menu, o->sound)); break;
        case 1: snprintf(buf, buf_size, "%s %s",
                    menu_text(menu, MENU_TXT_MUSIC),
                    on_off(menu, o->music)); break;
        case 2: snprintf(buf, buf_size, "%s %s",
                    menu_text(menu, MENU_TXT_SOUND3D),
                    on_off(menu, o->sound3d)); break;
        case 3: snprintf(buf, buf_size, "SPEECH %s",
                    on_off(menu, o->speech)); break;
        case 4: snprintf(buf, buf_size, "%s %d",
                    menu_text(menu, MENU_TXT_SFX_VOL),
                    o->sfx_volume); break;
        case 5: snprintf(buf, buf_size, "%s %s",
                    menu_text(menu, MENU_TXT_DIFFICULTY),
                    menu_text(menu, MENU_TXT_EASY +
                              o->difficulty)); break;
        case 6: snprintf(buf, buf_size, "%s %s",
                    menu_text(menu, MENU_TXT_CONTROLLER),
                    menu_text(menu, MENU_TXT_KEYBOARD +
                              o->controller)); break;
        case 7: snprintf(buf, buf_size, "%s %s",
                    menu_text(menu, MENU_TXT_DETAIL),
                    menu_text(menu, o->detail ? MENU_TXT_HIGH
                                              : MENU_TXT_NORMAL));
            break;
        case 8: snprintf(buf, buf_size, "%s",
                    menu_text(menu, MENU_TXT_CONTROLS)); break;
        case 9: snprintf(buf, buf_size, "%s",
                    menu_text(menu, MENU_TXT_VIDEO)); break;
        case 10: snprintf(buf, buf_size, "%s",
                    menu_text(menu, MENU_TXT_CPU_TYPE)); break;
        case 11: snprintf(buf, buf_size, "%s",
                    menu_text(menu, MENU_TXT_PRESENTS)); break;
        case 12: snprintf(buf, buf_size, "%s",
                    menu_text(menu, MENU_TXT_RESET)); break;
        default: snprintf(buf, buf_size, "%s",
                    menu_text(menu, MENU_TXT_EXIT_MENU)); break;
        }
        break;
    case MENU_SCREEN_CONTROLS:
        /* Hub idx4 (0x004629d0): player / controller type
         * / configure / exit, binding preview below. */
        switch (row) {
        case 0: snprintf(buf, buf_size, "%s 1",
                    menu_text(menu, 80)); break;
        case 1: snprintf(buf, buf_size, "%s %s 1",
                    menu_text(menu, MENU_TXT_CONTROLLER),
                    menu_text(menu, MENU_TXT_KEYBOARD +
                              o->controller)); break;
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
                    ? menu->kb_bindings
                    : menu->screen == MENU_SCREEN_MOUSE
                          ? menu->mouse_bindings
                          : menu->joy_bindings;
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
                     on_off(menu, row == n ? o->flip_x
                                           : o->flip_y));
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
        int w, h;
        menu_resolution(o->resolution, &w, &h);
        switch (row) {
        case 0: snprintf(buf, buf_size, "RESOLUTION %dX%d",
                    w, h); break;
        case 1: snprintf(buf, buf_size, "FULLSCREEN %s",
                    on_off(menu, o->fullscreen)); break;
        case 2: snprintf(buf, buf_size, "%s %s",
                    menu_text(menu, MENU_TXT_DETAIL),
                    menu_text(menu, o->detail
                                 ? MENU_TXT_HIGH
                                 : MENU_TXT_NORMAL)); break;
        case 3: snprintf(buf, buf_size, "%s %s",
                    menu_text(menu, MENU_TXT_FOG),
                    on_off(menu, o->video_fog)); break;
        case 4: snprintf(buf, buf_size, "%s %s",
                    menu_text(menu, MENU_TXT_MIP),
                    on_off(menu, o->video_mip)); break;
        case 5: snprintf(buf, buf_size, "%s %s",
                    menu_text(menu, MENU_TXT_SHADOWS),
                    on_off(menu, o->video_shadows)); break;
        case 6: snprintf(buf, buf_size, "%s %s",
                    menu_text(menu, MENU_TXT_SKY),
                    on_off(menu, o->video_sky)); break;
        case 7: snprintf(buf, buf_size, "%s %s",
                    menu_text(menu,
                        o->video_filter == 2
                            ? MENU_TXT_TRILINEAR
                            : MENU_TXT_BILINEAR),
                    o->video_filter
                        ? on_off(menu, 1)
                        : menu_text(menu, MENU_TXT_NONE));
            break;
        case 8: snprintf(buf, buf_size, "%s %s",
                    menu_text(menu, MENU_TXT_LENSFLARE),
                    on_off(menu, o->video_lensflare)); break;
        case 9: case 10: case 11:
            snprintf(buf, buf_size, "%s %d",
                     menu_text(menu, MENU_TXT_RED + row - 9),
                     o->gamma_rgb[row - 9] * 10);
            break;
        default: snprintf(buf, buf_size, "%s",
                    menu_text(menu, MENU_TXT_EXIT_MENU));
            break;
        }
        break;
    }
    case MENU_SCREEN_SCOREBOARD:
        if (row < menu->n_high_scores)
            snprintf(buf, buf_size, "%d %s %ld", row + 1,
                     menu->high_scores[row].name,
                     menu->high_scores[row].score);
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
        static const int minutes[18] = {
            5, 10, 15, 20, 25, 30, 35, 40, 45, 50, 55,
            60, 70, 80, 90, 100, 110, 120
        };
        static const char *const craft[20] = {
            "helicopter", "cobra", "vtol", "plfight",
            "tank2", "tank2", "tank2", "tank2",
            "hfighter-human", "lbomber-human", "tank1",
            "tank2", "tank2", "tank2", "tank2", "tank2",
            "lfighter2-human", "lfighter3-human",
            "hfighter2-human", "tank2"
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
                     minutes[menu->create_time]);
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
        } else if (row == 2) goto_screen(menu, MENU_SCREEN_NET);
        else if (row == 3) goto_screen(menu, MENU_SCREEN_OPTIONS);
        else if (row == 4)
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
        } else
            goto_screen(menu, MENU_SCREEN_MAIN);
        break;
    case MENU_SCREEN_MODE:
        if (row < 6) {
            menu->mode = row;
            if (row >= 3) {
                /* Bodycount/defence/teamplay go through
                 * the create-game page (batch 22, retail
                 * 0x00455930 / 0x004572a0). */
                menu->create_type = row - 3;
                goto_screen(menu, MENU_SCREEN_CREATE);
            } else
                goto_screen(menu, MENU_SCREEN_PHASE);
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
        if (row == 8)
            goto_screen(menu, MENU_SCREEN_CONTROLS);
        else if (row == 9)
            goto_screen(menu, MENU_SCREEN_VIDEO);
        else if (row == 10)
            goto_screen(menu, MENU_SCREEN_SYSTEM);
        else if (row == 11) {
            menu->intro_frame = 0;
            goto_screen(menu, MENU_SCREEN_INTRO);
        } else if (row == 12) {
            menu_reset_options(menu);
            menu_save_config(menu);
            return MENU_ACTION_OPTIONS_CHANGED;
        } else if (row == 13)
            goto_screen(menu, menu->in_game
                              ? MENU_SCREEN_PAUSE
                              : MENU_SCREEN_MAIN);
        else
            return menu_key(menu, levels, MENU_KEY_RIGHT);
        break;
    case MENU_SCREEN_CONTROLS:
        if (row == 1)
            return menu_key(menu, levels, MENU_KEY_RIGHT);
        else if (row == 2)
            /* Configure goes to the page for the chosen
             * controller type (retail hub behaviour). */
            goto_screen(menu,
                        menu->options.controller == 0
                            ? MENU_SCREEN_KEYBOARD
                        : menu->options.controller == 2
                            ? MENU_SCREEN_MOUSE
                            : MENU_SCREEN_CONTROLLER);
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
        if (row == 12)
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
    if (menu->screen == MENU_SCREEN_CONTROLS) {
        if (menu->selection == 1)
            o->controller = (o->controller + dir + 3) % 3;
        else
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
        if (menu->selection == MENU_PTR_BINDINGS)
            o->flip_x = !o->flip_x;
        else if (menu->selection == MENU_PTR_BINDINGS + 1)
            o->flip_y = !o->flip_y;
        else
            return MENU_ACTION_NONE;
        menu_save_config(menu);
        return MENU_ACTION_OPTIONS_CHANGED;
    }
    if (menu->screen == MENU_SCREEN_VIDEO) {
        switch (menu->selection) {
        case 0:
            o->resolution = (o->resolution + dir +
                             menu_resolution_count()) %
                            menu_resolution_count();
            break;
        case 1: o->fullscreen = !o->fullscreen; break;
        case 2: o->detail = !o->detail; break;
        case 3: o->video_fog = !o->video_fog; break;
        case 4: o->video_mip = !o->video_mip; break;
        case 5: o->video_shadows = !o->video_shadows; break;
        case 6: o->video_sky = !o->video_sky; break;
        case 7:
            o->video_filter = (o->video_filter + dir + 3) % 3;
            break;
        case 8: o->video_lensflare = !o->video_lensflare;
            break;
        case 9: case 10: case 11: {
            int *g = &o->gamma_rgb[menu->selection - 9];
            *g += dir;
            if (*g < -10) *g = -10;
            if (*g > 10) *g = 10;
            break;
        }
        default: return MENU_ACTION_NONE;
        }
        menu_save_config(menu);
        return MENU_ACTION_OPTIONS_CHANGED;
    }
    switch (menu->selection) {
    case 0: o->sound = !o->sound; break;
    case 1: o->music = !o->music; break;
    case 2: o->sound3d = !o->sound3d; break;
    case 3: o->speech = !o->speech; break;
    case 4:
        o->sfx_volume += dir;
        if (o->sfx_volume < 0) o->sfx_volume = 0;
        if (o->sfx_volume > 10) o->sfx_volume = 10;
        break;
    case 5:
        o->difficulty = (o->difficulty + dir + 3) % 3;
        break;
    case 6:
        o->controller = (o->controller + dir + 3) % 3;
        break;
    case 7: o->detail = !o->detail; break;
    default: return MENU_ACTION_NONE;
    }
    menu_save_config(menu);
    return MENU_ACTION_OPTIONS_CHANGED;
}

MenuAction menu_key(Menu *menu, const LevelList *levels,
                    MenuKey key)
{
    if (menu->screen == MENU_SCREEN_INTRO) {
        /* Retail intro: any input skips (0x00469220). */
        goto_screen(menu, MENU_SCREEN_OPTIONS);
        return MENU_ACTION_NONE;
    }
    int rows = menu_row_count(menu, levels);
    if (rows <= 0)
        return MENU_ACTION_NONE;
    switch (key) {
    case MENU_KEY_UP:
        menu->selection = (menu->selection + rows - 1) % rows;
        break;
    case MENU_KEY_DOWN:
        menu->selection = (menu->selection + 1) % rows;
        break;
    case MENU_KEY_LEFT:
    case MENU_KEY_RIGHT:
        if (menu->screen == MENU_SCREEN_OPTIONS ||
            menu->screen == MENU_SCREEN_CONTROLS ||
            menu->screen == MENU_SCREEN_CONTROLLER ||
            menu->screen == MENU_SCREEN_MOUSE ||
            menu->screen == MENU_SCREEN_CREATE ||
            menu->screen == MENU_SCREEN_VIDEO)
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
        case MENU_SCREEN_INTRO:
        case MENU_SCREEN_SYSTEM:
            goto_screen(menu, MENU_SCREEN_OPTIONS);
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

MenuAction menu_click(Menu *menu, const LevelList *levels,
                      int x, int y, int activate_row)
{
    int rows = menu_row_count(menu, levels);
    int row, row_y, row_h;
    (void)x;
    row_geometry(menu, &row_y, &row_h);
    if (y < row_y)
        return MENU_ACTION_NONE;
    row = (y - row_y) / row_h;
    if (row < 0 || row >= rows)
        return MENU_ACTION_NONE;
    menu->selection = row;
    if (activate_row)
        return activate(menu, levels);
    return MENU_ACTION_NONE;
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
    fprintf(f, "incoming-cleanroom-config 1\n"
               "sound %d\nmusic %d\nsound3d %d\nspeech %d\n"
               "sfx_volume %d\ndifficulty %d\ncontroller %d\n"
               "detail %d\nunlocked %d\ntotal_score %ld\n",
            o->sound, o->music, o->sound3d, o->speech,
            o->sfx_volume, o->difficulty, o->controller,
            o->detail, menu->unlocked, menu->total_score);
    fprintf(f, "player_name %s\nnet_address %s\nnet_port %d\n",
            menu->player_name, menu->net_address,
            menu->net_port);
    fprintf(f, "video_fog %d\nvideo_mip %d\n"
               "video_shadows %d\nvideo_sky %d\n"
               "video_filter %d\nvideo_lensflare %d\n"
               "resolution %d\nfullscreen %d\n"
               "gamma_r %d\ngamma_g %d\ngamma_b %d\n"
               "sensitivity %d\nflip_x %d\nflip_y %d\n"
               "force_strength %d\ntotal_frames %ld\n",
            o->video_fog, o->video_mip, o->video_shadows,
            o->video_sky, o->video_filter,
            o->video_lensflare, o->resolution,
            o->fullscreen, o->gamma_rgb[0],
            o->gamma_rgb[1], o->gamma_rgb[2],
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
        fprintf(f, "\n");
    }
    {
        int i;
        for (i = 0; i < menu->n_high_scores; i++)
            fprintf(f, "highscore %ld %s\n",
                    menu->high_scores[i].score,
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
            menu->options.sfx_volume =
                value < 0 ? 0 : value > 10 ? 10 : (int)value;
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
        else if (!strcmp(key, "video_filter"))
            menu->options.video_filter =
                value < 0 ? 0 : value > 2 ? 2 : (int)value;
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
            menu->options.gamma_rgb[key[6] - 'r' == 0 ? 0
                                    : key[6] == 'g' ? 1 : 2] =
                value < -10 ? -10 : value > 10 ? 10 : (int)value;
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
        else if (!strcmp(key, "kb_bindings") ||
                 !strcmp(key, "mouse_bindings") ||
                 !strcmp(key, "joy_bindings")) {
            int *bind = key[0] == 'k' ? menu->kb_bindings
                        : key[0] == 'm' ? menu->mouse_bindings
                                        : menu->joy_bindings;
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
            sscanf(line, "%*s %*d %15s", name);
            menu_highscore_insert(menu, name, value);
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
    const RenderImage *font;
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

static void draw_wrapped(MenuDraw *d, int x, int y, int max_w,
                         const char *s, int r, int g, int b)
{
    /* Word wrap at max_w pixels; '\n' breaks, '@' breaks
     * (briefing header marker). */
    char line[256];
    int linelen = 0;
    const char *p = s;
    line[0] = '\0';
    while (*p) {
        char word[64];
        int wl = 0;
        while (*p == ' ' || *p == '\t' || *p == '\r')
            p++;
        if (*p == '\n' || *p == '@') {
            draw_text(d, x, y, line, r, g, b);
            y += 22;
            linelen = 0;
            line[0] = '\0';
            p++;
            if (y > d->out->h - 90)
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
            text_width(d->font, line, -1) +
                text_width(d->font, word, -1) + 8 > max_w) {
            draw_text(d, x, y, line, r, g, b);
            y += 22;
            linelen = 0;
            line[0] = '\0';
            if (y > d->out->h - 90)
                return;
        }
        if (linelen > 0)
            strcat(line, " ");
        strcat(line, word);
        linelen = (int)strlen(line);
    }
    if (linelen > 0)
        draw_text(d, x, y, line, r, g, b);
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

/* Row geometry: dense pages (video/keyboard/options)
 * start higher with tighter rows so every row fits
 * 480px.  Layout inference. */
static void row_geometry(const Menu *menu, int *y, int *h)
{
    switch (menu->screen) {
    case MENU_SCREEN_OPTIONS:
    case MENU_SCREEN_VIDEO:
        *y = 142; *h = 23;
        break;
    case MENU_SCREEN_KEYBOARD:
    case MENU_SCREEN_MOUSE:
    case MENU_SCREEN_SCOREBOARD:
        *y = 144; *h = 25;
        break;
    default:
        *y = MENU_ROW_Y; *h = MENU_ROW_H;
        break;
    }
}

int menu_render(Menu *menu, const LevelList *levels,
                const RenderImage *backdrop,
                RenderImage *out, MenuRenderStats *stats)
{
    MenuDraw d;
    RenderImage font_img, logo_img;
    char path[1024];
    int x, y, rows, i;
    memset(&font_img, 0, sizeof font_img);
    memset(&logo_img, 0, sizeof logo_img);
    if (stats)
        memset(stats, 0, sizeof *stats);
    menu->session_frames++;
    menu->total_frames++;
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

    draw_centred(&d, backdrop ? 40 : 120,
                 screen_title(menu), 64, 255, 0);

    if (menu->screen == MENU_SCREEN_BRIEFING) {
        if (menu->brief_title)
            draw_centred(&d, backdrop ? 68 : 144, menu->brief_title,
                         255, 255, 0);
        if (menu->brief_body)
            draw_wrapped(&d, 60, backdrop ? 96 : 172,
                         out->w - 120,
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
        draw_centred(&d, 150, "RAGE SOFTWARE", 255, 255, 0);
        draw_centred(&d, 178,
                     menu_text(menu, MENU_TXT_PRESENTS),
                     200, 255, 200);
        draw_centred(&d, 206, "INCOMING", 64, 255, 0);
        for (ci = 0; ci < 9; ci++)
            draw_centred(&d, 238 + ci * 19,
                         menu_text(menu, credits[ci]),
                         160, 220, 160);
    } else if (menu->screen == MENU_SCREEN_SYSTEM) {
        /* System-info page idx36 (0x004614a0): retail
         * shows CPU/MHz/video memory/caches/time from the
         * CPU-id cluster; we have no such probe, so values
         * are the live display/config state or "-"
         * (inference). */
        char buf[160];
        int w, h, ly = 150;
        menu_resolution(menu->options.resolution, &w, &h);
        snprintf(buf, sizeof buf, "%s -",
                 menu_text(menu, MENU_TXT_CPU_TYPE));
        draw_centred(&d, ly, buf, 200, 255, 200); ly += 26;
        snprintf(buf, sizeof buf, "%s -",
                 menu_text(menu, MENU_TXT_CPU_SPEED));
        draw_centred(&d, ly, buf, 200, 255, 200); ly += 26;
        snprintf(buf, sizeof buf, "%s -",
                 menu_text(menu, 187));
        draw_centred(&d, ly, buf, 200, 255, 200); ly += 26;
        snprintf(buf, sizeof buf, "%s -",
                 menu_text(menu, MENU_TXT_MEMORY));
        draw_centred(&d, ly, buf, 200, 255, 200); ly += 26;
        (void)w; (void)h;
        snprintf(buf, sizeof buf, "%s %ld:%02ld:%02ld",
                 menu_text(menu, 195),
                 menu->total_frames / 108000,
                 menu->total_frames / 1800 % 60,
                 menu->total_frames / 30 % 60);
        draw_centred(&d, ly, buf, 200, 255, 200); ly += 26;
        snprintf(buf, sizeof buf, "%s %ld:%02ld:%02ld",
                 menu_text(menu, 196),
                 menu->session_frames / 108000,
                 menu->session_frames / 1800 % 60,
                 menu->session_frames / 30 % 60);
        draw_centred(&d, ly, buf, 200, 255, 200);
    } else if (menu->screen == MENU_SCREEN_HIGHSCORE) {
        char buf[160];
        snprintf(buf, sizeof buf, "%s %ld",
                 menu_text(menu, MENU_TXT_SCORE),
                 menu->pending_highscore);
        draw_centred(&d, 170, buf, 255, 255, 0);
    } else if (menu->screen == MENU_SCREEN_DEBRIEF) {
        char buf[160];
        draw_centred(&d, 124,
                     menu_text(menu, menu->last_won
                                     ? MENU_TXT_VICTORY
                                     : MENU_TXT_DEFEAT),
                     menu->last_won ? 64 : 255,
                     menu->last_won ? 255 : 64, 0);
        snprintf(buf, sizeof buf, "%s %ld",
                 menu_text(menu, MENU_TXT_SCENARIO_SCORE),
                 menu->last_score);
        draw_centred(&d, 152, buf, 255, 255, 0);
        snprintf(buf, sizeof buf, "%s %ld",
                 menu_text(menu, MENU_TXT_TOTAL_SCORE),
                 menu->total_score);
        draw_centred(&d, 178, buf, 255, 255, 0);
    }

    rows = menu_row_count(menu, levels);
    {
        int row_y, row_h;
        row_geometry(menu, &row_y, &row_h);
        if (menu->screen == MENU_SCREEN_BRIEFING ||
            menu->screen == MENU_SCREEN_DEBRIEF ||
            menu->screen == MENU_SCREEN_INTRO ||
            menu->screen == MENU_SCREEN_SYSTEM ||
            menu->screen == MENU_SCREEN_HIGHSCORE)
            row_y = out->h - 70;
        for (i = 0; i < rows; i++) {
            char label[160];
            int yy = row_y + i * row_h;
            menu_row_label(menu, levels, i, label,
                           sizeof label);
            if (i == menu->selection) {
                int w = text_width(d.font, label, -1);
                int bx = (out->w - w) / 2 - 14;
                int j;
                for (j = 0; j < w + 28; j++) {
                    px(&d, bx + j, yy - 3, 0, 120, 0);
                    px(&d, bx + j, yy + 21, 0, 120, 0);
                }
                draw_centred(&d, yy, label, 255, 255, 0);
            } else {
                draw_centred(&d, yy, label, 0, 220, 0);
            }
            if (stats)
                stats->rows_drawn++;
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

int menu_highscore_insert(Menu *menu, const char *name,
                          long score)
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
