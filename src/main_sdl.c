/* main_sdl.c — SDL2 windowed presentation (batch 9),
 * SDL audio output from the clean-C mixer (batch 11).
 *
 * Presents the clean-C software renderer (src/render.c) in a
 * window, maps keyboard/mouse to the retail-shaped VmInput
 * (buttons bitmask + axis_x/axis_y, docs/PLAYER.md), and
 * steps the VM at the retail fixed 30 frames/second.  Level
 * select comes from asc/levels.txt via src/level.c.  This is
 * our platform layer, not a decompiled retail module:
 * retail used DirectDraw/Direct3D/DirectInput (d3dmain.c).
 *
 * Usage:
 *   incoming [--app DIR] [--level N] [--list-levels]
 *            [--frames N] [--screenshot FILE.ppm]
 *            [--camera script|chase|cockpit] [--pilot]
 *            [--width W] [--height H]
 *            [--nosound] [--nocd] [--no3dsound]
 *            [--audio-wav FILE]
 *
 * Controls: arrows/WASD aim (axis_x yaw, axis_y pitch or
 * throttle by hero kind), mouse motion aims, left mouse /
 * Space fire, right mouse / Left-Ctrl secondary, Q/E roll,
 * PageUp/PageDown (or +/-) speed up/down, Esc quit.
 * --frames N runs exactly N fixed steps then exits (headless
 * smoke with SDL_VIDEODRIVER=dummy); --pilot replaces human
 * input with the scripted test-harness pilot.
 */
#include "demo.h"
#include "input.h"
#include "level.h"
#include "menu.h"
#include "net.h"
#include "snapshot.h"
#include "sound.h"

#define SDL_MAIN_HANDLED
#include <SDL.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

typedef struct {
    const char *app_root;
    int level;
    int list_levels;
    long frames;             /* 0 = interactive until quit */
    const char *screenshot;
    int camera;              /* 0 script, 1 chase, 2 cockpit */
    int pilot;
    int width, height;
    int width_given;    /* --width/--height override video page */
    int nosound, nocd, no3dsound;  /* retail switches */
    int nofog, noshadows, nosky, nolensflare; /* batch 51 */
    RenderSwitches switches;
    const char *audio_wav;   /* dump mix instead of device */
    const char *demo_record; /* PAD file to write (batch 64) */
    const char *demo_play;   /* PAD file to play back */
    int level_given;         /* --level skips the menu */
    int menu;                /* --menu forces menu boot */
    const char *keys;        /* scripted menu keys (tests) */
    const char *save_dir;    /* config/snapshots (own format) */
    int split;               /* batch 66: --split local 2P */
    int net_mode;            /* 0 off, 1 host, 2 join */
    const char *net_addr;    /* join target, default loopback */
    const char *net_name;
    int net_port;
} Options;

static SoundEngine sound_engine;
static InputState input_state; /* batch 13 key-state core */

static void audio_callback(void *userdata, Uint8 *stream,
                           int len)
{
    (void)userdata;
    sound_render(&sound_engine, (float *)stream,
                 len / (int)(2 * sizeof(float)));
}

static void usage(void)
{
    printf("usage: incoming [--app DIR] [--level N] [--version] "
           "[--list-levels]\n"
           "                [--frames N] [--screenshot FILE.ppm]\n"
           "                [--camera script|chase|cockpit] "
           "[--pilot]\n"
           "                [--width W] [--height H]\n"
           "                [--nosound] [--nocd] [--no3dsound]\n"
           "                [--audio-wav FILE] [--menu]\n"
           "                [--keys enter,down,...] [--save-dir DIR]\n"
           "                [--net-host|--net-join ADDR] "
           "[--net-name NAME] [--net-port N]\n"
           "                [--demo-record FILE] "
           "[--demo-play FILE] [--split]\n"
           "controls: arrows/WASD or mouse aim, LMB/Space fire,\n"
           "          RMB/Ctrl secondary, Q/E roll, "
           "PgUp/PgDn speed, Esc quit\n");
}

/* Scripted pilot (test harness bot, not game AI): aim the
 * hero at the nearest aliens-group object, fire when aligned
 * inside weapon range, hold secondary for the slave rack.
 * Same rules as tests/test_ian.c. */
static void pilot_input_hero(Vm *vm, VmObject *hero, int slot)
{
    VmObject *o, *best = NULL;
    double best_d = 0, delta[3], dir[3], right[3], dist, dot;
    int i;
    vm->input[slot].axis_x = 0;
    vm->input[slot].axis_y = 0;
    vm->input[slot].buttons = 0;
    if (!hero || hero->destroyed)
        return;
    for (o = vm->objects; o; o = o->next) {
        double dx, dy, dz, d;
        if (o->destroyed || !o->type || !o->type->group ||
            strcmp(o->type->group, "aliens") != 0)
            continue;
        dx = o->pos[0] - hero->pos[0];
        dy = o->pos[1] - hero->pos[1];
        dz = o->pos[2] - hero->pos[2];
        d = dx * dx + dy * dy + dz * dz;
        if (!best || d < best_d) {
            best = o;
            best_d = d;
        }
    }
    if (!best)
        return;
    for (i = 0; i < 3; i++)
        delta[i] = best->pos[i] - hero->pos[i];
    delta[1] = -delta[1];
    dist = sqrt(delta[0] * delta[0] + delta[1] * delta[1] +
                delta[2] * delta[2]);
    if (dist < 1)
        return;
    for (i = 0; i < 3; i++)
        dir[i] = delta[i] / dist;
    right[0] = hero->forward[1] * hero->up[2] -
               hero->forward[2] * hero->up[1];
    right[1] = hero->forward[2] * hero->up[0] -
               hero->forward[0] * hero->up[2];
    right[2] = hero->forward[0] * hero->up[1] -
               hero->forward[1] * hero->up[0];
    dot = dir[0] * hero->forward[0] + dir[1] * hero->forward[1] +
          dir[2] * hero->forward[2];
    vm->input[slot].axis_x =
        (dir[0] * right[0] + dir[1] * right[1] +
         dir[2] * right[2]) * 2;
    vm->input[slot].axis_y = (dir[1] - hero->forward[1] * dot) * 2;
    if (vm->input[slot].axis_x > 1) vm->input[slot].axis_x = 1;
    if (vm->input[slot].axis_x < -1) vm->input[slot].axis_x = -1;
    if (vm->input[slot].axis_y > 1) vm->input[slot].axis_y = 1;
    if (vm->input[slot].axis_y < -1) vm->input[slot].axis_y = -1;
    if (dot > 0.995 && dist < 18000)
        vm->input[slot].buttons |= VM_BTN_FIRE;
    if (best_d < 18000.0 * 18000.0)
        vm->input[slot].buttons |= VM_BTN_SECONDARY;
}

static void pilot_input(Vm *vm)
{
    VmObject *hero = vm_local_hero(vm);
    pilot_input_hero(vm, hero,
                     hero && hero->hero == 2 ? 1 : 0);
    /* Batch 66: split-screen pilot flies both craft. */
    if (vm->split_screen && vm->hero2)
        pilot_input_hero(vm, vm->hero2, 1);
}

static double clamp_axis(double v)
{
    return v < -1 ? -1 : v > 1 ? 1 : v;
}

/* Keyboard/mouse state -> VmInput.  Mouse motion accumulates
 * into mouse_axis and decays each frame, like a centred
 * stick returning to rest. */
static SDL_GameController *gamepad;
static SDL_GameController *gamepad2; /* batch 66 P2 */

static void human_input(Vm *vm, double mouse_axis[2],
                        const Menu *menu)
{
    /* Key state from the batch-13 input core, fed by SDL
     * key events (retail: DirectInput buffered poll).
     * Batch 18: axes/buttons come from the rebind pages;
     * speed keys are not in the retail binding rows and
     * stay fixed. */
    Uint32 mouse = SDL_GetMouseState(NULL, NULL);
    double ax = mouse_axis[0], ay = mouse_axis[1];
    unsigned buttons = 0;
    const int *kb = menu->kb_bindings;
    double sens = 0.5 + menu->options.sensitivity * 0.1;
#define KEY(sc) input_key_down(&input_state, sc)
#define BIND(i) KEY(kb[i])
    if (BIND(MENU_BIND_LEFT)) ax -= 1;
    if (BIND(MENU_BIND_RIGHT)) ax += 1;
    if (BIND(MENU_BIND_UP) || BIND(MENU_BIND_FORWARD))
        ay += 1;
    if (BIND(MENU_BIND_DOWN) || BIND(MENU_BIND_REVERSE))
        ay -= 1;
    if (BIND(MENU_BIND_ROT_LEFT))
        buttons |= VM_BTN_ROLL_NEG;
    if (BIND(MENU_BIND_ROT_RIGHT))
        buttons |= VM_BTN_ROLL_POS;
    if (KEY(SDL_SCANCODE_PAGEUP) || KEY(SDL_SCANCODE_EQUALS))
        buttons |= VM_BTN_SPEED_UP;
    if (KEY(SDL_SCANCODE_PAGEDOWN) || KEY(SDL_SCANCODE_MINUS))
        buttons |= VM_BTN_SPEED_DOWN;
    if (BIND(MENU_BIND_FIRE1))
        buttons |= VM_BTN_FIRE;
    if (BIND(MENU_BIND_FIRE2))
        buttons |= VM_BTN_SECONDARY;
#undef BIND
#undef KEY
    if (menu->options.controller == 2) {
        /* Mouse controller: 6 binding rows, values >=256
         * are buttons, below are keys. */
        static const int act[MENU_PTR_BINDINGS] = {
            VM_BTN_FIRE, VM_BTN_SECONDARY, 0, 0,
            VM_BTN_ROLL_NEG, VM_BTN_ROLL_POS
        };
        int i;
        for (i = 0; i < MENU_PTR_BINDINGS; i++) {
            int v = menu->mouse_bindings[i];
            int down = v >= 256
                ? (mouse & SDL_BUTTON(v - 255)) != 0
                : input_key_down(&input_state, v);
            if (!down)
                continue;
            if (i == 2) ay += 1;
            else if (i == 3) ay -= 1;
            else buttons |= (unsigned)act[i];
        }
        if (menu->options.flip_x) ax = -ax;
        if (menu->options.flip_y) ay = -ay;
    }
    if (menu->options.controller == 1 && gamepad) {
        /* Joystick via the batch-45 retail poll
         * (0x0043def0): SDL axes scaled to the retail
         * -1000..1000 range, dpad as POV hat, menu joy
         * bindings reordered to retail bit order
         * (fire/secondary/speed-up/speed-down/roll+/
         * roll-).  Axis mapping inference as before. */
        unsigned char jbtn[INPUT_JOY_BUTTONS];
        int povs[INPUT_JOY_POVS] = { -1, -1, -1, -1 };
        int bindings[6];
        int i, dx, dy;
        static const int order[6] = { 0, 1, 2, 3, 5, 4 };
        for (i = 0; i < INPUT_JOY_BUTTONS; i++)
            jbtn[i] = i < SDL_CONTROLLER_BUTTON_MAX &&
                SDL_GameControllerGetButton(
                    gamepad, (SDL_GameControllerButton)i);
        dx = SDL_GameControllerGetButton(
                 gamepad, SDL_CONTROLLER_BUTTON_DPAD_RIGHT) -
             SDL_GameControllerGetButton(
                 gamepad, SDL_CONTROLLER_BUTTON_DPAD_LEFT);
        dy = SDL_GameControllerGetButton(
                 gamepad, SDL_CONTROLLER_BUTTON_DPAD_DOWN) -
             SDL_GameControllerGetButton(
                 gamepad, SDL_CONTROLLER_BUTTON_DPAD_UP);
        if (dx || dy)
            povs[0] = dy < 0 ? (dx > 0 ? 4500 :
                                 dx < 0 ? 31500 : 0) :
                      dy > 0 ? (dx > 0 ? 13500 :
                                dx < 0 ? 22500 : 18000) :
                               (dx > 0 ? 9000 : 27000);
        for (i = 0; i < 6; i++) {
            int b = menu->joy_bindings[order[i]];
            bindings[i] = b >= 0 &&
                b < SDL_CONTROLLER_BUTTON_MAX ? 256 + b : -1;
        }
        input_force_set_gain(&input_state,
                             menu->options.force_strength *
                             1000);
        buttons |= input_joystick_poll(
            &input_state, 0,
            SDL_GameControllerGetAxis(
                gamepad, SDL_CONTROLLER_AXIS_LEFTX) *
                1000 / 32767,
            SDL_GameControllerGetAxis(
                gamepad, SDL_CONTROLLER_AXIS_LEFTY) *
                1000 / 32767,
            jbtn, povs, bindings);
        ax += input_state.joystick[0].axis_x * sens;
        ay += input_state.joystick[0].axis_y * sens;
        /* Force feedback (0x0043f0f0 dispatcher): fire /
         * secondary edges rumble via SDL (effect choice
         * and duration inference). */
        {
            static unsigned prev_bits;
            unsigned edge = buttons & ~prev_bits;
            int effect = edge & VM_BTN_FIRE ? 4 :
                         edge & VM_BTN_SECONDARY ? 8 : 0;
            if (effect &&
                input_force_trigger(
                    &input_state, effect, 0, 0,
                    menu->options.force_strength > 0)) {
                Uint16 mag = (Uint16)(
                    input_state.joystick[0].force_magnitude *
                    65535 / 10000);
                SDL_GameControllerRumble(gamepad, mag, mag,
                                         100);
            }
            prev_bits = buttons;
        }
    } else if (menu->options.controller == 2) {
        ax *= sens;
        ay *= sens;
    }
    {
        VmObject *lh = vm_local_hero(vm);
        int slot = lh && lh->hero == 2 ? 1 : 0;
        vm->input[slot].axis_x = clamp_axis(ax);
        vm->input[slot].axis_y = clamp_axis(ay);
        vm->input[slot].buttons = buttons;
    }
    mouse_axis[0] *= 0.7;
    mouse_axis[1] *= 0.7;
}

