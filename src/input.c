/* input.c — platform-neutral input state core (batch 13).
 * See include/input.h for retail anchors.  Module name is
 * ours. */
#include "input.h"

#include <string.h>

void input_clear(InputState *in)
{
    memset(in->key_state, 0, sizeof in->key_state);
    memset(in->key_prev, 0, sizeof in->key_prev);
    memset(in->key_pressed, 0, sizeof in->key_pressed);
    memset(in->key_hold, 0, sizeof in->key_hold);
    memset(in->key_repeat, 0, sizeof in->key_repeat);
    in->last_key = 0;
    in->ready = 0;
    in->keyboard_acquired = 0;
    in->joy_deadzone = 0.2;
    in->joystick_count = 0;
    in->joystick_profile = 17;
    memset(in->joystick, 0, sizeof in->joystick);
}

void input_key_event(InputState *in, int scancode, int pressed)
{
    if (scancode < 0 || scancode >= 256)
        return;
    in->key_state[scancode] = pressed ? 1 : 0;
    if (pressed)
        in->last_key = scancode;
}

void input_frame_end(InputState *in)
{
    memcpy(in->key_prev, in->key_state, sizeof in->key_state);
}

int input_key_down(const InputState *in, int scancode)
{
    if (scancode < 0 || scancode >= 256)
        return 0;
    return in->key_state[scancode] != 0;
}

int input_key_pressed(const InputState *in, int scancode)
{
    if (scancode < 0 || scancode >= 256)
        return 0;
    return in->key_state[scancode] && !in->key_prev[scancode];
}

/* Retail profile name table 0x4c0840 has 17 entries; only
 * the first two are evidenced so far (batch 13). */
static const char *const profile_names[] = {
    "CH Flightstick",
    "CH Flightstick Pro",
    NULL
};

int input_joystick_profile(const char *device_name)
{
    int i;
    if (device_name)
        for (i = 0; profile_names[i]; i++)
            if (strcmp(device_name, profile_names[i]) == 0)
                return i;
    return 17; /* retail default profile */
}

void input_frame_update(InputState *in)
{
    int i;
    for (i = 0; i < 256; i++) {
        int down = in->key_state[i] != 0;
        int edge = down && !in->key_prev[i];
        in->key_pressed[i] = (unsigned char)edge;
        if (!down) {
            in->key_hold[i] = 0;
            in->key_repeat[i] = 0;
            continue;
        }
        if (edge)
            in->key_hold[i] = 0;
        else if (in->key_hold[i] < 0xffff)
            in->key_hold[i]++;
        in->key_repeat[i] = (unsigned char)(
            edge || (in->key_hold[i] >= 20 &&
                     (in->key_hold[i] - 20) % 10 == 0));
    }
}

int input_key_repeat(const InputState *in, int scancode)
{
    if (scancode < 0 || scancode >= 256)
        return 0;
    return in->key_repeat[scancode] != 0;
}

int input_nav_bits(const InputState *in, int up, int down,
                   int left, int right, int confirm, int back)
{
    int bits = 0;
    if (input_key_repeat(in, up)) bits |= INPUT_NAV_UP;
    if (input_key_repeat(in, down)) bits |= INPUT_NAV_DOWN;
    if (input_key_repeat(in, left)) bits |= INPUT_NAV_LEFT;
    if (input_key_repeat(in, right)) bits |= INPUT_NAV_RIGHT;
    if (confirm >= 0 && confirm < 256 &&
        in->key_pressed[confirm])
        bits |= INPUT_NAV_CONFIRM;
    if (back >= 0 && back < 256 && in->key_pressed[back])
        bits |= INPUT_NAV_BACK;
    return bits;
}

/* --- Batch 45: device registry, joystick poll, force ---
 * Behaviour from docs/ghidra-evidence/
 * batch45-input-fileio.c.  DirectInput COM calls become
 * registry/state operations; the SDL layer registers real
 * devices and plays rumble from the recorded effect. */

