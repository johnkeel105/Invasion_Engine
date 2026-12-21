# Player controls, hero weapons, camera (batch 7)

Clean-room behaviour notes from Ghidra evidence
(`docs/ghidra-evidence/player.c`, `player2.c`, `player3.c`,
`camera.c` — analysis only, never copied into `src/`).
Implementation: `src/player.c`, `src/camera.c`, gun angular
integration in `src/move.c`, dispatch/step order in
`src/mdl_vm.c`. Anything not directly read from the binary is
marked **inference**. This is the first playable path,
headless: input is a clean C struct (`VmInput`), no
DirectInput yet.

## Player controls

Task handlers `playercontrols` `0x004911a0` and
`player2controls` `0x004910e0` are byte-for-byte the same
shape: compile mode checks the type has dynamics
(`Object %s has no dynamics`) and emits a node; execute mode
calls the shared control update `0x0042baa0` (1,927 bytes)
and returns the object state byte, so the node blocks until
`break_task_if` — exactly how Africa's hero task is written
(`wait_until flag 0 set` / `playercontrols` /
`break_task_if flag 31 set`). Which player an object belongs
to is not in the handler; retail distinguishes by the object
(hero/hero2 slots, **inference**), ours by an explicit
player index (0/1) selecting `vm->input[0|1]`.

Input struct (player/camera struct `0x0054d884`): buttons
bitmask +0x8d8, axis_x +0x8dc, axis_y +0x8e0, lock target
+0xd7c. Button bits read in `0x0042baa0`: roll +1 `0x02`,
roll −1 `0x04`, speed down `0x10`, fire `0x20`, speed up
`0x40`, secondary `0x80`. Axes clamp to −1..1.

Gate: global `0x005ccde8` bit0 (the same gate as the
low-health speech tail) zeroes pitch/yaw/roll inputs and
throttle (except helicopter keeps throttle) and returns
before fire — a cutscene/menu lock (**inference** for the
setter). Ours: `vm->controls_locked`.

Per-kind mapping (switch on dynamics kind in `0x0042baa0`;
axis_x is always yaw):

| kind | axis_y | throttle | roll buttons |
| --- | --- | --- | --- |
| bigship, hovercraft | throttle direct | = axis_y | yes |
| tank | throttle direct | = axis_y | no |
| plane | pitch | persistent: speed-up +0.05/frame, speed-down −0.05, else ×0.98 decay; floor = min-vel throttle `(drag+coeff)*min_vel/linear_acc`, cap 1 | yes |
| vtol | pitch | as plane, floor −0.1 | yes |
| helicopter | pitch | persistent ±0.01/frame, clamp 0..1 | yes |
| gun | pitch | 0 (turret: pitch/yaw only) | no |
| alien, cow | pitch | persistent ±0.1/frame, else ×0.9, clamp −1..1 | yes |
| gravity, weapon, net, other | — inputs untouched — | | |

Out of bounds: hero x or z outside 21000..337400 (retail
constants) skips the input switch and steers back toward a
stored point with the shared steering `0x0042f3a0` plus
ground avoidance `0x004351e0`; fire still works. Ours aims
at the area centre at hero height (**inference**).

Hero weapon fire: fire button calls fire `0x00446070`
(cooldown from armed rate, cannon list required, cannon
index cycles — spawn point is still object centre in ours,
batch-6 deviation). Direction is body forward, or an aim
vector when a lock target passes retail's conditions.
Batch 13 read the gate (plane/helicopter or auto_aim flag,
distance 1000-10000, dot > 0.9, led aim; lock writer
inference) and implemented it (docs/CORE.md). Secondary button:
no secondary weapon (rate < 1) raises body flag +0xca bit1
— the slave-rack trigger; rounds exhausted calls an
empty-click routine; otherwise secondary fire `0x00446410`
and rounds decrement. Target refresh tail: locked object
or nearest different-faction live object (`0x00445dc0`,
invulnerable excluded) into body +0xb4; ours uses the
batch-5 side inference.

