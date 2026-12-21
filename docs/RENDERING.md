# Rendering — .ian models, software renderer, SDL2 presentation

Batch 8 (2026-12-21) parsed the `.ian` model format and built a
minimal software renderer; batch 9 completed the sky/cloud/sun,
terrain tile orientation, and child-object rendering from
render-path evidence, and put the renderer in an SDL2 window.
Batch 10 added the HUD/message text overlay (retail
`ppm/menu/font16.ppm` sheet) — see `docs/PRESENTATION.md`.

## SDL2 presentation (batch 9)

`src/main_sdl.c` (executable `incoming`) is our platform layer —
retail used DirectDraw/Direct3D/DirectInput. It uploads the
software renderer's framebuffer to an SDL streaming texture,
steps the VM at the fixed retail 30 frames/second (accumulator;
`--frames N` runs exactly N steps for headless smoke), maps
keyboard/mouse to `VmInput`, and selects phases from
`asc/levels.txt` via `src/level.c` (catalogue parse + phase load:
odl types/environment, terrain, wdl placements, mdl compile).

```sh
cmake -S . -B build && cmake --build build
./build/incoming                 # Africa phase 0 (level 0)
./build/incoming --level 4       # Moon
./build/incoming --list-levels   # 58 catalogue entries
SDL_VIDEODRIVER=dummy ./build/incoming --level 0 --frames 90 \
    --pilot --screenshot /tmp/shot.ppm   # headless smoke
```

Controls: arrows/WASD or mouse aim (`axis_x` yaw, `axis_y` pitch
or throttle by hero kind), left mouse/Space fire, right
mouse/Ctrl secondary, Q/E roll, PageUp/PageDown (or +/-) speed,
Esc quit. `--camera script|chase|cockpit` overrides the script
camera; `--pilot` runs the test-harness bot instead of human
input. Default window 640x480 because the retail focal length is
a fixed pixel constant (below); larger windows narrow the field
of view exactly as the retail projection would.

## Retail render-path evidence (batch 9)

Decompiled evidence exports (analysis only, never copied into
`src/`): `docs/ghidra-evidence/sky.c`, `render-state.c`,
`sky-draw.c`, `projection.c`.

- Projection (`0x00412b00`, `0x00412c90`): focal length is a
  fixed **512 pixels**, near depth threshold **1**, far clip from
  the scene far value. At 640x480 that is ~50.2° vertical /
  ~64.0° horizontal FOV — replaces batch 8's inferred 60°.
- Scene draw (`0x0040fe40`): sky pass far **258047**, world pass
  far **20500**; fog off for sky/sun, on for the world; terrain
  then objects. Fog defaults (level load `0x004401d0`): near
  **13000**, far **22000**, overridden by authored
  `fog R G B bounds NEAR FAR`. Retail fog factor comes from a
  depth-indexed table (exact curve not read); we use linear fog
  between the evidenced bounds.
- Sky load (`0x0042ce60`): two forms. Flat sky: cloud texture,
  RGB gradient stops, fog, `cloud level`, flat-sky mesh created
  (segment parameter 11, exact geometry not recovered). Model
  sky (`17000 12 12 8 5`, moon): sky object with the canopy
  texture, positioned at the camera. Then ambiance/direct/from,
  and the sun: `sunimage`, `color` (default grey 128), `size`
  (default 96; shipped phases author 1000-2200).
- Sun draw: billboard at camera + normalised light-from
  direction x **19400**, sprite draw `0x004170c0`, fog off.
  Our half-extent is the authored `size` in world units at that
  distance (exact retail size mapping is inference).
- Cloud plane: flat-sky draw `0x0040eef0` renders the prebuilt
  sky mesh at the authored cloud level with the cloud texture,
  black-keyed, fog off. We draw a camera-centred plane at that
  height, texture repeating every 20000 units (repeat scale is
  inference), tinted by the gradient horizon stop.
- Sky gradient: authored RGB stops mapped by view elevation
  (zenith = first stop, below horizon = last). Retail ring
  elevations are inference; model skies draw the canopy texture
  as background (retail earth/starcover objects not modelled).
