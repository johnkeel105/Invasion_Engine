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
