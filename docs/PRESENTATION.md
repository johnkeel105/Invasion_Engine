# Presentation keywords and mission-flow state (batch 10)

Clean-room implementation in `src/present.c` (module name ours),
HUD/text overlay in `src/render.c`, tests in
`tests/test_present.c`. Ghidra evidence (analysis only, never
copied into `src/`): `docs/ghidra-evidence/presentation.c`,
`presentation2.c`, `presentation3.c`, `presentation4.c`, plus
`objdump` spot-checks.

Audio output is **not** implemented yet. `play_speech`,
`playcdtrack`/`playcdfast`/`playcdslow` and `dosound` queue
named, timed presentation events (`VmPresentEvent`) with their
script-visible semantics already matching retail; batch 11
(sound) will consume the queue.

## Language data

Retail loads three text files from `asc/language/`:

- `phase.txt` (loader `0x00465a90`): `#<id> <text>` entries,
  ids 1..112, into a 112-entry pointer table. Text runs until
  the next `#`. Examples: `#10 Phase complete`,
  `#26 Incoming alien fighters`, `#85 Red arrow locates
  nearest enemy`, `#96 Scenario critical group destroyed`,
  `#97 Scenario critical object destroyed`, `#100 Level`.
  The shipped file has 111 lines (`#112` has no text).
- `langref.txt` / `langlocal.txt` (loader `0x004092e0`):
  parallel object-name lists, cap 132 entries, counts must
  match (retail warns otherwise). Shipped: 128 pairs, e.g.
  `lfighter` → `light fighter`, `gun` → `guardian cannon`.
- `scenario_text` per level from `asc/levels.txt` (all 58
  entries say `generic.txt`, which looks like placeholder
  text). Loaded into presentation state; retail use unknown.

We load all three in `vm_present_load_language` (called from
the level loader) and resolve message ids to text exactly
from `phase.txt`. Language-prefix selection for the file
names (`%slanglocal.txt` in retail) is not implemented; the
shipped English names are used.

## Keyword semantics

Main-stream handlers; task-table variants share the same
implementation unless noted. Shipped-data counts are grep
counts over `asc/**/*.mdl` (includes duplicate scenario
variants).

- `phasestart` `0x00487510` (209 uses). Retail: stops phase
  sounds, zeroes three globals (roles unknown:
  `0x0054d3c4`, `0x0054c63c`, `0x0054da6c`), increments the
  phase counter `0x0054da78`, sets `lockcamera = 99`, updates
  child transforms, remembers the current CD track, and
  writes a 530,980-byte state snapshot to `save\store.lev`
  with the main pc advanced past the instruction. Ours:
  phase count++, lockcamera 99, speech channel cleared
  (inference from the stop-sounds call), phasestart +
  save-snapshot events queued. **Deviation:** no save file is
  written; snapshot contents/resume semantics unknown.
- `phasemessage id duration` `0x00485f60` → core
  `0x00465c50` (756 uses). Id must be 1..112 (retail warns
  `phasemessage out of range` and still writes the slot,
  reading the table out of bounds; we warn and drop). Slot:
  age 0, duration, id, revealed 0, resolved text. Display
  (`0x00465d10`): typewriter reveal, one character per frame
  until full, then age counts up to duration and stops at
  duration+1 — total visible time ≈ reveal frames +
  duration. Centred at y=128 (player 0; 368 player 1),
  colour `0xa040ff00`. Drawn regardless of the hud bit.
  Gate globals `0x004ec010`/`0x004d58c4` and exact font
  metrics/line wrap are not implemented.
- `levelmessage N` `0x0048b050` (66 uses, always 60):
  `phasemessage(100, N)` then appends ` <phase> ` to the
  text, e.g. `Level 1 `, typewriter-revealed like any phase
  message.
- `message "S" [N]` `0x00485e50` → `0x00415ca0` (not in
  shipped data): banner text with frame countdown, duration
  default 60.
- `alliedobjective "label"` `0x00482480` (45 uses): objective
  pointer = labelled object (waypoint arrow / map centre
  target). Retail resolves the label at compile time and
  fatals on unknown labels; we resolve at execute time
  (labels are runtime-created) and warn. There is no
  `enemyobjective` in either dispatch table.
