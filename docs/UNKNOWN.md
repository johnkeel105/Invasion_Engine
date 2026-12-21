# Unknown clusters — batch 15 behaviour reading (2026-12-21)

Five biggest unknown clusters read from Ghidra evidence
(`docs/ghidra-evidence/batch15-menu.c`, `batch15-menu2.c`,
`batch15-texcpu.c`, `batch15-depth.c`; analysis only, retail
binary never run). 71 functions reclassified in
`ledger/classification-batch15.csv`, consumed by
`tools/build_ledger.py` only where area was still unknown
(applied 71, skipped 0). Unknown area: **186 → 115**
functions (75,215 → 32,465 bytes by ledger size fields).

Key structural find: the caller-less large menu functions are
entries in a 41-entry menu-page dispatch table at
`0x004c1c80` (ILT pointers); shared nav bits 1/2/4/8/0x10/0x80
(up/down/left/right/confirm/back), next-page global, central
text-item draw `0x0044d6a0`.

| address | area | status | identification |
|---|---|---|---|
| `0x0040a550` | library/CRT | not implemented | CPU MHz measure+snap (rdtsc/QPC, known-MHz lists) |
| `0x0040aaf0` | library/CRT | not implemented | CPU detect: CPUID vendor/family/features/caches/name, memory MB |
| `0x0040b520` | library/CRT | not implemented | lazy-init getter MHz |
| `0x0040b550` | library/CRT | not implemented | lazy-init getter FPU present |
| `0x0040b580` | library/CRT | not implemented | lazy-init getter MMX present |
| `0x0040b910` | library/CRT | not implemented | rdtsc scaled to seconds (profiling, dead) |
| `0x0040b980` | library/CRT | not implemented | rdpmc(0) counter as double (dead) |
| `0x0040b9f0` | library/CRT | not implemented | rdpmc(1) counter as double (dead) |
| `0x0040ba90` | library/CRT | not implemented | snapshot rdtsc+rdpmc0/1 (profiling, dead) |
| `0x0040bba0` | library/CRT | not implemented | print CPU/system report gated debug flag |
| `0x0040c310` | library/CRT | not implemented | round(float)->int frndint (dead) |
| `0x0040c340` | library/CRT | not implemented | round(a*b)->int (dead) |
| `0x0040c370` | library/CRT | not implemented | fsincos(float) (dead) |
| `0x0040c3a0` | rendering | partial | fog alpha table 256 entries depth i*128 (batch14 partial) |
| `0x0040eef0` | rendering | partial | flat-sky draw (batch9 partial) |
| `0x00412b00` | rendering | partial | projection focal 512px (batch9 partial) |
| `0x00420110` | rendering | partial | LOD/model load (batch8/14 partial) |
| `0x00446b40` | core logic | partial | type bounds/radius from model (batch8 partial) |
| `0x0044c750` | input | partial | menu input poll aggregate: mouse clamp, joystick/keyboard to nav bits, idle/demo timer |
| `0x0044cf00` | input | partial | key edge/repeat: raw to pressed, hold counter, repeat 20/30f |
| `0x0044d060` | menu/ui | not implemented | pick nth menu.txt string (varargs, -1 terminated) |
| `0x0044d120` | menu/ui | partial | fade colour byte toward target |
| `0x0044d460` | menu/ui | not implemented | debug/console print gated; vsprintf |
| `0x0044d640` | menu/ui | not implemented | select font bank 0x100 |
| `0x0044d670` | menu/ui | not implemented | select font bank 0x200 |
| `0x0044d6a0` | menu/ui | not implemented | central menu text-item draw: fade/glyph widths/sizes28,15,7/cursor box; 26 callers |
| `0x0044df50` | menu/ui | not implemented | animated 3D text-object ease+draw; caller intro |
| `0x0044e4c0` | menu/ui | not implemented | angle ease-with-wrap helper |
| `0x0044f8a0` | menu/ui | not implemented | net host/join name-entry page idx31 |
| `0x004501e0` | menu/ui | not implemented | net name/password page idx33 |
| `0x00452110` | menu/ui | not implemented | modem/serial config page idx28 |
| `0x00452bf0` | menu/ui | not implemented | start-game mode select page idx2; 6 gated items |
| `0x0045dc90` | network | not implemented | get remaining game time limit (centisec, rdtsc elapsed) |
| `0x0045dd80` | network | not implemented | set game timer / join sync |
| `0x0045e360` | menu/ui | partial | HUD shield/health percent draw; red below 10% |
| `0x004614a0` | menu/ui | not implemented | system-info page idx36 CPU/MHz/video/caches/time |
| `0x00461f40` | menu/ui | not implemented | video options page idx6; 14 rows + 3 sliders |
| `0x004629d0` | menu/ui | not implemented | controls hub page idx4 |
| `0x00463220` | menu/ui | not implemented | capture end-of-mission stats snapshot |
| `0x00463df0` | menu/ui | not implemented | wrapped briefing/objective text draw |
| `0x004644d0` | menu/ui | partial | # segment copy/skip (batch10/12 partial) |
| `0x00464510` | menu/ui | partial | briefing file loader asc/language; 5 sections via 0x004644d0 |
| `0x004657a0` | menu/ui | partial | fade menu-item list colours |
| `0x00465890` | menu/ui | partial | word-wrap measure: glyph widths, break space/comma/@/tab |
| `0x00465d10` | menu/ui | partial | phasemessage typewriter draw (batch10 partial); menu-page machinery |
| `0x00466030` | menu/ui | not implemented | pause page idx14 of menu dispatch table 0x004c1c80; 5 items + quit confirm |
| `0x00466b10` | menu/ui | not implemented | draw 6 mouse/joystick binding rows labels37,38,43-46 |
| `0x00467120` | menu/ui | not implemented | controls rebind page idx38 + flip x/y; capture/dedupe/swap |
| `0x00467750` | menu/ui | not implemented | draw 6 joystick binding rows |
| `0x00467980` | menu/ui | not implemented | controller/sensitivity page idx10 |
| `0x00467f60` | menu/ui | not implemented | joystick button/axis rebind page idx39 |
| `0x004685f0` | menu/ui | not implemented | draw 10 keyboard binding rows |
| `0x004687f0` | menu/ui | not implemented | keyboard rebind page idx11; capture/dedupe/swap |
| `0x00468c30` | menu/ui | partial | binding dedupe helper (candidate; duplicates replaced by old value) |
| `0x00468c70` | menu/ui | not implemented | camera-path waypoint advance; sole caller intro page 0x00469220 |
| `0x00469220` | menu/ui | not implemented | intro/attract sequence page idx13 states0-5 |
| `0x00469900` | menu/ui | partial | build+sort score table from player objects; team totals |
| `0x00469a40` | menu/ui | not implemented | scoreboard/debrief page idx32; 450f timeout |
| `0x0046a250` | menu/ui | partial | high-score insert page idx9; 9-entry bubble sort |
| `0x0046bb00` | network | not implemented | clear 0x500 roster/chat table 16x0x50; network callers |
| `0x0046bb50` | network | not implemented | append matching roster names (candidate) |
| `0x0046bc60` | menu/ui | not implemented | net chat/taunt entry+draw; Tab/F1-F10 send via network |
| `0x0046c1e0` | menu/ui | not implemented | HUD message line draw y152/310; caller scene draw |
| `0x0046c440` | menu/ui | partial | text-field editor: scancode table/shift/modes/backspace/delete/home/end/arrows |
| `0x0048b590` | audio | partial | speech play wavs/stream -5dB + 40-frame same-name repeat suppression |
| `0x00498810` | rendering | partial | texture load dispatch: ppm\<name>, .ppm only, fatal otherwise |
| `0x00498940` | rendering | partial | in-memory P6 PPM parser (+ atlas/crop variant, low conf) |
| `0x00499050` | rendering | partial | free image pixels |
| `0x00499080` | rendering | partial | nearest downsample by 2^n (palette mip path) |
| `0x00499190` | rendering | partial | half-size 2x2 box-average mip |
| `0x004993b0` | rendering | partial | in-place nearest resize, 8.8 fixed point |

