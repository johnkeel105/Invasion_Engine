# Execution core — batch 4 findings and implementation

Evidence: Ghidra pseudocode (`docs/ghidra-evidence/vm.c` for this
batch's anchors, exported headless; disassembly spot-checked
against it), census TSVs, and shipped data. Inference is marked.
Pseudocode/disassembly is analysis evidence only; `src/` is
original clean-room C written from behaviour.

Batch 10: presentation keywords/mission-flow state and the
`do_procedure_until` definition-close parser fix are in
`docs/PRESENTATION.md`; `speech_ended` now reflects the
speech channel state.

## Conditions

Anchors verified:

| address | role | behaviour |
| --- | --- | --- |
| `0x0043a880` | compile | 1,615 bytes; parses a condition list from the tokeniser into a 0x4c-byte block. String evidence: `distance_between`, `closest_enemy`, `timer`, `number_of[_baddies\|_attackers\|_humans\|_allies]`, `clear`, `terminated`, `speech_ended`, `framecount`, `not destroyed`, `destroyed`, `no operate`, `is hero`, `in fire range`, errors `conditional operator expected`, `Expected A Condition:-`, `Proc %s not defined`, `Cant find object label (%s)` |
| `0x0043a830` | allocate | 51 bytes; returns the next block from a fixed pool at `0x004f2ea0`, stride 0x4c, cap 64, fatal `Too Many New_conditions`. Used for task-node break conditions |
| `0x0043bfe0` | evaluate | 53 bytes; walks a linked atom list (op at node+8, next at +0xc), calling the atom evaluator `0x0043ba90` (854 bytes) per atom. Result starts at 1; op 1 = AND, op 2 = OR, applied **left-to-right with no short-circuit** — every atom evaluates every check, so `rand` atoms advance the RNG even when the outcome is already decided |
| `0x0043ba90` | atom eval | world queries (flags, objects, counts, distance, …); not yet read in detail |

Callers confirm the model: `0x0043a880` from if/do/wait_until/
do_procedure_until compile paths and the three task compile
loops; `0x0043a830` only from task compile loops (break
conditions); `0x0043bfe0` from if/do/wait_until execute paths,
the procedure-instance walker, and the task walker.

Grammar is exactly the batch-3 condition grammar, plus three
forms absent from shipped data (`closest_enemy`, `is hero`,
`in fire range`) whose argument shapes are not yet evidenced —
our parser does not consume them and no shipped file uses them.
Flag indices in data run 0–31 (32-bit flag word). `framecount …
seconds` and `pause … seconds` are frames at 30 fps.

Our implementation (`src/cond.c`, `include/vm.h`): conditions
compile from the parser's recorded arguments into an atom list
joined by and/or; evaluation mirrors the retail order and
no-short-circuit rule against a `VmWorld` callback interface
(flags, proc terminated, destroyed/no-operate, number_of[_kind],
framecount, rand, timer, vel, speech_ended, positions,
waypoint, ground height, generation point, camera). The VM
supplies defaults from its own state; simulation-facing queries
(vel, ground height, speech, camera) are neutral placeholders,
named in code.

Reconciliation (`tests/test_cond.c`, CTest `cond_shipped_data`):
every condition in every shipped .mdl — wait_until,
do_procedure_until, if, break_task_if, do while/until —
**3,951 conditions, 4,042 atoms, all compile**, zero failures.
Atom census: flag 672, proc terminated 464, destroyed 614,
no operate 6, number_of 963, number_of_kind 235, framecount
321, rand 129, timer 18, vel 130, speech_ended 1, distance 489.
Synthetic evaluator tests cover every atom kind, mask/seconds
arithmetic, distance sides, and and/or chains.

## Instruction execution

Retail model, from the walker disassembly:

- One flat instruction array (stride 0x10, cap 2,000,
  `Too Many Instructions`), one global next-instruction index
  for the main stream, script-data arena cap `0x5cc9ef`.
