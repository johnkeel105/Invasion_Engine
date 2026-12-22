# Input + file/io (batch 45)

Clean-room implementation in `src/input.c` +
`include/input.h` and `src/fileio.c` + `include/fileio.h`
(module names ours), SDL wiring in `src/main_sdl.c`,
tests in `tests/test_core.c` (`batch45_input_fileio_tests`).
Ghidra evidence (analysis only, never copied into `src/`):
`docs/ghidra-evidence/batch45-input-fileio.c` (20 functions).
Caller proof: calls.tsv + ILT thunk scan (both thunk
blocks, 0x401000 and 0x402000) + direct E8 scan +
aligned-pointer scan of the whole PE.

## Input: the last 14

All 14 remaining input functions behaviour-read; 13
implemented/credited, 1 proven dead.  Input is closed:
the only remaining function is dead.

| address | role (callers) | disposition |
|---|---|---|
| 0x0043d000 | DirectInputCreate + slot/key clear (d3dmain 0x00424b20) | `input_init` |
| 0x0043d180 | EnumDevices + per-device create/QI/format/coop/prepare/caps/name (0x00424b20) | `input_joystick_register`; SDL enumerates |
| 0x0043d4f0 | SetProperty helper (DIPROP struct) | **dead**: thunk 0x402185, 0 E8 callers, 0 aligned pointers |
| 0x0043d540 | keyboard CreateDevice/format/coop/buffer-size 0x80/acquire (0x0043d000) | credited vs SDL keyboard |
| 0x0043d6c0 | keyboard acquire, clears key arrays (wndproc gap 0x425d22/31) | `input_keyboard_acquire` |
| 0x0043d740 | keyboard unacquire (wndproc gap 0x425bec) | `input_keyboard_unacquire` |
| 0x0043d890 | shutdown: release effects/joysticks/keyboard/mouse/DI (0x00424b20, 0x00424fb0) | `input_shutdown` |
| 0x0043dac0 | CreateEffect Bounce/Fire/Explode by caps mask (0x0043d180, poll, prepare) | credited: `force_capable` + recorded effect, SDL rumble |
| 0x0043def0 | joystick poll (menu poll 0x0044c750 + gap caller in census-merged 0x00409d50) | `input_joystick_poll` |
| 0x0043e460 | axis normalise, centre deadzone (gap callers) | `input_axis_normalize` exact |
| 0x0043e520 | joystick prepare: axis range -1000..1000, deadzone, acquire, recreate effects (0x0043d180) | `input_joystick_prepare` |
| 0x0043e6b0 | force gain SetProperty (options reset, controller page, config load) | `input_force_set_gain` |
| 0x0043e720 | force effect play cases 1/2/4/8/0x10/0x20/0x40 (dispatcher, fire x2, controller page) | `input_force_play` |
| 0x0043f0f0 | force trigger dispatcher (0x004366a0, body collision, projectile collision) | `input_force_trigger` |

Retail model recovered:

- 16 joystick slots, stride 0xd8 at 0x005cde80; keyboard
  device separate at 0x005cebe0.  Force capability is
  caps bit 0x100 plus successful effect creation.
