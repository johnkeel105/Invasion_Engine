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

## Batch 49 — rendering front-end (2026-12-21)

Buckets 0x414000 + 0x41e000 + 0x41f000 (24 functions).
Evidence: `docs/ghidra-evidence/batch49-render.c` +
`batch49-ctx.c` + `batch49-drawtype.c` (gitignored).

Implemented:

- Debug render toggles `0x00414090` (debug-flag gated in
  the frame function `0x0040f1a0`): fill cycle
  solid 3 -> point 1 -> wire 2, shade flat 1 <-> gouraud 2,
  filter 1 -> 2 -> 4 -> 6 (D3D filter values; the frame
  function also derives filter from the video options).
  Ours: `render_debug_toggle` + point/wire/flat raster
  modes; filter is stored state (nearest sampler).  The
  split-screen toggle arm and caps-dump key arm are not
  wired to keys.  Typed wire/flat/gouraud cheats (batch 42)
  and the video filter option now reach the renderer.
  Africa wireframe screenshot
  `docs/images/africa-wire-batch49.png` (local-only).
- Geometry mirror `0x0041f9f0`: flipx/flipy/flipz negate
  model vertex + normal components at load (retail draw
  flags: double sided 1, flipx 2, flipy 4, flipz 8,
  viewh/gun_base 0x10 — handler `0x00404d30` read by
  objdump).  Ours applies per vertex in the draw; replaces
  the batch-20 uv-mirror inference.  flipy now parses.
  Shipped data authors flipx+flipz pairs (1 Africa type).
- Player flash fade `0x0041e900`: two player entries,
  nonzero entry bytes -0x10/frame clamped at 0
  (`render_flash_fade`; no flash producer wired).
- Capability decode `0x0041ed00` + texture-memory gate
  `0x0041ebc0`: exact flag arms (alphastipple, bilinear,
  mipmap, trilinear, fog, zalways, zlessequal, perspective,
  additive/inverse blend, palettization) against the
  user-disable mask; texture memory below 0x3f0000 forces
  the low-memory disable bit (`render_caps_decode`).
- Caps dump `0x0041ef30`: feature lines with " ok"
  suffixes, sound on/3d/A3d, time since switch/game
  (`render_caps_dump`).

Credited against software equivalents (D3D submission
machinery): render-state init/subset `0x004142e0`/
`0x00414010` (stipple patterns unmodelled), quad-list
enqueue x4 caps 300/32/32/80 (immediate draw; queue and
clip flag unmodelled), rect submit `0x00414990`,
clip-vertex interpolation `0x0041e280`/`0x0041e700`
(near-clip + perspective raster; screen/far planes via
bounds/z), viewport/matrix setup `0x0041e9f0`,
material/execute-buffer release `0x0041f530`, initview
`0x0041f5a0` (defaults fill 3/shade 2/filter 2 now ours),
material creation `0x0041f700`, double-sided material
bit2 forcing `0x0041f9c0` (cull-disable equivalent),
arena reset `0x0041fb00`.

Dead: `0x004146b0`, an execute-buffer creation loop
identical to the one inside initview — no thunk, no E8
callers, no aligned pointers.  Left not implemented:
CPU-speed calibration `0x0041e9a0` and timing init
`0x0041f3c0` (rdtsc pacing; fixed 30 fps is the named
deviation).

Africa pilot unchanged (shots 611, hits 29, kills 24,
hero hp 150).  Remaining rendering: 114.

## Batch 50: texture/page machinery (0x46f000 + 0x497000)

The D3DApp framework layer.  All 20 live (thunks + E8
callers, mostly the 0x42xxxx device cluster); none dead.

Implemented:

- Dirty rects: full-screen validate `0x0046f950` (three
  rects), list copy `0x0046f9f0`, merge `0x0046fa60` —
  first list drops zero-width/height and inverted rects,
  second only inverted; overlapping/touching rects union
  with rescan; more than 10 survivors collapse to one
  bounding box (`render_dirty_full/copy/merge`).
- Driver/mode selection: pick driver `0x0046f390`
  (first mask match, then hardware preference, then
  mode-compat flag; -100 sentinel), mark compatible
  modes `0x0046f480`, pick mode `0x0046f510` (prefers
  640x480x16), choose `0x0046f600` (-24 window requires
  the windowable flag, -25 any driver/mode, rgb arm
  prefers window).  The compatibility masks retail
  passes are register-dropped in evidence; any-driver/
  any-mode use an all-bits mask (inference), and an
  incompatible explicit pair fails where retail
  re-picks (named deviation).
