# Tools

Every tool used on this project, what it was used for, and whether it
ships. Updated as tools are added.

## Written for this project (ours)

- `tools/pe_inventory.py` — stdlib-only PE parser: headers, sections,
  imports, exports, CodeView/PDB paths, strings with VAs, and
  source-path strings (`.c`/`.cpp`/`.h`) as module-layout evidence.
  Analysis only; does not ship with the game code.
- `tools/inventory.py` — extracted-tree inventory: file/extension/
  directory census, text-vs-binary sampling, and keyword census for
  the open text formats (`.mdl`/`.odl`/`.wdl`). Analysis only.
- `tools/ExportCensus.java` — Ghidra headless script exporting
  functions, call graph, references (with target string/symbol),
  defined strings, imports, and memory blocks as TSV to
  `docs/ghidra-census/`. Analysis only.
- `tools/CreateDispatchFunctions.java` — Ghidra pre-script creating
  functions at the keyword dispatch-table handler stubs and their jmp
  targets, which auto-analysis misses (no call xref). Analysis only.
- `tools/DecompileEvidence.java` — exports decompiler pseudocode for
  a short anchor list to `docs/ghidra-evidence/`, marked
  analysis-only; never copied into `src/`. Batch 5 exports:
  `movement.c`, `movement2.c`, `terrain.c`, `object-update.c`,
  `dynamics-step.c`, `dynamics-kinds.c`. Batch 6 exports:
  `projectiles.c` … `projectiles5.c` (fire/spawn/update/
  collision/weapon-table anchors). Batch 7 exports:
  `player.c` … `player3.c` (playercontrols/slave/rope/gun
  step/camera-move anchors) and `camera.c` (camera/cam_*/
  lockcamera/switch_hero anchors). Batch 8a exports:
  `ian.c` … `ian3.c` (model resolve/load, LOD load, bounds,
  radius, collision build, basis transform anchors). Batch 9
  exports: `sky.c` (sky/environment + level loader), `render-state.c`
  (scene draw, render state, viewport), `sky-draw.c` (flat-sky,
  sprite, object draw), `projection.c` (projection, vertex
  transform). Batch 10 exports: `presentation.c` …
  `presentation4.c` (presentation keyword handlers, message
  slot/draw, language loaders, critical-destroy/fail path,
  map init, CD/speech/dosound/startwave callees, hud arrow).
  Batch 12 exports: `menu.c` (menu.txt loader, high-score
  seed, debug keys, cfg load/write, snapshot save/load),
  `menu2.c` (battlescape init, loading screen, font/text
  object, d3dmain). The incoming.cfg block table and
  save/store.lev census were read with a small Python
  PE-section reader + file comparison (analysis only).
  Batch 11 exports: `sound.c`, `sound2.c` (DirectSound init,
  channel allocation, 3D listener, positional/non-positional
  play, speech, sample loaders, sfx registration, MCI CD
  open/play/stop/pause/close, setsfx/dosound handlers).
  The 7 hardcoded sfx-table entries were read directly from
  `.data` with a small Python PE-section reader.
  `objdump` spot-checked levelmessage, phasestart, hud-bit
  writers and the critical-group message ids 96/97.
  Float constants/tables
  were also read directly from the binary with a small Python
  PE-section reader (analysis only, not kept as a tool).
  `objdump` confirmed the retail `cmpw $0xdeaf` collision-magic
  checks (and absence of a `0xdead` check) in batch 8a.
- `tools/build_ledger.py` — builds `ledger/functions.csv` from the
  census export with evidence-only tier/area classification (dispatch
  handlers/dispatchers, import xrefs, Function-ID names). Batch 9:
  also merges `ledger/classification-proposal.csv` (batch 8b area +
  tier/evidence recorded per row; anchored areas never overridden).
- `tools/ledger_count.py` — counts the ledger from the ledger itself
  (tier/area/status/module totals, classification tiers applied,
  per-area implemented/matched percentages). No hand-entered counts.
  `tools/build_ledger.py` applies the implementation-status overlay
  in `ledger/status.csv` (address,status,file,note) over the census.
- `tests/test_parse.c` + `CMakeLists.txt` — parses every shipped
  .mdl/.odl/.wdl and reconciles commands/arguments/unknown/EOF
  per file and per format (CTest `parse_shipped_data`).
