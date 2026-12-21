#!/usr/bin/env python3
"""Batch 8b: classify the unknown-area functions in ledger/functions.csv.

Metadata/clean-room only: reads the Ghidra census TSVs, the ledger, and
ledger/status.csv; never touches the retail binary. Writes
ledger/classification-proposal.csv (one row per unknown-area function)
and docs/CLASSIFICATION.md (method, validated tier precisions, counts
computed from the proposal + ledger, remaining unknown clusters).

Tiers, in application order:
  status-anchor   implemented (partial) in a core src/ file per status.csv
  direct-string   strong string-pattern evidence, unique top area
  crt-tail        address >= 0x49caa0 (statically linked CRT region)
  interp          between two same-area labelled neighbours, gap <= 0x2000
  call-neighbour  >=3 labelled call neighbours, >=75% one area
  flood           interp/call-neighbour iterated with newly labelled rows

Propagation tiers are validated by stratified 5-fold CV and by
contiguous 16 KiB address-block CV over the labelled set (ledger
anchors + status anchors + direct-string seeds). A tier is applied
only if its CV precision clears 0.90 where it has coverage.
"""
import csv
import collections
import random
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
CRT_TAIL_START = 0x49CAA0
INTERP_MAX_GAP = 0x2000
NEIGH_MIN = 3
NEIGH_SHARE = 0.75
PRECISION_BAR = 0.90

