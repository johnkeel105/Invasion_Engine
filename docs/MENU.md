# Menu/ui shell (batch 12)

Clean-room implementation in `src/menu.c` + `include/menu.h`
(module name ours), SDL flow in `src/main_sdl.c`, tests in
`tests/test_menu.c` (CTest `menu`, `sdl_menu_smoke`). Ghidra
evidence (analysis only, never copied into `src/`):
`docs/ghidra-evidence/menu.c`, `menu2.c`.

## Retail inventory (evidence)

- **Menu strings**: `asc/language/menu.txt`, 226
  `#`-separated entries, loaded by `0x0044a9d0` into a
  pointer table (path `asc\language\%smenu.txt`, language
  prefix). Entries cover main menu (Start Game / Load Game /
  Game Options / Exit), options (Controls/Audio/Video/Music/
  Sfx Volume/Detail Level/Controller, Off/On,
  Keyboard/Joystick/Mouse), pause (save game / EXIT GAME /
  CONTINUE GAME), briefing/debriefing (MISSION BRIEFING,
  mission debriefing, victory/defeat, scenario score, total
  score), modes (arcade, body count, defence force, team
  play, campaign action, campaign tactics), scenario names
  (Africa … Virus Afrcica [sic]), battlescape commands
  (ZOOM IN/OUT, MOVE, ATTACK, DEFEND, OBJECTIVE, CENTER,
  NEXT/LAST UNIT…), network (host/join/session/ip address/
  modem…), video options (fog, mip-mapping, shadows, sky,
  bilinear/trilinear, lens flare), sound options (sound,
  3D sound, SPEAKER TYPE/GEOMETRY), difficulty
  (easy/medium/hard), credits roles, and high-score/name
  entry text. Index table is in `include/menu.h`, verified
  against the shipped file.
- **Modes/levels**: `asc/levels.txt` groups are modes —
  0-9 normal, 100 bodycount, 200 defenceforce, 300
  teamplay, 400 arcade, 500 campaign tactics, 600 campaign
  action (58 entries). Campaign action has 10 scenarios
  (incl. virus), the others 6.
- **Briefings**: `asc/language/s_*.txt` per scenario
  (`#`-separated: title, Date/Time/Location/Objective
  header with `@` line markers, briefing body, victory and
  defeat paragraphs); `s_*_tactics.txt` variants;
  `sv_*.txt` for virus levels (named in levels.txt
  `scenario_text`; other levels say `generic.txt`, a
  placeholder). Which file retail picks per level is
  inference from names/order.
- **Menu backdrop**: `asc/setup/setup.odl/.mdl/.wdl` is an
  attract scene (hero helicopter patrolling, camera_task
  dolly moves, fighters attacking), `pcobject/menu/*.ian`
  are 3D letter models, `ppm/menu/` holds `font16.ppm`,
  `n_font.ppm`, `loading.ppm` (INCOMING LOADING logo),
  `ragelotp.ppm`; `ppm/load/Loading01-09.ppm` are numbered
  loading screens (draw `0x0046e480` picks by level % 10),
  `ppm/setup/l0-l4.ppm` look like battlescape terrain
  tiles, `ppm/backgrnd/*.ppm` briefing backgrounds.
  That retail menus sit over the setup scene is inference.
- **High scores**: seeded by `0x0044a030` — tables per
  level/mode (9 entries each, random name triples from a
  table at `0x004c1a08`), plus campaign action/tactics
  tables; stored inside `incoming.cfg`.
