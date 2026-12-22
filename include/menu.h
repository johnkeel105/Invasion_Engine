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
    MENU_TXT_PHASE = 76, MENU_TXT_ARCADE = 90, MENU_TXT_NETWORK = 91,
    MENU_TXT_SPLIT_SCREEN = 92,
    MENU_TXT_BODYCOUNT = 94, MENU_TXT_DEFENCE = 95,
    MENU_TXT_TEAMPLAY = 96, MENU_TXT_AFRICA = 98,
    MENU_TXT_CAMPAIGN_ACTION = 108,
    MENU_TXT_CAMPAIGN_TACTICS = 109,
    MENU_TXT_VICTORY = 110, MENU_TXT_DEFEAT = 111,
    MENU_TXT_FOG = 143, MENU_TXT_SOUND = 149,
    MENU_TXT_SOUND3D = 150, MENU_TXT_DIFFICULTY = 215,
    MENU_TXT_LIGHTING = 74, MENU_TXT_STATISTICS = 170,
    MENU_TXT_SPEAKER_TYPE = 171,
    MENU_TXT_SPEAKER_GEOMETRY = 172,
    MENU_TXT_SPEAKER_HEADPHONES = 173,
    MENU_TXT_DEGREES = 178,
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
    MENU_SCREEN_CREATE,     /* batch 22: create-game page
                               0x00455930 / 0x004572a0 */
    MENU_SCREEN_MODEM,      /* batch 43: modem/serial page
                               idx28 0x00452110 */
    /* Batch 60 retail options split (dispatch indices
     * from 0x004c1c80): audio idx5 0x00460e50,
     * difficulty idx37 0x00461ca0; reset confirm is the
     * options page's second state (items 0x004c6158). */
    MENU_SCREEN_AUDIO,
    MENU_SCREEN_DIFFICULTY,
    MENU_SCREEN_RESET_CONFIRM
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
 * Defaults/ranges from retail options init 0x00449800 and
 * the audio/video/difficulty page functions (batch 60):
 * sfx volume 0..100 (default 100), speaker type 1..5
 * (default 4 stereo), speaker geometry 5..180 step 5
 * (default 180), detail high, every video toggle on,
 * RGB sliders -250..250 step 10 shown as percent
 * (stored here as percent -100..100 step 4, the exact
 * displayed value).  Speech has no retail audio row; it
 * is kept as a named deviation row before Exit.
 * Resolution/fullscreen likewise have no retail video
 * row and sit after the retail set, before Exit. */
typedef struct {
    int sound;          /* master sfx */
    int music;
    int sound3d;
    int speech;         /* deviation row (no retail row) */
    int sfx_volume;     /* 0..100 percent */
    int speaker_type;   /* 1 headphones .. 5 surround */
    int speaker_geometry; /* 5..180 degrees step 5 */
    int difficulty;     /* 0 easy 1 medium 2 hard */
    int controller;     /* 0 keyboard 1 joystick 2 mouse */
    int detail;         /* 0 normal 1 high */
    /* Video page idx6 (0x00461f40), retail row order:
     * detail/lighting/fog/shadows/sky/lens flare/mip/
     * bilinear/trilinear/frame scaling/red/green/blue/
     * exit, then our resolution/fullscreen deviation
     * rows before a final Exit.  Bilinear/trilinear are
     * separate retail toggles with interaction rules
     * (batch 60); mip chain wired batch 68. */
    int video_lighting, video_fog, video_shadows;
    int video_sky, video_lensflare, video_mip;
    int video_bilinear, video_trilinear;
    int video_frame_scaling;
    int resolution;     /* index into menu_resolution() */
    int fullscreen;
    int gamma_rgb[3];   /* percent -100..100 step 4 */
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
    /* Scoreboard stat columns (batch 63; retail
     * scoreboard 0x00469a40 shots/missiles/deaths/kills
     * columns x=-80/35/150/265). */
    long shots, missiles, deaths, kills;
} MenuScoreEntry;

