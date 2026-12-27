#!/usr/bin/env python3
"""Build a GoldHEN game-patch XML from a list of eboot byte sites.

Input is the site list dt_sites.py writes from an eboot dump; output is a patch
file for /data/GoldHEN/patches/xml/<TITLE_ID>.xml. The format (as used by
illusionyy/PS-Game-Patch) is one <Patch> root holding the title ids and then one
<Metadata> per patch - the Cheat Manager lists them by `Name` and applies
exactly the ones switched on, so several variants can ship in one file.

    <Line Type="bytes" Address="0x00040ea5" Value="8988083c"/>

Address is relative to the module base, 0x400000 for the eboot, and the dump
this repo's plugin writes is mapped 1:1 with that, so the dump offset *is* the
Address. Value is the replacement bytes, lowercase hex.

Variants (`--variants`, default all three):

    full   every site: 1/60 -> 1/120 and 60.0 -> 120.0
    dt     only the 1/60 -> 1/120 sites
    fps    only the 60.0 -> 120.0 sites

Usage:
  python tools/mkpatch.py --title-id CUSAxxxxx --title "Game"
      --sites <sites.txt> --dump eboot-<TITLE_ID>.bin --out <TITLE_ID>.xml
  python tools/mkpatch.py --title-id CUSAxxxxx --title "Game" --sites <sites> --no-dump
  python tools/mkpatch.py --title-id ... --title ... --sites <sites> --no-dump
      --variants dt --out variant.xml
"""

from __future__ import annotations

import argparse
import struct
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

BASE = 0x400000
APPVER = "01.00"
APPELF = "eboot.bin"

VARIANTS = {
    "full": (
        "time step 1/120 + 120 fps ({n} sites)",
        "Every 1/60 becomes 1/120 and every 60.0 becomes 120.0, so the engine is "
        "told both the frame step and the tick rate of the new refresh.",
    ),
    "dt": (
        "1/60 -> 1/120 only ({n} sites)",
        "Only the frame step is halved; the 60.0 values (ticks per second) stay "
        "at 60. Isolates the frame step from the rate conversions.",
    ),
    "fps": (
        "60.0 -> 120.0 only ({n} sites)",
        "Only the ticks-per-second values are doubled; the frame step stays "
        "1/60. The other half of the split.",
    ),
}


def load_sites(path: Path) -> list[tuple[int, int, int, str, str]]:
    rows = []
    for line in path.read_text(encoding="utf-8").splitlines():
        parts = line.split(None, 4)
        if not parts:
            continue
        rows.append((int(parts[0], 16), int(parts[1], 16), int(parts[2], 16),
                     parts[3], parts[4] if len(parts) > 4 else ""))
    return rows


def check(dump: bytes, rows, kinds) -> list[str]:
    """The dump must still hold the old immediate at every site we keep."""
    bad = []
    for addr, old, _new, kind, _txt in rows:
        if kind not in kinds:
            continue
        off = addr - BASE
        have = struct.unpack_from("<I", dump, off)[0]
        if have != old:
            bad.append(f"0x{addr:x}: dump has {have:08x}, expected {old:08x}")
    return bad


def metadata(title: str, title_id: str, key: str, rows) -> str:
    if key == "custom":
        kinds = {r[3] for r in rows}
    else:
        kinds = {"dt", "fps"} if key == "full" else {key}
    n = sum(1 for r in rows if r[3] in kinds)
    name, note = (s.format(n=n) for s in VARIANTS[key])
    lines = "".join(
        f'            <Line Type="bytes" Address="0x{addr - BASE:08x}" '
        f'Value="{new.to_bytes(4, "little").hex()}"/>\n'
        for addr, _old, new, kind, _txt in rows if kind in kinds)
    return (
        f'    <Metadata Title="{title}"\n'
        f'              Name="{name}"\n'
        f'              Note="{note} ({n} line(s); TitleID {title_id})"\n'
        f'              Author="hz120"\n'
        f'              PatchVer="0.2"\n'
        f'              AppVer="{APPVER}"\n'
        f'              AppElf="{APPELF}">\n'
        f'        <PatchList>\n'
        f'{lines}'
        f'        </PatchList>\n'
        f'    </Metadata>\n')


