#!/usr/bin/env python3
"""Rasterise a TrueType font into fixed-size 1-bit glyph tables for the app.

The console has no text renderer we can rely on (and no FreeType in the
OpenOrbis toolchain), so the settings app ships pre-rasterised glyphs: one
table per text size, produced from Segoe UI on this PC.

The set is ASCII 0x20..0x7e plus Latin-1 Supplement 0xa0..0xff - what the UI
translations and the Western European game titles need (e a c n y ss ...).
The ranges are written into font.c as a small table (k_range) and gfx.c looks
every UTF-8 character up through font_glyph_index(). Accented capitals reach a
few rows higher than plain ASCII but still inside the ascent a cell already
keeps, so the cell heights - and every layout offset tuned to them - do not
move; the run prints the 'A' ink rows and checks them against k_cap_mid in
ui.c.

Each glyph is a row mask: `height` rows of 16-bit values, bit c = column c,
plus its pen advance and the x offset of the mask from the pen. The whole cell
height is the same for every glyph at a given size, so baselines line up
without any per-glyph metrics at run time.

Usage:  python tools/mkfont.py            -> rewrites app/hz120cfg/src/font.c
        python tools/mkfont.py --check    -> fails if font.c is not current
        python tools/mkfont.py --preview  -> also writes logs/font_preview.png
"""

import argparse
import os
import re
import sys

from PIL import Image, ImageDraw, ImageFont

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))
OUT_C = os.path.join(ROOT, 'app', 'hz120cfg', 'src', 'font.c')
UI_C = os.path.join(ROOT, 'app', 'hz120cfg', 'src', 'ui.c')
PREVIEW = os.path.join(ROOT, 'logs', 'font_preview.png')

# Code points in glyph-table order: ASCII, then Latin-1 Supplement. font.c
# carries the same ranges in k_range, so at run time glyph index = base + cp -
# first (font_glyph_index); a new block means a new entry here and nothing
# else in the app.
RANGES = [
    (0x20, 0x7E),      # ASCII
    (0xA0, 0xFF),      # Latin-1: a e i o u n c y ss AE OE AA ae oe aa ...
]
CODEPOINTS = [cp for first, last in RANGES for cp in range(first, last + 1)]
INDEX = {cp: i for i, cp in enumerate(CODEPOINTS)}
GLYPHS = len(CODEPOINTS)

WINFONTS = os.path.join(os.environ.get('WINDIR', r'C:\Windows'), 'Fonts')

# name, ttf, pixel size (em)
FONTS = [
    ('xs', 'segoeui.ttf', 20),      # top bar, pill captions
    ('s',  'segoeui.ttf', 24),      # title id, message line, page label
    ('sb', 'seguisb.ttf', 24),      # state lines, footer labels, app name
    ('m',  'seguisb.ttf', 27),      # card titles
    ('l',  'seguisb.ttf', 32),      # section heading
]
THR = 110