- Scene begin/end gate `0x0046f310`/`0x0046f350`:
  nested counter, begin fails with no device or zero
  depth (`render_scene_begin/end`).
- Texture surface convert `0x004975a0`
  (`render_convert_rgb`): mask shift/divisor packing at
  8/16/32bpp; 16bpp alpha arm by texture_flags mode —
  black texel to 0, mode 5 alpha = trunc(len*0.3) with
  rgb zeroed, mode 3 alpha = trunc(len*0.3), else
  trunc(len*0.8), clamped 255; caps 0x20000000 with
  modes 2/3 normalises rgb by 255/max, otherwise each
  channel brightens to trunc(42.5 - trunc(c*-0.83333))
  (constants read from .rdata, objdump-verified).
  No-alpha 16bpp with caps 0x800: mode 6 maps c/2+128,
  other modes scale dark texels (len < 80) to len 80.
  Unknown depth returns 0 (retail fatal).
- Palette build `0x00497e80` (unique colours first-seen,
  overflow at cap) and palettise `0x00497f60`
  (missing colour / over-cap fails; retail fatal).

Credited against software equivalents: byte-field getter
`0x0046f110` (direct field reads), D3DApp state reset
`0x0046f1f0` (renderer/settings init, zero = retail
defaults), SetClientSize `0x0046fee0` (SDL window
creation in 640x480 space), texture reload/handle/
release-one/release-all/load-all `0x004970e0`/
`0x00497200`/`0x00497290`/`0x00497300`/`0x00497380`
(texture cache load/entry/free + batch-42 registry
preload; D3D surface handles unmodelled).

Africa pilot unchanged (shots 611, hits 29, kills 24,
hero hp 150).  Remaining rendering: 94.

## Batch 51: D3D device cluster head (0x424000 + 0x427000)

All 20 live (thunks + E8 callers; the driver-enum
callback 0x00424160 is referenced as an immediate
operand, so pointer scans miss it).  Evidence:
`docs/ghidra-evidence/batch51-render.c` (gitignored).

Implemented:

- Display-depth mask `0x00427af0`
  (`render_depth_mask`): 1/2/4/8/16/24/32bpp ->
  0x4000/0x2000/0x1000/0x800/0x400/0x200/0x100, else
  the -100 sentinel batch 50's driver pick uses.
- Texture-format picks over the enumerated list
  (stride 0x84, channel counts appended at
  +0x6c..+0x7c): palettised `0x00424380` (field+0x20
  == 1 and flag 0x20, suppressed by the 16bit switch),
  RGB `0x004243d0` (counts 0,5,5,6,0 then 0,5,5,5,0),
  alpha `0x00424470` (counts[1..4] 4,4,4,4 then
  5,5,5,1).
- Driver enumeration callback `0x00424160`
  (`render_driver_enum_add`): cap 5 records, hardware
  drivers skipped under the skip flag, GUID +
  description/name + 0x33 caps dwords from the
  hardware (else software) description, derived flags
  caps[33]&1, caps[40]!=0, depth-mask & caps[39]
  (zeroed when windowed rendering is unavailable).
  Bounded name copies; retail lstrcpyA is unbounded
  (named deviation).
- WM_SIZE decision `0x00427260`
  (`render_resize_action`): clamp to at least 50,
  recreate surfaces only when the new size exceeds
  the current or drops below half; minimized and
  fullscreen arms only validate + present.
- Driver/mode dialog selection state
  `0x00427bb0`/`0x00427c40` (`render_dialog_preset/
  result`): saved index validated against the count,
  cancel returns -25, confirm saves the preset and
  returns choice-1.  The Win32 dialogs themselves are
  unmodelled.
- Command-line switches `0x00424ff0`
  (`render_parse_switch`, full table): defaults
  transform on the feature word, texture-memory caps
  (8mb..1b), disable mask (nofog/nomipmap/nobilinear/
  notrilinear/noalphastipple/nolighting/lowdef/
  noshadows/nocd/nonetwork/primary/secondary),
  feature clears (nolensflare/nosky/nosound/
  no3dsound/noa3d/nodither/notfullscreen/nonbright),
  debug/framerate/fileout/alias/alpha/invalpha/
  reducedtexture/screenmode/quickbreak, mouse/
  resetoptions/16bit misc bits, gameindex/renewfile,
  notauto/no3dx/notsc gates; fullscreen clears the
  mouse bit at the tail.  Wired in main_sdl as
  retail single-dash arguments; nosound/no3dsound/
  nocd/nofog/noshadows/nosky/nolensflare reach the
  sound engine and render settings.  Unknown tokens
  are fatal in retail; ours counts and rejects them.