/* Menu text item (retail 0x0044d6a0 item struct, batch
 * 41): text id + centre-origin x,y (screen = x+320,
 * y+240 in 640x480) with current/target RGBA faded per
 * frame by 0x0044d120 / list fade 0x004657a0.
 * align (flags low byte): 0 centre, 1 right, 2 left.
 * flags bits 8-15: font bank 0 / 0x100 / 0x200 with
 * glyph sizes 28 / 15 / 7. */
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
    /* Batch 67 per-player config: retail controls hub
     * 0x004629d0 toggles player index DAT_004efad0 and
     * controller type DAT_004d6968[player] (0/1 keyboard
     * sets, 2/3 mouse, >=4 joystick); binding rows index
     * by type (0x004685f0 type*10).  Ours: player-2 set
     * alongside player-1, hub row 0 selects the player. */
    int controls_player;    /* 0/1, hub selection */
    int controller2;        /* player-2 controller type */
    int kb2_bindings[MENU_KB_BINDINGS];
    int mouse2_bindings[MENU_PTR_BINDINGS];
    int joy2_bindings[MENU_PTR_BINDINGS];
    int flip2_x, flip2_y;
    int capturing;
    long pending_highscore; /* score awaiting name entry */
    long last_shots, last_missiles, last_deaths,
        last_kills;         /* batch 63 mission stats */
    int intro_frame;        /* intro page state counter */
    /* Batch 68 intro logo path: current pos/ang eased
     * toward the waypoint target (0x00468c70 advance +
     * 0x0044df50 ease); cycle 1..3 selects the spin
     * axis path (0x00469220 case 2). */
    double intro_cam_pos[3], intro_cam_ang[3];
    int intro_cam_idx, intro_cycle;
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
    int split_screen;   /* batch 66: create page came from
                           the split-screen mode row;
                           start launches local 2P */
    /* Create-page preview craft (retail 0x00453610 update +
     * 0x00453480 destroy, batch 33): one slot per player,
     * craft index into the 0x004c116c table (name, authored
     * y offset, base angles, rotation rates), accumulated
     * preview angles.  Changing a slot's craft destroys and
     * recreates its preview body; when both slots show the
     * same craft the second mirrors the first's y angle
     * instead of accumulating.  Preview body spawn/draw is
     * not modelled (menu backdrop is the setup scene);
     * state, rotation and recreate semantics are. */
    int preview_craft[2];    /* -1 = no preview body */
    double preview_angle[2][3];
    long preview_recreates;
    /* Batch 43: modem page settings (0x00452110, .data
     * defaults 0x004c1b78 = {0,11,0,0,4}: comport index,
     * baud index, stop-bits, parity, flow control) and
     * launch status (no serial device here — deviation);
     * end-of-mission stats snapshot (0x00463220) and
     * outcome flags (0x00463330 dispatcher). */
    int modem[5];
    int modem_launched;
    struct {
        int level, won;
        long score, total;
        int unlocked;
    } end_stats;
    unsigned outcome_flags;
    long session_frames;    /* system-info session time */
    long total_frames;      /* persisted total time */
    /* Briefing sections from asc/language/s_*.txt ('#'
     * separated: title, header, objective, body, ...). */
    char *brief_title;
    char *brief_body;            /* joined sections, owned */
    double brief_scroll_y;  /* batch 67: retail scroll
                               init 480, -0.5/frame,
                               reset 480 below 240 */
    /* Batch 41 text machinery: selected font bank
     * (0x0044d640/0x0044d670; japanese shifts the bank
     * offset), gated debug print lines (0x0044d460),
     * mouse cursor quad state (0x0046de70), intro text
     * ease offset (0x0044df50), 3D text-object pool
     * (0x0046d170, cap 50 = 0x1980/0xcc) and the
     * font/rage page census (0x0046db30). */
    int font_bank;               /* 0, 0x100 or 0x200 */
    int japanese;
    int debug_print;
    char debug_lines[8][96];
    int n_debug_lines;
    int cursor_x, cursor_y;      /* -1 = hidden */
    double cursor_spin;
    long cursor_frames;
    double intro_ease_y;
    struct {
        unsigned char byte;      /* 0xfa..0xfd rage glyph */
        double pos[3];
        double angle[3];
        double width;
    } text_objects[50];
    int n_text_objects;
    double char_widths[256];     /* 0x0046d510 table */
    int font_pages[6];           /* newfont/font16/jfont1-3/rage */
    int rage_sfx[5];             /* rage0..4 sfx numbers */
    /* Batch 42 menu frame/init (docs/MENU.md): language
     * index into the 0x004c0818 prefix table (select
     * 0x00449db0), keychar.txt key names (0x00449c10,
     * DirectInput-code order), typed cheat-code matcher
     * (0x0044b000 table 0x004c1e90, 22 codes) + effects,
     * attract idle (0x0044bb90: 1200-frame timeout),
     * cursor fade (0x0044bb90 tail), crosshair fade
     * (0x0044b0a0) and FPS meter (0x0044b4b0). */
    int language;                /* 0..8 prefix table index */
    char key_names[256][24];     /* keychar.txt entries */
    int n_key_names;
    int cheat_progress[22];
    unsigned cheat_flags;        /* retail 0x005cd7a0 bits */
    int cheat_render_mode;       /* wire/flat/gouraud values */
    int cheat_shading;           /* 0x005d3490 value */
    double cheat_gravity;        /* 0 = untouched */
    int cheat_strapline;         /* NOSTRAPLINE flag bit0 */
    int cheat_tanks;             /* TANKSALOT flag bit1 */
    int cheat_catwalk;           /* CATWALK marker */
    int cheat_page;              /* pending page jump, -1 */
    int cheat_level;             /* pending level jump, -1 */
    long idle_frames;            /* frames since input */
    int attract_active;
    MenuScreen attract_return;
    int attract_step;    /* batch 69 sequencer 0x004eb91c:
                          * 1 intro, 2 scoreboard, 3 demo */
    long attract_frames; /* frames in current step */
    int attract_demo_ready; /* step 3: main starts PAD */
    double cursor_alpha;         /* 0..1 fade */
    double crosshair_alpha;      /* 0..1 fade */
    long crosshair_frame;        /* pulse counter & 0x1f */
    int fps_on;
    double fps_current, fps_worst, fps_best, fps_average;
    long fps_last_ticks, fps_last_frame, fps_start_ticks;
    /* Batch 44 menu finish (docs/MENU.md): battlescape
     * mouse anchor sync (0x00459c70: centred mode copies
     * the mouse to both anchor pairs, else anchor is
     * mouse-(320,240)), loading-page fade quads
     * (0x0046e270 two 640x240 halves, corner colours),
     * player banner once-flag (0x004762a0). */
    int anchor_x, anchor_y;
    int anchor_centred_x, anchor_centred_y;
    unsigned fade_quad_colour[2][4];
    int player_banner_done;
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
/* Mouse hover (retail 0x0044ed40, batch 40): the text
 * item under the mouse y (25 px rows) takes the
 * highlight colour, the rest the normal colour; gated
 * off during the screen fade.  Ours moves the selection
 * to the hovered row; returns 1 when it changed. */
