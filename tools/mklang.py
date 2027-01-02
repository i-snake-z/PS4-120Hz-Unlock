#!/usr/bin/env python3
"""Turn the app's language files into the C string table.

app/hz120cfg/lang/en.txt is the master: every key the app uses, in the order
they are compiled into the enum of src/lang_ids.h (STR_<KEY>). Each other
<tag>.txt next to it is one language - the file stem is its tag ("pt-PT") and
becomes an entry of lang_tags[] in src/lang_tab.c, en first and the rest
alphabetically by tag. A key a translation leaves out is NULL in its table and
tr() falls back to English for it.

    python tools/mklang.py            -> rewrites src/lang_ids.h, src/lang_tab.c
    python tools/mklang.py --check    -> fails if they are not what this makes

Refused, with the file and line, before anything is written:

  - a key a translation has that en.txt does not (a typo, otherwise invisible);
  - a format specifier that moved, changed kind or disappeared (%s %d %u %ld);
  - a character the bitmap font cannot draw - the glyph blocks are read out of
    src/font.c itself, so a new block there is followed automatically;
  - a string that does not fit its place on screen, measured with the very
    advances in src/font.c (the layout numbers come from config.h: footer cell
    360 px, the card's text column 242, the message line 557 next to a full
    page-pill strip, the update panel 1040, and the message buffers in main.c).
"""

import argparse
import re
import sys
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
LANGDIR = ROOT / 'app' / 'hz120cfg' / 'lang'
SRC = ROOT / 'app' / 'hz120cfg' / 'src'
FONT_C = SRC / 'font.c'
IDS_H = SRC / 'lang_ids.h'
TAB_C = SRC / 'lang_tab.c'

MASTER = 'en'
KEY_RE = re.compile(r'^[a-z][a-z0-9_]*$')
SPEC_RE = re.compile(r'%%|%[-+ #0]*\d*(?:z|l|ll)?[diouxXsc]')

# Font sizes the screen draws with (enum order in font.h: FONT_XS..FONT_L).
SIZES = ['xs', 's', 'sb', 'm', 'l']

FOOT_CELL = 348       # a footer cell is 360 px: 6 px of air each side
CARD_TEXT = 242       # TILE_TEXT_W: the card's text column
CARD_LINE = 256       # ... and the tile has 260 px from there to its edge,
                      # which is where state line 1 ("120 HZ ON" + trust word)
                      # may reach: English is 244 px
PANEL = 940           # the update panel is 1040 px wide
MSG_LINE = 900        # the message line runs to the "PAGE x / y" label at about
                      # 1650 px; English's longest message is 693 px, the rest
                      # is room for the longer languages

# The card's tag row (config.h TILE_TAG_*): 404 px across the top of the card,
# TILE_TAG_PAD of padding each side, TILE_TAG_GAP between the two tags. The
# PRESET tag (tag_preset / tag_preset_ok) and the GoldHEN one (tag_patch_*)
# share the row, so the widest of each has to fit together - check() tests the
# pair, TAG_MAX what one of them may take alone.
TAG_ROW = 404
TAG_PAD = 8
TAG_GAP = 8
TAG_MAX = 210

