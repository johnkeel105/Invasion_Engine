# Ghidra census — batch 2 (2026-12-21)

Function census and ledger for `incoming.exe` (973,824 bytes, SHA-256
`a7c87c2f…bcf3f3`, PE32, image base `0x400000`, entry RVA `0x9e2c0`).
Analysis ran on a copy at `data/ghidra-work/incoming.exe`; the retail
binary was never executed. All counts below are computed by
`tools/ledger_count.py` from `ledger/functions.csv`, which
`tools/build_ledger.py` builds from the Ghidra export in
`docs/ghidra-census/`. No percentage-ported is claimed: every row is
`not implemented`, and the candidate denominator still contains
unclassified and library mass.

## Tooling

- Ghidra 12.2 PUBLIC 20261016, official GitHub release
  `Ghidra_12.2_build`, zip SHA-256
  `2c2cd776db3c1f6a097ba418922378ac3649cadd5e844a6f5f088ae628a7be67`
  verified against the published digest before unpacking. Installed
  under `tools/ghidra/` (local tooling, never committed/shipped).
- OpenJDK 25.0.5.1 (apt `openjdk-25-jdk-headless`); Ghidra 12.2
  requires JDK 25, so the JDK 21 also installed is not used for it.
- JVM heap capped with `GHIDRA_HEADLESS_MAXMEM=1G` (tight-memory box).
- Auto-analysis took ~80 s; total headless run ~2 minutes.

Exact commands (from the project root):

```sh
JAVA_HOME=/usr/lib/jvm/java-25-openjdk-amd64 \
PATH=/usr/lib/jvm/java-25-openjdk-amd64/bin:$PATH \
GHIDRA_HEADLESS_MAXMEM=1G \
tools/ghidra/ghidra_12.2_PUBLIC/support/analyzeHeadless \
  data/ghidra-work/project incoming \
  -import data/ghidra-work/incoming.exe \
  -scriptPath tools \
  -preScript CreateDispatchFunctions.java \
  -postScript ExportCensus.java "$PWD/docs/ghidra-census"

python3 tools/build_ledger.py
python3 tools/ledger_count.py
```

Anchor pseudocode (analysis-only, never copied into `src/`) was
exported by reusing the project:

```sh
tools/ghidra/ghidra_12.2_PUBLIC/support/analyzeHeadless \
  data/ghidra-work/project incoming -process incoming.exe -noanalysis \
  -scriptPath tools -postScript DecompileEvidence.java \
  "$PWD/docs/ghidra-evidence/anchors.c" \
  0x0049e2c0 0x00424b20 0x00404930 0x00480c00 0x00489970 \
  0x0048ce20 0x00492200 0x0042ca00 0x00404f00
```

Export contents (`docs/ghidra-census/`): `functions.tsv` (2,014
functions: entry, name, size, calling convention, thunk/external
flags, symbol source, caller/callee/xref counts, signature),
`calls.tsv` (3,593 call edges), `refs.tsv` (70,302 references with
target symbol/string annotation), `strings.tsv` (1,603 defined
strings), `imports.tsv` (120 external symbols), `blocks.tsv`,
`classification-summary.json`, `headless.log`.

## Counts

| tier | functions |
| --- | ---: |
| hard-referenced | 1,097 |
| candidate (no caller, no xref to entry) | 69 |
| structural non-function (ILT/import thunks) | 848 |
| **total ledger rows** | **2,014** |

