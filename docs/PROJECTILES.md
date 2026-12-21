# Projectiles, weapons, collision (batch 6)

Clean-room behaviour notes from Ghidra evidence
(`docs/ghidra-evidence/projectiles.c` … `projectiles5.c` —
analysis only, never copied into `src/`). Implementation:
`src/projectile.c`, fire wiring in `src/move.c`, radius proxy
in `src/object.c`, low-health tail in `src/mdl_vm.c`.
Anything not directly read from the binary is marked
**inference**.

## Weapon table

Hardcoded at `0x004ce040`: 26 entries, stride 0x2c, name first.
Order: PLASMA BOLT 1, TRACER SHOT 1, ROCKET 1, GUIDED
MISSILE, BOMB 1, GREEN LASER, PLASMA BOLT 2, PLASMA BOLT 3,
ROCKET 2, PURPLE LASER, BLUE LASER, RED LASER, ENERGY 1,
GREEN ENERGY LASER, PLASMA BOLT 4, SPARK1, DESIGNATOR,
SATLASER, SATLASER2, FOAM, ENERGY 2, BIG SHELL, SUN,
SPARK2, SPARK3, SPARK4. Name → index is a linear strcmp
(`0x004995e0`, −1 when absent); `armed_with` stores the index.

At level load `0x00499520` patches each entry from the
matching `.odl` weapon type (fatal `weapon %s not found`):

| off | field | source |
| --- | --- | --- |
| +0x00 | name | hardcoded |
| +0x04 | type sub-index | short type+0x58 |
| +0x08 | ? | short type+0x5e |
| +0x0c | projectile speed | (int) dynamics record[2] (max vel) |
| +0x10 | collision size | 8.0 for every entry, not patched |
| +0x14 | lifetime frames | (int) dynamics record[3] (range) |
| +0x18 | damage | type+0x68 (hitpoints) |
| +0x1c | fire-angle cos | dynamics record[6] |
| +0x20 | behaviour fn | hardcoded (per frame) |
| +0x24 | hit fn | hardcoded (sparks/effects) |
| +0x28 | expire fn | hardcoded (sparks/explosion) |

So PURPLE LASER (weapons.odl): speed 360/frame, lifetime 50
frames, damage 12, max travel 18,000. (The static table
defaults carry speed/2 and lifetime×2 — stale tuning,
overwritten at load; the product is the same either way.)
BLUE LASER is the 400×35 = 14,000 case from batch 5.

Correction to batch 5: the range check in fire
(`0x00446070` main, `0x00446410` secondary) only runs for
weapon indices 12 and 20 — ENERGY 1 and ENERGY 2. Every
other weapon fires whenever cooldown and cannons allow;
attack steering is what keeps AI in range. Batch 13 dropped
our all-weapon range gate and implemented the per-kind
steering + aim helper (docs/CORE.md).

## Fire and spawn

Fire: cooldown counter (task +0xc main / +0x24 secondary,
reset from the armed rate +0x10/+0x18), cannon list required
(type+0x44 main / +0x4c secondary, `no cannons on %s`),
cannon index cycles per shot, spawn position is the cannon
offset transformed into body space (`0x00412860`), direction
is body forward — or, when an aim point is passed, the
normalised aim vector, and the spawned body's forward is
rewritten to it. Secondary fire decrements rounds (+0x20)
unless a cheat flag bit is set. `0x00473df0`, called beside
every spawn, is the DirectPlay shot message, not flight.

Spawn `0x0047bda0` takes a body from a 40-record pool
(stride 0xcc, carved from the body array by `0x00477880`
alongside a 48-record effects/spark pool; round-robin search
for lifetime 0, NULL when full) and fills it: type from the
table sub-index, position, orientation copied from the
shooter body, velocity = direction × speed (+0x90),
lifetime (+0xbc), damage in the hitpoints field (+0xb8),
target pointer (+0xb4), weapon index (+0xc0), owner task
(+0x6c), owner side short (+200, 0xffff when ownerless),
alive flag +0xca bit0 (plus 0x1080).

## Flight and collision

Per-frame update `0x00479380` (called from the frame
function `0x0043f7d0` alongside object update `0x0042a410`;
relative order **inference** in ours: objects, then
projectiles). For each live pool record, in this order:

1. Behaviour fn (table +0x20). The common shape
   (e.g. `0x00478580` lasers, `0x00477e60` plasma,
   `0x004790f0` guided): terrain height check — below ground
   sets lifetime 1 and snaps y to just above ground.
   Guided missile steers toward its target only after
   11 frames, velocity renormalised to table speed.
   Plasma also decays a field at +0x84 (not identified).