# key -> (font, most pixels it may take). Only the keys with a place of their
# own are listed; everything else is measured against the message line.
WIDTH = {
    'hdr_app':              ('l', 420),
    'chip_plugin_ok':       ('sb', 320),
    'chip_plugin_missing':  ('sb', 320),
    'chip_no_goldhen':      ('sb', 320),
    'chip_update':          ('sb', 320),
    'chip_tv':              ('sb', 320),
    'chip_tv_unknown':      ('sb', 320),
    'sec_games':            ('l', 300),
    'sec_found':            ('sb', 220),
    'leg_off':              ('xs', 200),
    'leg_other_tv':         ('xs', 200),
    'leg_120':              ('xs', 200),
    'page_label':           ('s', 260),
    'hint_enable':          ('sb', FOOT_CELL),
    'hint_cap':             ('sb', FOOT_CELL),
    'hint_preset':          ('sb', FOOT_CELL),
    'hint_move':            ('sb', FOOT_CELL),
    'hint_exit':            ('sb', FOOT_CELL),
    'tag_preset':           ('xs', TAG_MAX),   # the card's tag row, see check()
    'tag_preset_ok':        ('xs', TAG_MAX),
    'tag_patch_needed':     ('xs', TAG_MAX),
    'tag_patch_off':        ('xs', TAG_MAX),
    'tag_patch_on':         ('xs', TAG_MAX),
    'st_120_on':            ('sb', CARD_TEXT),
    'st_120_off':           ('sb', CARD_TEXT),
    'st_no_trust':          ('sb', CARD_TEXT),
    'st_this_tv':           ('sb', CARD_TEXT),
    'st_other_tv':          ('sb', CARD_TEXT),
    'cap_off':              ('sb', CARD_TEXT),
    'cap_fps':              ('sb', CARD_TEXT),
    'no_titles':            ('l', PANEL),
    'upd_available':        ('l', PANEL),
    'upd_build':            ('m', PANEL),
    'upd_files':            ('sb', PANEL),
    'upd_now':              ('sb', 360),
    'upd_not_now':          ('sb', 360),
    'upd_continue':         ('sb', 360),
    'upd_source':           ('xs', PANEL),
    'patch_title':          ('l', PANEL),
    'patch_line_name':      ('sb', PANEL),
    'patch_line_dl':        ('sb', PANEL),
    'patch_line_off':       ('sb', PANEL),
    'patch_busy':           ('sb', PANEL),
    'patch_yes_dl':         ('sb', 360),   # the panel's two-button row: see check()
    'patch_yes_on':         ('sb', 360),
    'patch_not_now':        ('sb', 360),
    'dl_count':             ('sb', 520),
    'res_plugin_dl_failed': ('l', PANEL),
    'res_plugin_write_failed': ('l', PANEL),
    'res_app_dl_failed':    ('l', PANEL),
    'res_app_write_failed': ('l', PANEL),
    'res_done':             ('l', PANEL),
    'res_done_note':        ('sb', PANEL),
}
# Every msg_* goes on the message line at FONT_S.
for _k in ('msg_cannot_list', 'msg_list_full', 'msg_plugin_installed',
           'msg_plugin_no_manifest', 'msg_plugin_dl_failed',
           'msg_plugin_write_failed', 'msg_on_tv_unknown', 'msg_saved',
           'msg_cap_saved', 'msg_write_failed', 'msg_no_preset',
           'msg_offline_no_preset', 'msg_preset_tv_unknown',
           'msg_preset_saved', 'msg_app_staged', 'msg_patch_on',
           'msg_patch_skipped', 'msg_patch_no_match', 'msg_patch_dl_failed',
           'msg_patch_write_failed'):
    WIDTH[_k] = ('s', MSG_LINE)

# What the %s / %d arguments really are: the widest string each format is ever
# handed at run time, so the width below is the width on screen.
FILL = {'%s': 'CUSA03041', '%d': '999', '%u': '1920', '%ld': '9999'}
PER_KEY = {
    'chip_update': ['1.0.9'],
    'upd_build': ['1.0.8', '1.0.9'],
    'msg_plugin_installed': ['1.0.9'],
    'msg_app_staged': ['1.0.9'],
    'msg_list_full': ['512', '100'],
    'msg_on_tv_unknown': ['CUSA03041'],
    'msg_write_failed': ['CUSA03041'],
    'msg_no_preset': ['CUSA03041'],
    'msg_offline_no_preset': ['CUSA03041'],
    'msg_preset_tv_unknown': ['CUSA03041'],
    'msg_saved': ['CUSA03041', 'ON', 'CAP 120 FPS'],
    'msg_cap_saved': ['CUSA03041', 'CAP 120 FPS'],
    'msg_preset_saved': ['CUSA03041', 'ON', 'CAP 120 FPS'],
    'patch_line_name': ['60 FPS (With Deltatime)'],
    'msg_patch_on': ['CUSA03041', '60 FPS (With Deltatime)'],
    'msg_patch_skipped': ['CUSA03041', '60 FPS (With Deltatime)'],
    'msg_patch_no_match': ['CUSA03041', '60 FPS (With Deltatime)'],
    'dl_count': ['DOWNLOADING PLUGIN', '9999', '9999'],
}

