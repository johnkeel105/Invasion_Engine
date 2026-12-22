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
  not full VM state. (Batch 57: snapshots now capture
  and restore full mid-phase VM state; see below.) Screen layout/colours are inference;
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

## Batch 41 menu text machinery (2026-12-21)

Buckets 0x44d000 + 0x46d000 + 0x46c000 (17 functions)
behaviour-read (evidence
`docs/ghidra-evidence/batch41-menu.c`, incl. the
0x0045e600 HUD anchor). 13 implemented/credited, 4
proven dead (no ILT thunk, zero call sites in
calls.tsv, no aligned pointer entries) and not
credited: CreateTextObject alloc 0x0046ccf0 and
single-char create 0x0046d6e0 (both inlined into
0x0046d170), char-width table fill 0x0046d510 and
single-char width 0x0046d5f0 (the table is filled
elsewhere in retail; our fill equivalent exists but
the retail function is dead, so no credit).

Implemented: nth-of-list menu.txt pick 0x0044d060
(id 0 = empty, -1 terminates; sole caller video page);
gated debug print 0x0044d460 (line list drawn at
18 px step; retail draws immediately, white, bank
0x100); font-bank select 0x0044d640/0x0044d670
(banks 0x100/0x200, japanese glyph offsets
0x5d8/0x8b0, bank 0 shifts 0x300; sizes 28/15/7);
central text-item layout 0x0044d6a0 (centre-origin
coords — screen = x+320, y+240 — align 0 centre /
1 right / 2 left, correcting the batch-15 inference;
cursor-x arm; selection box in menu_render; glyph
quad submission unmodelled); animated text ease
0x0044df50 (step diff/8 clamped 2..25 px,
pi/64..pi/8 rad, 2pi wrap; intro title block eases
in); HUD message line 0x0046c1e0 (y=152, 310 when
the battlescape flag is clear — ours keys on map_on,
inference; filled rect x 30..608, y+4..y+8);
LenTextObject width 0x0046cca0 (rage0-3 logo glyphs
for bytes 0xfa-0xfd, width = model bbox + 1 - 10);
char placement 0x0046cdc0/0x0046cfa0 (140 units
ahead of camera, scale arm; basis copy unmodelled);
create 3D text objects 0x0046d170 (only rage glyphs
allocate, pool cap 50 = 0x1980/0xcc, width-table pen,
align modes; body spawn/draw unmodelled);
font/rage census 0x0046db30 (shipped ppm/menu pages
n_font/font16/ragelotp present, jfont1-3 absent;
rage sfx numbers unmodelled); mouse cursor quad
0x0046de70 (128x59 half-extents, cos spin after 500
frames; textured quad drawn as outline, inference;
SDL motion wired).

Africa pilot unchanged (gate 477, shots 611).
Ledger: 673 -> 686 partial (+13), menu/ui 55/106 ->
68/106 (51.9% -> 64.2%), total real 57.7% -> 58.8%,
matched 0%. Remaining menu/ui 38: largest buckets
0x44b000 (4), 0x449000/0x44a000/0x45d000/0x463000/
0x46d000-dead (3 each), incl. HUD draw 0x0045e600
and texture-page init 0x004996f0.

## Batch 42 menu frame/init + battlescape page (2026-12-21)

Buckets 0x449000 + 0x44a000 + 0x44b000 (10 functions)
plus phase-select page 0x004549c0, battlescape page
0x0045e600 (dispatch idx22 — not a HUD draw; the
instrument HUD is 0x00418090, batch 20) and builtin
texture registry 0x004996f0.  Evidence
`docs/ghidra-evidence/batch42-menu.c` + `batch42-ctx.c`
(callers 0x0040f1a0 frame, 0x00463330 page host,
0x00404380 odl init, 0x00424ff0 cmdline).  All 13
implemented/credited, none dead.

- Menu frame 0x00449030: cheat scan, language-cycle
  key, page dispatch, attract/cursor tail.  Ours:
  `menu_frame_step` + typed cheat feed + language
  cycle; screen switch is the dispatch equivalent.
- keychar.txt 0x00449c10: `#`-separated DirectInput-
  order key names under `asc/language/<prefix>`,
  `@` rows empty, cap 256.  Loaded in `menu_init`;
  binding labels still use SDL scancodes (deviation).
