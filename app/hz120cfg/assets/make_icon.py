#!/usr/bin/env python3
"""Derive the PS4 home-screen icon from the master art.

    python app/hz120cfg/assets/make_icon.py

icon0-source.jpg (any square size, e.g. 1024x1024 - the "PS4 120Hz Unlock"
art) -> icon0.png, 512x512 RGB, the size the PS4 expects for a homebrew tile.
The build copies icon0.png into sce_sys/ (see the Makefile). Needs Pillow (the
only tool here that does).
"""

from pathlib import Path

from PIL import Image, ImageFilter

HERE = Path(__file__).resolve().parent
SIZE = 512

src = HERE / "icon0-source.jpg"
dst = HERE / "icon0.png"

im = Image.open(src).convert("RGB")
if im.width != im.height:
    side = min(im.width, im.height)
    im = im.crop(((im.width - side) // 2, (im.height - side) // 2,
                  (im.width + side) // 2, (im.height + side) // 2))
im = im.resize((SIZE, SIZE), Image.LANCZOS)
im = im.filter(ImageFilter.UnsharpMask(radius=1.2, percent=55, threshold=2))
im.save(dst, optimize=True)
print(f"{src.name} {Image.open(src).size} -> {dst.name} {im.size} {dst.stat().st_size} B")