- Terrain tiles: scene draw uses texture index `tile & 0xf`,
  skips cells with bit `0x1000` (oceanic water cells), and
  derives orientation tables from bits 4-7/8-11. In shipped
  data bits 5/7 track tile-index parity almost perfectly
  (mirror flips hiding repetition; africa bit5 parity
  16368/16384). We implement bit 5 = U flip, bit 7 = V flip
  (axis mapping inference; retail UV tables are built in land
  load `0x0042cb10`, not yet read). Other bits 8+ unknown.
- Child objects: types with a `child`/`sibling` hierarchy
  (helicopter wheels, cobra pods, tank turret/gun) render
  recursively, children at their authored position/forward/up
  in the parent frame. Children ride the parent rigidly;
  turret aiming is a named deviation (hierarchy dynamics not
  modelled).
- Water (`water -523` oceanic) is not rendered yet; its terrain
  cells are skipped exactly as retail's terrain pass skips them.

## Batch 8 model/renderer facts (still current)

- `.ian`: header 0x40 (`0x00000002`, `0xDEAF` collision magic),
  scale, model count, authored boxes, then model slots of
  40-byte triangles (3 int16 verts, uvs, material words).
  846 files reconcile exactly (122,210 verts, 73,926 faces).
  Face material semantics unknown; only slot 0 (LOD) loaded.
- Terrain: 256x256 height/tile grids, 2800-unit tiles, authored
  land textures, per-vertex normals; negative-up world.
- Lighting: authored ambiance + direct from authored direction;
  texture black is the transparency key.
- Viewpoints: script camera; chase 2500 behind / 1400 above
  (retail constants); cockpit = hero eye, hero hidden.

## Screenshots (local-only: retail textures)

Africa phase 0, scripted pilot, frame 600, 640x480 — same frame
and settings as batch 8, now with batch-9 renderer:

| view | sky | cloud | sun | terrain | object | projectile | tris | objects (child) |
|---|---:|---:|---:|---:|---:|---:|---:|---:|
| cockpit | 22,121 | 133,464 | 0 | 149,862 | 1,556 | 197 | 1,833 | 65 (28) |
| chase | 10,104 | 316 | 0 | 285,857 | 10,857 | 66 | 1,792 | 65 (32) |

`docs/images/africa-cockpit.ppm`, `africa-chase.ppm` (+ PNG
copies). Sun is out of frame at this heading (synthetic sky test
verifies the billboard: cloud 174,669 px, sun 4,046 px looking
along the light direction).

Moon (level 4), pilot, frame 600, chase: sky 17,400 (star
canopy), terrain 289,127, object 622, projectile 51, tris 2,429,
objects 70 (52 child). `docs/images/moon-chase.ppm`. The scene
is dark because the authored ambiance is 2,2,2.

What changed vs batch 8 (cockpit sky 148,933 / terrain 157,783 /
object 283 / tris 12,478; chase sky 33,603 / terrain 263,459 /
object 10,069): focal 512 instead of inferred FOV 60 (narrower),
world far 20500 instead of fog-range culling (fewer, nearer
objects), cloud plane covers most of the cockpit sky, child
models add object pixels, terrain mirror flips applied (654
flipped cells in view), fog 13000-22000 instead of 10000-90000.

## Unknowns

Exact flat-sky mesh/ring elevations, cloud repeat/tint, sun size
mapping, fog curve table, tile flip axis mapping and bits 8+,
model-sky earth/starcover objects, water pass, face material
semantics, LOD selection, child turret aiming, HUD/lensflare.

## Batch 14 — rendering depth (2026-12-21)

Evidence: `docs/ghidra-evidence/render14-env.c` +
`render14-draw.c` (60 functions, analysis only) and a shipped-data
census (all 41 .mdl / 19 .odl, 7 tile grids, 846 .ian, 208 .ppm).

### Environment keywords (src/env.c)

Mission environment state (`VmEnv`) is seeded from the .odl sky
block at level load (retail sky load 0x0042ce60 seeds the same
globals) and overrides the level RenderEnv in the renderer.

- `fogging` 0x0048a7f0: R G B [bounds NEAR FAR]; omitted bounds
  default **8000/21000** (handler defaults, not the level-load
  13000/22000). Immediate. Fog table builder 0x0040c3a0 is a
  256-entry linear alpha over depth — the linear fog factor was
  already right.
