# The app UI

Design notes for the **PS4 120Hz Unlock** screen: what the grid lists, the header chips, the hint bar, the cards and the colours. For installation and usage see the [README](../README.md).

---

## What the app lists

The grid shows **games**, not every package on the console. `store.c` lists the
folder names the console files as appmeta: `/user/appmeta/<TITLE_ID>` for
internal storage, and `/user/appmeta/external/<TITLE_ID>` (the drive itself:
`/mnt/ext0/user/appmeta`, `/mnt/ext1/user/appmeta`) for a game installed on a
USB HDD formatted as extended storage. Each one's `TITLE` and `CONTENT_ID` come
out of `/system_data/priv/appmeta[/external]/<TITLE_ID>/param.sfo`, and an entry
is left out when neither says "retail":

| package | title id | `CONTENT_ID` | listed |
|---|---|---|---|
| RDR2 | `CUSA03041` | `UP1004-CUSA03041_00-REDEMPTION000002` | yes |
| The PlayRoom | `CUSA00001` | `IP9100-CUSA00001_00-PLAYROOM00000000` | yes |
| Apollo Save Tool | `APOL00004` | `IV0000-APOL00004_00-APOLLO0000000PS4` | no |
| PS4-Xplorer | `LAPY20009` | `ED1234-LAPY20009_00-PS4XPLORER200000` | no |
| FPKGi | `PKGI13337` | `ED1633-PKGI13337_00-0000000000000000` | no |

So: a `CUSA` title id, or a Sony-style content id (`UP/EP/JP/HP/IP` + a publisher
number that is not `0000`), means game; a made-up id is homebrew and the card is
skipped (measured on the console: 20 games kept, 9 homebrew entries left out -
the app itself among them). Two things stay listed anyway: a title that already
has `/data/hz120/<TITLE_ID>.ini` or a line in `plugins.ini`, so anything set up
with `tools/deploy.py` can never vanish from the grid. Retail media apps keep a
`CUSA` id and therefore remain. `STORE_HIDE_HOMEBREW 0` in
`app/hz120cfg/src/config.h` restores the full list - no other code changes.

The card title is the `TITLE` string of that `param.sfo`, reduced once, as it is
read, to what the bitmap font can draw: ASCII 0x20..0x7e and Latin-1 0xa0..0xff
(`font.c`; `gfx.c` decodes UTF-8 and draws one `?` for a character with no
glyph). A Latin-1 letter keeps its accent and its cedilla - `Pokémon` stays
`Pokémon`, `Ação` keeps its `ç` - the letters just outside Latin-1 lose the
mark (`Ōkami` -> `Okami`), curly quotes and dashes become their ASCII twin, and
whatever the font has nothing for (`™ ® ©`, CJK) is dropped, a literal `?`
too. A title left with nothing shows its title id instead (`store.c`,
`title_clean`).

The grid is **A to Z by that name** (`order.c`, `order_cmp`), the way a player
looks a game up - not the console's own order, which is the title id (`CUSA00001`
... `CUSA20499`) and was what the list was sorted by before. The comparison
folds away what nobody reads a list by: case, spaces and punctuation. So `God of
War` sits before `Godzilla`, `[PROTOTYPE2]` is under P and not under `[`, and
`13 Sentinels` comes before `3D Dot` (digits stay characters, before letters).
Two names that fold to the same key fall back to how they are written
(`Nioh 2` before `Nioh2`) and then to the title id, so the order never depends
on the directory read it came in. A title with no name sorts by the title id the
card shows instead. The rule is checked on the PC: `tools/preview/preview.c`
compiles the same `order.c`, runs it over a table of cases and its 27 titles,
and writes the result out as `logs/preview_order.txt` - `python tools/uipreview.py`.

---

## The header

```
PS4 120HZ UNLOCK                     ( 1920X1080 @ 120 HZ ) ( TV 0X71CC4D27 ) ( PLUGIN OK )
```

The app name sits on the left (`PS4` in teal); what the console reports is one
chip per fact on the right - a pill tinted with its state colour, a dot in that
colour, the label in a lightened tint of it:

- `1920X1080 @ 120 HZ` - what the video-out driver reports right now. Teal when
  the output is already at 120 Hz, yellow while it is not.
