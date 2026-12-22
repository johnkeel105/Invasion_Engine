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
  Core buckets (batch 29): 0x446000 basis shear helpers
  (steering equivalents; one dead), 0x477000 ground
  height incl. object tops + wide/water variant (now
  implemented, HUD altitude wired), projectile pool
  init, BOMB 1 gravity behaviour, PLASMA BOLT 1/4 +
  SPARK2/3/4 spin behaviour, tracer velocity re-aim;
  0x487000 pre-snapshot type clear, label registry,
  instruction emit (equivalents credited).
  Core buckets (batch 30): 0x412000 matrix helpers
  (3x3 mul/diagonal/euler/dot/3x4/3x3xvec), 0x439000
  land shear sign, capped distance, unit-pool
  counters (cond atoms 9/14/15), PLACES reset;
  0x47d000 sprite spawn variants + tick
  frame-advance implemented. All 18 reachable,
  credited/implemented, none dead.
  Core buckets (batch 31): 0x40c000 wreck geometry
  implemented (kind 4 face shatter + subdivision,
  kind 5 vertex explode, updates, fragment rendering);
  0x421000 model/sprite allocs + frame pacing credited,
  debug overlay not credited; 0x43e000 DirectInput
  joystick reclassified core -> input (init/poll/
  acquire credited vs SDL gamecontroller, force
  feedback not implemented); 0x443000 destroy/unit
  update credited, one dead copy.
  Core buckets (batch 32): 0x47e000 asc reader helpers
  (skip/expect/intern/get_token credited, find
  0x0047e670 implemented as asc_find); 0x420000 model
  alloc variants credited; 0x428000 three dead camera
  helpers + editor 0x00428c90, none credited;
  0x433000 stationary dispatch + ancestor walk
  credited, aim alignment 0x004337e0 and obstacle
  scan 0x00433950 implemented.
  Core buckets (batch 33): body collision
  0x47a870/0x47a210 implemented (other-side box
  push-out, terrain corners, impulse damage), cannon
  recoil 0x43c730, create-page preview craft
  0x453610/0x453480 reclassified to menu/ui and
  implemented as preview state/rotation/recreate;
  nearest-object/pad/alloc/morph helpers credited;
  4 dead, detach + debug totals not credited.
  Africa pilot gate 436 -> 472, shots 561 -> 629
  (alien rams hero gun, collision push-out), kills
  24 / hero hp 150 unchanged.
  Core buckets (batch 34): death state machine
  implemented — flameout/sinkout1 type word
  (type+0x66), death install 0x491850, sink handler
  0x491410 (smoke, vel damp 0.9, ground-300 cleanup),
  fall handler 0x491510 (420 frames, fall vel
  0.09 +0.025 cap 20, random spin, smoke); group
  counts drop only at cleanup. Nearest group member
  0x4909b0 implemented for attack/shoot group.
  Task walker 0x490c10 credited (was uncredited);
  group/type lookup, hierarchy instantiate, vec
  length, rigid inverse credited; basis builder
  0x413b10 editor/dead-chain, not credited.
  Africa pilot gate 472 -> 477, shots 629 -> 571
  (dying aliens untargetable), hits 29, kills 24,
  hero hp 150 unchanged.
  Core buckets (batch 35): take_to carry implemented
  (pod follows rope end, sway, release within 250,
  rope 2 -> 3); death smoke sprite cadence; nearest
  live projectile scan; SMART multi-fire (SATLASER2
  dropped on every enemy); closest-enemy grid bounds;
  vertical settle + horizontal/break-off steering +
  altitude hold (land and attack break-off wired);
  world AABB obstacle span; player-slot lookup.
  Cannon sprite emitter 0x444ad0 proven dead, not
  credited. Africa pilot gate 477, hits 29, kills 24,
  hero hp 150 unchanged; shots 571 -> 623.
  Core buckets (batch 36): ground avoidance evidenced
  (velocity-projection probes, helicopter throttle arm,
  pitch-override counter wired into altitude hold);
  single/twin trail emitters with node colour fade and
  sizes; human player-slot scans + generation point
  RAND placement; parser get_float (incl. rand % N),
  get_vec3, get_colour; netbaddie registry apply and
  kind counters credited.  0x481f00 proven dead, not
  credited. Africa pilot gate 477, hits 29, kills 24,
  hero hp 150 unchanged; shots 623 -> 611 (avoidance
  probe changes alien flight).
  Core buckets (batch 37): cutland/waterfill tile
  marking (square range from x alone, retail quirk);
  player-body state broadcast; terrain vertex-normal
  table built and used by the renderer; ground
  obstacle-detour steer + grid walk (move_to wiring);
  side propagation on fixed_to/dock; turret aim,
  gravity integrate, init wrapper/VM run and procedure
  lookup credited.  Hex parser 0x42dd00 and ground
  clamp 0x436660 proven dead, not credited.  Africa
  pilot unchanged (gate 477, shots 611, hits 29,
  kills 24, hero hp 150).
  Core buckets (batch 38): difficulty select
  0x4493e0 implemented (factor table {1.35,1.1,1.0}
  scales PlaneEngine thresholds; menu difficulty
  wired in); per-player phasemessage slot 2
  0x465bb0 implemented; model arena copy, level/
  net struct resets, newnetgame, keepalive
  broadcast credited; menu page 15 loading fade
  0x4651b0 reclassified core -> menu/ui; 7 dead
  (incl. legacy land loader).  Africa pilot
  unchanged (gate 477, shots 611, hits 29, kills
  24, hero hp 150).
  Core buckets + singles (batch 39): texture flag
  word 0x480520 and polyline 0x406580 implemented;
  closest-attacker 0x494490 / closest-usable
  0x494610 scans implemented and wired into
  move_to/stationary_attack; power_up generate
  0x495120 (bare kind rand % 8, kind colours,
  waypoint placed) and waypoint retarget 0x495da0
  implemented; debug stats overlay 0x4213a0
  implemented (F7 toggle ours); parse error, task
  compile/node alloc, weapon table/name lookup,
  model init/radius and quit credited; speech play
  0x40209f reclassified core -> audio.  Basis-from-
  forward/up 0x413b10 editor/dead-gap only, not
  credited.  Africa pilot unchanged (gate 477,
  shots 611, hits 29, kills 24, hero hp 150).
  Last live core singles (batch 40): timed-mode
  countdown 0x45de90 implemented (h:mm:ss, "time low"
  warnings, "time out" expiry; frame-counted vs
  retail rdtsc); menu hover highlight 0x44ed40
  implemented and reclassified core -> menu/ui; side
  hitpoint totals 0x47a150 in the debug overlay;
  hero respawn point 0x4849d0 (radius 7000 from
  another human); PlaneEngine detach 0x43cac0;
  netbaddie spawn pair + destroy helper, look-at
  basis, condition-pool reset, levels.txt scan and
  lighting colour table credited; 3 dead + 1
  editor-only not credited.  Every live core function
  is now accounted for — remaining core 31 are all
  proven dead/editor.  Africa pilot unchanged.
  Menu text machinery (batch 41): nth-of-list pick,
  gated debug print, font banks (sizes 28/15/7,
  japanese offsets), central text-item layout
  (centre-origin, align centre/right/left), text
  ease, HUD message line y152/310, rage-glyph 3D
  text objects (pool cap 50), font/rage census,
  mouse cursor quad.  4 dead (inlined alloc/width
  arms) not credited.  Africa pilot unchanged.
  Menu frame/init (batch 42): language select +
  keychar.txt names, 22 typed cheat codes with
  effects, attract idle 1200 frames, cursor/crosshair
  fades, FPS meter, phase-select high-score rows,
  battlescape toolbar/panel, builtin texture
  registry.  Africa pilot unchanged.
  Menu singles (batch 43): battlescape markers +
  minimap, end-stats/outcome dispatcher, briefing
  wrap, error report, quad/border helpers, modem
  page idx28, backdrop presets — all 12 reachable,
  implemented/credited.
  Menu + audio finish (batch 44): basis builder,
  angle ease, mouse anchor, intro camera path,
  loading fade quads, player banner; music pause
  toggle, speaker config, sound shutdown; 4 audio
  DirectSound equivalents credited; 5 dead proven
  (3 menu + 2 audio).  Menu/ui and audio are closed:
  every remaining function in both is proven dead.
  Input + file/io slice (batch 45): joystick registry/
  poll (button 0x80/0x81 bytes, POV diagonals, deadzone
  normalise exact), force gain/play/trigger dispatcher
  (magnitude table, clamp quirk kept) with SDL rumble
  wiring; file layer 0x448000 (size/capped read/exact
  read/write/read-all) in src/fileio.c.  2 dead proven
  (SetProperty helper, line splitter).  Input closed
  (remaining 1 dead).
  File/io finish (batch 46): fopen/fclose wrappers,
  formatted write, debug xcopy gate, global.dat exit
  flush, config bitfield translate, nested include
  stack (cap 4); player input sample reclassified to
  input, lighting transition to rendering; 2 dead
  (global.dat register, line splitter).  File/io
  closed: remaining 2 proven dead.
  Network first half (batch 47): session wrappers
  (close/open-host/open-join/release/exists/
  EnumPlayers), SetSessionDesc joinable flag wired
  at countdown expiry, receive pump 50-message cap +
  throttled load pump (0.7 s), system-message arm
  (roster deactivate + host migration on peer leave),
  score request/report (subtypes 4/6 -> 5, wired at
  mission end + countdown expiry), object-destroyed
  type-11 sync; 2 dead (throttle check, inlined score
  sender), EnumSessions + respawn roster clear left.
  Ledger: 768 partial / 1,246 not implemented /
  0 matched retail
  (2,014 rows incl. structural).
  Network finish (batch 48): died type-8 send +
  kill-score wiring, bundle unit-dead entries,
  keepalive/stats/stale-clear, leave/purge,
  EnumSessions as UDP broadcast discovery,
  player-list refresh, provider classify/switch/
  reset, peer/modem address; 4 dead proven
  (quantise pair, cleanup subset, create variant).
  Network closed: remaining 7 are 6 dead + the
  respawn roster clear.  Ledger: 783 partial /
  1,231 not implemented / 0 matched retail.