- `directlighting` 0x0048a930: R G B X Y Z [not_unit] [frames N];
  direction normalised when not_unit absent (0x00413990).
  `ambientlighting` 0x0048ac00: R G B [frames N]. frames 0/absent
  = instant; otherwise per-frame deltas, **non-blocking**.
- `sky` 0x0048a430: `sky model "name"` swaps the model-sky
  texture immediately (name is a type, e.g. "starcover");
  `sky / flat / RGB x8 / frames N` transitions the 8 gradient
  stops over N frames (default 1) and the instruction **blocks**
  until the counter reaches 0. `frames`/`flat` are sub-forms,
  not separate handlers (10 each in shipped data, all under sky).
- `startwuf` 0x004868c0 / `startsmoke` 0x00486a20: place, then
  type size scale degreesrot timeout R G B (author comment
  header in shipped .mdl; degrees→radians at compile). Places:
  "label", V relative/local to "label", at generation point [N],
  radial to "label" at N (place parse 0x004399d0). Wuf = rotating
  additive sprite, smoke = rising smoke-atlas sprite; atlas cell
  from type is inference.
- `settrail` 0x00488400: **two** trail slots per object ("oh
  trail2 taken" on a third — shipped data always authors mirrored
  ±x pairs); trail alloc 0x00445830 is 16 trails × 20 nodes.
  Ours keeps a 20-node ribbon history per emitter, rendered as
  fading billboards (colour/size/spacing inference — nothing
  authored).

Static environment stub occurrences: 137 → 0. Remaining static
stubs across all 41 .mdl: network only (netbaddietype 470,
startnetbaddie 114, netready 12, nethostgo 12) + structural `}`.

### Materials, LOD, sprites, water, HUD

- Face materials (73,926 shipped faces): 1/3/5/7 = bit0+bit1+bit2.
  Evidence: only **bit2** is tested in the retail draw path —
  set = no backface cull (5/6/7 double-sided), clear = culled
  (1/3). Bits 0/1 have no draw-path test (census correlations:
  bit1 smooth normals, bit2 transparent/foliage authoring).
  Implemented evidenced culling; black-key comes from type
  texture flags. Mat6 is one degenerate face (exporter glitch).
- LOD (0x0041ad20): screen radius = type radius × 512/depth,
  culled <4.5 px, slot 2 default, slot 0 above lod1bias, else
  slot 1 above 50 px. Slots 1–3 are byte-identical copies of
  slot 0 in 845/846 models and the loader overwrites them from
  slot 0, so selection is geometrically a no-op; counted by the
  evidenced 50 px switch.
- Sprite nodes: 248 in shipped .odl (`sprite u= v= w= h= size=
  colour 1=R G B` + texture + position; nav lights u=65 v=191,
  engine glow u=192/128 v=192). Now drawn as additive billboards
  at the node offset. drawtype flags extracted (reflective /
  double sided / semi transparent / self illuminating / gun_base
  / viewh / flipx / flipz / alphainv / semiinv); semi-transparent
  alpha-blends, self-illuminating unlights, gun_base children yaw
  toward the owner's target (hierarchy aim inference).
- Effects/sprite pools draw textured billboards (smoke.ppm age
  cells, effects.ppm, flack1) instead of sized points; ground
  shadows from authored shadow textures (146 types).
- Water: top-level `water -523` (oceanic/egypt; handler
  0x00405540). Tile bit 0x1000 cells are exactly the
  entirely-under-water cells (verified against height grids:
  oceanic 9,464, egypt 320) and retail skips them in the terrain
  pass. Ours adds an alpha water plane at the authored level
  animating the hardcoded water4/water1..16 sequence
  (texture (frame>>3)%16; retail draws wave objects over
  bit-0x2000 tiles, ours draws quads over those tiles). Tile
  bits 4–7 select an atlas subrect window, bits 8–11 an
  orientation permutation (retail UV/order tables; ours maps
  bit8/9 swaps + bits10–11 rotation to UV transforms,
  inference mapping), bit 12 skip, bit 13 water.