- `TV 0X71CC4D27` - the EDID fingerprint (`avs_edid_crc`), the same value the
  app writes as `trust=`; the chip reads `TV UNKNOWN` (yellow) when the raw EDID
  could not be read. The read is the one thing the app asks libSceAvSetting for,
  and it does it through entries looked up at run time (`av_resolve()`, main.c):
  nothing in the executable's import table depends on that library, so a firmware
  that does not answer for those entries costs the chip, not the app.
- `PLUGIN OK` / `PLUGIN MISSING` - whether `/data/GoldHEN/plugins/hz120.prx` is
  on disk when the app starts. The app only looks; the file is copied there from
  the PC (see "Install" in the [README](../README.md)), and `PLUGIN MISSING`
  (red) means that copy has not been done (or is another name/path).
- `NO GOLDHEN` (red) - only when GoldHEN's SDK syscall (500) does not answer at
  all. The app asks it twice: command 0 for the SDK version, then command 2
  (jailbreak) because that is the one the app actually needs to reach
  `/user/appmeta` (internal and extended storage) and `/data/hz120`. **GoldHEN
  2.4b18 answers `-1` to command 0** - the plugin's own `sys_sdk_version()` logs
  `goldhen_sdk=0xffffffff` for every title - so the version stays unknown
  (`0xffffffff`) and the badge stays dark on a working install. The klog line
  reads `goldhen=0xffffffff (cmd 0 silent, credential door ok)`. Every `LOGI` /
  `LOGE` line of the app also goes to `/data/hz120/hz120cfg.log` (`log.c`, opened
  inside the credential window, flushed line by line), so a run that ends in
  CE-34878-0 says how far it got without a PC listening on the klog port.
- `UPDATE 1.0.6` (yellow) - only while `build/latest.txt` names a newer build
  than this one (`remote.c`, `Env.upd`). It sits on the prompt screen too and
  stays for the rest of the session after **O** declines the offer; a restart
  asks again ([docs/remote.md](remote.md)).

The chips are laid out from the right edge with `gfx_text_w()`, so a longer
label (`PLUGIN MISSING`) or one more chip (`NO GOLDHEN`) just pushes the row
left - nothing is positioned by hand.

---

## The hint bar

The five hints at the bottom carry the real PlayStation button art - X, L1/R1,
the triangle, the d-pad and O - instead of lettered pills. The art is baked into
`app/hz120cfg/src/padart.c` as pixel arrays: 44x44 for X, O and the triangle,
48x30 for the shoulder buttons, 48x48 for the d-pad, one `0xAARRGGBB` word per
pixel with the coverage in the high byte. `gfx_blit_a()` blends by that byte, so
the transparent corners of the art let the panel show through. Nothing is
decoded on the console - the art is plain `const` arrays like the font, and no
image file or third-party graphic is shipped with the app or kept in the repo:
those arrays are the only copy of the graphics (the triangle is its `#068C85`
glyph on the dark button, 44x44).

```
ENABLE / DISABLE   CAP LOWER / HIGHER   GET PRESET / PATCH   MOVE    EXIT
     (X)               (L1) (R1)             (triangle)      (d-pad)  (O)
```

`GET PRESET / PATCH` is the repo's recommended settings for the card under the
cursor - and, for a title whose preset names one, the GoldHEN patch that goes
with it: Triangle fetches `games/<TITLE_ID>/<TITLE_ID>.ini` and applies it, then
offers the patch ([docs/remote.md](remote.md)); with no network the hint still
reads the same, the message line just says the fetch failed.

The panel itself is a rounded glass rect with a vertical gradient
(`COL_FOOT_TOP` -> `COL_FOOT_BOT`) and a 3 px teal-to-blue strip along its top
edge, drawn with `gfx_grad_h()`.

`padart.c` is edited by hand (or replaced by your own rasteriser): there is no
generator script in this repo, and the console build needs none.

---

## The cards

One card per title, 432x240 in a 4x3 grid, glass with a **frame in the title's
state colour** - readable from across the room without reading the text:

