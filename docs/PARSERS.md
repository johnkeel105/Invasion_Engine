# Text parsers — batch 3 findings and implementation

Evidence: `docs/ghidra-evidence/anchors.c` (batch 2) and
`docs/ghidra-evidence/parsers.c` (batch 3, 15 more functions),
census TSVs in `docs/ghidra-census/`, and the shipped data itself.
Inference is marked as inference. Pseudocode is analysis evidence
only; `src/` is original clean-room C written from behaviour.

## Tokeniser (retail)

The whole file is loaded into a 106,496-byte (0x1a000) buffer,
NUL-terminated; a larger file is a fatal "parser buffer too small"
error. Parser state is global: cursor, line-start pointer, and a
1-based line counter, plus an include stack (below).

| address | role | behaviour |
| --- | --- | --- |
| `0x0047de80` | open/load | allocate buffer, load file, reset cursor/line |
| `0x0047df20` | close | free buffer |
| `0x0047df40` | reset | cursor back to buffer start, line 1 |
| `0x0047df70` | save/restore | nonzero arg saves cursor+line, zero restores |
| `0x0047ed20` | get_token | next bare token into caller buffer |
| `0x0047e530` | expect(word, consume) | prefix match, see below |
| `0x0047e230` | get_string | quoted string, interned |
| `0x00480200` | get_int | integer, `seconds` suffix ×30 |
| `0x0047f9e0` | get_float (inferred) | 1,085 bytes, not yet read |
| `0x00480ac0` | parse error | printf-style, with line/file context |
| `0x0047db80` | include push (inferred) | called after `include "path"` |
| `0x0047e4b0` | intern word (inferred) | group-name interning in .odl loader |

Rules, all directly from the helper bodies:

- Whitespace is space, tab, CR. LF increments the line counter and
  resets the line-start pointer. There is no other whitespace.
- `#` and `;` both comment to end of line, anywhere whitespace may
  appear (and they terminate a bare token).
- A bare token runs until whitespace, `#`, `;`, or NUL. Quotes are
  ordinary characters inside a bare token; `{`, `}`, `<<`, `<3`,
  `vel<2`, `number_of"x"=0` are all single tokens in data.
- `expect(word, consume)` skips space/comments, then `strncmp`
  prefix-matches — **no word-boundary check**. `expect("to")`
  matches `toxz`, `expect("alpha")` matches `alphainv`,
  `expect("hero")` matches `hero2`. Handler argument order in data
  (longest alternative first) exists because of this; our spec
  engine preserves the semantics and the tables order alternatives
  accordingly.
- `get_string` requires an opening `"`, reads to the closing `"`,
  errors on CR/LF ("expected closing quotes"). No escapes. The
  result is interned in a dedup string pool; an argument controls
  whether the pool pointer advances (permanent vs scratch string,
  inferred).
- `get_int` accepts `[0-9.-]` characters, stops at whitespace,
  `#`, `;`, or `%` (percent values), errors "Number Expected" on
  anything else, then optionally consumes a following `seconds`
  word and multiplies by 30 — time is frames at 30 fps.
- Include is textual: `get_token` at EOF pops an include frame
  (buffer/cursor/line, 16-byte frames) and continues in the parent
  file. Error string: "only %d nested includes".

## Dispatch model

Four `{const char *keyword; void *handler;}` tables, linear
`strcmp` scan, unknown keyword is a parse error naming the token
("unknown mission instruction %s", "Unknown Task %s",
"Unknown ODL Command (%s)", "Unknown Command" for .wdl):

| table | entries | dispatcher(s) |
| --- | ---: | --- |
| `0x004d0070` .odl type fields | 44 | `0x00404930` type body |
| `0x004d01e0` .mdl procedure | 84 | `0x00480c00`, `0x00489970` |
| `0x004d0488` .mdl task/AI | 60 | `0x0048cc10`, `0x0048ce20`, `0x0048d5a0`, `0x00491be0`, `0x00492200` |
| `0x004d0670` .wdl placement | 5 | `0x0042ca00` |

