# Core gameplay depth (batch 13)

Per-kind attack steering, fire geometry, effects, damage
rules, rope/pod, stub task handlers and the input core.
Evidence: `docs/ghidra-evidence/core13-attack.c` (31
functions) and `core13-effects.c` (51 functions), analysis
only. Implementation: `src/move.c`, `src/projectile.c`,
`src/player.c`, `src/mdl_vm.c`, `src/input.c`,
`tests/test_core.c`.

## Stub census (all 41 shipped .mdl, static occurrences)

Before: 31 unimplemented keywords, 1,992 occurrences.
Implemented this batch (783 occurrences): attacking 172,
usable 150, set_volatile 144, power_up 62, auto_aim 50,
pitch 30, fixed_to 30, yaw 27, throttle 23, settrail 22
(offset recorded; trail rendering is batch 14), globalise
18 (flag recorded; phase carry not modelled), collision
16 (clears no_collision — inference, incomplete), bepod
12, animate 12, dock 6, rotate_gun 4, no_collision 3,
end_animation 2.

Remaining 1,209: network netbaddietype 470,
startnetbaddie 114, netready 12, nethostgo 12 (network
batch); structural `}` 464 (parser artefact);
environment/rendering startwuf 37, directlighting 28,
ambientlighting 21, fogging 15, sky 11, frames 10, flat
10, startsmoke 5 (batch 14).

Runtime stub calls: Africa and Moon pilot runs 0 before
and after (Moon was 15 before the interim work:
no_colide 14, auto_aim 1).

## Attack steering and fire geometry

Aim/fire helper `0x00430c30`: lead
`t = dist*1.1/mainWeaponSpeed`; main bit when
dist >= 1000 and dist < range*0.75 and dot > fire-angle
cosine (dynamics record[6]), or point-blank dot > 0.5;
secondary bit on rounds, range, fire cosine and a
per-frame random gate (~rounds/160) or dot >= 0.9995.
Secondary pre-empts main. Dispatch `0x00433070`:
ground `0x00432300`, plane/vtol `0x00431090`, helicopter
`0x00431750`, alien/cow `0x00431b40`, turret
`0x00432890` (in-range < 12000, fire dot > 0.9;
friendly-obstruction grid omitted — polarity ambiguous),
defend `0x00433190` (rescan nearest enemy to the
defended object; engage or hold orbit). Substates:
0 engage, 1 break-off to stored point, 2 ground-avoidance
detour; fire counters, throttle matching and roll jinks
per kind as evidenced. Attack handler `0x0048db50`:
acquire retries (gun retries forever, re-acquires closest
each frame without a label).

Fire `0x00446070`/`0x00446410`: the range gate applies
only to ENERGY 1/2 (weapon indices 12/20) — the earlier
all-weapon range-gate deviation is dropped. Main fire
takes an aim point; secondary always forward.

Player auto-aim (`0x0042baa0` gate): plane/helicopter or
the `auto_aim` flag (inference tying keyword to gate),
target distance 1000–10000, alignment dot > 0.9, led aim
point. The retail lock writer/aim formula was not read;
named inference.

## Effects

Three pools: sprites 200 (`0x00477880` first loop),
projectiles 40, effects 48 (`0x0047c040`, update
`0x0047ce30` kinds 0–9: debris, smoke trail, fireball,
ring, wreck, sparks, flash). Purely visual — no damage
radius anywhere; splash damage is spawned projectiles.

Death explosion `0x0047c780`: ring when scale > 250
(scale = model radius * 0.6), flash kind 9 life 32,
wreck kind 4 life 72 / kind 5 life 80 (big airborne),
5–6 debris kinds cycling 2/0/1, EXPLODE1/2 sfx event
(EXPLODE3/4 reachable only via dosound/type sfx). Hit
sparks `0x00479ae0` 3× kind 7 life 10, variants PLASMA
BOLT 4 / ROCKET 2 / SATLASER; expire sprite
`0x004794b0`; bomb `0x00477ca0` / shell `0x00477d80`
spawn 6 SPARK3/SPARK4; DESIGNATOR hit `0x00479750`
splash `0x00479510` spawns SATLASER2 above victims
within 2001 XZ, max 7. Startwave ring `0x0047c330`
kind 3 life 28 — wavetype is never read at execute in
retail, types 0–3 identical. Effects render as sized
points (batch 14 owns model/sprite passes).

## Damage rules

`0x0047ba30`: invulnerable 0x100 skips; death strictly
below 0 hp runs the death explosion (player slots
exempt). Explode = 100000 damage (`0x00481fa0` main,
`0x0048f440` task); kill = silent removal (`0x00482630`,
`0x0048e800`). Per-body test `0x0047afa0`: same side
never hits, no_collision skipped, invulnerable registers
the hit with no damage, reflect 0x2000 redirects
player-owned shot damage to the shooter, hierarchy tail
damages the fixed_to master in full unless the mirror
bit (+0xcb bit5) is set. The 0x600 friendly-fire gate
and next-stage morph are unmapped/unmodelled. Volatile
death splashes like the delayed-detonation node
`0x00494e40` (radius max(3000, type radius*8), damage
radius−dist) — inference tying set_volatile to the node.

## Rope/pod and task handlers

`playercontrolswithrope` `0x00490d90` phase machine:
0 player controls one frame, 1 steer until bepod sets
rope state 2, 2 player controls until within 2000 of
destination, 3 release steer until the rope end reaches
terrain. Steering `0x00430610` pitch/roll
distance-scaled; rope sim `0x00443ec0` 14-node verlet
(segment length/gravity inference). `bepod`
`0x00491260`/`0x00444630` blocks until hero within 100
of the pod point.

`dock` `0x00495f00` fade at dollyspeed (shipped 0.0004,
~2500 frames), interpolate, attach fixed_to. `power_up`
`0x004954b0` kinds PRIMARY/SECONDARY/x5/RATE/shield/
INVUN (450f)/MIRROR (1350f)/SMART/EXTRA/AUTO, pickup
radius 600, uncollected decay. `animate` `0x004934b0`
blocks until anim direction 0 (60-frame length
inference). `rotate_gun` `0x0048da70` aim inputs,
completes aligned. `roll` `0x00493e10` no argument, roll
input 1.0; `yaw`/`pitch`/`throttle` percent inputs.

Create/mission flags: attacking (number_of_attackers),
usable, set_volatile, auto_aim, fixed_to rigid offset,
globalise, settrail offset, no_collision/nocolide/
no_colide, collision, end_animation.

## Input

None of the 11 input functions touches the player struct;
axes/buttons are written elsewhere unidentified.
Implemented headlessly in `src/input.c`: clear
`0x0043d130`, buffered poll state logic `0x0043d770`
(SDL scancodes, named deviation), joystick profile match
`0x00449af0` (two evidenced names, default 17). The rest
is DirectInput/force-feedback platform boilerplate.

## Verification

- `tests/test_core.c` (CTest `core_depth`): input,
  handlers, explode/kill, volatile, animate, dock,
  sparks/invulnerable/reflect/no_collision/hierarchy/
  bomb, ENERGY gate, attack, auto-aim, power_up, bepod,
  startwave. All pass.
- gcc/clang `-Wall -Wextra` clean; ASan/UBSan clean
  (caught and fixed an LCG signed overflow); CTest 11/11
  in all three builds.
- Pilot runs 10,800 frames, unchanged combat vs interim:
  Africa main_pc 154 phase 2, hero hp 150, shots 641,
  hit 29, kills 24, stubs 0. Moon main_pc 79 phase 1,
  hero hp 300, shots 106 + 20 secondary, hit 9, kills 1,
  stubs 0. Baseline before batch 13: Africa shots 616
  hit 29 kills 24; Moon shots 163 hit 4, stubs 15.
- Ledger: 314 partial / 1,700 not implemented / 0
  matched. Core logic 48.8%, input 27.3%, total real
  26.9% implemented, 0% matched retail.

## Remaining named deviations