| frame | means |
|---|---|
| teal `#00AB9F` | `120 HZ ON` and `trust=` names this TV |
| yellow `#F3C300` | `120 HZ ON` but `OTHER TV` / `NO TRUST` |
| blue-grey `COL_OFF` | not enabled (`120 HZ OFF`) |
| bright accent blue, 3 px, plus a halo | the card under the cursor |

The legend in the section row (`120 HZ`, `OTHER TV`, `OFF`) is the same three
colours. Inside a card: the icon sits in a dark rounded well (`COL_ICON_BG`), to
its right the name (`FONT_M`, two lines of at most `TILE_TEXT_W`), the title id
(`FONT_S`) and the two state lines (`FONT_SB`). The second state line is the
flip-rate cap, `CAP 60 FPS` (or 120 / 40 / 30) in the accent colour when set and
`CAP OFF` in grey - `ui_cap_label()` in `ui.c`, driven by `ui_cap_cycle`
(ascending, OFF / 30 / 40 / 60 / 120: R1 steps forward, L1 back).

### The tag row

Two tags can sit on a card, and they have a row of their own **across the top of
the card** - above the icon and the name, `TILE_TAG_Y` from the card's top edge,
`TILE_TAG_W` (404 px, the whole card) wide. Both are small pills
(`draw_tag()`, `TILE_TAG_H` / `TILE_TAG_PAD` / `TILE_TAG_GAP` in `config.h`)
drawn from `Title.preset` and `Title.patch` (`store.h`):

| tag | colour | means |
|---|---|---|
| `PRESET AVAILABLE` | yellow `#F3C300` | the repo has settings this card does not hold yet - Triangle would change it |
| `PRESET APPLIED` | teal `#00AB9F` | the card already is the recommendation (`hz120`, `cap`, `trust=` for this TV) |
| `PATCH NEEDED` | yellow `#F3C300` | the preset names a GoldHEN patch the console has no copy of for this version |
| `PATCH DISABLED` | red `#DF0024` | the patch is on the console but switched off - the one that silently costs the frames |
| `PATCH ENABLED` | teal `#00AB9F` | the patch is there and on |