/* Player-2 input (batch 66/67): per-player config from
 * the controls hub (player 2 set).  Keyboard type uses
 * kb2_bindings (defaults are the batch-66 IJKL cluster:
 * I/K pitch-throttle, J/L yaw, U/O roll, RShift fire,
 * RCtrl secondary, [ ] forward/reverse = speed);
 * mouse type uses mouse2_bindings + flip2 (single mouse
 * shared with P1 — deviation); joystick type uses the
 * second gamepad with joy2_bindings. */
static void human_input2(Vm *vm, const Menu *menu)
{
    double ax = 0, ay = 0;
    unsigned buttons = 0;
    if (menu->controller2 == 0) {
        const int *kb = menu->kb2_bindings;
#define KEY2(i) input_key_down(&input_state, kb[i])
        if (KEY2(MENU_BIND_LEFT)) ax -= 1;
        if (KEY2(MENU_BIND_RIGHT)) ax += 1;
        if (KEY2(MENU_BIND_UP)) ay += 1;
        if (KEY2(MENU_BIND_DOWN)) ay -= 1;
        if (KEY2(MENU_BIND_FORWARD))
            buttons |= VM_BTN_SPEED_UP;
        if (KEY2(MENU_BIND_REVERSE))
            buttons |= VM_BTN_SPEED_DOWN;
        if (KEY2(MENU_BIND_ROT_LEFT))
            buttons |= VM_BTN_ROLL_NEG;
        if (KEY2(MENU_BIND_ROT_RIGHT))
            buttons |= VM_BTN_ROLL_POS;
        if (KEY2(MENU_BIND_FIRE1)) buttons |= VM_BTN_FIRE;
        if (KEY2(MENU_BIND_FIRE2))
            buttons |= VM_BTN_SECONDARY;
#undef KEY2
    } else if (menu->controller2 == 2) {
        Uint32 mouse = SDL_GetMouseState(NULL, NULL);
        static const int act[MENU_PTR_BINDINGS] = {
            VM_BTN_FIRE, VM_BTN_SECONDARY, 0, 0,
            VM_BTN_ROLL_NEG, VM_BTN_ROLL_POS
        };
        int i;
        for (i = 0; i < MENU_PTR_BINDINGS; i++) {
            int v = menu->mouse2_bindings[i];
            int down = v >= 256
                ? (mouse & SDL_BUTTON(v - 255)) != 0
                : input_key_down(&input_state, v);
            if (!down)
                continue;
            if (i == 2) ay += 1;
            else if (i == 3) ay -= 1;
            else buttons |= (unsigned)act[i];
        }
        if (menu->flip2_x) ax = -ax;
        if (menu->flip2_y) ay = -ay;
    }
    if (menu->controller2 == 1 && gamepad2) {
        int gx = SDL_GameControllerGetAxis(
            gamepad2, SDL_CONTROLLER_AXIS_LEFTX);
        int gy = SDL_GameControllerGetAxis(
            gamepad2, SDL_CONTROLLER_AXIS_LEFTY);
        static const int act[MENU_PTR_BINDINGS] = {
            VM_BTN_FIRE, VM_BTN_SECONDARY,
            VM_BTN_SPEED_UP, VM_BTN_SPEED_DOWN,
            VM_BTN_ROLL_NEG, VM_BTN_ROLL_POS
        };
        int i;
        if (gx > 6000 || gx < -6000) ax += gx / 32767.0;
        if (gy > 6000 || gy < -6000) ay -= gy / 32767.0;
        for (i = 0; i < MENU_PTR_BINDINGS; i++) {
            int b = menu->joy2_bindings[i];
            if (b >= 0 && b < SDL_CONTROLLER_BUTTON_MAX &&
                SDL_GameControllerGetButton(
                    gamepad2, (SDL_GameControllerButton)b))
                buttons |= (unsigned)act[i];
        }
    }
    vm->input[1].axis_x = clamp_axis(ax);
    vm->input[1].axis_y = clamp_axis(ay);
    vm->input[1].buttons = buttons;
}

/* Camera for this frame: script camera state by default;
 * chase/cockpit are presentation overrides using the retail
 * chase constants (2500 behind, 1400 above, batch 7). */
static void frame_camera(const Options *opt, Vm *vm,
                         double pos[3], double fwd[3],
                         double up[3], const VmObject **hide)
{
    int i;
    *hide = NULL;
    if (opt->camera == 1 && vm_local_hero(vm)) {
        VmObject *hero = vm_local_hero(vm);
        double d[3], len;
        pos[0] = hero->pos[0] - hero->forward[0] * 2500;
        pos[1] = hero->pos[1] + hero->forward[1] * 2500 -
                 1400;
        pos[2] = hero->pos[2] - hero->forward[2] * 2500;
        for (i = 0; i < 3; i++)
            d[i] = hero->pos[i] - pos[i];
        d[1] = -d[1];
        len = sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        for (i = 0; i < 3; i++)
            fwd[i] = len > 0 ? d[i] / len : 0;
        up[0] = 0; up[1] = 1; up[2] = 0;
        return;
    }
    if (opt->camera == 2 && vm_local_hero(vm)) {
        VmObject *hero = vm_local_hero(vm);
        for (i = 0; i < 3; i++) {
            pos[i] = hero->pos[i];
            fwd[i] = hero->forward[i];
            up[i] = hero->up[i];
        }
        *hide = vm_local_hero(vm);
        return;
    }
    for (i = 0; i < 3; i++) {
        pos[i] = vm->camera.pos[i];
        fwd[i] = vm->camera.forward[i];
        up[i] = vm->camera.up[i];
    }
    if (vm->camera.mode == 1 || vm->camera.mode == 14)
        *hide = vm_local_hero(vm);
}


/* Split-screen camera for one hero (batch 66): cockpit
 * for gun craft, chase otherwise (retail cam_mode via
 * 0x00429e60 constants 2500 behind / 1400 above;
 * camera user 0/user 1 cockpit in asc/multi mdl files).
 * --camera chase|cockpit overrides both halves. */
static void hero_camera(const Options *opt, VmObject *hero,
                        double pos[3], double fwd[3],
                        double up[3], const VmObject **hide)
{
    int i, cockpit;
    *hide = NULL;
    if (!hero) {
        pos[0] = pos[1] = pos[2] = 0;
        fwd[0] = fwd[1] = 0; fwd[2] = 1;
        up[0] = up[2] = 0; up[1] = 1;
        return;
    }
    cockpit = opt->camera == 2 ||
        (opt->camera == 0 && hero->type &&
         hero->type->has_dynamics &&
         hero->type->dyn.kind == DYN_GUN);
    if (cockpit) {
        for (i = 0; i < 3; i++) {
            pos[i] = hero->pos[i];
            fwd[i] = hero->forward[i];
            up[i] = hero->up[i];
        }
        *hide = hero;
        return;
    }
    {
        double d[3], len;
        pos[0] = hero->pos[0] - hero->forward[0] * 2500;
        pos[1] = hero->pos[1] + hero->forward[1] * 2500 -
                 1400;
        pos[2] = hero->pos[2] - hero->forward[2] * 2500;
        for (i = 0; i < 3; i++)
            d[i] = hero->pos[i] - pos[i];
        d[1] = -d[1];
        len = sqrt(d[0] * d[0] + d[1] * d[1] + d[2] * d[2]);
        for (i = 0; i < 3; i++)
            fwd[i] = len > 0 ? d[i] / len : 0;
        up[0] = 0; up[1] = 1; up[2] = 0;
    }
}

/* ---- menu shell (batch 12, docs/MENU.md) ---- */