int input_init(InputState *in)
{
    /* 0x0043d000: DirectInputCreate, zero the 16 joystick
     * slots and the four key arrays, then joystick enum
     * (0x0043eef0, credited batch 31) and keyboard create
     * (0x0043d540) in the platform layer. */
    input_clear(in);
    in->ready = 1;
    return 1;
}

int input_joystick_register(InputState *in, const char *name,
                            int num_buttons, int num_povs,
                            int force_capable)
{
    InputJoystick *j;
    int slot = in->joystick_count;
    if (slot >= INPUT_JOY_SLOTS)
        return -1;
    j = &in->joystick[slot];
    memset(j, 0, sizeof *j);
    j->present = 1;
    j->force_capable = force_capable != 0;
    j->num_buttons = num_buttons < 0 ? 0 :
        num_buttons > INPUT_JOY_BUTTONS ?
        INPUT_JOY_BUTTONS : num_buttons;
    j->num_povs = num_povs < 0 ? 0 :
        num_povs > INPUT_JOY_POVS ? INPUT_JOY_POVS : num_povs;
    if (name) {
        strncpy(j->name, name, sizeof j->name - 1);
        j->name[sizeof j->name - 1] = '\0';
    }
    if (slot == 0)
        in->joystick_profile =
            input_joystick_profile(j->name);
    in->joystick_count++;
    return slot;
}

int input_keyboard_acquire(InputState *in)
{
    /* 0x0043d6c0 clears the key arrays, then Acquire. */
    memset(in->key_state, 0, sizeof in->key_state);
    memset(in->key_prev, 0, sizeof in->key_prev);
    memset(in->key_pressed, 0, sizeof in->key_pressed);
    memset(in->key_hold, 0, sizeof in->key_hold);
    memset(in->key_repeat, 0, sizeof in->key_repeat);
    in->last_key = 0;
    in->keyboard_acquired = 1;
    return 1;
}

int input_keyboard_unacquire(InputState *in)
{
    in->keyboard_acquired = 0;
    return 0;
}

int input_joystick_prepare(InputState *in, int slot)
{
    /* 0x0043e520: unacquire, axis range -1000..1000 and
     * deadzone properties, acquire, recreate effects. */
    if (slot < 0 || slot >= in->joystick_count ||
        !in->joystick[slot].present)
        return 0;
    in->joystick[slot].acquired = 1;
    return 1;
}

void input_shutdown(InputState *in)
{
    /* 0x0043d890: release effects, joysticks, keyboard,
     * mouse, DirectInput. */
    int i;
    for (i = 0; i < INPUT_JOY_SLOTS; i++)
        memset(&in->joystick[i], 0, sizeof in->joystick[i]);
    in->joystick_count = 0;
    in->keyboard_acquired = 0;
    in->ready = 0;
}

double input_axis_normalize(double value, double min,
                            double max, double deadzone)
{
    /* 0x0043e460 exactly: f in 0..2, centre 1. */
    double f = 2.0 * (value - min) / (max - min);
    if (f > 1.0 + deadzone)
        return (f - (1.0 + deadzone)) / (1.0 - deadzone);
    if (f < 1.0 - deadzone)
        return (f - 1.0 + deadzone) / (1.0 - deadzone);
    return 0.0;
}

