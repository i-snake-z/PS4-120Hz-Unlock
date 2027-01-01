#!/usr/bin/env python3
"""Check the GoldHEN half of a preset: games/<TITLE_ID>/<TITLE_ID>.xml.

Some titles only reach 120 Hz with a GoldHEN patch in front of them, and
games/<TITLE_ID>/<TITLE_ID>.ini names the patch it needs with `patchname=` (plus
`gamever=` for the APP_VER it was measured on). When the user presses Triangle
on the card the app writes the ini half first and then offers to put the patch
in place: it copies this folder's xml to /data/GoldHEN/patches/xml/<TID>.xml and
writes "1" to /data/GoldHEN/patches/settings/0x<hash>.txt (app/hz120cfg/src/
goldpatch.c). This script checks, on the PC and without a console, everything
that has to hold before that can work:

  - the xml is the title's: its <TitleID><ID> list names the folder's id, and it
    is not bigger than the app's buffer (GH_XML_MAX - 1 bytes);
  - every `patchname=` of the sibling .ini is a <Metadata Name=...> in the xml
    for the right version (`gamever=`, or "mask" - GoldHEN's word for a patch
    that applies to every version; with no gamever= at all the app takes the
    first entry of that name, so this script does too and says so);
  - GoldHEN's settings-file name, djb2 (64 bit) over Title + Name + AppVer +
    "/data/GoldHEN/patches/xml/<TID>.xml" + AppElf, the way Itemzflow's
    patcher.cpp computes it;
  - with --host, the console's own copy of that xml and its settings folder are
    compared too: the hash file has to be one GoldHEN has written (that is what
    proves the formula), and a repo xml that differs from the console's is
    reported with both sizes.

    python tools/ghpatch.py                  # every games/<TID>/ with an xml
    python tools/ghpatch.py --check          # exit 1 if anything is wrong
    python tools/ghpatch.py CUSA03041 ...    # only those titles
    python tools/ghpatch.py --host 192.168.1.92 --port 2121 --check

An .ini with no patchname= is a complete preset (the app never asks about a
patch for it) and is left alone; a folder with an xml but no patchname= is
reported, because then the xml is dead weight on the repo.
"""
from __future__ import annotations

import io
import sys
import xml.etree.ElementTree as ET
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
sys.path.insert(0, str(ROOT / "tools"))
import mkgames  # noqa: E402  (parse_ini: the same rules the app uses)

GAMES = ROOT / "games"

# config.h GH_XML_DIR/GH_SET_DIR and goldpatch.h GH_PATCH_XML/GH_PATCH_SETTING:
# the hash covers the path the console opens the xml with, and the settings file
# is named after the same number.
CONSOLE_XML = "/data/GoldHEN/patches/xml/{tid}.xml"
CONSOLE_SET = "/data/GoldHEN/patches/settings"
XML_MAX = 512 * 1024 - 1          # GH_XML_MAX - 1: gp_read's NUL stays in it


def djb2(s: str) -> int:
    """goldpatch.c djb2(): h = h * 33 ^ c, over the string's bytes."""
    h = 5381
    for ch in s:
        h = (h * 33) ^ ord(ch)
        h &= 0xFFFFFFFFFFFFFFFF
    return h


def patch_hash(tid: str, m: dict) -> int:
    key = (m.get("Title", "") + m.get("Name", "") + m.get("AppVer", "") +
           CONSOLE_XML.format(tid=tid) + m.get("AppElf", ""))
    return djb2(key)


def metadata(raw: bytes) -> list[dict]:
    """Every <Metadata ...> tag, attributes as GoldHEN reads them."""
    root = ET.fromstring(raw)
    return [dict(e.attrib) for e in root.findall("Metadata")
            if "Name" in e.attrib]


def title_ids(raw: bytes) -> list[str]:
    """The <TitleID><ID> list; empty when the document has none."""
    try:
        root = ET.fromstring(raw)
    except ET.ParseError:
        return []
    return [(e.text or "").strip() for e in root.findall("./TitleID/ID")]


def pick(metas: list[dict], name: str, ver: str) -> tuple[dict | None, str]:
    """gh_patch_scan()'s rule: Name matches, AppVer == ver or "mask"."""
    cands = [m for m in metas if m.get("Name", "").casefold() == name.casefold()]
    if not cands:
        return None, "no <Metadata Name=...> by that name"
    if ver == "":
        return cands[0], "no gamever= - the app takes the first of that name"
    for m in cands:
        if m.get("AppVer", "") == ver:
            return m, ""
    for m in cands:
        if m.get("AppVer", "") == "mask":
            return m, f"AppVer=mask (the xml has no {ver} entry of that name)"
    vers = ", ".join(sorted({m.get("AppVer", "?") for m in cands}))
    return None, f"only for AppVer {vers}"