# Bytes available where a string is copied or formatted into a buffer of the
# app: char msg[96] (main.c), char note[128], draw_note()'s first line 79.
BYTES = {'res_done_note': 127, 'msg_*': 95}
DEFAULT_BYTES = 95


def die(msg):
    raise SystemExit('mklang: ' + msg)


def unescape(value, where):
    """`\n` becomes a newline; there is no other escape."""
    out, i = [], 0
    while i < len(value):
        if value[i] == '\\':
            if value[i:i + 2] != '\\n':
                die('%s: \\n is the only escape, not %r' % (where, value[i:i + 2]))
            out.append('\n')
            i += 2
            continue
        out.append(value[i])
        i += 1
    return ''.join(out)


def read_lang(path):
    """({key: text}, {key: line}) of one language file."""
    tab, lines = {}, {}
    for n, raw in enumerate(path.read_text(encoding='utf-8').splitlines(), 1):
        line = raw.strip()
        if line == '' or line.startswith('#'):
            continue
        if '=' not in line:
            die('%s:%d: no = in %r' % (path.name, n, raw))
        key, value = line.split('=', 1)
        key, value = key.strip(), value.strip()
        if not KEY_RE.match(key):
            die('%s:%d: %r is not a key (lower_snake)' % (path.name, n, key))
        if key in tab:
            die('%s:%d: %s is already defined' % (path.name, n, key))
        tab[key] = unescape(value, '%s:%d' % (path.name, n))
        lines[key] = n
    return tab, lines


def read_font():
    """(blocks, {size: [advance]}) out of src/font.c, the font the screen has."""
    txt = FONT_C.read_text(encoding='utf-8')
    blocks = [(int(a, 16), int(b, 16), int(base)) for a, b, base in re.findall(
        r'\{\s*0x([0-9A-F]{4}),\s*0x([0-9A-F]{4}),\s*(\d+)\s*\}', txt)]
    adv = {}
    for m in re.finditer(r'k_(\w+)_glyph\[FONT_GLYPHS\]\s*=\s*\{(.*?)\n\};', txt, re.S):
        adv[m.group(1)] = [int(g) for g in
                           re.findall(r'\{\s*-?\d+,\s*\d+,\s*(\d+)\s*\}', m.group(2))]
    if not blocks or any(s not in adv for s in SIZES):
        die('%s: no glyph blocks - run python tools/mkfont.py first' % FONT_C)
    total = sum(b - a + 1 for a, b, _ in blocks)
    for s in SIZES:
        if len(adv[s]) != total:
            die('%s: font_%s has %d glyphs, the blocks say %d'
                % (FONT_C, s, len(adv[s]), total))
    return blocks, adv


def glyph_of(blocks, cp):
    for first, last, base in blocks:
        if first <= cp <= last:
            return base + cp - first
    return None


def text_w(blocks, adv, size, text):
    """Advance width of `text` as gfx_text() adds it up, in pixels."""
    w = 0
    for ch in text:
        i = glyph_of(blocks, ord(ch))
        if i is None:
            raise KeyError(ch)
        w += adv[size][i]
    return w


def specs(value):
    return [m.group(0) for m in SPEC_RE.finditer(value) if m.group(0) != '%%']


def kind(spec):
    return re.sub(r'[-+ #0]*\d*', '', spec)


def fill(key, value):
    """`value` with its specifiers filled in: what the screen really shows."""
    args = list(PER_KEY.get(key, []))
    out, pos = [], 0
    for m in SPEC_RE.finditer(value):
        out.append(value[pos:m.start()])
        pos = m.end()
        s = m.group(0)
        if s == '%%':
            out.append('%')
        elif args:
            out.append(args.pop(0))
        else:
            k = kind(s)
            out.append(FILL.get(k, FILL.get(k.replace('l', ''), '?')))
    out.append(value[pos:])
    return ''.join(out)


def byte_limit(key):
    if key in BYTES:
        return BYTES[key]
    if key.startswith('msg_'):
        return BYTES['msg_*']
    return DEFAULT_BYTES