Swept-vs-endpoint collision; turret obstruction grid
omitted; auto-aim lock writer inference; team 0x600 gate
unmapped; next-stage morph unmodelled; collision keyword
incomplete; globalise phase carry; settrail rendering;
animate length; rope verlet constants; sprite type table
contents; FOAM hit/expire unread; effects as points.

Batch 14 proposal: rendering depth — materials/face
semantics, LOD, water, HUDPAG instrument HUD/lensflare,
sky/model-sky/cloud/sun/fog refinements, tile bits,
child turret hierarchy, trail/smoke/startwuf/lighting
keywords, effect model/sprite passes.

## Batch 15 depth (2026-12-21)

Turret obstruction grid read: retail polarity bug, grid never
blocks (omission matches retail). Team `0x600` gate,
`nextdestroy` morph, `collision` side-copy, `globalise` grid
exemption, low-health speech lines — see `docs/UNKNOWN.md`.

## Batch 21 core-logic depth (2026-12-21)

Keyframe hierarchy/animation: clip source is `.odl animate`
part lists (10 shipped blocks; `animatemodel` 26) — handler
0x00409560 builds type+0x34 entries {node_id, start, end}
(12 B, wait = -1, terminator 0), keyframes 48 B matrices from
`position [forward V [up V]]` via 0x00409040, part lookup by
preorder name search 0x00409940. Controller 0x0043c2a0 arms
one entry/frame (wait blocks on last armed node), steppers
0x0043c030/0x0043c160 run timer 1->0 at 0.05/frame (20
frames/keyframe), matrix interp 0x0042b8f0 (lerp + renormalise
0x00413990 + cross 0x00412750). Mission `animate` 0x00488d50,
task `animate` 0x004934b0 (blocks until direction 0),
`end_animation` snap 0x0043c5a0. Rendered part matrices
override authored child placement. Gaps: `animatemodel`
consumer unread (cycling by distance/32 is inference);
fire-triggered node reset 0x0043c730 not implemented (cannon
records carry no node id); reverse clip targets authored
placement (shipped clips have one keyframe/part); clip-less
animate clears direction instead of retail deadlock (named
deviation). Parser fix: `.odl parent` now pops to the root
type, so animate/cannons/sfx after it belong to the root
(previously landed on the last child/sibling).

Handler census: every shipped `.mdl` keyword already had a
runtime branch; the only unhandled table keywords were absent
from shipped data — now implemented from evidence: `set_color`
0x00480eb0, `setfuel` 0x0048ec70, `cam_patrol` 0x004903e0,
`move_to` 0x00493630, `stationary_attack` 0x004941d0 (all 0
shipped occurrences), plus `.odl`/`.wdl setcolor`. Remaining
unimplemented dispatch handlers are `.odl`-only `cutland`,
`waterfill`, `polyline` (none in shipped data).

Field unknowns resolved (whole-binary write scan + decompile):
team-gate bit 0x400 written only by `attacking` 0x00483130
(sticky); bit 0x200 by `usable` 0x00489c30 (FALSE clears) and
`refuel_pads` 0x0048add0 (clears old pads, sets named). Gate
now live in projectile damage. Low-health speech gate is the
same 0x200 bit; suppression is while refuelling — handler
0x004948d0 is the internal refuel task (nearest usable pad
0x0043c9d0, fly, heal/refuel to full, "refuelling" speech),
installed only by the battlescape order issuer. Morph tail
0x0047afa0: alive bit cleared and NOT restored, HP restored
is the OLD type's max — wreck now `morphed_dead` (drawn, not
counted/targeted, can morph again, no second score).

Battlescape dispatch: selection 0x004595b0 = alive usable
dynamics bodies, cap 32 (additive/toggle not modelled);
order issuer 0x00492640 modes 0 move_to, 1 attack, 2
defend/refuel-pad, 3 stationary_attack, 4 refuel, 5 stop,
6 land, 7 kamikaze (0x00494c60, simplified; not in ledger
census), 8 self-destruct 0x00494e40 (delay inference);
terminator 0x004907a0 restores the saved script task or
re-issues mode 3 for usable units. Click classification
0x00459e30, command buttons and ack speech 0x00459820 not
yet wired in the app layer.

Ledger: 393 -> 413 partial, core logic 282/591 (47.7%) ->
302/591 (51.1%), total real 33.7% -> 35.4%, matched 0%.
Africa pilot (test_vm, 10,800f): pc34 gate frame 436, shots
561, hits 29, kills 24, hero hp 150, stubs 0 (batch 13:
641/29/24/150 — fewer shots from parent-fix cannon
attribution + live team gate; kills/hp unchanged). Frame-600
app pilot hp 120, kills 4 (matches batch 19).

## Batch 22 battlescape completion + create region (2026-12-21)

Region 0x454000-0x45a820 behaviour-read (evidence
`docs/ghidra-evidence/batch22-battlescape.c`,
`batch22-callbacks.c`; .data tables extracted with a
Python PE reader). Premise corrections: 0x00455930 /
0x004572a0 are the two-local / network **create-game menu
pages**, not battlescape/scoring ("illegal craft num" is
a roster icon fallback); 0x0045a820 is the per-frame
battlescape hover/tooltip/command-menu function with
order dispatch as its first third (its CreateBaddie
string is a tooltip type lookup). 14 functions
reclassified core logic -> menu/ui (13) / audio (1) via
`ledger/classification-batch22.csv` (applied only over
batch-8b proposal areas, never anchored; reconciliation
exact: 21 rows changed area/status).

Battlescape wiring: hover classification 0x00459e30
(classes 0 ground, 1/3/7 friendly, 2/4/8 enemy; bonus
+2 dynamics, +6 kind hovercraft/gun; "shuttle" named
table = 0), click dispatch 0x0045a820 on left-release
(ground = move mode 0 + marker 0x7f + on-my-way speech,
gun last unit acks only; enemy = attack mode 1;
friendly = defend mode 2), modifier held or empty
selection = drag-select with additive/toggle semantics
(0x004595b0), per-slot helpers 0x00458fa0 / 0x00459060
(kamikaze-armed bit turns enemy click into mode 7 +
"banzai", refusal for kind <= 2 vs alien kind 6),
ground move 0x00459940, ack speech 0x00459820 (random
0-5, no immediate repeat, gender lines; index order
inference), selection prune 0x004591b0 per frame,
prev/next usable 0x00458ca0 / 0x00458bb0 and attacker
cycling 0x00458a80 (keys ours), status text 0x00458820
in the hover tooltip. Right-button command menu from
extracted table 0x004c46d0: REFUEL 0x00458640 (mode 4 +
"refuelling"), STOP 0x004587d0 (5 + ack), LAND
0x00458800 (6, not in census), SELFDESTRUCT 0x00458670
(8 + "banzai"), KAMIKAZE 0x004586a0 (selection = unit,
bit armed; not in census); gun units lose odd rows
(retail parity gate). Deviations: top-down pick radius
inference (retail projected extents), no cursor
magnetism, classes 3/7 second issue mode unread (defend
once), tooltip weapon/ammo line not modelled.

Create page: MENU_SCREEN_CREATE for bodycount/defence/
teamplay — type/time/craft/phase focus ring with wrap
(time table 0x004c2ec8 extracted: 5..120 minutes),
start validation + score clear + briefing (0x00455740
tail). Not modelled: craft availability matrix indexing
unresolved, 3D preview craft, network roster/lobby sync,
two-local second craft row. Phase-select page 0x004549c0
and backdrop setup 0x00454070 identified, not credited.

Ledger: 413 -> 430 partial, core 309/577 (53.6%),
menu/ui 49/102 (48.0%), audio 22/31 (71.0%), total
real 35.4% -> 36.9%, matched 0%. Africa pilot unchanged
(pc34 frame 436, shots 561, hits 29, kills 24, hp 150).
Battlescape screenshot `docs/images/battlescape-batch22.png`
(selection + tooltip + command menu; usable flag forced
in the shot harness, Africa usable units arrive later).

## Batch 25 — operate/oncollision dispatch (buckets 0x441000/0x442000)

