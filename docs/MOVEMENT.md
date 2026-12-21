# Movement, dynamics, terrain, combat (batch 5)

Clean-room behaviour notes from Ghidra evidence
(`docs/ghidra-evidence/movement.c`, `movement2.c`, `terrain.c`,
`object-update.c`, `dynamics-step.c`, `dynamics-kinds.c` —
analysis only, never copied into `src/`). Implementation:
`src/move.c`, `src/terrain.c`, dynamics parsing in
`src/object.c`, dispatch/integration in `src/mdl_vm.c`.
Anything not directly read from the binary is marked
**inference**.

## Coordinate model

- Position is three floats (retail body record +0x78/+0x7c/+0x80).
  **Y is negative-up**: ground heights are ≤ 0, aircraft fly at
  negative y (lfighter patrol points y −700…−2900), max altitude
  clamps y ≥ −max_altitude.
- Orientation is forward (+0x30..) and up vectors; up is authored
  `0 1 0` in data, i.e. orientation space is y-up even though
  position y is negative-up. Velocity (task object +0x5c..) is in
  position space, units per frame at 30 fps (script time:
  `seconds` × 30, batch 3).
- Control inputs live on the task object: throttle +0x3c,
  pitch/yaw/roll +0x68/+0x6c/+0x70, angular rates
  +0x30/+0x34/+0x38, current target +0x54, state byte +0x50
  (0 compile, 1 acquire, 2 engaged, 3 done), substate +0x51
  (patrol point index / attack retry counter).
- Body flags +0xca: bit0 alive, bit1 firing/in-range, bit8
  (0x100) invulnerable in damage. Current hitpoints body +0xb8,
  type max hitpoints type+0x68 (**inference**), cannon positions
  type+0x44, faction/side short type+0x60, radius type+0x94.

## Dynamics record

Built by the `.odl` `dynamics` handler `0x00406a70`: 13 kinds
(name table `0x004afa38`, field masks `0x004afa70`), 14-float
record at type+0x24, defaults `0x004079a0`. Unknown kind is
fatal in retail. Kind order and shipped-data frequency:

| # | kind | data | | # | kind | data |
|---|------|------|-|---|------|------|
| 0 | bigship | 34 | | 7 | gravity | 6 |
| 1 | tank | 29 | | 8 | vtol | 5 |
| 2 | hovercraft | 20 | | 9 | weapon | 27 |
| 3 | plane | 13 | | 10 | cow | 2 |
| 4 | helicopter | 15 | | 11 | net | 0 |
| 5 | gun | 32 | | 12 | other | 3 |
| 6 | alien | 80 | | | | |

Fields: [1] mass, [2] max vel (gun: max gun angle as cos),
[3] min vel / weapon range / gun min angle cos, [4] linear acc
(weapon: size), [5] angular drag, [6] linear drag (gun/weapon:
fire angle cos), [7] up thrust, [8] bank stability, [9] max
altitude (gun: max yaw rad), [10] min altitude (gun: min yaw),
[11..13] pitch/yaw/roll acc.

Load-time scaling (all implemented): drag fields stored as
`mass * 0.00133333 * value`; angular accs `value * 0.00277778`;
up thrust `(mass/max_vel) * value` except helicopter (raw);
bank stability raw for plane/helicopter/vtol, else `1 − value`;
percent values are fractions by the time the handler sees them
(`60%` → 0.6). Alien post-fix: if linear drag is 0 it becomes
`mass * 0.00066667`, then linear acc is **derived**,
`(linear_drag + 0.01) * max_vel`, overwriting any authored
`linear acc`. Spot check (lfighter): mass 115, max vel 80,
linear drag 0.06133, derived linear acc 5.707, bank 0.40.

Mission globals: `gravity` handler `0x00480e00` (Africa 2.2),
`drag_coeff` `0x00480e20` (Africa 0.01) — the latter also caps
every non-gun record's max vel at
`linear_acc / (linear_drag + drag_coeff)` (terminal velocity).
For the lfighter that cap is exactly 80, confirming the alien
derivation above.

## Steering and integration

Steering `0x0042f3a0` (called per frame by goto/patrol/
move_towards/attack steering after vector resolve
`0x0043a0e0`) writes the control inputs and returns distance to
target, 0 on arrival. Arrival thresholds: bigship/tank/
hovercraft 750, plane/alien/vtol/cow 1000, helicopter 500.
Throttle is `min(1, dist/(max_vel*30))` scaled by alignment
(forward·direction), negated when facing away at speed, with a
min-vel floor `(linear_drag+drag_coeff)*min_vel/linear_acc`.
On arrival pitch/yaw/roll inputs zero and throttle drops to
the floor (helicopter throttle untouched).