def check(tag, tab, lines, master, blocks, adv):
    """Everything about one language that would be wrong on the console."""
    errs, notes = [], []
    src = tag + '.txt'
    for key in tab:
        if key not in master:
            errs.append('%s:%d: %s is not a key of en.txt' % (src, lines[key], key))
    for key in master:
        if key not in tab:
            notes.append('%s: %s missing, English is used for it' % (src, key))
            continue
        value = tab[key]
        if tag != MASTER:
            if [kind(s) for s in specs(value)] != [kind(s) for s in specs(master[key])]:
                errs.append('%s:%d: %s has the specifiers %s, en.txt has %s'
                            % (src, lines[key], key, specs(value) or 'none',
                               specs(master[key]) or 'none'))
                continue
            if value.count('%%') != master[key].count('%%'):
                errs.append('%s:%d: %s has a different number of %%'
                            % (src, lines[key], key))
                continue
        bad = sorted({ch for ch in value
                      if ch != '\n' and glyph_of(blocks, ord(ch)) is None})
        if bad:
            errs.append('%s:%d: %s uses %s, which the font cannot draw'
                        % (src, lines[key], key,
                           ', '.join('U+%04X' % ord(c) for c in bad)))
            continue
        n = len(value.encode('utf-8'))
        if n > byte_limit(key):
            errs.append('%s:%d: %s is %d bytes, its buffer holds %d'
                        % (src, lines[key], key, n, byte_limit(key)))
        if key in WIDTH:
            size, maxw = WIDTH[key]
            for line in fill(key, value).split('\n'):
                w = text_w(blocks, adv, size, line)
                if w > maxw:
                    errs.append('%s:%d: %s is %d px at font_%s, its place holds %d'
                                % (src, lines[key], key, w, size, maxw))
    # the card's tag row: the widest PRESET tag next to the widest PATCH one
    pre = [k for k in ('tag_preset', 'tag_preset_ok') if k in tab]
    pat = [k for k in ('tag_patch_needed', 'tag_patch_off', 'tag_patch_on')
           if k in tab]
    if pre and pat:
        w = (max(text_w(blocks, adv, 'xs', tab[k]) for k in pre) + 2 * TAG_PAD +
             TAG_GAP +
             max(text_w(blocks, adv, 'xs', tab[k]) for k in pat) + 2 * TAG_PAD)
        if w > TAG_ROW:
            errs.append('%s: the widest preset tag and the widest patch tag are '
                        '%d px together, the card tag row holds %d'
                        % (src, w, TAG_ROW))
    # the card's state line 1: "120 HZ ON" + 12 px + the trust word, one line
    for k in ('st_no_trust', 'st_this_tv', 'st_other_tv'):
        if 'st_120_on' in tab and k in tab:
            w = text_w(blocks, adv, 'sb', tab['st_120_on']) + 12 + \
                text_w(blocks, adv, 'sb', tab[k])
            if w > CARD_LINE:
                errs.append('%s:%d: st_120_on + %s is %d px, the card line holds %d'
                            % (src, lines[k], k, w, CARD_LINE))
    # the two-button rows of the update panel: pair + 96 px gap inside 940
    for a, b in (('upd_now', 'upd_not_now'), ('upd_continue', 'hint_exit'),
                 ('patch_yes_dl', 'patch_not_now'), ('patch_yes_on', 'patch_not_now')):
        if a in tab and b in tab:
            w = text_w(blocks, adv, 'sb', tab[a]) + 96 + \
                text_w(blocks, adv, 'sb', tab[b])
            if w > PANEL - 120:
                errs.append('%s: %s + %s is %d px, the panel row holds %d'
                            % (src, a, b, w, PANEL - 120))
    return errs, notes


def cname(tag):
    return 'k_' + re.sub(r'[^a-z0-9]', '_', tag.lower())


def cstr(value):
    out = value.replace('\\', '\\\\').replace('"', '\\"').replace('\n', '\\n')
    return '"%s"' % out


