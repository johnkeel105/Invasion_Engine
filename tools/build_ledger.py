#!/usr/bin/env python3
"""Build ledger/functions.csv from the Ghidra census export.

Inputs (all produced by tools/ExportCensus.java or batch 1):
  docs/ghidra-census/functions.tsv / calls.tsv / refs.tsv / imports.tsv
  docs/inventory.json      (.mdl/.odl/.wdl keyword tokens)
  docs/incoming-exe.json   (PE inventory: image base, entry RVA)

Classification is evidence-only, per ledger/README.md:
  tier   structural non-function  = Ghidra thunk flag
         hard-referenced          = has a caller, an xref to its entry,
                                    or is the PE entry point
         candidate                = everything else Ghidra found
  area   structural               = thunks
         library/CRT              = Function-ID / known MSVC CRT name,
                                    or the PE entry (CRT startup)
         core logic               = references >= 3 distinct
                                    .mdl/.odl/.wdl keyword strings
                                    (directly or via a keyword pointer
                                    table), or references a mission-data
                                    path (.mdl/.odl/.wdl/levels.txt)
         rendering/input/audio/   = directly calls an import from
         network                    DDRAW/DINPUT/DSOUND+WIN32.dll
                                    (mciSendCommandA)/DPLAYX
                                    respectively
         unknown                  = no evidence above; left unknown
  module only d3dmain.c, only for the function referencing that
         source-path string. Never guessed otherwise.

Batch 8b classification merge (batch 9): ledger/classification-
proposal.csv (tools/classify_unknowns.py, docs/CLASSIFICATION.md)
proposes an area for every function the evidence rules above left
unknown, each row carrying its tier (status-anchor / direct-string /
crt-tail / interp / call-neighbour / flood-* / unclassified) and the
evidence for it. The proposal is applied only where the rules above
still say "unknown" — it never overrides a dispatch/import/library
anchor — and the tier + evidence are recorded in the row's evidence
column, so a propagated area is never indistinguishable from an
anchored one. Rows the proposal left "unknown" stay unknown, with
the unclassified note recorded. Area names were reconciled at merge
time: the old "library" anchor area is "library/CRT" and the old
DSOUND "sound" anchor folds into "audio", matching the proposal's
vocabulary (docs/CLASSIFICATION.md merged table).

Batch 15/19 addenda: ledger/classification-batch15.csv and
ledger/classification-batch19.csv identify functions the
batch-8b proposal left unknown, by direct behaviour reading
(batch 15: five biggest clusters; batch 19: all remaining
115, docs/UNKNOWN.md).  Applied in order after the batch-8b
proposal, only where area is still "unknown"; evidence
recorded per row.

External (import) functions are not rows: they are not code in the
retail binary. Their count is reported in the summary JSON.
"""
import csv
import json
import re
import struct
from collections import Counter, defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CENSUS = ROOT / "docs" / "ghidra-census"