Gun dynamics step `0x00439440` now integrates in ours:
pitch/yaw rates `rate += acc*input − drag*rate`, rotate
orientation. Retail additionally zeroes rates at max/min
gun angle (record[2]/[3] cosines) and max/min yaw
(record[9]/[10] radians, ±1.5/1.6 rad constants in the
check) against the child turret body; our hierarchy is not
modelled, so the stops are **not implemented** — a turret
can pitch/yaw without limit in ours. Named deviation.

`slave_to "label"` `0x0048e440`: compile requires the slave
armed (`Baddie Not Armed`) and the label to exist; execute
copies the master's side, mirrors aim (aim-error inputs
toward the master's target via `0x004337a0`/`0x004127a0`,
0.7 default yaw when degenerate), and when the master's
bit1 flag is raised fires its main weapon at the master's
target and clears the flag. Completes when the master
dies. This is Africa's guided-missile rack slaved to the
hero turret. Ours mirrors aim-error inputs, or copies
master inputs when no target (**inference** fallback).

`playercontrolswithrope from "a" to "b"|V` `0x00490d90`:
rope/pod sequence — acquire rope object (`rope Not Found`),
phase state machine interleaving player controls, steering
`0x00430610`, a 2000-unit distance check, completion via
`0x00443ec0`. Phase globals not identified; ours drives
player controls and completes within 2000 units of the
destination (**inference**, named). `bepod` `0x00491260`
(pod transition, `0x00444630`) remains a stub.

`switch_hero "label"` `0x00482a40`: old hero hitpoints
reset to type max, hero pointer and the `"hero"` label
record repointed, invulnerable flag cleared, optional task
block attaches to the new hero. Ours does the reset/swap
and remaps camera attached/focus to the new hero
(**inference**); label-record repointing is implicit in our
`vm->hero` + `"hero"` resolution.

## Camera

Camera struct is the same `0x0054d884` block: mode +0xc,
focus/attached pointers +0x70/+0x74/+0x78, dolly +0x80,
velocity +0x84.., embedded body +0x164, matrix copy +0x17c,
dollyspeed +0x2c8 (default 0.025), saved mode +0x8c0.
`camera_task` `0x00485cc0` attaches its list to this struct
(not the hero — corrected from batch 4); ours steps it
before object tasks (**inference** order) and updates
camera state after integration/projectiles.

Commands (all set dolly/dollyspeed from trailing optional
`dolly N` / `dollyspeed N`, defaults 0 / 0.025; in shipped
data those are separate task lines, handled as nodes):

- `cam_focus "label"|V` `0x0048f6e0` — focus object/point,
  mode 3. `cam_focus 0`-style degenerate args clear focus.
- `cam_pos V [attached_to "label"]` / `cam_pos waypoint` /
  `cam_pos "label"` `0x0048fcc0` — position or attached
  offset, mode 3. Offset basis in ours is the attached
  object's yaw frame (**inference**; retail copies a full
  matrix).
- `cam_goto V` `0x004902b0` — blocking move via
  `0x0048ffc0`: velocity toward the point, throttle
  `min(1, dist*0.001)`, arrival under 50 units. Ours moves
  the offset/position by the dollyspeed fraction per frame
  (**inference** step), same 50-unit arrival.
- `cam_free` `0x004905a0` — detach to the embedded body,
  keeping the current transform.
- `cam_mode cockpit [of "label"]|last` `0x0048f8e0` —
  cockpit of hero (mode via `0x00429e60`: gun hero mode 1,
  other kinds mode 6 chase at 2500 behind / 1400 above,
  constants read from the binary) or of a named object
  (mode 14); `last` restores the saved mode (default 2).
  Other cam_mode words in retail map to modes 1/2/4/14/99;
  shipped data uses only cockpit/last.
