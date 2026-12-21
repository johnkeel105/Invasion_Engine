#!/usr/bin/env python3
"""Count the function ledger from the ledger itself.

Reads ledger/functions.csv (or a path argument) and prints totals by
tier, area, status, and module, plus a per-area progress table over
real functions (structural non-functions excluded): implemented
(partial + matched retail) and matched-retail percentages per area.
Counts are computed from the CSV rows; nothing is hand-entered. The
percentages are function-count progress within each classified area,
not a claim that behaviour matches retail — matched retail is its
own column and stays 0 until a function is verified against retail.

Usage: ledger_count.py [ledger/functions.csv]
"""
import csv
import re
import sys
from collections import Counter, defaultdict
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent


def main():
    path = Path(sys.argv[1]) if len(sys.argv) > 1 else ROOT / "ledger" / "functions.csv"
    with open(path, newline="") as f:
        rows = list(csv.DictReader(f))

    print(f"ledger: {path}")
    print(f"total rows: {len(rows)}")
    for field in ("tier", "area", "status", "module"):
        counts = Counter((r.get(field) or "(blank)") for r in rows)
        print(f"\nby {field}:")
        for key in sorted(counts, key=lambda k: (-counts[k], k)):
            print(f"  {key}: {counts[key]}")

    named = [r for r in rows if r["name"]
             and not r["name"].startswith(("FUN_", "thunk_"))]
    print(f"\nnamed (not FUN_<addr>): {len(named)}")
    unknown = [r for r in rows if r["area"] == "unknown"]
    print(f"unknown-area mass: {len(unknown)}")
    structural = [r for r in rows if r["tier"] == "structural non-function"]
    print(f"structural non-functions: {len(structural)}")
    hard = [r for r in rows if r["tier"] == "hard-referenced"]
    print(f"hard-referenced: {len(hard)}")
    candidate = [r for r in rows if r["tier"] == "candidate"]
    print(f"candidate-only: {len(candidate)}")

    # Batch 8b classification tiers recorded in evidence (batch 9 merge).
    tiers = Counter()
    for r in rows:
        m = re.search(r"classification batch8b tier ([a-z-]+):",
                      r.get("evidence") or "")
        if m:
            tiers[m.group(1)] += 1
    if tiers:
        print("\nclassification batch8b tiers applied:")
        for key in sorted(tiers, key=lambda k: (-tiers[k], k)):
            print(f"  {key}: {tiers[key]}")

    # Per-area progress over real functions (structural excluded).
    real = [r for r in rows if r["tier"] != "structural non-function"]
    by_area = defaultdict(Counter)
    for r in real:
        by_area[r["area"]][r["status"]] += 1
        by_area[r["area"]]["_total"] += 1
    print(f"\nper-area progress (real functions: {len(real)}; "
          "implemented = partial + matched retail):")
    print(f"  {'area':<14} {'total':>6} {'partial':>8} {'matched':>8} "
          f"{'not impl':>9} {'impl %':>7} {'matched %':>10}")
    tot = Counter()
    for area in sorted(by_area, key=lambda a: (-by_area[a]["_total"], a)):
        c = by_area[area]
        tot.update(c)
        impl = c["partial"] + c["matched retail"]
        print(f"  {area:<14} {c['_total']:>6} {c['partial']:>8} "
              f"{c['matched retail']:>8} {c['not implemented']:>9} "
              f"{100.0 * impl / c['_total']:>6.1f}% "
              f"{100.0 * c['matched retail'] / c['_total']:>9.1f}%")
    impl = tot["partial"] + tot["matched retail"]
    print(f"  {'TOTAL':<14} {tot['_total']:>6} {tot['partial']:>8} "
          f"{tot['matched retail']:>8} {tot['not implemented']:>9} "
          f"{100.0 * impl / tot['_total']:>6.1f}% "
          f"{100.0 * tot['matched retail'] / tot['_total']:>9.1f}%")
    return 0


if __name__ == "__main__":
    sys.exit(main())