- **Config**: `save\incoming.cfg` is 21 raw memory blocks
  (table at `0x004c1bc0`, sizes sum to exactly the shipped
  10,980 bytes): build-date string block (32, "Wed Apr 15
  16:24:58 1998" — version check), options (224), two
  state blocks (228/384), high scores (8,932, byte-sum
  checksum; mismatch reseeds via `0x0044a030`), key bindings
  (112), save-slot names (`save\file0.sav`… with `----`
  separators, 550), player/chat names (33-byte entries:
  player1, player2, taunts). Load `0x0046ed10`/`0x0046eb90`,
  write on exit confirm `0x00464110` (also plays the
  menu-move/confirm sounds via `0x0048c460`).
- **Saves**: `save\store.lev` (phasestart snapshot,
  `0x00487510`) is a 530,980-byte raw global-state dump;
  `save\file0-9.sav`/`quicksave.sav` are the same dump with
  a 12-byte header (sizes 528,684–725,268 by level;
  alignment at offset 12 confirmed against store.lev).
  Dumps contain absolute pointers (0x0054xxxx) — not
  portable. Shipped samples live in
  `__support/save/save/` (GOG save sync).
- **Battlescape**: init `0x004496e0` centres on the
  objective, sets controls-lock gate `0x005ccde8 |= 0x11`,
  copies camera state; menu.txt battlescape strings imply
  unit command (move/attack/defend/refuel/selfdestruct…).
- **Font**: `menu\font16.ppm` 17x19 pitch; batch 12
  measured the punctuation row from the sheet: cells
  0..11 are `! % ( ) - , ; : ' ? _ /` (no space cell —
  batch 10's mapping was off by one, fixed in both
  `src/menu.c` and the HUD in `src/render.c`).

## Implementation

- `menu_init` loads menu.txt (226 entries), options/progress
  and save-slot census. Screens: main, mode select, phase
  select (campaign scenarios locked past progress),
  options, controls, load, save, briefing, pause,
  confirm-exit, debrief. Keyboard (arrows/WASD, Enter/Space,
  Esc) and mouse click navigation in the SDL app.
- Options toggle real gates: sound/music/3D sound/speech
  map onto the sound engine (`-nosound/-nocd/-no3dsound`
  switches and speech gate), sfx volume scales master gain.
  Difficulty/controller/detail are stored and shown; no
  gameplay effect is evidenced yet.
- Briefing screen shows title + header/objective/body from
  the scenario file; debrief shows victory/defeat, scenario
  and total score; victory unlocks the next campaign
  scenario. Mission-end detection in the app (fail-complete
  or `goto_level`) is inference — retail lives/victory flow
  is unknown.
- **Deviations (named)**: config and snapshots are
  own-format text (`incoming.cfg`, `store.lev`,
  `fileN.sav` in `--save-dir`, default `save/`) because
  retail files are raw pointer dumps. Snapshot restore
  reloads the level and restores score/phase/hero hp+pos,
  not full VM state. Screen layout/colours are inference;
  backdrop is the setup attract scene darkened (pause uses
  the live scene), logo is `menu/loading.ppm`.
- Phasestart now writes the snapshot file (batch 10 queued
  the event only).
- Battlescape map overlay is a top-down unit plot centred
  on the objective (aliens red, humans green, hero white);
  command input not implemented.
- App boot: menu by default; `--level N` or `--pilot`
  skips straight into the phase (batch 9 behaviour);
  `--menu` forces menu, `--keys enter,down,...` scripts
  menu keys for headless flow tests, Esc in game opens
  pause instead of quitting.

## Verification

`tests/test_menu.c` (CTest `menu`): menu.txt census (226,
spot indices), mode/level mapping, locked-scenario refusal,
main→mode→phase→briefing flow with Africa briefing text
(ADATA), pause→options gate toggles + volume clamp, config
persistence round-trip, snapshot round-trip + slot census,
victory unlock + debrief continue, confirm-exit, mouse
click. Screenshots (640x480, viewed): `docs/images/
menu-main.ppm` (text 7,139 px), `menu-phase.ppm` (9,229),
`menu-briefing.ppm` (12,117), `menu-pause.ppm` (7,742);
PNG copies alongside. Local-only (retail textures/font).

`sdl_menu_smoke` CTest: dummy drivers, `--menu --frames
200 --keys enter,enter,enter,enter,back` boots to menu over
the setup backdrop, navigates to Africa campaign action
(level 600), phasestart writes `store.lev`, back opens
pause; screenshot saved. Builds: gcc/clang `-Wall -Wextra`
clean, ASan/UBSan clean, CTest 10/10 in all three.

## Ledger

279 → **287 partial** / 1,727 not implemented / 0 matched
retail. Menu/ui 2 → **5 of 38 (13.2%)**; config/snapshot
anchors land in file/io (1 → 6 of 16, 37.5%). Core logic
unchanged 44.5%; total real **24.6%** implemented, 0%
matched. The near-stringless unknown cluster
`0x00465d10–0x0046c440` (20 functions) is mostly
text-object/menu-character machinery (`0x0045d0b0`,
`0x00453b00` anchors) — still not implemented.

## Unknowns

- Exact retail menu layout/flow (3D text objects, demo
  mode attract timing, name entry/high-score screens).
- Options block layout in incoming.cfg (which bytes are
  music/sfx/difficulty), key-binding format, reset-options.
- Unlock/progress rules (is phase select even gated in
  retail?), difficulty effects, controller selection.
- Briefing file selection and background image per
  scenario; debrief statistics (buildings/friendly/alien
  destroyed counters exist in menu.txt).
- Battlescape command input, zoom, unit orders.
- Network menu (host/join) — batch 13 candidate with the
  network area.

## Batch 13 proposal

Remaining areas by size: core logic depth (312 functions —
per-kind attack steering, explosion/splash spawners,
reflect/team damage, rope/pod), rendering depth (118 —
materials, LOD, water, HUDPAG instrument HUD, lensflare),
unknown cluster (180 — text-object machinery + CPU-id +
texture loading), network (29 — DirectPlay session/host/
join, net game modes bodycount/defence/teamplay already in
levels.txt), input (11). Recommendation: **core depth
first** (gameplay feel, Africa pilot still dies to later
waves), rendering second, network last (needs two-instance
testing). Input is small enough to fold into core depth.

## Batch 15 menu machinery (2026-12-21)

41-entry menu-page dispatch table `0x004c1c80` identified
(pause/rebind/video/scoreboard/high-score/text-editor pages);
helpers implemented (fade/wrap/edit/dedupe/score/high-score),
pages identified not yet screens. See `docs/UNKNOWN.md`.

## Batch 18 menu pages as screens (2026-12-21)

The batch-15 dispatch-table pages are now screens, wired
from main/options/pause and back. Retail addresses are the
page functions; layout is inference (static text-item
structs in .data were not read), labels are menu.txt.

| Screen | Retail | Notes |
|---|---|---|
| mode select | idx2 `0x00452bf0` | 6 modes from levels.txt; retail row order/gating inference |
| controls hub | idx4 `0x004629d0` | player / controller type / configure / exit; configure routes by type (evidenced) |
| video | idx6 `0x00461f40` | detail, fog, mip, shadows, sky, bilinear/trilinear, lens flare, RGB sliders (-100..100%); resolution/fullscreen rows are platform inference; fog/shadows/sky/lensflare/detail/RGB have real renderer/window effect, mip/filter stored only (software rasteriser is nearest-sampled) |
| high-score entry | idx9 `0x0046a250` | name edit after qualifying mission score, then scoreboard |
| controller | idx10 `0x00467980` | configure / sensitivity / force strength / exit; sensitivity scales mouse/gamepad axes, force stored (no rumble device here) |
| keyboard rebind | idx11 `0x004687f0`, rows `0x004685f0` | 10 rows labels 37,38,41,42,39,40,43,44,45,46; capture + dedupe/swap (`0x00468c30`); bindings drive human input |
| mouse rebind | idx38 `0x00467120`, rows `0x00466b10` | 6 rows labels 37,38,43,44,45,46 + flip x/y (184/185); values >=256 are mouse buttons |
| joystick rebind | idx39 `0x00467f60`, rows `0x00467750` | 6 rows; SDL gamepad buttons/axes when controller=joystick |
| intro | idx13 `0x00469220` | presents/credits over attract backdrop, any-key skip; retail 3D-text/camera sequence not modelled |
| pause | idx14 `0x00466030` | continue/save/load/options/exit + quit confirm; retail save-row campaign gating not modelled |
| scoreboard | idx32 `0x00469a40` | 9-entry high-score table; retail 16-entry stat columns + 450-frame auto timeout not modelled |
| system info | idx36 `0x004614a0` | evidenced labels (186-193,195,196); CPU/video values unavailable shown "-"; total/session time live and persisted |

Deviations/inference: row-select capture instead of retail
sequential capture (joystick page evidenced sequential with
10-frame delay); SDL scancodes instead of DirectInput codes;
own-format config persistence for bindings/video/controller
(retail `incoming.cfg` is raw memory blocks); reset-options
row restores defaults immediately (retail confirm flow
inference). Options screen also gained controls/video/
system/intro/reset rows (row set inference).

Tests: `test_menu` page flows (hub->keyboard capture/dedupe/
swap/cancel, mouse flip+bind, controller sensitivity/force,
joystick bind, video toggles, system/intro, persistence
round-trip, reset) and CTest `sdl_pages_smoke` scripted keys
(`capture:<code>` token) through options->hub->rebind->
video (resolution applied 800x600) ->scoreboard->main.
Screenshots `docs/images/menu-{rebind,video,scoreboard,
system,intro}.png` (local-only, retail font).
