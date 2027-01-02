#!/usr/bin/env python3
"""Render the settings app's screen on the PC, without a console.

Compiles the app's own drawing code (src/ui.c, src/gfx.c, src/font.c) for
Windows with clang in freestanding mode, links it against the tiny host in
tools/preview/host.c (no C runtime, kernel32 only) and runs it to dump the
framebuffer as PPM. The icons are cropped from a reference screenshot when
logs/ref/games.jpg is there, otherwise generated patterns are used; titles
without an icon exercise the letter-tile fallback.

    python tools/uipreview.py
    python tools/uipreview.py --lang pt-BR    -> logs/previewN_pt-BR.png

Output: logs/preview1.png (cursor on the first card + a message, the tag row:
        PRESET AVAILABLE + PATCH NEEDED, PRESET AVAILABLE + PATCH DISABLED,
        PRESET APPLIED + PATCH ENABLED)
        logs/preview2.png (second page, no message)
        logs/preview3.png (nothing found, TV/plugin unknown)
        logs/preview4.png (a full list of STORE_MAX_TITLES cards, last page)
        logs/preview5.png (the update prompt: offer)
        logs/preview6.png (the update prompt: download progress)
        logs/preview7.png (the update prompt: result)
        logs/preview8.png (the patch prompt: patch on the console but off)
        logs/preview9.png (the patch prompt: patch has to be downloaded first)
        logs/preview10.png (the patch prompt: the download's busy panel)
        logs/preview_order.txt (the preview's titles sorted the way the app
        sorts them - order.c is compiled into this build and checks itself
        against a table of cases first, exiting non-zero if the rule breaks;
        sha256.c is built in too and checked against the FIPS 180-4 vectors,
        the same file that verifies a downloaded .prx / .pkg on the console)
"""

from __future__ import annotations

import argparse
import os
import re
import shutil
import subprocess
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
APP = ROOT / "app" / "hz120cfg" / "src"
PREVIEW = ROOT / "tools" / "preview"
WORK = ROOT / "logs" / "preview"
ICONS = ROOT / "logs" / "preview_icons"
REF = ROOT / "logs" / "ref" / "games.jpg"

SOURCES = [APP / "font.c", APP / "gfx.c", APP / "padart.c", APP / "ui.c",
           APP / "lang.c", APP / "lang_tab.c",
           APP / "order.c", APP / "sha256.c", PREVIEW / "host.c", PREVIEW / "preview.c"]

CFG = (APP / "config.h").read_text()


def cfg_int(name: str) -> int:
    """A plain number out of config.h - the tile grid lives there, not here."""
    m = re.search(rf"^#define\s+{name}\s+(\d+)", CFG, re.M)
    if m is None:
        raise SystemExit(f"config.h: #define {name} is not a plain number")
    return int(m.group(1))


ICON_PX = cfg_int("ICON_PX")
ICON_TIDS = ["APOL00004", "BLUR00001", "CHTM00777", "CONT00002", "CUSA00960",
             "CUSA01765", "CUSA02290", "CUSA02947", "CUSA03291"]
