#!/usr/bin/env python3
"""PE inventory for the Incoming decompilation intake.

Stdlib only. Parses a PE32/PE32+ file without executing it and reports:
headers, sections, imports, exports, debug-directory (PDB) paths, and
printable strings with virtual addresses. Source-path strings (.c/.cpp/.h)
are listed separately: they are the primary evidence for the original
source-file layout the clean C tree mirrors.

Usage: pe_inventory.py <file.exe> [--json out.json] [--strings out.tsv]
"""
import argparse
import hashlib
import json
import re
import struct
import sys
from pathlib import Path


def u16(b, o):
    return struct.unpack_from("<H", b, o)[0]


def u32(b, o):
    return struct.unpack_from("<I", b, o)[0]


def cstr(b, o, limit=512):
    end = b.find(b"\0", o, o + limit)
    if end < 0:
        end = o + limit
    return b[o:end].decode("latin-1", "replace")


class PE:
    def __init__(self, data):
        self.data = data
        if data[:2] != b"MZ":
            raise ValueError("not an MZ executable")
        self.pe_off = u32(data, 0x3C)
        if data[self.pe_off:self.pe_off + 4] != b"PE\0\0":
            raise ValueError("no PE signature")
        coff = self.pe_off + 4
        self.machine = u16(data, coff)
        self.num_sections = u16(data, coff + 2)
        self.timestamp = u32(data, coff + 4)
        self.opt_size = u16(data, coff + 16)
        self.characteristics = u16(data, coff + 18)
        opt = coff + 20
        self.magic = u16(data, opt)
        self.is64 = self.magic == 0x20B
        self.entry_rva = u32(data, opt + 16)
        self.image_base = struct.unpack_from("<Q" if self.is64 else "<I",
                                             data, opt + (24 if self.is64 else 28))[0]
        self.section_alignment = u32(data, opt + 32)
        self.file_alignment = u32(data, opt + 36)
        self.size_of_image = u32(data, opt + 56)
        self.subsystem = u16(data, opt + 68)
        dd_base = opt + (112 if self.is64 else 96)
        self.dirs = []
        for i in range(16):
            rva, size = struct.unpack_from("<II", data, dd_base + i * 8)
            self.dirs.append((rva, size))
        self.sections = []
        sec_off = opt + self.opt_size
        for i in range(self.num_sections):
            o = sec_off + i * 40
            name = data[o:o + 8].split(b"\0")[0].decode("latin-1")
            vsize, vaddr, raw_size, raw_ptr = struct.unpack_from("<IIII", data, o + 8)
            chars = u32(data, o + 36)
            self.sections.append({
                "name": name, "vsize": vsize, "vaddr": vaddr,
                "raw_size": raw_size, "raw_ptr": raw_ptr,
                "characteristics": chars,
                "executable": bool(chars & 0x20000000),
                "writable": bool(chars & 0x80000000),
            })

    def rva_to_off(self, rva):
        for s in self.sections:
            span = max(s["vsize"], s["raw_size"])
            if s["vaddr"] <= rva < s["vaddr"] + span:
                return s["raw_ptr"] + (rva - s["vaddr"])
        if rva < self.sections[0]["raw_ptr"]:
            return rva
        return None

    def imports(self):
        rva, _ = self.dirs[1]
        if not rva:
            return {}
        off = self.rva_to_off(rva)
        result = {}
        thunk_size = 8 if self.is64 else 4
        ord_flag = 1 << (63 if self.is64 else 31)
        while True:
            oft, _, _, name_rva, ft = struct.unpack_from("<IIIII", self.data, off)
            if oft == 0 and name_rva == 0 and ft == 0:
                break
            dll = cstr(self.data, self.rva_to_off(name_rva))
            thunk_rva = oft or ft
            toff = self.rva_to_off(thunk_rva)
            funcs = []
            while True:
                if self.is64:
                    val = struct.unpack_from("<Q", self.data, toff)[0]
                else:
                    val = u32(self.data, toff)
                if val == 0:
                    break
                if val & ord_flag:
                    funcs.append("#%d" % (val & 0xFFFF))
                else:
                    noff = self.rva_to_off(val & 0x7FFFFFFF)
                    funcs.append(cstr(self.data, noff + 2))
                toff += thunk_size
            result[dll] = funcs
            off += 20
        return result

    def exports(self):
        rva, _ = self.dirs[0]
        if not rva:
            return []
        off = self.rva_to_off(rva)
        _, _, _, _, _, base, nfunc, nname, addr_funcs, addr_names, addr_ords = \
            struct.unpack_from("<IIHHIIIIIII", self.data, off)
        names = {}
        for i in range(nname):
            name_rva = u32(self.data, self.rva_to_off(addr_names) + i * 4)
            ordinal = u16(self.data, self.rva_to_off(addr_ords) + i * 2)
            names[ordinal] = cstr(self.data, self.rva_to_off(name_rva))
        out = []
        for i in range(nfunc):
            frva = u32(self.data, self.rva_to_off(addr_funcs) + i * 4)
            if frva:
                out.append({"ordinal": base + i, "rva": frva,
                            "name": names.get(i, "")})
        return out

    def debug_paths(self):
        rva, size = self.dirs[6]
        paths = []
        if not rva:
            return paths
        off = self.rva_to_off(rva)
        for i in range(size // 28):
            o = off + i * 28
            dtype = u32(self.data, o + 12)
            dsize = u32(self.data, o + 16)
            dptr = u32(self.data, o + 24)
            if dtype == 2 and dsize > 24:  # CodeView
                sig = self.data[dptr:dptr + 4]
                if sig in (b"RSDS", b"NB10"):
                    start = dptr + (24 if sig == b"RSDS" else 16)
                    paths.append(cstr(self.data, start, dsize))
        return paths

    def strings(self, min_len=4):
        out = []
        for s in self.sections:
            start, size = s["raw_ptr"], s["raw_size"]
            blob = self.data[start:start + size]
            for m in re.finditer(rb"[\x20-\x7e]{%d,}" % min_len, blob):
                va = self.image_base + s["vaddr"] + m.start()
                out.append((va, s["name"], m.group().decode("latin-1")))
            # UTF-16LE
            for m in re.finditer(rb"(?:[\x20-\x7e]\x00){%d,}" % min_len, blob):
                va = self.image_base + s["vaddr"] + m.start()
                out.append((va, s["name"],
                            m.group().decode("utf-16-le", "replace")))
        out.sort()
        return out


SOURCE_RE = re.compile(r"[\w:\\/.-]+\.(?:c|cpp|h|hpp|inl)\b", re.I)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument("file")
    ap.add_argument("--json")
    ap.add_argument("--strings")
    args = ap.parse_args()
    path = Path(args.file)
    data = path.read_bytes()
    pe = PE(data)
    imports = pe.imports()
    exports = pe.exports()
    strings = pe.strings()
    source_paths = sorted({m.group() for _, _, s in strings
                             for m in SOURCE_RE.finditer(s)})
    report = {
        "file": str(path),
        "size": len(data),
        "sha256": hashlib.sha256(data).hexdigest(),
        "machine": hex(pe.machine),
        "timestamp": pe.timestamp,
        "image_base": hex(pe.image_base),
        "entry_rva": hex(pe.entry_rva),
        "size_of_image": pe.size_of_image,
        "subsystem": pe.subsystem,
        "sections": pe.sections,
        "imports": {k: len(v) for k, v in imports.items()},
        "import_functions": imports,
        "exports": exports,
        "debug_paths": pe.debug_paths(),
        "string_count": len(strings),
        "source_paths": source_paths,
    }
    print("%s  %d bytes  sha256 %s" % (path.name, len(data), report["sha256"]))
    print("image_base %s entry_rva %s sections %d" %
          (report["image_base"], report["entry_rva"], len(pe.sections)))
    for s in pe.sections:
        print("  %-8s va=%08x vsize=%-8d raw=%-8d %s%s" %
              (s["name"], s["vaddr"], s["vsize"], s["raw_size"],
               "X" if s["executable"] else "-", "W" if s["writable"] else "-"))
    for dll, funcs in imports.items():
        print("import %-20s %d functions" % (dll, len(funcs)))
    print("exports %d, strings %d, debug paths %s" %
          (len(exports), len(strings), report["debug_paths"] or "none"))
    print("source paths in strings: %d" % len(source_paths))
    for p in source_paths[:80]:
        print("  " + p)
    if args.json:
        Path(args.json).write_text(json.dumps(report, indent=1))
    if args.strings:
        with open(args.strings, "w") as f:
            for va, sec, s in strings:
                f.write("%08x\t%s\t%s\n" % (va, sec, s.replace("\t", " ")))
    return 0


if __name__ == "__main__":
    sys.exit(main())
