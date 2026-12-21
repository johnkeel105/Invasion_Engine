# .ian model format (batch 8a, 2026-12-21)

Derived from the retail loader functions in `incoming.exe` (Ghidra
pseudocode evidence in `docs/ghidra-evidence/ian.c`, `ian2.c`,
`ian3.c` — analysis only) plus a survey of all 846 shipped `.ian`
files under `pcobject/`. The public `sapphire-bt/incoming-reader`
was not used or copied; its license remains unchecked.

## Layout (little-endian)

Header, 120 bytes:

| offset | field |
|---|---|
| +0x00 | u32, always 0 in shipped files |
| +0x04 | u32, always 0 |
| +0x08 | u32 name offset (120 in 845/846 files) |
| +0x0c | f32 stored radius — retail recomputes it (see below); matches max \|vertex\| in only 173/846 files |
| +0x10 | five 20-byte model slots (below) |

Slots: slot 0 is the model, slots 1–3 are LOD copies (equal to
slot 0 in 845/846 files; the loader overwrites them from slot 0
anyway), slot 4 at +0x60 is the collision slot. Slot layout:

| offset | field |
|---|---|
| +0x00 | u32 flags (0 in all shipped files) |
| +0x04 | u16 face count |
| +0x06 | u16 magic (collision slot only, see variants) |
| +0x08 | u16 vertex count |
| +0x0a | u16, loader writes the objfile scale short here |
| +0x0c | u32 vertex-array offset |
| +0x10 | u32 face-array offset |

Then the NUL-terminated model name at offset 120, then faces,
then vertices (offsets in the slot are authoritative).

- Face record, 28 bytes: u16 vertex count (always 3 in shipped
  data), u16 material, then 3 × {u32 vertex index, u32 junk
  (`0xcd000000`)}.
- Vertex record, 32 bytes: position xyz, normal xyz, uv
  (8 × f32). Model space: x right, **y down-positive**
  (negative-up, like world position space), z forward.
- Collision boxes, 64 bytes each at end of file: two vertex
  records whose xyz are opposite corners (min ≤ max
  componentwise in all 1,689 authored boxes).

## Collision variants (slot 4 magic)

Retail checks exactly one magic: `0xDEAF` (`cmpw $0xdeaf` at
0x42004e and 0x420970; no `0xDEAD` check exists).

- **DEAF — 738 files.** Authored collision boxes honoured:
  box count = slot-4 face count, stored vertex count =
  2 × boxes, box array at the vertex-array end, file tail
  exactly boxes × 64 bytes. 1,689 authored boxes total
  (1–15 per file). Retail expands each box to 8 corners +
  12 triangle faces in slot 4.
- **DEAD (0xdead) — 75 files.** Same box tail shape, but retail
  ignores it and builds a single axis-aligned box from the
  render vertices instead.
- **Plain (magic 0) — 30 files.** Box tail present, also
  ignored by retail in favour of the render-vertex AABB.
- **None — 3 files.** `backgrnd/pcexport/level2/building5.ian`
  and `level3/building5.ian` (slot 4 is a pure LOD copy, no
  tail) and `pweapons/pcexport/laser.IAN` (484 bytes, leaked
  in-memory pointers in header/LOD slots; slot 0 still valid:
  4 faces, 8 verts; the retail loader would still load it).
  `laser.IAN` is the one file whose accounted bytes differ
  from its file size (by 4) — a named anomaly, not dropped.

The DEAF slot-4 +0x74 field never equals the file size; its
meaning is unknown.

## Retail loader behaviour (evidence)

- `0x00408ac0` resolves/loads a type's model from `pcobject\`,
  cap 502 models ("overflow in pcoblist (maxwobs %d)").
  `objfile as "type"` inherits the named type's model;
  `objfile bound` with no objfile is an error.
- `0x0041ff30` reads the whole file into an arena, relocates
  slot offsets, scales vertex positions by the objfile scale,
  copies LOD slot 0 over slots 1–3, and scales collision-box
  vertices too when the magic is 0xDEAF. Undersized files
  (size < verts×0x20 + faces×0x1c) are fatal.
  `0x00420110` is the LOD-slot variant (no collision
  relocation).
- `0x0041fb30` radius = max \|scaled vertex\| (sprite/flag
  variants use a constant instead; not mirrored).
- `0x00446b40` type bounds from collision-box opposite
  corners, recursing over child/sibling types; model radius
  is then overwritten with a bounds-diagonal length (exact
  formula is inference).
- `0x00420950` collision build overwrites slot 4 per the
  DEAF/AABB rule above.
- `0x00412860` cannon transform is a plain 3×3 basis multiply
  of the authored cannon offset.

## Reconciliation (tests/test_ian.c, CTest `ian_render`)

All 846 shipped files parse: **122,210 vertices, 73,926 faces,
2,215 authored boxes** (DEAF 738 / DEAD 75 / plain 30 / none
3). Zero out-of-range face indices, zero non-triangle faces,
normals unit length in 122,206/122,210, uv all in [0,1].
Face materials: 1×5,575, 3×56,873, 5×685, 6×1, 7×10,792 —
material semantics not yet evidenced; the renderer ignores
material except for the type texture.

Africa's 322 types: 186 models loaded directly, 50 resolved
via `objfile as "type"`, 0 missing.

## Gameplay wiring (batch 8a)

- Real model radius/bounds replace the inferred radius 200:
  e.g. lfighter radius 167 (bounds include child union),
  helicopter radius 284.
- Projectile collision: broad-phase sphere (model radius + 8,
  the retail table size), narrow-phase swept segment vs the
  effective collision boxes (DEAF authored boxes, else single
  AABB), boxes expanded by 8. Model-less types keep the
  sphere fallback. Swept-vs-retail-endpoint testing remains a
  named deviation.
- Cannon spawn at authored cannon offsets, cycling per shot
  (secondary rack likewise); centre spawn is now only the
  no-cannons fallback.
- Gun stops: dynamics `max ang`/`min ang` are elevation limits
  in degrees (e.g. hero gun 90/5, another Africa gun 50/45),
  clamped in the integrator; `max yaw`/`min yaw` (only seen
  commented out in shipped data) clamp relative to the gun's
  first-integrated heading. Flat hierarchy vs retail
  child-turret aiming remains a named deviation.

Remaining deviations/unknowns: face material semantics, DEAF
+0x74 field, LOD selection (only slot 0 loaded), sprite/flag
radius variants, 502-model cap, reflect/team damage,
explosion/splash spawners, hierarchy gun aiming.