Real (non-thunk) functions: 1,166. The 120 import symbols are not
ledger rows — they are not code in the binary. Most direct calls go
through 5-byte ILT jump stubs at the start of `.text` (incremental
linking), which is why so many real functions show `callers=0` but
`xrefs_to_entry>=1` (the stub's jump) in their evidence.

| area | functions | function bytes |
| --- | ---: | ---: |
| core logic | 202 | 66,898 |
| rendering | 2 | 261 |
| input | 1 | 231 |
| sound | 1 | 580 |
| network | 3 | 585 |
| audio (CD music) | 5 | 603 |
| library (Function-ID named) | 18 | 1,795 |
| structural | 848 | 4,248 |
| unknown | 934 | 381,368 |

Function bodies total 456,569 bytes of the 695,464-byte `.text`; the
rest is jump tables, constant data in `.text`, alignment, and any
functions still uncreated. Area assignment is evidence-only (rules in
`tools/build_ledger.py` header); everything without evidence stays
`unknown`, including most of the CRT: only 18 functions got
Function-ID names, while 165 unknown functions (34,154 bytes) sit in
the `>=0x49c000` tail where the named CRT functions cluster. That tail
is inferred library mass, not classified as such without signatures.

Calling conventions are mostly `unknown` in the export (2,006 of
2,014); Ghidra did not infer them for this binary, so the ledger does
not claim any.

## Keyword dispatch tables — the parser anchors

The headline find: the `.mdl`/`.odl`/`.wdl` parsers are table-driven.
Four NULL-terminated `{const char *keyword; void *handler;}` tables
sit back to back in `.data`, handler values pointing at ILT stubs:

| table | entries | first → last keyword | lookup/dispatcher functions |
| --- | ---: | --- | --- |
| `0x004d0070` (.odl) | 44 | `objfile` → `setcolor` | `0x00404930` |
| `0x004d01e0` (.mdl procedure) | 84 | `drag_coeff` → `lockcamera` | `0x00480c00`, `0x00489970` |
| `0x004d0488` (.mdl task/AI) | 60 | `bepod` → `startwave` | `0x0048cc10`, `0x0048ce20`, `0x0048d5a0`, `0x00491be0`, `0x00492200` |
| `0x004d0670` (.wdl placement) | 5 | `create` → `setcolor` | `0x0042ca00` |

193 dispatch entries, 160 unique keywords, 193 unique handler
functions — every entry has its own handler, including keywords that
never appear in shipped data (`goto_level`, `kill_earth`, `createsky`,
`polyline`, `scale`, `waterfill`, `cutland`, `setcolor`, …) and the
short tokens batch 1 could not match as strings (`if`, `do`, `sky`,
`hud`). One entry (`<<`, in the .odl table) has a null handler.
Example chain: slot `0x004d0070` `"objfile"` → stub `0x00401e2e` →
handler `0x00404f00`. Full entry list with slot/stub/handler
addresses is in `classification-summary.json`
(`keyword_dispatch_entries`); each handler's ledger row carries
`keyword dispatch-table handler for: <keyword>` as evidence.

First census run missed 31 of these handlers entirely: reachable only
through the data table → ILT stub path, they had no call xref for
auto-analysis to follow (1,796 functions found). The
`CreateDispatchFunctions.java` pre-script creates functions at every
dispatch stub and jmp target before analysis; the recount is the
2,014 above, with all 193 handlers resolved. Other data-pointer-only
functions (callbacks, vtable-like tables) may still be missing from
the denominator the same way — the 69 candidate-tier functions and
the unaccounted `.text` bytes are where they would hide.

Dispatcher functions reference their table base directly (e.g.
`0x00404930` reads `0x004d0070`/`0x004d0074`/`0x004d0078`…), which is
the evidence for the lookup/dispatcher label. Three of the five
task-table lookups are themselves dispatch handlers (`task`
`0x0048cc10`, `do` `0x0048d5a0`, `if` `0x00491be0`) — the interpreter
re-dispatches through the same table, as expected for nested tasks.
Two further functions reference ≥3 keyword strings directly without
being dispatch handlers: `0x0042ce60` (`.odl` environment fields:
`ambiance`, `color`, `direct`, `draw_type`, `sunimage`, `texture`)
and `0x00485390` (camera handler, also the `camera` dispatch entry).

## Import-xref anchors

Direct callers of the era APIs (the only rendering/input/sound/
network/audio classification evidence used):

- rendering: `0x00426480` → `DDRAW!DirectDrawEnumerateA`,
  `0x00426520` → `DDRAW!DirectDrawCreate`
- input: `0x0043d000` → `DINPUT!DirectInputCreateA`
- sound: `0x0048bba0` → `DSOUND!DirectSoundCreate` (+ OLE32 COM init)
- network: `0x0049aa20`, `0x0049b100` → `DPLAYX` ordinals 2 and 4;
  `0x0049afc0` → ordinal 1. (`0x0049aa20` is candidate-tier: no caller
  or xref found yet.)
- audio: `0x00425f30`, `0x004260a0`, `0x00426180`, `0x004261c0`,
  `0x00426230` → `WIN32.dll!mciSendCommandA` (the GOG WINMM shim)

KERNEL32/USER32/GDI32/OLE32 callers are recorded in each row's
evidence but do not seed an area — too generic to prove anything.

## Names and modules

Only 26 ledger rows have a recovered name: the 18 Function-ID/CRT
names (`entry`, `__ftol`, `__alldiv`, `__aulldiv`, `__allmul`,
`__allshl`, `__allshr`, `__aullrem`, `_strchr`, `_strncmp`,
`_strncpy`, `__strcmpi`, `__exit`, `__amsg_exit`, `__fpmath`,
`__global_unwind2`, `__local_unwind2`, `__setdefaultprecision`) and
8 import thunks. Everything else is `FUN_<address>` until evidence
names it.

Module column is blank everywhere except `0x00424b20` = `d3dmain.c`,
the one function referencing the
`…\MyProjects\income\source\d3dmain.c` path string (also
`%s last compiled %s %s %s`). It is the WinMain-shaped function
(window class, message loop, 886 bytes); its pseudocode is in the
evidence export. No other module name is claimed.

## What remains unknown

- 934 functions (381,368 bytes) have no area evidence yet. Next
  seeding passes, in trust order: call-graph propagation from the 202
  core-logic and 12 import anchors (validated, not flood-filled),
  string-cluster naming (path/format xrefs are already in evidence
  strings), and Function-ID with a fuller MSVC CRT signature set for
  the `>=0x49c000` tail.
- 69 candidate-tier functions have no caller/xref; some may be dead
  code, callbacks reached through data pointers, or Ghidra
  over-splits. The dispatch-table lesson says check data references
  before calling any of them dead.
- Handler signatures: dispatch handlers take a parser-state pointer
  (e.g. `objfile` handler `0x00404f00` is `__fastcall` with one
  pointer argument in the evidence export), but the struct layout is
  batch-3 work, derived from handler bodies plus `.odl` field lists.
- Whether the two `.mdl` lookup functions per table are
  parse-time vs run-time variants is not yet determined; behaviour
  reading of `0x00480c00` vs `0x00489970` (both in the evidence
  export) is the next step before writing the clean C parsers.