int menu_hover(Menu *menu, const LevelList *levels, int y);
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
/* Create-page time limit in minutes (table 0x004c2ec8). */
int menu_create_minutes(const Menu *menu);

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
void menu_set_last_stats(Menu *menu, long shots,
                         long missiles, long deaths,
                         long kills);
int menu_highscore_insert_stats(Menu *menu, const char *name,
                                long score, long shots,
                                long missiles, long deaths,
                                long kills);
int menu_highscore_insert(Menu *menu, const char *name,
                          long score);

/* Batch 41 menu text machinery (docs/MENU.md):
 * nth-of-list menu.txt pick (0x0044d060: id 0 = empty,
 * -1 terminates), font-bank select (0x0044d640 bank
 * 0x100 / 0x0044d670 bank 0x200; japanese adds
 * 0x4d8/0x6b0 to the glyph offset), central text-item
 * layout (0x0044d6a0: centre-origin coords, align
 * 0 centre / 1 right / 2 left, bank sizes 28/15/7,
 * cursor x at a char index), gated debug print
 * (0x0044d460, 18 px line step), animated text ease
 * (0x0044df50: step = diff/8 clamped 2..25 px,
 * pi/64..pi/8 rad with 2pi wrap), 3D text objects
 * (0x0046cca0/0x0046cdc0/0x0046cfa0/0x0046d170:
 * rage0-3 glyphs for bytes 0xfa-0xfd, width =
 * model bbox + 1 - 10, pool cap 50, camera-relative
 * placement 140 units ahead), font/rage page census
 * (0x0046db30) and mouse cursor quad (0x0046de70:
 * 128x59 half-extents, spin cos after 500 frames). */