unsigned input_joystick_poll(InputState *in, int slot,
                             int raw_x, int raw_y,
                             const unsigned char *buttons,
                             const int *povs,
                             const int bindings[6])
{
    static const unsigned bind_bits[6] = {
        INPUT_JOY_FIRE, INPUT_JOY_SECONDARY,
        INPUT_JOY_SPEED_UP, INPUT_JOY_SPEED_DOWN,
        INPUT_JOY_ROLL_POS, INPUT_JOY_ROLL_NEG
    };
    InputJoystick *j;
    unsigned bits = 0;
    int i;
    if (slot < 0 || slot >= in->joystick_count)
        return 0;
    j = &in->joystick[slot];
    if (!j->present)
        return 0;
    /* Button state bytes: 0 up, 0x80 new, 0x81 held. */
    for (i = 0; i < j->num_buttons; i++) {
        if (buttons && buttons[i])
            j->buttons[i] =
                (unsigned char)((j->buttons[i] >> 7) | 0x80);
        else
            j->buttons[i] = 0;
    }
    /* Six action bindings. */
    if (bindings) {
        for (i = 0; i < 6; i++) {
            int code = bindings[i], down = 0;
            if (code >= 0 && code < 256)
                down = in->key_state[code] != 0;
            else if (code >= 256 &&
                     code - 256 < INPUT_JOY_BUTTONS)
                down = j->buttons[code - 256] != 0;
            if (down)
                bits |= bind_bits[i];
        }
    }
    /* POV hats: hundredths of a degree; diagonals set
     * both neighbouring bits (retail table in code). */
    for (i = 0; i < j->num_povs; i++) {
        int pov = povs ? povs[i] : -1;
        j->pov[i] = pov;
        switch (pov) {
        case 0:     bits |= 0x40; break;
        case 4500:  bits |= 0x44; break;
        case 9000:  bits |= 0x04; break;
        case 13500: bits |= 0x14; break;
        case 18000: bits |= 0x10; break;
        case 22500: bits |= 0x12; break;
        case 27000: bits |= 0x02; break;
        case 31500: bits |= 0x42; break;
        default: break;
        }
    }
    j->axis_x = input_axis_normalize(raw_x, -1000, 1000,
                                     in->joy_deadzone);
    j->axis_y = input_axis_normalize(-raw_y, -1000, 1000,
                                     in->joy_deadzone);
    j->bits = bits;
    return bits;
}

int input_force_set_gain(InputState *in, int gain)
{
    InputJoystick *j = &in->joystick[0];
    if (!j->present || !j->force_capable)
        return j->force_gain;
    if (gain < 0) gain = 0;
    if (gain > 10000) gain = 10000;
    j->force_gain = gain;
    return gain;
}

int input_force_play(InputState *in, int effect,
                     int magnitude, int duration)
{
    InputJoystick *j = &in->joystick[0];
    int mag;
    if (!j->present || !j->force_capable)
        return 0;
    switch (effect) {
    case 1: case 2: case 4: case 8:
    case 0x10: case 0x20: case 0x40:
        break;
    default:
        return 0;
    }
    mag = magnitude * 100;
    if (mag > 10000)
        mag = (effect == 0x10 || effect == 0x20) ?
            100 : 10000; /* retail clamp quirk, kept */
    if (mag < 0)
        mag = 0;
    j->force_effect = effect;
    j->force_magnitude = mag;
    j->force_duration = duration;
    return 1;
}

/* Retail magnitude table 0x004b99a4, stride 8, first
 * dword; 22 entries read from .data (batch 45). */
static const int force_magnitudes[22] = {
    60, 20, 128, 96, 64, 40, 32, 32, 144, 20, 20, 20,
    20, 40, 60, 60, 60, 60, 60, 60, 10, 60
};

int input_force_trigger(InputState *in, int effect,
                        int duration, int magnitude_or_index,
                        int enabled)
{
    InputJoystick *j = &in->joystick[0];
    if (!enabled)
        return 0;
    switch (effect) {
    case 1:
        return 0; /* retail dispatcher no-op */
    case 2:
        return input_force_play(in, effect, 100, duration);
    case 4:
    case 8: {
        int idx = magnitude_or_index;
        if (idx < 0) idx = 0;
        if (idx > 21) idx = 21;
        return input_force_play(in, effect,
                                force_magnitudes[idx],
                                duration);
    }
    case 0x40:
        return input_force_play(in, effect,
                                magnitude_or_index, duration);
    default:
        return input_force_play(in, effect,
                                j->force_magnitude / 100,
                                duration);
    }
}