- Main walker `0x00487fd0`: calls the current instruction's
  handler (state in record+0, handler at +4); while it returns
  3 (done), advance, reset the next instruction's state to 1,
  and call it **in the same frame**. A handler returning
  anything else (1 ready / 2 pause-counting) blocks the stream
  until next frame. Jumps work by handlers rewriting the global
  index (if/do) — the state reset on advance is what makes
  loop bodies re-execute.
- `pause` `0x00482f00`: state 1 arms the counter from its data
  and returns 2; state 2 decrements once per frame and returns
  3 only when the counter is already 0. `wait_until`
  `0x004852c0`: evaluates its 0x4c condition block each frame,
  done when true.
- Procedures: the definition compiles inline into the array.
  Executing the `procedure` instruction (`0x00486040`) copies
  the 0x64-byte definition {start, end, slot, name, loops,
  condition block, has-condition} into one of **5 instance
  slots** (array `0x005b407c`, stride 0x64; compile-time errors
  `Too many procs`, `Duplicate Proc name %s`, `Previous
  Procedure not complete`) and jumps the main stream past the
  body. Procedure names are reused after termination — data
  does this constantly (e.g. Africa's repeated `procedure
  "a1"` waves).
- The closing line sets the loop count: `end_procedure
  [terminate after N loops]` (`0x00486390`), default loops −1
  (forever); or `do_procedure_until <cond>` (`0x004862c0`),
  which also compiles an until-condition into the definition.
  `end_procedure "name"` inside a body is a command that
  terminates the named instance when executed.
- Instance walker `0x00488320` (called for each of the 5 slots
  by `0x00487fd0` after the main stream): steps the instance
  like the main stream; at body end, wraps to the start and
  decrements loops when positive, deactivating when the count
  reaches 0 (so `terminate after N loops` runs N passes;
  −1/0 loops forever); then evaluates the until-condition and
  deactivates if true.
- Tasks: nodes {handler +0, next +4, break-condition +8, …};
  the object carries the current node (+0x44) and a state byte
  (+0x50). Task walker `0x00490c10`: steps the current node,
  chaining same-frame while nodes return done; afterwards, if
  the current node's `break_task_if` condition holds, advances
  one node — break out of the current task command, not the
  whole task — and stops for the frame. (The rest of
  `0x00490c10` is damage/fire timing on the object, not task
  logic; not implemented.)
- `create` leaves the new object current; following
  `position`/`towards`/`armed_with`/… commands apply to it.

Our implementation (`src/mdl_vm.c`): the command tree compiles
to flat instructions with jump targets (if/do), procedure
definitions with spawn-on-encounter and 5 active slots (a sixth
spawn retires the oldest and is counted — retail overwrites a
slot; deviation named), task linked lists with break
conditions, and per-frame stepping of main stream, procedure
instances, then object tasks, with a per-frame instruction
budget guard (counted, never hit in tests). Implemented
semantics: pause, wait_until, if, do (while/until/forever/for
with the retail test-then-decrement counter, so `for 2 frames`
runs the body 3 times), procedure spawn/loops/until/terminate,
task attach (task/set_task/camera_task), break_task_if,
set/clear flag, kill, explode, settimer, set/clear waypoint,
switch_hero, label, generation_points, refuel_pads,
set_operate, set_inert/inert, mission_critical/uncritical,
reset_hitpoints, position, towards, armed_with,
secondary_armed_with, create/createstatic, .wdl placement.
Everything else dispatches to a named stub callback, counted by
keyword at run time; the default stub completes immediately.

## Create + object instantiation

- Type records: 0x98 bytes, cap 600 (`TOO MANY TYPES`), name at
  +0x0c, parent type at +0x38, defaults include float 100.0 at
  +0x54 (hitpoints, inferred) and 9.6 at +0x78; duplicate
  top-level type is fatal (`Type %s already exists`);
  child/sibling inherit selected fields from the enclosing type.
- Our registry (`src/object.c`) builds types from the parsed
  .odl tree, following `include` recursively (retail inlines
  textually; paths like `asc\misc\standard.odl` resolve against
  the app root), with child/sibling/<< hierarchy and the
  evidenced fields (name, group, subgroup, objfile+scale,
  schematic, shadow, operate, oncollision, dynamics,
  hitpoints, points, colour, position/forward). Remaining
  fields stay reachable through the borrowed definition command
  until their semantics are decompiled.
- Objects instantiate from .wdl placement (create, then
  label/operate/inert/setcolor apply to the most recent) and
  .mdl create subfields (label, position, forward, towards,
  armed/secondary, inert, mission_critical, attached_to,
  die_with, task). Lifecycle only: no rendering/physics.
  `number_of "group"` counts live objects by type
  group/subgroup or label (inference); `destroyed` is
  seen-and-all-destroyed (inference).

## Smoke test (tests/test_vm.c, CTest `vm_execution`)

Synthetic programs cover pause timing, wait_until, if/else,
do for/while/until, procedure loops, task attach/pause,
break_task_if advance, kill→destroyed, task forever.
All 41 shipped .mdl compile into VMs: 18,383 instructions,
783 procedures, zero failures.

Africa phase 0 (levels.txt: africa.odl + africa.wdl +
africa_action.mdl), 3,600 frames (2 min) against stub callbacks:

- Types: **322** registered, 6 includes followed, 0 missing,
  0 duplicate top-level names. `helicopter`: group human,
  hitpoints 150, objfile `pweapons\pcexport\comanche.ian`.
- Placement: 850 .wdl create commands → 850 objects, reconciled.
- Mission: 883 instructions, 41 procedures.
- Run: 3,776 instructions executed, 70 task nodes, 9 tasks
  spawned, 863 objects created (862 alive, 1 destroyed —
  the transport helicopter's task ends in `kill`).
- Main stream blocks at pc 34 on `wait_until number_of
  "aliens" = 0` (line 166), exactly where the script gates
  wave 2 on the player destroying wave 1: procedure `a1`
  spawned its 4 lfighters, terminated after 4 loops, and
  nothing in the stub world kills aliens, so the mission
  correctly waits there. 39 stub calls across 15 keywords
  (point=16, goto=3, patrol=4, camera=2, …), 0 budget
  overruns.

Builds: gcc and clang `-Wall -Wextra` clean; ASan/UBSan run
clean; CTest 3/3 including the unchanged batch-3 parse test
(72 files, 66,367 commands, 0 unknown).

## Ledger

193 partial / 1,821 not implemented / 0 matched retail
(was 184 / 1,830). New partial rows: condition compiler,
allocator, evaluator, atom evaluator, main walker,
procedure-instance walker, task walker, plus two handlers
whose semantics landed without a prior row. Existing handler
rows updated from argument-consumption to semantics notes
where batch 4 implemented them. Nothing is `matched retail`:
behaviour is evidenced and tested against data, not yet
diffed against the running retail game.

## Unknowns / batch 5 proposal

1. Task/AI handler semantics by data frequency (goto, patrol/
   point, attack, shoot, towards-in-task, stop, set_vel) —
   needs the object movement model (dynamics fields, velocity,
   arrival) and would unblock the Africa smoke past wave 1
   only with combat/damage too.
2. Condition atom evaluator `0x0043ba90` in detail: exact
   number_of_kind counting, destroyed/no-operate rules,
   distance side resolution, rand source, timer semantics,
   and the absent forms (`closest_enemy`, `is hero`,
   `in fire range`).
3. Create/object field semantics: dynamics parameters,
   objfile LOD/scale, texture flags, child/sibling transform
   composition, land/sky environment, .ian model loading.
4. Camera/hero commands (camera, camera_task, playercontrols)
   and phasestart/phasemessage/objective flow.
5. Main-walker prelude (`0x00487fd0` hero-field check) and the
   damage/fire tail of the task walker `0x00490c10`.