Per-frame object update `0x0042a410` runs the task walker
`0x00490c10`, then dynamics dispatch `0x00435930` by kind:
bigship `0x00438930`, tank `0x004380f0`, hovercraft
`0x00438b40`, plane `0x00437460`, helicopter `0x004366a0`, gun
`0x00439440`, alien `0x00437c20`, gravity `0x00436280`, vtol
`0x00436ce0`, cow inline in the dispatch, net integrates a
secondary velocity, weapon/other have no step.

Common integration shape (alien/plane/cow agree, implemented):

```
vel += forward * throttle * linear_acc
       - (linear_drag + drag_coeff) * vel
clamp |vel| to max_vel
pos += vel                      (once per frame)
rate += acc * input - (angular_drag + drag_coeff) * rate
clamp rate to ±0.2 rad/frame; rotate orientation
```

Altitude clamp y ∈ [−max_altitude, 0]; ground clamp keeps
objects out of the terrain (tank sits on it). Gravity applies
to gravity/weapon/cow kinds; plane has a stall/gravity term
and alien a lift term in retail — **simplified here**
(inference): flying kinds hold altitude through steering only.
Exact per-kind rotation coupling (bank-stability roll from yaw
rate, auto-level terms) is parameter-faithful but simplified;
no separation/collision between objects yet, so identical
patrols stack exactly (seen in the Africa smoke).

## Terrain

`land` handler `0x00405500` → loader `0x0042cb10`: height file
`0x0042d510`, tile file `0x0042d7c0`.

- Height `.bin`: raw 513×513 int16, 526,338 bytes, no header
  (all 7 shipped height files; a `.ppm` form exists in retail,
  height = −8×red — not implemented, no shipped level uses it).
- Tile `.bin`: raw 128×128 uint16, 32,768 bytes (all 7 shipped;
  low 3 bits texture index, bits 5–7 rotation/flip). A `.txt`
  hex form exists in retail, not implemented.
- Ground height `0x00476f50`: grid index `(x+offset)/700`,
  `(z+offset)/700` clamped 0..512, interpolated. The offset is
  the `.odl` sky `offset` value (145600 in africa/arctic/
  canaveral/moon, whose coordinates go negative; egypt/oceanic
  have none and all-positive coordinates). Verified: with the
  offset, Africa on-ground placements (hero, giraffes) sit at
  height 0; without it they clamp to the grid edge. Retail
  interpolates a triangle split; we use bilinear (**inference**,
  within one sample step).
- Paths in data are case-insensitive (`ASC\africa\city2tc.bin`);
  the loader retries lowercased.

## Task handlers implemented this batch

State machine per handler: compile (movement/combat handlers
require dynamics in retail), then per-frame execute until done.

- `goto` `0x0048cfd0` — steer to point/label, block until arrival.
- `patrol` `0x0048d320` — loop `point` list forever, advancing
  on arrival; points are collected into the patrol node at
  compile. `patrol_towards` `0x00494700` — one steering step,
  then done, keeping the point index.
- `move_towards` `0x00492520` — one steering step, done.
- `stop` `0x0048d240` — zero velocity and inputs (helicopter
  keeps angular rates in retail; mirrored).
- `set_vel` `0x0048f370` — velocity = forward × N instantly.
- `towards` `0x0048eae0` — face point/label (batch 4, kept).
- `land` `0x0048d0e0` — horizontal steer `0x0042ff60` to
  the point, then vertical settle `0x0042fba0` to its
  height (batch 35).
- `attack` `0x0048db50` — acquire target (label / `group "x"` /
  closest enemy), retry acquisition 10 frames then give up,
  steer at target (gun kind aims in place, turret `0x00432890`
  simplified), fire in range; on target death re-acquire when
  the argument was group/absent, else complete. Retail attack
  steering is per-kind (`0x00432300` bigship/tank/hover,
  `0x00431090` plane/vtol, `0x00431750` helicopter, `0x00431b40`
  alien/cow); the shared approach+fire shape is implemented.
- `shoot` `0x0048e040` — acquire, fire once, done (no target:
  done immediately).
- `defend` `0x00492c70` — guard labelled object: engage closest
  enemy within weapon range of it, else hold near home;
  completes when the defended object dies (steering
  `0x00433190` simplified).
- `hurt` `0x0048f5f0` — damage labelled object.
- `fire_main` `0x00493bb0` / `fire_secondary` `0x00493c50` —
  fire at current/labelled target through the fire callback.