# MSVC CRT / compiler-helper names Ghidra's Function ID analyzer applies.
# A function is only "library" if its recovered name is in this set (or
# matches the _CI*/__ftol math-helper patterns) — evidence, not shape.
CRT_NAMES = {
    "entry", "_mainCRTStartup", "_WinMainCRTStartup", "__tmainCRTStartup",
    "_CRT_INIT", "__CRT_INIT", "_cinit", "__cinit", "_initterm",
    "__initterm", "_exit", "_cexit", "__cexit", "_XcptFilter",
    "__XcptFilter", "_except_handler3", "__except_handler3",
    "__except_handler4", "_SEH_prolog", "__SEH_prolog", "__SEH_epilog",
    "__chkstk", "_chkstk", "__alloca_probe", "_alloca_probe",
    "__aulldiv", "__aullrem", "__alldiv", "__allrem", "__allmul",
    "__allshl", "__allshr", "__aullshr", "__lldiv", "__llrem",
    "__llmul", "__llshl", "__llshr", "__ulldiv", "__ullrem",
    "_ftol", "__ftol", "__ftol2", "_fltused", "__fltused",
    "_malloc", "_calloc", "_realloc", "_free", "_msize",
    "_memcpy", "_memmove", "_memset", "_memcmp", "_memchr",
    "_strcpy", "_strncpy", "_strcat", "_strncat", "_strcmp", "_strncmp",
    "_stricmp", "_strnicmp", "_strlen", "_strchr", "_strrchr", "_strstr",
    "_strtok", "_strdup", "_strlwr", "_strupr", "_strrev",
    "_sprintf", "_vsprintf", "_printf", "_fprintf", "_vprintf",
    "_snprintf", "_vsnprintf", "_sscanf", "_scanf", "_fscanf",
    "_fopen", "_fclose", "_fread", "_fwrite", "_fseek", "_ftell",
    "_fgets", "_fputs", "_fgetc", "_fputc", "_fflush", "_feof",
    "_remove", "_rename", "_tmpnam",
    "_atoi", "_atof", "_atol", "_strtol", "_strtod", "_strtoul",
    "_itoa", "_ltoa", "_ultoa", "_gcvt", "_ecvt", "_fcvt",
    "_rand", "_srand", "_abs", "_labs", "_div", "_ldiv",
    "_sin", "_cos", "_tan", "_asin", "_acos", "_atan", "_atan2",
    "_sqrt", "_pow", "_exp", "_log", "_log10", "_floor", "_ceil",
    "_fabs", "_fmod", "_modf", "_frexp", "_ldexp",
    "_qsort", "_bsearch", "_exit", "_abort", "_assert", "_wassert",
    "_isalpha", "_isdigit", "_isspace", "_isupper", "_islower",
    "_isalnum", "_ispunct", "_isprint", "_iscntrl", "_isxdigit",
    "_toupper", "_tolower", "_ctype", "__p__ctype", "__mb_cur_max",
    "_time", "_clock", "_localtime", "_gmtime", "_mktime", "_strftime",
    "_getenv", "_system", "_signal", "_raise",
    "__set_app_type", "__getmainargs", "__wgetmainargs",
    "_setmode", "_setmbcp", "__setmbcp", "_controlfp", "__control87",
    "__initp_misc_winsig", "__initp_misc_purevirt", "_purecall",
    "__purecall", "_amsg_exit", "__amsg_exit", "_NMSG_WRITE",
    "__NMSG_WRITE", "_FF_MSGBANNER", "_fcloseall", "_flushall",
    "__sbh_alloc_block", "__sbh_free_block", "__sbh_heap_init",
    "__heap_init", "__heap_term", "_heap_init", "_heap_term",
    "__ioinit", "_ioinit", "__ioterm", "_ioterm",
    "__lock", "_lock", "__unlock", "_unlock", "__mtinit", "_mtinit",
    "__threadid", "__tls_index", "_tls_index",
    "__fpclass", "_fpclass", "__isnan", "_isnan", "__finite",
    "__signbit", "_copysign", "_chgsign", "_scalb", "_nextafter",
    "__adjust_fdiv", "_adjust_fdiv", "__fdiv_msw", "__fdiv_r",
    "__rt_cdiv", "__rt_cdivr", "__fptrap", "__fptrap_pentium4",
    "__handle_qnan1", "__handle_qnan2",
    "_CIsin", "_CIcos", "_CItan", "_CIasin", "_CIacos", "_CIatan",
    "_CIatan2", "_CIsqrt", "_CIpow", "_CIexp", "_CIlog", "_CIlog10",
    "_CIfmod", "_CIsinh", "_CIcosh", "_CItanh",
}
CRT_PATTERNS = [re.compile(r"^_CI[a-z0-9]+$"), re.compile(r"^__ftol")]

IMPORT_AREA = {
    "DDRAW.DLL": "rendering",
    "DINPUT.DLL": "input",
    # DSOUND folds into "audio" (batch 9 merge reconciliation with
    # the classification proposal's area vocabulary).
    "DSOUND.DLL": "audio",
    "DPLAYX.DLL": "network",
    "WIN32.DLL": "audio",  # GOG WINMM shim; sole import mciSendCommandA
}

MISSION_PATH_RE = re.compile(r"(\.mdl|\.odl|\.wdl|levels\.txt)\b", re.I)
PATH_OR_FORMAT_RE = re.compile(r"(\\|\.(ppm|wav|ian|bin|ctl|cfg|txt)\b|%[0-9.*]*[sdfx])", re.I)