Sub-grammar lives inside handlers via `expect()`: `position` /
`forward` under .wdl `create`, the `create` subfields in .mdl
(`label`, `position`, `forward`, `armed_with`, `task`, …),
`dynamics` subfields and `cannons`/`pos` in .odl, sky/environment
fields (`0x0042ce60`, called from the `land` handler `0x00405500`).
Keywords absent from the tables (`end`, `else`, `forever`, `until`,
`while`, `for`, `{`, `}`, `<<`, condition vocabulary) are
terminators or condition grammar, not dispatch entries. One .odl
table keyword, `sinkout1`, appears twice with two handlers;
`<<` (pop one child/sibling level) is handled outside the table
and has no handler function.

## Parse-time vs run-time: the answer

Both .mdl procedure dispatchers are **compile-time**. There is no
separate interpreter loop over text:

- `0x00480c00` compiles the whole mission file at level load
  (called from the level loader `0x004401d0`, after .odl
  `0x00404380` and .wdl `0x0042ca00`). It zeroes mission state,
  then dispatches until EOF; "No HERO defined" if none was created.
- `0x00489970` compiles a nested block until one of a
  NUL-separated terminator keyword list (e.g. the `do` handler
  passes `while\0until\0forever\0for\0\0`), returning which
  terminator matched, or NULL at EOF. The `if` handler `0x00489280`
  and `do` handler `0x00489530` recurse through it.
- Handlers are **dual-mode**. Each compiled instruction is a record
  in a fixed array (stride 0x10 at `0x004f47c0`: state, handler
  pointer, data size, data pointer; cap 2,000 instructions,
  "Too Many Instructions", script-data arena cap `0x5cc9ef`).
  Mode 0 (compile): the handler reads its arguments from the
  tokeniser and emits its instruction record. Mode 1 (execute):
  the same function is called with the instruction and performs
  the action, setting state 3 when done. Evidence: `if`
  `0x00489280`, `do` `0x00489530`, `task` `0x0048cc10`, task `do`
  `0x0048d5a0`, task `if` `0x00491be0` all branch on the mode word.
- Task blocks compile to a linked list of instruction nodes
  (handler pointer at +0, next at +4, state byte at object+0x50 in
  the execute path) rather than the flat array; `0x0048ce20` is
  the task-list compile loop, `0x00492200` compiles one task
  command (used by task `if`), and after each task command an
  optional condition is compiled by `0x0043a880` (1,615 bytes;
  condition compiler, inferred) with `0x0043a830`/`0x0043bfe0`
  as its begin/evaluate pair (inferred).
- .odl and .wdl are load-time only: handlers build type records
  (0x98 bytes, cap 600 types) and placement objects directly.
  The .odl loader `0x00404380` top level is only `include` /
  `type`; a type body (`0x00404930`) dispatches fields until the
  next `type` (cursor saved/restored so the outer loop re-reads
  it), and `child`/`sibling` recurse into the type body. Because
  include is textual, a type body spans the include boundary —
  that is how `land`/`sky` blocks after an `include` in a level
  .odl get dispatched (inference, consistent with all evidence).
- A procedure block may run to EOF without `end_procedure`
  (observed in shipped data; `0x00489970` returning NULL).

## Grammar phrases (from data, validated by the test)

- Vector: `random`, `at generation point [RAND]`,
  `closest "x" to me`, `radial to "x" at N`, `N on ground N`, or
  `N N N`, each optionally `relative|local to|toxz
  ("name"|me|closest "name"|N N N|N on ground N)` or
  `relative tocam`.
- Forward: `N N N [up N N N]`.
- Condition: `flag N set|clear`, `proc "x" terminated`,
  `"x" [not] destroyed`, `"x" no operate`,
  `number_of "x" cmp N`, `number_of_baddies|attackers|humans|allies
  cmp N`, `framecount [<|>|& N cmp] N [seconds]`,
  `rand & N cmp N`, `timer cmp N`, `vel cmp N` (also `vel<2`),
  `speech_ended`, `distance_between A and B cmp N` where a side is
  `"name"`, `me`, `waypoint`, `closest "name" [to "name"]`, or a
  vector. Comparisons may attach to the number (`<3`, `=0`, `<=2`)
  and `number_of"x"=0` needs no spaces. Lists join with `and`/`or`.