- Rendering front-end (batch 49): debug fill/shade/
  filter toggles with wire/point/flat raster modes,
  geometry mirror flipx/flipy/flipz (replaces the
  uv-mirror inference), player flash fade, device
  capability decode + caps dump; render-state/quad/
  clip/viewport/material machinery credited against
  the software equivalents, 1 dead duplicate, CPU
  timing pair left.  Ledger: 804 partial / 1,210 not
  implemented / 0 matched retail.
- Texture/page machinery (batch 50): dirty-rect
  validate/copy/merge, driver/mode selection, scene
  begin/end gate, texture surface convert with
  alpha-mode arms, palette build/palettise; state
  reset/client-size/texture-handle machinery credited
  against the software equivalents.  Ledger: 824
  partial / 1,190 not implemented / 0 matched retail.
- D3D device cluster head (batch 51): display-depth
  mask, texture-format picks (palettised/RGB/alpha),
  driver enumeration record, WM_SIZE resize decision,
  driver/mode dialog selection state, and the full
  retail command-line switch table wired as
  single-dash arguments; device creation, WinMain,
  cooperative-level/display-mode/buffer-clear
  machinery credited against the SDL equivalents.
  Ledger: 844 partial / 1,170 not implemented /
  0 matched retail.
- Device cluster finish (batch 52): display-mode pick
  (last 640x480x16 wins), surface/palette/z-buffer caps,
  texture registry (cap, load-now arm, handle-table
  swap), render-state triple, clear flags, present
  rects, window-procedure decision, and the 117-entry
  DirectDraw/D3D error-string table; driver open/
  enumerate, lost-surface restore, state-block pointer
  and destroy credited against the SDL equivalents.
  The D3DAppCreate path (0x004229d0 + its two create
  helpers) is proven dead — the game creates surfaces
  through 0x00421d60 instead.  Ledger: 863 partial /
  1,151 not implemented / 0 matched retail.

