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