- HUDPAG: hudpag2/HUDPAG1/lens02/smoke are hardcoded texture
  paths (0x004d1b18 table). Instrument overlay (corner brackets,
  centre reticle, shield arc, secondary icon), green objective /
  red nearest-enemy hud arrows (phase messages 85/86), and
  additive lens flare along the sun axis. Layout is inference
  from the sheets; assets and switches (-nolensflare) evidenced.
- HUD/effect pixel-stat id conflation fixed (HUD id 7, water 8,
  sprite 9, lensflare counted without claiming sun/sky pixels).

### Screenshots (local-only)

Africa pilot frame 600 (batch 9 comparison): chase sky 10,059
cloud 316 terrain 284,897 object 10,827 projectile 67 hud 695
(batch 9: sky 10,104 cloud 316 terrain 285,857 object 10,857
projectile 66 — near-identical; sprite nodes/shadows/material
shading are the visible deltas). Cockpit sky 124,285 cloud
127,620 terrain 46,341 object 3,055 (batch 9: sky 22,121 cloud
133,464 terrain 149,862 object 1,556 — camera state differs
because pilot/combat diverged with batch-13/14 changes; not a
renderer regression claim). Oceanic level 2 pilot frame 600
chase: sky 24,211 cloud 23,860 object 103,898 (carrier),
terrain 0 (all in-view cells under water), water pass visible
in test_render (92,264 water px after tile-quad water, no-pilot chase). Africa HUD
(hud forced on): hud 8,928 px with brackets/arrows/arc.

### Remaining unknowns

Exact sprite-type table/cell mapping, wuf/smoke cell choice,
trail colour/size/spacing, water repeat/alpha, HUDPAG layout,
lens-flare layout, reflective env mapping, tile bits 8–11/13
exact semantics, cloud repeat/tint, sun size mapping, flat-sky
ring elevations, child turret transform chain.

## Batch 15 texture cluster (2026-12-21)

PPM-only texture load (`0x00498810`/`0x00498940`), downsample/
box-mip/fixed-point resize implemented; HUD shield percent
red below 10%. See `docs/UNKNOWN.md`.

## Batch 20 rendering depth (2026-12-21)

Vertex front-end `0x00412eb0` (scalar + 3DNow paths agree):
per channel `ambient + round(direct * dot(normal, from))`
(dot > 0 only) `+ sum round(colour * intensity *
(range^2 - d^2) * dot(normal, unit(light - vert)))` gated
on `range^2 - d^2 > 0` and dot > 0, clamped above at 255.
Normals and the from-vector are not renormalised in the
front-end; normalisation happens at load unless `not_unit`
(sky load + `directlighting`). This fixed a real sign bug:
ours dotted with `-from`, so slopes lit from the wrong side
and the sun sprite sat opposite the authored direction;
render-space light direction is now `(x, -y, z)` of the
authored vector. Africa chase frame 600 mean RGB
105.6/62.2/47.5 -> 124.3/75.9/56.4, 25.9% of pixels changed
>8; cockpit 56.1/55.9/71.6 -> 73.0/67.8/77.7 (sun + lens
flare now in frame); HUD 54.4/52.9/63.0 -> 79.6/72.9/76.7.
The texel gain stays /128 (MODULATE2X-style inference; no
texture-stage evidence read). Point-light producer of the
retail array `0x004d65d8` is unread: ours is fed from
`RenderSettings.point_lights` plus explosion flash/fireball
effects (range 6000, intensity 1/range^2 — inference).
Reflective types get `uv = 0.5 * n_view + 0.5` (constants
`0x004ab738/73c` unread, inference); flipx/flipz mirror uv.

Clip flags (low byte, same in `0x00412b00`/`0x00412c90`):
0x01/0x02/0x04/0x08 screen edges, 0x10 behind near
(z < 1), 0x20 beyond per-pass far (258047 sky / 20500
world). Ours culls all-far triangles and near-clips;
screen-edge clipping is rasteriser bounds. Fog is
per-vertex: table index `round(z) >> 7`, index > 255 wraps
to no fog, alpha linear between fog bounds (builder
`0x0040c3a0`); ours interpolates the quantised vertex
values instead of exact per-pixel z.