- Language select 0x00449db0: stored-id switch to
  the 0x004c0818 prefix table (./, Brazilian
  Portuguese, Dutch, English, French, German,
  Italian, LA Spanish, Swedish); ids 4/17/18 set the
  double-byte flag.  Indices past the table keep the
  default prefix (deviation).
- Options reset 0x0044a2e0 credited to
  `menu_reset_options`; menu init 0x0044a310 credited
  to `menu_init` + keychar/language load (raw cfg
  blocks remain own-format, batch 12).
- Typed cheat codes 0x0044b000, table 0x004c1e90:
  22 codes (NUMBERONEDACRESTREET … 
  MASTEROFTHEUNIVERSE), wrong key resets progress.
  Callbacks are the tiny cluster
  0x0044ab10..0x0044af80 — only 0x0044ab10 is a
  census row; the other 21 were missed by the census
  (noted, no rows invented).  Effects wired: cheat
  flag bits (HAVEALL/MASTER set the F-key set +
  unlock), render/shading mode values, level jumps
  700/701 recorded, gravity 0.5/0/5, strapline/tanks
  flags.  SDL text input feeds the matcher; flags +
  gravity carry into the mission on level start.
- Crosshair 0x0044b0a0: alpha fade 0.2/frame,
  32-frame pulse bracket by hover class; brackets
  drawn at the mouse in the battlescape.
- FPS meter 0x0044b4b0: current/worst/best/average
  with the retail >2.0 gate; `fps.txt` write
  unmodelled.  Shown on the phase page when enabled.
- Frame tail 0x0044bb90: attract idle after 1200
  frames (intro screen stands in, inference), cursor
  fade; difficulty select already credited batch 38.
- Phase select 0x004549c0: scenario rows + 8
  high-score rows (rank/score/name) + phase label
  drawn; per-phase/mode tables remain our single
  table (deviation).  Screenshot
  `docs/images/menu-phase-batch42.png` (local-only).
- Battlescape page 0x0045e600: usable/attacking
  counters (0x00439890/0x004398d0), focus name+hp%
  panel, toolbar icons (height -6000/-16000/-11000,
  zoom percent 0..200 step 2, toggles, prev/next,
  launch) in `vm_present_map_toolbar`, drawn as a
  labelled bottom row (glyph cells unmodelled).
- Builtin textures 0x004996f0: white/font16/smoke/
  lens02/rage/HUDPAG1/hudpag2/flack2 registered
  before .odl types; ours preloads the same 8 pages
  into the texture cache (sprite quad templates are
  the existing billboard rects).

Africa pilot unchanged (shots 611, kills 24, hp 150).
Ledger: 686 -> 699 partial (+13), menu/ui 68/106 ->
81/106 (64.2% -> 76.4%), total real 58.8% -> 59.9%,
matched 0%.  Remaining menu/ui 25, all singles:
0x45d000 text-object trio, 0x463000 page-host trio,
0x46d000 dead quartet (batch 41), error/print
0x43cd20/0x43ced0, quad submit 0x453da0/0x453b00,
0x452110, 0x454070, 0x459c70/0x459d00, 0x446ab0,
0x44e4c0, 0x409250, 0x468c70, 0x46e270, 0x46f130,
0x4762a0.

## Batch 43 menu singles (2026-12-21)

12 singles behaviour-read (evidence
`docs/ghidra-evidence/batch43-menu.c`), all reachable,
none dead, all implemented/credited:

- Battlescape markers 0x0045d0b0/0x0045d400/0x0045d9a0:
  marker pass over alive attacking/usable/selected
  bodies, selected pulse + rotating diamond, 16 px
  square otherwise, hp bar x-22 height hp%*32 clamped
  2..32, minimap blips in the 16..116 x 368..464
  inset (border via 0x00453da0).  Textured rrects
  drawn as outlines; minimap scale via map range
  (inference).  Screenshot
  `docs/images/battlescape-batch43.png` (local-only).
- End stats 0x00463220 + outcome dispatcher
  0x00463330: snapshot on mission end; outcome flags
  8 high-score / 0x10,0x20 advance / 0x40 clear /
  0x80 reset (screen mapping inference).