- Texture table + presets + mesh generators (batch 53):
  texture register/estimate/trim/rescue/load-all prefix
  reuse, object-tree walk and draw-list classify,
  display-object cull decisions, cross product,
  render-state z/alpha presets, release all/from-index,
  create-device plan, viewport rect, sine wave-grid and
  hemisphere mesh generators, smooth vertex normals,
  and the three quad-template setters; execute-buffer
  submission and device/viewport orchestration credited
  against the software/SDL equivalents.  Z-on preset
  0x00413de0 proven dead.  Ledger: 886 partial / 1,128
  not implemented / 0 matched retail.

- Final rendering sweep (batch 54): vertex transform/
  project/clip/fog (`0x00412c90`, stale-rhw near arm
  replicated), text cursor + glyph emit (kerning and
  control-char variants), fuzzline, polyline ribbon,
  beam quad, flare candidate list, Sutherland-Hodgman
  fan clip, bounding-box/sphere/plane-grid mesh
  generators, GetTexturePage, error formatter, client
  rect, menu camera reset, and rdtsc pacing
  calibration; frame/scene/text/model/frag submission
  and texture-surface upload credited against the
  software equivalents.  Execute-buffer create
  `0x004146b0` and rotation capture `0x0046d810` proven
  dead.  Rendering is closed at its honest ceiling:
  the 6 remaining are all proven dead.  Ledger: 912
  partial / 1,102 not implemented / 0 matched retail.