Instrument HUD `0x00418090` + counters `0x004179f0`:
counters at x=8 (score, shield %, phase `%d/10`, timer),
standings `%s: %d` with leader in `0x80909090`, secondary
ammo at x=540, lives `x %d` at x=500; shield arc (6
segments, grey tint, all-red low), altitude bars
(hero height over ground `0x00477170`), attitude diamond,
weapon icon, HUDPAG brackets/reticle. Row y constants
(`0x004ab5b8..`) are address-only in evidence, so exact
rows remain inference. HUD arrow `0x0040dce0`: green
`0x8000aa00` objective / red `0x80bb0000` locked target,
fixed camera distance.

Terrain-draped shadows `0x0040e0f0`: subdivided grid over
type bounds, per-vertex ground height `0x00476f50`, +15
above terrain, colour `0x80000000`, srcalpha blending;
grid growth constant `0x004ab298` unread (ours +1 vertex
per 700 units, cap 16). Retail disables depth test for
the pass; ours keeps it (named deviation).

Sphere/hemisphere types (`0x00405130`/`0x004051d0`,
rad/width/height/repeat authored) now generate meshes —
earth rad 1100 / earthcloud rad 1180 in moon, shields in
arctic/egypt. Earth draw + kill-earth `0x0040e8b0`:
counter, colour fade -3/frame to 0x20, alpha +2 to 0xc0,
finale at >0x80 frames (rings scale 1.1/1.05 life
0x32/0x4d, 20 debris scale 1024 life 0x10e, flash scale
300 life 0x54, white overlay `0x80ffffff`); handler
`kill_earth` `0x00482200` arms it (not in shipped data).
`0x0040ece0` is the flat-sky mesh builder (16 verts,
14 faces, material 7) plus screen-dims init, not a fade
quad; the white overlay is the kill-earth `0x80ffffff`
write. Earth rotates 0.0015708 rad/frame (uv offset). Sequence runs in
the present step, not the draw (named deviation).

Remaining rendering: 141 functions — D3D device/state
setup and draw submission, terrain front-ends
`0x00411580`/`0x004118a0`, sprite/quad templates, texture
management, viewport/clip helpers, driver/mode dialogs.

## Batch 23 — lens flare + radar (2026-12-21)

Lens flare `0x0041ca30` behaviour-read in full (constants
from `.rdata`/`.data` tables): five textured diamond
elements per scene light, centres at 0.6/0.8/1.0/1.2/1.4
of the centre-to-light screen vector, half-diagonal
sizes 24/30/102/38/20 px (`0x004b3ee8`), lens02.ppm
63x63 cells (origins `0x004b3f08`), colour factors
(`0x004b3f70`), diamond rotation `centre_x * pi/600`.
Intensity `(range - sqrt(sx^2+sy^2+depth01^2)) * 1e-5`
(absolute screen coords — evidenced quirk), faded by
`(dist/120)^2` within 120 px of centre, capped 0.24;
colour `trunc(I * factor * lightRGB)`, alpha 0x80,
additive, vertex z 0, no occlusion test. Fixed pixel
sizes, no resolution scaling. Ours feeds the sun
(range 100000 so intensity saturates — inference; the
light-list producer is unread) plus the point-light
pool, replacing the batch-14 inference chain (4 cells,
alpha 0x70). The function's second half is
target-marker diamonds (hudpag2, marker list we do not
model) — not implemented. Africa chase frame 600:
5 elements, 27,451 flare px.

Radar `0x00414fb0`: bottom-centre heading-up plot,
centre (320,415) at 640x480, scale 60/17000 px/unit,
blips iff XZ distance < 16000, no altitude/sweep.
Background HUDPAG1 top-left cell (108x113 texels) as
109x114 quad at (266,357), tint 0x8010a010. Unit blips
are heading arrows 4.5x3.6 px, colour table
`0x004b1530` by side_bit + 2*kind_bit (kind
bigship/hovercraft/gun): blue/red/green/yellow.
Projectile blips 1.5 px triangles grey/yellow-green by
side. Retail source is the 32-entry slot table; ours
plots alive dynamics objects nearest 32 (inference),
hero at centre. Not modelled: multiplayer auto-zoom
(single-player range is fixed in retail), post-respawn
blink-in, co-drawn locked-target health bar. Africa
frame 600: 12 unit blips. Screenshot
`docs/images/africa-flare-radar.png` (local-only).

