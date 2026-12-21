# Incoming decompilation

Clean-room reimplementation of *Incoming* (Rage Software, 1998), starting
with the core game logic in clean C.

## Source of truth

- Retail data: the user's own GOG installer `setup_incoming_2.1.0.16.exe`,
  from the private `johnkeel105/Archive` release `Incoming`.
- Users supply their own copy of the game. No retail assets or binaries
  are shipped from this tree; `data/` is local-only working space.
- The installer is extracted, never executed, for inventory.

## Method

1. **Inventory first.** Every binary and data file in the install tree is
   listed with size and SHA-256, and marked required / not required.
   `incoming.exe` is the expected core binary (about 950 KB in the GOG
   build); the inventory confirms or corrects that.
2. **Function census and ledger.** Candidate functions, hard-referenced
   functions, library/middleware mass, and structural non-functions are
   counted separately, programmatically, from `ledger/functions.csv`.
   No percentage is claimed from a candidate denominator.
3. **Module map from evidence.** Original `.c` file layout is recovered
   from source-path/assert strings, RTTI or registration tables where
   present, string clustering, and call-graph locality — in that order
   of trust. A module name is only used when the evidence supports it.
4. **Clean C, core logic first.** Ghidra output is analysis evidence,
   not shipped code. Each module is written as clean C (`.c`/`.h`)
   mirroring the inferred original file structure, behaviour-matched
   against the retail binary, with the ledger mapping every function
   address to its file and status: not implemented, partial, matched
   retail, or deviation.
5. **Verify.** The C tree compiles on its own, unit tests cover the
   pure-logic modules, and progress is reported as plain percentages
   per area, matched-retail first.

## Progress

Plain state. Per-area percentages are over real functions only
(structural non-functions excluded), from `tools/ledger_count.py`:
implemented = partial + matched retail. Nothing is matched retail
yet, so matched is 0% everywhere — implemented means behaviour is
written and tested, not proven identical to retail.

- Inventory: done (batch 1, `docs/INVENTORY.md`).
- Function census/ledger: done (batch 2, `docs/GHIDRA_CENSUS.md`) —
  2,014 rows, 1,166 real functions. Batch 8b classified 748 of the
  934 unknown-area functions with held-out-validated propagation;
  batch 9 merged the proposal into the ledger (186 remained
  unknown, `docs/CLASSIFICATION.md`); batch 15 read the five
  biggest unknown clusters and reclassified 71 more;
  batch 19 behaviour-read the last 115 — unknown area is
  now 0 (`docs/UNKNOWN.md`).
- Text-data core: implemented as argument consumption, not yet
  matched retail (batch 3, `docs/PARSERS.md`). All 72 shipped
  .mdl/.odl/.wdl files parse with zero unknown keywords
  (66,367 commands, 142,617 arguments).
- Execution core: condition compiler/evaluator, instruction VM
  (main stream, 5 procedure-instance slots, per-object tasks),
  and create/object instantiation from .odl types (batch 4,
  `docs/VM.md`). All 3,951 shipped conditions compile.
- Movement/combat: dynamics records from .odl (13 kinds, retail
  load-time scaling), steering + per-frame integration, terrain
  height/tile grids with ground height, and goto/patrol/
  attack/shoot/defend/stop/set_vel/land/hurt task semantics
  (batch 5, `docs/MOVEMENT.md`).
- Projectiles: weapon table (26 hardcoded entries patched from
  weapon types at load), 40-slot projectile pool, flight/
  lifetime/terrain/guided behaviour, side-rule collision and
  damage/death (batch 6, `docs/PROJECTILES.md`). Attack now
  kills with real projectiles in synthetic tests.
- Player/camera: `playercontrols`/`player2controls` per-kind
  input mapping (turret pitch/yaw, ground throttle axis,
  flying persistent throttle), hero forward fire + secondary/
  slave-rack flag, `slave_to`, rope controls, `switch_hero`,
  and the script camera (`camera`, `camera_task`, `cam_pos`/
  `cam_focus`/`cam_goto`/`cam_mode`/`cam_free`, `lockcamera`)
  as headless state (batch 7, `docs/PLAYER.md`). First
  playable path: a scripted pilot (test harness bot) clears
  Africa phase-0's wave-1 gate at frame 283 and the mission
  advances to pc 133 before a later wave gate, hero
  destroyed by attackers; 499 shots, 39 hits, 17 kills in
  10,800 frames.