# Strong string patterns per area. A function is seeded only when one
# area has strictly more distinct matching strings than every other.
PATTERNS = {
    "rendering": [r"DirectDraw", r"Direct3D", r"\bD3D", r"Execute buffer",
                  r"CreateSurface", r"\bsurface\b", r"viewport", r"palette",
                  r"texture", r"material", r"BeginScene", r"endscene",
                  r"SetRenderState", r"blending", r"mipmap", r"Z-buffer",
                  r"back buffer", r"front buffer", r"\bBlt", r"clipper",
                  r"pixel format", r"display mode", r"DisplayMode",
                  r"sprite", r"flare", r"displaypcob", r"fuzzline",
                  r"newline Execute", r"rect Execute", r"frag Execute",
                  r"radar Execute", r"CreateExecuteBuffer",
                  r"lock execute", r"ex buf", r"texture formats",
                  r"palettized", r"3dfx", r"perspective correction",
                  r"zalways", r"zless", r"alphastipple", r"bilinear",
                  r"trilinear", r"Video Mem", r"Texture Mem",
                  r"color key", r"ColorKey", r"SetViewport",
                  r"EnumDisplayModes", r"RestoreDisplayMode",
                  r"SetDisplayMode", r"D3DApp", r"Rendering has failed",
                  r"prim %d", r"PRIM %d", r"too many vertices",
                  r"hemisphere", r"sphere v", r"land grid"],
    "audio": [r"DirectSound", r"DirecSound", r"sound buffer",
              r"3D listener", r"3D sound", r"wavs\\\\", r"\.wav",
              r"cdtrack", r"cdaudio", r"GetSfxNum",
              r"out of memory for sample", r"too many channels",
              r"total_channels", r"bytes per sec"],
    "input": [r"DirectInput", r"IDirectInput", r"joystick",
              r"Flightstick", r"CreateEffect", r"Force Feedback",
              r"inputInit", r"SetDataFormat", r"EnumDevices",
              r"GetCapabilities\(\)", r"pad[0-9]\.ctl"],
    "network": [r"DPlay", r"dplay", r"DPERR", r"DPSYS", r"DestroyPlayer",
                r"enum players", r"SetSessionDesc", r"session lost",
                r"lost session", r"player joined", r"player exits",
                r"newplayer", r"netready", r"newnetgame", r"ghost info",
                r"world state", r"sendreq", r"generic dplay",
                r"bad receive", r"receive buffer",
                r"key not set for send", r"cant send", r"send request",
                r"trying to send", r"unable to send", r"packets sec",
                r"unknown ping", r"bad mission join", r"requesting join",
                r"i am host", r"getting world", r"got world",
                r"sendtext", r"DPlayCreate", r"unknown system message"],
    "menu/ui": [r"\bmenu\b", r"font", r"hudarrow",
                r"too many chars in menu", r"getfree uninit menu",
                r"loading[0-9]", r"menu\\\\", r"menu\.txt",
                r"high score", r"phase\.txt", r"fps\.txt",
                r"AVERAGE FPS", r"current fps", r"initfont",
                r"CreateTextObject", r"LenTextObject", r"charobject",
                r"text entries", r"max text", r"langref", r"langlocal",
                r"keychar", r"PLAYER [12] %s", r"EASY SHOOT",
                r"too many menu", r"too many rrects", r"hud\\\\",
                r"HUDPAG", r"Incoming Error Report"],
    "file/io": [r"File %s not found", r"bad fread", r"Write File",
                r"initfile", r"global\.dat", r"global file", r"globalfp",
                r"save\\\\", r"incoming\.cfg", r"store\.lev",
                r"filename too long", r"parser buffer", r"parse buffer",
                r"nested includes", r"line length", r"PPM file",
                r"magic value", r"Unsupported texture file", r"renewfile",
                r"zero bytes read", r"enable to open",
                r"too big for buffer", r"undersized",
                r"only %d files allowed", r"putting data in global",
                r"normal read", r"asc\\\\language", r"levels\.txt"],
    "core logic": [r"baddie", r"Script data", r"Too Many Instructions",
                   r"Too Many Labels", r"Unknown Task", r"Unknown ODL",
                   r"Unknown Anim", r"Unknown Command",
                   r"Number Of (Dynamics|Groups|Sfx|Type)",
                   r"object defs", r"hierachy", r"hierarchy",
                   r"\bdynamics\b", r"closest_enemy",
                   r"distance_between", r"number_of",
                   r"generation point", r"PLACES Overflow", r"initgame",
                   r"initplayer", r"power-up", r"power up",
                   r"weapon %s not found", r"no cannons",
                   r"cannon position", r"brocket", r"bflames",
                   r"refuelling", r"CreateBaddie",
                   r"Object not found in database",
                   r"no free hierachy", r"obtotal",
                   r"too many baddies", r"Cant find object label",
                   r"Label Not Found", r"Duplicate Label",
                   r"Proc %s not defined", r"Expected A Condition",
                   r"conditional operator", r"Number Expected",
                   r"String buffer overflow",
                   r"expected closing quotes", r"[Oo]ut of object space",
                   r"object %d not loaded", r"operate func", r"newbang",
                   r"deletebaddie", r"initnetbaddies", r"bad baddie",
                   r"illegal craft", r"critical object", r"bonus %d",
                   r"alien hitpoints", r"human hitpoints",
                   r"object points", r"mission_num", r"phasemessage",
                   r"speech_ended", r"at generation", r"on ground",
                   r"is hero", r"out of trails", r"lamplight",
                   r"\bblamp\b", r"EXTRA DATA OVERFLOW", r"Anim obj"],
    "library/CRT": [r"Runtime Error", r"Visual C\+\+ Runtime", r"R6009",
                    r"not enough space for environment"],
}
COMPILED = {k: [re.compile(p, re.I) for p in v]
            for k, v in PATTERNS.items()}


def load():
    led = {r["address"]: r
           for r in csv.DictReader(open(ROOT / "ledger/functions.csv"))}
    funcs = {r["entry"]: r for r in csv.DictReader(
        open(ROOT / "docs/ghidra-census/functions.tsv"), delimiter="\t")}
    refs = list(csv.DictReader(
        open(ROOT / "docs/ghidra-census/refs.tsv"), delimiter="\t"))
    calls = list(csv.DictReader(
        open(ROOT / "docs/ghidra-census/calls.tsv"), delimiter="\t"))
    status = {r["address"]: r
              for r in csv.DictReader(open(ROOT / "ledger/status.csv"))}
    fstr = collections.defaultdict(set)
    fimp = collections.defaultdict(set)
    for r in refs:
        if r["from_function"] and r["target_string"]:
            fstr[r["from_function"]].add(r["target_string"])
        if r["from_function"] and re.match(r"[A-Z0-9]+\.DLL::",
                                           r["target_symbol"]):
            fimp[r["from_function"]].add(r["target_symbol"])
    real = sorted([a for a, r in led.items() if r["area"] != "structural"],
                  key=lambda a: int(a, 16))

    def resolve(a):
        seen = set()
        while (a in funcs and funcs[a]["is_thunk"] == "true"
               and funcs[a]["thunk_target"] and a not in seen):
            seen.add(a)
            a = funcs[a]["thunk_target"]
        return a

    callers = collections.defaultdict(set)
    callees = collections.defaultdict(set)
    for c in calls:
        a, b = resolve(c["caller"]), resolve(c["callee"])
        if (a in led and b in led and led[a]["area"] != "structural"
                and led[b]["area"] != "structural" and a != b):
            callees[a].add(b)
            callers[b].add(a)
    return led, funcs, status, fstr, fimp, real, callers, callees