- Wrapped briefing text 0x00463df0:
  `menu_briefing_wrap` ('@' blank, wrap measure;
  per-line y fade unmodelled).
- Error report 0x0043cd20 (144 callers): format +
  CRLF, stderr + exit(-1); message boxes / memory
  dump are a named deviation.  Formatted text draw
  0x0043ced0: `menu_text_drawf`.
- Quad submit 0x00453b00 cell UV table + bordered
  rectangle 0x00453da0 (8 quads, 8 px border, cells
  0..7): geometry helpers, selection border drawn
  from them.
- Modem page idx28 0x00452110 as a screen: launch /
  comport 1-4 / baud 110..256000 / stop 1,1.5,2 /
  parity / flow control / exit, defaults
  {0,11,0,0,4} from .data, persisted; launch records
  the attempt only (no serial device — deviation).
  Reachable from the net page.  Screenshot
  `docs/images/menu-modem.png` (local-only).
- Backdrop presets 0x00454070: 6-entry table decoded
  (orbit centre, sky, ambient, fog, light dir),
  camera orbit radius 9000 / focus 12000.

Africa pilot unchanged (gate 477, shots 611).
Ledger: 699 -> 711 partial (+12), menu/ui 81/106 ->
93/106 (76.4% -> 87.7%), total real 59.9% -> 61.0%,
matched 0%.  Remaining menu/ui 13: 4 proven dead
(0x46ccf0/0x46d510/0x46d5f0/0x46d6e0, batch 41) +
9 singles (0x409250, 0x446ab0, 0x44e4c0, 0x459c70,
0x459d00, 0x468c70, 0x46e270, 0x46f130, 0x4762a0).

## Batch 44 menu finish (2026-12-21)

Last 9 menu/ui singles behaviour-read (evidence
`docs/ghidra-evidence/batch44-menu-audio.c` +
`batch44-ctx.c` callers).  6 implemented, 3 proven
dead; with batch 41's dead quartet that closes the
area — every remaining menu/ui function is dead.

- Basis builder 0x00446ab0 (caller char placement
  0x0046cdc0): three rows normalised (0x00413990),
  translation in the 0x004d70d8 column, then 3x3
  compose 0x00412220.  Ours `menu_basis_from_vectors`
  records rows + translation; compose unmodelled.
- Angle ease 0x0044e4c0 (caller text ease
  0x0044df50): diff/8, min pi/64, cap pi/8, crossing
  +-2pi wraps current and target.  `menu_angle_ease`;
  `menu_text_ease` angle arm now calls it.
- Mouse anchor sync 0x00459c70 (caller battlescape
  hover 0x0045a820): centred mode copies mouse to
  both anchor pairs, else anchor = mouse-(320,240).
- Intro camera path 0x00468c70 (sole caller intro
  page 0x00469220): waypoint advance, pos tol 10 /
  angle tol 0.05 per axis, sentinel pos.x=1234 loops
  to 0.  State machine only — waypoint data source
  unread (named gap).
- Loading fade quads 0x0046e270 (caller loading page
  0x004651b0, cl=0 dl=0x60 stack 0/0xc0 + fade
  alpha): two 640x240 half-screen rects, colour
  bytes scaled by alpha (ftol), packed ARGB,
  gradient flag swaps full/alpha-only corners.
  Textured submit (0x00414940 queue) is rendering.
- Player banner 0x004762a0 (caller nethostgo
  0x004891c0): once-only "PLAYER 1/2 %s" lines.
- Dead, not credited (no thunk, 0 callsites in
  calls.tsv, 0 direct E8, 0 aligned pointer dwords
  in the whole PE): 0x00409250 text-entry list loader
  (cap 132, "max text entries %d"), 0x00459d00 warp
  mouse to unit screen pos, 0x0046f130 charset
  collect.

Africa pilot unchanged (gate 477, shots 611).
Ledger: 711 -> 724 partial (+13 with audio),
menu/ui 93/106 -> 99/106 (87.7% -> 93.4%), total
real 61.0% -> 62.1%, matched 0%.  Remaining menu/ui
7, all proven dead (batch 41 quartet + 3 above) —
the honest ceiling, same as core.