- Models + first visible scene: `.ian` format derived from
  the retail loader + shipped files; all 846 shipped models
  parse and reconcile (122,210 verts, 73,926 faces; DEAF/
  DEAD/plain/none collision variants named, retail honours
  only DEAF authored boxes). Real model radius/bounds,
  cannon spawn offsets, and gun elevation stops wired into
  gameplay, replacing inferred values. Minimal software
  renderer (terrain tiles, `.ian` meshes, authored sky/fog/
  light, batch-7 camera) renders Africa phase 0 at frame 600
  to `docs/images/africa-cockpit.png` and
  `docs/images/africa-chase.png` (batch 8a, `docs/IAN.md`,
  `docs/RENDERING.md`).
- Windowed presentation: SDL2 app (`src/main_sdl.c`) presenting
  the software renderer at the fixed retail 30 fps, keyboard/
  mouse input mapped to the retail-shaped input state, phase
  select from `asc/levels.txt` (58 entries). Renderer completed
  from render-path evidence: authored sky gradient/cloud plane/
  sun billboard, terrain tile mirror bits, child-object hierarchy
  rendering, retail focal length 512px, fog 13000-22000 defaults,
  world far 20500 (batch 9, `docs/RENDERING.md`). Africa and Moon
  screenshots in `docs/images/`.
- Presentation/mission flow: phasestart, phasemessage/
  levelmessage (typewriter reveal, text from
  `asc/language/phase.txt`), alliedobjective, critical_group
  (wipe = mission fail), hud/map state, mission_fail,
  do_procedure_until definition-close fix, and
  play_speech/playcdtrack/dosound/startwave as queued,
  timed presentation events (no audio output yet) with
  retail blocking/channel semantics. HUD/text overlay in
  the renderer using the retail `ppm/menu/font16.ppm` sheet;
  Africa HUD screenshot in `docs/images/africa-hud.ppm`.
  Africa pilot stub calls 37 → 0 (batch 10,
  `docs/PRESENTATION.md`).
- Sound: sfx registry (7 hardcoded + .odl definitions,
  Africa 41 entries), 80-voice positional mixer
  (min/max attenuation, pan), speech channel at −5 dB,
  CD-track Ogg music via libvorbisfile (GOG shim mapping),
  weapon-fire and engine-loop sfx, SDL audio output with
  `--nosound/--nocd/--no3dsound` gates and `--audio-wav`
  mix dump. Africa pilot mix RMS 0.155, speech onset at
  frame 103, 0 clipped (batch 11, `docs/SOUND.md`).
  Ledger: 279 partial / 1,735 not implemented / 0 matched.
- Menu/ui shell: menu.txt string table (226 entries),
  main/mode/phase select (campaign lock by progress),
  options toggling real sound gates, briefing from
  s_*.txt, pause/save/load slots, confirm-exit, debrief
  with unlock; setup attract scene as backdrop; phasestart
  snapshot written (own format — retail store.lev/cfg/sav
  are raw pointer dumps, named deviation); battlescape
  top-down unit plot. App boots to menu; --level/--pilot
  skips in. Screenshots in docs/images/menu-*.ppm
  (batch 12, docs/MENU.md).
  Ledger: 287 partial / 1,727 not implemented / 0 matched
  retail.
- Core gameplay depth: per-kind attack steering with
  evidenced aim/fire geometry (lead, fire-angle, secondary
  random gate), ENERGY-only range gate, player auto-aim
  gate, effects/sprite pools with death explosions, hit
  sparks, bomb/shell spark spawners and satellite splash,
  damage rules (invulnerable/reflect/no_collision/
  hierarchy/volatile), rope/pod phase machine, dock/
  power_up/animate/rotate_gun and create-flag handlers,
  input core. Static stub occurrences across all 41 .mdl
  1,992 → 1,209 (rest network/environment/structural);
  Africa/Moon pilot stub calls 0 (batch 13, docs/CORE.md).
  Ledger: 314 partial / 1,700 not implemented / 0 matched
  retail.