Credited against software equivalents: create
IDirect3D `0x00424080`, EnumDevices `0x004240f0`,
create device + texture-format enumeration
`0x00424820`, restore render state `0x00424ae0`,
WinMain `0x00424b20` (the one evidenced original
module, d3dmain.c; single-instance check, window,
message/frame pump vs the SDL app), shutdown
`0x00424fb0`, SetCooperativeLevel `0x00427650`,
SetDisplayMode `0x00427720`, RestoreDisplayMode
`0x004277c0`, get display mode `0x00427830`, clear
front/back buffers `0x004278d0` (framebuffer clear).

Africa pilot unchanged (gate 477, shots 611, hits 29,
kills 24, hero hp 150).  Remaining rendering: 74.

## Batch 52: device cluster finish (0x426000 + 0x422000 + 0x423000)

22 functions read; 19 credited/implemented, 3 proven
dead.  Implemented in `src/render.c` (`batch52_test`):

- Display-mode pick `0x004265f0`: enumerated modes are
  scanned and the **last** 640x480x16 wins (the loop
  overwrites); no match keeps index 0.
  `render_pick_display_mode`; empty list returns -1
  (retail copies mode 0 regardless).
- Surface machinery: desc init `0x00426850` (0x6c-byte
  desc zeroed, dwSize set), create-surface caps
  `0x00426810` (system-memory flag ORs 0x800),
  front/back caps `0x00426880` (windowed front 0x200,
  back 0x2840 + 0x3800 triple-buffered; fullscreen
  flipping chain 0x2218 + 0x4000 triple; system-memory
  0x800; sizes clamp to at least 50).
- Palette `0x00426d80`: entry flags — windowed reserves
  entries 0-9 and 246-255 (0x40), fullscreen 0 and 255;
  the rest 1.  Built only when the back buffer is
  palettised (pixel-format flag bit 5).
- Z-buffer `0x00426fa0`: depth from the driver caps mask
  (0x100->32, 0x200->24, 0x400->16, 0x800->8, else
  unsupported); surface caps 0x20800 + 0x3800 hardware.