## Batch 57 snapshot fidelity (2026-12-21)

Retail coverage, from evidence + objdump of the call
sites (Ghidra drops the register arguments):

- Phasestart `0x00487510` execute arm: stops sounds,
  zeroes three globals, phase count `0x0054da78`++,
  lockcamera 99, clears 32 player-slot records, then
  writes `save\store.lev` via `0x00448e80` with buffer
  `0x0054bd6c`, size `0x81a24` (530,980 bytes).  Before
  the write it bumps the main-pc global `0x0054da24`,
  records the next instruction's state in `0x0054da28`,
  and stores the RNG-ish global `0x005d343c` at
  `0x0054da90` — so the dump resumes just past
  phasestart.
- Reload `0x00487770`: preserves four fields across the
  read (`0x0054bd74` dword, `0x0054bd78` short,
  `0x0054cafc` dword, `0x0054cb00` short — score/lives
  class, exact mapping inference), reads the dump back
  over `0x0054bd6c`, resets both heroes' hitpoints from
  their type record (+0x68 -> body +0xb8), resets every
  instruction state to 1 except the saved main-pc state,
  then pre-snapshot clear `0x00487300`, a global-byte
  call, lighting setup `0x004878a0` (20), player update,
  VM walker, frame tail.
- Slot save `0x00487b00`: dumps `0x81a30` bytes from
  `0x0054bd60` (12 bytes earlier, so the first dword is
  the level id).  Slot load `0x00487b30`: zeroes the
  whole range, reads 12 bytes, loads the level named by
  the first dword (`0x004401d0`), reads the full dump
  over the state, pre-snapshot clear, then rewrites
  `store.lev` from the restored state.

Ours (`src/snapshot.c`, `include/snapshot.h`): versioned
own-format text (v2), header keys kept for the slot
census, doubles at %.17g, strings hex-encoded, object /
task references by id.  Captured: VM scalars (main pc,
flags, framecount, timers, RNG, waypoint/generation
points, refuel pads, gravity/drag, rope, lives/respawn,
difficulty/cheats, input, stats, stub counts),
instruction + procedure runtime state, every object
(all fields, anim nodes, trails, task/saved/order/
retired task trees with cursors and owned command
copies), camera + camera task, projectile/effect/sprite
pools (incl. wreck fragments), point lights, present
state (map/battlescape, objective, critical groups,
message slots, speech/CD, standings, waves), env
overrides, and terrain tile marks.  Not captured
(named): sound-engine voices, network session, queued
presentation events, language tables (reloaded with the
level).  Restore validates level instruction/procedure
counts before mutating; v1 header-only files still load
through the batch-12 fallback.

Wiring: phasestart (`PRES_SAVE_SNAPSHOT`) and save slots
write v2; slot load = fresh level + restore; respawn
reload restores `store.lev` over a fresh level load,
preserving current lives/score and resetting hero hp
from type (retail shape), falling back to a plain level
restart without a usable snapshot.

Determinism test (`tests/test_core.c` batch57): synthetic
mission (phasestart, bonuspoints, attacking alien,
spawning procedure with pause/create/task, pause +
wait_until main stream) snapshotted at frame 300;
reference run and fresh-VM restore both stepped 600
frames and matched exactly — framecount, main pc, flags,
score, RNG, object count, shots/hits/created/instruction
stats, and every object's id/destroyed/hp/pos/vel and
task cursor keyword (5 objects, 19 shots, 17 hits,
score 350).  Count-mismatch restore refuses untouched.
Africa pilot unchanged (gate 477, shots 611, hits 29,
kills 24, hero hp 150).  Ledger unchanged: 913 partial /
1,101 not implemented / 0 matched; four snapshot rows'
notes updated to the batch-57 implementation.

## Batch 58: menu layout constants

Retail text-item structs in .data (stride 0x28,
centre-origin y, sampled across menu pages): title
item y=-27 (screen 213); bank-0 (28px font) rows at
y=8, 43 (screen 248, step 35) with exit item y=78
(318); dense bank-0x100 (15px font) rows at y=-12,
3, 18, 33 (screen 228, step 15).  Wired:
`MENU_ROW_Y=248`, `MENU_ROW_H=35`, dense pages
(options/video/keyboard/mouse/phase/load/save/
scoreboard) at 228/15, title at 213 on row pages.
Which pages retail renders dense is inferred from
row count; per-page item arrays were sampled, not
fully mapped.  Briefing/intro/system/debrief/
highscore layouts remain inference.  Menu before/
after frame 30: 211,797/307,200 px differ (68.94%),
mostly bilinear filtering plus row/title moves.

