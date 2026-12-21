# Game data files — open formats as decompilation evidence

User note (2026-12-21): the game files may be open and help a ton.
Public references agree; everything below is to be verified against
the extracted GOG tree before it is treated as fact for this build.

## Expected layout (reference)

- `asc/` — level and language data
  - `levels.txt` — level list / progression
  - `language/` — plain-text strings (menu, phase, scenario text)
  - `<level>/*.mdl` — mission procedures: enemy spawns, camera
    positions, speech triggers. Text.
  - `<level>/*.odl` — permitted models for the level plus object
    definitions (units, weapons, scenery) and environment values
    (sky RGB, fog, terrain textures). Text.
  - `<level>/*.wdl` — static scenery placement: model, position,
    direction. Text.
  - `<level>/*.bin` — binary terrain: heightmap (`tland*.bin`) and
    per-tile texture/property grid (`city2tc.bin` class, 128x128).
  - `pads/PAD0.CTL` — control pad definitions.
- `pcobject/` — `.ian` models (proprietary but simple; a public
  reader/writer exists as reference).
- `ppm/` — 256x256 PPM textures. Open format.
- `wavs/` — plain WAV audio.
- `save/incoming.cfg`, `store.lev` — config/save state.

## Why this helps the core-logic decompilation

1. **Parser vocabulary.** Every keyword in `.mdl`/`.odl`/`.wdl` files
   must exist as a string in `incoming.exe`. Matching data keywords
   against exe strings locates the three parsers and the mission
   procedure interpreter directly, and names their handler functions
   in the ledger with evidence, not guesses.
2. **Struct fields.** `.odl` object definitions enumerate the fields
   the engine reads for units/weapons/scenery (model file, weapons,
   sfx, animation hooks, ...). That is a field list for the core
   object struct before a single function is decompiled.
3. **Mission logic in the open.** `.mdl` procedures show what the
   script system can express — spawn, camera, speech, triggers — so
   the interpreter's command set is known from data, and each verb
   maps to one handler to find in the binary.
4. **Constants without guessing.** Fog/sky values, terrain texture
   sets, level order, and placement transforms are authored values
   read from data, never eyeballed.
5. **Test fixtures.** Real level files are ready-made parser tests:
   the clean C parsers must consume every shipped `.mdl`/`.odl`/`.wdl`
   with zero dropped records, reconciled per file.

## Intake steps once the installer is extracted

1. Full tree inventory: every file, size, SHA-256, extension census.
2. Text/binary classification per extension; keyword census across
   all `.mdl`/`.odl`/`.wdl` (unique tokens, counts, per-file-type).
3. Cross-match keywords against `incoming.exe` strings; seed the
   function ledger's parser/interpreter entries from the matches.
4. Only then start naming core-logic modules in `src/`.