The buckets are the operate/oncollision callback family
plus object/grid helpers. Key discovery: a fifth
{name, handler} table at 0x004cff30 (39 entries,
NULL-terminated before the .odl table) resolves both
.odl `operate` (0x004074a0, type+0x3c) and `oncollision`
(0x004074f0, type+0x40) names. Bodies carry the resolved
pointers at +0xb0 (operate, called per frame from the
scene/grid update, children first) and +0xac
(oncollision, called from damage 0x0047ba30/0x0047afa0
when hp goes strictly below 0, replacing the generic
death explosion; critical-group cleanup 0x0042ecc0 still
runs after). Until now we stored operate names but never
dispatched them, and oncollision was type-only.

Implemented in new src/operate.c (module name ours):
dispatch framework (object oncollision + stage counters
+0x9c/+0xa4, death dispatch in vm_damage_object,
per-frame vm_operate_step, morph tail copies
operate/oncollision from the new type, single-argument
task set_operate form) and the bucket callbacks:
newburn1/newburn1rad/newburn1pic (explode, damage-stage
type+1 — next top-level type in our registry, hp = old
type hitpoints, burning operate 40, next death
newburn1single; rad/pic clear children, rad also
phasemessage 94/200), newburn1single (stage+1, hp
20000, burning 36), newburn1singlerad (no advance),
newburn1singleradremove (then unlink = destroyed),
newbangandremove, newjustbang/newbang2stack/
newbang2other/newbang2radar stage machines (counter
+0x9c stages, 500 sprite per stage, radius*0.2/0.4 smoke
sprite, burn-smoke operate 100/20; radar phasemessage
94 every stage, child type+3 not modelled), chained
operates burning 0x004410c0 (gap function), bang smoke
0x00441050, burn smoke 0x00441c20, groundeffect
0x00441750 (camera/altitude gates including the retail
dx*dx + 2*dz distance quirk, bounds wash sprite), plus
gap callbacks sink1/sink2 (420-frame sinking state;
sink rate inference), damageall (whole-object stage
advance — retail morphs hierarchy parts, named
deviation), newsmoke1 (burn-smoke setter). Unimplemented
oncollision names (bombexplode, makefrags, ...) keep the
previous explode+destroy fallback; other operate names
(spin/update/blamp/bradar/...) are stored only.

Helpers credited as functional equivalents: find type by
name 0x00442a10 = vm_types_find (case-sensitive, pointer
not index — deviation), create body 0x00442a90 =
vm_create_object, grid insert/remove/lookup
0x00442cf0/0x00442e10/0x00442ee0 and global-list
push/remove 0x00442d80/0x00442da0 (retail grid is
128x128, cell 2800 units, clamp (pos/2800) 0..127, no
offset; our flat object list subsumes grid+global —
performance only), hierarchy build 0x00442f60 (child
type tree; no per-instance nodes), hierarchy walk
0x00441960 (damageall helper). Dead, identified, not
credited: 0x00441280 (duplicate singlerad, no callers/
refs), 0x00441ff0 (3-sprite spawner, no callers/refs).
Editor-only, not credited: 0x00442bf0 (create+grid
insert, sole caller editor 0x00428c90).

Ledger: 435 -> 458 partial (+23), core 309 -> 332/577
(53.6% -> 57.5%), total real 37.3% -> 39.3%, matched 0%.
Africa pilot unchanged (pc34 frame 436, shots 561,
hits 29, kills 24, hp 150). Remaining core 245; largest
clusters 0x40d000/0x43f000/0x478000 (9 each).

## Batch 26: operate-table remainder (2026-12-21)

All 39 names in the 0x004cff30 table now dispatch; no
shipped operate/oncollision name remains stored-only.
Shipped frequencies (comments stripped): operate 218 —
spin 54, update 51, blamp 31, dostaticsfx 19, bradar 17,
bhelipad 13, bshield 7, PlaneEngine 6, spinengines 6,
groundeffect 4, bflames 4, burnoil 4, updatewithsfx 2;
oncollision 431 — newburn1 196, bombexplode 97,
newjustbang 40, damageall 20, sink1 16, makefrags 15,
newburn1rad 10, newburn1single 8, makefragsoil 7,
newbang2radar 6, newbangandremove 6,
newburn1singleradremove 4, newburn1pic 3, sink2 2,
ClearWaypoint 1; set_operate brocket 8, bflames 4,
sink2 4.

Behaviour (evidence docs/ghidra-evidence/batch26-operate.c
plus objdump reads of gap functions spin 0x004908c0,
bshield 0x00440e80, makefragsoil 0x0047c540, sengine
0x004415f0, bcloak 0x00445560, mob4frame 0x00440db0 —
gap functions get no ledger credit):
- spin: three shear increments from the operate vec
  (exact atan(k) per call), part matrices via anim-node
  slots; children are not bodies (deviation).
- update/updatewithsfx/dostaticsfx: hierarchy transform
  propagation (renderer rigid recompute equivalent) plus
  sfx every 4th frame via sound loop sync; names kept.
- blamp: lamplight record (now parsed) into an 8-entry
  point-light ring rebuilt per frame, consumed by the
  renderer (intensity 1/range^2 inference).
- bradar: dish shear 0.03/frame + sfx loop.
- spinengines: forward-row stretch 2+0.2*(frame&3).
- bhelipad: claim slot within 250, fuel +0x380000/frame
  cap 0x7000000, hp +2 toward max, secondary +1 cap 20;
  camera trigger/claim-clear simplified (deviation).
- PlaneEngine: smoke below difficulty*490, hp=-1 below
  difficulty*450 (factor 1.0; c-17eng hp500/flameout500);
  detach arms unmodelled. Corrects the batch-19
  low-health reading of 0x0043cb90.
- bshield: pulse scale eases to 0.8/1.0 targets every 32
  frames (/31), 1 deg/frame rotation, sphere radius
  scaled; owner-death makefrags unmodelled.
- brocket: exhaust light (700+rand*0.0032, 400, 250,
  range 8000) + two cannon sprites (size 280 below 2000
  altitude, 400 above); sprite operate chain unread.
- bflames: counter to 400, interval (400-counter)/80,
  size-50 sprites; sprite operate chain unread.
- burnoil: counter 300+(rand&31); below 50 retail stops
  decrementing (quirk kept).
- bombexplode: arms delayed detonation (counter rand&7);
  detonation sprite/light/makefrags, debris projectiles
  approximated by explosion debris.
- makefrags/makefragsdead/makefragsoil/ClearWaypoint:
  explosion/ring/waypoint-clear plus destroy (retail
  cleanup tail — named deviation).
- Zero-shipped chimney smoke/sengine/bcloak/bcloak2/
  mob4frame implemented cheaply (mob4frame duration 4
  inference; bcloak2 type advance unmodelled).

Africa pilot unchanged (pc34 frame 436, shots 561, hits
29, kills 24, hp 150) — new callbacks are visual/service
only there. Render test updated: blamp lights now feed
the flare pool, so looking away from the sun draws whole
lamp chains. Ledger: 458 -> 474 partial (+16), core
332 -> 348/577 (57.5% -> 60.3%), total real 39.3% ->
40.7%, matched 0%.

## Batch 27: core buckets 0x40d000/0x43f000/0x478000 (2026-12-21)

28 not-implemented functions behaviour-read (evidence
docs/ghidra-evidence/batch27-core.c). 7 reclassified
core->rendering (6) / input (1) via
ledger/classification-batch27.csv (applied 7, skipped 0).

0x40d000 is point-light/frustum/hierarchy, not core:
render light-list build 0x40d0f0 (static + per-object,
cap 8, camera-space, 1/range^2), per-player light reset
0x40d320, adder 0x40d3a0 (now vm_add_point_light),
frustum-footprint span raster 0x40d480/0x40d6f0 (128-row
min/max over 8 corners; our terrain sphere cull is the
equivalent), project-to-ints 0x40d6b0 (battlescape hover),
hierarchy transform 0x40db60, hudarrow lookup 0x40dc70,
viewport setter 0x40df60. All credited as equivalents.