## Batch 59: per-page item mapping

Full text-item arrays dumped from .data (stride 0x28,
id = menu.txt index, centre-origin x/y, flags low byte
align 0/1/2, bits 8-15 font bank 0/0x100/0x200) and
assigned via the 41-entry page dispatch table
0x004c1c80 (ILT-resolved).  Wired per page (screen
y = centre y + 240): main 0x004c2c78 (Start/Load/
Options/Exit, y=-44.5 step 35), mode 0x004c2d30
(arcade/campaign action/campaign tactics/network/
split screen/Exit, same geometry; our row set/order
still differs), pause 0x004c6c00 (y=-44.5 step 35,
confirm items follow), confirm-exit 0x004c68b0
(cancel y=-9.5, confirm y=25.5; our yes/no order
differs), controls hub 0x004c67d0 (y=-114.5..25.5),
controller 0x004c6db0 (configure y=-62 step 35),
video 0x004c6560 (14 dense rows y=-52 step 15, exit
383; retail order detail/lighting/fog/shadows/sky/
lens flare/mip/bilinear/trilinear/frame scaling/
red/green/blue/exit — our row set still amalgamates
resolution/fullscreen and lacks lighting/frame
scaling rows), audio 0x004c6200 (dense y=-7 step 15)
and options 0x004c6040 (bank-0 y=-62 step 35:
audio/video/difficulty/statistics/controller/reset/
exit) — our options screen amalgamates both, so it
keeps dense 228/15 as labelled inference.  Modem
0x004c2b18 non-uniform (launch 178 bank-0, dense
settings 233..293, exit 353) via menu_row_y.
Briefing 0x004c6b00 / debrief 0x004c6930 titles
y=-226 (screen 14); debrief six dense left lines
x=-288, y=-176..-96 step 16 (our three stats take
the first three); briefing dynamic bank-0 item
y=-56 (184) takes the brief title, body wrap below
is inference.  System 0x004c64d0 dense left item
x=-280 y=-90 (40,150) takes the value lines.
Highscore 0x004c7da0 dense rows y=-42 step 15 (198),
exit y=148 (388); score line at dynamic title
y=-79 (161).  Scoreboard 0x004c7a48 (human/alien
x=+-180 y=-35 dense, shots/missiles/deaths/kills
columns y=50/65) mapped but our list layout kept.
Still inference: rebind/phase/load/save/create row
geometry (generated rows, arrays not fully mapped),
intro (camera-path structs, no text items), options
amalgam, mode/main extra rows.  Menu frame 30
before/after: 4,323/307,200 px differ (1.41%),
mean |delta| 1.20 — main rows moved 248->196 start.

## Batch 60: options/audio/video alignment

