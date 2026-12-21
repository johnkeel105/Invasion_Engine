#!/usr/bin/env python3
"""Tree inventory + data keyword census for the Incoming decompilation.

Walks the extracted install tree (local retail data, never shipped) and
reports, programmatically:
  - file count / total bytes / extension census (count + bytes)
  - top-level directory census
  - text vs binary classification per extension (sampled)
  - keyword census for the open text formats (.mdl/.odl/.wdl/.txt/.ctl):
    unique leading tokens per file type with counts. These tokens are
    the parser vocabulary to cross-match against incoming.exe strings.

Usage: inventory.py <app-dir> [--json out.json]
"""
import argparse
import collections
import json
import re
import sys
from pathlib import Path

TEXT_EXTS = {".mdl", ".odl", ".wdl", ".txt", ".ctl", ".cfg", ".ini", ".lev"}
TOKEN_RE = re.compile(r"^\s*([A-Za-z_][A-Za-z0-9_]*)")


def is_text(path, sample=4096):
    try:
        blob = path.read_bytes()[:sample]
    except OSError:
        return False
    if b"\0" in blob:
        return False
    if not blob:
        return True
    printable = sum(1 for b in blob if 9 <= b <= 13 or 32 <= b < 127)
    return printable / len(blob) > 0.95


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("root")
    ap.add_argument("--json")
    args = ap.parse_args()
    root = Path(args.root)
    files = [p for p in root.rglob("*") if p.is_file()]
    ext_count = collections.Counter()
    ext_bytes = collections.Counter()
    dir_count = collections.Counter()
    dir_bytes = collections.Counter()
    total = 0
    for p in files:
        size = p.stat().st_size
        total += size
        ext = p.suffix.lower() or "(none)"
        ext_count[ext] += 1
        ext_bytes[ext] += size
        top = p.relative_to(root).parts[0] if len(p.relative_to(root).parts) > 1 else "(root)"
        dir_count[top] += 1
        dir_bytes[top] += size

    print("%d files, %d bytes under %s" % (len(files), total, root))
    print("\nby directory:")
    for d, n in dir_count.most_common():
        print("  %-16s %5d files %12d bytes" % (d, n, dir_bytes[d]))
    print("\nby extension:")
    for ext, n in ext_count.most_common():
        print("  %-10s %5d files %12d bytes" % (ext, n, ext_bytes[ext]))

    # text classification sample per extension
    print("\ntext check (first file per extension):")
    seen = {}
    for p in files:
        ext = p.suffix.lower() or "(none)"
        if ext not in seen:
            seen[ext] = is_text(p)
    for ext in sorted(seen):
        print("  %-10s %s" % (ext, "text" if seen[ext] else "binary"))

    # keyword census for open text formats
    keywords = {}
    for ext in sorted(TEXT_EXTS):
        counter = collections.Counter()
        nfiles = 0
        for p in files:
            if p.suffix.lower() != ext:
                continue
            nfiles += 1
            try:
                text = p.read_bytes().decode("latin-1")
            except OSError:
                continue
            for line in text.splitlines():
                m = TOKEN_RE.match(line)
                if m:
                    counter[m.group(1).lower()] += 1
        if nfiles:
            keywords[ext] = {"files": nfiles, "unique_tokens": len(counter),
                             "tokens": dict(counter.most_common())}
            print("\n%s: %d files, %d unique leading tokens" %
                  (ext, nfiles, len(counter)))
            print("  " + ", ".join("%s(%d)" % kv
                                   for kv in counter.most_common(40)))

    if args.json:
        Path(args.json).write_text(json.dumps({
            "files": len(files), "bytes": total,
            "ext_count": dict(ext_count), "ext_bytes": dict(ext_bytes),
            "dir_count": dict(dir_count), "dir_bytes": dict(dir_bytes),
            "text_sample": seen, "keywords": keywords,
        }, indent=1))
    return 0


if __name__ == "__main__":
    sys.exit(main())