LED, FUNCS, STATUS, FSTR, FIMP, REAL, CALLERS, CALLEES = load()
POS = {a: i for i, a in enumerate(REAL)}


def sz(a):
    return int(FUNCS[a]["size"])


def seed_scores(a):
    scores = {}
    for area, rxlist in COMPILED.items():
        hits = set()
        for s in FSTR[a]:
            if len(s) > 200:      # dev-switch mega-string, votes for all
                continue
            if any(rx.search(s) for rx in rxlist):
                hits.add(s)
        if hits:
            scores[area] = hits
    return scores


def direct_seed(a):
    """(area, evidence) if one area strictly out-scores the rest."""
    sc = seed_scores(a)
    if not sc:
        return None
    ranked = sorted(sc.items(), key=lambda kv: -len(kv[1]))
    if len(ranked) > 1 and len(ranked[0][1]) == len(ranked[1][1]):
        return None
    area, hits = ranked[0]
    ev = "strings: " + "; ".join(sorted(hits)[:3])
    if len(hits) > 3:
        ev += " (+%d more)" % (len(hits) - 3)
    return area, ev


def interp_predict(a, labels):
    i = POS[a]
    prev = nxt = None
    for j in range(i - 1, -1, -1):
        if REAL[j] in labels:
            prev = REAL[j]
            break
    for j in range(i + 1, len(REAL)):
        if REAL[j] in labels:
            nxt = REAL[j]
            break
    if (prev and nxt and labels[prev] == labels[nxt]
            and int(nxt, 16) - int(prev, 16) <= INTERP_MAX_GAP):
        return labels[prev], "between %s and %s (both %s, gap %#x)" % (
            prev, nxt, labels[prev], int(nxt, 16) - int(prev, 16))
    return None


def neigh_predict(a, labels):
    votes = collections.Counter(labels[x] for x in CALLERS[a] | CALLEES[a]
                                 if x in labels and x != a)
    if not votes:
        return None
    tot = sum(votes.values())
    top, c = votes.most_common(1)[0]
    if tot >= NEIGH_MIN and c / tot >= NEIGH_SHARE:
        return top, "call neighbours %s" % dict(votes.most_common())
    return None


def nearest_predict(a, labels, max_dist=0x400):
    best, bd = None, 1 << 62
    for x in labels:
        if x == a:
            continue
        d = abs(int(x, 16) - int(a, 16))
        if d < bd:
            bd, best = d, x
    if best and bd <= max_dist:
        return labels[best], "nearest labelled %s (%#x away)" % (best, bd)
    return None


def flood(train, targets, rounds=20):
    """Iterated interp/call-neighbour. Returns {addr: (area, tier, ev)}."""
    labels = dict(train)
    out = {}
    remaining = set(targets)
    for rnd in range(1, rounds + 1):
        new = {}
        for a in sorted(remaining):
            hit = interp_predict(a, labels)
            tier = "interp" if rnd == 1 else "flood-interp"
            if not hit:
                hit = neigh_predict(a, labels)
                tier = "call-neighbour" if rnd == 1 else "flood-neighbour"
            if hit:
                new[a] = (hit[0], tier, "round %d; %s" % (rnd, hit[1]))
        if not new:
            break
        out.update(new)
        labels.update({a: v[0] for a, v in new.items()})
        remaining -= set(new)
    return out