def read_tsv(name):
    with open(CENSUS / name, newline="") as f:
        return list(csv.DictReader(f, delimiter="\t"))


def is_library_name(name):
    if name in CRT_NAMES:
        return True
    return any(p.match(name) for p in CRT_PATTERNS)


def main():
    functions = read_tsv("functions.tsv")
    calls = read_tsv("calls.tsv")
    refs = read_tsv("refs.tsv")
    imports = read_tsv("imports.tsv")
    inventory = json.loads((ROOT / "docs" / "inventory.json").read_text())
    pe = json.loads((ROOT / "docs" / "incoming-exe.json").read_text())
    image_base = int(pe["image_base"], 16)
    entry_va = image_base + int(pe["entry_rva"], 16)

    keywords = {}  # token -> set of extensions
    for ext in (".mdl", ".odl", ".wdl"):
        for tok in inventory["keywords"][ext]["tokens"]:
            keywords.setdefault(tok.lower(), set()).add(ext)

    by_entry = {f["entry"]: f for f in functions}
    import_library = {}
    for imp in imports:
        import_library.setdefault(imp["name"], imp["library"])

    def resolve_import_name(callee_entry, callee_name=""):
        """Return (library, import_name) if callee is an import/thunk."""
        # Ghidra represents most imports as external symbols, not
        # functions: the call edge's callee name is the import name.
        if callee_name in import_library:
            return (import_library[callee_name], callee_name)
        f = by_entry.get(callee_entry)
        if f is None:
            return None
        name = f["name"]
        if name in import_library:
            return (import_library[name], name)
        if f["is_external"] == "true":
            lib = import_library.get(name)
            return (lib, name) if lib else None
        if f["is_thunk"] == "true" and f["thunk_target"]:
            target = by_entry.get(f["thunk_target"])
            if target is not None and target["is_external"] == "true":
                lib = import_library.get(target["name"])
                if lib:
                    return (lib, target["name"])
            stripped = name[6:] if name.startswith("thunk_") else name
            lib = import_library.get(stripped)
            if lib:
                return (lib, stripped)
        return None

    # Direct import calls per caller.
    import_calls = defaultdict(list)  # caller -> [(library, name)]
    for edge in calls:
        resolved = resolve_import_name(edge["callee"], edge["callee_name"])
        if resolved:
            import_calls[edge["caller"]].append(resolved)

    # String references per function; keyword pointer tables in data.
    direct_keywords = defaultdict(set)   # func -> {(token, ext)}
    mission_paths = defaultdict(set)     # func -> {string}
    path_format_refs = defaultdict(set)  # func -> {string}
    d3dmain_refs = set()
    table_slots = []  # (slot_addr_int, token) data -> keyword string
    func_data_refs = defaultdict(list)  # func -> [target_addr_int]
    for ref in refs:
        to = int(ref["to"], 16)
        s = ref["target_string"]
        from_func = ref["from_function"]
        if from_func:
            func_data_refs[from_func].append(to)
        if s:
            low = s.lower()
            if low in keywords:
                if from_func:
                    for ext in keywords[low]:
                        direct_keywords[from_func].add((low, ext))
                else:
                    table_slots.append((int(ref["from"], 16), low))
            if from_func:
                if MISSION_PATH_RE.search(s):
                    mission_paths[from_func].add(s)
                if PATH_OR_FORMAT_RE.search(s):
                    path_format_refs[from_func].add(s)
                if "d3dmain.c" in low:
                    d3dmain_refs.add(from_func)

    # Keyword dispatch tables in the retail binary itself: entries of
    # {const char *keyword; void *handler;} in .data (found batch 2:
    # four NULL-terminated tables back to back at 0x004d0070,
    # 0x004d01e0, 0x004d0488, 0x004d0670; terminators at 0x004d01d8,
    # 0x004d0480, 0x004d0668, 0x004d0698). Handler values are ILT jump
    # stubs (E9 rel32) at the start of .text; Ghidra only created
    # thunk functions for stubs that are also called directly, so
    # resolve the jmp target from the bytes and cross-check against
    # Ghidra's thunk target where one exists. A handler reached this
    # way is a parser/interpreter handler for that keyword — direct
    # evidence, even for a single keyword, and even for keywords that
    # never appear in shipped data (e.g. "goto_level", "kill_earth").
    exe = (ROOT / "data" / "ghidra-work" / "incoming.exe").read_bytes()
    text_sec = next(s for s in pe["sections"] if s["name"] == ".text")
    text_lo = image_base + text_sec["vaddr"]
    text_hi = text_lo + text_sec["vsize"]
    data_sec = next(s for s in pe["sections"] if s["name"] == ".data")

    def va_to_off(va):
        for sec in pe["sections"]:
            lo = image_base + sec["vaddr"]
            if lo <= va < lo + sec["raw_size"]:
                return sec["raw_ptr"] + (va - lo)
        return None

    def read_cstr(va):
        off = va_to_off(va)
        if off is None:
            return ""
        end = exe.find(b"\0", off, off + 64)
        if end < 0:
            return ""
        raw = exe[off:end]
        if not raw or any(c < 32 or c >= 127 for c in raw):
            return ""
        return raw.decode("ascii")

    def resolve_stub(handler):
        """ILT stub (jmp rel32) -> real function entry, or ''."""
        off = va_to_off(handler)
        if off is None or exe[off] != 0xE9:
            return ""
        rel = struct.unpack_from("<i", exe, off + 1)[0]
        target = handler + 5 + rel
        entry = f"0x{target:08x}"
        # Follow one more thunk hop if Ghidra marked the target a thunk.
        f = by_entry.get(entry)
        if f is not None and f["is_thunk"] == "true" and f["thunk_target"]:
            return f["thunk_target"]
        return entry if f is not None else ""

    dispatch = []  # {table, table_slot, keyword, handler_stub, handler}
    handler_keywords = defaultdict(set)  # resolved handler entry -> {token}
    table_starts = [0x004D0070]
    va = 0x004D0070
    while va < 0x004D0698:
        ptr, handler = struct.unpack_from("<II", exe, va_to_off(va))
        if ptr == 0 and handler == 0:
            va += 8
            if va < 0x004D0698:
                table_starts.append(va)
            continue
        tok = read_cstr(ptr)
        if tok and text_lo <= handler < text_hi:
            resolved = resolve_stub(handler)
            dispatch.append({
                "table": f"0x{table_starts[-1]:08x}",
                "table_slot": f"0x{va:08x}", "keyword": tok,
                "extensions": sorted(keywords.get(tok.lower(), [])),
                "handler_stub": f"0x{handler:08x}", "handler": resolved,
            })
            if resolved:
                handler_keywords[resolved].add(tok)
        va += 8

    # Dispatcher/lookup functions: reference a dispatch table base.
    dispatchers = defaultdict(list)  # func -> [table start va]
    for func, targets in func_data_refs.items():
        for start in table_starts:
            if any(start <= t <= start + 0x10 for t in targets):
                dispatchers[func].append(start)
    table_keywords = defaultdict(set)  # kept for anchor reporting
    table_hits = dispatchers

    # Status overlay: ledger/status.csv (address,status,file,note)
    # maintained by implementation batches; applied over the census.
    status_overlay = {}
    overlay_path = ROOT / "ledger" / "status.csv"
    if overlay_path.exists():
        with open(overlay_path, newline="") as fh:
            for r in csv.DictReader(fh):
                status_overlay[r["address"]] = (
                    r["status"], r.get("file", ""), r.get("note", ""))

    # Batch 8b classification proposal: address -> (area, tier,
    # evidence). Applied below only to rows the evidence rules left
    # "unknown"; anchored areas are never overridden.
    classification = {}
    classification_path = ROOT / "ledger" / "classification-proposal.csv"
    if classification_path.exists():
        with open(classification_path, newline="") as fh:
            for r in csv.DictReader(fh):
                classification[r["address"]] = (
                    r["proposed_area"], r["tier"], r["evidence"])
    addenda = []  # (label, {address: (area, tier, evidence)})
    # Batch 22 addendum corrects batch-8b proposal areas by
    # behaviour reading, so it also applies where the area
    # came from the proposal (never over anchored areas).
    for label in ("batch15", "batch19", "batch22", "batch27", "batch31", "batch33", "batch38", "batch39", "batch40", "batch46"):
        table = {}
        path = ROOT / "ledger" / f"classification-{label}.csv"
        if path.exists():
            with open(path, newline="") as fh:
                for r in csv.DictReader(fh):
                    table[r["address"]] = (
                        r["proposed_area"], r["tier"], r["evidence"])
        addenda.append([label, table, Counter(), []])
    classification_applied = Counter()
    classification_skipped = []  # proposal rows for anchored functions

    rows = []
    # External import symbols (120) are not functions in the binary and
    # get no ledger row; Ghidra's function list contains none of them.
    external_count = len(imports)
    anchors = {"parser": [], "import": defaultdict(list), "library_names": []}
    for f in functions:
        if f["is_external"] == "true":
            pass  # external: no ledger row
            continue
        entry = f["entry"]
        va = int(entry, 16)
        name = f["name"]
        is_thunk = f["is_thunk"] == "true"
        callers = int(f["caller_count"])
        xrefs = int(f["xref_to_entry_count"])
        evidence = []

        kw = direct_keywords.get(entry, set())
        kw_tokens = sorted({t for t, _ in kw})
        kw_exts = Counter(ext for _, ext in kw)
        imp = import_calls.get(entry, [])
        imp_areas = Counter(IMPORT_AREA[lib.upper()] for lib, _ in imp
                            if lib.upper() in IMPORT_AREA)

        if is_thunk:
            tier = "structural non-function"
            area = "structural"
            target = by_entry.get(f["thunk_target"], {})
            evidence.append(f"thunk -> {target.get('name', f['thunk_target'])}")
        else:
            if callers > 0 or xrefs > 0 or va == entry_va:
                tier = "hard-referenced"
            else:
                tier = "candidate"
            if is_library_name(name) or (
                    f["symbol_source"] == "ANALYSIS"
                    and not name.startswith("FUN_")):
                area = "library/CRT"
                evidence.append(f"Function-ID/CRT name {name}")
                anchors["library_names"].append(name)
            elif len(kw_tokens) >= 3 or entry in handler_keywords \
                    or entry in dispatchers:
                area = "core logic"
                if entry in handler_keywords:
                    evidence.append(
                        "keyword dispatch-table handler for: "
                        + ",".join(sorted(handler_keywords[entry])[:12]))
                if kw_tokens:
                    evidence.append(
                        "keyword string xrefs: "
                        + ",".join(kw_tokens[:12])
                        + (f" (+{len(kw_tokens) - 12} more)"
                           if len(kw_tokens) > 12 else "")
                        + f" [{'; '.join(f'{e} x{c}' for e, c in sorted(kw_exts.items()))}]"
                    )
                if entry in dispatchers:
                    evidence.append(
                        "keyword dispatch-table lookup/dispatcher for table(s) "
                        + ",".join(f"0x{t:08x}" for t in dispatchers[entry]))
            elif imp_areas:
                area = imp_areas.most_common(1)[0][0]
                evidence.append(
                    "import calls: "
                    + ",".join(sorted({f"{lib}!{n}" for lib, n in imp}))
                )
            elif mission_paths.get(entry):
                area = "core logic"
                evidence.append(
                    "mission-data path xrefs: "
                    + ",".join(sorted(mission_paths[entry])[:6])
                )
            else:
                area = "unknown"

        area_from_proposal = False
        if entry in classification:
            prop_area, prop_tier, prop_evidence = classification[entry]
            if area == "unknown":
                if prop_area != "unknown":
                    area = prop_area
                    area_from_proposal = True
                classification_applied[prop_tier] += 1
                evidence.append(
                    f"classification batch8b tier {prop_tier}: "
                    f"{prop_evidence}")
            else:
                classification_skipped.append(entry)

        for label, table, applied, skipped in addenda:
            if entry in table:
                b_area, b_tier, b_evidence = table[entry]
                if area == "unknown" or (
                        label in ("batch22", "batch27", "batch31", "batch33", "batch38", "batch39", "batch40", "batch46")
                        and area_from_proposal):
                    area = b_area
                    applied[b_area] += 1
                    evidence.append(
                        f"classification {label} tier {b_tier}: "
                        f"{b_evidence}")
                else:
                    skipped.append(entry)

        if imp and area != "structural":
            for lib, n in sorted(set(imp)):
                anchors["import"][lib].append(
                    {"function": entry, "name": name, "import": n})
            if "import calls" not in " ".join(evidence):
                evidence.append(
                    "also calls imports: "
                    + ",".join(sorted({f"{lib}!{n}" for lib, n in imp})[:8])
                )
        if kw_tokens and area != "core logic" and not is_thunk:
            evidence.append(f"keyword xrefs ({len(kw_tokens)}): "
                            + ",".join(kw_tokens[:8]))
        if path_format_refs.get(entry) and area == "unknown":
            evidence.append("path/format xrefs: "
                            + ",".join(sorted(path_format_refs[entry])[:4]))
        evidence.append(f"callers={callers} xrefs_to_entry={xrefs} size={f['size']}")

        module = "d3dmain.c" if entry in d3dmain_refs else ""
        if module:
            evidence.append("references d3dmain.c source-path string")

        if (len(kw_tokens) >= 3 or entry in handler_keywords
                or entry in dispatchers) and not is_thunk:
            anchors["parser"].append({
                "function": entry, "name": name, "size": int(f["size"]),
                "dispatch_keywords": sorted(handler_keywords.get(entry, set())),
                "keyword_count": len(kw_tokens),
                "keywords_by_ext": dict(sorted(kw_exts.items())),
                "direct_keywords": sorted({t for t, _ in direct_keywords.get(entry, set())}),
                "dispatch_tables": [f"0x{t:08x}" for t in dispatchers.get(entry, [])],
                "callers": callers,
            })

        status, impl_file = "not implemented", ""
        if entry in status_overlay:
            status, impl_file, note = status_overlay[entry]
            if note:
                evidence.append(note)
        rows.append({
            "address": entry,
            "rva": f"0x{va - image_base:08x}",
            "name": name,
            "module": module,
            "area": area,
            "tier": tier,
            "status": status,
            "file": impl_file,
            "evidence": "; ".join(evidence),
        })

    rows.sort(key=lambda r: int(r["address"], 16))
    out = ROOT / "ledger" / "functions.csv"
    with open(out, "w", newline="") as fh:
        writer = csv.DictWriter(fh, fieldnames=[
            "address", "rva", "name", "module", "area", "tier",
            "status", "file", "evidence"])
        writer.writeheader()
        writer.writerows(rows)

    anchors["parser"].sort(key=lambda a: -a["keyword_count"])
    summary = {
        "ledger_rows": len(rows),
        "external_import_functions_excluded": external_count,
        "entry_point": f"0x{entry_va:08x}",
        "d3dmain_refs": sorted(d3dmain_refs),
        "dispatchers": {
            func: [f"0x{t:08x}" for t in starts]
            for func, starts in sorted(dispatchers.items())
        },
        "keyword_dispatch_table_starts": [f"0x{v:08x}" for v in table_starts],
        "keyword_dispatch_entries": dispatch,
        "parser_anchors": anchors["parser"],
        "import_anchors": {k: v for k, v in sorted(anchors["import"].items())},
        "library_names": sorted(set(anchors["library_names"])),
        "classification_proposal_rows": len(classification),
        "classification_applied_by_tier": dict(
            sorted(classification_applied.items())),
        "classification_skipped_anchored": classification_skipped,
        **{
            f"classification_{label}_{key}": value
            for label, table, applied, skipped in addenda
            for key, value in (
                ("rows", len(table)),
                ("applied_by_area", dict(sorted(applied.items()))),
                ("skipped", skipped),
            )
        },
    }
    (CENSUS / "classification-summary.json").write_text(
        json.dumps(summary, indent=1))
    print(f"wrote {out} ({len(rows)} rows, {external_count} external excluded)")
    print(f"parser anchors: {len(anchors['parser'])}; "
          f"dispatch entries: {len(dispatch)}; "
          f"library names: {len(set(anchors['library_names']))}")
    print(f"classification proposal: {len(classification)} rows, "
          f"applied {sum(classification_applied.values())} "
          f"{dict(sorted(classification_applied.items()))}, "
          f"skipped (anchored) {len(classification_skipped)}")
    for label, table, applied, skipped in addenda:
        print(f"classification {label}: {len(table)} rows, "
              f"applied {sum(applied.values())} "
              f"{dict(sorted(applied.items()))}, "
              f"skipped {len(skipped)}")


if __name__ == "__main__":
    main()