0x43f000 is init/frame/cheats: force-feedback trigger
dispatcher 0x43f0f0 (identified, NOT credited — no
rumble in ours; force_strength is stored only),
initgame reset/level 0x43f250/0x43f410 (level-load
equivalent), rand tables 0x43f4a0 (u16) / 0x43f4d0
(float) (LCG equivalent, sequence deviation), env
transition step 0x43f500 (vm_env_step), frame timing
init 0x43f700 + main frame loop 0x43f7d0 (rdtsc pacing/
catch-up; ours fixed 30fps, deviation) + dispatch
0x43fd60 (editor unmodelled), and cheat F-keys
0x43fd90 — implemented: F2 EASY SHOOT (auto-aim gate
bypass), F3 INVUN (projectile damage to hero zeroed),
F4 INF LIVES (flag; our lives never decrement), F5 INF
WEPS (secondary rounds not decremented), F6 SMART
(splash spawner approximated sprite+light), F10 FRAME
WAIT OFF (flag stored, pacing not honoured); banner
30 frames name/OFF. F8/F9 testsave store/reload and
F11 store snapshot not wired.

0x478000 is per-weapon projectile behaviours (table
0x4ce040 resolved through ILT thunks): PLASMA BOLT 2/
SPARK1 0x478050 and PLASMA BOLT 3 0x478400 (spin
+0.419/+0.105 per frame, trail/ground point lights),
SATLASER 0x478110 + debris spawner 0x478190 (life 7,
random dir*36), SATLASER2 0x478370 (ground sprite+
light), GREEN ENERGY LASER 0x478a20, BIG SHELL/SUN
0x478d00 + smoke spawner 0x478b70 (fading trail light
(25-age)*190, smoke size 100/72 first 3 frames, ground
explosion), debris integrate 0x478ae0 (vel_y toward
terminal 400 at 7%/frame, now effect kinds 0/1/6).
All implemented in src/projectile.c.

Africa pilot unchanged (pc34 frame 436, shots 561,
hits 29, kills 24, hp 150). Ledger: 474 -> 501 partial
(+27), core 348/577 -> 366/570 (60.3% -> 64.2% after
reclassification), rendering 25/161 -> 32/167 (19.2%),
menu/ui 50.0%, input 6/19 (31.6%), total real
40.7% -> 43.0%, matched 0%.

## Batch 28: core buckets 0x42e000/0x429000/0x43b000 (2026-12-21)

22 not-implemented functions behaviour-read (evidence
docs/ghidra-evidence/batch28-core.c; caller check via
census calls.tsv + objdump ILT-thunk scan + .data
pointer scan). No reclassification — all correctly core.

0x429000: basis-row setters 0x4297f0/0x429920/0x429a50
are editor-only (sole caller editor 0x428c90), not
credited. Round 0x429b80 and state-8 setter 0x429bb0
(pos copy, +0x8bc=600, counter 150) have no callers —
dead. Hero dock attach 0x429d50 (callers bepod
0x444630, bhelipad 0x4450b0): state 9, prev state saved
unless 3/8, rigid attach to pad/pod — implemented
(docked_to + captured offset follow in integrate;
undock on player axis input + 30-frame re-dock
cooldown, both inference). Battlescape/menu state-13
setter 0x429fe0 (spin rate 0.02) credited against the
batch-19 orbit equivalent.

0x42e000: terrain normal-table builder 0x42e1b0 dead
(no callers; normals built elsewhere/inlined).
Ambient colour 0x42e3c0, operate name lookup 0x42e450
(0x004cff30 table), body init from type 0x42e840
(hp min-10 arm, score totals, colour, operate register
cap 30), object slot alloc 0x42ea00 (cap 1700),
pos/basis setter 0x42eaa0, baddie slot alloc by index
0x42eb20 / any 0x42ebf0 (cap 32) — all credited as
equivalents (env/operate/object/net).

0x43b000 condition atoms: closest-enemy distance
0x43b130, rand 0x43b8f0, framecount 0x43b9d0 credited
(cond.c COND_DISTANCE/COND_RAND/COND_FRAMECOUNT,
mask &/| arms match). Operator parser 0x43b070,
number compare 0x43b4f0, flag atoms 0x43b760/0x43b7a0
have no callers — dead; evaluator 0x43ba90 inlines
those arms.

Africa pilot unchanged (asserted in CTest; gate 436,
shots 561, kills 24, hp 150). Ledger: 501 -> 513
partial (+12), core 366 -> 378/570 (64.2% -> 66.3%),
total real 43.0% -> 44.0%, matched 0%.

## Batch 29: core buckets 0x487000/0x446000/0x477000 (2026-12-21)

19 not-implemented functions behaviour-read (evidence
docs/ghidra-evidence/batch29-core.c; caller check via
census calls.tsv + ILT-thunk scan + .data pointer scan
for thunk addresses). No reclassification — all core.

0x446000 is basis shear helpers: row1+=k*row0
0x446770, row2+=k*row0 0x4467f0, row2+=k*row1
0x446870 (renormalise + cross rebuild; 11-16 steering
callers each), bigship steering basis reset/shear
0x446990/0x446a30 (sole caller 0x438930) — all
credited against axis-angle steering equivalents.
0x4468f0 (shear toward a global vector) has no
callers, no data pointers, no immediates — dead, not
credited.

0x477000: ground height incl. object tops 0x477170
(bilinear terrain; grid bodies with type flags
&0xffc0==0, alive: height-100 < body y -> surface
y-radius-300) and wide variant 0x4773e0 (object tops
at (±1400,±1400) corners, water tile -> level-100)
— implemented as vm_ground_height_objects/wide in
src/terrain.c, HUD altitude bars wired to the former.
Projectile pool init 0x4777f0 credited. Weapon
behaviours from the 0x4ce040 table (thunk pointers):
BOMB 1 0x477ae0 (gravity while vy<400, ground snap
-25 — our projectiles had no gravity), PLASMA BOLT
1/4 + SPARK2/3/4 0x477e60 (spin 0.10471976, ground
snap -10, sprite 88/12, light 400/550/150/5000),
velocity re-aim 0x4779c0 (sole caller gap behaviour
0x4784c0 = TRACER SHOT 1, direction rotates
0.18 rad/frame, speed preserved, ground snap -96,
sprite+light; rotation axis inference). All
implemented in src/projectile.c.

0x487000: pre-snapshot clear 0x487300 (two named
types + 0x1000-flag types removed, type count 999;
callers store.lev save/load) and 0x1000-only clear
0x487420 — credited against own-format snapshot /
level reset (deviation). Label registry register
0x487c70 (cap 120, duplicate error), set 0x487d60,
lookup 0x487e70, resolve 0x487f00 — credited against
per-object labels / vm_find_label (cap and duplicate
error unmodelled). Instruction emit 0x487f50 (cap
2000) credited against the compiler.

Ledger: 513 -> 531 partial (+18), core 378 -> 396/570
(66.3% -> 69.5%), total real 44.0% -> 45.5%,
matched 0%.

## Batch 30: core buckets 0x412000/0x439000/0x47d000 (2026-12-21)

18 not-implemented functions behaviour-read (evidence
docs/ghidra-evidence/batch30-core.c; caller check via
census calls.tsv + ILT-thunk scan + PE pointer scan —
all 18 reachable, no dead/editor-only, no
reclassification).

0x412000 is matrix helpers: 3x3 multiply 0x412220
(16 callers), diagonal setter 0x4123a0, euler->3x3
0x4123e0 (8 callers), dot 0x4127a0 (28 callers), 3x4
transform+translation 0x4127d0 (frustum caller
0x40d6f0), 3x3 x vec3 0x4128f0 — credited against
basis compose/steering/hierarchy equivalents.