The amalgamated options screen is split into the retail
pages (page functions read by objdump: options
0x004607f0, audio 0x00460e50, difficulty 0x00461ca0,
video 0x00461f40; defaults from options init
0x00449800).  Options (bank-0 178 step 35): Audio /
Video / difficulty / statistics / Controller / reset
options / Exit, routing to the audio, video, difficulty
(value + Exit, 248/283), statistics/system, and
controls-hub pages; reset asks yes/no first (items
0x004c6158, default no).  Audio (dense 233 step 15):
Music / Sfx Volume / sound / 3D sound / SPEAKER TYPE /
SPEAKER GEOMETRY / Exit with retail ranges — volume
0..100 step 1 (default 100, gain from the attenuation
table at 0x004c6338), speaker type 1..5 (default 4
stereo), geometry 5..180 step 5 (default 180, row
skipped while stereo, as retail).  Speaker config
applies through `sound_set_speaker_config`; the mixer
stays stereo (named deviation).  Retail Music toggles
the CD pause state; ours gates music.  SPEECH has no
retail row and is kept as a deviation row before Exit.
Video (dense 188 step 15) is in retail order: Detail
Level / lighting / fog / shadows / sky / lens flare /
mip-mapping / bilinear filtering / trilinear / frame
scaling / red / green / blue / Exit, defaults detail
high and every toggle on.  Bilinear/trilinear are
separate toggles with retail interaction rules (mip on
+ bilinear on, or bilinear on + mip on, sets trilinear;
trilinear on sets bilinear+mip); capability row-skipping
is not modelled (software supports every row), mip alone
is stored only (no mip chain).  RGB is retail
-250..250 step 10 shown as percent, stored as percent
-100..100 step 4.  Resolution/fullscreen have no retail
row and sit after the retail set, before Exit (named
deviation rows).  Lighting off takes the unlit
authored-colour path in the model/display-object paths
only (retail readers 0x00411c30/0x0041ad20; terrain
stays lit; unlit = fullbright 255, inference).  Frame
scaling on = accumulator pacing with catch-up; off =
one step per render, no wait (retail 0x0043f7d0);
headless `--frames` stays deterministic either way.
Config migration: legacy `sfx_volume` 0..10,
`gamma_*` -10..10, and `video_filter` enum keys still
load (scaled/split) and are still written alongside the
new keys.  The presents row is gone (retail has none);
intro is reached by attract idle and skips to the saved
page/main.  Screenshots: `docs/images/menu-options-
batch60.png`, `menu-audio-batch60.png`,
`menu-video-batch60.png` (local-only).  Dense rows still
render with the 19px font16 glyphs at 15px step
(pre-existing overlap; retail dense bank is smaller —
fixed batch 61).  Ledger unchanged: 913 partial /
1,101 not implemented / 0 matched retail.

## Batch 61: font banks + main/mode rows

The retail glyph table is initialised in .data at
0x004ba818 (stride 0x20: u0/v0/u1/v1 floats, w, h,
base code, kern partner, page), indexed by char code
plus bank offset (0 / 0x100 dense / 0x200 tiny, select
functions 0x0044d640/0x0044d670).  All three banks
share UVs into the "newfont" page (font census
0x0046db30; shipped as ppm/menu/n_font.ppm, 256x256,
cells ~30x23 px); only quad size scales: full-width
glyphs 31x24 / 15x12 / 7x6, advance w + 1 (emit
0x00415dc0).  Narrower: space 16/8/4, I 5/2/1,
1 16/8/4, most punctuation; ',' is taller (27/13/6),
'_' 30/15/7, dense/tiny '-' has a wider UV rect
(table anomaly, kept).  Zero table entries (no glyph,
no advance): " # & * < > [ ] ^ ` { | } ~, and $ outside
bank 0.  Lowercase duplicates uppercase.  Wired:
`render_font_glyph`/`render_font_text_width`/
`render_font_draw` (black-keyed atlas sampling,
luminance-modulated colour, font16 fallback when the
atlas is missing); menu rows/titles draw in their
page bank (dense: video/audio/highscore/keyboard/
mouse/joystick/phase/load/save/scoreboard, modem
settings; bank-0 elsewhere, modem launch/exit bank-0),
briefing body/debrief/system/debug dense, phase
high-score rows dense, FPS tiny.  HUD counters/
standings/lives use the tiny bank: retail 0x004179f0
calls the 0x200 select (0x0044d670) before each row —
batch 59's "counter bank is 0" was a misread of that
call (0x0044d670 sets bank 0x200, it is not a cursor
reset).  Dense 15px-step rows no longer overlap
(12px glyphs).  Title sits one row step above the
first row (the sampled y=-27/213 title only fits
pages whose rows start at 248; main/mode rows start
196 — placement inference).

Main/mode rows aligned to retail: main Start/Load/
Options/Exit with teamplay/score as deviation rows
after Exit; mode arcade/campaign action/campaign
tactics/network/split screen/Exit with bodycount/
defence/teamplay deviation rows after Exit (mode
step 28 instead of retail 35 so the deviation rows
fit — named deviation).  Network opens the net page;
split screen opens the two-player create page (second
local player unmodelled).  Screenshots (local-only):
`menu-{main,audio,video}-batch61-{before,after}.png`,
`menu-mode-batch61-after.png`; before/after pixel
diff main 27,049/307,200 (8.81%), audio 12,000
(3.91%), video 19,648 (6.40%).  Ledger unchanged:
913 partial / 1,101 not implemented / 0 matched
retail.  Africa pilot exact (gate 477, shots 611,
hits 29, kills 24, hero hp 150).

