/* input.h — platform-neutral input state (batch 13).
 *
 * Retail anchors (docs/CORE.md): the input area is
 * DirectInput boilerplate (init 0x0043d000, joystick enum
 * 0x0043d180, keyboard create 0x0043d540, shutdown
 * 0x0043d890, force-feedback effects 0x0043dac0) around a
 * small state core: four 256-byte key arrays, last-pressed
 * scancode global, buffered poll 0x0043d770 applying
 * 16-byte records (keyState[scancode] = data, pressed sets
 * last-key), clear 0x0043d130, and joystick profile
 * matching 0x00449af0 (17 named profiles, default 17).
 * None of the 11 input functions writes the player struct
 * axes/buttons; that mapping is elsewhere.  Here the state
 * core is clean C fed by the SDL layer (scancodes are the
 * platform's; retail used DirectInput DIK codes). */
#ifndef INPUT_H
#define INPUT_H

#ifdef __cplusplus
extern "C" {
#endif

typedef struct {
    unsigned char key_state[256]; /* retail 0x4d6860 */
    unsigned char key_prev[256];  /* second array (role
                                     inference: previous) */
    unsigned char key_pressed[256]; /* retail 0x4d6a00 edge
                                       array (batch 15) */
    unsigned short key_hold[256];   /* retail hold counters */
    unsigned char key_repeat[256];  /* retail repeat flags */
    int last_key;                 /* last pressed scancode,
                                     0 = none */
    int joystick_profile;         /* matched profile index,
                                     17 = default */
} InputState;

/* Menu navigation bits (retail DAT_004ebfe0, batch 15):
 * 1 up, 2 down, 4 left, 8 right, 0x10 confirm, 0x80 back. */
enum {
    INPUT_NAV_UP = 0x01, INPUT_NAV_DOWN = 0x02,
    INPUT_NAV_LEFT = 0x04, INPUT_NAV_RIGHT = 0x08,
    INPUT_NAV_CONFIRM = 0x10, INPUT_NAV_BACK = 0x80
};

/* Clear key arrays + last-key (retail 0x0043d130). */
void input_clear(InputState *in);
/* Apply one buffered key record (retail poll 0x0043d770
 * per-record logic): state[scancode] = pressed, a press
 * sets last_key.  Out-of-range scancodes are ignored. */
void input_key_event(InputState *in, int scancode, int pressed);
/* Snapshot current into prev (frame boundary). */
void input_frame_end(InputState *in);
int input_key_down(const InputState *in, int scancode);
int input_key_pressed(const InputState *in, int scancode);
/* Per-frame edge/hold/repeat update (retail 0x0044cf00,
 * called by menu input poll 0x0044c750): pressed = down
 * edge this frame; hold counts frames down; repeat fires
 * on the edge, again after a 20-frame delay, then every
 * 10 frames (20/30-frame constants evidenced; exact
 * interval split is inference).  Call once per frame
 * after feeding events, before reading nav bits; pair
 * with input_frame_end at frame end. */
void input_frame_update(InputState *in);
int input_key_repeat(const InputState *in, int scancode);
/* Aggregate menu nav bits from six scancodes (retail
 * 0x0044c750 nav-bit model; mouse/joystick aggregation in
 * retail is platform layer here).  A direction bit is set
 * on press or repeat; confirm/back on press only. */
int input_nav_bits(const InputState *in, int up, int down,
                   int left, int right, int confirm, int back);
/* Joystick profile matching (retail 0x00449af0): exact name
 * match against the known profile names, else default 17.
 * Only the first two retail names are evidenced
 * ("CH Flightstick", "CH Flightstick Pro"); the rest of
 * the 17-name table is not yet read, so unknown names take
 * the default exactly as retail does for unmatched sticks. */
int input_joystick_profile(const char *device_name);

#ifdef __cplusplus
}
#endif
#endif /* INPUT_H */
