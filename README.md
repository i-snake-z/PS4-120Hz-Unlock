# PS4 1080p120 - per-game 120 Hz output + frame-rate cap

A **GoldHEN plugin + settings app** that make a retail **PS4** (Pro, Slim or
base) output **1920x1080 @ 120 Hz** for the games you pick, with an optional,
rock-steady **frame-rate cap**: 120, 60, 40 or 30 fps, or off.

**Tested on a PS4 Pro** - FW 11.00, GoldHEN 2.4b18, a 1080p120 monitor and a 4K
TV (shell at 2160p60, which the plugin drops to 1080p120 for the game). Games
that run at **120 fps**: Cuphead, Dead Cells, Hades, Hollow Knight, Hollow Knight:
Silksong, God of War Sons of Sparta (90-120). Games held at **40 fps on a 120 Hz
output**: Bloodborne, Crash Team Racing, DARK SOULS III, Red Dead Redemption 2,
Sekiro. The [tested games](#tested-games) table has the per-title settings.
It should work on a **base / Slim retail PS4** just the same - 120 Hz output comes
from the firmware, not from Pro hardware (VCFG reports 1080p120 running on a PS4
Slim); it is simply not tested on one here.

**Nothing to change on the console, 4K included.** A PS4 Pro on a 4K TV runs the
shell at 2160p60; the plugin asks for 1920x1080 @ 120 Hz instead when a game you
enabled starts, and the shell's own 2160p60 is back the moment the game closes
(tested on a PS4 Pro at 2160p60 - [step 3](#3-resolution-the-plugin-switches-to-1080p-itself)).
**HDR is kept at 1080p120** as well: a game that asks for HDR gets it without a
2160p detour (1.0.7 - same step).

- **`plugin/hz120.prx`** - the plugin. GoldHEN loads it into the games named in
  `/data/GoldHEN/plugins.ini`, and into nothing else. It is the only thing that
  touches the display: at game start it asks for 1080p120 and, if you want, holds
  the frame rate to the cap you picked (120, 60, 40 or 30 fps).
- **`app/hz120cfg` - "PS4 120Hz Unlock"** - the settings app. It lists your games
  as cards: **X** turns 120 Hz on/off for the selected game, **R1 / L1** step the
  frame-rate cap, **Triangle** applies the settings measured for a game (the
  **`PRESET AVAILABLE`** / **`PATCH NEEDED`** tags, from
  [games/](games/README.md)), **O** exits. All it does is
  write two text files (`/data/hz120/<TITLE_ID>.ini` and the title's line in
  `/data/GoldHEN/plugins.ini`); it never changes the display itself. From the
  repo over HTTPS it also installs the plugin when it is missing and offers a
  newer build at startup ([docs/remote.md](docs/remote.md)). The screens are in
  the console's own language - en, pt-PT, pt-BR, es, fr, de, it, nl
  ([docs/ui.md](docs/ui.md), "The language").

**Both jobs are one plugin.** The 120 Hz switch *and* the frame-rate cap live in
`hz120.prx` (the cap is the `cap=` key of the title's ini). It is **not** a
GoldHEN built-in and there is no second plugin to install. The cap works by
pointing the game's own import of `sceVideoOutSetFlipRate` - the display's vblank
divider - at a small hook, which is the same call GoldHEN's `force_30_fps.prx`
uses to hold a title at 30 fps. Use one or the other for a game, not both.

---

## Contents

- [Which cap to use](#which-cap-to-use)
- [Why 40 fps at 120 Hz instead of 30 fps at 60 Hz](#why-40-fps-at-120-hz-instead-of-30-fps-at-60-hz-or-60-fps-at-60-hz)
- [Why an unstable 40-55 fps game feels better on 120 Hz than on 60 Hz](#why-an-unstable-40-55-fps-game-feels-better-on-120-hz-than-on-60-hz)
- [Screenshots](#screenshots)
- [What you need](#what-you-need)
- [Install](#install)
- [Safety](#safety)
- [The config file](#the-config-file)
- [Build](#build)
- [Tools (PC side, Python 3 stdlib only)](#tools-pc-side-python-3-stdlib-only)
- [More docs](#more-docs)
- [Per-game settings](#per-game-settings)
- [Tested games](#tested-games)
- [Credits](#credits)
- [Legal](#legal)

---

## Which cap to use

**L1/R1** in the app steps a title's cap up and down a five-state list. **R1**
moves forward (from OFF: 30, 40, 60, 120, OFF), **L1** moves back (from OFF:
120, 60, 40, 30, OFF); both wrap. Every nonzero state is a vblank divider a
120 Hz output holds exactly, so the frame pacing is the display's own:

| cap | a flip every ... vblank | holds the title to | when |
|---|---|---|---|
| OFF | title's own choice | whatever the game asks for | the default - a title happy at 120 fps |
| 30 | 4th | 30 fps | a title that wants 30 fps |
| 40 | 3rd | 40 fps | a 30 fps title with a 60 fps patch (Bloodborne), or an unlocked one that cannot hold 60 - see below |
| 60 | 2nd | 60 fps | **a title whose logic breaks at 120 fps**: the output stays 120 Hz, the game runs at the 60 it was written for |
| 120 | 1st | 120 fps (1 : 1) | no cap - keep a title at 120 even if it sets a divider itself |

`cap=60` on a 120 Hz output is the safe setting for a game that misbehaves at
120: each rendered frame is shown for 2 refreshes, so the game loop settles at
its intended 60 frames per second while the HDMI link never leaves 1080p120. A
title whose logic steps a fixed 1/60 s per frame is the case for it: at 120 fps
it runs at double speed (Sonic Mania), so it wants `cap=60` or 120 Hz off.

**A title that never imports the flip-rate call (1.0.8).** The cap is applied
through the title's own `sceVideoOutSetFlipRate` import slot, and some titles
import only a handful of the VideoOut functions - Call of Duty: Black Ops
imports 4 of 41 and the flip-rate call is not one of them. The cap used to be a
silent no-op there. The plugin now sets the divider itself, once, on the flip
handle the title flips with - same call, same arithmetic, so 60 means 60 on
those titles too (and every preset that does import the call takes the old
path, unchanged).

**What a cap cannot do:** it throttles *presentation*, not the game's code. A
title whose frame limiter cannot ride on the display can still be brought back
to 60 by `cap=60` on a 120 Hz output (Call of Duty: Black Ops: at cap 120 the
fps counter read 30-150 and the game stuttered, at cap 60 it holds 60 - and the
120 Hz output still means less input lag than a 60 Hz output). But a title that
reads the output refresh and scales its logic by that number still sees 120 Hz -
for those, leave 120 Hz off for that game.

---

## Why 40 fps at 120 Hz instead of 30 fps at 60 Hz (or 60 fps at 60 Hz)

|                            | 30 fps on 60 Hz | 40 fps on 120 Hz | 60 fps on 60 Hz |
|----------------------------|-----------------|------------------|-----------------|
| frames per second          | 30              | **40**           | 60              |
| time per game frame        | 33.3 ms         | **25 ms**        | 16.7 ms         |
| screen refreshes per frame | 2               | 3                | 1               |
| screen refresh interval    | 16.7 ms         | 8.3 ms           | 16.7 ms         |
| frame cadence              | even            | even - 120 / 40 = exactly 3 | even |

**Time per game frame** is how long one drawn frame stays on screen; **screen
refresh interval** is how often the TV redraws, with or without a new frame
(16.7 ms on 60 Hz, 8.3 ms on 120 Hz). So 40 fps on 120 Hz = 3 redraws of 8.3 ms
per frame (25 ms), 30 fps on 60 Hz = 2 redraws of 16.7 ms (33.3 ms).

What that buys you in a game:

- **33 % more frames than 30 fps - and exactly halfway to 60.** 25 ms sits dead
  centre between 33.3 ms and 16.7 ms. That is why 40 fps on 120 Hz feels much
  closer to 60 than to 30.
- **Cheaper than 60 fps.** Every frame gets 50 % more time to render (25 ms vs
  16.7 ms): the difference between "holds 60" and "does not".
- **8.3 ms less input lag than 30 fps,** because a frame lasts 25 ms, not 33.3.
- **Still perfectly even pacing.** 40 divides 120 exactly, so there is no judder -
  the evenness of 60 on 60. 45 or 50 fps would not divide.

The cap is the display's own vblank divider (`sceVideoOutSetFlipRate`): 40 fps on
120 Hz means "every 3rd vblank", and no game code is modified.

**The one catch:** the cap can only hold a game to 40 fps if the game can render
faster than 30 in the first place. That is why the 40 fps titles either carry a
GoldHEN patch first (RDR2's *Unlock FPS*, Bloodborne's 60 fps patch - the cap
then overrides the 60 it asks for) or are already unlocked on the Pro (DARK SOULS
III, Sekiro).

---

## Why an unstable 40-55 fps game feels better on 120 Hz than on 60 Hz

Some unlocked games never hold a steady 60: they bounce around 40-55 fps. Those
gain the most from a 120 Hz output, even with no cap at all (OFF / 120 fps).

**1. Much smaller stutter jumps (better frame pacing).** A display can only show
a frame on its own refresh boundary.

- **At 60 Hz** one refresh is 16.7 ms. A frame that misses its boundary by even
  1 ms waits for the *next* one, so the frame time jumps to 33.3 ms - a doubling
  that reads as a harsh, obvious stutter.
- **At 120 Hz** one refresh is 8.3 ms. A late frame only waits 8.3 ms more, and
  frame times land on 8.3 ms steps: 16.7 ms (60 fps), 25 ms (40 fps), 33.3 ms
  (30 fps). The same game now steps 16.7 -> 25 -> 33.3 ms instead of slamming
  between 16.7 and 33.3 ms: half the jump, and a lower average frame time.

**2. Lower input latency.** The display scans out a new picture every 8.3 ms
instead of every 16.7 ms, so the moment the PS4 finishes a frame - your parry in
Sekiro, a jump in DARK SOULS III - it reaches the screen sooner: about 4 ms less
on average, up to 8.3 ms for a frame that would just have missed the 60 Hz
boundary. Many 120 Hz TVs also measure a lower input lag in their 1080p120 mode
than at 60 Hz.

Add a cap and the pacing gets a floor too: `cap=40` holds every frame for
exactly 3 refreshes (25 ms), `cap=60` for 2 (16.7 ms), so nothing slips past it.
That is why DARK SOULS III and Sekiro are listed both ways in
[tested games](#tested-games): `cap=40` for the steadiest result, 120 Hz alone
(`cap=120`) for the smoothest one.

---

## Screenshots

**PS4 120Hz Unlock** - Bloodborne and Red Dead Redemption 2 with **120 HZ ON THIS
TV** and a cap line (**CAP 40 FPS**; the screenshot predates the selectable cap
and reads **CAP AT 40 ON**). The header chip shows `1920X1080 @ 60 HZ` because the
dashboard is at 60 Hz - the app only edits the ini files.

![PS4 120Hz Unlock](docs/img/app.jpg)

**Bloodborne, 60 fps patch + `cap=40`** - GoldHEN's overlay reads **FPS 39.94** and
the monitor's Information page reads **1920x1080 / 120 Hz**:

![Bloodborne at 40 fps on a 1920x1080 / 120 Hz output](docs/img/bloodborne-120hz.jpg)

---

## What you need

- **a retail PS4** - PS4 Pro (what it was tested on: FW 11.00, GoldHEN 2.4b18),
  base or Slim (same firmware, same mechanism - just not tested here) - with
  **GoldHEN**. The console's video output can stay on whatever it is - 2160p
  included, no 1080p setting to change (see
  [step 3](#3-resolution-the-plugin-switches-to-1080p-itself))
- a **TV / monitor that accepts 1080p120** on the HDMI input you use (switch that
  input to "Enhanced HDMI" / "HDMI 2.0" in the TV menu if it has such a setting)
- the app's `.pkg` (`IV0000-HZCF00001_00-HZ120CFG00000000.pkg`) from the
  [Releases](../../releases) page, or built yourself (see [Build](#build)) - the
  app fetches the plugin itself (step 1)

---

## Install

### 1. Install the app - it fetches the plugin itself

Copy the `.pkg` (`IV0000-HZCF00001_00-HZ120CFG00000000.pkg`) to the console (a
USB stick, or `/data/pkg/` over FTP) and install it with
**GoldHEN-> Debug Settings-> Package Installer**. A **PS4 120Hz Unlock** tile appears on the
home screen.

That is the plugin install too. At start the app looks for
`/data/GoldHEN/plugins/hz120.prx` and, when it is not there, fetches
`build/hz120.prx` from the repo, checks it against the size and sha256 in the
manifest and writes it `0777` - the mode GoldHEN's loader needs. The message line
then says `PLUGIN 1.0.10 INSTALLED FROM THE REPO` and the top bar reads
`PLUGIN OK`. The console needs the internet **once**, on that first start; after
that nothing is downloaded unless you accept an update.

### 2. No internet on the console? Copy the plugin by hand

`PLUGIN MISSING - NO MANIFEST FROM THE REPO` / `PLUGIN MISSING - DOWNLOAD FAILED`
is what the app says when it could not reach GitHub. Copy `hz120.prx` into
`/data/GoldHEN/plugins/` yourself - FileZilla, PS4 Xplorer, or curl against
GoldHEN's FTP server (port 2121, anonymous):

```powershell
curl.exe --ftp-method nocwd -T plugin\build\hz120.prx `
    ftp://<console-ip>:2121/data/GoldHEN/plugins/
```

GoldHEN's FTP server serves one client at a time and stops answering after a
session: toggle it off/on in GoldHEN's settings before you retry.

Two gotchas on the console (the klog lines are in [docs/build.md](docs/build.md)):

- **the mode has to be `0777`** - GoldHEN's loader refuses a file without the
  execute bit (`VOP_ACCESS() error` / `Error code 0x8002000d` in the klog) and the
  game then runs at 60 Hz. GoldHEN's FTP server and the `curl` line above write
  `0777`; a FileZilla or PS4 Xplorer copy needs `chmod 777` (FileZilla: right
  click -> File attributes -> `777`).
- **the reported size can be wrong** - the prx is a fake-SELF and GoldHEN's FTP
  hands it back *decrypted*, so `SIZE`/`RETR` report an unpacked ELF (116,272
  bytes, not 92,848); `LIST` shows the real size and the console loads the file
  fine. What actually ran is line 1 of `/data/hz120/hz120-<TITLE_ID>.log`
  (`plugin_load 1.0.10 ...`).

The app repairs the mode on every start, so a plugin it wrote itself never hits
either problem.

The app also keeps its own log, `/data/hz120/hz120cfg.log`: the same lines it
sends to the klog, written at every start. A run that closes with an error code
can be reported from that file alone, with no PC listening on the klog port
([docs/build.md](docs/build.md)).

### 3. Resolution: the plugin switches to 1080p itself

**Nothing to set.** The 120 Hz mode only exists at 1920x1080, so the plugin asks
for **1080p @ 120 Hz** whatever the console is on: a **PS4 Pro whose shell runs
at 2160p @ 60 Hz** (Settings -> Sound and Screen -> Video Output Settings ->
Resolution on **Automatic**, the default on a 4K TV) is switched down to
1080p120 when a game you enabled starts, and the shell's own 2160p60 is back the
moment the game closes. Backing out of the game any other way does the same: the
mode a game runs in belongs to that process.

In `/data/hz120/hz120-<TITLE_ID>.log` that is (PS4 Pro, shell at 2160p60, Bloodborne):

```
switch: console is at res=12 - asking for 1080p with the 120 Hz (the 120 Hz mode exists at 1080p only)
switch: asking for res=11 refresh=13 (from refresh=3 res=12 enc=1 range=1 color=2 depth=24)
switch: readback refresh=13 (120Hz) res=11 enc=1 depth=24
plugin_load done: 120 Hz is on, cap=40 -> 40 fps
```

(resolution 11 is 1920x1080, 12 is 3840x2160; refresh 13 is 120 Hz, 3 is 60 Hz.)
Encoding, range and colorimetry are the ones the console was using, so the
1080p120 mode is the same one a console set to 1080p60 gets - the screenshots in
this README, the `trust=` line, the cap, all of it unchanged. A title that asks
for HDR gets that colour space added on top - next paragraph.

Builds up to **1.0.5** kept the shell's resolution and asked for **2160p120**, a
mode the PS4 does not have - the console refused it and the game stayed at 4K60:

```
switch: asking for res=12 refresh=13 (from refresh=3 enc=1 range=1 color=2 depth=24)
switch: ChangeOutputMode3 rc=0x809a0005 - the mode was NOT changed
```

That is what the earlier versions of this README told you to work around by
setting the console to 1080p by hand. **1.0.6** asks for 1080p itself; the
console's own resolution setting is no longer part of the setup.

**HDR stays on at 1080p120 (1.0.7).** A title asks for HDR with
`sceVideoOutConfigureOutputMode_`, and that call is only a colour-space request
(`colorimetry` 12 = BT.2020 + PQ): its resolution and refresh are the console's
system mode, so the console's answer to it on a 4K shell is **2160p60 HDR** - a
mode this display cannot lock, and a black screen. The plugin therefore sets
the colour space itself with `sceAvSettingChangeOutputMode3`, on the 1080p120
mode that is already on screen (the same call that made the switch), and answers
the title's own request so the console never leaves 1080p120:

```
game: ConfigureOutputMode_ mode at 0x7eeb1fd80: size=0x20 enc=255 range=255 colorimetry=12 (HDR BT.2020 PQ) depth=255 ...
game: the title's colour space (HDR BT.2020 PQ) asked for on top of 1080p120: res=11 refresh=13 enc=1 range=1 colorimetry=12 depth=36 -> rc=0x0
game: readback refresh=13 res=11 colorimetry=13 depth=36
game: the title's own call was not made - a console set to 4K applies it as 2160p60 HDR; the display stays on 1080p120
```

`colorimetry=13` in the readback is the console reporting HDR on (SDR reads 2).
Nothing to set: with **HDR off in the PS4 settings**, or on a display without
HDR, the colour space is left alone and a title does not even offer its HDR
switch (measured on a 1080p SDR monitor: Red Dead Redemption 2's HDR switch is
gone). Red Dead Redemption 2 sends its request only when the in-game HDR switch
is toggled, so toggle it once per launch; Crash Team Racing asks at start and
comes up in HDR by itself. A console set to 1080p by hand works the same way
(then every title, enabled or not, is at 1080p; the plugin still asks for
1080p120).

### 4. Enable your games

Open **PS4 120Hz Unlock**. The grid lists the games installed on the console,
internal storage and a USB HDD formatted as extended storage alike, A to Z by
name (homebrew is left out). Move with the d-pad, press **X** on a game to turn
120 Hz on for it, **R1** to step the frame-rate cap up and **L1** to step it
down (OFF / 30 / 40 / 60 / 120 fps), **O** to exit.

| Button   | Does |
|----------|------|
| X        | 120 Hz on/off for the selected game |
| L1 / R1  | frame-rate cap: R1 higher, L1 lower |
| Triangle | apply the repo's recommended settings for the selected game (needs the `PRESET AVAILABLE` tag; also offers the GoldHEN patch when the preset names one) |
| d-pad    | move the cursor between games |
| O        | exit |

That is the whole setup: the app writes `/data/hz120/<TITLE_ID>.ini` and the
title's line in `/data/GoldHEN/plugins.ini`. The top bar shows `PLUGIN OK` when
`/data/GoldHEN/plugins/hz120.prx` is in place; `PLUGIN MISSING` in red means the
app could not fetch it either - copy it by hand
([step 2](#2-no-internet-on-the-console-copy-the-plugin-by-hand)).

A card whose game has a measured `.ini` in [games/](games/README.md) carries a
**`PRESET AVAILABLE`** tag (yellow) across its top: **Triangle** fetches
`games/<TITLE_ID>/<TITLE_ID>.ini`, writes its `hz120=` / `cap=` and stamps
`trust=` for your TV - after that the tag reads **`PRESET APPLIED`** (teal). A
preset that also names a **GoldHEN patch** (the *Needs first* column of the
table below: RDR2's *Unlock FPS*, Bloodborne's *60 FPS (With Deltatime)*, ...)
says where your console stands in a second tag next to it - **`PATCH NEEDED`**
(yellow: the patch has to come from the repo), **`PATCH DISABLED`** (red: on the
console but switched off) or **`PATCH ENABLED`** (teal) - and gets one more panel
right after the `.ini` half - **X** puts the patch in place (from
`games/<TITLE_ID>/<TITLE_ID>.xml` in the repo when the console has none) and
switches it on, **O** leaves `/data/GoldHEN` alone. The `.ini` half is already
written either way. When the
repo names a newer build, the first screen offers it: **X** downloads the plugin
and the `.pkg` (sizes and sha256 checked), and the package is installed by hand
through **Settings -> Package Installer**. Everything the app fetches - presets,
their patches, the plugin, the update, and the `/data/hz120/remote.txt` switch to
a mirror or your own server - is in [docs/remote.md](docs/remote.md).

The game list is read at app start: a game installed while the app is running
appears after closing (**O**) and reopening. The grid holds 512 titles - if a
library ever fills that, the message line says `LIST FULL: n TITLES, m LEFT OUT`.

### 5. Start the game

GoldHEN reads `plugins.ini` at every game launch, so nothing has to be restarted.
Only the games you enabled get the plugin; everything else is untouched - they
keep running in whatever the console is set to (2160p60 on a PS4 Pro with a 4K
TV). For a game you enabled the plugin switches the output to **1920x1080 @
120 Hz** (from 2160p60 if that is what the shell was on), reads the mode back,
and the cap (if on) follows the refresh. Closing the game puts the shell's own
mode back - 2160p60 on a 4K TV, 1080p60 if you set the console to 1080p.

---

## Safety

- **Nothing permanent.** The video mode a game asks for belongs to that process
  and is gone when the game closes. The plugin never writes the console's flash,
  NAND or registry, so at worst a bad experiment costs a reboot.
- **15 s countdown.** A mode the plugin has not seen before has to be kept: if no
  `keep-<TITLE>` file appears within 15 s it switches back to the previous mode
  by itself. The app stores your TV's EDID fingerprint as `trust=`, so on your
  own TV there is no countdown to answer; on another TV the 15 s rule applies.
- **Black screen?** It reverts after 15 s. If it does not, close the game
  (PS button -> Close Application).
- **Cap problems** (a crash at start, wrong frame rate)? Remove the `cap=` line
  from `/data/hz120/<TITLE_ID>.ini`, or switch the game off in the app.
- Full rules and failure modes: [docs/safety.md](docs/safety.md).

---

## The config file

```
/data/hz120/<TITLE_ID>.ini

hz120=1           force 1920x1080 @ 120 Hz output for this title (0/1)
cap=60            hold this title to 60 presented frames per second (0 = off;
                  20..120 accepted, the app steps OFF / 30 / 40 / 60 / 120)
trust=0x71cc4d27  EDID fingerprint of the TV it was enabled on (app-written)
```

`#` or `;` starts a comment, unknown keys are ignored.

The app's own language is the console's system language (English where there is
no translation: the app ships en, pt-PT, pt-BR, es, fr, de, it and nl). To force
another one, put `lang=de` on a line in `/data/hz120/hz120cfg.lang` - it wins
over the system setting ([docs/ui.md](docs/ui.md), "The language").

---

## Build

Needs LLVM 18, the
[OpenOrbis PS4 Toolchain](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain)
v0.5.4, GNU make, Git and a checkout of the
[GoldHEN plugin SDK](https://github.com/GoldHEN/GoldHEN_Plugins_SDK) -
[docs/build.md](docs/build.md) walks through the setup.

```powershell
.\build.ps1                # plugin + settings app (+ .pkg)
.\build.ps1 -Target plugin # just hz120.prx
.\build.ps1 -Target cfg    # just the settings app + .pkg
python tools\mkbuild.py    # build/: the two artefacts + latest.txt, the update the app offers
python tools\mkgames.py    # games/index.txt from the games/ folders, for the PRESET/PATCH tags
```

---

## Tools (PC side, Python 3 stdlib only)

| Tool | What it does |
|---|---|
| `tools/deploy.py` | copies `hz120.prx` to the console over FTP, edits `plugins.ini`, writes `<TITLE_ID>.ini` - sets up one game without the app |
| `tools/klogrec.py` | records the console's klog (TCP 3232) |
| `tools/pkgcheck.py` | checks a `.pkg`, hashes the eboot, verifies the console's copy over FTP |
| `tools/uipreview.py` | draws the app's screens on the PC (no console needed) -> `logs/preview1..10.png`; `--lang de` for another language |
| `tools/mkfont.py` | regenerates the app's bitmap font |
| `tools/mklang.py` | compiles `app/hz120cfg/lang/*.txt` into the app's string table, checking `%` specifiers, glyphs and fit |
| `tools/mkgames.py` | writes `games/index.txt` from the `games/` folders (the app's `PRESET` and `PATCH` tags) |
| `tools/ghpatch.py` | checks a `games/<TID>/<TID>.xml` against its `.ini` (`gamever=`/`patchname=`, title id, GoldHEN's settings-file name); `--host` compares with the console |
| `tools/mkbuild.py` | writes `build/` + `latest.txt` from the artefacts `build.ps1` made (the app's update check) |
| `tools/dt_sites.py` | scans an eboot dump (written by the plugin's `/data/hz120/dump` marker) for the `1/60` and `60.0` immediates -> a site list |
| `tools/mkpatch.py` | turns such a site list into a GoldHEN game-patch XML (`/data/GoldHEN/patches/xml/<TITLE_ID>.xml`) |

---

## More docs

[solution.md](docs/solution.md) - how it works (the mode switch, the cap hook,
the approaches that failed) - [safety.md](docs/safety.md) - blast radius and the
countdown contract - [build.md](docs/build.md) - toolchain, build, console
install, klog and FTP - [ui.md](docs/ui.md) - the app's design -
[remote.md](docs/remote.md) - presets, the update prompt, `remote.txt`.

---

## Per-game settings

[games/](games/README.md) holds one folder per title tested: the `.ini` that
worked on it (ready to copy to `/data/hz120/`) and any GoldHEN patch that belongs
with it (`/data/GoldHEN/patches/xml/`). Those titles get the `PRESET AVAILABLE`
tag in the app, so **Triangle** applies them straight from the repo - no FTP, no
copy. Where a title needs a GoldHEN patch, the folder also holds that patch as
`<TITLE_ID>.xml` and the `.ini` names it (`gamever=`, `patchname=`), so the app
offers it too (and the card shows `PATCH NEEDED` / `PATCH DISABLED` /
`PATCH ENABLED`): the whole setup - 120 Hz cap and patch - from one press.

---

## Tested games

| Game | Title ID | Hardware tested on | App setting | Needs first | Result | Preset created by |
|---|---|---|---|---|---|---|
| **Baja: Edge of Control HD** 01.00 | `CUSA07707` | PS4 PRO | 120 HZ ON, **CAP 120 FPS** | nothing | 90-100 fps on a 120 Hz output, no patch | Fuso90 |
| **Bloodborne** 01.09 | `CUSA03173` | PS4 PRO | 120 HZ ON, **CAP 40 FPS** | GoldHEN's *60 FPS (With Deltatime)* patch | locked at 40 fps on a 120 Hz output | i-snake-z |
| **Call of Duty: Black Ops** 01.08 | `CUSA57547` | PS4 PRO | 120 HZ ON, **CAP 60 FPS** | nothing | cap 120 does not work on this title (the fps counter jumps between 30 and 150, the game stutters); at 60 fps it holds steady on a 120 Hz output and the input lag is lower than on a 60 Hz output | i-snake-z |
| **Cuphead** 01.04 | `CUSA20499` | PS4 PRO | 120 HZ ON, **CAP 120 FPS** | nothing | runs at normal speed on a 120 Hz output with 120 fps | i-snake-z |
| **Crash Team Racing Nitro-Fueled** 01.21 | `CUSA13795` | PS4 PRO | 120 HZ ON, **CAP 40 FPS** | nothing | locked at 40 fps on a 120 Hz output | i-snake-z |
| **DARK SOULS III: The Fire Fades Edition** 01.03 | `CUSA07439` | PS4 PRO | 120 HZ ON, **CAP 40 FPS** | nothing | already unlocked on PS4 Pro; more stable at 40 fps, 120 Hz alone (cap 120) feels smoother | i-snake-z |
| **Dead Cells** 01.51 | `CUSA10484` | PS4 PRO | 120 HZ ON, **CAP 120 FPS** | nothing | runs at normal speed on a 120 Hz output with 120 fps | i-snake-z |
| **Disco Elysium** 01.24 | `CUSA26506` | PS4 PRO | 120 HZ ON, **CAP 60 FPS** | nothing | holds 60 fps on a 120 Hz output | Fuso90 |
| **Elden Ring** 01.24 | `CUSA18723` | PS4 PRO | 120 HZ ON, **CAP 40 FPS** | GoldHEN's *60 FPS* + *Resolution: 1080p (PS4 Pro)* patches | mostly locked at 40 fps on a 120 Hz output; for better graphics turn the forced 1080p off on a PS4 Pro - it then runs 30-40 fps, and is smoother than on a 60 Hz output | i-snake-z |
| **Ghost of Tsushima: Director's Cut** 02.24 | `CUSA13323` | PS4 PRO | 120 HZ ON, **CAP 40 FPS** | nothing | holds about 40 fps in the opening cutscene and drops to around 30 fps in gameplay, on a 120 Hz output | Fuso90 |
| **God of War Sons of Sparta** 01.01 | `CUSA57767` | PS4 PRO | 120 HZ ON, **CAP 120 FPS** | nothing | unlocked, runs between 90 and 120 fps on a 120 Hz output | i-snake-z |
| **Hades** 01.03 | `CUSA27387` | PS4 PRO | 120 HZ ON, **CAP 120 FPS** | nothing | runs at normal speed on a 120 Hz output with 120 fps | i-snake-z |
| **Hogwarts Legacy** 01.02 | `CUSA12771` | PS4 PRO | 120 HZ ON, **CAP 40 FPS** | nothing | holds 40 fps at stock resolution on a 120 Hz output; with GoldHEN's resolution patch at 25% it runs 90-100 fps at cap 120, but the image is very blurry | Fuso90 |
| **Hollow Knight** 01.02 | `CUSA13632` | PS4 PRO | 120 HZ ON, **CAP 120 FPS** | nothing | runs at normal speed on a 120 Hz output with 120 fps | i-snake-z |
| **Hollow Knight: Silksong** 01.11 | `CUSA39420` | PS4 PRO | 120 HZ ON, **CAP 120 FPS** | nothing | runs at normal speed on a 120 Hz output with 120 fps | i-snake-z |
| **Horizon Chase Turbo** 02.50 | `CUSA11275` | PS4 PRO | 120 HZ ON, **CAP 120 FPS** | nothing | 120 fps on a 120 Hz output | Fuso90 |
| **Horizon Zero Dawn** 01.54 | `CUSA10211` | PS4 PRO | 120 HZ ON, **CAP 120 FPS** | GoldHEN's *60 FPS Unlock* patch | 30 fps on a 120 Hz output, 40 looking at the sky | Fuso90 |
| **Minecraft** 03.43 | `CUSA00265` | PS4 PRO | 120 HZ ON, **CAP 120 FPS** | nothing | 60-80 fps in game and 120 fps in the menus on a 120 Hz output | i-snake-z |
| **Need for Speed: Heat** 01.07 | `CUSA15090` | PS4 PRO | 120 HZ ON, **CAP 120 FPS** | GoldHEN's *60 FPS* patch | 35-40 fps on a 120 Hz output, up to 52 at times | Fuso90 |
| **Need for Speed: Hot Pursuit Remastered** 01.03 | `CUSA23265` | PS4 PRO | 120 HZ ON, **CAP 60 FPS** | nothing | in the game's Performance mode (1080p @ 60) it holds a locked 60 fps on a 120 Hz output, with less input lag than on a 60 Hz output | Fuso90 |
| **Ratchet & Clank** 01.09 | `CUSA01073` | PS4 PRO | 120 HZ ON, **CAP 40 FPS** | GoldHEN's *60 FPS Unlock* patch | locked at 40 fps on a 120 Hz output | Fuso90 |
| **Red Dead Redemption** 01.03 | `CUSA36843` | PS4 PRO | 120 HZ ON, **CAP 40 FPS** | GoldHEN's *60 FPS* + *1080p for PS4 Pro on 4K Display* patches | locked at 40 fps on a 120 Hz output; 120 Hz alone (cap 60) feels smoother than a 60 Hz output, frame drops are less obvious at 120 Hz | i-snake-z |
| **Red Dead Redemption 2** 01.29 | `CUSA03041` | PS4 PRO | 120 HZ ON, **CAP 40 FPS** | GoldHEN's *Unlock FPS* patch | locked at 40 fps on a 120 Hz output | i-snake-z |
| **Sekiro: Shadows Die Twice** 01.00 | `CUSA12047` | PS4 PRO | 120 HZ ON, **CAP 40 FPS** | nothing | already unlocked on PS4 Pro; more stable at 40 fps, 120 Hz alone (cap 120) feels smoother | i-snake-z |
| **Spirit of the North** 01.07 | `CUSA17576` | PS4 PRO | 120 HZ ON, **CAP 40 FPS** | nothing | targets 60 fps but runs 45-55; held at 40 fps on a 120 Hz output | Fuso90 |
| **Wreckfest** 02.22 | `CUSA08652` | PS4 PRO | 120 HZ ON, **CAP 120 FPS** | nothing | 90-100 fps on a 120 Hz output; a race against 23 opponents drops it to about 50-60 fps | Fuso90 |

The number after a title is the game version (`APP_VER` of the installed title)
the row was measured on - the same number GoldHEN's app info shows. A title
that behaves differently after an update is worth re-checking: the cap is a
setting of the display, not of the game, but a title's own frame pacing can
change between versions.

**Preset created by** is who worked out and measured the `.ini` of that row: the
GitHub handle of whoever contributed it - `i-snake-z` for every row so far.

More games welcome - send the name, its title ID (on the card in the app) and what
you picked, and the row goes in with your handle in that column. The files for
each of these rows, ready to copy to the console, are in
[games/](games/README.md).

---

## Credits

The 1080p120 path comes from **[VCFG](https://github.com/vcfg-labs/vcfg)** by
[Melnikoff07](https://github.com/Melnikoff07) - a stock PS4 asking the display for
1920x1080 @ 120 Hz from inside a game process, which arrived there in
[v2.38-beta2](https://github.com/vcfg-labs/vcfg/releases/tag/v2.38-beta2). That is
the reference the mode switch in `hz120.prx` is built on.

The rest of this repo is its own work, written and measured on the console: the
frame-rate cap and the import-slot hook that installs it (the same call GoldHEN's
`force_30_fps.prx` uses to hold a title at 30 fps), the keep/revert contract, the
per-title ini and the "PS4 120Hz Unlock" settings app. What is left of the
approaches that did not work is in
[docs/solution.md](docs/solution.md#how-it-is-hooked-and-how-it-is-not).

Built with the [GoldHEN plugin SDK](https://github.com/GoldHEN/GoldHEN_Plugins_SDK)
and the [OpenOrbis PS4 Toolchain](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain).

---

## Legal

Homebrew for **your own** console. Not affiliated with, endorsed by, or
authorised by Sony Interactive Entertainment; "PlayStation", "PS4" and "GoldHEN"
are the property of their respective owners. Nothing in this repo contains or
distributes Sony code, keys, firmware or game files.

A plugin that changes the output mode can leave a game with a black picture or
crash it; read [docs/safety.md](docs/safety.md) before enabling anything. Use at
your own risk - no warranty of any kind.

Code is under the [MIT licence](LICENSE).