- `camera [cockpit] …` `0x00485390` — mission-level:
  `attached_to`/`position`/`pointing_at`/`dolly`/
  `dollyspeed`/`frames` children, mode 3; cockpit arg goes
  through `0x00429e60`. Per-user variants (`user N cockpit`,
  `no hero for camera user %d`) not modelled.
- `lockcamera N` `0x0048b1b0` — stores N in a global
  (`0x005cce88`); effect on the update not yet read. Ours
  stores it, no behavioural claim.

Per-frame update (`vm_camera_update`) is a headless state
model — the retail update is in the render path, not yet
decompiled: cockpit = at hero looking along forward (eye
offset **inference**), chase = behind/above looking at
hero, script mode = attached offset tracks, focus orients
forward/up, dolly pulls back along view (**inference**
sign). No FOV is evidenced in any script handler.
`camera_position` condition queries now return the real
camera position (was hero position placeholder).

Data usage: cam_pos 301, cam_focus 263, camera 220,
camera_task 177, playercontrols 166, cam_goto 162,
cam_mode 114, switch_hero 108, slave_to 30, cam_free 16,
lockcamera 14, player2controls 12, rope 12.

## Test evidence (batch 7)

Synthetic (`tests/test_vm.c` player_tests):

- Turret aim+fire: scripted pilot axes kill a stationary
  fighter (30 hp, PURPLE LASER 12 dmg) in 90 frames,
  37 shots, 3 hits, 1 kill — shots only when aligned
  (dot > 0.995), direction is body forward.
- Slave rack fires on hero secondary button (frame 1).
- Plane: speed-up button throttle to 1.00, travelled
  24,503 in 300 frames at max vel 85. Tank: axis_y
  throttle 1, travelled 7,512. Controls lock zeroes inputs.
- Camera task: cam_pos attached + cam_focus mode 3 at the
  authored offset, cam_goto completes in 133 frames,
  cam_mode cockpit then cam_free mode 0, task finishes.

Africa phase-0 with scripted pilot (test harness bot, not
game AI: aim at nearest alien, fire when aligned inside
GREEN LASER range 18,000, hold secondary for the rack),
10,800 frames:

- **Wave-1 gate cleared: main passed pc 34 at frame 283.**
  Wave 1's 4 lfighters died to the hero turret (GREEN
  LASER damage 32 vs 30 hp: one hit each) and the mission
  advanced through later waves.
- End state: main blocked at pc 133 `wait_until
  number_of "aliens" = 0` (line 481) — a later wave gate;
  22 aliens alive, hero destroyed (attackers eventually
  kill the turret; the bot does not dodge or prioritise
  attackers), 900 objects created / 877 alive / 23
  destroyed, instructions 37,508, task nodes 208,123.
- Combat reconciled: shots 499, projectiles hit 39,
  expired 460, terrain 17, kills 17, damage events 39.
  Stub calls 22 across 8 keywords (alliedobjective,
  phasestart, phasemessage, playcdtrack, critical_group,
  hud, play_speech, do_procedure_until) — playercontrols,
  slave_to and camera are no longer stubs.
- Camera ends mode 1 (cockpit, gun hero) at the hero.
- Nothing was tuned: bot aim/fire rules and all game
  values are as shipped; hero death is the honest outcome
  of a stationary turret under attack waves.

gcc/clang `-Wall -Wextra` clean, ASan/UBSan clean,
CTest 3/3 (see batch report for exact runs).

## Unknowns / batch 8 proposal

1. Rendering/.ian: model bounds (real collision radius +
   sub-object boxes), cannon offsets, first rendered scene
   (Africa phase 0 through the camera state above).
2. Presentation keywords: phasemessage/phasestart/hud/
   objective flow, play_speech/dosound/playcdtrack,
   do_procedure_until stub (12 calls in Africa smoke).
3. Classification of the 934 unknown-area functions
   (render/input/sound/network mass) to size the remaining
   engine honestly.
4. Player details: auto-aim cone in fire, gun angle/yaw
   stops with child hierarchy, rope/pod phases, camera
   update from the render path, lockcamera effect.