- `tests/test_cond.c` — extracts and compiles every condition in
  every shipped .mdl, plus synthetic evaluator tests (CTest
  `cond_shipped_data`).
- `tests/test_vm.c` — synthetic VM semantics tests, compiles all
  shipped .mdl, and runs the Africa phase-0 smoke test (CTest
  `vm_execution`). Batch 5 added synthetic movement/combat tests
  (goto arrival, patrol loop, attack approach + fire callback,
  set_vel/stop/hurt), shipped `.bin` terrain-grid reconciliation,
  and Africa terrain/movement reporting to the same test.
  Batch 6 added synthetic projectile tests (flight/lifetime,
  radius miss, friendly-fire side rule, damage/death, attack
  kills with real projectiles) and a 10,800-frame Africa smoke
  with projectile/hero/alien reporting. Batch 7 added
  synthetic player/camera tests (turret aim+fire kill, slave
  rack, plane/tank control, controls lock, camera task
  goto/mode/free) and a scripted-pilot Africa smoke (test
  harness bot, not game AI) that clears the wave-1 gate.
- `tests/test_ian.c` — batch 8a: parses/reconciles all 846
  shipped `.ian` models, synthetic cannon-offset/box-collision/
  gun-stop tests, and renders Africa phase 0 (cockpit + chase,
  640×480) to `docs/images/*.ppm` with pixel statistics
  (CTest `ian_render`). PNGs alongside are converted from the
  PPMs with Pillow (analysis/viewing only).
- `src/ian.c`, `src/render.c` — batch 8a clean-C `.ian` parser
  and software renderer; batch 9 completed sky gradient/cloud
  plane/sun billboard, terrain tile mirror bits + bit-0x1000 skip,
  and child-hierarchy rendering in `src/render.c`.
- `src/level.c`, `include/level.h` — batch 9: `asc/levels.txt`
  catalogue parse + phase load shared by app and tests. Ours, shipped.
- `src/main_sdl.c` — batch 9 SDL2 windowed presentation
  (framebuffer upload, fixed 30 fps timestep, keyboard/mouse ->
  VmInput, level select, headless `--frames` smoke). Ours, shipped;
  platform layer, not retail code.
- `tests/test_level.c` — batch 9: catalogue (58 entries), arctic/
  moon phase load + render, synthetic sky/cloud/sun check
  (CTest `level_load`). Test only.
- `src/present.c` — batch 10 clean-C presentation keywords /
  mission-flow state + queued presentation events for the
  sound batch; HUD/text overlay added to `src/render.c`
  (retail `ppm/menu/font16.ppm` sheet). Ours, shipped.
- `tests/test_present.c` — batch 10: synthetic presentation
  semantics (message reveal timing, speech blocking, CD
  cycle, mission_fail, do_procedure_until), language-file
  reconciliation, Africa event-order check + HUD screenshot
  to `docs/images/africa-hud.ppm` (CTest `present`).
  Test only.
- `src/sound.c`, `include/sound.h` — batch 11 clean-C sound
  engine (sfx registry, positional mixer, speech, Ogg CD
  music); SDL audio output + `--audio-wav` dump in
  `src/main_sdl.c`. Ours, shipped.
- `src/menu.c`, `include/menu.h` — batch 12 clean-C menu/ui
  shell (menu.txt table, screens/navigation, options,
  briefing, config/snapshot persistence own-format);
  SDL menu flow + `--keys` scripting in `src/main_sdl.c`.
  Ours, shipped.
- `tests/test_menu.c` — batch 12: menu.txt census,
  navigation/lock/options/briefing flow, config + snapshot
  round-trips, menu screenshots to `docs/images/menu-*.ppm`
  (CTest `menu`; SDL flow CTest `sdl_menu_smoke`). Test only.
- `tests/test_sound.c` — batch 11: shipped wav census
  (168 files), synthetic attenuation/pan/channel/speech
  checks, Ogg music decode, Africa pilot mix statistics
  (CTest `sound`). Test only.

## Reference / research (not shipped, not copied)