int menu_text_pick(const Menu *menu, int nth,
                   const int *ids, char *buf, size_t size);
void menu_font_select(Menu *menu, int bank);
int menu_font_bank_offset(int bank, int japanese);
int menu_font_bank_size(int bank);
void menu_text_item_layout(const MenuTextItem *item,
                           int text_width,
                           int *x, int *y, int *w, int *h);
int menu_text_item_cursor_x(const MenuTextItem *item,
                            const char *text, int index,
                            MenuGlyphWidthFn width,
                            void *ctx);
int menu_debug_print(Menu *menu, const char *fmt, ...);
double menu_text_ease(double cur, double target,
                      int angle);
int menu_char_object_width(unsigned char byte,
                           double model_width,
                           double *width_out);
void menu_char_widths_fill(Menu *menu,
                           const double rage_widths[4]);
int menu_create_text_object(Menu *menu, const char *text,
                            const double origin[3],
                            const double right[3],
                            int align);
void menu_text_char_place(double out_pos[3],
                          const double cam_pos[3],
                          const double cam_fwd[3],
                          double scale);
int menu_font_pages_init(Menu *menu);
void menu_cursor_set(Menu *menu, int x, int y);
void menu_cursor_quad(Menu *menu, double grey,
                      double uv_y, double uv_h,
                      double out[4]);

/* Batch 42 menu frame/init (docs/MENU.md): language
 * select 0x00449db0 (stored language id + sublanguage
 * -> prefix-table index, japanese/double-byte flag),
 * keychar.txt load 0x00449c10 ('@' entries empty),
 * typed cheat codes 0x0044b000 (22 codes, wrong key
 * resets progress; effects from the callback cluster
 * 0x0044ab10..0x0044af80, most not in the census),
 * menu frame step 0x00449030/0x0044bb90 (attract idle
 * 1200 frames, cursor fade), crosshair 0x0044b0a0
 * (fade 0.2/frame, pulse bracket by hover class) and
 * FPS meter 0x0044b4b0 (current/worst/best/average). */
int menu_language_select(Menu *menu, int stored_id,
                         int sublanguage);
const char *menu_language_prefix(const Menu *menu);
int menu_cycle_language(Menu *menu);
int menu_load_keychar(Menu *menu);
const char *menu_key_name(const Menu *menu, int dik);
int menu_cheat_feed(Menu *menu, int ch);
const char *menu_cheat_code(int index);
void menu_frame_step(Menu *menu, int any_input);
double menu_crosshair_step(Menu *menu, int hover_class,
                           int active);
void menu_fps_step(Menu *menu, long now_ticks,
                   long frame_count, long ticks_per_sec);

/* Batch 43 menu singles (docs/MENU.md): bordered
 * rectangle 0x00453da0 (8 quads, 8 px border, cells
 * 0..7 of the 0x004c2e40 UV table) over quad submit
 * 0x00453b00 (pool cap 0x100, blend modes 0..5);
 * formatted text draw 0x0043ced0; fatal error report
 * 0x0043cd20 (format + CRLF, message box, exit -1;
 * ours: stderr + exit, format helper testable);
 * wrapped briefing text 0x00463df0 ('@' -> blank,
 * per-line fade); end-stats snapshot 0x00463220 and
 * mission-outcome dispatcher 0x00463330 (flags
 * 8 high-score / 0x10,0x20 advance / 0x40 clear /
 * 0x80 reset); modem page values 0x00452110;
 * attract backdrop presets 0x00454070 (6-entry table:
 * sky colour, ambient, fog, light dir, camera orbit
 * centre/radius). */