typedef struct {
    Options *opt;
    LevelList *levels;
    Menu menu;
    LevelInstance inst;
    int has_inst;
    int current_level;
    LevelInstance backdrop;   /* asc/setup attract scene */
    int has_backdrop;
    VmObject *rage[4];        /* intro RAGE logo (batch 69) */
    int state;                /* 0 menu, 1 playing */
    int attract_demo;         /* batch 65: PAD playback */
    int attract_cycle;        /* next demo level 0..5 */
    int attract_tries;        /* failed starts this idle */
    NetSession *net;          /* batch 16, may be NULL */
    RenderSettings render_settings; /* batch 18 video page */
    MenuTextEdit chat_edit;
    int chat_open;
    int chat_seen;
    int map_down_x, map_down_y; /* battlescape click/drag */
    char err[512];
} App;

/* Intro RAGE logo (batch 69): retail menu init writes
 * bytes fa fb fc fd, intro case 1 eases the logo struct
 * along the waypoint path and 0x0046d170 creates rage0..3
 * glyph bodies camera-relative, 140 units ahead
 * (0x0046cfa0).  Pen: centred, width = model bbox x
 * extent + 1 - 10 per glyph, pen direction
 * (cos(ang2)cos(ang1)+0.2, sin(ang2), sin(ang1)).
 * Ours: four inert objects in the backdrop VM, placed
 * each intro frame; hidden off the intro screen. */
static void update_intro_logo(App *app, const double cam[3],
                              const double fwd[3],
                              const double up[3])
{
    static const char *names[4] = {
        "rage0", "rage1", "rage2", "rage3"
    };
    double right[3], widths[4], total = 0, pen;
    double dir[3], cfwd[3], cup[3], len;
    const double *pos = app->menu.intro_cam_pos;
    const double *ang = app->menu.intro_cam_ang;
    int i, k, show = app->menu.screen == MENU_SCREEN_INTRO;
    if (!app->has_backdrop)
        return;
    for (i = 0; i < 4; i++) {
        if (!app->rage[i]) {
            app->rage[i] = vm_create_object(
                &app->backdrop.vm, names[i], NULL, 0);
            if (app->rage[i])
                app->rage[i]->inert = 1;
        }
        if (app->rage[i])
            app->rage[i]->destroyed = !show;
    }
    if (!show)
        return;
    len = sqrt(fwd[0] * fwd[0] + fwd[1] * fwd[1] +
               fwd[2] * fwd[2]);
    if (len < 1e-9)
        return;
    for (k = 0; k < 3; k++)
        cfwd[k] = fwd[k] / len;
    len = sqrt(up[0] * up[0] + up[1] * up[1] +
               up[2] * up[2]);
    if (len < 1e-9)
        return;
    for (k = 0; k < 3; k++)
        cup[k] = up[k] / len;
    right[0] = cup[1] * cfwd[2] - cup[2] * cfwd[1];
    right[1] = cup[2] * cfwd[0] - cup[0] * cfwd[2];
    right[2] = cup[0] * cfwd[1] - cup[1] * cfwd[0];
    len = sqrt(right[0] * right[0] + right[1] * right[1] +
               right[2] * right[2]);
    if (len < 1e-9)
        return;
    for (k = 0; k < 3; k++)
        right[k] /= len;
    /* Re-orthogonalise up like the renderer. */
    cup[0] = cfwd[1] * right[2] - cfwd[2] * right[1];
    cup[1] = cfwd[2] * right[0] - cfwd[0] * right[2];
    cup[2] = cfwd[0] * right[1] - cfwd[1] * right[0];
    for (i = 0; i < 4; i++) {
        VmType *t = vm_types_find(app->backdrop.vm.types,
                                  names[i]);
        widths[i] = t && t->has_bounds
            ? (t->bounds_max[0] - t->bounds_min[0]) - 9
            : 15;
        if (widths[i] < 1)
            widths[i] = 1;
        total += widths[i];
    }
    dir[0] = cos(ang[2]) * cos(ang[1]) + 0.2;
    dir[1] = sin(ang[2]);
    dir[2] = sin(ang[1]);
    pen = -total * 0.5;
    for (i = 0; i < 4; i++) {
        VmObject *o = app->rage[i];
        double local[3];
        if (!o)
            continue;
        pen += widths[i] * 0.5;
        for (k = 0; k < 3; k++)
            local[k] = pos[k] + pen * dir[k];
        pen += widths[i] * 0.5;
        for (k = 0; k < 3; k++)
            o->pos[k] = cam[k] + right[k] * local[0] -
                        cup[k] * local[1] +
                        cfwd[k] * (140.0 + local[2]);
        /* Glyph orientation: face the camera, rolled by
         * ang[2] (retail euler compose simplified). */
        for (k = 0; k < 3; k++) {
            o->forward[k] = -cfwd[k];
            o->up[k] = cup[k] * cos(ang[2]) +
                       right[k] * sin(ang[2]);
        }
        o->has_forward = 1;
    }
}

static void apply_options(App *app)
{
    MenuOptions *o = &app->menu.options;
    sound_engine.enabled = o->sound && !app->opt->nosound;
    sound_engine.music_enabled = o->music && !app->opt->nocd;
    sound_engine.positional = o->sound3d &&
                              !app->opt->no3dsound;
    sound_engine.speech_enabled = o->speech;
    /* Retail volume table 0x004c6338 (batch 60) with
     * our 0.5 headroom (inference). */
    sound_engine.master_gain =
        0.5 * sound_sfx_volume_gain(o->sfx_volume);
    sound_set_speaker_config(&sound_engine,
                             o->speaker_type,
                             o->speaker_geometry);
    if (app->has_inst) {
        app->inst.vm.present.music_enabled =
            sound_engine.music_enabled;
        /* Menu difficulty honoured as in campaign mode
         * (0x004493e0; mode/flags not tracked per level). */
        app->inst.vm.difficulty =
            vm_select_difficulty(1, o->difficulty, 0, 0);
        /* Timed modes (bodycount/defence/teamplay) arm
         * the create-page time limit (0x0045de90). */
        if (app->menu.mode >= 3 &&
            app->inst.vm.game_time_limit == 0)
            vm_set_game_time_limit(
                &app->inst.vm,
                menu_create_minutes(&app->menu));
    }
    {
        RenderSettings *rs = &app->render_settings;
        memset(rs, 0, sizeof *rs);
        rs->focal_px = 512;
        rs->fog_near = 13000;
        rs->fog_far = 22000;
        rs->near_plane = 1;
        rs->draw_distance = o->detail ? 20500 : 16000;
        rs->fog = o->video_fog ? 1 : -1;
        rs->shadows = o->video_shadows ? 1 : -1;
        rs->sky = o->video_sky ? 1 : -1;
        rs->lensflare = o->video_lensflare ? 1 : -1;
        rs->lighting = o->video_lighting ? 1 : -1;
        /* Retail single-dash switches force off (batch 51). */
        if (app->opt->nofog) rs->fog = -1;
        if (app->opt->noshadows) rs->shadows = -1;
        if (app->opt->nosky) rs->sky = -1;
        if (app->opt->nolensflare) rs->lensflare = -1;
        /* Retail terrain detail (batch 24): high unless
         * toggle off AND controls locked; -1 = toggle
         * off here, renderer applies the lock gate. */
        rs->detail = o->detail ? 1 : -1;
        rs->gamma_rgb[0] = o->gamma_rgb[0];
        rs->gamma_rgb[1] = o->gamma_rgb[1];
        rs->gamma_rgb[2] = o->gamma_rgb[2];
        /* Separate bilinear/trilinear toggles (batch
         * 60): trilinear -> filter 6, else bilinear ->
         * 2, else nearest 1.  Batch 68 mip chain: mip
         * alone -> 4 (mip-linear), mip + bilinear -> 6
         * (the menu interaction also sets trilinear). */
        rs->filter_mode = o->video_trilinear ||
                                  (o->video_mip &&
                                   o->video_bilinear)
                              ? 6
                          : o->video_mip ? 4
                          : o->video_bilinear ? 2 : 1;
        /* Typed render cheats (batch 42 values): wire sets
         * fill 2, flat sets shade 1, gouraud shade 2. */
        if (app->menu.cheat_render_mode == 2)
            rs->fill_mode = 2;
        else if (app->menu.cheat_render_mode == 1)
            rs->shade_mode = 1;
        else if (app->menu.cheat_render_mode == 3)
            rs->shade_mode = 2;
    }
}

static int start_level(App *app, int level)
{
    const LevelEntry *entry = levels_find(app->levels, level);
    if (!entry) {
        fprintf(stderr, "level %d not in levels.txt\n", level);
        return 0;
    }
    if (app->has_inst) {
        level_free(&app->inst);
        app->has_inst = 0;
    }
    memset(&app->inst, 0, sizeof app->inst);
    if (!level_load(app->opt->app_root, entry, &app->inst,
                    app->err, sizeof app->err)) {
        fprintf(stderr, "level %d: %s\n", level, app->err);
        level_free(&app->inst);
        return 0;
    }
    app->has_inst = 1;
    app->current_level = level;
    sound_free(&sound_engine);
    sound_init(&sound_engine, app->opt->app_root);
    sound_register_types(&sound_engine, &app->inst.types);
    app->inst.vm.fire = sound_fire_hook;
    app->inst.vm.fire_ctx = &sound_engine;
    if (app->net)
        net_attach(&app->inst.vm, app->net);
    /* Split-screen local 2P (batch 66): menu split row
     * or --split; hero2 comes from the mission script. */
    if (!app->net &&
        (app->opt->split || app->menu.split_screen)) {
        vm_set_split_screen(&app->inst.vm, 1);
        printf("split-screen: hero2 %s\n",
               app->inst.vm.hero2 ? "spawned by script"
                                  : "not in this level");
    }
    /* Typed cheat codes (0x0044b000): flags/gravity
     * carry into the mission. */
    app->inst.vm.cheats |= app->menu.cheat_flags;
    if (app->menu.cheat_gravity != 0.0)
        app->inst.vm.gravity = app->menu.cheat_gravity;
    apply_options(app);
    app->state = 1;
    app->menu.in_game = 1;
    printf("level %d: %s + %s; types %d sound %d sfx\n",
           level, entry->odl, entry->mdl,
           app->inst.types.ntypes, sound_engine.nentries);
    return 1;
}

static void write_snapshot(App *app, const char *path)
{
    Vm *vm = &app->inst.vm;
    /* Batch 57: full mid-phase state (own format v2;
     * retail store.lev is a raw global dump).  The header
     * lines keep the slot-census keys readable. */
    if (vm_snapshot_write(path, vm, app->current_level))
        printf("snapshot %s level %d phase %ld score %ld\n",
               path, app->current_level,
               vm->present.phase_count, vm->present.score);
}

/* Load a snapshot file: fresh level load, then restore
 * the captured mid-phase state over it (retail slot load
 * 0x00487b30 shape).  Falls back to the batch-12 header
 * restore for v1 files.  Returns 1 when a level started. */