0x439000: land shear sign 0x439750 (sole caller land
0x48d0e0; sign from body field +0x10 vs 0.0, shear
0x446870), capped distance 0x4397a0 (distance if
within cap else 0; bhelipad/order/refuel callers),
unit-pool counters 0x439860 (occupied, cond atom 9),
0x439890 (type flags &0x200 usable, atom 14),
0x4398d0 (&0x400 attacking + bit0, atom 15) over the
32-slot pool at 0x54dad4 — credited against
w_number_of_kind (pool/flag semantics differ from our
group inference), PLACES registry count reset
0x439910 (mission compile 0x480c00; cap 270 stride
0x1c) credited against level registry reset.

0x47d000 is sprite pool: startwuf wrapper 0x47d4a0,
generic spawn 0x47d4e0 (200-pool round-robin, stage
14 static), spawn variant 0x47d600 (type global+0x37,
size 40), tick 0x47daa0, free wrapper 0x47df20,
type-table base init 0x47dfe0 — credited against
vm_spawn_sprite/env equivalents; tick frame-advance
(cell every frame_period frames, stage!=14 gate)
implemented in src/projectile.c (per-sprite callback
+0xac unmodelled), tested in test_core.

Africa pilot unchanged (gate 436, shots 561, hits 29,
kills 24, hp 150). Ledger: 531 -> 549 partial (+18),
core 396 -> 414/570 (69.5% -> 72.6%), total real
45.5% -> 47.1%, matched 0%.

## Batch 31: core buckets 0x40c000/0x421000/0x43e000/0x443000 (2026-12-21)

20 not-implemented functions behaviour-read (evidence
docs/ghidra-evidence/batch31-core.c; caller check via
census calls.tsv + ILT-thunk/E8 scan + PE pointer scan).

0x40c000 is wreck geometry, genuinely missing and now
implemented in src/projectile.c + src/render.c: kind 4
face shatter 0x40cd30 (step 2 over 0x17d faces) with
triangle subdivision 0x40c720 (squared edges in
[196,35344], midpoint recursion, cap 341 records,
centroid velocity normalised x(20,30,20), local verts
x1.3, retail centroid-y quirk kept), update 0x40cee0
(gravity, shrink 0.97, smoke every 128th fragment);
kind 5 vertex explode 0x40c470 (model copy, per-vert
rand vel (rand&0x1f)*0.15 / -(rand&0x3f)*0.15), update
0x40c680 (y<-10 gate, vel.y +0.981 while <96).
Fragments render as flat-shaded triangles (texture/
material unmodelled); synthetic test in test_core.

0x421000: placeholder model alloc 0x4210a0 and
sprite-pool model-space alloc 0x421200 (n*0xcc, type
999) credited; debug stats overlay 0x4213a0
(debug-flag gated, caller render) not credited;
rdtsc frame pacing 0x421ab0 credited vs fixed-step;
fatal shutdown 0x421cb0 credited.

0x43e000 is DirectInput joystick, reclassified
core -> input (ledger/classification-batch31.csv):
init 0x43eef0, poll 0x43ec90 (axes clamp +-250),
acquire 0x43ec40 / unacquire 0x43ec00 (wndproc
callers found by E8 scan) credited vs SDL
gamecontroller; force-feedback effect play 0x43e720
not implemented (force setting stored only).

0x443000: recursive child destroy 0x443280, body
destroy 0x443320, destroy-with-hero-explode 0x443430,
per-frame unit update 0x4435c0 (task walker,
integrate, hp<0 death, hero shake) credited;
0x443a90 inlined death-check copy dead (no thunk, no
call sites, no pointers), not credited.

Africa pilot unchanged (gate 436, shots 561, hits 29,
kills 24, hp 150). Ledger: 549 -> 566 partial (+17),
core 414/570 -> 427/565 (72.6% -> 75.6%; 5 moved to
input 10/24 = 41.7%), total real 47.1% -> 48.5%,
matched 0%.

## Batch 32: core buckets 0x47e000/0x420000/0x428000/0x433000 (2026-12-21)

17 not-implemented functions behaviour-read (evidence
docs/ghidra-evidence/batch32-core.c; caller check via
census calls.tsv + ILT-thunk scan + E8 scan + PE pointer
scan).

0x47e000 is asc reader helpers: skip space/comments
0x47e000, expect-or-fatal 0x47e0f0, string intern
0x47e4b0 (overflow fatal), get_token with include-stack
pop 0x47e700 — credited against asc_skip_space/
asc_expect/asc_get_string/asc_get_token (interning and
include stack unmodelled). Find-in-stream 0x47e670
(raw substring scan, consume/restore; sole caller
create error recovery) implemented as asc_find with
synthetic tests in test_parse; line state recomputed
(retail leaves it stale).

0x420000 is model alloc variants 0x420db0/0x420e50/
0x420f10/0x420fe0 (object-space bump alloc "Out of
object space.", LOD record replicated x4, radius
0x41fb30; flag 0x10 variants, 0x420f10 also forces
material bit2 double-sided per face) — credited
against ian_load_file/type model load; bit2 forcing
unmodelled (sky object creation not modelled).

0x428000: camera helpers 0x428a80/0x428ad0/0x428b60
dead (no thunk, no call sites, no pointers — batch 19
identification confirmed), editor 0x428c90 (sole caller
frame dispatch 0x43fd60, debug-gated) — none credited.

0x433000: stationary kind dispatch 0x4330f0 (attack
steering by kind, then clear throttle/pitch) credited
against stationary_attack; ancestor walk 0x4337a0
(parent chain to flag-0x10 body) credited against
slave_to master-target aim (flat hierarchy).
Aim alignment 0x4337e0 implemented in rotate_gun:
unscaled dot-error pitch/yaw inputs, aligned when both
within 0.01, target dead astern gets yaw 0.7.
Obstacle scan 0x433950 implemented as obstacle_scan
in src/move.c, wired into plane/alien attack engage:
probe ahead 2800x7, dot > 0.75, vertical-span overlap
(type bounds), aim y raised to obstacle top - 750
capped at dynamics ceiling, avoid substate 2.
Flat object list replaces retail grid; lateral
tolerance = obstacle radius (inference). Africa
pilot unchanged (gate 436, shots 561, hits 29,
kills 24, hp 150). Synthetic tests
in test_core (alien climbs over tall obstacle,
rotate_gun completes).

Ledger: 566 -> 579 partial (+13), core 427 -> 440/565
(75.6% -> 77.9%), total real 48.5% -> 49.7%,
matched 0%.

## Batch 33: core buckets 0x43c000/0x445000/0x453000/0x47a000 (2026-12-21)

16 not-implemented functions behaviour-read (evidence
docs/ghidra-evidence/batch33-core.c; caller check via
census calls.tsv + ILT-thunk/E8 scan + PE pointer scan).

Implemented: body collision 0x47a870 + box push-out
0x47a210 in src/move.c (other-side AABB push-out along
least axis, velocity -0.5x penetration, downward push
halves horizontal velocity, flying terrain-corner lift
vel.y = 0.1 - 0.25xpen, impulse > 20 damage from the
0x4b8e60 difficulty table x -25/-10; world AABB single
box capped 500 half-extent replaces basis-transformed
authored DEAF hierarchy boxes, hero shake/sound
unmodelled); cannon recoil 0x43c730 in fire_at (anim
node timer 1.0, tz pulled to rest-30, stepper recovers
over 20 frames even without a clip; amount inference);
create-page preview craft 0x453610 + destroy 0x453480
in src/menu.c, reclassified core -> menu/ui
(ledger/classification-batch33.csv): 0x4c116c craft
table names/base angles/y-rate 0.04, destroy/recreate
on craft change, slot-1 mirror for same craft, destroy
on leaving page; preview body spawn/draw and numpad
offset nudges unmodelled.  Craft row names now from the
retail table (bug/lance/advanced_1/...), replacing the
batch-22 registry guess.

Credited equivalents: nearest side/group object
0x43c880 (w_closest vector resolve), nearest idle
usable/refuel pad 0x43c9d0 (refuel_order scan),
hierarchy object alloc 0x445a10 (vm_create_object),
nearest type/side match 0x445ef0 (HUD arrow pick;
behind-offset/type filter unmodelled), nextdestroy
morph stage advance 0x47af20 (projectile morph +
damageall).  Not credited: child detach 0x43cac0
(PlaneEngine detach arm; flat hierarchy has no parent
link to detach), side HP totals 0x47a150 (sole caller
debug overlay 0x4213a0).  Dead (ILT thunk only, no call
sites, no pointers): 0x445470 sprite/light spawn,
0x445ca0 nearest-attacker scan, 0x453540 preview spawn
copy, 0x4535c0 preview tail wrapper — both inlined in
0x453610.