class Raster:
    def __init__(self, ttf, px, thr=THR):
        self.ttf = ttf
        self.px = px
        self.thr = thr
        self.font = ImageFont.truetype(os.path.join(WINFONTS, ttf), px)
        ascent, descent = self.font.getmetrics()
        self.cell_h = ascent + descent
        self.glyphs = []
        self._build()

    def _build(self):
        f = self.font
        boxes = {}
        min_y0 = 0
        max_y1 = 0
        for ch in CODEPOINTS:
            c = chr(ch)
            adv = int(round(f.getlength(c)))
            if ch == 0x20:
                adv = max(adv, 4)
            box = f.getbbox(c, anchor='ls')
            if box is None:
                box = (0, 0, 0, 0)
            boxes[ch] = (adv, box)
            min_y0 = min(min_y0, box[1])
            max_y1 = max(max_y1, box[3])
        # cell top keeps room for the tallest ascender, bottom for descenders
        self.top = -min_y0
        self.height = self.top + max_y1
        if self.height < self.cell_h:
            # The ink is shorter than the font's ascent+descent box: put the
            # baseline on the last row of that box - the layout offsets in
            # config.h are tuned to it - and let the cell grow downwards by
            # max_y1 rows. Without those rows the baseline would be the last
            # row of the cell and every descender ('y', 'g', 'p', 'Q' tail)
            # would be cut off at the baseline.
            self.top = self.cell_h
            self.height = self.cell_h + max_y1
        for ch in CODEPOINTS:
            adv, (x0, y0, x1, y1) = boxes[ch]
            xs = min(0, int(x0 // 1))
            xe = int(-(-x1 // 1))                     # ceil
            w = max(0, xe - xs)
            if w > 32:
                raise SystemExit('%s: glyph %r is %d px wide, max 32' % (self.ttf, chr(ch), w))
            rows = [0] * self.height
            if w > 0:
                img = Image.new('L', (w, self.height), 0)
                ImageDraw.Draw(img).text((-xs, self.top), chr(ch), font=f,
                                         fill=255, anchor='ls')
                p = img.load()
                for r in range(self.height):
                    m = 0
                    for cc in range(w):
                        if p[cc, r] >= self.thr:
                            m |= 1 << cc
                    rows[r] = m
            self.glyphs.append((0 if w == 0 else xs, w, adv, rows))
        # 'A' ink rows inside the cell and their middle: ui.c's k_cap_mid[]
        # and every layout offset were tuned to these, so main() prints them
        # and refuses to write a font that moves them (an accent taller than
        # the ascent the cell keeps would).
        (_, ay0, _, ay1) = boxes[0x41][1]
        self.cap_top = self.top + int(ay0 // 1)
        self.cap_bot = self.top + int(-(-ay1 // 1)) - 1
        self.cap_mid = (self.cap_top + self.cap_bot + 1) // 2


def c_comment(ch):
    if ch == 0x20:
        return 'space'
    if ch == 0x5C:
        return 'backslash'
    if ch == 0xA0:
        return 'nbsp'
    if ch == 0xAD:
        return 'soft hyphen'
    return chr(ch)


def emit(rasters):
    out = []
    w = out.append
    w('/* Generated by tools/mkfont.py - do not edit by hand.')
    w(' *')
    w(' * Segoe UI rasterised to 1-bit rows at the sizes the settings app draws:')
    for name, ttf, px in FONTS:
        w(' *   font_%-2s  %-12s %2d px' % (name, ttf, px))
    w(' *')
    w(' * A row is a 32 bit mask, bit c = column c (0 = left). Every glyph of one')
    w(' * size shares the cell height, so a single top-left origin is enough.')
    w(' *')
    w(' * The glyphs are ASCII 0x20..0x7e then Latin-1 0xa0..0xff, back to back;')
    w(' * k_range below lists those blocks again and font_glyph_index() is how')
    w(' * gfx.c turns a UTF-8 character into an index.')
    w(' *')
    w(' * Regenerate:  python tools/mkfont.py')
    w(' */')
    w('#include <stddef.h>')
    w('')
    w('#include "font.h"')
    w('')
    w('/* Glyphs per size table: the blocks of k_range, back to back. */')
    w('#define FONT_GLYPHS %d' % GLYPHS)
    w('')

    for (name, ttf, px), r in zip(FONTS, rasters):
        w('/* %s @ %d px: cell %d rows */' % (ttf, px, r.height))
        w('static const FontGlyph k_%s_glyph[FONT_GLYPHS] = {' % name)
        for i, (xo, gw, adv, _) in enumerate(r.glyphs):
            w('\t{ %3d, %2d, %3d }, /* 0x%04X %s */'
              % (xo, gw, adv, CODEPOINTS[i], c_comment(CODEPOINTS[i])))
        w('};')
        w('')
        w('static const uint32_t k_%s_rows[FONT_GLYPHS][%d] = {' % (name, r.height))
        for i, (_, _, _, rows) in enumerate(r.glyphs):
            hexes = ','.join('0x%08X' % v for v in rows)
            w('\t{ %s }, /* %s */' % (hexes, c_comment(CODEPOINTS[i])))
        w('};')
        w('')

    w('/* The code point blocks of the glyph tables, in table order: glyph index =')
    w(' * base + cp - first. Every size carries the same blocks. */')
    w('static const FontRange k_range[] = {')
    base = 0
    for first, last in RANGES:
        w('\t{ 0x%04X, 0x%04X, %3d }, /* %s */'
          % (first, last, base, c_comment(first) if last - first < 2 else
             '%d characters' % (last - first + 1)))
        base += last - first + 1
    w('};')
    w('')
    w('int font_glyph_index(uint32_t cp)')
    w('{')
    w('\tint i;')
    w('')
    w('\tfor (i = 0; i < (int)(sizeof(k_range) / sizeof(k_range[0])); i++)')
    w('\t\tif (cp >= k_range[i].first && cp <= k_range[i].last)')
    w('\t\t\treturn (int)k_range[i].base + (int)(cp - k_range[i].first);')
    w("\treturn '?' - 0x20;      /* the one glyph every string falls back to */")
    w('}')
    w('')
    w('static const Font k_fonts[FONT_COUNT] = {')
    for (name, _, _), r in zip(FONTS, rasters):
        w('\t{ %d, k_%s_glyph, &k_%s_rows[0][0] },' % (r.height, name, name))
    w('};')
    w('')
    w('const Font *font_get(int size)')
    w('{')
    w('\tif (size < 0 || size >= FONT_COUNT)')
    w('\t\treturn NULL;')
    w('\treturn &k_fonts[size];')
    w('}')
    w('')
    return '\n'.join(out)


def preview(rasters):
    """Draw the generated bitmasks (not PIL text) so the masks themselves show."""
    pad = 20
    samples = ['PS4 120HZ UNLOCK  -  58 FOUND', 'CUSA03041  THE LAST OF US PART II',
               '120 HZ ON (THIS TV)  CAP 40 FPS  1234567890 abcdefghijklm',
               u'A\u00c7\u00c3O  CONFIGURA\u00c7\u00c3O  \u00d1AND\u00da  \u00c4\u00d6\u00dc\u00df  '
               u'\u00c9\u00c8\u00ca\u00cb  \u00bfQU\u00c9?  \u00a1S\u00cd!  \u00c5\u00d8\u00c6  '
               u'\u00e0\u00e2\u00ea\u00f4\u00fb\u00ef\u00fc']
    total_h = pad
    for r in rasters:
        total_h += r.height * len(samples) + pad
    img = Image.new('RGB', (1280, total_h), (0x0F, 0x12, 0x1B))
    px = img.load()
    y = pad
    for r in rasters:
        for s in samples:
            x = pad
            for ch in s:
                idx = INDEX.get(ord(ch), INDEX[ord('?')])
                xo, gw, adv, rows = r.glyphs[idx]
                for rr in range(r.height):
                    m = rows[rr]
                    for cc in range(gw):
                        if m & (1 << cc):
                            px[x + xo + cc, y + rr] = (0xE9, 0xF0, 0xFC)
                x += adv
                if x > 1250:
                    break
            y += r.height
        y += pad
    os.makedirs(os.path.dirname(PREVIEW), exist_ok=True)
    img.save(PREVIEW)
    return PREVIEW


def cap_mid_ui():
    """k_cap_mid[] as ui.c draws with it: the offsets tuned to the font."""
    txt = open(UI_C, encoding='utf-8').read()
    m = re.search(r'k_cap_mid\[FONT_COUNT\]\s*=\s*\{([^}]*)\}', txt)
    if m is None:
        raise SystemExit('%s: k_cap_mid[] not found - the layout changed shape'
                         % UI_C)
    return [int(v) for v in m.group(1).replace(',', ' ').split()]


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--preview', action='store_true')
    ap.add_argument('--check', action='store_true',
                    help='write nothing, fail if font.c is not what this makes')
    ap.add_argument('--out', default=OUT_C)
    args = ap.parse_args()

    rasters = [Raster(ttf, px) for _, ttf, px in FONTS]
    for (name, ttf, px), r in zip(FONTS, rasters):
        print('%-3s %-12s %2dpx  cell %d rows  glyphs %d  A rows %d..%d mid %d'
              % (name, ttf, px, r.height, len(r.glyphs),
                 r.cap_top, r.cap_bot, r.cap_mid))

    # The cell geometry is what ui.c's k_cap_mid[] and config.h's offsets were
    # tuned to: a glyph set that moves 'A' inside its cell (an accent taller
    # than the ascent the cell keeps) needs those numbers revisited first.
    want = [r.cap_mid for r in rasters]
    have = cap_mid_ui()
    if want != have:
        raise SystemExit('cap-mid moved: ui.c has %s, this font makes %s - '
                         'update k_cap_mid[] in ui.c and check the layout with '
                         'tools/uipreview.py before regenerating' % (have, want))

    text = emit(rasters)
    if args.check:
        try:
            cur = open(args.out, encoding='utf-8', newline='').read()
        except OSError:
            cur = None
        if cur == text:
            print('%s is current (%d glyphs x %d sizes)'
                  % (args.out, GLYPHS, len(FONTS)))
            return 0
        print('%s is NOT current - run: python tools/mkfont.py' % args.out)
        return 1
    with open(args.out, 'w', encoding='utf-8', newline='\n') as f:
        f.write(text)
    print('wrote %s (%d bytes)' % (args.out, len(text)))
    if args.preview:
        print('preview %s' % preview(rasters))
    return 0


if __name__ == '__main__':
    sys.exit(main())