def cv(labelled, predict, mode):
    """predict(a, train) -> area or None. Returns (covered, correct)."""
    cov = acc = 0
    if mode == "stratified":
        rnd = random.Random(42)
        by = collections.defaultdict(list)
        for a, l in labelled.items():
            by[l].append(a)
        fold_of = {}
        for rows in by.values():
            rows = sorted(rows)
            rnd.shuffle(rows)
            for i, a in enumerate(rows):
                fold_of[a] = i % 5
        splits = [({a: l for a, l in labelled.items() if fold_of[a] != f},
                   [a for a in labelled if fold_of[a] == f])
                  for f in range(5)]
    else:  # contiguous 16 KiB address blocks
        blocks = sorted(set(int(a, 16) // 0x4000 for a in labelled))
        splits = [({a: l for a, l in labelled.items()
                    if int(a, 16) // 0x4000 != b},
                   [a for a in labelled if int(a, 16) // 0x4000 == b])
                  for b in blocks]
    for train, targets in splits:
        for a in targets:
            p = predict(a, train)
            if p:
                cov += 1
                acc += (p == labelled[a])
    return cov, acc


def main():
    unknowns = [a for a in REAL if LED[a]["area"] == "unknown"]
    # Ledger anchors, normalised to proposal area names.
    anchors = {}
    for a in REAL:
        area = LED[a]["area"]
        if area == "unknown":
            continue
        anchors[a] = {"library": "library/CRT",
                      "sound": "audio"}.get(area, area)
    # Status anchors: unknown in ledger but implemented (partial) in a
    # core src/ file by batches 3-7.
    status_anchors = {a: "core logic" for a in unknowns if a in STATUS}
    anchors.update(status_anchors)

    # Direct-string seeds + agreement check against anchors.
    seeds, seed_ev = {}, {}
    agree_cov = agree_ok = 0
    conflicts = []
    for a in REAL:
        hit = direct_seed(a)
        if not hit:
            continue
        if a in anchors:
            agree_cov += 1
            if hit[0] == anchors[a]:
                agree_ok += 1
            else:
                conflicts.append((a, hit[0], anchors[a]))
        elif LED[a]["area"] == "unknown":
            seeds[a] = hit[0]
            seed_ev[a] = hit[1]

    labelled = dict(anchors)
    labelled.update(seeds)

    # Validation of propagation tiers.
    tiers = {
        "interp (gap<=%#x)" % INTERP_MAX_GAP:
            lambda a, t: (interp_predict(a, t) or (None,))[0],
        "call-neighbour (>=%d, >=%.0f%%)" % (NEIGH_MIN, NEIGH_SHARE * 100):
            lambda a, t: (neigh_predict(a, t) or (None,))[0],
        "nearest labelled (<=0x400)":
            lambda a, t: (nearest_predict(a, t) or (None,))[0],
        "flood (interp+call-neighbour iterated)":
            None,  # handled specially below
    }
    validation = {}
    for name, fn in tiers.items():
        if fn is None:
            continue
        validation[name] = {m: cv(labelled, fn, m)
                            for m in ("stratified", "block")}
    # Flood CV needs batch prediction per split.
    for mode in ("stratified", "block"):
        if mode == "stratified":
            rnd = random.Random(42)
            by = collections.defaultdict(list)
            for a, l in labelled.items():
                by[l].append(a)
            fold_of = {}
            for rows in by.values():
                rows = sorted(rows)
                rnd.shuffle(rows)
                for i, a in enumerate(rows):
                    fold_of[a] = i % 5
            splits = [({a: l for a, l in labelled.items()
                        if fold_of[a] != f},
                       [a for a in labelled if fold_of[a] == f])
                      for f in range(5)]
        else:
            blocks = sorted(set(int(a, 16) // 0x4000 for a in labelled))
            splits = [({a: l for a, l in labelled.items()
                        if int(a, 16) // 0x4000 != b},
                       [a for a in labelled if int(a, 16) // 0x4000 == b])
                      for b in blocks]
        cov = acc = 0
        for train, targets in splits:
            pred = flood(train, targets)
            cov += len(pred)
            acc += sum(pred[a][0] == labelled[a] for a in pred)
        validation.setdefault(
            "flood (interp+call-neighbour iterated)", {})[mode] = (cov, acc)

    def clears(name):
        for mode, (cov, acc) in validation[name].items():
            if cov and acc / cov < PRECISION_BAR:
                return False
        return True

    # Apply tiers to the unknown pool.
    proposal = {}   # addr -> (area, tier, evidence)
    for a, area in status_anchors.items():
        r = STATUS[a]
        proposal[a] = (area, "status-anchor",
                       "implemented partial in %s (%s)"
                       % (r["file"], r["note"]))
    for a, area in seeds.items():
        proposal[a] = (area, "direct-string", seed_ev[a])
    tail = [a for a in unknowns
            if a not in proposal and int(a, 16) >= CRT_TAIL_START]
    for a in tail:
        proposal[a] = ("library/CRT", "crt-tail",
                       "address >= %#x, statically linked CRT region "
                       "(all 18 Function-ID library anchors lie in it, "
                       "no non-library anchor does)" % CRT_TAIL_START)
    pool = [a for a in unknowns if a not in proposal]
    flood_name = "flood (interp+call-neighbour iterated)"
    if clears(flood_name):
        for a, (area, tier, ev) in flood(labelled, pool).items():
            proposal[a] = (area, tier, ev)
    remaining = [a for a in unknowns if a not in proposal]
    for a in remaining:
        ss = [s for s in sorted(FSTR[a]) if len(s) >= 5][:2]
        proposal[a] = ("unknown", "unclassified",
                       "no tier cleared the bar"
                       + ("; strings: " + "; ".join(ss) if ss else
                          "; no strings"))

    # Write proposal CSV (all 934 unknowns, address order).
    out_csv = ROOT / "ledger/classification-proposal.csv"
    with open(out_csv, "w", newline="") as f:
        w = csv.writer(f)
        w.writerow(["address", "proposed_area", "tier", "evidence"])
        for a in unknowns:
            area, tier, ev = proposal[a]
            w.writerow([a, area, tier, ev])

    # Counts computed from proposal + ledger.
    by_area = collections.Counter()
    by_area_bytes = collections.Counter()
    by_tier = collections.Counter()
    for a in unknowns:
        area, tier, _ = proposal[a]
        by_area[area] += 1
        by_area_bytes[area] += sz(a)
        by_tier[tier] += 1
    # Whole-binary picture if proposal were merged.
    merged = collections.Counter()
    merged_bytes = collections.Counter()
    for a in REAL:
        if LED[a]["area"] == "unknown":
            area = proposal[a][0]
        else:
            area = {"library": "library/CRT",
                    "sound": "audio"}.get(LED[a]["area"], LED[a]["area"])
        merged[area] += 1
        merged_bytes[area] += sz(a)

    # Remaining unknown clusters: runs with <=3 labelled/known between.
    runs = []
    for a in remaining:
        if runs and POS[a] - POS[runs[-1][-1]] <= 3:
            runs[-1].append(a)
        else:
            runs.append([a])
    runs.sort(key=lambda r: -sum(sz(a) for a in r))

    def prec(cov, acc):
        return "%.1f%% (%d/%d)" % (100 * acc / cov, acc, cov) if cov \
            else "no coverage"

    lines = []
    lines.append("# Classification of the unknown functions — batch 8b")
    lines.append("")
    lines.append("Generated by `tools/classify_unknowns.py` from the "
                 "Ghidra census TSVs, `ledger/functions.csv`, and "
                 "`ledger/status.csv`. Metadata only; the retail "
                 "binary was not run or read. Proposal rows are in "
                 "`ledger/classification-proposal.csv` (one per "
                 "unknown-area function, for later merge; "
                 "`ledger/functions.csv` and `ledger/status.csv` "
                 "were not edited). No percentage-ported or "
                 "matched-retail claim is made.")
    lines.append("")
    lines.append("## Starting point")
    lines.append("")
    lines.append("%d real functions: %d already classified in the "
                 "ledger (202 core logic, 18 library, 12 platform "
                 "anchors: 2 rendering, 1 input, 1 sound, 3 network, "
                 "5 audio), %d unknown (%d bytes). Note the brief's "
                 "\"14 platform anchors\" does not add up against the "
                 "ledger; the ledger has 12."
                 % (len(REAL), len(REAL) - len(unknowns), len(unknowns),
                    sum(sz(a) for a in unknowns)))
    lines.append("")
    lines.append("## Anchors and areas")
    lines.append("")
    lines.append("- Ledger anchors: dispatch handlers/dispatchers "
                 "(core logic), import-xref platform anchors, "
                 "Function-ID library names.")
    lines.append("- Status anchors: %d unknown-area functions already "
                 "implemented (partial) in core `src/` files per "
                 "`ledger/status.csv` (movement, condition, VM, "
                 "projectile, player/camera, terrain, asc reader) — "
                 "proposed core logic on that evidence."
                 % len(status_anchors))
    lines.append("- Direct-string seeds: %d functions whose referenced "
                 "strings match strong per-area patterns with a "
                 "unique top area (%s). Anchor examples: rendering "
                 "`0x00411c30` \"displaypcobl Execute buffer failed\", "
                 "menu/ui `0x00453b00` \"too many menu characters\", "
                 "network `0x00470320` \"DPlayCreate already "
                 "created\", file/io `0x00447000` \"initfile error\"/"
                 "\"bad fread\", input `0x0043dac0` "
                 "\"CreateEffect(Fire) failed\", audio `0x0048c460` "
                 "\"DirecSoundBuffer_SetCurrentPosition Failed\"."
                 % (len(seeds), ", ".join(
                     "%s %d" % kv for kv in
                     collections.Counter(seeds.values()).most_common())))
    lines.append("- `math` is not proposed for any function: no string, "
                 "import, or status evidence separates game math "
                 "helpers from rendering/core helpers in the census "
                 "metadata, and libm-style code sits inside the CRT "
                 "tail. Small high-caller helpers (e.g. `0x00413990`, "
                 "90 callers, no strings) stay with their propagated "
                 "area or unknown rather than being guessed as math.")
    lines.append("- Data-pointer/vtable tier was tested and has almost "
                 "no coverage: only 4 real functions have DATA "
                 "references from outside `.text`, 3 already library "
                 "and 1 unknown in the CRT tail (`0x004a33a0`, "
                 "pointer table at `0x004d1f80`), already covered "
                 "by the crt-tail tier. Dispatch-table handlers were "
                 "already core-logic anchors from batch 2.")
    lines.append("")
    lines.append("## Tier validation")
    lines.append("")
    lines.append("Labelled set for validation: %d functions (ledger "
                 "anchors + status anchors + direct-string seeds). "
                 "Precision bar: %.0f%% in stratified 5-fold CV and, "
                 "where it has coverage, in contiguous 16 KiB "
                 "address-block CV (the harder test: a whole module "
                 "cluster masked at once). Caveat: seed labels are "
                 "rule-derived, so CV measures consistency with the "
                 "seed/anchor labels, not ground truth; the "
                 "direct-string rule itself agrees with %s of the "
                 "anchors it fires on (%d conflicts, all core-logic "
                 "functions whose strings are rendering/file-flavoured: "
                 "%s)."
                 % (len(labelled), PRECISION_BAR * 100,
                    prec(agree_cov, agree_ok), len(conflicts),
                    ", ".join("%s->%s" % (a, p)
                              for a, p, _ in conflicts) or "none"))
    lines.append("")
    lines.append("| tier | stratified CV | block CV | applied |")
    lines.append("| --- | --- | --- | --- |")
    for name in validation:
        s = validation[name]["stratified"]
        b = validation[name]["block"]
        lines.append("| %s | %s, cov %d | %s, cov %d | %s |"
                     % (name, prec(*s), s[0], prec(*b), b[0],
                        "yes" if clears(name) else "no"))
    lines.append("")
    lines.append("Interpolation has zero block-CV coverage by "
                 "construction (masking a whole block removes both "
                 "bracketing labels); it only fires where labelled "
                 "neighbours already bracket a function within "
                 "%#x, which is the conservative case. Nearest-"
                 "labelled locality is not applied as its own tier; "
                 "flood (interp + call-neighbour, iterated) clears "
                 "the bar in both CV modes and subsumes the "
                 "single-pass tiers, so proposal rows are tiered "
                 "`interp`/`call-neighbour` for round 1 and "
                 "`flood-interp`/`flood-neighbour` after that."
                 % INTERP_MAX_GAP)
    lines.append("")
    lines.append("## CRT/library tail")
    lines.append("")
    tail_all = [a for a in REAL if int(a, 16) >= CRT_TAIL_START]
    lines.append("The last game-code cluster is the DirectPlay group "
                 "ending at `0x0049b490`; after a %#x-byte gap with "
                 "no functions, `0x0049caa0` (61 bytes, 62 callers — "
                 "an alloca/chkstk-shaped helper) starts a region "
                 "containing all 18 Function-ID library anchors "
                 "(`__ftol`, `__alldiv`, `entry`, `_strchr`, ...) and "
                 "no non-library anchor. Corroboration inside the "
                 "region: MSVC runtime strings at `0x004a2340` "
                 "(\"Microsoft Visual C++ Runtime Library\", R6009), "
                 "a function-pointer table referencing `0x004a33a0`, "
                 "and KERNEL32 heap/file/environment imports "
                 "concentrated there. %d real functions (%d bytes) "
                 "lie at/after %#x: %d already library, %d unknown "
                 "proposed library/CRT by the crt-tail tier. This is "
                 "inferred library mass (statically linked CRT, "
                 "including any libm), separated from the game queue; "
                 "individual functions are not named without "
                 "signatures."
                 % (0x49CAA0 - (0x49B490 + sz("0x0049b490")),
                    len(tail_all), sum(sz(a) for a in tail_all),
                    CRT_TAIL_START,
                    sum(1 for a in tail_all
                        if LED[a]["area"] == "library"),
                    len(tail)))
    lines.append("(One further tail unknown, `0x004a2340`, was already "
                 "proposed library/CRT by its runtime-library strings, "
                 "so every unknown in the tail region is proposed "
                 "library/CRT.)")
    lines.append("")
    lines.append("## Proposal counts (from classification-proposal.csv)")
    lines.append("")
    lines.append("| proposed area | functions | bytes |")
    lines.append("| --- | ---: | ---: |")
    for area, n in by_area.most_common():
        lines.append("| %s | %d | %d |" % (area, n, by_area_bytes[area]))
    lines.append("| **total unknown pool** | **%d** | **%d** |"
                 % (len(unknowns), sum(sz(a) for a in unknowns)))
    lines.append("")
    lines.append("By tier: " + ", ".join(
        "%s %d" % kv for kv in by_tier.most_common()) + ".")
    lines.append("")
    lines.append("If merged, the whole-binary area picture would be:")
    lines.append("")
    lines.append("| area | functions | bytes |")
    lines.append("| --- | ---: | ---: |")
    for area, n in merged.most_common():
        lines.append("| %s | %d | %d |" % (area, n, merged_bytes[area]))
    lines.append("")
    lines.append("## Remaining unknown mass")
    lines.append("")
    lines.append("%d functions (%d bytes) stay unknown: no tier "
                 "cleared the bar for them. Largest contiguous "
                 "clusters (runs allowing <=3 classified functions "
                 "between unknowns), with string hints:"
                 % (len(remaining), sum(sz(a) for a in remaining)))
    lines.append("")
    lines.append("| range | functions | bytes | string hints |")
    lines.append("| --- | ---: | ---: | --- |")
    for run in runs[:15]:
        hints = []
        for a in run:
            for s in sorted(FSTR[a]):
                if len(s) >= 5 and s not in hints:
                    hints.append(s)
        lines.append("| %s–%s | %d | %d | %s |"
                     % (run[0], run[-1], len(run),
                        sum(sz(a) for a in run),
                        "; ".join(hints[:4])[:160] or "—"))
    lines.append("")
    lines.append("Reading of the biggest clusters (inference, labelled "
                 "as such): the `0x00465d10`–`0x0046c440`, "
                 "`0x0044c750`–`0x00452bf0`, and "
                 "`0x0045dc90`–`0x00465890` runs sit inside the "
                 "menu/font/language address region but have almost "
                 "no strings, so they are likely menu/ui or core "
                 "helpers the metadata cannot separate; the "
                 "`0x0040a550`–`0x0040c3a0` run is CPU "
                 "identification (CPUID/vendor strings, likely "
                 "sample/library code, but not CRT and not in the "
                 "tail, so left unknown); the `0x00498810` "
                 "texture-loading run is rendering/file-io flavoured "
                 "(PPM header strings) but its call neighbours did "
                 "not reach the vote threshold. These need behaviour "
                 "reading (decompiler evidence) or fuller Function-ID "
                 "signatures, not more propagation.")
    lines.append("")
    (ROOT / "docs/CLASSIFICATION.md").write_text("\n".join(lines) + "\n")

    print("unknowns", len(unknowns))
    print("by_area", dict(by_area))
    print("by_tier", dict(by_tier))
    print("remaining", len(remaining), sum(sz(a) for a in remaining))
    for name in validation:
        print(name, validation[name], "clears", clears(name))
    print("direct-string anchor agreement", agree_ok, "/", agree_cov,
          "conflicts", conflicts)
    return 0


if __name__ == "__main__":
    sys.exit(main())