static int load_snapshot(App *app, const char *path)
{
    MenuSnapshot snap;
    int level = -1;
    if (vm_snapshot_peek(path, &level, NULL, NULL)) {
        if (!start_level(app, level))
            return 0;
        if (vm_snapshot_read(path, &app->inst.vm, NULL)) {
            printf("snapshot restored %s level %d "
                   "frame %ld score %ld\n",
                   path, level, app->inst.vm.framecount,
                   app->inst.vm.present.score);
            return 1;
        }
        fprintf(stderr, "snapshot %s: restore failed, "
                        "level restarted\n", path);
        return 1;
    }
    if (!menu_snapshot_read(path, &snap))
        return 0;
    if (!start_level(app, snap.level))
        return 0;
    {
        Vm *vm = &app->inst.vm;
        vm->present.score = snap.score;
        vm->present.phase_count = snap.phase_count;
        if (vm->hero && snap.hero_hp > 0) {
            int i;
            vm->hero->hitpoints = snap.hero_hp;
            for (i = 0; i < 3; i++)
                vm->hero->pos[i] = snap.hero_pos[i];
        }
    }
    return 1;
}

/* Returns 1 to quit. */

/* Attract demo (batches 65/69): sequencer page 20
 * runs intro -> credits -> high scores -> demo;
 * demo levels cycle 0..5 (PAD0..PAD5, counter wrap
 * >5 at 0x004ba7cc), demo end restarts the sequence,
 * any input exits to the saved menu page. */
static void exit_attract_demo(App *app, int restart)
{
    app->attract_demo = 0;
    app->state = 0;
    app->attract_tries = 0;
    app->menu.attract_demo_ready = 0;
    if (restart && app->menu.attract_active) {
        app->menu.attract_step = 1;
        app->menu.attract_frames = 0;
        app->menu.screen = MENU_SCREEN_INTRO;
    } else {
        app->menu.idle_frames = 0;
        menu_frame_step(&app->menu, 1);
    }
}

static int start_attract_demo(App *app, Demo *demo)
{
    int level = app->attract_cycle % 6;
    char path[1024];
    int n;
    app->attract_cycle++;
    snprintf(path, sizeof path, "%s/asc/pads/PAD%d.CTL",
             app->opt->app_root, level);
    n = demo_load(demo, path);
    if (n <= 0) {
        snprintf(path, sizeof path,
                 "%s/asc/pads/Pad%d.ctl",
                 app->opt->app_root, level);
        n = demo_load(demo, path);
    }
    if (n <= 0 || !start_level(app, level))
        return 0;
    app->current_level = level;
    app->state = 1;
    app->attract_demo = 1;
    printf("attract demo level %d: %d records\n", level, n);
    return 1;
}

static int handle_action(App *app, MenuAction act)
{
    char path[1024];
    switch (act) {
    case MENU_ACTION_QUIT:
        menu_save_config(&app->menu);
        return 1;
    case MENU_ACTION_START_LEVEL:
        start_level(app, app->menu.pending_level);
        break;
    case MENU_ACTION_RESUME:
        app->state = 1;
        break;
    case MENU_ACTION_SAVE_SLOT:
        menu_slot_path(&app->menu, app->menu.pending_slot,
                       path, sizeof path);
        write_snapshot(app, path);
        menu_refresh_slots(&app->menu);
        app->menu.screen = MENU_SCREEN_PAUSE;
        app->menu.selection = 0;
        break;
    case MENU_ACTION_LOAD_SLOT:
        menu_slot_path(&app->menu, app->menu.pending_slot,
                       path, sizeof path);
        load_snapshot(app, path);
        break;
    case MENU_ACTION_OPTIONS_CHANGED:
        apply_options(app);
        break;
    case MENU_ACTION_NET_HOST:
    case MENU_ACTION_NET_JOIN: {
        char nerr[160] = "";
        if (app->net) {
            net_free(app->net);
            app->net = NULL;
        }
        app->net = act == MENU_ACTION_NET_HOST
            ? net_host(app->menu.player_name,
                       app->menu.pending_level,
                       app->menu.net_port, nerr, sizeof nerr)
            : net_join(app->menu.player_name,
                       app->menu.pending_level,
                       app->menu.net_address,
                       app->menu.net_port, nerr, sizeof nerr);
        if (!app->net) {
            fprintf(stderr, "net: %s\n", nerr);
            break;
        }
        printf("net %s level %d port %d\n",
               act == MENU_ACTION_NET_HOST ? "host" : "join",
               app->menu.pending_level,
               net_local_port(app->net));
        start_level(app, app->menu.pending_level);
        break;
    }
    default:
        break;
    }
    return 0;
}

static int parse_key_name(const char *s, size_t n, MenuKey *key)
{
    if (n == 5 && strncmp(s, "enter", 5) == 0)
        *key = MENU_KEY_ENTER;
    else if (n == 4 && strncmp(s, "down", 4) == 0)
        *key = MENU_KEY_DOWN;
    else if (n == 2 && strncmp(s, "up", 2) == 0)
        *key = MENU_KEY_UP;
    else if (n == 4 && strncmp(s, "left", 4) == 0)
        *key = MENU_KEY_LEFT;
    else if (n == 5 && strncmp(s, "right", 5) == 0)
        *key = MENU_KEY_RIGHT;
    else if (n == 4 && strncmp(s, "back", 4) == 0)
        *key = MENU_KEY_BACK;
    else
        return 0;
    return 1;
}


/* ---- game-data location (batch 17) --------------------------
 * The game data is the user's own copy; nothing ships with
 * this build.  A data root is a directory containing
 * asc/levels.txt (the GOG install root has that shape, as
 * does an extracted app/ tree).  Search order:
 *   --app DIR, $INCOMING_DATA, $INCOMING_APP (legacy),
 *   ./app, ./data/extracted/app, ./Incoming,
 *   <exe dir>/app, <exe dir>, common GOG install paths.
 * A candidate may also be a parent of app/ or of
 * data/extracted/app.  Returns a malloc'd path or NULL
 * (tried paths are printed to stderr). */
#define INCOMING_VERSION "0.1.0"

static int data_root_ok(const char *dir)
{
    char path[1024];
    FILE *f;
    if (!dir || !*dir || strlen(dir) > 900)
        return 0;
    snprintf(path, sizeof path, "%s/asc/levels.txt", dir);
    f = fopen(path, "rb");
    if (!f)
        return 0;
    fclose(f);
    return 1;
}

static char *try_data_dir(const char *dir, int verbose)
{
    static const char *suffixes[] = {
        "", "/app", "/extracted/app",
        "/data/extracted/app", NULL
    };
    int i;
    if (!dir || !*dir)
        return NULL;
    for (i = 0; suffixes[i]; i++) {
        char cand[1024];
        snprintf(cand, sizeof cand, "%s%s", dir, suffixes[i]);
        if (data_root_ok(cand)) {
            size_t n = strlen(cand) + 1;
            char *out = malloc(n);
            if (out)
                memcpy(out, cand, n);
            return out;
        }
        if (verbose)
            fprintf(stderr, "  tried %s\n", cand);
    }
    return NULL;
}

static char *resolve_data_root(const char *explicit_dir)
{
    char *found;
    char *base;
    const char *env;
    static const char *rel[] = {
        "app", "data/extracted/app", "Incoming", ".", NULL
    };
#ifdef _WIN32
    static const char *gog[] = {
        "C:/GOG Games/Incoming",
        "C:/Program Files (x86)/GOG Galaxy/Games/Incoming",
        "C:/Program Files/GOG Galaxy/Games/Incoming",
        NULL
    };
#else
    static const char *gog[] = {
        /* GOG under Wine / Heroic-style layouts */
        NULL
    };
#endif
    int i;
    if (explicit_dir) {
        found = try_data_dir(explicit_dir, 0);
        if (found)
            return found;
        fprintf(stderr,
                "--app %s: no asc/levels.txt there "
                "(or under app/)\n", explicit_dir);
        return NULL;
    }
    env = getenv("INCOMING_DATA");
    if (!env)
        env = getenv("INCOMING_APP");
    if (env) {
        found = try_data_dir(env, 0);
        if (found)
            return found;
        fprintf(stderr,
                "INCOMING_DATA=%s: no asc/levels.txt there\n",
                env);
        return NULL;
    }
    for (i = 0; rel[i]; i++)
        if ((found = try_data_dir(rel[i], 0)) != NULL)
            return found;
    base = SDL_GetBasePath();
    if (base) {
        /* strip trailing slash for tidy joins */
        size_t n = strlen(base);
        while (n > 1 && (base[n - 1] == '/' ||
                         base[n - 1] == '\\'))
            base[--n] = '\0';
        found = try_data_dir(base, 0);
        SDL_free(base);
        if (found)
            return found;
    }
    for (i = 0; gog[i]; i++)
        if ((found = try_data_dir(gog[i], 0)) != NULL)
            return found;
#ifndef _WIN32
    {
        const char *home = getenv("HOME");
        if (home) {
            char cand[1024];
            snprintf(cand, sizeof cand,
                     "%s/.wine/drive_c/GOG Games/Incoming",
                     home);
            if ((found = try_data_dir(cand, 0)) != NULL)
                return found;
            snprintf(cand, sizeof cand, "%s/GOG Games/Incoming",
                     home);
            if ((found = try_data_dir(cand, 0)) != NULL)
                return found;
        }
    }
#endif
    fprintf(stderr,
        "game data not found.  This build ships no game "
        "assets;\npoint it at your own copy of Incoming "
        "(GOG install dir or extracted app tree):\n"
        "  incoming --app \"C:/GOG Games/Incoming\"\n"
        "  INCOMING_DATA=/path/to/Incoming incoming\n"
        "  or put/symlink the game files in ./app\n"
        "(looked for asc/levels.txt in ./app, "
        "./data/extracted/app,\n ./Incoming, the executable "
        "directory, and common GOG paths)\n");
    return NULL;
}