- Ghidra 12.2 PUBLIC 20261016 (official GitHub release
  `Ghidra_12.2_build`, zip SHA-256
  `2c2cd776db3c1f6a097ba418922378ac3649cadd5e844a6f5f088ae628a7be67`
  verified) — decompiler/disassembler evidence for function
  boundaries, call graph, and behaviour, installed under
  `tools/ghidra/` (local only, not committed/shipped). Its
  pseudocode output is analysis input, never pasted into `src/`.
- Public references on the GOG release (file layout, `incoming.exe`
  size, DirectDraw/Direct3D/DirectInput/DirectSound/DirectPlay imports)
  used only to sanity-check the inventory.
- `sapphire-bt/incoming-reader` (GitHub) — public `.ian` model
  reader/writer; reference for format shape only, license to be
  checked before any code is borrowed. Batch 8a derived the
  format from the retail loader and shipped files instead;
  nothing was borrowed. The `.mdl`/`.odl`/`.wdl`
  text formats are documented in `docs/DATA_FILES.md` from public
  references and the user's own data.

## Build / analysis

- Python 3.12 (stdlib) for inventory and ledger tooling.
- gcc/clang + CMake/Ninja available for building the clean C tree.
- SDL2 2.30.0 (batch 9) — window/input/presentation library for
  `src/main_sdl.c` only (CMake `find_package(SDL2)`; the `incoming`
  target builds only when SDL2 is found; dummy video driver used
  for the headless CTest smoke). Batch 11 also uses SDL audio
  output (dummy audio driver in the smoke). Linked library, not
  our code; retail used DirectDraw/Direct3D/DirectInput/
  DirectSound.
- `.sysroot/` (batch 14, build-environment workaround, NOT a
  shipped dependency): the VM restarted and SDL2/libvorbis dev
  headers vanished from /usr/include (apt replay hung), so the
  headers/libs were extracted from cached .debs into `.sysroot/`
  and CMake is pointed at it with CMAKE_PREFIX_PATH /
  CMAKE_INCLUDE_PATH / CMAKE_LIBRARY_PATH / -I flags. Delete
  once system packages are back; plain build then works.
- libvorbisfile 1.3.7 (batch 11, `libvorbis-dev`) — Ogg Vorbis
  decode for CD-track music (`music/TrackNN.ogg`, the GOG
  `win32.dll` shim mapping), CMake-detected
  (`HAVE_VORBISFILE`); without it music state works silently.
  Linked library, not our code. libsndfile is installed on the
  box but not used (wav loading is ours).
- `objdump`/`strings`/`file`/`sha256sum` for spot checks.
  Batch 4 spot-checked the condition/walker anchors by objdump
  disassembly of the local binary copy (never executed), then
  exported Ghidra pseudocode to `docs/ghidra-evidence/vm.c`.
- innoextract 1.9 + p7zip — extracted the GOG Inno Setup installer
  without running it (batch 1, 2026-12-21).
- OpenJDK 25.0.5.1 (`openjdk-25-jdk-headless`) — runs Ghidra 12.2,
  which requires JDK 25; headless heap capped at 1G via
  `GHIDRA_HEADLESS_MAXMEM`. (OpenJDK 21 also installed, unused.)

## Batch 8b classification (2026-12-21)

- `tools/classify_unknowns.py` — metadata-only classification of the
  934 unknown-area ledger functions: status anchors, direct-string
  seeds, CRT-tail locality, and validated interpolation /
  call-neighbour / flood propagation (stratified + address-block CV,
  90% precision bar). Writes `ledger/classification-proposal.csv` and
  `docs/CLASSIFICATION.md`; does not edit `ledger/functions.csv` or
  `ledger/status.csv`. Analysis only; does not ship.

## Batch 13 core depth (2026-12-21)

- Ghidra headless evidence exports
  `docs/ghidra-evidence/core13-attack.c` (31 functions:
  aim/fire helper, per-kind attack steering, turret/defend,
  fire, player auto-aim gate, input area) and
  `core13-effects.c` (51 functions: effects/sprite pools,
  death explosion, sparks, bomb/shell/designator spawners,
  damage rules, rope/pod, dock/power_up/animate/
  rotate_gun/input setters). Analysis only; constants
  resolved from `.rdata` and objdump where Ghidra dropped
  register args. Not shipped, not copied into `src/`.
