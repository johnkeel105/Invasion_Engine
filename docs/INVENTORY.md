# Inventory — batch 1 (2026-12-21)

All counts computed by `tools/inventory.py` and `tools/pe_inventory.py`
from the extracted tree; raw output in `docs/inventory.json` and
`docs/incoming-exe.json`.

## Source

- `setup_incoming_2.1.0.16.exe` — 116,105,688 bytes, SHA-256
  `9c25c3f1435a43598803d5a81a68316a4f607fa7c65ca26b700733f6ead7da36`,
  matching the digest listed on the user's Archive release.
  Inno Setup 5.5.0 (unicode), extracted with innoextract, never run.
- Extracted app tree: 1,382 files, 142,391,537 bytes.

## Binaries: required vs not required

Required (core game logic):

- `incoming.exe` — 973,824 bytes, SHA-256
  `a7c87c2f74d81a7a72ce7c2a550b83e006c5f9516f8d0f25d55af92a18bcf3f3`.
  PE32, image base `0x400000`, entry RVA `0x9e2c0`.
  `.text` 695,464 bytes; `.data` virtual size 11,170,148 bytes
  (large global arrays, mostly BSS); `.rdata` 14,045 bytes.
  Imports are minimal and era-typical: USER32 (37), KERNEL32 (70),
  GDI32 (2), ole32 (3), DDRAW (`DirectDrawCreate`,
  `DirectDrawEnumerateA`), DINPUT (`DirectInputCreateA`),
  DSOUND (`DirectSoundCreate`), DPLAYX (3 ordinals), and exactly one
  function from `WIN32.dll`: `mciSendCommandA` (CD music).
  No exports, no debug/PDB path. 6,687 strings.
  One source path survives in strings:
  `c:\program files\devstudio\myprojects\income\source\d3dmain.c`
  — original project `income`, C source under `source/`, confirming
  the clean-C target and giving the first module name: `d3dmain.c`.

Not required (GOG/installer layer, not original game logic):

- `win32.dll` — GOG's WINMM shim: 192 exports mirroring the winmm API,
  forwards to WINMM plus libvorbisfile, so the game's MCI CD-audio
  calls play the bundled Ogg soundtrack. A compatibility deviation
  to reproduce as an option, not core logic.
- `msvcr90.dll`, `msvcp90.dll`, `libogg-0.dll`, `libvorbis-0.dll`,
  `libvorbisfile-3.dll` — GOG runtime/music libraries.
- `goggame-1207663863.dll`, `GameuxInstallHelper.dll`, `__support/`,
  `Manual.pdf`, `webcache.zip`, `.sdb`/`.hashdb`/`.info` — store and
  installer material.

## Data tree (extension census)

| ext | files | bytes | kind |
| --- | ---: | ---: | --- |
| .ian | 846 | 6,231,491 | models (pcobject/) |
| .ppm | 208 | 22,783,023 | textures (ppm/) |
| .wav | 168 | 9,149,400 | sound (wavs/) |
| .mdl | 41 | 1,200,395 | mission procedures, text (asc/) |
| .txt | 24 | 68,096 | levels/language, text (asc/) |
| .odl | 19 | 581,634 | object definitions, text (asc/) |
| .bin | 14 | 3,913,742 | terrain height/tile grids (asc/) |
| .wdl | 12 | 287,475 | scenery placement, text (asc/) |
| .ogg | 11 | 41,792,043 | GOG soundtrack (music/) |
| .sav | 11 | 6,024,020 | save slots (__support) |
| .ctl | 10 | 399,360 | pad definitions, binary (asc/pads/) |
| .dll | 8 | 1,883,157 | see binaries above |
| .exe | 1 | 973,824 | incoming.exe |
| .cfg/.lev/.xxx | 1 each | ~1.1 MB | config/save state, binary |

Directories: `pcobject/` 846 files, `ppm/` 208, `wavs/` 168,
`asc/` 119, `music/` 11, `__support/` 14, root 16.

## Open text formats — keyword census

Leading-token census over every shipped text data file:

- `.mdl` (41 files): 124 unique tokens. The mission procedure
  language: `procedure`, `task`, `create`, `position`, `wait_until`,
  `pause`, `goto`, `attack`, `towards`, `armed_with`,
  `secondary_armed_with`, `shoot`, `kill`, `set_flag`, `clear_flag`,
  `break_task_if`, `set_waypoint`, `forever`, `if`/`else`, `label`,
  `play_speech`, `phasemessage`, `phasestart`, `cam_pos`,
  `cam_focus`, `dolly`, `set_vel`, `set_inert`, `explode`,
  `netbaddietype`, `hud`, ...
- `.odl` (19 files): 71 unique tokens. Object definition fields:
  `objfile`, `texture`, `type`, `colour`, `hitpoints`, `group`,
  `subgroup`, `sibling`, `child`, `parent`, `position`, `pos`,
  `points`, `oncollision`, `drawtype`, `sprite`, `dynamics`, `sfx`,
  `mass`, `yaw`/`pitch`/`roll`, `operate`, `cannons`,
  `secondary_cannons`, `shadow`, `pulseengine`, `cockpit`,
  `nextdestroy`, `flameout`, ...
- `.wdl` (12 files): 4 tokens only — `create`, `position`, `forward`,
  `label`. Placement records, nothing else.
- `levels.txt` class (24 .txt): 58 phase entries with `level`,
  `odl`, `wdl`, `mdl`, `load_pic`, `barlen`, `scenario_text`.

Cross-match against `incoming.exe` strings (exact, case-insensitive):
`.mdl` 114/124 tokens present, `.odl` 56/71, `.wdl` 4/4. The misses
are mostly short words (`end`, `do`, `if`, `for`, `min`, `max`,
`pos`, `rgb`, `sky`, `fog`) likely matched as substrings or value
names inside longer strings. The parsers and the mission interpreter
are therefore directly locatable by string xrefs in the Ghidra pass.

## Next batch

1. Ghidra headless census of `incoming.exe`: function boundaries,
   sizes, call graph; ledger with candidate / hard-referenced /
   structural tiers, counted from the ledger.
2. String-xref seeding: parser/interpreter functions named from the
   `.mdl`/`.odl`/`.wdl` keyword tables they reference.
3. Module map: `d3dmain.c` is confirmed; further module names only
   where string clustering / call locality evidences them.
4. First clean C: the three text parsers and the mission-procedure
   interpreter core, tested against every shipped data file with
   zero dropped records.