int main(int argc, char **argv)
{
    Options opt;
    LevelList levels;
    App app;
    SDL_Window *window = NULL;
    SDL_Renderer *renderer = NULL;
    SDL_Texture *texture = NULL;
    SDL_AudioDeviceID audio_dev = 0;
    float *wav_buf = NULL;
    long wav_frames = 0, wav_cap = 0;
    RenderImage img, backdrop_img;
    RenderStats stats;
    double mouse_axis[2] = { 0, 0 };
    long frame = 0;
    Demo demo;
    demo_init(&demo);
    int quit = 0, i, rc = 1;
    const char *keys_cursor = NULL;
    long next_key_frame = 5;

    memset(&opt, 0, sizeof opt);
    memset(&app, 0, sizeof app);
    memset(&img, 0, sizeof img);
    memset(&backdrop_img, 0, sizeof backdrop_img);
    opt.app_root = NULL;   /* resolved after arg parse */
    opt.level = 0;
    opt.width = 640;
    opt.height = 480;
    opt.save_dir = "save";
    opt.net_port = NET_DEFAULT_PORT;
    opt.net_addr = "127.0.0.1";
    memset(&opt.switches, 0, sizeof opt.switches);
    render_switches_defaults(&opt.switches);
    for (i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--app") == 0 && i + 1 < argc)
            opt.app_root = argv[++i];
        else if (strcmp(argv[i], "--level") == 0 && i + 1 < argc) {
            opt.level = atoi(argv[++i]);
            opt.level_given = 1;
        } else if (strcmp(argv[i], "--list-levels") == 0)
            opt.list_levels = 1;
        else if (strcmp(argv[i], "--frames") == 0 && i + 1 < argc)
            opt.frames = atol(argv[++i]);
        else if (strcmp(argv[i], "--screenshot") == 0 &&
                 i + 1 < argc)
            opt.screenshot = argv[++i];
        else if (strcmp(argv[i], "--camera") == 0 && i + 1 < argc) {
            const char *c = argv[++i];
            opt.camera = strcmp(c, "chase") == 0 ? 1
                         : strcmp(c, "cockpit") == 0 ? 2 : 0;
        } else if (strcmp(argv[i], "--pilot") == 0)
            opt.pilot = 1;
        else if (strcmp(argv[i], "--split") == 0)
            opt.split = 1; /* batch 66 */
        else if (strcmp(argv[i], "--width") == 0 && i + 1 < argc) {
            opt.width = atoi(argv[++i]);
            opt.width_given = 1;
        } else if (strcmp(argv[i], "--height") == 0 &&
                   i + 1 < argc) {
            opt.height = atoi(argv[++i]);
            opt.width_given = 1;
        }
        else if (strcmp(argv[i], "--nosound") == 0)
            opt.nosound = 1;
        else if (strcmp(argv[i], "--nocd") == 0)
            opt.nocd = 1;
        else if (strcmp(argv[i], "--no3dsound") == 0)
            opt.no3dsound = 1;
        else if (strcmp(argv[i], "--audio-wav") == 0 &&
                 i + 1 < argc)
            opt.audio_wav = argv[++i];
        else if (strcmp(argv[i], "--menu") == 0)
            opt.menu = 1;
        else if (strcmp(argv[i], "--keys") == 0 && i + 1 < argc)
            opt.keys = argv[++i];
        else if (strcmp(argv[i], "--save-dir") == 0 &&
                 i + 1 < argc)
            opt.save_dir = argv[++i];
        else if (strcmp(argv[i], "--net-host") == 0)
            opt.net_mode = 1;
        else if (strcmp(argv[i], "--net-join") == 0 &&
                 i + 1 < argc) {
            opt.net_mode = 2;
            opt.net_addr = argv[++i];
        } else if (strcmp(argv[i], "--net-name") == 0 &&
                   i + 1 < argc)
            opt.net_name = argv[++i];
        else if (strcmp(argv[i], "--net-port") == 0 &&
                 i + 1 < argc)
            opt.net_port = atoi(argv[++i]);
        else if (strcmp(argv[i], "--demo-record") == 0 &&
                 i + 1 < argc)
            opt.demo_record = argv[++i];
        else if (strcmp(argv[i], "--demo-play") == 0 &&
                 i + 1 < argc)
            opt.demo_play = argv[++i];
        else if (strcmp(argv[i], "--version") == 0) {
            printf("incoming-decomp %s (clean-room; "
                   "user-supplied game data)\n",
                   INCOMING_VERSION);
            return 0;
        } else if (argv[i][0] == '-' && argv[i][1] != '-' &&
                   argv[i][1] != '\0' &&
                   render_parse_switch(&opt.switches,
                                       argv[i] + 1)) {
            /* retail single-dash switch (0x00424ff0) */
        } else if (strcmp(argv[i], "--help") == 0) {
            usage();
            return 0;
        } else {
            fprintf(stderr, "unknown argument: %s\n", argv[i]);
            usage();
            return 2;
        }
    }
    render_switches_finish(&opt.switches);
    if (!(opt.switches.features & 8u))
        opt.nosound = 1;
    if (!(opt.switches.features & 0x10u))
        opt.no3dsound = 1;
    if (opt.switches.disable & 0x40u)
        opt.nocd = 1;
    opt.nofog = (opt.switches.disable & 1u) != 0;
    opt.noshadows = (opt.switches.disable & 0x20u) != 0;
    opt.nosky = !(opt.switches.features & 4u);
    opt.nolensflare = !(opt.switches.features & 2u);
    if (opt.width < 64 || opt.height < 64) {
        fprintf(stderr, "window too small\n");
        return 2;
    }

    {
        static char *resolved;
        resolved = resolve_data_root(opt.app_root);
        if (!resolved)
            return 1;
        opt.app_root = resolved;
    }
    if (!levels_load(opt.app_root, &levels, app.err,
                     sizeof app.err)) {
        fprintf(stderr, "%s\n", app.err);
        return 1;
    }
    if (opt.list_levels) {
        for (i = 0; i < levels.nentries; i++)
            printf("level %-4d odl=%s mdl=%s\n",
                   levels.entries[i].level,
                   levels.entries[i].odl ? levels.entries[i].odl
                                         : "-",
                   levels.entries[i].mdl ? levels.entries[i].mdl
                                         : "-");
        levels_free(&levels);
        return 0;
    }

    SDL_SetMainReady();
    SDL_StartTextInput();
    app.opt = &opt;
    app.levels = &levels;
    app.current_level = -1;
    if (!menu_init(&app.menu, opt.app_root, opt.save_dir))
        fprintf(stderr, "menu.txt not loaded (continuing)\n");
    sound_init(&sound_engine, opt.app_root);
    apply_options(&app);

    /* Boot: menu by default; --level/--pilot skip straight
     * into the phase (batch 9 behaviour, headless smoke). */
    if (opt.net_mode) {
        char nerr[160] = "";
        if (!opt.level_given)
            opt.level = 300;
        app.net = opt.net_mode == 1
            ? net_host(opt.net_name ? opt.net_name
                                    : app.menu.player_name,
                       opt.level, opt.net_port,
                       nerr, sizeof nerr)
            : net_join(opt.net_name ? opt.net_name
                                    : app.menu.player_name,
                       opt.level, opt.net_addr, opt.net_port,
                       nerr, sizeof nerr);
        if (!app.net) {
            fprintf(stderr, "net: %s\n", nerr);
            return 1;
        }
        printf("net %s level %d port %d\n",
               opt.net_mode == 1 ? "host" : "join", opt.level,
               net_local_port(app.net));
    }
    if (opt.menu || (!opt.level_given && !opt.pilot &&
                     !opt.net_mode)) {
        LevelEntry setup;
        app.state = 0;
        menu_show_main(&app.menu);
        /* Attract-scene backdrop: asc/setup (inference that
         * retail menus sit over this scene). */
        memset(&setup, 0, sizeof setup);
        setup.level = -1;
        setup.odl = "asc\\setup\\setup.odl";
        setup.wdl = "asc\\setup\\setup.wdl";
        setup.mdl = "asc\\setup\\setup.mdl";
        if (level_load(opt.app_root, &setup, &app.backdrop,
                       app.err, sizeof app.err)) {
            app.has_backdrop = 1;
            printf("menu backdrop: setup scene, %d types\n",
                   app.backdrop.types.ntypes);
        } else {
            fprintf(stderr, "setup backdrop: %s\n", app.err);
            level_free(&app.backdrop);
        }
    } else {
        if (!start_level(&app, opt.level))
            goto done;
    }
    keys_cursor = opt.keys;
    if (opt.demo_play) {
        int n = demo_load(&demo, opt.demo_play);
        if (n < 0) {
            fprintf(stderr, "demo: cannot load %s\n",
                    opt.demo_play);
            goto done;
        }
        printf("demo play %s: %d records\n",
               opt.demo_play, n);
    }

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_EVENTS |
                 SDL_INIT_AUDIO | SDL_INIT_GAMECONTROLLER) != 0) {
        fprintf(stderr, "SDL_Init: %s\n", SDL_GetError());
        goto done;
    }
    input_init(&input_state);
    input_keyboard_acquire(&input_state);
    {
        int gi, first = -1;
        for (gi = 0; gi < SDL_NumJoysticks(); gi++)
            if (SDL_IsGameController(gi)) {
                gamepad = SDL_GameControllerOpen(gi);
                if (gamepad) {
                    first = gi;
                    /* Batch 45 registry (retail enum
                     * 0x0043d180 + prepare 0x0043e520). */
                    input_joystick_register(
                        &input_state,
                        SDL_GameControllerName(gamepad),
                        SDL_CONTROLLER_BUTTON_MAX, 1,
                        SDL_GameControllerHasRumble(gamepad));
                    input_joystick_prepare(&input_state, 0);
                    printf("gamepad: %s\n",
                           SDL_GameControllerName(gamepad));
                }
                break;
            }
        /* Batch 66: second pad drives split-screen P2. */
        for (gi = 0; gi < SDL_NumJoysticks(); gi++)
            if (gi != first && SDL_IsGameController(gi)) {
                gamepad2 = SDL_GameControllerOpen(gi);
                if (gamepad2)
                    printf("gamepad2: %s\n",
                           SDL_GameControllerName(gamepad2));
                break;
            }
    }
    window = SDL_CreateWindow(
        "Incoming (clean-room)", SDL_WINDOWPOS_CENTERED,
        SDL_WINDOWPOS_CENTERED, opt.width, opt.height,
        SDL_WINDOW_SHOWN);
    if (!window) {
        fprintf(stderr, "SDL_CreateWindow: %s\n", SDL_GetError());
        goto done;
    }
    renderer = SDL_CreateRenderer(window, -1,
                                  SDL_RENDERER_SOFTWARE);
    if (!renderer) {
        fprintf(stderr, "SDL_CreateRenderer: %s\n",
                SDL_GetError());
        goto done;
    }
    texture = SDL_CreateTexture(renderer, SDL_PIXELFORMAT_ARGB8888,
                                SDL_TEXTUREACCESS_STREAMING,
                                opt.width, opt.height);
    if (!texture) {
        fprintf(stderr, "SDL_CreateTexture: %s\n", SDL_GetError());
        goto done;
    }
    if (!opt.frames && !opt.pilot && app.state == 1)
        SDL_SetRelativeMouseMode(SDL_TRUE);
    if (!render_image_alloc(&img, opt.width, opt.height) ||
        !render_image_alloc(&backdrop_img, opt.width,
                            opt.height)) {
        fprintf(stderr, "out of memory\n");
        goto done;
    }
    if (!opt.audio_wav && sound_engine.enabled) {
        SDL_AudioSpec want, have;
        memset(&want, 0, sizeof want);
        want.freq = SOUND_RATE;
        want.format = AUDIO_F32SYS;
        want.channels = 2;
        want.samples = 1024;
        want.callback = audio_callback;
        audio_dev = SDL_OpenAudioDevice(NULL, 0, &want, &have,
                                        0);
        if (audio_dev)
            SDL_PauseAudioDevice(audio_dev, 0);
        else
            fprintf(stderr, "SDL audio: %s (continuing "
                            "silent)\n", SDL_GetError());
    }

    memset(&stats, 0, sizeof stats);
    {
        const double step_ms = 1000.0 / 30.0;
        double accumulator = 0;
        Uint32 last = SDL_GetTicks();
        while (!quit) {
            SDL_Event ev;
            int steps = 0;
            while (SDL_PollEvent(&ev)) {
                if (app.attract_demo &&
                    (ev.type == SDL_KEYDOWN ||
                     ev.type == SDL_MOUSEBUTTONDOWN ||
                     ev.type == SDL_CONTROLLERBUTTONDOWN)) {
                    exit_attract_demo(&app, 0);
                    continue;
                }
                if (ev.type == SDL_QUIT) {
                    quit = 1;
                } else if (ev.type == SDL_KEYUP) {
                    input_key_event(&input_state,
                                    ev.key.keysym.scancode, 0);
                } else if (ev.type == SDL_KEYDOWN) {
                    input_key_event(&input_state,
                                    ev.key.keysym.scancode, 1);
                    SDL_Keycode sym = ev.key.keysym.sym;
                    if (app.state == 0 &&
                        app.menu.capturing >= 0 &&
                        app.menu.screen !=
                            MENU_SCREEN_JOYSTICK) {
                        menu_capture(&app.menu,
                                     ev.key.keysym.scancode);
                        continue;
                    }
                    if (app.state == 1 && !app.chat_open &&
                        sym == SDLK_F7) {
                        /* Debug stats overlay toggle
                         * (retail debug flags, 0x004213a0;
                         * key choice ours). */
                        app.inst.vm.debug_overlay =
                            !app.inst.vm.debug_overlay;
                    } else if (app.state == 1 && !app.chat_open &&
                        (sym == SDLK_F8 || sym == SDLK_F9 ||
                         sym == SDLK_F11)) {
                        /* Retail 0x0043fd90 (batch 59):
                         * F8 (DIK 0x42) STORE slot save
                         * 0x00487b00 to save\\testsave.xxx,
                         * banner 30; F9 (0x43) RELOAD slot
                         * load 0x00487b30, banner 30; F11
                         * (0x57) snapshot reload 0x00487770
                         * (phasestart store.lev), RESTART
                         * banner 200.  Own snapshot format
                         * (named deviation); banner text via
                         * present banner. */
                        char path[1024];
                        const char *banner = "RESTART";
                        int frames = 200;
                        if (sym == SDLK_F11)
                            menu_store_path(&app.menu, path,
                                            sizeof path);
                        else
                            snprintf(path, sizeof path,
                                     "%s/testsave.xxx",
                                     app.menu.save_dir);
                        if (sym == SDLK_F8) {
                            write_snapshot(&app, path);
                            banner = "STORE";
                            frames = 30;
                        } else {
                            if (sym == SDLK_F9) {
                                banner = "RELOAD";
                                frames = 30;
                            }
                            load_snapshot(&app, path);
                        }
                        free(app.inst.vm.present.banner_text);
                        app.inst.vm.present.banner_text =
                            malloc(strlen(banner) + 1);
                        if (app.inst.vm.present.banner_text)
                            strcpy(app.inst.vm.present
                                       .banner_text, banner);
                        app.inst.vm.present.banner_frames =
                            frames;
                    } else if (app.state == 1 && !app.chat_open &&
                        sym >= SDLK_F2 && sym <= SDLK_F10 &&
                        sym != SDLK_F7 && sym != SDLK_F8 &&
                        sym != SDLK_F9) {
                        /* Cheat/debug toggles 0x0043fd90:
                         * F2 EASY SHOOT, F3 INVUN, F4 INF
                         * LIVES, F5 INF WEPS, F6 SMART,
                         * F10 FRAME WAIT OFF. */
                        static const unsigned cheat_bits[9] = {
                            VM_CHEAT_EASY_SHOOT, VM_CHEAT_INVUN,
                            VM_CHEAT_INF_LIVES, VM_CHEAT_INF_WEPS,
                            VM_CHEAT_SMART, 0, 0, 0,
                            VM_CHEAT_FRAME_WAIT
                        };
                        vm_cheat_toggle(&app.inst.vm,
                                        cheat_bits[sym - SDLK_F2]);
                    } else if (app.state == 1 && app.net &&
                        sym == SDLK_TAB && !app.chat_open) {
                        app.chat_open = 1;
                        menu_text_edit_init(&app.chat_edit, "",
                                            NET_CHAT_MAX, 2);
                        SDL_SetMainReady();
    SDL_StartTextInput();
                    } else if (app.chat_open &&
                               sym == SDLK_RETURN) {
                        if (app.net && app.chat_edit.buf[0])
                            net_send_chat(app.net,
                                          app.chat_edit.buf);
                        app.chat_open = 0;
                        SDL_StopTextInput();
                    } else if (app.chat_open &&
                               sym == SDLK_BACKSPACE) {
                        menu_text_edit_key(&app.chat_edit,
                                           MENU_EDIT_BACKSPACE);
                    } else if (app.state == 0 &&
                               app.menu.editing &&
                               sym == SDLK_BACKSPACE) {
                        menu_text_input(&app.menu,
                                        MENU_EDIT_BACKSPACE);
                    } else if (app.state == 0) {
                        MenuKey key;
                        int have = 1;
                        if (sym == SDLK_UP || sym == SDLK_w)
                            key = MENU_KEY_UP;
                        else if (sym == SDLK_DOWN ||
                                 sym == SDLK_s)
                            key = MENU_KEY_DOWN;
                        else if (sym == SDLK_LEFT ||
                                 sym == SDLK_a)
                            key = MENU_KEY_LEFT;
                        else if (sym == SDLK_RIGHT ||
                                 sym == SDLK_d)
                            key = MENU_KEY_RIGHT;
                        else if (sym == SDLK_RETURN ||
                                 sym == SDLK_SPACE)
                            key = MENU_KEY_ENTER;
                        else if (sym == SDLK_ESCAPE)
                            key = MENU_KEY_BACK;
                        else
                            have = 0;
                        if (have)
                            quit = handle_action(&app,
                                menu_key(&app.menu, &levels,
                                         key));
                    } else if (app.state == 1 &&
                               app.inst.vm.present.map_on &&
                               sym != SDLK_ESCAPE) {
                        /* Battlescape pan/orbit (batch 19:
                         * 0x0045c3b0 / 0x0045c770). */
                        Vm *vm = &app.inst.vm;
                        if (sym == SDLK_LEFT)
                            vm_present_map_pan(vm, -4000, 0);
                        else if (sym == SDLK_RIGHT)
                            vm_present_map_pan(vm, 4000, 0);
                        else if (sym == SDLK_UP)
                            vm_present_map_pan(vm, 0, -4000);
                        else if (sym == SDLK_DOWN)
                            vm_present_map_pan(vm, 0, 4000);
                        else if (sym == SDLK_q)
                            vm_present_map_orbit(vm, -0.1, 0, 0);
                        else if (sym == SDLK_e)
                            vm_present_map_orbit(vm, 0.1, 0, 0);
                        else if (sym == SDLK_PAGEUP)
                            vm_present_map_orbit(vm, 0, 0,
                                                 -10000);
                        else if (sym == SDLK_PAGEDOWN)
                            vm_present_map_orbit(vm, 0, 0,
                                                 10000);
                        /* Prev/next unit + attacker cycling
                         * (batch 22, retail buttons 9/10 and
                         * 14/15 in 0x0045e600; key identities
                         * not evidenced — ours). */
                        else if (sym == SDLK_LEFTBRACKET)
                            vm_present_map_cycle_unit(vm, -1);
                        else if (sym == SDLK_RIGHTBRACKET)
                            vm_present_map_cycle_unit(vm, 1);
                        else if (sym == SDLK_SEMICOLON)
                            vm_present_map_cycle_attacker(vm,
                                                          -1);
                        else if (sym == SDLK_QUOTE)
                            vm_present_map_cycle_attacker(vm,
                                                          1);
                    } else if (sym == SDLK_ESCAPE) {
                        app.state = 0;
                        menu_show_pause(&app.menu);
                        SDL_SetRelativeMouseMode(SDL_FALSE);
                    }
                } else if (ev.type == SDL_TEXTINPUT) {
                    const char *t = ev.text.text;
                    while (*t) {
                        if (app.state == 0) {
                            int fired;
                            menu_text_input(&app.menu, *t);
                            /* Typed cheat codes
                             * (0x0044b000). */
                            fired = menu_cheat_feed(
                                &app.menu, *t);
                            if (fired >= 0)
                                printf("cheat %s\n",
                                       menu_cheat_code(
                                           fired));
                            app.menu.idle_frames = 0;
                        }
                        else if (app.chat_open)
                            menu_text_edit_key(&app.chat_edit,
                                               *t);
                        t++;
                    }
                } else if (ev.type == SDL_MOUSEBUTTONDOWN &&
                           app.state == 0 &&
                           ev.button.button == SDL_BUTTON_LEFT) {
                    int mx = ev.button.x * 640 / opt.width;
                    int my = ev.button.y * 480 / opt.height;
                    /* Rows are laid out in 640x480 space;
                     * menu_render draws at frame size, so
                     * scale the click back. */
                    my = ev.button.y;
                    mx = ev.button.x;
                    (void)mx;
                    quit = handle_action(&app,
                        menu_click(&app.menu, &levels, mx, my,
                                   1));
                } else if (ev.type ==
                               SDL_CONTROLLERBUTTONDOWN &&
                           app.state == 0 &&
                           app.menu.capturing >= 0 &&
                           app.menu.screen ==
                               MENU_SCREEN_JOYSTICK) {
                    menu_capture(&app.menu, ev.cbutton.button);
                } else if (ev.type == SDL_MOUSEBUTTONDOWN &&
                           app.state == 0 &&
                           app.menu.capturing >= 0 &&
                           app.menu.screen ==
                               MENU_SCREEN_MOUSE) {
                    menu_capture(&app.menu,
                                 255 + ev.button.button);
                } else if (ev.type == SDL_MOUSEBUTTONDOWN &&
                           app.state == 1 &&
                           app.inst.vm.present.map_on &&
                           ev.button.button ==
                               SDL_BUTTON_LEFT) {
                    double wx, wz;
                    /* Toolbar row (0x0045e600 icons,
                     * batch 42): bottom strip clicks
                     * fire the icon instead of drag. */
                    if (ev.button.y > opt.height - 76 &&
                        ev.button.x >= 48) {
                        static const int icons[14] = {
                            0, 1, 17, 12, 13, 16, 7, 8,
                            11, 9, 10, 14, 15, 2
                        };
                        int ii = (ev.button.x - 48) / 40;
                        if (ii >= 0 && ii < 14)
                            vm_present_map_toolbar(
                                &app.inst.vm, icons[ii], 0);
                    }
                    vm_present_map_screen_to_world(
                        &app.inst.vm, ev.button.x, ev.button.y,
                        opt.width, opt.height, &wx, &wz);
                    vm_present_map_drag_begin(&app.inst.vm,
                                              wx, wz);
                    app.map_down_x = ev.button.x;
                    app.map_down_y = ev.button.y;
                } else if (ev.type == SDL_MOUSEBUTTONUP &&
                           app.state == 1 &&
                           app.inst.vm.present.map_dragging &&
                           ev.button.button ==
                               SDL_BUTTON_LEFT) {
                    /* Battlescape click dispatch (batch 22,
                     * retail 0x0045a820): a click (not a
                     * drag) with a selection and no modifier
                     * issues orders by hover class; modifier
                     * or empty selection is drag-select
                     * (additive/toggle with modifier). */
                    Vm *vm = &app.inst.vm;
                    int modifier =
                        (SDL_GetModState() & KMOD_SHIFT) != 0;
                    int moved =
                        abs(ev.button.x - app.map_down_x) +
                        abs(ev.button.y - app.map_down_y);
                    double wx, wz;
                    vm_present_map_screen_to_world(
                        vm, ev.button.x, ev.button.y,
                        opt.width, opt.height, &wx, &wz);
                    if (moved < 6 &&
                        vm->present.n_map_selection > 0 &&
                        !modifier) {
                        vm->present.map_dragging = 0;
                        vm_present_map_click(vm, wx, wz, 0);
                    } else {
                        vm_present_map_drag_update(vm, wx, wz);
                        vm_present_map_drag_end_mod(vm,
                                                    modifier);
                    }
                } else if (ev.type == SDL_MOUSEBUTTONDOWN &&
                           app.state == 1 &&
                           app.inst.vm.present.map_on &&
                           ev.button.button ==
                               SDL_BUTTON_RIGHT) {
                    /* Command menu (batch 22): right button
                     * over a usable unit opens the row
                     * list; release fires the hovered row. */
                    double wx, wz;
                    vm_present_map_screen_to_world(
                        &app.inst.vm, ev.button.x, ev.button.y,
                        opt.width, opt.height, &wx, &wz);
                    vm_present_map_menu_open(&app.inst.vm,
                                             wx, wz);
                } else if (ev.type == SDL_MOUSEBUTTONUP &&
                           app.state == 1 &&
                           app.inst.vm.present.map_menu_open &&
                           ev.button.button ==
                               SDL_BUTTON_RIGHT) {
                    Vm *vm = &app.inst.vm;
                    VmObject *u = vm->present.map_menu_unit;
                    int row = -1;
                    if (u) {
                        double range =
                            vm->present.map_range > 0
                                ? vm->present.map_range : 60000;
                        int uy = opt.height / 2 +
                            (int)((u->pos[2] -
                                   vm->present.map_cz) *
                                  (opt.height - 100) /
                                  (2 * range));
                        row = (uy - ev.button.y) / 14 - 1;
                    }
                    vm_present_map_menu_fire(vm, row);
                } else if (ev.type == SDL_MOUSEMOTION &&
                           app.state == 0) {
                    /* Menu hover highlight (0x0044ed40)
                     * + cursor quad (0x0046de70). */
                    menu_hover(&app.menu, &levels,
                               ev.motion.y);
                    menu_cursor_set(&app.menu, ev.motion.x,
                                    ev.motion.y);
                } else if (ev.type == SDL_MOUSEMOTION &&
                           app.state == 1 &&
                           app.inst.vm.present.map_on) {
                    double wx, wz;
                    app.inst.vm.present.map_mouse_x =
                        ev.motion.x;
                    app.inst.vm.present.map_mouse_y =
                        ev.motion.y;
                    vm_present_map_screen_to_world(
                        &app.inst.vm, ev.motion.x, ev.motion.y,
                        opt.width, opt.height, &wx, &wz);
                    if (app.inst.vm.present.map_dragging)
                        vm_present_map_drag_update(
                            &app.inst.vm, wx, wz);
                    else if (!app.inst.vm.present
                                  .map_menu_open)
                        vm_present_map_hover(&app.inst.vm,
                                             wx, wz);
                } else if (ev.type == SDL_MOUSEMOTION &&
                           app.state == 1 && !opt.pilot) {
                    mouse_axis[0] += ev.motion.xrel / 40.0;
                    mouse_axis[1] -= ev.motion.yrel / 40.0;
                    mouse_axis[0] = clamp_axis(mouse_axis[0]);
                    mouse_axis[1] = clamp_axis(mouse_axis[1]);
                }
            }
            if (opt.frames > 0) {
                steps = 1;
            } else if (!app.menu.options
                            .video_frame_scaling) {
                /* Frame scaling off (batch 60, retail
                 * 0x0043f7d0): no pacing wait, one
                 * simulation step per render, game
                 * speed ties to render rate.  Headless
                 * --frames above stays deterministic. */
                steps = 1;
                accumulator = 0;
                last = SDL_GetTicks();
            } else {
                /* Frame scaling on: accumulator pacing
                 * with catch-up, as retail's rdtsc
                 * budget wait + repeat-while-behind. */
                Uint32 now = SDL_GetTicks();
                accumulator += (double)(now - last);
                last = now;
                if (accumulator > 250)
                    accumulator = 250;
                while (accumulator >= step_ms) {
                    steps++;
                    accumulator -= step_ms;
                }
                if (steps == 0) {
                    SDL_Delay(1);
                    continue;
                }
            }
            while (steps-- > 0 && !quit) {
                /* Scripted menu keys for headless flow tests:
                 * one key every 10 frames. */
                if (keys_cursor && *keys_cursor &&
                    frame >= next_key_frame) {
                    const char *comma = strchr(keys_cursor, ',');
                    size_t n = comma
                        ? (size_t)(comma - keys_cursor)
                        : strlen(keys_cursor);
                    MenuKey key;
                    if (n > 5 && strncmp(keys_cursor,
                                         "type:", 5) == 0) {
                        /* Scripted typed-cheat feed. */
                        size_t ti;
                        for (ti = 5; ti < n; ti++)
                            menu_cheat_feed(&app.menu,
                                            keys_cursor[ti]);
                        printf("type %.*s screen %d\n",
                               (int)(n - 5), keys_cursor + 5,
                               app.menu.screen);
                    } else if (n > 8 && strncmp(keys_cursor,
                                         "capture:", 8) == 0) {
                        int code = atoi(keys_cursor + 8);
                        printf("capture %d screen %d\n", code,
                               app.menu.screen);
                        menu_capture(&app.menu, code);
                    } else if (parse_key_name(keys_cursor, n,
                                              &key)) {
                        printf("key %.*s state %d screen %d\n",
                               (int)n, keys_cursor, app.state,
                               app.menu.screen);
                        if (app.state == 0)
                            quit = handle_action(&app,
                                menu_key(&app.menu, &levels,
                                         key));
                        else if (key == MENU_KEY_BACK) {
                            app.state = 0;
                            menu_show_pause(&app.menu);
                        }
                    }
                    keys_cursor = comma ? comma + 1
                                        : keys_cursor + n;
                    next_key_frame = frame + 10;
                }
                if (audio_dev)
                    SDL_LockAudioDevice(audio_dev);
                if (app.state == 1 && app.has_inst) {
                    VmPresent *pr;
                    int ei;
                    if (app.attract_demo) {
                        if (!demo_play_next(
                                &demo,
                                &app.inst.vm.input[0]))
                            exit_attract_demo(&app, 1);
                    } else if (opt.demo_play)
                        demo_play_next(&demo,
                                       &app.inst.vm.input[0]);
                    else if (opt.pilot)
                        pilot_input(&app.inst.vm);
                    else if (!app.chat_open) {
                        human_input(&app.inst.vm, mouse_axis, &app.menu);
                        if (app.inst.vm.split_screen)
                            human_input2(&app.inst.vm, &app.menu);
                    }
                    if (app.net) {
                        net_poll(&app.inst.vm, app.net);
                        while (app.chat_seen < app.net->nchat)
                            printf("chat %s\n",
                                   app.net->chat[app.chat_seen++]);
                    }
                    if (opt.demo_record)
                        demo_record(&demo,
                                    &app.inst.vm.input[0]);
                    vm_step_frame(&app.inst.vm);
                    input_frame_end(&input_state);
                    sound_consume_events(&sound_engine,
                                         &app.inst.vm);
                    pr = &app.inst.vm.present;
                    for (ei = 0; ei < pr->nevents; ei++) {
                        VmPresentEvent *pev = &pr->events[ei];
                        if (opt.frames > 0 || opt.pilot) {
                            printf("present frame %ld %s %ld "
                                   "%ld", pev->frame,
                                   vm_present_kind_name(
                                       pev->kind),
                                   pev->value, pev->value2);
                            if (pev->name)
                                printf(" name=%s", pev->name);
                            if (pev->text)
                                printf(" text=%s", pev->text);
                            printf("\n");
                        }
                        if (pev->kind == PRES_SAVE_SNAPSHOT) {
                            char path[1024];
                            menu_store_path(&app.menu, path,
                                            sizeof path);
                            write_snapshot(&app, path);
                        }
                        if (pev->kind ==
                            PRES_RESPAWN_RELOAD) {
                            /* Retail snapshot reload
                             * 0x00487770: phasestart state
                             * restored, score/lives-class
                             * fields preserved across it,
                             * hero hp reset from type.
                             * Ours restores the v2 snapshot
                             * over a fresh level load
                             * (own format, named
                             * deviation); without a usable
                             * snapshot the level restarts. */
                            long lives = app.inst.vm.lives;
                            long score =
                                app.inst.vm.present.score;
                            char path[1024];
                            int restored = 0;
                            menu_store_path(&app.menu, path,
                                            sizeof path);
                            if (vm_snapshot_peek(path, NULL,
                                                 NULL, NULL) &&
                                start_level(
                                    &app,
                                    app.current_level) &&
                                vm_snapshot_read(
                                    path, &app.inst.vm,
                                    NULL))
                                restored = 1;
                            if (!restored &&
                                !start_level(
                                    &app,
                                    app.current_level))
                                break;
                            app.inst.vm.lives = lives;
                            app.inst.vm.present.score =
                                score;
                            app.inst.vm.respawn_active = 0;
                            app.inst.vm.reload_pending = 0;
                            if (app.inst.vm.hero &&
                                app.inst.vm.hero->type)
                                app.inst.vm.hero->hitpoints =
                                    app.inst.vm.hero->type
                                        ->hitpoints;
                            break;
                        }
                    }
                    vm_present_clear_events(&app.inst.vm);
                    sound_sync(&sound_engine, &app.inst.vm);
                    /* Mission end flow (inference: retail
                     * lives/victory flow unknown). */
                    if (pr->mission_failed && pr->fail_complete) {
                        /* Retail outcome dispatcher
                         * 0x00463330 sends the subtype-4
                         * score request 0x00474590. */
                        if (app.net)
                            net_request_scores(app.net, 0);
                        menu_set_last_stats(
                            &app.menu,
                            app.inst.vm.stats.shots_fired,
                            app.inst.vm.stats.secondary_shots,
                            app.inst.vm.stats.hero_deaths,
                            app.inst.vm.stats.projectile_kills);
                        menu_mission_end(&app.menu,
                                         app.current_level, 0,
                                         pr->score);
                        app.state = 0;
                        SDL_SetRelativeMouseMode(SDL_FALSE);
                    } else if (pr->next_level >= 0) {
                        if (app.net)
                            net_request_scores(app.net, 0);
                        menu_set_last_stats(
                            &app.menu,
                            app.inst.vm.stats.shots_fired,
                            app.inst.vm.stats.secondary_shots,
                            app.inst.vm.stats.hero_deaths,
                            app.inst.vm.stats.projectile_kills);
                        menu_mission_end(&app.menu,
                                         app.current_level, 1,
                                         pr->score);
                        app.state = 0;
                        SDL_SetRelativeMouseMode(SDL_FALSE);
                    }
                } else if (app.has_backdrop) {
                    vm_step_frame(&app.backdrop.vm);
                    vm_present_clear_events(&app.backdrop.vm);
                }
                if (opt.audio_wav) {
                    long chunk = SOUND_RATE / 30;
                    if (wav_frames + chunk > wav_cap) {
                        wav_cap = (wav_frames + chunk) * 2;
                        wav_buf = realloc(
                            wav_buf, (size_t)wav_cap * 2 *
                                         sizeof(float));
                    }
                    sound_render(&sound_engine,
                                 wav_buf + wav_frames * 2,
                                 chunk);
                    wav_frames += chunk;
                }
                if (audio_dev)
                    SDL_UnlockAudioDevice(audio_dev);
                frame++;
                if (opt.frames > 0 && frame >= opt.frames)
                    quit = 1;
            }
            {
                /* Video page resolution/fullscreen, applied
                 * when changed (also from saved config). */
                int want_w, want_h;
                static int applied_res = -1, applied_fs = -1;
                menu_resolution(app.menu.options.resolution,
                                &want_w, &want_h);
                if (!opt.width_given &&
                    (applied_res !=
                         app.menu.options.resolution ||
                     applied_fs !=
                         app.menu.options.fullscreen)) {
                    applied_res = app.menu.options.resolution;
                    applied_fs = app.menu.options.fullscreen;
                    if (want_w != opt.width ||
                        want_h != opt.height) {
                        opt.width = want_w;
                        opt.height = want_h;
                        SDL_SetWindowSize(window, want_w,
                                          want_h);
                        SDL_DestroyTexture(texture);
                        texture = SDL_CreateTexture(
                            renderer, SDL_PIXELFORMAT_ARGB8888,
                            SDL_TEXTUREACCESS_STREAMING,
                            opt.width, opt.height);
                        render_image_free(&img);
                        render_image_free(&backdrop_img);
                        render_image_alloc(&img, opt.width,
                                           opt.height);
                        render_image_alloc(&backdrop_img,
                                           opt.width,
                                           opt.height);
                        printf("video %dx%d fullscreen %d\n",
                               opt.width, opt.height,
                               applied_fs);
                    }
                    SDL_SetWindowFullscreen(
                        window, applied_fs
                                    ? SDL_WINDOW_FULLSCREEN_DESKTOP
                                    : 0);
                }
            }
            {
                void *pixels;
                int pitch, x, y;
                if (app.state == 1 && app.has_inst &&
                    app.inst.vm.split_screen) {
                    double p1[3], f1[3], u1[3];
                    double p2[3], f2[3], u2[3];
                    const VmObject *h1, *h2;
                    hero_camera(&opt, app.inst.vm.hero,
                                p1, f1, u1, &h1);
                    hero_camera(&opt, app.inst.vm.hero2,
                                p2, f2, u2, &h2);
                    if (!render_scene_split(
                            &app.inst.vm, opt.app_root,
                            &app.inst.env, p1, f1, u1, h1,
                            p2, f2, u2, h2,
                            &app.render_settings, &img,
                            &stats)) {
                        fprintf(stderr,
                                "render_scene_split failed\n");
                        goto done_img;
                    }
                } else if (app.state == 1 && app.has_inst) {
                    double pos[3], fwd[3], up[3];
                    const VmObject *hide;
                    frame_camera(&opt, &app.inst.vm, pos, fwd,
                                 up, &hide);
                    if (!render_scene(&app.inst.vm,
                                      opt.app_root,
                                      &app.inst.env, pos, fwd,
                                      up, hide,
                                      &app.render_settings,
                                      &img,
                                      &stats)) {
                        fprintf(stderr,
                                "render_scene failed\n");
                        goto done_img;
                    }
                } else {
                    MenuRenderStats mstats;
                    const RenderImage *backdrop = NULL;
                    if (app.menu.screen == MENU_SCREEN_PAUSE &&
                        app.has_inst) {
                        double pos[3], fwd[3], up[3];
                        const VmObject *hide;
                        frame_camera(&opt, &app.inst.vm, pos,
                                     fwd, up, &hide);
                        if (render_scene(&app.inst.vm,
                                         opt.app_root,
                                         &app.inst.env, pos,
                                         fwd, up, hide,
                                         &app.render_settings,
                                         &backdrop_img,
                                         &stats))
                            backdrop = &backdrop_img;
                    } else if (app.has_backdrop) {
                        double pos[3], fwd[3], up[3];
                        const VmObject *hide;
                        frame_camera(&opt, &app.backdrop.vm,
                                     pos, fwd, up, &hide);
                        update_intro_logo(&app, pos, fwd, up);
                        app.backdrop.vm.present.hud_on = 0;
                        app.backdrop.vm.present.message.id = 0;
                        if (render_scene(&app.backdrop.vm,
                                         opt.app_root,
                                         &app.backdrop.env, pos,
                                         fwd, up, hide,
                                         &app.render_settings,
                                         &backdrop_img,
                                         &stats))
                            backdrop = &backdrop_img;
                    }
                    /* Menu frame step (0x00449030):
                     * attract idle + cursor fade; FPS
                     * meter (0x0044b4b0). */
                    menu_frame_step(&app.menu, 0);
                    if (app.menu.attract_active &&
                        app.menu.attract_demo_ready &&
                        !app.attract_demo && !app.net &&
                        !opt.demo_play && !opt.demo_record &&
                        !opt.pilot &&
                        app.attract_tries < 10 &&
                        !start_attract_demo(&app, &demo))
                        app.attract_tries++;
                    menu_fps_step(&app.menu,
                                  (long)SDL_GetTicks(),
                                  frame, 1000);
                    menu_render(&app.menu, &levels, backdrop,
                                &img, &mstats);
                }
                if (SDL_LockTexture(texture, NULL, &pixels,
                                    &pitch) == 0) {
                    for (y = 0; y < img.h; y++) {
                        Uint32 *row = (Uint32 *)((char *)pixels +
                                                 y * pitch);
                        const unsigned char *src =
                            img.rgb + (size_t)y * img.w * 3;
                        for (x = 0; x < img.w; x++)
                            row[x] = 0xff000000u |
                                     ((Uint32)src[x * 3] << 16) |
                                     ((Uint32)src[x * 3 + 1] << 8) |
                                     (Uint32)src[x * 3 + 2];
                    }
                    SDL_UnlockTexture(texture);
                }
                SDL_RenderClear(renderer);
                SDL_RenderCopy(renderer, texture, NULL, NULL);
                SDL_RenderPresent(renderer);
            }
        }
    }
    if (opt.demo_record) {
        if (demo_save(&demo, opt.demo_record))
            printf("demo record %s: %d records\n",
                   opt.demo_record, demo.count);
        else
            fprintf(stderr, "demo: cannot save %s\n",
                    opt.demo_record);
    }
    if (opt.screenshot) {
        if (!render_ppm_save(opt.screenshot, &img)) {
            fprintf(stderr, "cannot save %s\n", opt.screenshot);
            goto done_img;
        }
        printf("screenshot %s (%dx%d)\n", opt.screenshot, img.w,
               img.h);
    }
    printf("ran %ld frames: state %s screen %d level %d\n",
           frame, app.state ? "playing" : "menu",
           app.menu.screen, app.current_level);
    if (app.has_inst)
        printf("hero %s hp %.0f camera mode %d shots %ld "
               "kills %ld objects %d\n",
               app.inst.vm.hero &&
                       !app.inst.vm.hero->destroyed
                   ? "alive" : "dead",
               app.inst.vm.hero
                   ? app.inst.vm.hero->hitpoints : 0,
               app.inst.vm.camera.mode,
               app.inst.vm.stats.shots_fired,
               app.inst.vm.stats.projectile_kills,
               app.inst.vm.nobjects);
    printf("last frame pixels: sky %ld cloud %ld sun %ld "
           "terrain %ld object %ld projectile %ld hud %ld; "
           "tris %ld objects %ld child %ld textures %ld "
           "missing %ld\n",
           stats.sky_pixels, stats.cloud_pixels, stats.sun_pixels,
           stats.terrain_pixels, stats.object_pixels,
           stats.projectile_pixels, stats.hud_pixels,
           stats.triangles_drawn,
           stats.objects_drawn, stats.child_objects_drawn,
           stats.textures_loaded, stats.textures_missing);
    if (opt.audio_wav) {
        if (!sound_wav_write(opt.audio_wav, wav_buf,
                             wav_frames)) {
            fprintf(stderr, "cannot save %s\n",
                    opt.audio_wav);
            goto done_img;
        }
        printf("audio %s (%ld frames)\n", opt.audio_wav,
               wav_frames);
    }
    printf("sound stats: voices %ld dropped %ld engine %ld "
           "speech %ld music track %d frames %ld "
           "peak %.3f clipped %ld missing %ld\n",
           sound_engine.voices_started,
           sound_engine.voices_dropped,
           sound_engine.engine_started,
           sound_engine.speech_started,
           sound_engine.music_track,
           sound_engine.music_frames, sound_engine.peak_pre,
           sound_engine.clipped_samples,
           sound_engine.missing_samples);
    rc = 0;
done_img:
    free(wav_buf);
    if (audio_dev)
        SDL_CloseAudioDevice(audio_dev);
    sound_free(&sound_engine);
    render_image_free(&img);
    render_image_free(&backdrop_img);
done:
    input_shutdown(&input_state);
    if (texture)
        SDL_DestroyTexture(texture);
    if (renderer)
        SDL_DestroyRenderer(renderer);
    if (window)
        SDL_DestroyWindow(window);
    SDL_Quit();
    if (app.has_inst)
        level_free(&app.inst);
    if (app.has_backdrop)
        level_free(&app.backdrop);
    menu_free(&app.menu);
    levels_free(&levels);
    return rc;
}