## Implemented from the reading

- Input: key edge/hold/repeat (`0x0044cf00`, 20f delay then
  10f interval — interval split inference) + nav bits
  (`0x0044c750` keyboard part; mouse/joystick/demo timer not
  modelled) in `src/input.c`.
- Menu helpers: fade byte/list (`0x0044d120`/`0x004657a0`),
  word-wrap measure (`0x00465890`), text-field editor
  (`0x0046c440`), binding dedupe (`0x00468c30`), score sort
  (`0x00469900` sort part), high-score insert + persistence
  (`0x0046a250`, own-format config) in `src/menu.c`. Page
  functions themselves (pause/rebind/video/scoreboard/…)
  are identified, not implemented as screens.
- HUD shield percent, red below 10% (`0x0045e360`) in
  `src/render.c`; layout remains inference.
- Texture image ops: PPM dispatch/parser already present
  (`0x00498810`/`0x00498940`; retail `.ppm`-only case-
  sensitive, ours case-insensitive deviation; atlas/crop
  variant not modelled), free/downsample-2^n/box-mip-half/
  fixed-point resize (`0x00499050`/`80`/`0x00499190`/
  `0x004993b0`) in `src/render.c`.
- CPU-id cluster identified as library/platform; not
  implemented (x86/Win32 timing, dead profiling helpers,
  system-info display values). No gameplay consumer.

## Depth leftovers resolved

- **Turret obstruction grid** (`0x00432890`): retail polarity
  bug (asm-verified) — proceed condition
  `clear != 0 || (flags & 0x40) == 0` means obstruction
  never blocks fire or the in-range bit. Our omission
  matches retail; intended gate would be a deviation.