- `tests/test_core.c` (CTest `core_depth`) — synthetic
  core-depth tests, no retail data.
- Stub census / pilot harness: throwaway C in `/tmp`
  linking the built libraries (keyword occurrence census
  over all 41 shipped `.mdl`; scripted-pilot level runs).
  Not shipped.

## Batch 15 unknown clusters (2026-12-21)

- Ghidra headless evidence exports (analysis only, not shipped,
  not copied into `src/`): `docs/ghidra-evidence/batch15-menu.c`
  + `batch15-menu2.c` (46 menu-cluster functions + neighbours),
  `batch15-texcpu.c` (25 texture/CPU functions),
  `batch15-depth.c` (18 depth-leftover functions). Constants
  decoded from `.rdata`; turret polarity and low-health speech
  names verified by `objdump` disassembly.
- `ledger/classification-batch15.csv` — 71 behaviour-read
  reclassifications consumed by `tools/build_ledger.py`
  (applied only where area still unknown; exact
  reconciliation in `docs/UNKNOWN.md`).

## Batch 16 network (2026-12-21)

- Ghidra headless evidence export (analysis only, not
  shipped, not copied into `src/`):
  `docs/ghidra-evidence/network.c` (41 functions: net
  keyword handlers, DirectPlay cluster, receive dispatch
  `0x00471c30`, senders, roster/timer/chat, net menu
  pages).
- `tests/test_net.c` (CTest `net_loopback`) — synthetic
  two-instance loopback pair with packet-drop fault
  injection, real-UDP loopback leg (skips where the
  sandbox forbids `sendto`), solo keyword test. No
  retail data.
- POSIX UDP sockets (system libc, no new dependency);
  Winsock not built — named limitation in
  `docs/NETWORK.md`.

## Batch 17 packaging (2026-12-21)

- `tools/package.sh` — ours, shipped in the source
  package: builds source/Linux/Windows artefacts in
  `dist/` and audits that no retail data, images,
  census/evidence exports, or foreign binaries ship.
- `cmake/mingw-w64.cmake` — ours: Windows cross-compile
  toolchain file.
- mingw-w64 gcc 13.2 (system) — Windows cross-compiler.
  Build tool only.
- SDL2 2.30.9 mingw devel tarball (official libsdl-org
  release, SHA-256 b188d165dc4a0372042bff3d0c18e9bb9077
  2581e92a7b8b47b521b47714f75c) — headers/import lib for
  the Windows build; `SDL2.dll` (zlib licence, licence
  text shipped in the zip) is the one third-party binary
  in the Windows package.  Unpacked under /tmp, not in
  the tree.  No mingw libvorbisfile: Windows music silent.

## Batch 18 menu pages (2026-12-21)

No new tools. SDL2 gamecontroller API (already-linked SDL2)
for joystick page/input; scripted-keys `capture:<code>` token
added to the app for headless rebind flow tests. Page
behaviour read from batch-15 Ghidra evidence only.

## Batch 19 unknowns finished (2026-12-21)

- Ghidra headless evidence export (analysis only, not
  shipped, not copied into `src/`):
  `docs/ghidra-evidence/batch19-unknown.c` (all 115
  remaining unknown functions, 5,977 lines). JDK was
  absent after a VM restart; OpenJDK 25.0.5.1 was
  extracted from cached apt `.deb`s into `/tmp/jdk`
  (absolute conf symlinks rewritten) — build workaround,
  not a shipped dependency.
- `ledger/classification-batch19.csv` — 115 behaviour-read
  reclassifications consumed by `tools/build_ledger.py`
  (addenda list: batch15 then batch19, applied only where
  area still unknown; exact reconciliation in
  `docs/UNKNOWN.md`).

## Batch 20 rendering depth (2026-12-21)

No new tools. Behaviour read from batch-19 Ghidra evidence
(`docs/ghidra-evidence/batch19-unknown.c`) plus projection/
render-state evidence; SDL2 2.30.9 mingw tarball re-fetched
to ~/sdl-mingw (SHA-256 verified against the batch-17
record) for the Windows package rebuild.

## Batch 21 core-logic depth (2026-12-21)