- `critical_group "name"` `0x00482d40` /
  `uncritical_group` `0x00482e20` (13/6 uses): set/clear the
  group's critical flag. Destruction path `0x0042ecc0`:
  group and subgroup live counts decrement; a critical
  group/subgroup reaching zero starts the fail sequence
  with `phasemessage 96, 200`; a mission-critical object
  dying does the same with message 97. Fail camera mode 8,
  once only. Implemented in `vm_present_object_destroyed`,
  called from `vm_destroy_object`. Lives decrement and
  game-over flow not implemented.
- `hud on|off` `0x00486f20`, task `0x0048f4e0` (312 uses:
  298 off, 14 on). Sets/clears player struct `+0xd80` bit1.
  Africa only ever says `hud off` (intro/cutscenes), so the
  default is on and something restores it — a writer setting
  bit1 exists inside `0x0042a410`, role not identified.
  Our default `hud_on = 1` is labelled inference.
- `map_on` `0x00489f30` / `map_off` `0x00489ff0`, task
  `0x00494090`/`0x00494130` (42 each). `map_on` runs
  battlescape-map init `0x004496e0`: map centre = objective
  position, gate `0x005ccde8 |= 0x11` (bit0 locks controls).
  Ours: `map_on` state + `controls_locked`, objective
  position snapshot in the event; `map_off` clears both.
  The map screen itself is a placeholder overlay
  (inference), not the retail battlescape.
- `play_speech "name"` `0x00489ad0`, task `0x00495060`
  (958 uses). Retail compiles `wavs\stream\<name>.wav`,
  preloads it, warns `cannot find wav` if missing; execute
  **blocks** while the speech channel is busy
  (`0x0048b520`) and starts the clip when free. Ours: same
  blocking, duration from the shipped wav header
  (case-insensitive name match, ceil(seconds × 30) frames;
  missing wav warns and uses 60 frames, inference),
  `speech_ended` condition reflects channel state, event
  queued with name + duration. No audio yet.
- `playcdtrack N` `0x00487040` (82 uses): if music enabled,
  play CD track N (`0x004260a0`, MCI in retail). Ours:
  track state + event, no audio.
- `playcdfast` `0x00487120` (0 uses) / `playcdslow`
  `0x00487260` (10 uses): shared handler, data 1/0. Track
  cycle base+3, +5, +7 across calls (fast 4/6/8, slow
  3/5/7), mask/cycle state machine implemented exactly as
  evidenced and unit-tested (sequence 4,3,6,5,8,7,4).
- `dosound` main `0x00488b20` `dosound "label" "sound"`,
  task `0x00496460` `dosound "sound"` at the task object
  (37 uses). Retail plays positional DirectSound
  (`0x0048c790`) with parameters from a hardcoded sound
  table. Ours: event queued with sound name, label and
  position. No audio yet.
- `startwave <vec> N` `0x004867a0`, task `0x004965a0`
  (43 uses, N always 0 in data). Expanding water-wave ring:
  48-slot pool, lifetime 28 frames (`0x0047c330`), wavetype
  0..3 (retail fatal text says 0-2, check allows 3). Ours:
  ring state + event; ring geometry/rendering not yet.
- `mission_fail [N]` `0x00482ff0`, task `0x0048f250`
  (9 uses, N 100 or 200): starts the fail sequence
  (`0x00429c30`), blocks N frames, then fail camera mode 8
  and completes. Ours matches; lives/game-over unknown.
- `bonuspoints N` `0x00487690`, `goto_level N` `0x00489020`,
  `on_victory` `0x00489ed0`, `on_failure` `0x00489f00`:
  none in shipped data. Score accumulator, next-level state
  and recorded values implemented; victory/failure flow
  unknown.
- `do_procedure_until` `0x004862c0` (20 uses) is a
  **definition close**, not a runtime command: it ends a
  `procedure` body like `end_procedure`, with optional
  `terminate after N loops` before the until-condition.
  Our parser previously only terminated bodies on
  `end_procedure`, so the closing line compiled as a body
  command and stubbed every loop iteration (19 stub calls
  in the Africa smoke) and the until-condition never
  applied. Fixed: terminator set includes
  `do_procedure_until`, the closing line is consumed with
  its condition, and the instance walker evaluates the
  condition at body end/wrap (retail `0x00488320` timing),
  not every frame. Parse reconciliation is unchanged
  (66,367 commands, 142,617 arguments, 0 unknown).

## HUD rendering

