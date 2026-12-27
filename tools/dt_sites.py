#!/usr/bin/env python3
"""Find the frame-step immediates in an eboot dump.

A title that advances its engine by a fixed 1/60 s per presented frame keeps
that time base in its code as immediates, written into member initialisers all
over the eboot:

    mov dword ptr [rbx + 0x28], 0x3c888889      ; 1/60
    mov dword ptr [rdi + 0x1bc], 0x42700000     ; 60.0
    movabs rcx, 0x426fffff3c888889              ; 60.0 and 1/60 packed

This walks the code segment for those immediates, keeps only ones that sit
inside a well-formed instruction, and writes one line per site:

    <va> <old> <new> <kind> <mnemonic operands>

`old`/`new` are the 32-bit immediates before and after the 120 Hz rewrite
(1/60 -> 1/120, 60.0 -> 120.0); `kind` is `dt` or `fps`. mkpatch.py turns that
list into the GoldHEN XML.

Usage:
  python tools/dt_sites.py --dump eboot-<TITLE_ID>.bin
  python tools/dt_sites.py --dump eboot-<TITLE_ID>.bin --groups
  python tools/dt_sites.py --dump eboot-<TITLE_ID>.bin --out <TITLE_ID>.sites.txt
"""

from __future__ import annotations

import argparse
import struct
import sys
from pathlib import Path

import capstone

BASE = 0x400000          # where the eboot's first segment is mapped
SWAP = {
    0x3C888889: (0x3C088889, "dt"),    # 1/60  -> 1/120
    0x42700000: (0x42F00000, "fps"),   # 60.0  -> 120.0
}


def hits_of(buf: bytes, val: int) -> list[int]:
    pat = struct.pack("<I", val)
    out, i = [], buf.find(pat)
    while i != -1:
        out.append(i)
        i = buf.find(pat, i + 1)
    return out


def scan(buf: bytes, code_end: int) -> list[tuple[int, int, int, str, str]]:
    md = capstone.Cs(capstone.CS_ARCH_X86, capstone.CS_MODE_64)
    md.detail = True
    rows = []
    for val, (new, kind) in SWAP.items():
        for off in hits_of(buf, val):
            addr = BASE + off
            if addr >= code_end:
                continue                       # data / unwind tables, not code
            ins = None
            for back in range(8, 0, -1):
                start = addr - back
                got = list(md.disasm(buf[start - BASE:start - BASE + 16], start,
                                     count=1))
                if got and got[0].address <= addr < got[0].address + got[0].size:
                    ins = got[0]
                    break
            if ins is None:
                continue
            imm_ok = any(
                op.type == capstone.x86.X86_OP_IMM and (op.imm & 0xFFFFFFFF) == val
                for op in ins.operands
            )
            if not imm_ok:
                continue
            rows.append((addr, val, new, kind, f"{ins.mnemonic} {ins.op_str}"))
    rows.sort()
    return rows


def func_start(buf: bytes, site: int) -> int:
    """Start of the function that holds `site`: the byte after the previous
    ret and its alignment padding (the compiler pads functions, not with int3).
    """
    pad = {0x90, 0x66, 0x2E, 0x0F, 0x1F, 0x84, 0x00, 0xCC}
    for va in range(site - 1, max(BASE, site - 0x4000), -1):
        if buf[va - BASE] != 0xC3:
            continue
        nxt = va + 1
        while nxt < site and buf[nxt - BASE] in pad:
            nxt += 1
        if nxt < site:
            return nxt
    return site


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--dump", required=True,
                    help="eboot dump written by the plugin "
                         "(/data/hz120/eboot-<TITLE_ID>.bin)")
    ap.add_argument("--out", default=None,
                    help="write the site list here (default: print only)")
    ap.add_argument("--code-end", default=None,
                    help="stop scanning here (hex VA, default: end of the dump); "
                         "set it to the end of the code segment if a title keeps "
                         "look-alike constants in data")
    ap.add_argument("--groups", action="store_true",
                    help="also list the sites grouped by the function that "
                         "initialises them (the unit a bisection patches)")
    args = ap.parse_args(argv)

    buf = Path(args.dump).read_bytes()
    code_end = int(args.code_end, 16) if args.code_end else BASE + len(buf)
    rows = scan(buf, code_end)
    ndt = sum(1 for r in rows if r[3] == "dt")
    print(f"{len(rows)} site(s): {ndt} dt (1/60), {len(rows) - ndt} fps (60.0)")
    for addr, old, new, kind, txt in rows:
        print(f"  0x{addr:x}  {old:08x} -> {new:08x}  {kind:3s}  {txt}")

    if args.groups:
        groups: dict[int, list] = {}
        for addr, _o, _n, kind, _t in rows:
            groups.setdefault(func_start(buf, addr), []).append((addr, kind))
        print(f"\n== {len(groups)} initialiser function(s)")
        for func in sorted(groups):
            items = groups[func]
            print(f"  0x{func:x}: {len(items)} site(s)  "
                  + ", ".join(f"0x{a:x}({k})" for a, k in items))

    if args.out:
        out = Path(args.out)
        out.write_text(
            "".join(f"0x{a:x} {o:08x} {n:08x} {k} {t}\n" for a, o, n, k, t in rows),
            encoding="utf-8", newline="\n")
        print(f"written {out} ({out.stat().st_size} B)")
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