Africa pilot changed by body collision (alien rams the
hero laser gun and is pushed up repeatedly): gate
436 -> 472, shots 561 -> 629, hits 29, kills 24, hero
hp 150 unchanged.  Render shadow check moved to frame
240 (collision moved the in-frame tranheli caster by
600).  Synthetic tests in test_core (push-out/damage/
same-side gate/recoil) and test_menu (preview).

Ledger: 579 -> 589 partial (+10), core 440/565 ->
448/563 (77.9% -> 79.6%; 2 moved to menu/ui 53/104 =
51.0%), total real 49.7% -> 50.5%, matched 0%.

## Batch 34: core buckets 0x490000/0x491000/0x407000/0x413000 (2026-12-21)

14 not-implemented functions behaviour-read (evidence
docs/ghidra-evidence/batch34-core.c + batch34-ctx.c;
caller check via census calls.tsv + ILT-thunk/E8 scan +
PE pointer scan).

Implemented: death state machine. Retail type+0x66 is
the death word: flameout N (0x404ed0) sets the low-14
counter, sinkout1 (0x404e90) sets 0x4708 (fall with
smoke; the duplicate sinkout1 handler 0x404eb0 = 0x8708
fall without smoke is unreachable by first match).
On hp < 0 the unit update (0x4435c0) calls the death
install 0x491850, which replaces the task with the
sink handler 0x491410 (counter = flameout frames,
grey smoke sprite 0x444930 size radius*0.36, velocity
damped 0.9, cleanup on counter expiry or wide ground
within 300) or the fall handler 0x491510 (counter
420, fall velocity 0.09 +0.025/frame capped 20,
random spin rates (rand-16384)*5e-7 clamped +-0.004
and (rand-16384)*1e-7, smoke sprite size 90 life 14
while above ground). Cleanup is hp = -999999:
explosion + destroy, group counts decrement only
then. Ours now parses flameout/sinkout1 into
VmType death_mode/death_frames and runs the same
state (start_dying/vm_dying_step in src/move.c);
dying objects are skipped by task/integrate/operate/
projectile collision and target acquisition, still
count for number_of. Unmodelled: fall random-velocity
sprite, hero death arm (unchanged), spin axis
assignment inference. The unconditional fall install
0x491ad0 is covered by the same fall arm; its retail
callers are caller-less baddie-pool wrappers
0x4414a0/0x441510 (thunk + no E8/pointer callers).

Also implemented: nearest group/subgroup member
0x4909b0 (attack/shoot group argument now picks the
member nearest a point 1000 ahead instead of the
first created; basis column read as forward axis,
inference).

Credited equivalents: closest-enemy/hero-fallback
body 0x490960 (closest_enemy), task advance helper
0x490b90 and task walker 0x490c10 (step_task_list;
walker was uncredited), group name->index 0x407ca0
(string-group model, fatal-on-missing unmodelled),
type name->record 0x407d40 (vm_types_find),
recursive hierarchy instantiate 0x407dd0
(vm_create_object, flat hierarchy), vector length
0x413940 (vlen), rigid inverse 0x413d70 (dock attach;
transpose unmodelled). Not credited: basis-from-
forward/up 0x413b10 — callers are the dead camera
helpers, the editor, and a caller-less gap function.

Africa pilot changed by the death state (dying aliens
untargetable, group gate waits for cleanup): gate
472 -> 477, shots 629 -> 571, hits 29, kills 24,
hero hp 150 unchanged. Synthetic tests in test_core
(flameout sink + group count, sinkout1 fall, nearest
group member).

Ledger: 589 -> 602 partial (+13), core 448 -> 461/563
(79.6% -> 81.9%), total real 50.5% -> 51.6%,
matched 0%.

## Batch 35: core buckets 0x444000/0x479000/0x42f000/0x430000 (2026-12-21)

12 not-implemented functions behaviour-read (evidence
docs/ghidra-evidence/batch35-core.c; caller check via
census calls.tsv + ILT-thunk/E8 scan + PE pointer scan;
objdump reads for dropped register arguments in
take_to/SMART/slot lookup). 11 implemented/credited,
1 dead not credited.

Implemented: take_to carry 0x00444710 — the pod body
follows the rope end (retail global vec, inference),
sway inputs yaw sin(frame*0.01) / pitch +-0.1 by
forward alignment, release within 250 horizontal of
the destination or when the rope goes idle (velocity
from the rope-end XZ, inputs zeroed), then rope state
2 -> 3 and the task completes; rope idle at entry
blocks, as retail.  Death smoke 0x00444930 — size type
radius*0.36, sized grey sprite (life 14, 0x80787878)
every fourth frame, default sprite spawn otherwise
(type-table size inference).  Nearest live projectile
0x004792c0 — 40-record pool scan, lifetime nonzero,
squared distance under 1e8; its object-update body
states 10-12 consumer is unmodelled.  SMART multi-fire
0x00479690 — weapon 18 SATLASER2 spawned 500 above
every enemy body, direction (0,1,0) down; retail scans
the 32 player slots with faction-short compare, ours
scans the object list capped at 32 spawns (named
deviation), wired into player main fire replacing the
batch-27 glow approximation.  Closest-enemy grid
search 0x00479fd0 bounds in closest_enemy — 7x7 cells
of 2800, invulnerable skipped, squared distance under
1e8, hero fallback 0x00490960 kept.  Vertical settle
0x0042fba0 — helicopter throttle nudge by height error
over max_altitude, settles within 5; other kinds zero
throttle and integrate a damped vertical velocity
(task +0x60 state) toward the target height, settling
at scaled error within 0.02; land wired.  Break-off
steer 0x0042fd30 — horizontal factor
dist/(max_vel*50), arrival under 1000, plane/vtol roll
from bank, helicopter pitch is the factor, throttle
floor min_vel/max_vel; attack break-off wiring.
Horizontal steer 0x0042ff60 — factor
dist/(max_vel*60), per-kind throttle/pitch/yaw shaping
(alien reverse under quarter speed facing away, vtol
-0.1 factor, helicopter pitch gates at half speed /
0.9 alignment), arrival 50 (helicopter/vtol 100),
min-vel throttle floor; land wired, refuel consumer
still simplified.  Altitude hold 0x00430790 —
lookahead ground (radius*10 ahead, object tops),
helicopter throttle toward mid height, other kinds
pitch by height ratio (0 at requested height) with
forward.y levelling outside the band; retail task
+0x40 pitch-override counter unmodelled; attack
break-off and defend wiring replace the batch-13
simplified hold.  World AABB 0x00430a80 — basis-
transform both type bound corners, component min/max;
obstacle-scan vertical span wired.  Slot lookup
0x00430be0 — player-slot index of a body (first 31),
ours by creation order vs retail allocation slots.
Sign flips on yaw/roll/pitch writes are our basis
convention (right = forward x up is the negated retail
right row).

Dead, not credited: cannon sprite emitter 0x00444ad0
(counter reload from cannon record, sized sprite at
cannon world position) — ILT thunk at 0x0040218f with
zero E8 callers and no pointer-table entries.

Africa pilot: gate 477, hits 29, kills 24, hero hp 150
unchanged; shots 571 -> 623 (break-off/altitude/
obstacle-span wiring keeps aliens in the turret's
engagement longer).  Synthetic tests in test_core
(steer/settle/altitude/AABB/slot/nearest/SMART/
take_to/land/closest-grid); the alien-attack test now
kills its hero outright.

Ledger: 602 -> 613 partial (+11), core 461 -> 472/563
(81.9% -> 83.8%), total real 51.6% -> 52.6%,
matched 0%.

