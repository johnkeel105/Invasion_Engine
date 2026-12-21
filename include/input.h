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

/* Joystick device slot (batch 45).  Retail keeps 16 slots
 * of stride 0xd8 at 0x005cde80 (init 0x0043d000 zeroes
 * them, enum 0x0043d180 fills them, shutdown 0x0043d890
 * releases them); the keyboard device is separate
 * (0x005cebe0, create 0x0043d540, acquire 0x0043d6c0,
 * unacquire 0x0043d740).  Button bytes use the retail
 * poll encoding (0x0043def0): 0 up, 0x80 newly pressed,
 * 0x81 held.  POV values are hundredths of a degree
 * clockwise from up, -1 centred (DirectInput shape). */
#define INPUT_JOY_SLOTS 16
#define INPUT_JOY_BUTTONS 32
#define INPUT_JOY_POVS 4
typedef struct {
    int present;
    int acquired;
    int force_capable;  /* caps bit 0x100 + effects created
                           (0x0043d180/0x0043dac0) */
    char name[64];      /* GetDeviceInfo product name */
    int num_buttons;
    int num_povs;
    unsigned char buttons[INPUT_JOY_BUTTONS];
    int pov[INPUT_JOY_POVS];
    double axis_x, axis_y; /* deadzoned -1..1 (0x0043def0) */
    unsigned bits;         /* retail action bits below */
    int force_gain;        /* 0..10000 (0x0043e6b0) */
    int force_effect;      /* last effect case played */
    int force_magnitude;   /* clamped 0..10000 */
    int force_duration;    /* duration parameter, cases
                              1/0x40 */
} InputJoystick;

/* Retail joystick action bits (0x0043def0): the same bit
 * positions as VM_BTN_* in vm.h. */
enum {
    INPUT_JOY_ROLL_POS = 0x02, INPUT_JOY_ROLL_NEG = 0x04,
    INPUT_JOY_SPEED_DOWN = 0x10, INPUT_JOY_FIRE = 0x20,
    INPUT_JOY_SPEED_UP = 0x40, INPUT_JOY_SECONDARY = 0x80
};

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
    int ready;                    /* DirectInput created
                                     (0x0043d000) */
    int keyboard_acquired;        /* 0x0043d6c0/0x0043d740 */
    double joy_deadzone;          /* config deadzone globals
                                     0x004efa78/7c; default
                                     0.2 is inference (the
                                     SDL layer's old
                                     threshold) */
    int joystick_count;
    InputJoystick joystick[INPUT_JOY_SLOTS];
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

/* --- Batch 45: device registry, joystick poll, force --- */

/* Input init (retail 0x0043d000): clear key arrays and
 * device slots, mark ready.  The platform layer then
 * registers devices (retail EnumDevices 0x0043d180) and
 * creates the keyboard (0x0043d540).  Returns 1. */
int input_init(InputState *in);
/* Register one enumerated joystick (0x0043d180 per-device
 * arm): name, button/POV counts, force capability from
 * caps.  Returns slot index or -1 when full.  Also sets
 * joystick_profile from the first device's name. */
int input_joystick_register(InputState *in, const char *name,
                            int num_buttons, int num_povs,
                            int force_capable);
/* Keyboard acquire/unacquire (0x0043d6c0 clears the key
 * arrays then Acquire; 0x0043d740 Unacquire).  Return the
 * new acquired state. */
int input_keyboard_acquire(InputState *in);
int input_keyboard_unacquire(InputState *in);
/* Joystick prepare/acquire (0x0043e520: axis range
 * -1000..1000, deadzone property, acquire, recreate
 * force effects).  Returns 1 if the slot is present. */
int input_joystick_prepare(InputState *in, int slot);
/* Shutdown (0x0043d890): release every device, clear the
 * registry and ready flag. */
void input_shutdown(InputState *in);
/* Axis normalise with centre deadzone (0x0043e460):
 * f = 2*(v-min)/(max-min) in 0..2; outside
 * 1+-deadzone, rescale to -1..1; inside, 0.  No clamp
 * beyond the formula, as retail. */
double input_axis_normalize(double value, double min,
                            double max, double deadzone);
/* Joystick poll (0x0043def0): raw axes in the retail
 * -1000..1000 range (y negated), button down flags, POV
 * values, and the six action binding codes in retail
 * order (fire, secondary, speed-up, speed-down,
 * roll+, roll- — bit order 0x20/0x80/0x40/0x10/0x02/0x04).
 * A binding code <256 reads the keyboard state, >=256
 * reads joystick button (code-256) (retail reads a
 * second state array there; the split is inference).
 * POV directions OR into the roll/speed bits exactly as
 * retail (diagonals set two bits).  Updates the slot's
 * buttons/axes/bits and returns bits, or 0 if absent. */
unsigned input_joystick_poll(InputState *in, int slot,
                             int raw_x, int raw_y,
                             const unsigned char *buttons,
                             const int *povs,
                             const int bindings[6]);
/* Set force-feedback gain (0x0043e6b0): only when slot 0
 * is force-capable; clamped 0..10000.  Returns stored
 * gain. */
int input_force_set_gain(InputState *in, int gain);
/* Play a force effect (0x0043e720): cases 1 Bounce,
 * 2 Explode, 4/8 Fire, 0x10/0x20 constant, 0x40 Bounce
 * with duration.  Magnitude is scaled x100 and clamped
 * to 10000 (retail quirk: cases 0x10/0x20 clamp to 100
 * instead — kept).  Gated on slot 0 present +
 * force-capable.  Records effect/magnitude/duration for
 * the platform rumble layer; returns 1 if played. */
int input_force_play(InputState *in, int effect,
                     int magnitude, int duration);
/* Force trigger dispatcher (0x0043f0f0): gated by the
 * caller (retail: controller type 4, force enabled,
 * mode 1, local hero).  Case 1 is a no-op in retail;
 * case 2 magnitude 100; cases 4/8 magnitude from the
 * retail table 0x004b99a4 by weapon index (22 entries
 * read; index clamped, retail unchecked); case 0x40
 * takes magnitude+duration; other cases play as-is
 * with the last magnitude. */
int input_force_trigger(InputState *in, int effect,
                        int duration, int magnitude_or_index,
                        int enabled);

#ifdef __cplusplus
}
#endif
#endif /* INPUT_H */