def console_check(tid: str, raw: bytes, hashes: list[str], host: str, port: int,
                  notes: list[str]) -> None:
    """Compare the repo's xml and its hashes with the console's own copies."""
    import deploy  # noqa: E402  (FTP: only needed when --host is given)

    ftp = deploy.connect(host, port)
    try:
        try:
            buf = io.BytesIO()
            ftp.retrbinary(f"RETR {CONSOLE_XML.format(tid=tid)}", buf.write)
            theirs = buf.getvalue()
        except Exception:
            notes.append("console has no copy of the xml")
            theirs = None
        if theirs is not None and theirs != raw:
            notes.append(f"console's xml differs from the repo's ({len(theirs)} "
                         f"vs {len(raw)} bytes) - the app keeps it as "
                         f"{tid}.xml.bak before replacing it")
        try:
            have = {Path(p).name for p in ftp.nlst(CONSOLE_SET)}
        except Exception:
            notes.append("console has no patches/settings folder yet")
            have = set()
        for name in hashes:
            if name not in have:
                notes.append(f"{name} is not in the console's settings folder "
                             f"(GoldHEN writes one per patch of a loaded xml)")
    finally:
        ftp.quit()


def check(tid: str, host: str | None, port: int, failures: list[str]) -> None:
    folder = GAMES / tid
    ini, xml = folder / f"{tid}.ini", folder / f"{tid}.xml"
    raw = xml.read_bytes()
    cfg = mkgames.parse_ini(ini.read_text(encoding="utf-8", errors="replace"))
    ver, patches = cfg["gamever"], cfg["patches"]
    notes: list[str] = []

    if len(raw) > XML_MAX:
        failures.append(f"{tid}: {tid}.xml is {len(raw)} bytes, the app refuses "
                        f"more than {XML_MAX} (GH_XML_MAX)")
    ids = title_ids(raw)
    if not ids:
        notes.append("no <TitleID><ID> list - the file name is the id, but "
                     "GoldHEN may not load it")
    elif tid not in ids:
        failures.append(f"{tid}: {tid}.xml is for {', '.join(ids)} - the app "
                        f"refuses it (GH_ERR_TID)")
    metas = metadata(raw)
    if not metas:
        failures.append(f"{tid}: {tid}.xml has no <Metadata> entry")
        return
    print(f"{tid}: {xml.relative_to(ROOT)}: {len(raw)} bytes, {len(metas)} "
          f"patch(es), gamever={ver or '-'}, patchname="
          f"{'; '.join(patches) or '-'}")
    if not patches:
        notes.append("no patchname= in the .ini - the app never offers this xml")

    hashes: list[str] = []
    for name in patches[:mkgames.MAX_PATCHES]:
        m, why = pick(metas, name, ver)
        if m is None:
            failures.append(f"{tid}: patchname '{name}' - {why}")
            continue
        h = patch_hash(tid, m)
        fname = f"0x{h:016x}.txt"
        hashes.append(fname)
        if why:
            notes.append(f"'{name}': {why}")
        print(f"  {name!r} AppVer={m.get('AppVer', '?')} "
              f"Title={m.get('Title', '?')!r} Elf={m.get('AppElf', '?')} -> {fname}")
    for name in patches[mkgames.MAX_PATCHES:]:
        notes.append(f"patchname '{name}' is past the app's {mkgames.MAX_PATCHES} "
                     f"and never read")

    if host and hashes:
        console_check(tid, raw, hashes, host, port, notes)
    for n in notes:
        print(f"  note: {n}")


def main() -> int:
    args = sys.argv[1:]
    host, port = None, 2121
    want: list[str] = []
    i = 0
    while i < len(args):
        a = args[i]
        if a == "--check":
            pass
        elif a == "--host":
            i += 1
            host = args[i]
        elif a == "--port":
            i += 1
            port = int(args[i])
        else:
            want.append(a)
        i += 1

    tids = want or sorted(d.name for d in GAMES.iterdir() if d.is_dir())
    failures: list[str] = []
    seen = 0
    for tid in tids:
        xml = GAMES / tid / f"{tid}.xml"
        if not xml.exists():
            if want:
                failures.append(f"{tid}: {xml.relative_to(ROOT)} does not exist")
            continue
        seen += 1
        try:
            check(tid, host, port, failures)
        except ET.ParseError as exc:
            failures.append(f"{tid}: {tid}.xml does not parse: {exc}")

    if seen == 0 and not failures:
        print("no games/<TITLE_ID>/<TITLE_ID>.xml in the repo - nothing to check")
    for f in failures:
        print(f"error: {f}")
    if failures:
        return 1
    print(f"{seen} xml file(s) checked, no errors")
    return 0


if __name__ == "__main__":
    sys.exit(main())