## Batch 62: generated-row geometry

Row functions read (keyboard 0x004685f0, mouse
0x00466b10, joystick 0x00467750, phase 0x004549c0,
scoreboard 0x00469a40): keyboard rows y=79 step 15
(screen 319/15, border 40,319..600,469), mouse y=132
step 16 (372/16), joystick y=134 step 16 (374/16),
phase y=50 step 16 (290/16, border 200,290..440,414),
rebind exit item y=8 (248).  Scoreboard rows
y=80-7*occupied step 15 with human/alien headers
x=+-180 and shots/missiles/deaths/kills columns
x=-80/35/150/265 (headers 75/60/30/15 above rows);
our high-score list takes the row geometry, stat
columns unmodelled (no per-entry stats tracked).
Mouse flip rows and load/save/create geometry remain
inference.

## Batch 63: load/save/create geometry, flip rows, scoreboard stats

- Load/save slots (page idx19 0x0046af00, items
  0x4c7da0 via ptr list 0x4c7f58): 10 dense rows
  y=-42 step 15 (screen 198/15), exit id2 y=148 (388).
  Wired (was 228/15 inference).
- Create page (0x00455930, items 0x4c3358): phase
  y=-224 (16), time id97 y=-171 (69), player craft
  dense x=-156 y=-105 (135), type y=198 (438).
  Start/exit rows remain inference (388/423).  Click/
  hover row pick is now largest-row_y-at-or-above-y,
  since create rows are non-monotonic.
- Mouse flip x/y are sequential capture steps 6/7 on
  page idx38 (0x00467120), displayed on the static
  label/value items y=-62/-27 (178/213), not generated
  rows; the rows-function flip arm is unreachable in
  the shipped build (label list terminates at 6).  Our
  list rows take 178/213, exit 248.
- Scoreboard per-entry stats tracked and drawn:
  shots/missiles/deaths/kills per high-score entry
  (mission stats from the VM: shots_fired,
  secondary_shots, hero_deaths — new counter at
  respawn entry — projectile_kills), persisted in the
  config highscore line (old lines still parse).
  Columns at retail x=-80/35/150/265 (screen
  240/355/470/585), rank x=-294, name x=-276
  left-aligned, human/alien headers x=+-180 at
  top-75, stat headers top-60/-30/-15/-30 (kills
  header right-aligned at x=305).  Score column at
  the human x is inference.  Screenshot
  `menu-scoreboard-batch63.png` (local-only).
  Ledger unchanged; Africa pilot exact.

## Batch 64: briefing fade, create start/exit

- Briefing body draw 0x00463df0: per-line grey fade
  constants 240/467 (full above y=240, to 0 at 467;
  exact curve inference), line step glyph height+1.
  Wired into draw_wrapped.
- Create start/exit: dense left items x=-300
  y=52/67 (screen 292/307) in items 0x4c3358[9..10];
  ours centred at those rows (was 388/423 inference).
- HUD y=28 flashing %s (0x004ef7ec): no direct writer
  in .text; BSS pointer written indirectly only.
  Row stays empty, honest.

## Batch 65: briefing body rect

Caller 0x00464954 sets the wrapped-text struct
(0x4d7410, stride 0x1c): x=0, y=scroll (init 480.0
at 0x4c690c, decreasing), +8=240.0, width=640.0;
draw 0x00463df0 centres each line in the rect.
Ours now centres briefing body lines full-width
(was x=60, width-120 left-aligned inference).
Retail scroll-up from y=480 not modelled; our y=214
static placement stays inference.

## Batch 66: split-screen start

Mode-menu split row opens the two-player create page
with `menu.split_screen` set (other mode rows clear
it); create start launches the teamplay level as local
split-screen instead of a network game.  See
docs/INPUT.md batch 66.

## Batch 67: briefing scroll + intro waypoints