- Respawn flow (batch 55, depth): hero/critical death
  enters player state 8 for 150 frames (destroy cleanup
  `0x0042ecc0`, update `0x0042a410` case 8); single
  player decrements lives (INF LIVES exempt) and expiry
  reloads the phasestart snapshot while lives remain
  (app restarts the level, score/lives preserved) or
  ends the game; multiplayer keeps lives and respawns
  in place at the batch-40 respawn point with body
  re-init, basis reset, and the roster hitpoint clear
  `0x004713d0` — the last genuinely live function in
  the ledger.  Ledger: 913 partial / 1,101 not
  implemented / 0 matched retail.

- Draw-path wiring (batch 56, depth): the batch-53/54
  helpers drive the live renderer — projection clip
  flags (0x00412c90) + fan-clip decision (0x0041de80)
  with all six planes clipped in retail order (far
  partial clip is new), sphere/hemisphere types via
  the evidenced mesh generators, ENERGY fuzzline
  ribbons (0x00419350, parsed w/len, deterministic
  jitter hash instead of retail rand()), and target
  markers gated by the 0x0041c310 candidate rule
  (dot > 0.915).  Glyph emit / wave grid / beam quad
  left unwired (consumer parameters unread).  Ledger
  unchanged: 913 partial / 1,101 not implemented /
  0 matched retail.

- Snapshot fidelity (batch 57, depth): phasestart and
  save slots capture full mid-phase state (objects, task
  trees + cursors, instruction/procedure runtime,
  projectiles/effects/sprites, camera, present/env,
  timers, score/lives, RNG, terrain tile marks) in a
  versioned own format (`src/snapshot.c`, doubles exact);
  slot load and the respawn reload restore it over a
  fresh level load, score/lives preserved and hero hp
  reset from type as retail 0x00487770.  Retail dumps
  are raw global memory (0x81a24 bytes from 0x0054bd6c;
  slots 0x81a30 from 0x0054bd60) — format deviation
  named.  Determinism test: snapshot at frame 300,
  restore into a fresh VM, 600 more frames match the
  uninterrupted run exactly.  Ledger unchanged: 913
  partial / 1,101 not implemented / 0 matched retail.

- Visual parity constants (batch 58, depth): water
  wave models wired with evidenced parameters (67
  models, n=4 step 469 amp 75 phase i*2pi/66, two
  selected per frame half-cycle apart, descending
  water16..1 texture sequence, alpha 0.5); reflective
  UV constants read (0.5/-0.5 — inference was exact);
  bilinear sampler for filter modes 2/4/6 (retail
  default 2, mip unmodelled); stipple checkerboard
  patterns 0x55555555/0xaaaaaaaa exposed with an
  alpha-stipple setting; HUD counter rows at evidenced
  y=6/14/36/52, lives (500,16), standings 86 step 8;
  menu title/rows at evidenced 213/248 step 35 (dense
  228 step 15).  Ledger unchanged: 913 partial /
  1,101 not implemented / 0 matched retail.