- **Team gate `0x600`** (`0x0047afa0`): player-owned shot,
  shooter-owner body flags `0x200|0x400` set and type sides
  match ⇒ hit registers, no HP subtracted, no reflect.
  Implemented (`team_gate` field; writers of the bits still
  unidentified, default 0).
- **Morph** (`nextdestroy` `0x00409130`): projectile-killed
  body with a next type swaps type at full HP instead of
  unlinking (scripted damage never morphs; alive bit not
  restored in retail — observed, unexplained). Implemented.
- **collision keyword** (`0x00485a50`): exactly
  `a.side = b.side`; does not clear no-collision. Fixed
  (batch-13 model was wrong). `no_collision` sets skip
  flag `0x80` only if alive.
- **`globalise`** (`0x00488920`): spatial-grid exemption
  (remove from 128×128 grid + flag), not phase carry.
  Phasestart reloads nothing; level load resets pools.
  Our linear scan is equivalent; flag recorded.
- **Speech suppression** (`0x0048b590`): same name
  (case-insensitive) within 40 frames dropped, timestamp
  stored before playback attempt, different name
  interrupts. Implemented in `src/sound.c`.
- **Low-health speech** (`0x00490c10` tail): lines
  `m_/f_"damage levels critical"` (<10%),
  `m_/f_"help us out here"` / plain `"f_help us out!"`
  (random <25%), counter reset 200. Now emitted as speech
  events; gate flag setters + handler `0x004948d0`
  identity still unknown (our gate is inference).

## Batch 19: last 115 identified (2026-12-21)

All 115 remaining unknown functions (32,465 B) were
behaviour-read from Ghidra evidence
(`docs/ghidra-evidence/batch19-unknown.c`, analysis only)
and reclassified via `ledger/classification-batch19.csv`
(consumed by `tools/build_ledger.py` after batch 15, only
where area still unknown; applied 115, skipped 0; only
area/evidence columns changed). Unknown area: **115 → 0**.
New areas: rendering 30, core logic 28, network 21,
menu/ui 11, file/io 9, audio 9, input 5, library/CRT 2.
Full per-function role table is the addendum CSV itself.

Biggest finds: `0x00418090` instrument HUD quad pass,
`0x00412eb0` model vertex front-end (transform/lighting/
project/clip/fog), `0x004179f0` HUD counters + MP
standings, `0x0045bc90` battlescape drag-select,
`0x0043c030`–`0x0043c730` keyframe-animation hierarchy
steppers, `0x0043def0` DirectInput joystick poll,
DirectPlay session/enum wrappers `0x004702f0`–`0x00470af0`
+ provider switch/init `0x0049b210`/`0x0049b3c0`,
netready barrier `0x00475860`, netbaddie spawn sender
`0x00474910`, keepalive `0x00476360`, voice allocation
`0x0048c9c0`, screenshot PPM `0x00496690`. Dead code
identified as such: camera matrix rebuilds
`0x00428ad0`/`0x00428b60`/`0x00428a80`, legacy land
loader `0x004475a0`, quantised-position pack/unpack
`0x00475d70`/`0x00475e80`, embedded-WAV loaders
`0x00428630`/`0x00428900`, charset collector
`0x0046f130`, rotation capture `0x0046d810`, throttle
duplicate `0x004701c0`, state-file writer `0x00447470`,
depth-state enable `0x00413de0`, round `0x00476f20`,
join wrapper `0x0049b1e0`, enum cleanup `0x0049b490`.

Implemented this batch (+10 partial): mission timer
arm/clear `0x0043ffc0` + HUD display/fail-on-expiry
`0x0043fff0` (count/22, red <220, message 98);
battlescape pan `0x0045c3b0` / orbit `0x0045c770` /
drag-select `0x0045bc90`; menu screen transitions
`0x0046d8d0`/`0x0046d940`; voice stealing `0x0048c9c0`
+ stop-all `0x0048cba0`; low-health smoke `0x0043cb90`.
Already-implemented equivalents credited (+8): input
clear, WAV parser, screenshot PPM, vertex scale,
netready barrier, spawn message, roster registration,
reset defaults. Ledger 367 → 385 partial, total real
31.5% → 33.0%, matched retail still 0%.

## Remaining unknowns

No function is area-unknown. Batch 21 resolved: team-gate
bit writers (`attacking`/`usable`/`refuel_pads`), low-health
gate (= bit `0x200`), handler `0x004948d0` (internal refuel
task), morph alive-bit (cleared, not restored), battlescape
command dispatch (order issuer `0x00492640`), keyframe clip
source (`.odl animate` part lists). Honest unknowns remain:
global-list insertion, PPM crop row loop, byte-field getter
`0x0046f110` field identity, power-up spawn helper
`0x00474ba0`, `animatemodel` consumer/rate, fire node reset
`0x0043c730` hidden args, battlescape click classification
`0x00459e30` wiring + ack speech `0x00459820`.
