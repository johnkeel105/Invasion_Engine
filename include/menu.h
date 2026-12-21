/* menu.h — menu/ui shell (batch 12, docs/MENU.md).
 *
 * Retail evidence: menu strings are loaded from
 * asc/language/<lang>menu.txt by 0x0044a9d0 (226 '#'-separated
 * entries into a pointer table); high-score tables are seeded
 * by 0x0044a030; options/progress persist in save\incoming.cfg
 * as 21 raw memory blocks (10980 bytes, table at 0x004c1bc0,
 * load 0x0046ed10 / 0x0046eb90, write-on-exit 0x00464110);
 * the phasestart snapshot save\store.lev is a raw global-state
 * dump (530980 bytes, 0x00487770/0x00487b30) and save\fileN.sav
 * slots are the same dump with a 12-byte header.  Raw dumps
 * contain pointers and are not portable, so our config and
 * snapshot files are own-format text — a named deviation.
 * Module name is ours. */
#ifndef MENU_H
#define MENU_H

#include "level.h"
#include "render.h"

#ifdef __cplusplus
extern "C" {
#endif

/* menu.txt indices (verified against the shipped file). */
enum {
    MENU_TXT_MAIN = 0, MENU_TXT_OPTIONS = 1, MENU_TXT_EXIT = 2,
    MENU_TXT_CONTROLS = 3, MENU_TXT_AUDIO = 4, MENU_TXT_VIDEO = 5,
    MENU_TXT_MUSIC = 6, MENU_TXT_SFX_VOL = 7,
    MENU_TXT_DETAIL = 8, MENU_TXT_CONTROLLER = 9,
    MENU_TXT_OFF = 10, MENU_TXT_ON = 11,
    MENU_TXT_KEYBOARD = 12, MENU_TXT_JOYSTICK = 13,
    MENU_TXT_MOUSE = 14, MENU_TXT_START = 15,
    MENU_TXT_LOAD = 16, MENU_TXT_CONFIRM_EXIT = 17,
    MENU_TXT_CANCEL_EXIT = 18, MENU_TXT_EXIT_MENU = 19,
    MENU_TXT_NORMAL = 20, MENU_TXT_HIGH = 21,
    MENU_TXT_SCORE = 23, MENU_TXT_SCENARIO = 27,
    MENU_TXT_TOTAL_SCORE = 28, MENU_TXT_SAVE = 48,
    MENU_TXT_EXIT_GAME = 49, MENU_TXT_CONTINUE = 50,
    MENU_TXT_OBJECTIVE = 53, MENU_TXT_GAME_OVER = 54,
    MENU_TXT_SCENARIO_SCORE = 55, MENU_TXT_RESET_OPTIONS = 57,
    MENU_TXT_BRIEFING = 62, MENU_TXT_MISSION = 63,
    MENU_TXT_DEBRIEFING = 64, MENU_TXT_YES = 69,
    MENU_TXT_NO = 70, MENU_TXT_EXIT_Q = 72,
    MENU_TXT_PHASE = 76, MENU_TXT_ARCADE = 90,
    MENU_TXT_BODYCOUNT = 94, MENU_TXT_DEFENCE = 95,
    MENU_TXT_TEAMPLAY = 96, MENU_TXT_AFRICA = 98,
    MENU_TXT_CAMPAIGN_ACTION = 108,
    MENU_TXT_CAMPAIGN_TACTICS = 109,
    MENU_TXT_VICTORY = 110, MENU_TXT_DEFEAT = 111,
    MENU_TXT_FOG = 143, MENU_TXT_SOUND = 149,
    MENU_TXT_SOUND3D = 150, MENU_TXT_DIFFICULTY = 215,
    MENU_TXT_ENTER_NAME = 35, MENU_TXT_CONFIGURE = 36,
    MENU_TXT_FIRE1 = 37, MENU_TXT_FIRE2 = 38,
    MENU_TXT_SENSITIVITY = 51, MENU_TXT_RESET = 57,
    MENU_TXT_RED = 58, MENU_TXT_GREEN = 59, MENU_TXT_BLUE = 60,
    MENU_TXT_KEY_IN_USE = 67, MENU_TXT_PRESENTS = 47,
    MENU_TXT_MIP = 144, MENU_TXT_SHADOWS = 145,
    MENU_TXT_SKY = 146, MENU_TXT_BILINEAR = 147,
    MENU_TXT_TRILINEAR = 148, MENU_TXT_LENSFLARE = 151,
    MENU_TXT_NONE = 152, MENU_TXT_FLIP_X = 184,
    MENU_TXT_FLIP_Y = 185, MENU_TXT_CPU_TYPE = 186,
    MENU_TXT_CPU_SPEED = 189, MENU_TXT_MEMORY = 190,
    MENU_TXT_FRAME_SCALING = 194,
    MENU_TXT_EASY = 216, MENU_TXT_MEDIUM = 217,
    MENU_TXT_HARD = 218
};

typedef enum {
    MENU_SCREEN_MAIN = 0,
    MENU_SCREEN_MODE,        /* campaign action/tactics/arcade */
    MENU_SCREEN_PHASE,       /* scenario/phase select */
    MENU_SCREEN_OPTIONS,
    MENU_SCREEN_CONTROLS,
    MENU_SCREEN_LOAD,
    MENU_SCREEN_SAVE,
    MENU_SCREEN_BRIEFING,
    MENU_SCREEN_PAUSE,
    MENU_SCREEN_CONFIRM_EXIT,
    MENU_SCREEN_DEBRIEF,
    MENU_SCREEN_NET,     /* batch 16 host/join/name */
    /* Batch 18 page screens (retail dispatch table
     * 0x004c1c80 page indices in docs/UNKNOWN.md). */
    MENU_SCREEN_KEYBOARD,   /* idx11 keyboard rebind */
    MENU_SCREEN_MOUSE,      /* idx38 mouse rebind + flip */
    MENU_SCREEN_JOYSTICK,   /* idx39 joystick rebind */
    MENU_SCREEN_CONTROLLER, /* idx10 sensitivity */
    MENU_SCREEN_VIDEO,      /* idx6 video options */
    MENU_SCREEN_SCOREBOARD, /* idx32 scoreboard */
    MENU_SCREEN_HIGHSCORE,  /* idx9 high-score entry */
    MENU_SCREEN_INTRO,      /* idx13 intro/attract */
    MENU_SCREEN_SYSTEM,     /* idx36 system info */
    MENU_SCREEN_CREATE      /* batch 22: create-game page
                               0x00455930 / 0x004572a0 */
} MenuScreen;

typedef enum {
    MENU_KEY_UP = 0, MENU_KEY_DOWN, MENU_KEY_LEFT,
    MENU_KEY_RIGHT, MENU_KEY_ENTER, MENU_KEY_BACK
} MenuKey;

typedef enum {
    MENU_ACTION_NONE = 0,
    MENU_ACTION_START_LEVEL,  /* menu->pending_level valid */
    MENU_ACTION_RESUME,
    MENU_ACTION_QUIT,
    MENU_ACTION_SAVE_SLOT,    /* menu->pending_slot valid */
    MENU_ACTION_LOAD_SLOT,
    MENU_ACTION_OPTIONS_CHANGED,
    MENU_ACTION_NET_HOST, /* pending_level = teamplay */
    MENU_ACTION_NET_JOIN
} MenuAction;

/* Options that map onto real gates (sound engine switches
 * -nosound/-nocd/-no3dsound, speech gate 0x004ba7c8).
 * difficulty/detail/controller are stored and shown; no
 * gameplay effect is evidenced yet (labelled in docs). */
typedef struct {
    int sound;          /* master sfx */
    int music;
    int sound3d;
    int speech;
    int sfx_volume;     /* 0..10 */
    int difficulty;     /* 0 easy 1 medium 2 hard */
    int controller;     /* 0 keyboard 1 joystick 2 mouse */
    int detail;         /* 0 normal 1 high */
    /* Batch 18 video page (idx6, 0x00461f40: 14 rows +
     * 3 sliders; slider labels red/green/blue 58-60 are
     * inference from menu.txt adjacency).  Toggles map
     * onto RenderSettings in the app; resolution/
     * fullscreen are platform rows (inference — retail
     * DirectDraw mode list not read). */
    int video_fog, video_mip, video_shadows, video_sky;
    int video_filter;   /* 0 none 1 bilinear 2 trilinear */
    int video_lensflare;
    int resolution;     /* index into menu_resolution() */
    int fullscreen;
    int gamma_rgb[3];   /* -10..10, shown -100..100% (retail
                           range -250..250 step 10) */
    int force_strength; /* 0..10, shown % (retail 0..10000) */
    /* Batch 18 controller page (idx10, 0x00467980) +
     * mouse flip rows (idx38 page, labels 184/185). */
    int sensitivity;    /* 0..10 */
    int flip_x, flip_y;
} MenuOptions;

/* Binding rows.  Keyboard page idx11 (0x004687f0, rows
 * drawn by 0x004685f0) has 10 rows, menu.txt labels
 * 37,38,41,42,39,40,43,44,45,46 in that order; mouse
 * page idx38 (0x00467120, rows 0x00466b10) and joystick
 * page idx39 (0x00467f60, rows 0x00467750) have 6 rows,
 * labels 37,38,43,44,45,46.  Binding values are platform
 * scancodes (SDL values in the app; retail used
 * DirectInput codes, mouse values >= 0x100 there).
 * Mouse bindings >= 256 mean mouse button (value-255);
 * joystick bindings are button indices. */
#define MENU_KB_BINDINGS 10
#define MENU_PTR_BINDINGS 6
enum {
    MENU_BIND_FIRE1 = 0, MENU_BIND_FIRE2, MENU_BIND_LEFT,
    MENU_BIND_RIGHT, MENU_BIND_UP, MENU_BIND_DOWN,
    MENU_BIND_FORWARD, MENU_BIND_REVERSE,
    MENU_BIND_ROT_LEFT, MENU_BIND_ROT_RIGHT
};

#define MENU_MAX_TEXT 260
#define MENU_SAVE_SLOTS 10
#define MENU_HIGH_SCORES 9   /* retail 9-entry tables */

/* One scoreboard/high-score row (retail score entries are
 * 0x24 bytes built by 0x00469900 and sorted descending;
 * high-score insert 0x0046a250 keeps 9 rows). */
typedef struct {
    char name[16];
    long score;
    int team;
} MenuScoreEntry;

/* Menu text item (retail 0x0044d6a0 item struct): text at
 * x,y with current/target RGBA faded per frame by
 * 0x0044d120 / list fade 0x004657a0.  align: 0 left,
 * 1 centre, 2 right (flag mapping inference). */
typedef struct {
    const char *text;
    int x, y;
    unsigned char cur[4];    /* RGBA */
    unsigned char target[4]; /* RGBA */
    int align;
    int flags;
} MenuTextItem;

/* Text-field editor (retail 0x0046c440): modes filter
 * input (0 alpha, 1 digit, 2 printable, 3 alnum+space;
 * retail modes 4/5 not separated by evidence, treated as
 * printable/alnum+space here — inference). */
typedef struct {
    char buf[64];
    int cursor;
    int maxlen;
    int mode;
} MenuTextEdit;
enum {
    MENU_EDIT_BACKSPACE = -1, MENU_EDIT_DELETE = -2,
    MENU_EDIT_HOME = -3, MENU_EDIT_END = -4,
    MENU_EDIT_LEFT = -5, MENU_EDIT_RIGHT = -6
};

typedef struct {
    char *text[MENU_MAX_TEXT];   /* menu.txt entries, owned */
    int ntext;
    MenuScreen screen;
    MenuScreen return_screen;    /* for confirm-exit */
    int selection;
    int mode;                    /* 0 action 1 tactics 2 arcade
                                    3 bodycount 4 defence */
    int pending_level;
    int pending_slot;
    int in_game;                 /* pause/debrief context */
    int last_level;              /* level just played */
    int last_won;
    long last_score;
    MenuOptions options;
    int unlocked;      /* highest campaign scenario index
                          (0..9) reachable; progress state */
    long total_score;
    /* High-score table (retail 9 rows, insert 0x0046a250)
     * and the name entered for the current player. */
    MenuScoreEntry high_scores[MENU_HIGH_SCORES];
    int n_high_scores;
    char player_name[16];
    char net_address[64];  /* host address for join */
    int net_port;
    MenuTextEdit edit;     /* active text field (net) */
    int editing;           /* 0 none, 1 name, 2 address */
    /* Batch 18 bindings + capture state.  capturing is
     * the row awaiting a key/button, -1 = none; the app
     * feeds raw codes to menu_capture(). */
    int kb_bindings[MENU_KB_BINDINGS];
    int mouse_bindings[MENU_PTR_BINDINGS];
    int joy_bindings[MENU_PTR_BINDINGS];
    int capturing;
    long pending_highscore; /* score awaiting name entry */
    int intro_frame;        /* intro page state counter */
    /* Screen transition (batch 19: begin 0x0046d8d0,
     * update 0x0046d940).  Retail fades text items out,
     * swaps page at the midpoint via the dispatch table,
     * fades back.  Ours swaps immediately in goto_screen
     * and fades a dark overlay over the new screen
     * (named deviation; flow timing unchanged). */
    int transition_active;
    int transition_timer;   /* frames since begin */
    MenuScreen transition_from;
    /* Create-game page state (batch 22, retail
     * 0x00455930 two-local / 0x004572a0 network):
     * game type 0 bodycount 1 defence 2 teamplay
     * (DAT_004d6994 & 3), time-limit index 0..17 into
     * the 0x004c2ec8 minute table, craft index
     * (DAT_004d6960, count DAT_004d6984), phase 0..5
     * (DAT_004d6988).  Craft availability matrix
     * indexing is unresolved, so all craft are
     * selectable (named deviation). */
    int create_type, create_time, create_craft;
    int create_phase;
    long session_frames;    /* system-info session time */
    long total_frames;      /* persisted total time */
    /* Briefing sections from asc/language/s_*.txt ('#'
     * separated: title, header, objective, body, ...). */
    char *brief_title;
    char *brief_body;            /* joined sections, owned */
    /* Save-slot census for load/save screens. */
    int slot_level[MENU_SAVE_SLOTS];  /* -1 = empty */
    long slot_score[MENU_SAVE_SLOTS];
    char save_dir[512];
    char app_root[512];
} Menu;

/* Load menu.txt, options/progress and slot census.
 * save_dir may be NULL (no persistence).  Returns 1 on
 * success (menu text loaded). */
int menu_init(Menu *menu, const char *app_root,
              const char *save_dir);
void menu_free(Menu *menu);
const char *menu_text(const Menu *menu, int index);

/* Number of selectable rows on the current screen and the
 * label of row i (into buf). */
int menu_row_count(const Menu *menu, const LevelList *levels);
void menu_row_label(const Menu *menu, const LevelList *levels,
                    int row, char *buf, size_t buf_size);

/* Feed one key.  Returns an action for the app to perform. */
MenuAction menu_key(Menu *menu, const LevelList *levels,
                    MenuKey key);
/* Mouse: select row at pixel y (rows start MENU_ROW_Y,
 * MENU_ROW_H apart in a 640x480 frame), optionally activate. */
MenuAction menu_click(Menu *menu, const LevelList *levels,
                      int x, int y, int activate);
/* Feed typed text (printable char or MENU_EDIT_*) to the
 * active net name/address field; returns 1 if consumed. */
int menu_text_input(Menu *menu, int key);
/* Feed a raw captured code (scancode / mouse value /
 * joystick button, by current screen) to the rebind
 * page.  Applies retail dedupe/swap (0x00468c30),
 * persists, returns 1 if consumed.  Escape code 41
 * (SDL) cancels capture instead of binding. */
int menu_capture(Menu *menu, int code);
/* Human name for a binding value on a screen. */
void menu_binding_name(const Menu *menu, MenuScreen screen,
                       int value, char *buf, size_t buf_size);
/* Resolution table for the video page. */
int menu_resolution_count(void);
void menu_resolution(int index, int *w, int *h);
/* Reset options + bindings to defaults (menu.txt 57/68;
 * retail reset flow inference). */
void menu_reset_options(Menu *menu);

/* Campaign scenario index (0..9) -> level id for a mode,
 * or -1.  Modes from levels.txt groups: 600 action,
 * 500 tactics, 400 arcade, 100 bodycount, 200 defence;
 * scenario names menu.txt 98..107. */
int menu_level_for(int mode, int scenario);
const char *menu_scenario_name(const Menu *menu, int scenario);

/* Load briefing text for a level id (s_*.txt mapping is
 * inference; scenario_text from levels.txt wins when it is
 * not the generic placeholder). */
int menu_load_briefing(Menu *menu, const LevelEntry *entry);

/* Phase complete/fail flow: record result, unlock next
 * scenario on victory, show debrief screen. */
void menu_mission_end(Menu *menu, int level, int won,
                      long score);
void menu_show_pause(Menu *menu);
void menu_show_main(Menu *menu);

/* Persistence (own text format — deviation, see header). */
int menu_save_config(const Menu *menu);
int menu_load_config(Menu *menu);
void menu_refresh_slots(Menu *menu);

/* Snapshot (phasestart store.lev equivalent + save slots).
 * Own format; round-trips through menu_snapshot_read. */
typedef struct {
    int level;
    long phase_count;
    long score;
    long frame;
    double hero_hp;
    double hero_pos[3];
} MenuSnapshot;
int menu_snapshot_write(const char *path,
                        const MenuSnapshot *snap);
int menu_snapshot_read(const char *path, MenuSnapshot *snap);
void menu_slot_path(const Menu *menu, int slot,
                    char *buf, size_t buf_size);
void menu_store_path(const Menu *menu, char *buf,
                     size_t buf_size);

/* Batch 15 text/score machinery (docs/UNKNOWN.md):
 * colour fade step + item-list fade (0x0044d120 /
 * 0x004657a0), word-wrap measure (0x00465890: break at
 * space/comma/@/tab within max_width px using a glyph
 * width callback; returns chars consumed for one line
 * and its pixel width), text-field editor (0x0046c440),
 * binding dedupe (0x00468c30: duplicates of the changed
 * binding are replaced by its old value), score sort
 * (0x00469900) and high-score insert (0x0046a250;
 * returns row index or -1). */
int menu_fade_byte(int cur, int target, int step);
/* Screen transition (0x0046d8d0/0x0046d940): begin on
 * screen change; step once per rendered frame, returns 1
 * on the midpoint frame; alpha 0..255 overlay darkness. */
#define MENU_TRANSITION_FRAMES 16
void menu_transition_begin(Menu *menu, MenuScreen from);
int menu_transition_step(Menu *menu);
int menu_transition_alpha(const Menu *menu);
void menu_text_items_fade(MenuTextItem *items, int n,
                          int step);
typedef int (*MenuGlyphWidthFn)(void *ctx, char c);
int menu_wrap_measure(const char *s, int max_width,
                      MenuGlyphWidthFn width, void *ctx,
                      int *width_out);
void menu_text_edit_init(MenuTextEdit *edit, const char *initial,
                         int maxlen, int mode);
/* Feed one key: printable char (>=32) or MENU_EDIT_*.
 * Returns 1 if the buffer/cursor changed. */
int menu_text_edit_key(MenuTextEdit *edit, int key);
void menu_binding_dedupe(int *bindings, int n, int changed,
                         int old_value);
void menu_score_sort(MenuScoreEntry *entries, int n);
int menu_highscore_insert(Menu *menu, const char *name,
                          long score);

/* Draw the current screen over backdrop (may be NULL ->
 * black + loading logo).  Stats: text/background pixels. */
typedef struct {
    long background_pixels;
    long text_pixels;
    long rows_drawn;
} MenuRenderStats;
int menu_render(Menu *menu, const LevelList *levels,
                const RenderImage *backdrop,
                RenderImage *out, MenuRenderStats *stats);

#define MENU_ROW_Y 150
#define MENU_ROW_H 26

#ifdef __cplusplus
}
#endif
#endif /* MENU_H */