Font sheet verified as the retail path: string
`menu\font16.ppm` in the exe, file `ppm/menu/font16.ppm`
(256×256). Glyph grid read from the sheet: 15 columns ×
17 px pitch, 4 rows × 19 px pitch, 60 glyphs (digits,
A–M, N–Z, punctuation; no lowercase — mapped to uppercase;
punctuation column mapping is inference from the sheet
image). Black is the transparency key; glyphs are tinted.

Evidenced: phase-message centred at y=128, colour
`0xa040ff00`, typewriter reveal. Labelled inference: the
rest of the layout (phase counter top-left, score
top-right, objective name + distance bottom-centre with a
projected bracket marker, shield bar + secondary rounds
bottom). The full instrument HUD is the `ppm/hud/HUDPAG1.ppm`
/ `hudpag2.ppm` sprite sheets (radar/gauges) and the
`hudarrow`/`huddarrow` objects (`0x0045d0b0`) — not yet
implemented.

Screenshot: `docs/images/africa-hud.ppm` (640×480, HUD
forced on + revealed message 26 for the shot, since the
Africa script has hud off at that point — a presentation
check, not script state): hud 3,996 px, sky 23,045,
terrain 123,520, object 42,390.

## Africa event log

Scripted pilot / headless run, level 0, reconciled against
`asc/africa/africa_action.mdl` line order (alliedobjective
line 33, phasestart 43, phasemessage 85 line 45,
playcdtrack 4 line 46, critical_group line 50, hud off
line 120, phasemessage 26 + speech lines 161/163):

```
frame 1 alliedobjective name=adata
frame 1 phasestart 1
frame 1 save_snapshot name=save\store.lev
frame 1 phasemessage 85 30 text=Red arrow locates nearest enemy
frame 1 playcdtrack 4
frame 1 critical_group name=adata
frame 1 hud 0
frame 103 phasemessage 26 30 text=Incoming alien fighters
frame 103 play_speech name=incoming alien fighters (38 frames)
frame 1943 phasemessage 25 30 text=Incoming alien craft
frame 1943 play_speech name=incoming alien craft (38 frames)
frame 2696 phasemessage 10 60 text=Phase complete
frame 2696 play_speech name=phase complete (47 frames)
frame 2717 hud 0
frame 2758 phasestart 2 (previous cd track 4)
frame 2758 save_snapshot name=save\store.lev
frame 2758 playcdtrack 5
frame 2758 phasemessage 86 60 text=Follow waypoint via green arrow
frame 2758 play_speech name=follow waypoint marker (44 frames)
frame 2758 hud 0
```

(5,400-frame scripted-pilot SDL run, hero alive hp 150,
616 shots, 24 kills; phase-2 start at frame 2758 matches
the .mdl phasestart/playcdtrack 5 sequence.)

The SDL app prints presentation events as they fire in
`--frames`/`--pilot` mode. Africa pilot smoke (10,800
frames, `tests/test_vm.c`): stub calls **37 → 0**;
procedures 0 active / 7 terminated (the three
`do_procedure_until` wave procedures now terminate on their
until-conditions instead of looping forever); main still
blocks honestly at pc 154 on the line-582 distance
`wait_until`.

## Unknowns

- phasestart zeroed globals, stop-sounds owner, store.lev
  snapshot contents/resume.
- Phasemessage gate globals, split-screen variant, exact
  font metrics/line wrap/cursor flag.
- Who restores the hud bit after cutscenes; full instrument
  HUD (HUDPAG sheets, hud arrows).
- Objective arrow projection/colour rules.
- Speech streaming/preload internals and exact channel-end
  timing vs wav length; low-health speech lines.
- CD music loop/pause flags; dosound hardcoded sound-table
  parameters; startwave ring geometry/type differences.
- Mission-fail lives/game-over and victory flow;
  scenario_text retail use; language-prefix selection.

## Batch 11 proposal: sound

Consume the presentation event queue: DirectSound-style
positional `dosound`, speech stream playback from
`wavs/stream/`, CD/Ogg music (`music/` + the GOG
`win32.dll` MCI shim behaviour), engine/weapon sfx from
`.odl` `sfx` fields, volume/config gates (music gate
`0x004d59bc`, speech gate `0x004ba7c8`). SDL audio output in
the app; headless event-to-buffer tests so timing stays
verifiable without a device.