- Per-page menu mapping + small gaps (batch 59,
  depth): every menu page's text-item array dumped
  from .data and assigned via the dispatch table;
  evidenced per-page row geometry wired (main/mode/
  pause 196 step 35, video dense 188 step 15, modem
  non-uniform, briefing/debrief titles at screen 14,
  debrief/system left columns, highscore dense 198).
  Options amalgam and generated-row pages remain
  labelled inference.  Textual .odl includes wired
  (nested splice, type body spans boundary, cap 4;
  level loading uses it, per-file reconciliation
  unchanged).  F8 STORE / F9 RELOAD testsave and
  F11 RESTART phasestart-reload keys wired from
  retail 0x0043fd90.  HUD y=28 identified as a
  flashing string global (writers unlocated);
  counter font bank is 0 (corrected batch 61: tiny
  bank 0x200).  Ledger unchanged: 913
  partial / 1,101 not implemented / 0 matched.

- Options/audio/video alignment (batch 60, depth):
  the amalgamated options screen splits into retail's
  options page (Audio/Video/difficulty/statistics/
  Controller/reset/Exit, bank-0 178 step 35), audio
  page (Music/Sfx Volume 0..100/sound/3D sound/SPEAKER
  TYPE/GEOMETRY, dense 233 step 15, geometry row
  skipped while stereo), difficulty page, and reset
  yes/no confirm; video page in retail order (detail
  high default/lighting/fog/shadows/sky/lens flare/
  mip/bilinear/trilinear with retail interaction rules/
  frame scaling/RGB percent/exit).  Lighting off is
  unlit model paths (terrain stays lit); frame scaling
  off removes pacing wait.  Speech and resolution/
  fullscreen are named deviation rows before Exit.
  Legacy config scales migrate.  Ledger unchanged:
  913 partial / 1,101 not implemented / 0 matched.

- Font banks + main/mode rows (batch 61, depth):
  retail glyph table 0x004ba818 over ppm/menu/
  n_font.ppm read from .data — banks 0/0x100/0x200
  share UVs, quad sizes 31x24/15x12/7x6, advance
  w+1.  Menu rows/titles/briefing/debrief/system/
  debug draw in their evidenced bank (dense rows no
  longer overlap at 15px step); HUD counters/
  standings/lives draw in the tiny bank (0x004179f0
  selects 0x200 per row; batch 59 misread corrected).
  Main rows are retail Start/Load/Options/Exit and
  mode rows arcade/campaign action/campaign tactics/
  network/split screen/Exit, with teamplay/score and
  bodycount/defence/teamplay kept as deviation rows
  after Exit.  Ledger unchanged: 913 partial / 1,101
  not implemented / 0 matched.

- Sky check + generated rows (batch 62, depth): flat
  sky is the retail 16-vertex backdrop strip (table
  0x004b1278, authored stops as row colours, yaw-locked,
  depth/fog off, far 258047); cloud layer is an 11x11
  grid, step 40000, repeat 80000, snapped origin, drawn
  late alpha-blended (grey 64/alpha 0x40 below, 0x30
  above); sun half-extent size*512/z gated z<20000;
  model sky is a camera-centred hemisphere.  Generated
  menu rows at evidenced positions (keyboard 319/15,
  mouse 372/16, joystick 374/16, phase 290/16,
  scoreboard 320-7n/15).  Ledger unchanged: 913
  partial / 1,101 not implemented / 0 matched.

- Sky follow-ups + remaining rows (batch 63, depth):
  near-cloud white overlay within 500 units of the
  cloud layer wired (grey = alpha = trunc((600-dist)
  *140/600) + folded triangle term); clear colour is
  retail default black (viewport Clear takes no
  colour, no SetBackground in the binary); cloud
  texture alpha is retail alpha mode 1 (|rgb|*0.8,
  blend SRCALPHA/INVSRCALPHA verified); cloud grey
  transitions 0 -> 64 over a sky change.  Load/save
  slots 198/15 exit 388, create rows at evidenced
  positions (phase 16, time 69, craft 135, type 438),
  mouse flip rows 178/213.  Scoreboard per-entry
  shots/missiles/deaths/kills tracked, persisted and
  drawn in the retail columns.  Ledger unchanged:
  913 partial / 1,101 not implemented / 0 matched.