## Batch 36: core buckets 0x435000/0x471000/0x47f000/0x481000 (2026-12-21)

12 not-implemented functions behaviour-read (evidence
docs/ghidra-evidence/batch36-core.c + batch36-ctx.c;
caller check via census calls.tsv + ILT/E8 scan + PE
pointer scan). 11 implemented/credited, 1 dead.

Implemented: ground avoidance 0x004351e0 — ground kinds
skip; velocity projection probed at t=0,15,30,45,60
against ground-with-objects height, trigger when ground
<= projected y or ground - min_altitude < projected y;
helicopter throttle -= ((pos_y - (lowest_ground -
radius*10)) / max_altitude) * -0.05 with pitch clamped
[0,1]; other kinds pitch_in = normalised velocity y
(dot argument dropped, sign inference) and pitch
override (task +0x40) set to 15. Altitude hold now
decrements the override instead of writing pitch.
Trail emitters: single 0x00435440 (20 nodes shift,
colour fade 0xdc/256 per channel, head size 7, caller
colour white inference) and twin bigship 0x004355a0
(2x10 nodes generated behind, spacing speed capped 45
x2.2, head size ~80, grey randomised head; lateral
shape inference); node colour/size stored and rendered.
Human player-slot scans 0x00471210 (next round-robin),
0x00471280 (current-or-next), 0x00471360 (count; mode
900 all-alive variant unmodelled) over hero objects,
wired into "at generation point RAND" (vector case 11:
centre next human when count != 1, radius 7000 random
direction, XZ clamped [27000,331400], y = ground-700);
the authored generation-points list form is now a
separate vector kind. Parser helpers: get_float
0x0047f9e0 incl. "rand % N" (rand_u16 / N, LCG source;
no shipped numeric use), get_vec3 0x0047f830,
get_colour 0x0047f040 (three get_ints packed RRGGBB).

Credited equivalents: netbaddie registry apply
0x004812f0 (spawn_baddie weapon/rate/secondary apply;
flag bit unmodelled), kind-counter increment 0x00481c60
(number_of_kind live count vs retail maintained
counters). Dead, not credited: 0x00481f00 (type field
copy + ftol arms) — ILT thunk 0x004013a2, zero E8
callers, no pointer entries.

Africa pilot: gate 477, hits 29, kills 24, hero hp 150
unchanged; shots 623 -> 611 (evidenced avoidance probe
replaces the batch-13 clearance shape, alien flight
changes). Synthetic tests in test_core (pitch override,
trail fade, generation RAND) and test_parse
(get_float/vec3/colour).

Ledger: 613 -> 624 partial (+11), core 472 -> 483/563
(83.8% -> 85.8%), total real 52.6% -> 53.5%, matched 0%.

## Batch 37: core buckets 0x488000/0x405000/0x42a000/0x42c000/0x42d000/0x434000/0x436000 (2026-12-21)

15 not-implemented functions behaviour-read (evidence
docs/ghidra-evidence/batch37-core.c + batch37-ctx.c;
caller check via census calls.tsv + ILT/E8 scan + PE
pointer scan). 13 implemented/credited, 2 dead.

Implemented: cutland 0x00405950 / waterfill 0x00405d10
— five get_float args x1 y1 x2 y2 level; retail sorts
both pairs and warns outside 0..359100, then derives a
square tile range from x alone, t = (int)(x/2800) >> 1
on both axes (y bounds-checked only, quirk kept); each
tile tests its 5x5 height samples against level:
cutland sets bit 0x10 when all samples >= level,
waterfill sets bit 0x20 when any sample > level, else
clears.  Signatures in the .odl table corrected to
five numbers; applied after land load in command
order; neither keyword occurs in shipped data.
Player-body state broadcast 0x0042a030 — pending
2..11 maps to body states 2/1/4/5/7/98(cockpit
camera)/11/10/12/99(state 13), applied to player
bodies not in state 14/3/8 with spin 0.025 (0.02 for
state 13, previous state saved); the 8/9/10/11
options-flag gate is unmodelled, switch_hero wiring
is inference.  Terrain vertex-normal table builder
0x0042de60 — normalised sum of adjacent triangle
normals, per-triangle (-700*dh_x, -490000, 700*dh_z);
now built at land load and used by the terrain
renderer (y negated into orientation space),
replacing the gradient inference.  Ground
obstacle-detour steer 0x004343e0 + grid walk
0x004340a0 — 17x17 obstacle-top grid (cell 200),
max-component ray march, neighbour-height edge walk
with at most 4 reversals stopping on a clear cell
>750 from centre, stored waypoint, arrival 750;
wired into move_to for ground kinds (retail callers
are ground attack/move_to/refuel; goto does not use
it — wiring it there moved the oceanic battleship
and was reverted).  Side propagation 0x00488600 —
fixed_to/dock copy the master's side short (body+200)
onto the attached subtree (flat-list approximation);
this changed the hierarchy-damage test fixture
(child now same-side as master, retail behaviour).

Credited equivalents: init wrapper 0x0042a3e0 and
init VM-walker run 0x004881e0 (level load/frame step),
turret yaw/pitch aim 0x0042c450/0x0042c7e0
(turret_aim; retail rates 0.2/0.05 noted, ours
inference), gravity-kind integrate arm 0x00436460
(generic velocity update), procedure-instance name
lookup 0x00488240 (cond/VM name resolution).

Dead, not credited: hex integer parser 0x0042dd00 and
ground clamp 0x00436660 — ILT thunks 0x004021a3 /
0x004014ce with zero E8 callers and no pointer-table
entries.

Africa pilot unchanged: gate 477, shots 611, hits 29,
kills 24, hero hp 150.  CTest 14/14 gcc; clang and
ASan/UBSan non-SDL 11/11.  Synthetic tests in
test_core (normals, tile marking, broadcast, side
propagation, detour).

Ledger: 624 -> 637 partial (+13), core 483 -> 496/563
(85.8% -> 88.1%), total real 53.5% -> 54.6%,
matched 0%.  Remaining core 67: proven dead/editor
buckets 0x429000 (5) / 0x428000 (4) / 0x43b000 (4),
then fifteen 2-function buckets and 27 singles.

## Batch 38: core buckets 0x441000/0x445000/0x447000/0x449000/0x453000/0x465000/0x470000/0x476000 (2026-12-21)

16 not-implemented functions behaviour-read (evidence
docs/ghidra-evidence/batch38-core.c; caller check via
ILT-thunk/E8 scan + PE pointer scan). 9 implemented/
credited, 7 dead.  One reclassification core -> menu/ui
(ledger/classification-batch38.csv, applied 1 skipped 0).

Implemented: difficulty select 0x004493e0 —
non-campaign mode forces index 1, campaign hard flag
or force-hard config forces 2, else menu difficulty;
factor table 0x004b8e60 {1.35, 1.1, 1.0} now scales
PlaneEngine thresholds (factor*450 flameout,
factor*490 smoke; previously unscaled) and the menu
difficulty option is wired into the VM at level start
(mode/flags per level not tracked, inference).
Per-player phasemessage 0x00465bb0 — second message
slot (0x004d73f8) for the other player, id 1..0x70,
stored and aged/revealed like slot 1, not rendered
locally; retail presentation-flag gate unmodelled.

Credited equivalents: model vertex/triangle arena
copy 0x004478a0 (ian load, Out of object space);
level object/message slot reset 0x00449550;
initplayerstructs/initnetbaddies reset 0x00470da0,
newnetgame 0x00470e80 (session reset + local player
registration, no DirectPlay), net identity/keepalive
broadcast + craft-type apply 0x00476540 (roster send;
DirectPlay packet unmodelled), startup playerstruct/
font init 0x00476c70.  Menu page 15 loading fade +
initgame dispatch 0x004651b0 credited as menu
transition equivalent and reclassified to menu/ui
(thunk pointer in dispatch table 0x004c1c80).

Dead, not credited (ILT thunk only, zero E8 callers,
no aligned pointer entries; 0x00441280/0x004651b0
pointer hits checked — unaligned false positives /
dispatch table respectively): 0x00441280 body-field
init, 0x00441ff0 sprite spawn pair, 0x00445470,
0x00445ca0, 0x004475a0 legacy land loader,
0x00453540, 0x004535c0 (last five re-proven).