Remaining rendering: 139 functions — object draw
submission `0x0041ad20`, sprite draw `0x004166f0`,
scene/device setup, terrain front-ends, texture
management, driver dialogs; mostly D3D submission
machinery.

## Batch 24 — sprite draw, terrain front-ends, markers (2026-12-21)

Sprite pool draw `0x004166f0`: 200 entries stride 0xcc,
pool order, no sorting. Gates (all strict): life != 0,
1 <= camZ < 20000 (`0x004ab56c`), screen half-diagonal
r = size * 512/camZ > 1.5 px (`0x004ab570`); no size
cap. Corners are a rotated quad, half-diagonal r, angle
from the entry; vertex 0 colour +0xa8, vertices 1-3
+0xa4 (one-corner gradient); UV rect + texture index
from the type record; blend bit 0x20 selects src-alpha
vs a driver-default trio whose values are unread (our
kind-based blend stays inference). Ours applies the
gates to the sprite pool (our size is the diameter, so
r = size/2 * 512/camZ). Execute-buffer submission is
D3D machinery, not modelled.

Terrain front-ends `0x00411580` (low) / `0x004118a0`
(high): same opaque tile pass, two detail levels — high
is a 5x5 vertex grid (every 700-unit sample, 32 tris),
low is tile corners only (2 tris); diagonal b-d both.
No per-tile LOD: detail is one global switch, high
unless the video toggle is off AND the controls lock is
held (caller `0x0040fe40`); ours now matches (was step
2, neither mode). Tile bits: 0-3 texture index (builder
errors past 8), 4-5 / 6-7 half-texture UV windows at
quarter offsets wrapping past 1.0 (source table
`0x004b8ec0`; this replaces our bit5/7 mirror-flip
inference — the shipped parity pattern is window-offset
alternation), 8 tu flip, 9 tv flip, 10-11 quarter-turns
(our flip axes were swapped), 12 skip, 13 water.
Level index 2 insets window bounds by 1/512. Per-tile
culling is the submitter sphere test, radius 4200 at
tile centre (far when centre depth - 4200 > 20500, plus
projected screen test), replacing our radial origin
test. Vertex normals come from a precomputed table
whose builder is unread; normalised gradient stays
inference. Water: four wave submissions per bit13 tile
at centres (934,934)/(2334,934)/(934,2334)/(2334,2334),
texture frame (frame>>3)%16, drawn after terrain before
objects (ours was one quad/tile after objects); wave
size/alpha unread, ours 1400-unit quads alpha 0.78
(inference).

Target markers (second half of `0x0041ca30`): hudpag2
cells 63/256 at origins (0.3613,0.0020)/(0.6035,0.0020)
(table `0x004b4040`), z=0, list stride 0x1c cap ~37,
per-entry fraction gate > 0.92. Sizes: distance
sentinel 999999 -> r=14 colour 0x00116611 spinning
4 deg/frame; distance > 9000 -> r=14; else r=20
(spinning when fraction > 0.975); selected pulses
r = 28 - 10*sin(frame*10deg), alternates cell by frame
parity, flashes 0x80777777 every 4th frame. Default
angle -pi/4; other colours red 0x80660000 / blue
0x80000066. The list producer is unread — ours derives
entries from objective (sentinel), hero locked target
(selected) and alive dynamics objects on screen,
fraction 1 (inference); retail name labels inside the
loop not modelled.

Same-frame deltas (Africa frame 600): terrain px
121,009 -> 121,645, sky 36,207 -> 35,571. Oceanic:
water px 86,708 -> 85,439 (768 wave quads), object px
31,779 -> 32,539 (water before objects). Screenshot
`docs/images/africa-batch24.png` (synthetic smoke/
fireball sprites injected for the shot; markers faint
centre). Africa pilot regression unchanged.

Remaining rendering: 136 functions, mostly D3D
device/surface setup, execute-buffer submission,
texture/palette loading and driver dialogs — machinery
with no software-renderer counterpart. Player-visible
leftovers are small: object draw submission parameters
(`0x0041ad20` LOD already read batch 14), text draw
`0x00416250`, quad templates.