- Demo + briefing layout (batch 64, depth): PADn.CTL
  record/playback implemented in retail format
  (16-byte zero header + 16-byte records {controller,
  buttons, axis_x, axis_y}, cap 0x7080; recorder's
  random byte in buttons bits 16..23 masked, ours
  writes clean low byte — named deviation).
  `--demo-record/--demo-play FILE`; pilot record ->
  playback reproduces shots/hp/objects exactly over
  900 frames (kills 5 vs 7 from float32 axis
  rounding, inherent to the retail format).
  Briefing body per-line fade (0x00463df0 constants
  240/467), create start/exit at evidenced 292/307.
  HUD y=28 flashing string: no direct writer in
  .text (BSS char*, indirect writes only) — stays
  empty.  Ledger unchanged: 913 partial / 0 matched.

- Split-screen player 2 (batch 66, depth): mode-menu
  split row / `--split` starts local two-player on the
  multi levels — hero2 tracked, P2 input (second pad
  or IJKL cluster; rebind page unmodelled, deviation),
  top/bottom viewports with per-hero camera/HUD
  (P2 counters at retail base 241), P2 death/respawn
  in place.  Snapshot format v4.  Ledger unchanged:
  913 partial / 0 matched.
- P2 config/score + briefing scroll (batch 67,
  depth): controls hub row 0 toggles player (retail
  DAT_004efad0), per-player controller type +
  keyboard/mouse/joystick bindings persisted (P2
  defaults = IJKL cluster, now rebindable); split
  HUD per-player kill score + PLAYER 1/2 standings
  in both halves; briefing body scrolls 480 -> 240
  at 0.5/frame then resets (retail rate/reset);
  intro waypoint tables read (4 paths, sentinel
  1234).  Snapshot format v5.  Ledger unchanged:
  913 partial / 0 matched.
- Last readable gaps (batch 69, depth): glyph-emit
  accent arm wired (81 accented entries/bank);
  beam quad identified as polyline draw and wired;
  intro logo is the real 3D RAGE letters
  (rage0..3 types, type-line scale parsed), 2D
  title deviation gone; attract sequencer
  intro -> credits -> high scores -> demo with
  demo cycle 0..5 (batch-65 0..9 inference wrong);
  controller-type equality bump; modem verdict:
  DirectPlay compound address only, no dialler in
  the game.  Ledger unchanged: 913 partial /
  0 matched.
- Intro logo + mip chain (batch 68, depth): intro
  logo eases through the retail waypoint paths
  (cycle 1..3 spin axes; 2D projected title for the
  3D rage logo, named deviation); filter 4/6 sample
  a real mip chain (2x2 box levels, per-triangle
  lod), video mip toggle wired (mip alone filter 4,
  mip+bilinear/trilinear 6).  Ledger unchanged:
  913 partial / 0 matched.
- Windows zip + attract demo (batch 65, depth):
  SDL2 mingw tree/toolchain now durable in gitignored
  .mingw-root/; package.sh defaults to it so restarts
  cannot drop the zip.  DLL pre-flight: incoming.exe
  imports only SDL2.dll + KERNEL32/msvcrt/WS2_32,
  SDL2.dll only system DLLs.  Menu attract idle now
  plays PAD<level>.CTL in the real level (cycles
  0..9, inference; any input exits).  Briefing body
  centred full-width per retail rect x=0 width 640.
  Ledger unchanged: 913 partial / 0 matched.

| area | functions | implemented | matched retail |
|---|---:|---:|---:|
| core logic | 560 | 94.5% | 0.0% |
| rendering | 168 | 96.4% | 0.0% |
| menu/ui | 106 | 93.4% | 0.0% |
| network | 54 | 88.9% | 0.0% |
| audio | 32 | 93.8% | 0.0% |
| file/io | 23 | 91.3% | 0.0% |
| input | 25 | 96.0% | 0.0% |
| library/CRT | 198 | 0.0% | 0.0% |
| unknown | 0 | — | — |
| **total (real)** | **1,166** | **78.3%** | **0.0%** |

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
Esc pause menu. Split screen (mode menu or `--split
--level 300`): player 2 on second gamepad or IJKL +
U/O roll, RShift fire, RCtrl secondary, [ ] speed —
rebindable via Options -> Controller, player row
toggles player 1/2. Multiplayer: Team Play on the main menu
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