- Blocks: `procedure "x" … end_procedure [terminate after N
  loops]`, `task … end`, `camera_task … end`, `set_task "x" … end`,
  `do … while|until <cond> | forever | for N frames`,
  `if <cond> { … } [else { … }]` or single-command form,
  `generation_points` + position list, `refuel_pads` + string
  list, `sky [model "x"] [numbers] flat/RGB/fog/…`,
  .odl `animate`/`animatemodel` part lists with `wait`/`end`
  markers, `dynamics "x"` + subfield lines, `cannons` + `pos`
  lines.

## Our implementation (batch 3)

`include/asc.h`, `src/asc_reader.c` (tokeniser), `src/asc_parse.c`
(command tree + argument-spec engine + dispatch loop),
`src/wdl.c`, `src/odl.c`, `src/mdl.c` (the four retail tables
mirrored entry-for-entry with retail handler addresses, plus
auxiliary sub-keyword tables). Module names are ours; only
`d3dmain.c` is evidenced as an original file name.

Each handler currently records its arguments into an `AscCommand`
tree (typed string/word/number/key=value args, children for
blocks and subfields, else-branch for `if`). That is the compile
side's argument consumption, validated against every shipped
file; game semantics (execute mode) are not yet implemented, so
ledger status is `partial`, never `matched retail`, for these
functions. Keywords absent from shipped data have stub specs
(guessed argument shapes, marked in the tables) and their
handlers stay `not implemented` in the ledger.

Deliberate deviations, all documented in code: plain
`asc_parse_odl` records `include` without inlining (each file
reconciles on its own; level loading inlines textually since
batch 59), so `land`/`sky` also parse at .odl top level;
strings are copied, not interned; no 106,496-byte file cap;
numbers parse via `strtod` rather than the retail float reader.

## Reconciliation (tests/test_parse.c, CTest `parse_shipped_data`)

Every shipped file under `data/extracted/app/asc`, tokeniser at
EOF afterwards, zero unknown keywords, zero errors:

| format | files | commands | arguments |
| --- | ---: | ---: | ---: |
| .mdl | 41 | 38,059 | 73,573 |
| .odl | 19 | 19,272 | 40,281 |
| .wdl | 12 | 9,036 | 28,763 |
| total | 72 | 66,367 | 142,617 |

Commands are recursive (blocks/subfields included). Clean build
with gcc and clang `-Wall -Wextra`, ASan/UBSan run clean.

## Unknowns / batch 4 proposal

Handler semantics in dependency order:

1. Condition compiler/evaluator (`0x0043a880`, `0x0043a830`,
   `0x0043bfe0`) — everything conditional depends on it.
2. Instruction execution core: who walks the instruction array /
   task lists, state transitions, `pause`/`wait_until` timing.
3. `create` + object instantiation from .odl type records
   (type record layout 0x98 bytes from `0x00404930` defaults).
4. .odl field semantics: dynamics subfields, objfile/LOD,
   texture flags, child/sibling hierarchy, land/sky environment.
5. Task/AI handlers by data frequency (goto, attack, shoot,
   towards, position, pause first).
6. Absent-keyword handlers (23) only when a semantics pass reaches
   them; their argument specs are unverified stubs until then.
7. Float reader `0x0047f9e0`, string interning, include stack —
   needed for exact retail error behaviour, not for parsing.

Batch 59: textual .odl includes wired.
`asc_parse_odl_with_includes` splices included
commands at the directive via the batch-46 stack
(cap 4 nested, missing/over-cap fails the parse),
at top level and inside type/child bodies (a type
body can span the boundary, as retail).  Inlined
include commands carry a second "inlined" word arg
so type loading does not follow them twice; level
loading resolves app-relative backslash paths
(app_root/<inc>, then app_root/asc/<inc>).  Plain
`asc_parse_odl` still records includes only, so
per-file reconciliation counts are unchanged.
Synthetic tests: nested splice order, body spanning,
missing fails, plain records.