- Ghidra headless evidence exports (analysis only, not
  shipped, not copied into `src/`):
  `docs/ghidra-evidence/batch21-anim.c`,
  `batch21-handlers.c`, `batch21-draw.c`. Field-unknown
  research also used a whole-binary objdump write scan of
  `incoming.exe` (never executed) and read-only Ghidra
  decompiles to /tmp. Float constants read from `.rdata`
  with a small Python PE reader.

## Batch 22 battlescape + create region (2026-12-21)

- Ghidra headless evidence exports (analysis only, not
  shipped, not copied into `src/`):
  `docs/ghidra-evidence/batch22-battlescape.c` (21
  functions 0x454070-0x45a820), `batch22-callbacks.c`.
  `.data` tables (command menu 0x004c46d0, time limits
  0x004c2ec8) and callback mode constants read with a
  Python PE reader + `objdump` disassembly of the local
  binary copy (never executed).
- `ledger/classification-batch22.csv` — 14 behaviour-read
  reclassifications; `tools/build_ledger.py` batch22
  addendum also overrides batch-8b proposal areas
  (never anchored areas), exact reconciliation.

## Batch 23 lens flare + radar (2026-12-21)

No new tools. Behaviour read from batch-14 Ghidra
evidence (`docs/ghidra-evidence/render14-draw.c`:
flare 0x0041ca30, radar 0x00414fb0, caller 0x0040fe40);
float/table constants read from `.rdata`/`.data` with a
Python PE reader and `objdump` disassembly of the local
binary copy (never executed) to recover dropped
`__ftol` arguments. Analysis only, not shipped.

## Batch 24 sprite/terrain/markers (2026-12-21)

No new tools. Behaviour read from batch-14 Ghidra
evidence (`docs/ghidra-evidence/render14-draw.c`:
sprite 0x004166f0, terrain 0x00411580/0x004118a0,
caller 0x0040fe40, flare/markers 0x0041ca30); float
constants read from `.rdata`/`.data` with a Python PE
reader and `objdump` disassembly of the local binary
copy (never executed) to recover dropped fastcall/
register arguments. Analysis only, not shipped.

## Batch 25 operate/oncollision (2026-12-21)

- Ghidra headless evidence exports (analysis only, not
  shipped, not copied into `src/`):
  `docs/ghidra-evidence/batch25-core441.c` (26 bucket
  functions), `batch25-operate.c` (operate/oncollision
  handlers, death/collision paths, editor 0x00428c90).
  Callback table 0x004cff30 and float constants read with
  a Python PE reader; gap functions (burning 0x004410c0,
  sink1/sink2, damageall, newsmoke1) and dropped
  register/__ftol arguments read from `objdump`
  disassembly of the local binary copy (never executed).

## Batch 26 operate remainder (2026-12-21)

- Ghidra headless DecompileEvidence.java on 23 operate
  addresses -> docs/ghidra-evidence/batch26-operate.c
  (evidence only, excluded from packages).
- objdump -d reads of gap functions (spin, bshield,
  makefragsoil, sengine, bcloak, mob4frame) and the
  point-light adder 0x0040d3a0; Python PE reader for the
  0x004cff30 table + ILT resolution. Reference only.

## Batch 27 core buckets (2026-12-21)

- Ghidra headless DecompileEvidence.java on 28 bucket
  addresses -> docs/ghidra-evidence/batch27-core.c
  (evidence only, excluded from packages).
- Weapon table 0x4ce040 + float constants + cheat banner
  strings read with a Python PE reader; objdump -d read
  of cheat dispatcher 0x43fd90 for dropped banner-string
  arguments (F-key DIK offsets). Reference only.
- `ledger/classification-batch27.csv` — 7 behaviour-read
  reclassifications; `tools/build_ledger.py` batch27
  addendum overrides batch-8b proposal areas like batch22.

## Batch 28 core buckets (2026-12-21)

- Ghidra headless DecompileEvidence.java on 22 bucket
  addresses -> docs/ghidra-evidence/batch28-core.c
  (evidence only, excluded from packages). JDK 25
  re-extracted from cached .debs to /tmp after VM
  restart (java.security symlink fix); reference only.
- objdump ILT-thunk scan + Python PE pointer scan for
  caller-less functions (dead-code proof). Reference
  only, binary never executed.