- Texture registry `0x00422e10`: 50-byte name slots,
  retail-fatal at count 0x77 ("Can only load 120
  textures"; ours returns -1).  A nonempty name loads
  immediately when loading is enabled and this slot is
  next (loaded == count); load failure clears the name
  and does not count the slot.  Empty names just count.
  Name copies are bounded (retail lstrcpyA is not;
  deviation).  Handle-table swap `0x00422f40`:
  restore the saved 120 handles, or zero the first
  count; repeating the current state is a no-op.
- Render-state triple set/get `0x00422fd0`/`0x00423040`
  (NULL source keeps current; set reports whether
  retail would restore render state).
- Present `0x00423070`: windowed arm merges the dirty
  lists (batch 50) and offsets by the client origin
  (`render_present_rects`); the fullscreen flip is the
  SDL present.  Clear flags `0x004233d0`: 2 only when
  the third state word is 3 and param bit 1 is clear,
  else 3.
- Window procedure `0x00422b10` as a decision helper
  (`render_wndproc_action`): paint (present when
  windowed + rendering ok), move (record client
  origin), size (resize), activate (restore palette),
  setcursor (hide in fullscreen), activateapp,
  getminmaxinfo (fullscreen pins min=max=mode, windowed
  sets min to the saved window size), moving/ncpaint
  (fullscreen only), inactive handles nothing.
- Error strings `0x004237f0`: 117-entry HRESULT table
  extracted from the binary (codes + strings), unknown
  codes give "Unrecognized error value.".

Credited against software equivalents: enumerate
drivers `0x00426480` (flags bit 2 skips enumeration;
record is batch 51's), open driver `0x00426520`
(DirectDrawCreate by GUID vs SDL/renderer init),
restore lost surfaces `0x004234a0` (SDL framebuffer +
texture-cache reload; ours never loses surfaces),
state-block pointer `0x00423660` (direct struct
access), D3DAppDestroy `0x00423680` (SDL teardown).

Proven dead (calls.tsv + both ILT thunk blocks + E8 +
aligned pointers + immediate operands): D3DAppCreate
`0x004229d0` has a thunk but zero callers of either;
its only callees fullscreen create `0x00422340` and
windowed create `0x004226b0` are called from nowhere
else, so the whole D3DAppCreate path is a dead chain.
The game creates surfaces through `0x00421d60`
(rendering, still open) instead.  Note `0x00422e10`
(texture registry) is live only through an E9 jmp
chain from gap code — E8-only scans miss it.

Africa pilot unchanged (gate 477, shots 611, hits 29,
kills 24, hero hp 150).  Remaining rendering: 55 —
0x413000 (6), 0x408000 (5), 0x411000/0x421000/
0x422000/0x448000/0x45c000 (3 each), then 2s and 1s.

## Batch 53: texture table, object walk, presets, mesh generators, quad templates

24 functions read (0x408000 x5, 0x411000 x3, 0x413000
x6, 0x421000 x3 incl. the 0x421cd0/0x421d00 singles,
0x425940, 0x448000 x3, 0x45c000 x3); 23
implemented/credited, 1 proven dead.  Implemented in
`src/render.c` (`batch53_test`):

- Texture table (stride 0x20, cap 120): register/intern
  `0x00408080` (dedupe by name returns existing index
  untouched; alpha mode 1 promoted to 2 when caps 0x200
  clear; flag bits 3/5 from caller flags, bit 8 cleared,
  other bits preserved; level/size code at +0xc),
  memory estimate `0x00408200` (level 0x81 -> 0x400,
  0x82/1 -> 0x1000, else 0x10000; compressed flag 0x20
  scales x0x86/100; factor 2 when caps 0x40 clear or
  alpha mode active, +0x200 when caps 0x40 set),
  trim-to-budget `0x004082d0` (free from the tail until
  estimates cover the need), rescue `0x00408400`
  (thresholds {255,128,2} read from 0x004afaa8; entries
  at/above threshold quarter their estimate and set
  compression bit 6, others restore full estimate;
  final pass quarters level-0xff compressed entries
  again, bit 7), load-all `0x00408570` (leading names
  identical to the previous load stay loaded — prefix
  reuse; compressed/in-memory flag counts; the
  orchestration itself is credited against the texture
  cache + registry).
- Object tree: walk `0x004114a0` (callback, children,
  sibling), draw-list classify `0x004114e0` (type flags
  &0xfff8 == 0 immediate, 0xf000 skipped, else queued),
  display object `0x00411c30` cull decisions (far cull
  on clip flag 0x20, screen-extent cull); the
  execute-buffer submission is credited against the
  software draw_object (same observable culling,
  backface and clip behaviour).
- Cross product `0x00413a30`: (c-b)x(a-b), exact.
- Render-state presets as (state,value) pair lists:
  z off `0x00413e10` (states 7/14 = 0), alpha-blend set
  `0x00413e40` (caps 0x200 reduced arm, caps 0x800 adds
  state 0x21) and always-full twin `0x00413fa0`,
  restore `0x00413ee0` (saved src/dest blend words).
  Proven dead: z on `0x00413de0` (states 7/14 = 1) has
  an ILT thunk but zero callers by every scan.
- Release all/from-index `0x00421cd0`/`0x00421d00`
  (handles cleared, count=loaded=index, names kept).
  Create-device `0x00421d60` decision plan (driver/mode
  dialogs, fullscreen vs windowed surfaces, palette,
  z-buffer, viewport callback; flag roles partly
  inference) with the surface/device orchestration
  credited against SDL init + batch 50-52 helpers.
  Viewport callback `0x00425940` (referenced only as an
  immediate operand at the create call site) rect/scale
  fields; CreateViewport/AddViewport credited against
  the camera/viewport setup.
- Mesh generators: sine wave grid `0x00448010` (height
  sin(col*2pi/(n-1) + phase + row*pi/(n-1))*amp,
  neighbour-cross normals from the offset table at
  0x004ba4f8), hemisphere `0x004484f0` ((hseg-1) rings
  + pole vertex at (0,-radius,0), normal = position,
  v = (row+0.4)/hseg from the -0.4 double at
  0x004ac440), smooth normals `0x004489b0` (face-cross
  accumulation, coincident-vertex merge when dot >
  0.18, double at 0x004ac450; fatal above 0x400 verts).
  Index winding is inference; the scene still draws
  spheres/water through the batch 20 paths.
- Quad templates `0x0045cc30`/`0x0045cd40`/`0x0045ce50`:
  four corners, shared word, atlas-cell UVs u
  {0.0625,0.08,0.08,0.0625} v {0.8125,0.8125,0.85,0.85},
  flush decision on caps 0x200; the third keeps the old
  word when zero and reports first-use/redraw border
  actions.

Africa pilot unchanged (gate 477, shots 611, hits 29,
kills 24, hero hp 150).  Remaining rendering: 32
(incl. 4 proven dead: the 0x422000 D3DAppCreate chain
and 0x00413de0).

## Batch 54 — final rendering sweep (rendering closed)

All 28 remaining live rendering functions read; 26
credited, 2 proven dead.  Caller proof: calls.tsv +
both ILT thunk blocks + E8/E9 rel32 scan + immediate
operands + aligned pointers.  `0x004146b0`
(execute-buffer create loop) and `0x0046d810` (capture
current 3x3 rotation transposed) have ILT thunks but
zero callers by every scan — dead, left not
implemented.  No aligned-pointer or immediate
references exist for any of the 28.

Implemented in `src/render.c` (values from code/.rdata):

- `0x00412c90` vertex transform/project/clip/fog
  `render_project_vertices`: basis 3x3+translation,
  input stride 8, camera stride 3, screen stride 8;
  focal 512, near z >= 1, depth
  (1 - 512/(z+512)) * 1.001988, rhw = (512/z)/512,
  clip bits 1/2/4/8/0x10/0x20, fog index
  round(z)>>7 wrapping to 0 above 255.  A near vertex
  reuses the previous vertex's rhw (stale register in
  retail, replicated and tested).
- `0x00415d00`/`0x00415dc0`/`0x00416030` text cursor
  reset (8, 24, colour 0x80af4faf) and glyph emit:
  y gate [1,456], advance width+1, kerning partner
  record centred on the width difference, control
  chars drop y by 14 and reset x=8 (stop past 468).
- `0x00419350` fuzzline: segments
  clamp(dist*0.02, 4, 32), interior jitter =
  random-unit x direction * 128.  `0x00419da0`
  polyline ribbon perpendicular offset
  width*rhw*512.  `0x0041a4b0` beam quad minimum
  projected length 0.6*width*rhw.
- `0x0041c310` flare candidate list: accept 0 < z,
  rhw < 20000, dot > 0.915 (hero arm 0.92, double at
  0x004ab768); colour 0x80cc0000, 0x800000cc when the
  best candidate is type 0.
- `0x0041de80` Sutherland-Hodgman fan clip: plane
  order 0x10,0x20,0x08,0x02,0x04,0x01 (table
  0x004b4050), all-far rejects, fan emitted reversed,
  reject above 1014 pool verts or outside 3..8
  polygon verts.  New-vertex flags are the edge AND
  (retail interpolation also lerps attributes;
  labelled inference).
- `0x00420230` bounding-box mesh (degenerate axis
  expanded +-48, normal = normalised position),
  `0x00447a30` sphere mesh ((hseg-1) rings + poles,
  u clamp at 0.9999999), `0x00447e30` plane grid
  (start -n*step/2, uv = pos*scale/step).
- `0x0046dab0` GetTexturePage, `0x004700d0` error
  formatter (vsprintf + CRLF), `0x00470040` client
  rect, `0x0046e900` menu camera reset (position
  179200, state 3), `0x0041e9a0`/`0x0041f3c0` rdtsc
  pacing calibration/budget (fallback 1000, /30).

Credited against software equivalents (submission
machinery, observable behaviour already present):
`0x0040f1a0` frame draw orchestrator, `0x0040fcb0`
spatial-grid object walk, `0x00416250` display-text
submit, `0x0041ad20` displaypcob model submit,
`0x0041be90` frag submit, `0x0046e740` menu
Begin/EndScene wrapper, `0x00496c40`/`0x00498090`
texture surface upload/create.

Africa pilot unchanged (gate 477, shots 611, hits 29,
kills 24, hero hp 150).  CTest 14/14, clang and
ASan/UBSan clean.

### Definitive whole-ledger accounting

912 partial / 1,102 not implemented / 0 matched
retail of 2,014 rows (1,166 real functions; 848
structural non-functions).  Implemented 78.2% of
real functions.  Every area is now at its honest
ceiling; what remains not implemented, and why:

- library/CRT 198 — never ported by design (the C
  library and DirectX import thunks; our build uses
  the host libc/SDL).
- core logic 31 — editor cluster (5), dead-chain
  basis builder, 25 caller-less dead.
- rendering 6 — all proven dead: D3DAppCreate chain
  (3), z-on preset 0x00413de0, execute-buffer create
  0x004146b0, rotation capture 0x0046d810.
- menu/ui 7, audio 2, input 1, file/io 2 — proven
  dead remainders.
- network 7 — 6 proven dead + respawn roster clear
  0x004713d0, left because the respawn flow is
  unmodelled (the one genuinely live remainder).
- matched retail 0 everywhere: behaviour is
  evidenced and data-tested, never diffed against
  running retail (the binary is never executed).

Remaining worth doing is depth/parity, not breadth:
respawn flow + roster clear, real-UDP verification
(sandbox-blocked), Windows run verification, and
visual parity passes against screenshots.  No live
unimplemented function remains except 0x004713d0.

## Batch 56 — draw-path wiring (depth)

The batch-53/54 helpers now drive the live draw path
where retail used them, replacing batch-20-era
approximations.  Ledger unchanged (913 partial /
1,101 not implemented / 0 matched).

- Projection + clip: `draw_triangle` takes per-vertex
  clip flags from `render_project_vertices`
  (0x00412c90; focal 512 / near 1, other settings
  recompute the same rules), the reject decision from
  `render_clip_fan` (0x0041de80: all-far and
  polygon-outside-3..8 reject), then clips
  Sutherland-Hodgman in retail plane order
  0x10,0x20,0x08,0x02,0x04,0x01.  Previously only the
  near plane clipped; far/screen relied on raster
  bounds + z-buffer, so triangles crossing the far
  plane (20500 world / 258047 sky) drew past it.
  Clip bounds are the viewport rect (inference; retail
  bound globals unread).  Fog index round(z)>>7 with
  wrap-to-0 was already live and is unchanged.
- Sphere/hemisphere types generate through
  `render_sphere_mesh` (0x00447a30) /
  `render_hemisphere` (0x004484f0) instead of the
  batch-20 lat/long approximation: pole vertices,
  v = ring/hseg (sphere) and (row*repeat+0.4)/hseg
  (hemisphere), unnormalised-position normals.
  Hemisphere repeat-as-generator-steps is inference.
- Fuzzline: `fuzzline w=N len=N` (0x00406470) is now
  parsed into the type (ENERGY 1/2, w=32 len=32) and
  those projectiles draw the 0x00419350 ribbon —
  segments clamp(dist*0.02,4,32), interior jitter
  random-unit x direction * 128, half-width
  w*rhw*512 (0x00419da0 offset), additive black-keyed
  laser texture, projectile -> target.  Previously a
  1px tracer line.  Jitter is a deterministic
  frame/index hash instead of retail rand() so
  rendering never consumes sim RNG (named deviation);
  no-target fallback is two frames of travel
  (inference).
- Target markers are gated by the 0x0041c310
  candidate rule (`render_flare_candidate`): fraction
  dot(hero forward, unit(object-hero)) > 0.915, spin
  above 0.975.  Previously every on-screen dynamics
  object marked at fraction 1.

Left unwired, honestly: glyph emit (0x00415dc0 —
debug-text cell metrics unread; HUD text keeps its
measured font16 advance), beam quad (0x0041a4b0 —
consumer type unread), plane grid / bbox / smooth
normals (no live consumer identified), flare colour
(best-candidate type semantics unread).

Before/after, same pilot frame 600 at 640x480
(local-only, retail textures):
`docs/images/africa-batch56-{before,after}.png`
1,002/307,200 px differ (0.33%);
`docs/images/moon-batch56-{before,after}.png`
2,143/307,200 px differ (0.70%).

## Batch 58: visual parity constants

Constants read from the retail binary's .rdata/.data
(objdump + PE section reader; binary never run):

- Water: handler 0x00405540 registers
  water4\water16..1.ppm descending, builds 67 wave
  models via 0x00448010 (n=4, step 469, amp 75, uv
  scale 1, phase i*2pi/66, radius += 100).  Scene draw
  0x0040fe40 selects models (frame>>1)%66 and
  ((frame+66)>>1)%66, texture base + (frame>>3)%16
  over the descending registration (water16 -> water1),
  four models per bit-0x2000 tile at centres 934/2334
  both axes (model A near row, B far row).  Wired:
  wave grids replace flat quads, alpha 0.5 (semi
  transparent 0x80; was 0.78 inference), texture
  sequence reversed to descending.  Wave crest sign
  in render space is inference (crest up); tile
  centres are relative to our terrain placement.
- Reflective UV: constants 0x004ab738=0.5,
  0x004ab73c=-0.5; uv = 0.5*n_view + 0.5 both axes.
  The batch-20 inference was exact; no behaviour
  change.
- Filter: retail writes the D3D texture-filter value
  to states 0x11/0x12 (init 0x004142e0).  Sampler is
  now bilinear for modes 2/4/6 (retail default 2),
  nearest for 1; mip levels unmodelled (no mip chain
  in the software cache).  Black-key discard still
  decided by the nearest texel.
- Stipple: init loads states 0x40..0x5e alternating
  0x55555555/0xaaaaaaaa, enable 0x1a from the
  alphastipple cap; used when the device cannot blend.
  `render_stipple_pattern` exposes the pattern;
  `RenderSettings.alpha_stipple` makes semi-transparent
  passes discard alternate pixels (checkerboard)
  instead of blending.  Default off (we can blend).
- HUD counters (0x004179f0 constants 0x004ab5c4..):
  rows y=6/14/28/36/52, lives x=500 y=16, standings
  from y=86 step 8; split-screen base 241 unmodelled.
  Wired (y=28 string source unread, row left empty).
  Batch 59 objdump: y=28 is a flashing string global
  (0x004ef7ec, shown framecount%100<6; second arm
  0x004efa14 string, split arm 0x004ef8e4/e8) whose
  writers were not located; counter text cursor is
  reset (0x0044d670) before each row, so the counter
  font bank is 0.  Glyph size remains font16 (19px)
  vs retail bank-0 glyphs — rows can overlap at 8px
  standings step; named limit.  Corrected batch 61:
  0x0044d670 is the bank-0x200 select, so counters/
  standings/lives draw in the tiny bank (7x6 glyphs,
  advance 8) from the n_font atlas glyph table
  0x004ba818; see docs/MENU.md batch 61.
- Menu layout: text-item structs (stride 0x28,
  centre-origin) give title y=-27 (screen 213),
  bank-0 rows y=8/43 (248, step 35), dense bank-0x100
  rows y=-12/3/18/33 (228, step 15), exit y=78 (318).
  Wired in row_geometry/title; which pages are dense
  is by row count (inference).

Before/after, same frames at 640x480 (local-only,
retail textures): oceanic pilot frame 600
242,074/307,200 px differ (78.80%, mean |delta|
5.23); Africa pilot frame 600 262,318 (85.39%,
5.41); menu frame 30 211,797 (68.94%, 3.78).  The
bulk is bilinear filtering (retail default) replacing
nearest sampling everywhere.  Ledger unchanged: 913
partial / 1,101 not implemented / 0 matched retail.
Africa pilot exact (gate 477, shots 611, hits 29,
kills 24, hero hp 150).

## Batch 62: sky check

Sky audited against evidence (sky load 0x0042ce60, flat
draw 0x0040eef0, scene draw 0x0040fe40, backdrop builder
0x0040ece0, sprite draw 0x004170c0, fog builder
0x0040c3a0; .data tables read with a throwaway PE
reader, binary never executed):

- Flat sky is not a screen gradient: retail builds a
  16-vertex/14-face backdrop strip from the table at
  0x004b1278 (8 row pairs, x +-140000/+-200000, authored
  y -13000 x4/-6500/0/0/+1000, z -10000..257248) and
  writes the 8 authored RGB stops into the row vertex
  colours.  Draw yaw-locks to camera heading, depth
  test/write off, fog off, sky far 258047 (world far
  20500).  Wired exactly; pixels above the strip keep a
  clear colour (last stop, inference — retail clear
  colour unread).
- Cloud layer: plane grid n=11, step 40000, uv scale
  0.5 (texture repeats every 80000 units, not the old
  inferred 20000), origin snapped to the 80000 grid,
  drawn late after objects/sprites/flare with alpha
  blending, far 150000.  Vertex grey 64/alpha 0x40
  below the layer (grey transitions to 64 over a sky
  change; steady value wired), grey/alpha 0x30 above.
  Texture alpha mode 1 (luminance).  Near-cloud white
  overlay within 500 units of the layer identified but
  not modelled.
- Sun: centre camera + normalised light-from * 19400,
  sprite half-extent size * 512/view-z px, gated
  0 < z < 20000 and half > 2 px.  Size mapping now
  evidenced, not inference.
- Fog: table builder confirms linear factor between
  bounds with index round(z)>>7; existing wiring
  already matched.
- Model sky: hemisphere (generator 0x004484f0) radius/
  segments/steps from the authored "radius wseg hseg
  u v" line (moon 17000 12 12 8 5; u/v roles inference),
  centred on camera, fog/depth off, replacing the
  full-screen canopy stretch.

Before/after cockpit frame 600 (local-only):
Africa 304,348/307,200 px differ (99.07%, mean
|delta| 59.69 — the old opaque black-keyed cloud
plane and screen gradient are gone, replaced by the
dark backdrop arc and faint late cloud blend);
Oceanic 304,308 (99.06%, 40.66); Moon 3,008 (0.98%,
0.16).  Screenshots `sky-batch62-{before,after}.png`
(Africa) and `sky-{africa,oceanic,moon}-batch62-
{before,after}.png`.  Ledger unchanged: 913 partial /
1,101 not implemented / 0 matched retail.  Africa
pilot gate frame 477 exact.

## Batch 63: sky follow-ups

- Near-cloud white overlay wired (scene draw 0x0040fe40,
  after the cloud plane): flat sky, negative cloud
  level, camera within 500 units of the layer queues a
  full-screen quad coloured grey = alpha = v, where
  v = trunc((600-dist)*140/600) + triangle term
  fold(round((|cam_x|+|cam_z|)*0.005) & 31) (fold >15
  to 32-n; x87 fistp rounding via nearbyint).  Constants
  500/0.005/600/140/1/600 at 0x004ab378..388, recovered
  by objdump where Ghidra dropped the ftol arguments.
  Split-screen x-range arm unmodelled.
- Clear colour: retail viewport Clear (0x004233d0)
  takes no colour argument and no SetBackground call
  exists in the binary, so uncovered pixels keep the
  default black background material.  Flat/model sky
  clear changed from stop-0/fog-colour inference to
  black.
- Cloud alpha verified: alpha preset 0x00413e40 states
  SRCBLEND=SRCALPHA (0x13=5), DESTBLEND=INVSRCALPHA
  (0x14=6), alpha blend on (0x1b=1), z-write off
  (0x0e=0) — the existing blend equation already
  matched.  Texture alpha is retail alpha mode 1
  (sky load registers mode 1): alpha =
  trunc(|rgb|*0.8) clamped 255, black texel 0 —
  replacing the mean-luminance approximation.  The
  convert arm's RGB brightening (42.5+0.833c) is
  device-caps dependent (skipped when caps
  0x20000000 set) and is not applied; 4444/1555
  quantisation likewise unmodelled.
- Sky-change cloud grey transition wired: grey resets
  to 0 at sky-change start (DAT_0054d978) and steps
  (64-grey)/frames alongside the RGB stops; captured
  in snapshots (format version 3).

Before/after cockpit frame 600 (local-only): Africa
70.39% px differ (mean |delta| 13.28 — stronger
length-based cloud alpha plus black clear below the
backdrop strip), Oceanic 34.47% (0.36).  Screenshots
`sky-{africa,oceanic}-batch63-{before,after}.png`.
Ledger unchanged: 913 partial / 1,101 not implemented
/ 0 matched retail.  Africa pilot exact (gate 477,
shots 611, hits 29, kills 24, hero hp 150).

## Batch 66: split-screen viewports

`render_scene_split`: player 1 top half, player 2
bottom half, each a half-height render_scene with its
own camera (cockpit for gun craft, chase 2500/1400
otherwise — 0x00429e60 constants; --camera overrides
both), hide object and HUD hero.  P2 counters at the
retail full-frame base 241 (0x004179f0), i.e. 241-h/2
inside the bottom half; divider row h/2 black
(inference).  Shield/lives/secondary-ammo/radar/
objective arrow follow the half's hero; score/phase/
timer rows are shared mission state (retail per-player
roster score unmodelled).  Screenshot (local-only):
`split-africa-batch66.png` (level 300, frame 600,
both pilots).  Ledger unchanged: 913 partial / 0
matched.  Africa pilot exact (gate 477).

## Batch 68: mip chain

Filter 4/6 now sample a real mip chain: cache
textures build half-size levels via the retail
2x2 box path (0x00499190) when the filter needs
them; per-triangle lod = log2 of the largest
screen-space uv footprint in texels/pixel (ours;
retail hardware is per-pixel).  Filter 4 takes the
nearest level bilinearly, 6 blends bracketing
levels, 2 stays level 0, 1 nearest.  Video page:
mip alone -> filter 4, mip+bilinear/trilinear -> 6
(retail defaults all on, so trilinear is the
default look).  Africa pilot frame 600 mip on/off:
19.72% px differ, mean |delta| 1.032
(`africa-mip-batch68-{mip,nomip}.png`, local-only).

## Batch 69: glyph accents, polyline beam

- Glyph emit `0x00415dc0` is the ordinary text path
  (debug print, text-item layout, battlescape,
  briefing callers via ILT thunks).  Its kerning
  arm: glyph entries >= 129 carry page = base
  letter, kern = accent id 1..7 (81 accented
  entries per bank, bases A/E/I/O/U/Y/N); emit
  draws base plus accent centred above.  Ours:
  `font_accent` mapping + per-bank accent metrics
  in `render_font_draw`; accented chars report
  base-letter metrics.
- Beam quad `0x0041a4b0` is the polyline draw:
  scene draw class `0xc000`, written only by the
  polyline handler `0x00406580` (not in shipped
  data).  Endpoints pos +- axis x def[3], min
  projected length 0.6 x def[2] x rhw, half-width
  def[2] x rhw, alpha preset, near-clip arm
  returns.  Ours draws it from `draw_type_model`
  (third authored number = half-length, first =
  width; record mapping inference).