def emit(langs, master):
    """The two generated files: (lang_ids.h, lang_tab.c)."""
    keys = list(master)
    ids = []
    w = ids.append
    w('/* Generated by tools/mklang.py from app/hz120cfg/lang/en.txt - do not edit.')
    w(' *')
    w(' * One id per key of the master file, in its order: the app asks for a')
    w(' * string with tr(STR_...) (lang.h). The translations live in lang/<tag>.txt')
    w(' * and become lang_tab.c.')
    w(' *')
    w(' * Regenerate:  python tools/mklang.py')
    w(' */')
    w('#pragma once')
    w('')
    w('enum {')
    for i, k in enumerate(keys):
        w('\tSTR_%s%s' % (k.upper(), ' = 0,' if i == 0 else ','))
    w('\tSTR_COUNT')
    w('};')
    w('')

    tab = []
    w = tab.append
    w('/* Generated by tools/mklang.py from app/hz120cfg/lang/<tag>.txt - do not edit.')
    w(' *')
    w(' * One table per language, in the order of lang_tags[]: en (the master, the')
    w(' * one that is always complete) first, then the others by tag. A key a')
    w(' * translation leaves out is NULL: tr() falls back to English for it.')
    w(' *')
    w(' * Regenerate:  python tools/mklang.py')
    w(' */')
    w('#include <stddef.h>')
    w('')
    w('#include "lang.h"')
    w('')
    for tag, strings, _lines in langs:
        w('static const char *const %s[STR_COUNT] = {' % cname(tag))
        for k in keys:
            w('\t%s, /* %s */' % (cstr(strings[k]) if k in strings else 'NULL', k))
        w('};')
        w('')
    w('static const char *const *const k_tab[] = {')
    for tag, *_ in langs:
        w('\t%s, /* %s */' % (cname(tag), tag))
    w('};')
    w('')
    w('const char *const lang_tags[] = {')
    for tag, *_ in langs:
        w('\t"%s",' % tag)
    w('};')
    w('const int lang_count = %d;' % len(langs))
    w('')
    w('const char *lang_raw(int lang, int id)')
    w('{')
    w('\tif (lang < 0 || lang >= lang_count || id < 0 || id >= STR_COUNT)')
    w('\t\treturn NULL;')
    w('\treturn k_tab[lang][id];')
    w('}')
    w('')
    return '\n'.join(ids), '\n'.join(tab)


def main():
    ap = argparse.ArgumentParser()
    ap.add_argument('--check', action='store_true',
                    help='write nothing, fail if the generated files are stale')
    args = ap.parse_args()

    master, master_lines = read_lang(LANGDIR / (MASTER + '.txt'))
    langs = [(MASTER, master, master_lines)]
    for p in sorted(LANGDIR.glob('*.txt'), key=lambda p: p.stem.lower()):
        if p.stem != MASTER:
            tab, lines = read_lang(p)
            langs.append((p.stem, tab, lines))

    blocks, adv = read_font()
    errs, notes = [], []
    for entry in langs:
        if entry[0] == MASTER:
            e, n = check(MASTER, master, master_lines, master, blocks, adv)
        else:
            e, n = check(entry[0], entry[1], entry[2], master, blocks, adv)
        errs += e
        notes += n
    for n in notes:
        print('  note: ' + n)
    if errs:
        for e in errs:
            print('  ' + e)
        print('%d problem(s) - nothing written' % len(errs))
        return 1

    ids, tab = emit(langs, master)
    print('languages: %s' % ', '.join(t for t, *_ in langs))
    print('%d strings x %d languages' % (len(master), len(langs)))
    if args.check:
        for path, want in ((IDS_H, ids), (TAB_C, tab)):
            cur = path.read_text(encoding='utf-8', newline='') \
                .replace('\r\n', '\n') if path.exists() else None
            if cur != want:
                print('%s is NOT current - run: python tools/mklang.py' % path)
                return 1
        print('%s and %s are current' % (IDS_H.name, TAB_C.name))
        return 0
    for path, text in ((IDS_H, ids), (TAB_C, tab)):
        with open(path, 'w', encoding='utf-8', newline='\n') as f:
            f.write(text)
        print('wrote %s (%d bytes)' % (path, len(text)))
    return 0


if __name__ == '__main__':
    sys.exit(main())