- Poll 0x0043def0: button bytes 0 / 0x80 newly pressed /
  0x81 held; six action binding codes in order fire
  0x20, secondary 0x80, speed-up 0x40, speed-down 0x10,
  roll+ 0x02, roll- 0x04 (same positions as VM_BTN_*);
  code <256 reads keyboard state, >=256 a second state
  array (ours: joystick button code-256, inference).
  POV hats in hundredths of a degree; diagonals set both
  neighbouring bits (4500 -> 0x44 etc).  Axes raw
  -1000..1000, y negated, deadzoned by 0x0043e460:
  f = 2(v-min)/(max-min) in 0..2, outside 1+-deadzone
  rescaled to -1..1, inside 0, no clamp.  Deadzone
  config globals 0x004efa78/7c; our default 0.2 is
  inference (the SDL layer's previous threshold).
- Force play 0x0043e720: magnitude x100 clamped to
  10000, except cases 0x10/0x20 clamp to 100 (retail
  quirk, kept).  Dispatcher 0x0043f0f0 gated on
  controller type 4 + force enabled + mode 1 + local
  hero; case 1 is a no-op there, case 2 magnitude 100,
  cases 4/8 magnitude from table 0x004b99a4 (stride 8,
  22 entries read: 60 20 128 96 64 40 32 32 144 20 20
  20 20 40 60 60 60 60 60 60 10 60; index clamped,
  retail unchecked), case 0x40 magnitude+duration.
- SDL wiring: gamepad registered at init (name, buttons,
  POV, rumble capability), polled through
  `input_joystick_poll` (dpad as POV, menu joy bindings
  reordered to retail bit order), gain from the menu
  force-strength row (x1000), fire/secondary edges
  trigger rumble (effect choice/duration inference).
  No gamepad on this box: registry/poll/force verified
  by synthetic tests only, rumble not felt.

## File/io first slice: 0x448000 cluster (6)

Largest file/io cluster.  5 implemented, 1 proven dead.

| address | role (callers) | disposition |
|---|---|---|
| 0x004488e0 | split line into <=16 words, 200-char cap, "line length too long." | **dead**: thunk 0x401fc3, 0 callers, 0 aligned pointers |
| 0x00448c50 | file size ftell/fseek-end/restore (wav loaders 0x00428400/0x00428510) | `fileio_size` |
| 0x00448ca0 | read file into capped buffer, "%s to big for buffer" [sic] (13 callers: ian, menu.txt, keychar, snapshot...) | `fileio_read_into` |
| 0x00448dc0 | read exactly N bytes (snapshot load 0x00487b30) | `fileio_read_exact` |
| 0x00448e80 | write whole file, "Write File error (%s)" (8 callers) | `fileio_write_all` |
| 0x00448f10 | read whole file into malloc size+1, NUL at [size] (0x0042d7c0, include loader, 0x00498810) | `fileio_read_all`; menu.c now uses it |

Deviations (named): retail fatals via 0x0043cd20 on
missing/oversize/write errors; ours returns -1/0/NULL
and truncates to cap, since callers already handle
missing data.  Debug xcopy hook and post-load callback
(debug flags) omitted.

## Accounting

Ledger 724 -> 742 partial (+18) / 1,272 not implemented
/ 0 matched.  Input 10/24 -> 23/24 (41.7% -> 95.8%),
remaining 1 proven dead — closed.  File/io 6/25 ->
11/25 (24.0% -> 44.0%), remaining 14.  Total real
62.1% -> 63.6%.

## File/io finish (batch 46): the last 14

All 14 remaining file/io functions behaviour-read;
12 implemented/credited, 2 proven dead, 2 of the 12
reclassified out (they were never file/io).  File/io
is closed: both remaining functions are dead.

| address | role (callers) | disposition |
|---|---|---|
| 0x00402284 | jmp thunk to exit flush (d3dmain, shutdown) | credited: thunk entry to `fileio_global_flush` (census counted it real) |
| 0x00409d50 | player input sample + demo record/playback (main loop) | credited vs input poll/SDL sampling; demo PADn.CTL unmodelled; **reclassified input** |
| 0x0043cf10 | formatted whole-file write, 400-byte buffer (FPS meter) | `fileio_writef` |
| 0x00446e90 | debug xcopy asset to temp\ (wav loader) | `fileio_debug_copy` gate; no shell-out (deviation) |
| 0x00446ef0 | fopen wrapper | `fileio_open` |
| 0x00446f10 | fclose wrapper | `fileio_close` |
| 0x00446f50 | file-size helper (duplicate of 0x00448c50) | `fileio_size` |
| 0x00447000 | global.dat register/append (index 700 x 0x3c, header 0xa41c) | **dead**: thunk only, 0 E8 callers, 0 aligned pointers |
| 0x00447470 | global.dat exit flush (via 0x00402284 thunk) | `fileio_global_flush` |
| 0x004488e0 | line splitter | **dead** (batch 45, re-proved) |
| 0x004495c0 | config bitfields -> option toggles (options reset, config load) | `fileio_config_translate` exact bit arms |
| 0x0047db80 | nested include push, cap 4 (.odl loader) | `asc_include_push/pop`; not yet wired into .odl include directive |
| 0x004878a0 | lighting transition setup (level load/reset) | credited vs env transitions; byte tables unmodelled; **reclassified rendering** |
| 0x00487b00 | snapshot raw dump write 0x81a30 bytes (debug keys) | credited vs `menu_snapshot_write` (own format deviation) |

Retail model recovered:

- global.dat is a pack file: 0xa41c-byte header
  (count at +4, next-offset at +8 starting 0xa420,
  700 entries stride 0x3c: name 0x34, size, offset),
  file data appended 16-aligned; exit flush rewrites
  the header at offset 0 only when the mode word's
  0x80 dirty bit is set, then closes.  The
  register/append arm has no callers in the shipped
  binary (dev-time packer path, dead), so only the
  flush is modelled, header supplied by the caller.
- Config translate: nine option toggles default on;
  flag word 1 clears by missing bits (0x10000/20000/
  40000/1/2/4/8/0x10), toggle 9 is bit 7; flag word 2
  clears four more (2/0x100/4/1) and sets/clears three
  extras; flag word 3 bit 0x200 arms a display arm.
- Include push: parent cursor skips whitespace/
  comments first, included file read whole, stream
  switches at line 1, parent saved on a 0x10-stride
  stack, cap 4 nested ("only %d nested includes").
- 0x00409d50 is the per-frame two-player input sample
  (controller types keyboard/mouse/joystick into
  button bits 0x20/0x80/0x40/0x10/0x02/0x04 and axes,
  same bit order as the joystick poll) plus demo
  record/playback against asc/pads/PADn.CTL (0x70800
  cap); the "file %s too big for buffer" string that
  classified it file/io is only the demo-load check.

## Accounting (batch 46)

Ledger 742 -> 754 partial (+12) / 1,260 not
implemented / 0 matched.  File/io 11/25 -> 21/23
(44.0% -> 91.3%; denominator drops 2 by
reclassification), remaining 2 proven dead — closed.
Input 23/24 -> 24/25 (96.0%), rendering 32/167 ->
33/168 (19.6%).  Total real 63.6% -> 64.7%.
Remaining live mass: rendering 135, network 36
(library/CRT 198 never ported by design).

## Batch 64: demo PADn.CTL

Format from shipped PAD0..9.CTL (sizes all 16+16n),
playback in 0x00409d50, gap recorder 0x00409a90 /
flush 0x00409a40 (no callers in shipped build — dev
recording path dead; playback live when state 0/2,
level%100<10, level<101, i.e. attract/demo).  Record:
{int32 controller=0, uint32 buttons, float axis_x,
float axis_y}; recorder ORs a random/state byte into
buttons<<16, so only low byte meaningful.  Cap 0x7080
records.  Ours: src/demo.c, --demo-record/--demo-play,
clean low-byte buttons (deviation).  Pilot 900-frame
record->playback: shots 310=310, hp/objects exact,
kills 5 vs 7 (float32 axis rounding).

## Batch 65: attract demo playback

Menu attract idle (1200 frames, batch 42) now starts
PAD playback instead of only the intro page: level
cycles 0..9 across idle periods (retail level choice/
cycling unresolved — inference), loads
asc/pads/PAD<level>.CTL (Pad<n>.ctl case fallback),
plays it as player-1 input in the real level; any
key/mouse/controller input exits to the saved menu
page, demo end returns to the menu.  Headless proof:
1350 menu frames -> "attract demo level 0: 4769
records", state playing.  Unresolved: retail state
0/2 semantics, whether attract shows intro first,
demo-end cycling vs menu return.

## Batch 66: split-screen player 2

Retail evidence: split toggle DAT_0054bd6c (debug-key
arm in batch-19 evidence) sets player count
DAT_0054bd68 = 2 and multiplayer DAT_0054bd70 = 1;
mission scripts spawn both craft (`create hero selected`
+ playercontrols, `create hero2 selected` +
player2controls in the multi mdl files) and carry
`camera user 0 cockpit` with `camera user 1 cockpit`
commented out in shipped data.  The two-player input
sample 0x00409d50 (batch 46) feeds both players.

Ours: mode-menu split row -> create page with
`menu.split_screen`, start (or `--split`) calls
`vm_set_split_screen`, which sets multiplayer so both
heroes respawn in place.  hero2 is tracked on the VM
(create hero2, snapshot relink; snapshot format v4 adds
split/lives2/respawn2 + hero2_deaths).  P2 death runs
the same state-8 150-frame countdown and in-place
respawn as the multiplayer hero arm; lives2 is a gate
only.  P2 input: second gamepad when present, else a
fixed IJKL cluster (U/O roll, RShift fire, RCtrl
secondary, [ ] speed) — retail per-player controller
config/rebind page unmodelled, named deviation.
Pilot flies both craft in split.  Tests: input[1]
yaws/fires hero2 only, hero untouched; P2 death ->
respawn, lives2 unchanged.

## Batch 67: per-player config + score

Retail controls hub 0x004629d0: row 0 toggles player
index DAT_004efad0; controller type is per player
DAT_004d6968[player] (0/1 keyboard sets, 2/3 mouse,
>=4 joystick slot type-4, conflict resolution between
the two players' types in the hub tail); rebind rows
index bindings by type (keyboard 0x004685f0 reads
table[type*10 + row]).  Ours: hub row 0 toggles
`controls_player`, row 1 cycles that player's type,
configure/rebind pages edit that player's
kb/mouse/joy bindings + flip, persisted as
controller2/kb2_bindings/mouse2_bindings/joy2_bindings/
flip2_* (legacy configs keep P2 defaults).  P2
defaults are the batch-66 IJKL cluster as rows.
SDL P2 input reads the P2 set by type (mouse type
shares the single mouse — deviation; joystick type
uses second gamepad + joy2 bindings).  Retail
type-conflict auto-adjust unmodelled.

Per-player score: retail counters 0x004179f0 multi
arm reads hero body +0xc4 (score) / +0xc0 and roster
standings "%s: %d" with leader grey.  Ours:
`present.player_score[2]`, +1 per hero/hero2
projectile kill (net roster died score++ shape;
bonuspoints stay P1), split halves show own score
row + PLAYER 1/2 standings.  Snapshot v5.