2. Lifetime −1; below 1 the record dies without moving and
   the expire fn (+0x28) runs (bomb/spark spawners:
   `0x00477b70`/`0x00477ca0`/`0x00477d80` spawn 6 SPARK3/4,
   satellite weapons call the splash spawners
   `0x00479510`/`0x00479750`; `0x00479690` is the SMART
   multi-fire, batch 35).
3. Position += velocity (once per frame, no drag/gravity
   in the common path).
4. Collision `0x0047b900`: spatial-grid neighbourhood
   (±1400 in x/z) plus a global list, per-body test
   `0x0047afa0`. On hit the record dies and the hit fn
   (+0x24, sparks) runs; otherwise it re-inserts into the
   grid.

Per-body test `0x0047afa0`, evidenced rules:

- Candidate ≠ projectile, flag 0x80 clear (pool/effect
  bodies), has a task/type, and **side short (+200) differs
  from the projectile's** — no friendly fire by side.
- Broad phase: |dx|,|dy|,|dz| each < type radius
  (type+0x94, from model bounds — **inference**; no `.odl`
  field sets it).
- Narrow phase: point-in-box against the model's sub-object
  boxes (count at model+0x68, boxes stride 0x100), expanded
  by the table size field (8.0).
- Invulnerable flag 0x100: hit registers, no damage.
- Damage: victim hitpoints −= projectile damage, with
  player-team rules around faction type+0x60 and a reflect
  flag 0x2000 (damage redirected to the shooter) — the
  single-player path is the plain subtraction. Death when
  hitpoints go **below 0**: explosion (`0x0047c780`),
  cleanup (`0x0042ecc0`), death callback body+0xac.
  A hierarchy tail also damages the parent/child body
  unless flag +0xcb bit5 — not implemented.

Our implementation mirrors the pool (40), lifetime order,
terrain behaviour, guided steering (turn limit
**inference**), side rule, and damage/death. Deviations,
named: swept segment-vs-sphere instead of point-in-box
(radius inferred from cannon extent, default 200 — a
360/frame laser would otherwise tunnel through the
~250-wide fighter box on most frames); aim at target centre
instead of body forward; no spark/explosion/splash
spawners, no reflect/team rules, no hierarchy damage.
The `VmFireFn` callback is now presentation-only.

## Task-walker damage tail, resolved

`0x00490c10` tail is **low-health speech**, not an
explosion: `0x0048b550` formats `m_%s`/`f_%s` (gender byte
body+0xa8 bit0) and plays it. Mechanism: while health ratio
(hp / type+0x68) < 0.25 the counter (object+0x2c) decrements
per frame; when it goes below 0 — suppressed while the
current node is the player-controls handler — ratio < 0.1
always speaks, ratio < 0.25 speaks on a random bit, counter
resets to 200 either way. Still unknown: the two gates
(global `0x005ccde8` bit0, body+0xcb bit1) and which speech
name the walker passes. Implemented as a counted event
gated to human/allied tasked objects (**inference** gate);
nothing is played.

## Test evidence (batch 6)

- Synthetic projectile tests: spawn → 10,000 units at
  360/frame → hit, 25→13 hp (damage 12); sidestepped victim
  missed by radius and the shot expired by lifetime;
  same-side target took no damage; 13→1 hp survives, next
  hit kills (death below 0), kill counted.
- Attack end-to-end with real projectiles (no damaging
  callback): fighter approaches from 25,000, 11 shots,
  3 hits, hero (25 hp) destroyed after 164 frames.
- Africa phase-0, 10,800 frames (6 min, was 3,600):
  instructions 10,976, task nodes 44,629, stub calls 14
  (unchanged set), objects 863 created / 862 alive / 1
  destroyed, main still blocked at pc 34
  `wait_until number_of "aliens" = 0`, **shots 0,
  projectiles 0, hero alive at 120 hp, 4 aliens alive**.
  Honest read: the gate is the player's job — the hero is a
  ground laser turret under `playercontrols` (stub) and the
  wave-1 lfighters only patrol; nothing in the script
  shoots. Projectiles cannot clear this gate until
  playercontrols (or an autopilot) exists. Nothing was
  tuned to fake it.
- gcc and clang `-Wall -Wextra` clean; ASan/UBSan clean;
  CTest 3/3.

## Unknowns / batch 7 proposal

1. `playercontrols` + hero weapon handling (the Africa gate
   is waiting on exactly this), camera commands, and the
   `slave_to` rack — first playable-scene path.
2. `.ian` model bounds for the real type+0x94 radius and
   sub-object boxes; cannon position transform.
3. Done batch 13 except FOAM hit/expire (unread) and the
   0x600 team gate (unmapped). See docs/CORE.md.
4. Done batch 13. See docs/CORE.md.