Yellow is "the app has something to do here", teal "this is as it should be",
red only the patch that is present and unused. Nothing is drawn when the title
has no preset in `games/index.txt` (or the console was offline) and when the
preset names no patch - so most cards have an empty tag row. Both tags fit side
by side (the widest pair is 366 px of the 404; `tools/mklang.py` checks each
language's pair), and a tag that would not fit is dropped rather than drawn over
its neighbour. Before 2027-01 the preset tag shared the title-id row, 86 px wide,
which is why its wording was `PRESET` / `PRESET OK`; the longer words - and the
GoldHEN half - are why the row moved ([docs/remote.md](remote.md)).

A one-line name is not left up at the top with a hole under it: `wrap2()` decides
the line count first, and a title that fits in one line is drawn in the second
title slot and the three rows under it move up by `TILE_ONE_DY_INFO` - so the
ink of a one-line card is centred in the card, the same rhythm as a two-line
card (`TILE_ONE_DY_TITLE`, `TILE_ONE_DY_INFO` in `config.h`). Both the `FONT_M`
cell (43 rows) and its line pitch (`TILE_TITLE_DY` 35) come from the generated
font, where the 6 extra rows below the baseline belong to the descenders of
`y g p j ,` - see `tools/mkfont.py` and the note in `font.h`. `TILE_TITLE_Y0`
(40), `TILE_TID_Y` (120), `TILE_STATE1_Y` (158) and `TILE_STATE2_Y` (194) leave
the tag row and its air above the name and still clear the card's bottom edge.

---

## Colours

The whole screen is built out of a four-colour swatch - red, yellow, teal, blue -
not a highlight on a dark list:

| swatch | hex | means |
|---|---|---|
| red | `#DF0024` | `PLUGIN MISSING`, `NO GOLDHEN`, `PATCH DISABLED` |
| yellow | `#F3C300` | `OTHER TV`, `NO TRUST`, `TV UNKNOWN`, `NO TITLES FOUND`, output not at 120 Hz, `PRESET AVAILABLE`, `PATCH NEEDED` |
| teal | `#00AB9F` | `120 HZ ON`, `PLUGIN OK`, a card that is ready, `PRESET APPLIED`, `PATCH ENABLED` |
| blue | `#2E6DB4` | the accent: `n FOUND` pill, `TV ...` chip, the cursor, page pill, ribbon |

Where they are used:

- **ribbon** - the four swatch colours run as a 12 px strip along the top and
  the bottom edge of the screen (red | yellow | teal | blue, each segment a
  gradient from 70% to full), `draw_ribbon()`. That strip is the app's signature.
- **backdrop** - a three-stop vertical gradient from teal `#0D3E4C` at the top
  through deep blue `#0B2136` (row 400) to near black `#05080D` at the bottom
  (`gfx_grad_v()`); the screen is visibly blue-green instead of flat navy.
- **cards** - glass gradient `#17293E` -> `#0C1521`, lighter under the cursor
  (`#25496F` -> `#12233A`), 16 px corners, with the frame in the state colour of
  "The cards" above and a bright `#5AA7F0` 3 px frame + halo on the cursor.
- **chips, pill, strips** - tinted pills: `gfx_mix()` puts a swatch 18% over the
  backdrop for the chip fill and 51% for its outline, the `n FOUND` pill is a
  `gfx_pill_grad_h()` from `#2E6DB4` to `#3F7FC9`, the footer strip a
  `gfx_grad_h()` from teal to blue.
- **text** - `#F2F7FF`, dim `#93A6BC`, and the swatch colours for state words.

Three values are not the swatch as printed, because a fill colour is too dim as
24 px text on a dark ground: `COL_RED_TX` `#FF5A6E`, `COL_ACCENT_TX` `#5AA7F0`
(the accent used for text, the cursor frame, the page pill) and `COL_OFF`
`#4C6889` (the frame of a card that is off). Everything else is the swatch
itself. All of it lives in the `COL_*` block of
`app/hz120cfg/src/config.h`; `python tools/uipreview.py` draws the screens with
these values (`logs/preview1..3.png`), and that script needs no console.

`gfx.h` has the three primitives the look is made of: `gfx_mix(a, b, w)` (blend
two colours), `gfx_grad_h()` / `gfx_grad_v()` (lerped rect) and the rounded
`gfx_round_grad_v()` / `gfx_pill_grad_h()`.

---

## The update prompt

Not a screen of the grid: `ui_draw_update()` (called by `main.c` right after the
first frame, when `build/latest.txt` names a newer build) draws the same
backdrop and header chips and one glass panel in the middle - the cursor card's
glass, halo and 3 px frame, one size up (1040x400). Three states:

| state | panel says |
|---|---|
| `UI_UPD_OFFER` | `UPDATE AVAILABLE`, `THIS BUILD 1.0.5 -> 1.0.6`, `PLUGIN hz120.prx + APP .pkg`, `(X) UPDATE NOW  (O) NOT NOW`, a `FROM THE REPO - SHA256 CHECKED BEFORE INSTALL` footnote |
| `UI_UPD_BUSY` | the same heading and versions, the line under the bar (`DOWNLOADING PLUGIN  4096 / 90 KB`), the percentage at the right end of the bar's row, and a 720x22 pill bar filled teal-to-accent |
| `UI_UPD_RESULT` | the outcome as the heading in `FONT_L` (`PLUGIN UPDATED - APP IN /DATA/PKG`), the `note` from `main.c` under it in yellow `FONT_SB` - one line, or two split at its `\n`: `CLOSE THE APP, THEN INSTALL THE NEW APP` / `SETTINGS > PACKAGE INSTALLER` - and `(X) CONTINUE  (O) EXIT`. The heading/versions block of the other two states is not drawn here; the grid's message line after CONTINUE says `APP 1.0.6 IN /DATA/PKG - INSTALL IT FROM PACKAGE INSTALLER` (see "Why the app never installs itself" in [remote.md](remote.md)) |

`logs/preview5..7_small.png` are those three - `tools/uipreview.py` renders
them, so the panel can be judged without a console. The header keeps the yellow
`UPDATE 1.0.6` chip on all three.

---

## The patch prompt

The second half of a `PRESET` press, when the preset names a GoldHEN patch
([remote.md](remote.md#the-goldhen-patch-half-gamever-patchname)):
`ui_draw_prompt()` is the same backdrop, header chips and one 1040x400 glass
panel, with the heading `GOLDHEN PATCH` in teal (the tail of the string table's
`patch_*` keys):

| state | panel says |
|---|---|
| patch on the console but off | `PATCH Unlock FPS`, `ON THE CONSOLE BUT OFF - SWITCH IT ON?`, `(X) ENABLE NOW  (O) NOT NOW` |
| patch has to come from the repo | `PATCH Unlock FPS`, `NOT ON THE CONSOLE - DOWNLOAD IT?`, `(X) DOWNLOAD + ENABLE  (O) NOT NOW` |
| the fetch (`yes == NULL`) | the same two lines and no buttons, the second one `DOWNLOADING FROM THE REPO` - the frame the HTTPS GET runs in, so the screen is not the grid with a dead pad |

`logs/preview8..10_small.png` are those three. The grid's message line reports
the outcome (`CUSA03041: PATCH Unlock FPS - ENABLED`, `... - NOT ENABLED` for O,
`CUSA03041: NO PATCH Unlock FPS FOR THIS VERSION`, `... PATCH DOWNLOAD FAILED`,
`... PATCH WRITE FAILED`); the preset's own `SAVED` line stays the last word
when the patch was already on and nothing was asked.

---

## The language

The screens speak the console's own language where there is a table for it:
**en, pt-PT, pt-BR, es, fr, de, it and nl**. Nothing is chosen in the app.
`langdetect.c` asks `sceSystemServiceParamGetInt(ORBIS_SYSTEM_SERVICE_PARAM_ID_LANG)`
once at start - through `sceKernelDlsym`, the same care `av_resolve()` takes in
`main.c`: an import that does not bind is fatal at start, a missing translation
is not - and picks the table: 2/22 French, 3/20 Spanish, 4 German, 5 Italian,
6 Dutch, 7 Portuguese (Portugal), 17 Portuguese (Brazil). English (1, 18) and
every language without a table (Japanese, Russian, the Nordic ones, ...) stay
English. The choice is in the app's log:

```
[hz120cfg][I] lang: console param 7 (pt-PT), override none -> pt-PT
```

A console whose system language is one thing and which is wanted in another is
pointed at a table by one line in `/data/hz120/hz120cfg.lang`:

```
lang=de
```

which wins over the system setting (`#` lines and blanks are skipped, the first
`lang=` wins, a tag the build has no table for is logged and ignored).

Every word the screen draws is a key of `app/hz120cfg/lang/en.txt` - the master,
62 keys, `key = text` per line - and the files beside it are the translations.
`tools/mklang.py` compiles them into `src/lang_ids.h` (`STR_...`) and
`src/lang_tab.c` (one table per language, the tag is the file name); the screens
call `tr(STR_...)`, and a key a translation leaves out falls back to English, so
a half-finished language never shows a blank line. Names rather than sentences
stay as they are everywhere: `PS4`, `120 HZ`, `GoldHEN`, `hz120.prx`, `/DATA/PKG`,
a title id, a version. The klog lines are English whatever the screen says.

`tools/mklang.py` refuses a table that would be wrong on the console: a key
`en.txt` does not have, a format specifier that moved or changed kind, a
character the font cannot draw (`font.c`'s blocks are read out of that file
itself), a string wider than the place the layout gives it - measured with the
glyph advances in `font.c` against the footer cell (348 px), the card line
(256), the message line (900) and the update panel (940) - or one longer than
the buffer `main.c` formats it into. That is why German says `120HZ AN` where
English says `120 HZ ON`, and Dutch `120 AAN`: the shorter form is what fits
beside the trust word on the card. The same check runs over English, so a change
to `config.h`'s layout that a string no longer fits is caught at generation time.

The font is ASCII plus Latin-1 (`tools/mkfont.py`: 0x20..0x7e then 0xa0..0xff,
191 glyphs per size, 5 sizes) - what the eight tables and the Western European
game titles need; a curly quote or a CJK character has no glyph and draws `?`.
Preview in any language on the PC:

```
python tools/uipreview.py --lang de   ->  logs/preview1_de.png .. preview7_de.png
```

---

Back to the [README](../README.md).