- Rendering depth: environment keywords (fogging with
  retail 8000/21000 defaults, direct/ambient lighting
  transitions over frames, mission sky flat-gradient
  blocking transition + model swap, startwuf/startsmoke
  sprite spawns, settrail twin emitters with 20-node
  ribbons), face-material shading (flat vs smooth vs
  black-key by material bits), sprite-node billboards
  (nav lights/engine glow), textured effect/sprite passes
  replacing sized points, ground shadows, animated water
  pass, HUDPAG instrument overlay + hud arrows + lens
  flare. Environment stub occurrences 137 → 0; remaining
  static stubs are network + structural only (batch 14,
  docs/RENDERING.md). Ledger: 317 partial / 1,697 not
  implemented / 0 matched retail.
- Unknown clusters + depth: menu-page dispatch table
  (41 pages) identified — pause/rebind/video/scoreboard/
  high-score/text-editor machinery; texture PPM/mip/resize
  cluster; CPU-id cluster (library/platform, not
  implemented). Implemented menu/input helpers, HUD shield
  percent, texture image ops. Depth: turret obstruction
  grid is a retail polarity bug (never blocks — omission
  matches retail), team 0x600 gate, nextdestroy morph,
  collision side-copy fix, globalise = grid exemption,
  40-frame speech suppression, low-health speech lines
  played (batch 15, `docs/UNKNOWN.md`). Ledger: 335 partial
  / 1,679 not implemented / 0 matched retail; unknown
  186 → 115.
- Network: clean-room UDP loopback/LAN (no DirectPlay —
  named deviation) modelled on the retail ghost/shot/
  netbaddie/roster/chat/timer design; host/join, hero
  state sync + remote rendering, shot/damage messages,
  host-owned netbaddies, chat, team-play menu + mode.
  Net keywords were the last stubbed family (608 static
  occurrences) — now 0. Two-instance loopback test
  deterministic; real-UDP leg skips in this sandbox
  (sendto EPERM). Batch 16, `docs/NETWORK.md`. Ledger:
  367 partial / 1,647 not implemented / 0 matched.

- Packaging (batch 17): source/linux/windows packages in
  `dist/` via `tools/package.sh`, audit-enforced exclusion
  of retail data; data auto-detection; Winsock port
  (Windows cross-compiled, not run). Menu pages as screens
  (batch 18): rebind/video/scoreboard/high-score/intro/
  system pages, bindings drive input. Unknowns finished
  (batch 19): all 115 remaining functions behaviour-read
  and reclassified (unknown 115 → 0); implemented mission
  timer HUD/fail, battlescape pan/orbit/drag-select, menu
  screen transitions, voice stealing + stop-all,
  low-health smoke. Rendering depth (batch 20): vertex
  front-end lighting from 0x00412eb0 (directional sign
  fix, point-light term, 255 clamp, quantised fog),
  instrument HUD + counters/standings, terrain-draped
  shadows, sphere earth/earthcloud + kill-earth
  sequence + fade quad. Core-logic depth (batch 21):
  keyframe hierarchy/animation controller from `.odl
  animate` clips, last absent-from-data handlers
  (set_color/setfuel/cam_patrol/move_to/stationary_attack),
  team-gate/low-health/refuel/morph field unknowns resolved,
  battlescape order dispatch (move/attack/defend/refuel/
  stop/land/kamikaze/self-destruct with script-task
  restore). Battlescape completion + create region
  (batch 22): hover classification + click dispatch on
  release, modifier additive/toggle selection, ack
  speech, prev/next cycling, right-button command menu
  (REFUEL/STOP/LAND/SELFDESTRUCT/KAMIKAZE, table
  extracted from .data), create-game page for
  bodycount/defence/teamplay; 14 functions reclassified
  core -> menu/ui/audio by behaviour reading. Lens
  flare + radar (batch 23): five evidenced diamond
  elements per light (sizes/cells/factors/intensity
  from retail tables, centre fade, additive, no
  occlusion) replacing the inference chain; heading-up
  radar (centre 320,415, scale 60/17000, cutoff 16000,
  HUDPAG1 background, unit heading arrows by side/kind
  colour table, projectile triangles). Sprite draw +
  terrain front-ends + markers (batch 24): sprite pool
  gates (1 <= camZ < 20000, screen half-diagonal > 1.5
  px, pool order), terrain high/low detail grids (5x5
  vs corners, global toggle+lock gate), tile UV windows
  replacing mirror-flip inference, orientation order
  fixed, sphere cull radius 4200, water 2x2 wave quads
  before objects, target-marker diamonds (hudpag2
  cells, 14/20/selected-pulse sizes, spin/flash).
  Operate/oncollision dispatch (batch 25): fifth
  callback table at 0x004cff30 recovered; death dispatch
  with damage-stage type advance (newburn/newbang
  families, phasemessage 94 radar stages), per-frame
  operate dispatch (burning/bang/burn smoke,
  groundeffect wash, sink state), grid/global-list and
  create/find helpers credited as functional equivalents.
  Operate remainder (batch 26): all 39 table callbacks
  dispatch (spin part matrices, blamp point-light ring,
  bradar/spinengines, bhelipad refuel/repair,
  PlaneEngine smoke/flameout, bshield pulse, brocket/
  bflames/burnoil emitters, bombexplode delayed
  detonation, makefrags/makefragsoil/ClearWaypoint);
  no shipped operate/oncollision name stored-only.
  Core buckets (batch 27): 0x40d000 point-light/frustum/
  hierarchy, 0x43f000 initgame/rand-table/frame-loop/
  cheat F-keys (F2 EASY SHOOT, F3 INVUN, F4 INF LIVES,
  F5 INF WEPS, F6 SMART, F10 FRAME WAIT OFF), 0x478000
  per-weapon projectile behaviours (plasma/satlaser/
  green-energy/big-shell trail lights, debris, smoke);
  7 functions reclassified core->rendering/input.
  Core buckets (batch 28): 0x429000 editor basis-row
  setters (editor-only) + hero dock attach state 9
  (bepod/bhelipad, now implemented) + battlescape
  state-13 spin; 0x42e000 object/baddie slot alloc,
  body init, operate lookup, ambient colour (all
  equivalents credited); 0x43b000 condition atom
  evaluators (closest-distance/rand/framecount
  credited, operator/number/flag variants dead —
  evaluator inlines them). 7 dead, 3 editor-only
  identified, not credited.
  Ledger: 513 partial / 1,501 not implemented /
  0 matched retail
  (2,014 rows incl. structural).