Briefing/debrief scroll (objdump 0x00464a85 /
0x004652e2): y init 480.0 (0x004c690c / 0x004c6af8),
y -= frame_delta * 0.5 each frame (delta global
0x005cd7a4 clamped 0.2..8 in 0x0043f7d0, nominal 1
at 30 fps), reset to 480 when y < 240.  Wired:
`brief_scroll_y` reset on briefing load, stepped in
`menu_frame_step`, body drawn at scroll y (fade
240/467 from batch 64).  Screenshot
`docs/images/briefing-batch67.png` (local-only).

Intro camera path data found: pointer table
0x004c7948 indexed by the intro cycle counter
(1..3, case 2 of 0x00469220) -> waypoint-pointer
arrays 0x004c78b8/8d0/8f8/920.  Path 0 short
(4 + sentinel); paths 1..3 share head
(-10,0,560,pi,pi,pi) -> (-10,0,-40) ->
(-10,0,5,0,-pi/3,0) -> (-35,0,5,pi/4) ->
(15,0,5,-pi/4) -> (-10,-25,5,pi/4) ->
(-10,0,5,0,pi/3,0), then a 2pi spin on z/y/x
respectively, (-10,0,-290), sentinel 1234.
`menu_intro_waypoints()` exposes the tables; intro
render still does not drive a camera from them.

## Batch 68: intro logo path driven

Intro case 1 (objdump 0x0046926d): waypoint advance
0x00468c70 with the cycle-indexed table, viewport
setup 0x0041e9f0, then 0x0044df50 eases the logo
struct pos/ang toward the waypoint target (pos
diff/8 clamp 2..25, angle ease 0x0044e4c0) and draws
the 3D rage logo.  On path loop case 2 advances the
cycle 1..3 (spin axis z/y/x).  Wired:
`menu_intro_step` in `menu_frame_step`; the intro
draw projects the INCOMING title at the eased
pos/ang (focal 512/(512+z), cos squash, roll) —
2D text for the 3D logo is a named deviation.
Screenshots `intro-batch68-menu.png`
(local-only, test_menu intro shot).

## Batch 69: attract sequencer, RAGE logo, type conflict

- Attract resolved (page 20 `0x0044c170`, step
  `0x004eb91c`): idle 1200 on state 0 (not pages
  15/23/9/13) saves the page and runs intro ->
  credits -> high-score entries -> demo, then
  repeats; demo levels cycle 0..5 (PAD0..PAD5,
  counter wrap >5), not 0..9.  State 2 is the demo
  phase (PAD plays, live input off, idle frozen);
  PAD exhaustion in state 2 returns to state 0 and
  the sequence restarts; in state 0 the backdrop
  PAD loops via level reload.  Input restores the
  saved page and restarts the level as backdrop.
  Gameindex mode: intro first, threshold -1, pure
  demo loop.  Ours: sequencer steps intro (credits
  ride the intro screen) -> scoreboard -> demo
  ready; step timings inference; demo cycle 0..5;
  demo end restarts the sequence.
- Intro logo is the 3D word RAGE: menu init writes
  bytes fa fb fc fd, create-text `0x0046d170` maps
  them to types rage0..3 (roy.odl, `scale.5` on the
  type line, models pcobject/menu/{r,a,g,e}*.ian,
  texture menu\ragelotp.ppm); widths are model bbox
  x + 1 - 10, pen centred, glyph pos includes the
  literal +0.2 x quirk, bodies 140 units ahead of
  the menu camera.  Ours spawns the four letters in
  the backdrop scene and places them per frame
  (euler compose simplified); the 2D INCOMING title
  deviation is gone.  Type-line `scale` now parses
  (only the five rage types use it).
- Controller-type conflict (hub `0x004629d0`):
  after stepping the selected player's type, player
  2's type bumps one step same-direction under
  equality, same-parity (both "1"/both "2" sets),
  and both-mouse checks, in order, no re-check.
  Our 0/1/2 encoding maps only the equality arm.
- Modem/serial: page 28 is serial settings, phone
  entry is page 27; `0x0049aaf0` builds a DirectPlay
  compound address (phone/IP/comport chunks) and
  dialling lived in DirectPlay's providers — no AT,
  TAPI, RAS, or serial code in the game.  Recording
  settings and routing host/join is the faithful
  ceiling.