def build(title: str, title_id: str, rows, keys) -> str:
    ids = "".join(f"        <ID>{t}</ID>\n" for t in title_id.split(","))
    body = "".join(metadata(title, title_id, k, rows) for k in keys)
    return (f'<?xml version="1.0" encoding="utf-8"?>\n'
            f"<Patch>\n"
            f"    <TitleID>\n{ids}    </TitleID>\n"
            f"{body}"
            f"</Patch>\n")


def main(argv: list[str]) -> int:
    ap = argparse.ArgumentParser(
        description=__doc__, formatter_class=argparse.RawDescriptionHelpFormatter)
    ap.add_argument("--sites", required=True, help="site list from dt_sites.py")
    ap.add_argument("--dump", default=None,
                    help="eboot dump to verify the sites against")
    ap.add_argument("--no-dump", action="store_true",
                    help="skip the dump check (no dump at hand)")
    ap.add_argument("--title-id", required=True,
                    help="title id (several, comma separated, for a multi-title "
                         "patch)")
    ap.add_argument("--title", required=True,
                    help="game name, written to the <Metadata Title=...>")
    ap.add_argument("--variants", default="full,dt,fps",
                    help="comma separated subset of: " + ", ".join(VARIANTS))
    ap.add_argument("--select", default=None,
                    help="only these site addresses (hex, comma separated) - "
                         "for bisecting one variant; needs --custom")
    ap.add_argument("--drop", default=None,
                    help="everything except these site addresses")
    ap.add_argument("--custom", default=None,
                    help="write one patch with this Name, built from the "
                         "--select/--drop subset")
    ap.add_argument("--custom-note", default=None)
    ap.add_argument("--out", default=None,
                    help="output file (default: <first title id>.xml)")
    args = ap.parse_args(argv)

    rows = load_sites(Path(args.sites))
    keys = [k.strip() for k in args.variants.split(",") if k.strip()]
    unknown = [k for k in keys if k not in VARIANTS]
    if unknown:
        print(f"error: unknown variant(s) {unknown}; pick from {list(VARIANTS)}")
        return 2

    if args.select or args.drop:
        if not args.custom:
            print("error: --select/--drop needs --custom \"<patch name>\"")
            return 2
        pick = {int(a, 16) for a in (args.select or "").split(",") if a.strip()}
        drop = {int(a, 16) for a in (args.drop or "").split(",") if a.strip()}
        rows = [r for r in rows if (not pick or r[0] in pick) and r[0] not in drop]
        if not rows:
            print("error: the subset is empty")
            return 2
        keys = ["custom"]
        VARIANTS["custom"] = (args.custom,
                              args.custom_note or "bisection subset")

    if args.dump:
        kinds = {"dt", "fps"} if "full" in keys else (
            {r[3] for r in rows} if "custom" in keys else set(keys))
        bad = check(Path(args.dump).read_bytes(), rows, kinds)
        if bad:
            print("refusing to write - the dump does not match the site list:")
            print("\n".join("  " + b for b in bad[:10]))
            return 1
    elif not args.no_dump:
        print("error: pass --dump to verify the sites, or --no-dump to skip")
        return 2

    xml = build(args.title, args.title_id, rows, keys)
    root = ET.fromstring(xml)                                # must parse
    counted = sum(len(m.findall("./PatchList/Line"))
                  for m in root.findall("Metadata"))
    expect = sum(1 for k in keys for r in rows
                 if r[3] in ({"dt", "fps"} if k == "full" else (
                     {x[3] for x in rows} if k == "custom" else {k})))

    out = Path(args.out or args.title_id.split(",")[0].strip() + ".xml")
    out.write_text(xml, encoding="utf-8", newline="\n")
    print(f"{out}: {counted} line(s) in {len(keys)} patch(es), {len(xml)} bytes")
    for m in root.findall("Metadata"):
        print(f"  {m.get('Name')}: {len(m.findall('./PatchList/Line'))} line(s)")
    if counted != expect:
        print(f"error: wrote {counted} lines, expected {expect}")
        return 1
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