| area | functions | implemented | matched retail |
|---|---:|---:|---:|
| core logic | 570 | 66.3% | 0.0% |
| rendering | 167 | 19.2% | 0.0% |
| menu/ui | 102 | 50.0% | 0.0% |
| network | 54 | 33.3% | 0.0% |
| audio | 31 | 71.0% | 0.0% |
| file/io | 25 | 24.0% | 0.0% |
| input | 19 | 31.6% | 0.0% |
| library/CRT | 198 | 0.0% | 0.0% |
| unknown | 0 | — | — |
| **total (real)** | **1,166** | **44.0%** | **0.0%** |

## Run it

With your own copy of the game (GOG install dir or
extracted app tree; auto-detected, or `--app DIR` /
`INCOMING_DATA=DIR` — see docs/PACKAGING.md):

```sh
cmake -S . -B build && cmake --build build
./build/incoming               # menu (setup-scene backdrop)
./build/incoming --level 0     # straight into Africa phase 0
./build/incoming --level 4     # Moon
./build/incoming --list-levels
./build/incoming --net-host --net-name Hosty    # teamplay
./build/incoming --net-join 127.0.0.1 --net-name Guesty
```

Menu: arrows/WASD + Enter, mouse click, Esc back. In game:
arrows/WASD or mouse aim, left mouse/Space fire, right
mouse/Ctrl secondary, Q/E roll, PageUp/PageDown speed,
Esc pause menu. Multiplayer: Team Play on the main menu
(host/join/name/address) or --net-host/--net-join;
Tab chat in game.
`--camera chase|cockpit`, `--pilot` (test-harness bot),
`--frames N --screenshot FILE.ppm` for headless runs
(`SDL_VIDEODRIVER=dummy`). Sound on by default;
`--nosound`, `--nocd`, `--no3dsound` (retail switches),
`--audio-wav FILE` dumps the mix to a wav instead of a device.

## Layout

- `src/`, `include/` — the clean C reimplementation
- `ledger/` — function census and per-function status (CSV, script-counted)
- `tools/` — analysis tools written for this project (see `TOOLS.md`)
- `docs/` — inventory, module map, format notes
- `tests/` — unit tests for reimplemented logic
- `data/` — local retail data, never shipped