# tile top-left of each of those in the 1920x1080 reference screenshot, worked
# out from config.h so the crops follow a layout change
_COLS = cfg_int("LAY_COLS")
_STEP_X = cfg_int("LAY_TILE_W") + cfg_int("LAY_GAP_X")
_STEP_Y = cfg_int("LAY_TILE_H") + cfg_int("LAY_GAP_Y")
REF_TILES = [(cfg_int("LAY_MARGIN_X") + (i % _COLS) * _STEP_X,
              cfg_int("LAY_GRID_Y") + (i // _COLS) * _STEP_Y)
             for i in range(len(ICON_TIDS))]

KERNEL32_DEF = """LIBRARY kernel32.dll
EXPORTS
CreateFileA
WriteFile
ReadFile
CloseHandle
ExitProcess
"""


def prepare_icons() -> None:
    from PIL import Image

    ICONS.mkdir(parents=True, exist_ok=True)
    ref = Image.open(REF).convert("RGB") if REF.exists() else None
    for i, tid in enumerate(ICON_TIDS):
        raw = ICONS / f"{tid}.raw"
        if i >= 6:
            # leave the last row without icons: they show the letter tiles
            raw.unlink(missing_ok=True)
            continue
        if ref is not None:
            x, y = REF_TILES[i]
            x += cfg_int("TILE_ICON_X")
            y += cfg_int("TILE_ICON_Y")
            tile = ref.crop((x, y, x + ICON_PX, y + ICON_PX))
        else:
            tile = Image.new("RGB", (ICON_PX, ICON_PX), (40, 70, 130))
            px = tile.load()
            for yy in range(ICON_PX):
                for xx in range(ICON_PX):
                    px[xx, yy] = ((xx * 3 + i * 40) % 200, (yy * 2) % 200, 120 + i * 10)
        px = tile.load()
        buf = bytearray()
        for yy in range(ICON_PX):
            for xx in range(ICON_PX):
                r, g, b = px[xx, yy]
                buf += bytes((b, g, r, 255))          # 0xAARRGGBB, little endian
        raw.write_bytes(bytes(buf))
        print(f"  icon {tid}: {len(buf)} bytes")


def find_tools() -> tuple[Path, Path]:
    clang = shutil.which("clang")
    if not clang:
        raise SystemExit("clang not on PATH - see docs/build.md")
    bindir = Path(clang).parent
    lld = bindir / "lld-link.exe"
    dlltool = bindir / "llvm-dlltool.exe"
    if not lld.exists():
        lld = Path(shutil.which("lld-link") or lld)
    if not dlltool.exists():
        dlltool = Path(shutil.which("llvm-dlltool") or dlltool)
    if not lld.exists() or not dlltool.exists():
        raise SystemExit(f"lld-link / llvm-dlltool not found next to {clang}")
    return lld, dlltool


def run(cmd: list[str]) -> None:
    print("  " + " ".join(str(c) for c in cmd))
    r = subprocess.run(cmd, cwd=str(ROOT), capture_output=True, text=True,
                       encoding="utf-8", errors="replace")
    if r.stdout.strip():
        print(r.stdout.rstrip())
    if r.returncode != 0:
        print(r.stderr.rstrip())
        raise SystemExit(f"failed: {cmd[0]}")


def main() -> int:
    ap = argparse.ArgumentParser()
    ap.add_argument("--lang", metavar="TAG",
                    help="draw the screens in the language of lang/<TAG>.txt "
                         "(pt-BR, de, ...); the PNGs are named previewN_<TAG>.png")
    tag = ap.parse_args().lang
    suffix = f"_{tag}" if tag else ""

    WORK.mkdir(parents=True, exist_ok=True)
    print("uipreview: icons")
    prepare_icons()

    lld, dlltool = find_tools()
    def_file = WORK / "kernel32.def"
    implib = WORK / "kernel32.lib"
    def_file.write_text(KERNEL32_DEF)
    run([str(dlltool), "-m", "i386:x86-64", "-d", str(def_file), "-l", str(implib)])

    clang = shutil.which("clang")
    objs = []
    for src in SOURCES:
        obj = WORK / (src.stem + ".obj")
        objs.append(obj)
        extra = [f'-DPREVIEW_LANG="{tag}"'] if tag and src.stem == "preview" else []
        run([clang, "--target=x86_64-pc-windows-msvc", "-O2", "-ffreestanding",
             "-fno-stack-protector", "-fno-builtin",
             "-isystem", str(PREVIEW / "include"), "-I", str(APP),
             "-I", str(ROOT / "common"),      # hzver.h, via config.h
             *extra, "-c", str(src), "-o", str(obj)])

    exe = WORK / "uipreview.exe"
    run([str(lld), "/nologo", "/entry:entry", "/subsystem:console", "/nodefaultlib",
         f"/out:{exe}", *[str(o) for o in objs], str(implib)])

    if not exe.exists():
        raise SystemExit("link produced no exe")
    print("uipreview: running")
    r = subprocess.run([str(exe)], cwd=str(ROOT), capture_output=True, text=True)
    if r.returncode != 0:
        print(r.stdout, r.stderr)
        raise SystemExit(f"preview exited {r.returncode}")

    from PIL import Image

    for n in (1, 2, 3, 4, 5, 6, 7, 8, 9, 10):
        ppm = ROOT / "logs" / f"preview{n}.ppm"
        if not ppm.exists():
            raise SystemExit(f"missing {ppm}")
        img = Image.open(ppm)
        out = ROOT / "logs" / f"preview{n}{suffix}.png"
        img.save(out)
        small = ROOT / "logs" / f"preview{n}_small{suffix}.png"
        img.resize((1152, 648), Image.LANCZOS).save(small)
        print(f"  {out.name}: {img.size} -> {small.name}")

    order = ROOT / "logs" / "preview_order.txt"
    if not order.exists():
        raise SystemExit(f"missing {order} - the order check in preview.c did not run")
    rows = order.read_text().splitlines()
    print(f"  {order.name}: {len(rows)} titles, {rows[0]!r} .. {rows[-1]!r}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