- `wingman` `0x00492e80` — hold offset from leader
  (**inference** from argument shape; handler body not read).
- `take_to` `0x00491320` — carry `0x00444710` (batch 35):
  pod follows the rope end, releases within 250 of the
  destination, rope state 2 -> 3.
- Mission `gravity` / `drag_coeff` (above).

Side determination for closest-enemy is **inference** from data
vocabulary (aliens vs human/allies groups; retail compares the
faction short type+0x60).

## Damage and fire

Damage `0x0047ba30`: skipped when invulnerable (flag 0x100);
hitpoints −= amount; death when the result goes **below 0**
(strictly), via death callback/sequence (`0x0047c780` etc.).
Player slots 0..31 are exempt from that path in retail
(**inference**: handled elsewhere); not mirrored here.
`vm_damage_object` implements the evidenced part.

Fire `0x00446070`: cooldown-gated, needs cannon positions,
range check is the product of two weapon-table fields
(`0x004ce04c`, stride 0x2c) — matching the weapon dynamics
record: projectile speed (max vel) × flight frames (range),
e.g. PURPLE LASER 400×35 = 14000. Implemented as that product
from the armed weapon type. Projectile spawn/flight/damage
(`0x0047bda0`, `0x00473df0`) is **not decompiled yet**: firing
goes through the `VmFireFn` callback (default counts the shot;
tests install a damaging callback). Saying so plainly: nothing
in the shipped-data smoke can kill anything yet, which is why
the Africa wave gate still blocks.

Task-walker damage tail (`0x00490c10` after the break check):
gated on two flags whose meaning is unknown (global
`0x005ccde8` bit0, body +0xcb bit1); when health ratio < 0.25 a
counter decrements, and below 0.1 (or randomly below 0.25) it
calls `0x0048b550` (explode/die effect) and resets the counter
to 200. **Not implemented**: running it ungated would kill
damaged objects on a guess. Documented here as the next
combat unknown.

## Condition atoms (movement-relevant detail)

Atom evaluator `0x0043ba90`: distance atoms resolve both sides
via `0x0043a0e0` (cases include labelled object, hero, me,
closest, generation point, on-ground via ground height);
`number_of_kind` reads maintained counters (`0x005b4004[index]`,
index from compile — exact kind→counter mapping still
**inference** in our adapter); destroyed/no-operate read the
label record (kind 1 = counted group, else alive flag body
+0xca bit0 / operate pointer body +0xb0). `vel` now reads the
current object's real speed; on-ground vector phrases use real
terrain height; `"hero"` resolves to the hero object.

## Still stubs (named)

Task keywords still dispatched to the counted stub callback:
`playercontrols`, `player2controls`, `playercontrolswithrope`,
`slave_to`, `bepod`, `cam_focus`, `cam_pos`, `cam_goto`,
`cam_mode`, `cam_free`, `rotate_gun`, `roll`, `yaw`, `pitch`,
`throttle`, `power_up`, `dock`, `animate`, `play_speech`,
plus mission-level presentation keywords (`phasemessage`,
`hud`, `map_on`/`map_off`, `dosound`, `startwave`,
`mission_fail`, `alliedobjective`, `phasestart`, `playcdtrack`,
`critical_group`, …). In the Africa smoke the stub list is now:
alliedobjective=1, phasestart=1, phasemessage=2, playcdtrack=1,
critical_group=1, hud=1, camera=2, slave_to=3,
playercontrols=1, play_speech=1 (14 calls, was 39).

## Test evidence (batch 5)

- Synthetic: goto arrival in 252 frames over 20,000 units
  (travelled 19,019); patrol 3 points, 65,648 travelled in
  1,800 frames, points collected; attack approaches 25,000 →
  weapon range and kills a 25-hp hero in 151 frames, 3 shots
  via damaging fire callback; set_vel/stop/hurt verified.
- Terrain reconciliation: 7 height grids + 7 tile grids, 0
  other `.bin` sizes; Africa offset/ground spot checks pass.
- Africa smoke (3,600 frames): instructions 3,776 (unchanged),
  task nodes 70 → 15,829 (patrol/goto now run), stub calls
  39 → 14, 5 objects travelled >100 (max 50,720, transport
  helicopter goto chain), 4 lfighters patrolling (22,048 each,
  stacked — no separation yet), main still blocked at pc 34
  `wait_until number_of "aliens" = 0` line 166, correctly:
  nothing can shoot them until projectile damage lands.
  Objects 863 created / 862 alive / 1 destroyed, budget
  overruns 0.