Africa pilot unchanged: gate 477, shots 611, hits 29,
kills 24, hero hp 150.  CTest 14/14 gcc; clang and
ASan/UBSan non-SDL 11/11 (one slot-2 leak found by
ASan and fixed).  Synthetic tests in test_core
(difficulty select/factor) and test_present (slot 2).

Ledger: 637 -> 646 partial (+9), core 496/563 ->
504/562 (88.1% -> 89.7%; 1 moved to menu/ui 54/105 =
51.4%), total real 54.6% -> 55.4%, matched 0%.
Remaining core 58: proven dead/editor 20 (0x429000
5, 0x428000/0x43b000 4 each, 0x441000/0x445000/
0x453000 2 each, 0x4475a0), live 2-function buckets
0x480000/0x492000/0x494000/0x495000/0x499000, then
28 singles.

## Batch 39: core buckets 0x480000/0x492000/0x494000/0x495000/0x499000 + first singles (2026-12-21)

16 not-implemented functions behaviour-read (evidence
docs/ghidra-evidence/batch39-core.c + batch39-ctx.c;
caller check via ILT-thunk/E8 scan + PE pointer scan;
objdump resolved the texture-flag expect order).
Singles taken in address order: 0x0040209f,
0x00406580, 0x00413b10, 0x0041fc90, 0x004213a0,
0x00425ed0.  15 implemented/credited, 1 not
credited.  One reclassification core -> audio
(ledger/classification-batch39.csv, applied 1
skipped 0).

Implemented: texture flag word 0x00480520 — defaults
flags 0x20 (mipmap) / level 0x80; transparent 8,
alphabright (clear 5, set 2), alphainv (clear 3,
set 4), alpha (clear 6, set 1), uncompressable
level 0, low level 0xff, high level 2, agponly
0x10, mipmap 0x20, nomipmap clears 0x20; stored on
the type (name copied, not interned).  Polyline
0x00406580 — point + two colours (default
0x80808080) stored on the type; not in shipped
data, line rendering unmodelled.  Closest-attacker
scan 0x00494490 (alive, team_gate 0x400, not
0x100, other side, range gate) wired into move_to
and stationary_attack acquire (the old test prey
now carries the attacking flag, as retail requires);
closest-usable scan 0x00494610 (0x200, not 0x100).
Power-up generate 0x00495120 — bare kind 10
resolves rand % 8, kind colour table on the body,
waypoint placed on the power-up (mirror gate
0x004d59b4 unmodelled); waypoint retarget
0x00495da0 on collect/expire/ClearWaypoint
(nearest hp > 1 same-subgroup body; ClearWaypoint
gate 0x00430be0 unmodelled).  Debug stats overlay
0x004213a0 — vm_debug_stats counter lines drawn in
the HUD, F7 toggle (key ours; render/network
sections unmodelled).

Credited equivalents: parse-error reporter
0x00480ac0 (asc_error; fatal dialog/include level
unmodelled), task compile dispatch 0x00492200 and
battlescape task node alloc 0x00492b90, weapon
table load patch 0x00499520 + name lookup
0x004995e0 (batch-6 code, previously uncredited),
model struct init/radius 0x0041fc90 (ian load),
quit-once 0x00425ed0 (SDL_QUIT/menu exit), speech
play 0x0040209f (40-frame same-name dedupe, -5 dB;
reclassified to audio).

Not credited: basis-from-forward/up 0x00413b10 —
callers are the editor cluster 0x428000 and a
caller-less gap function at 0x444aab (between
0x444930 size 279 and dead 0x444ad0).

Africa pilot unchanged: gate 477, shots 611, hits
29, kills 24, hero hp 150.  CTest 14/14 gcc; clang
and ASan/UBSan non-SDL 11/11 (sysroot vorbis header
warnings pre-existing).  Synthetic tests in
test_core (texture flags, polyline, scans, power-up
colour/waypoint/retarget, debug stats).

Ledger: 646 -> 661 partial (+15), core 504/562 ->
518/561 (89.7% -> 92.3%; 1 moved to audio 23/32 =
71.9%), total real 55.4% -> 56.7%, matched 0%.
Remaining core 43: proven dead/editor 21 (previous
20 + 0x413b10), then 22 live singles.

## Batch 40: last live core singles (2026-12-21)

16 singles behaviour-read (evidence
docs/ghidra-evidence/batch40-core.c + batch40-ctx.c;
caller check via census calls.tsv + ILT-thunk/E8 scan +
PE pointer scan).  12 implemented/credited, 3 dead,
1 editor-only.  One reclassification core -> menu/ui
(ledger/classification-batch40.csv, applied 1
skipped 0).  After this batch every live core function
is accounted for.

Implemented: timed-mode countdown 0x0045de90 —
limit minutes (create-page table 0x004c2ec8, armed
from the menu for bodycount/defence/teamplay),
remaining formatted h:mm:ss with zero fields dropped,
"time low" speech crossing below 60/30/10/5 s,
"time out" + expiry at zero; retail measures rdtsc
wall time and gates on the timed-mode flags, ours
counts 30 fps frames (named deviation).  Menu text
hover highlight 0x0044ed40 — 17 menu-page callers,
the 25 px row under mouse_y - 240 takes the highlight
colour bytes, fade gate DAT_004d74bc; ours moves the
selection (menu_hover, SDL mouse motion wired),
reclassified to menu/ui.  Side hitpoint totals
0x0047a150 — alive typed bodies summed per side into
the debug overlay human/alien hitpoints lines (its
sole caller is the debug overlay 0x004213a0,
implemented batch 39, so the batch-33 debug-only
verdict no longer blocks credit).  Hero respawn point
0x004849d0 — next human slot (re-rolled off the
respawning player), random XZ direction normalised
x 7000, y = wide ground - 1100; respawn flow wiring
unmodelled.  PlaneEngine detach 0x0043cac0 — kind
other (12) below factor*450 clears fixed_to/docked
(world pos already on the body; retail reparent-
upward hierarchy unmodelled).  Netbaddie occupied-
slot delete (dostartnetbaddie/newbaddie arm) in the
PKT_SPAWN handler.

Credited equivalents: look-at basis builder
0x0042ba10 (camera/render basis), condition-pool
count reset 0x0043a810 (DAT_004d6f1c = 0 at mission
compile), levels.txt record scan 0x004400e0
(level/barlen/ODL/WDL/MDL/load_pic/scenario_text;
catalogue retains barlen + scenario_text),
dostartnetbaddie 0x00474ba0 + newbaddie 0x00475b60
(spawn_baddie; powerup broadcast and owner/task-table
arms unmodelled), body destroy helper 0x004829f0
(kind counters are live counts), lighting colour
byte-table conversion 0x0048a3c0 (env float colours
consumed directly; 8-entry table unmodelled).

Dead, not credited (no ILT thunk, zero E8 callers, no
aligned pointer entries): lead aim point 0x00432fb0,
basis shear 0x004468f0 (re-proved, batch 29),
battlescape selection order/ack helper 0x00459b80.
Editor-only, not credited: create+grid insert
0x00442bf0 (sole caller editor 0x00428c90, re-proved
batch 25 verdict).

Africa pilot unchanged: gate 477, shots 611, hits
29, kills 24, hero hp 150.  Synthetic tests in
test_core (debug hp totals, respawn radius, detach,
countdown format/warning/expiry) and test_menu
(hover, create minutes).

Ledger: 661 -> 673 partial (+12), core 518/561 ->
529/560 (92.3% -> 94.5%; 1 moved to menu/ui 55/106 =
51.9%), total real 56.7% -> 57.7%, matched 0%.
Remaining core 31, all proven dead/editor: editor
cluster 0x428c90 + basis-row setters + 0x442bf0 (5),
dead-chain basis builder 0x413b10, and 25 caller-less
dead functions.  No live core function remains
unaccounted.