typedef struct {
    double x, y, w, h;
    int cell;
} MenuQuad;
int menu_quad_cell(int cell, double uv[4]);
int menu_border_quads(double x0, double y0, double x1,
                      double y1, MenuQuad out[8]);
int menu_text_drawf(Menu *menu, const char *fmt, ...);
int menu_error_format(char *buf, size_t size,
                      const char *fmt, ...);
void menu_error_report(const char *fmt, ...);
int menu_briefing_wrap(const char *text, int max_width,
                       MenuGlyphWidthFn width, void *ctx,
                       char *out, size_t out_size);
void menu_capture_end_stats(Menu *menu);
int menu_mission_outcome(Menu *menu, unsigned flags);
const char *menu_modem_value(const Menu *menu, int row,
                             char *buf, size_t size);
typedef struct {
    double centre[2];    /* orbit centre x,z */
    int sky[3];
    double ambient[3];
    double fog[3];       /* near, far, density-ish */
    double light_dir[3];
    int has_terrain;
} MenuBackdropPreset;
int menu_backdrop_preset(int index,
                         MenuBackdropPreset *out);
void menu_backdrop_camera(const MenuBackdropPreset *p,
                          double angle, double pos[3],
                          double focus[3]);

/* Batch 44 menu finish (docs/MENU.md): orientation
 * basis from three vectors (0x00446ab0, rows normalised
 * by 0x00413990, translation appended; retail then
 * composes 3x3s via 0x00412220 — composition unmodelled);
 * angle ease-with-wrap (0x0044e4c0: step diff/8, min
 * pi/64, cap pi/8, both angles wrap by 2pi);
 * battlescape mouse anchor sync (0x00459c70); intro
 * camera-path waypoint advance (0x00468c70: pos tol 10,
 * angle tol 0.05, sentinel x=1234 loops); loading fade
 * quads (0x0046e270: colour bytes scaled by alpha,
 * gradient flag swaps corner colours); player banner
 * (0x004762a0: once-only PLAYER 1/2 lines). */
void menu_basis_from_vectors(double out[12],
                             const double a[3],
                             const double b[3],
                             const double c[3],
                             const double pos[3]);
void menu_angle_ease(double *cur, double *target);
void menu_battlescape_anchor(Menu *menu, int mouse_x,
                             int mouse_y, int centred);
typedef struct {
    double pos[3], ang[3];
} MenuCamWaypoint;
typedef struct {
    double cur_pos[3], cur_ang[3];
    double tgt_pos[3], tgt_ang[3];
    int idx;
} MenuCamPath;
void menu_cam_path_advance(MenuCamPath *path,
                           const MenuCamWaypoint *waypoints);
/* Retail intro waypoint tables (batch 67): pointer
 * table 0x004c7948, path index cycles 1..3 in the
 * intro page (0 is the short path); each ends with the
 * pos.x == 1234 sentinel.  Returns NULL out of range. */
const MenuCamWaypoint *menu_intro_waypoints(int path,
                                            int *count);
/* One intro frame (batch 68): advance + ease the logo
 * pos/ang; on path loop the cycle advances 1..3. */
void menu_intro_step(Menu *menu);
void menu_fade_quads(Menu *menu, double alpha,
                     int r, int g, int b, int a);
int menu_player_banner(Menu *menu, const char *player1,
                       const char *player2);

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

/* Retail text-item rows (batch 58): title screen
 * y=213, bank-0 rows from 248 stepping 35. */
#define MENU_ROW_Y 196
#define MENU_ROW_H 35

#ifdef __cplusplus
}
#endif
#endif /* MENU_H */
