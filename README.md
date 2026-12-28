# PS4 1080p120 - per-game 120 Hz output + frame-rate cap

A **GoldHEN plugin + settings app** that make a retail **PS4** (Pro, Slim or
base) output **1920x1080 @ 120 Hz** for the games you pick, with an optional,
rock-steady **frame-rate cap**: 120, 60, 40 or 30 fps, or off.

**Tested on a PS4 Pro** - FW 11.00, GoldHEN 2.4b18, a 1080p120 monitor - with
**Bloodborne** (with the 60 fps patch; the 40 fps cap then pulls it down to 40),
**Cuphead**, **Hollow Knight** and **Hollow Knight: Silksong** (120 Hz, no patch,
normal speed) and **Red Dead Redemption 2** (`CUSA03041`, with GoldHEN's *Unlock
FPS* patch). The [tested games](#tested-games) table at the end of this file has
the per-title settings.
It should work on a **base / Slim retail PS4** just the same - 120 Hz output comes
from the firmware, not from Pro hardware (VCFG reports 1080p120 running on a PS4
Slim); it is simply not tested on one here.

- **`plugin/hz120.prx`** - the plugin. GoldHEN loads it into the games named in
  `/data/GoldHEN/plugins.ini`, and into nothing else. It is the only thing that
  touches the display: at game start it asks for 1080p120 and, if you want, holds
  the frame rate to the cap you picked (120, 60, 40 or 30 fps).
- **`app/hz120cfg` - "PS4 120Hz Unlock"** - the settings app. It lists your games
  as cards: **X** turns 120 Hz on/off for the selected game, **R1** steps the
  frame-rate cap up and **L1** down - OFF / 30 / 40 / 60 / 120 fps, wrapping at
  both ends. All it does in the background is write two text files
  (`/data/hz120/<TITLE_ID>.ini` and the title's line in
  `/data/GoldHEN/plugins.ini`); it never changes the display itself.
  Two things it fetches from this repo over HTTPS: a card whose game is in
  [games/](games/README.md) carries a **`PRESET`** tag and **Triangle** applies
  the settings measured for it (stamping `trust=` for your TV), and at startup
  it checks `build/latest.txt` and **offers a newer build** - the plugin and
  the app - with X, downloading nothing unless you say yes
  ([docs/remote.md](docs/remote.md)).

**Both jobs are one plugin.** The 120 Hz switch *and* the frame-rate cap live in
`hz120.prx` (the cap is the `cap=` key of the title's ini). It is **not** a
GoldHEN built-in and there is no second plugin to install. The cap works by
pointing the game's own import of `sceVideoOutSetFlipRate` - the display's vblank
divider - at a small hook, which is the same call GoldHEN's `force_30_fps.prx`
uses to hold a title at 30 fps. Use one or the other for a game, not both.

---

## Contents

**Games:** [Tested games](#tested-games) - one row per title, the settings that
work on it - and [Per-game settings](#per-game-settings) - the `.ini` files to
copy to the console.

- [Which cap to use](#which-cap-to-use)
- [Why 40 fps at 120 Hz instead of 30 fps at 60 Hz (or 60 fps at 60 Hz)](#why-40-fps-at-120-hz-instead-of-30-fps-at-60-hz-or-60-fps-at-60-hz)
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
120, 60, 40, 30, OFF); both wrap, so either button always takes the next step
from wherever the title is. Every nonzero state is a vblank divider a 120 Hz
output holds exactly, so the frame pacing is the display's own:

| cap | a flip every ... vblank | holds the title to | when |
|---|---|---|---|
| OFF | title's own choice | whatever the game asks for | the default - a title happy at 120 fps |
| 30 | 4th | 30 fps | a title that wants 30 fps |
| 40 | 3rd | 40 fps | 30 fps titles with a 60 fps patch (Bloodborne) - see below |
| 60 | 2nd | 60 fps | **a title whose logic breaks at 120 fps**: the output stays 120 Hz, the game runs at the 60 it was written for |
| 120 | 1st | 120 fps (1 : 1) | keep a title at 120 even if it sets a divider itself |

`cap=60` on a 120 Hz output is the safe setting for a game that misbehaves at
120: each rendered frame is shown for 2 refreshes, so the game loop settles at
its intended 60 frames per second while the HDMI link never leaves 1080p120. A
title that already locks itself to 60 loses nothing - it gets a perfectly even
cadence. A title whose logic steps a fixed 1/60 s per frame is the case for it:
at 120 fps it runs at double speed, so it wants `cap=60` or 120 Hz off.

**What a cap cannot do:** it throttles *presentation*. A title that renders
without waiting on its flips is not slowed down by it, and a title that reads the
output refresh and scales its logic by that number still sees 120 Hz - for those,
leave 120 Hz off for that game.

---

## Why 40 fps at 120 Hz instead of 30 fps at 60 Hz (or 60 fps at 60 Hz)

|                            | 30 fps on 60 Hz | 40 fps on 120 Hz | 60 fps on 60 Hz |
|----------------------------|-----------------|------------------|-----------------|
| frames per second          | 30              | **40**           | 60              |
| time per game frame        | 33.3 ms         | **25 ms**        | 16.7 ms         |
| screen refreshes per frame | 2               | 3                | 1               |
| screen refresh interval    | 16.7 ms         | 8.3 ms           | 16.7 ms         |
| frame cadence              | even            | even - 120 / 40 = exactly 3 | even |

How to read it: **time per game frame** is how long one drawn frame stays on
screen - a new frame every 33.3 ms at 30 fps, every 25 ms at 40 fps, every 16.7 ms
at 60 fps. **Screen refresh interval** is something else: it is how often the TV
itself redraws the picture, whether or not the game has a new frame - 1/60 s =
16.7 ms on a 60 Hz output, 1/120 s = 8.3 ms on a 120 Hz output. So at 40 fps on
120 Hz each game frame is held for 3 screen redraws of 8.3 ms (3 × 8.3 = 25 ms);
at 30 fps on 60 Hz for 2 redraws of 16.7 ms (2 × 16.7 = 33.3 ms); at 60 fps on
60 Hz for exactly 1 (16.7 ms).

What that buys you in a game:

- **33 % more frames than 30 fps - and exactly halfway to 60.** 40 fps is 67 % of
  60 fps where 30 fps is 50 %. Look at the frame times: 25 ms sits dead centre
  between 33.3 ms (30 fps) and 16.7 ms (60 fps), 8.3 ms from either. That is why
  40 fps on 120 Hz feels much closer to 60 than to 30.
- **Cheaper than 60 fps.** Every frame gets 50 % more time to render than at
  60 fps (25 ms vs 16.7 ms) - 33 % fewer frames per second to draw. For a console
  in a heavy title that is the difference between "holds 60" and "does not".
- **Up to 8.3 ms less input lag than 30 fps.** A frame lasts 25 ms instead of
  33.3 ms, so the picture follows your input that much sooner.
- **Still perfectly even pacing.** 40 divides 120 exactly (every frame is shown
  for 3 refreshes), so there is no judder and no uneven cadence - the evenness of
  60 on 60, not the coarse steps of some in-between mode. That is what makes 40
  the sweet spot on a 120 Hz output: 45 or 50 fps would not divide.
- **The screen redraws twice as often.** A 120 Hz output refreshes every 8.3 ms
  instead of 16.7 ms, so a finished frame reaches the screen sooner, and many
  120 Hz TVs have a lower input-lag figure in their 1080p120 mode than at 60 Hz.

The cap is the display's own vblank divider (`sceVideoOutSetFlipRate`): 40 fps on
120 Hz means "every 3rd vblank", and no game code is modified.

**The one catch:** the cap can only hold a game to 40 fps if the game can render
faster than 30 in the first place. That is why every tested title uses a patch
first - GoldHEN's *Unlock FPS* for RDR2, or the 60 fps patch for Bloodborne (the
cap then overrides the 60 it asks for and keeps it at 40).

---

## Screenshots

**PS4 120Hz Unlock** - Bloodborne and Red Dead Redemption 2 with **120 HZ ON THIS
TV** and a cap line (**CAP 40 FPS**; the screenshot predates the selectable cap
and still reads **CAP AT 40 ON**). The header chip reads `1920X1080 @ 60 HZ` because the
dashboard is at 60 Hz: the app only edits the ini files, it never changes the
display itself.

![PS4 120Hz Unlock](docs/img/app.jpg)

**Bloodborne, 60 fps patch + `cap=40`** - GoldHEN's overlay (bottom left) reads
**FPS 39.94**, and the monitor's own Information page reads **120 Hz** /
**1920x1080 / 120 Hz**:

![Bloodborne at 40 fps on a 1920x1080 / 120 Hz output](docs/img/bloodborne-120hz.jpg)

---

## What you need

- **a retail PS4** - PS4 Pro (what it was tested on: FW 11.00, GoldHEN 2.4b18 with video output set to 1080p),
  base or Slim (same firmware, same mechanism - just not tested here) - with
  **GoldHEN**
- a **TV / monitor that accepts 1080p120** on the HDMI input you use (switch that
  input to "Enhanced HDMI" / "HDMI 2.0" in the TV menu if it has such a setting)
- two files - `plugin/build/hz120.prx` and
  `app/hz120cfg/IV0000-HZCF00001_00-HZ120CFG00000000.pkg` - from the
  [Releases](../../releases) page, or built yourself (see [Build](#build))

---

## Install

### 1. Put the plugin in `/data/GoldHEN/plugins/`

`hz120.prx` has to sit in the folder GoldHEN loads plugins from:
`/data/GoldHEN/plugins/hz120.prx`. Copy it there from the PC - FileZilla, PS4
Xplorer, or curl against GoldHEN's FTP server (port 2121, anonymous):

```powershell
curl.exe --ftp-method nocwd -T plugin\build\hz120.prx `
    ftp://<console-ip>:2121/data/GoldHEN/plugins/
```

GoldHEN's FTP server serves one client at a time and stops answering after a
session: toggle it off/on in GoldHEN's settings before you retry.

One thing not to worry about: the prx is a fake-SELF, and GoldHEN's FTP server
hands a fake-SELF back *decrypted*, so `SIZE`/`RETR` (and any client that lists
it afterwards) report an unpacked ELF - 115,056 bytes instead of the 92,224 that
were written. `LIST` shows the real on-disk size and the console loads the file
correctly; the plugin's own log (`/data/hz120/hz120-<TITLE_ID>.log`, line 1:
`plugin_load 1.0.4 ...`) is the proof of what actually ran.

The mode has to be right, though: GoldHEN's plugins loader opens the prx with an
access check, and a file **without the execute bit** is refused with
`VOP_ACCESS() error` / `Error code 0x8002000d` in the klog - the game then runs
at 60 Hz and the plugin never loads. GoldHEN's FTP server (and the `curl`
command above) create the file `0777`, so that path is fine; a copy made by
FileZilla or PS4 Xplorer needs `chmod 777` (FileZilla: right click -> File
attributes -> `777`). The app sets the mode itself for the plugin it writes and
repairs it on every start, so the in-app update never has this problem.

### 2. Install the app

Copy `IV0000-HZCF00001_00-HZ120CFG00000000.pkg` to the console (a USB stick, or
`/data/pkg/` over FTP) and install it with **Settings -> Package Installer**. A
**PS4 120Hz Unlock** tile appears on the home screen.

### 3. Enable your games

Open **PS4 120Hz Unlock**. The grid lists the games installed on the console
(homebrew is left out), A to Z by name. Move with the d-pad, press **X** on a
game to turn 120 Hz on for it, **R1** to step the frame-rate cap up and **L1**
to step it down (OFF / 30 / 40 / 60 / 120 fps), **O** to exit.

That is the whole setup: the app writes `/data/hz120/<TITLE_ID>.ini` and the
title's line in `/data/GoldHEN/plugins.ini`. The top bar shows `PLUGIN OK` when
`/data/GoldHEN/plugins/hz120.prx` is in place - `PLUGIN MISSING` in red means
step 1 has not been done. In that case the app fetches the plugin itself at
startup (the `build/hz120.prx` the repo's manifest names, sha256 checked, written
0777 - the mode GoldHEN's loader needs) and the message line says `PLUGIN 1.0.4
INSTALLED FROM THE REPO`; it needs a network, and only when the file is not
there at all.

A card whose game has a measured `.ini` in [games/](games/README.md) shows a
teal **`PRESET`** tag (grey **`PRESET OK`** when the card already is that
preset, TV included): press **Triangle** on it and the app fetches
`games/<TITLE_ID>/<TITLE_ID>.ini`, writes its `hz120=` / `cap=` and stamps
`trust=` for your TV - one button instead of setting the two by hand. Without
a network there are simply no tags, and nothing else changes.

When the repo's `build/latest.txt` names a newer version than the app, the first
screen after loading asks `UPDATE AVAILABLE - (X) UPDATE NOW / (O) NOT NOW`;
**X** downloads the plugin and the package, checks both against the sizes and
sha256 in the manifest, replaces `/data/GoldHEN/plugins/hz120.prx` (chmod'ed to
`0777` as it is written - the mode the loader needs) and puts the `.pkg` in
`/data/pkg/`. The result panel then says `PLUGIN UPDATED - APP IN /DATA/PKG`,
`CLOSE THE APP, THEN INSTALL THE NEW APP` / `SETTINGS > PACKAGE INSTALLER`, and
offers **(X) CONTINUE** (back to the grid, the message line repeats the step)
or **(O) EXIT** (closes the app, ready for the installer). Installing the
package is **Settings -> Package Installer**, like any other package (the app
never installs itself; [docs/remote.md](docs/remote.md) has the three measured
reasons). **O** on the offer itself leaves it for the next start (the header
keeps an `UPDATE n.n.n` chip for the session).

The list is read when the app starts, so a game installed while the app is
sitting in the background appears after closing (**O**) and reopening it. The
grid holds 512 titles; if a library ever fills that, the message line says
`LIST FULL: n TITLES, m LEFT OUT` instead of leaving the rest out quietly.

#### Where the app downloads from: `/data/hz120/remote.txt`

Presets (Triangle), the plugin restore and the update all come from GitHub by
default. To fetch from somewhere else instead - a mirror, or the repo folder
served off a PC with `python -m http.server` - put one line in
`/data/hz120/remote.txt`:

```
github                          the repo (the default; deleting the file does the same)
http://192.168.1.50:8080/       your own server, URL ending in '/'
```

The file is read at every start, so switching is a one-line edit (FTP it, or
`tools/deploy.py`); the klog says which base it took
(`remote: base: GitHub …` / `remote: base from /data/hz120/remote.txt: …`).
[docs/remote.md](docs/remote.md) has the details, including how to walk the
update flow against your own copy with a fake `version=`.

### 4. Start the game

GoldHEN reads `plugins.ini` at every game launch, so nothing has to be restarted.
Only the games you enabled get the plugin; everything else is untouched. The
plugin switches the display to 1920x1080 @ 120 Hz, reads the mode back, and the
cap (if on) follows the refresh.

### Controls

| Button  | Does                                          |
|---------|-----------------------------------------------|
| X       | 120 Hz on/off for the selected game           |
| L1 / R1 | frame-rate cap: R1 higher, L1 lower          |
| Triangle | apply the repo's recommended settings for the selected game (needs the `PRESET` tag) |
| d-pad   | move the cursor between games                 |
| O       | exit                                          |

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
python tools\mkgames.py    # games/index.txt from the games/ folders, for the PRESET tags
```

---

## Tools (PC side, Python 3 stdlib only)

| Tool | What it does |
|---|---|
| `tools/deploy.py` | copies `hz120.prx` to the console over FTP, edits `plugins.ini`, writes `<TITLE_ID>.ini` - sets up one game without the app |
| `tools/klogrec.py` | records the console's klog (TCP 3232) |
| `tools/pkgcheck.py` | checks a `.pkg`, hashes the eboot, verifies the console's copy over FTP |
| `tools/uipreview.py` | draws the app's screens on the PC (no console needed) -> `logs/preview1..7.png`; also runs the A-Z rule and the sha256 test vectors |
| `tools/mkfont.py` | regenerates the app's bitmap font |
| `tools/mkgames.py` | writes `games/index.txt` from the `games/` folders (the app's `PRESET` tags) |
| `tools/mkbuild.py` | writes `build/` + `latest.txt` from the artefacts `build.ps1` made (the app's update check) |
| `tools/dt_sites.py` | scans an eboot dump (written by the plugin's `/data/hz120/dump` marker) for the `1/60` and `60.0` immediates -> a site list |
| `tools/mkpatch.py` | turns such a site list into a GoldHEN game-patch XML (`/data/GoldHEN/patches/xml/<TITLE_ID>.xml`) |

---

## More docs

- [docs/solution.md](docs/solution.md) - how it works: why a game process can ask
  for a mode the shell does not offer, the patch design, the step list
- [docs/safety.md](docs/safety.md) - blast radius, prohibitions, the countdown
  contract
- [docs/build.md](docs/build.md) - toolchain setup, build, console install, klog
  and FTP details
- [docs/ui.md](docs/ui.md) - the app's design: cards, header chips, colours
- [docs/remote.md](docs/remote.md) - the two HTTPS features: the `PRESET` tag and
  Triangle, the `build/` manifest and the startup update prompt, `remote.txt`
  (GitHub or your own server), what they do not protect against

---

## Per-game settings

[games/](games/README.md) holds one folder per title tested: the `.ini` that
worked on it, ready to copy to `/data/hz120/`, and any GoldHEN patch that
belongs with it in `/data/GoldHEN/patches/xml/`. The app reads
`games/index.txt` (written by `tools/mkgames.py`) at startup: those titles get
the `PRESET` tag and **Triangle** applies their settings straight from the
folder - no FTP, no copy ([docs/remote.md](docs/remote.md)).

---

## Tested games

| Game | Title ID | Hardware tested on | App setting | Needs first | Result |
|---|---|---|---|---|---|
| **Bloodborne** | `CUSA03173` | PS4 PRO | 120 HZ ON, **CAP 40 FPS** | GoldHEN's *Unlock FPS* patch | locked at 40 fps on a 120 Hz output |
| **Cuphead** | `CUSA20499` | PS4 PRO | 120 HZ ON, **CAP 120 FPS** | nothing | runs at normal speed on a 120 Hz output with 120 fps|
| **Crash Team Racing Nitro-Fueled** | `CUSA13795` | PS4 PRO | 120 HZ ON, **CAP 40 FPS** | nothing | locked at 40 fps on a 120 Hz output |
| **DARK SOULS III: The Fire Fades Edition** | `CUSA07439` | PS4 PRO | 120 HZ ON, **CAP 40 FPS** | nothing | already unlocked on PS4 Pro; more stable at 40 fps, 120 Hz alone (cap 120) feels smoother |
| **Dead Cells** | `CUSA10484` | PS4 PRO | 120 HZ ON, **CAP 120 FPS** | nothing | runs at normal speed on a 120 Hz output with 120 fps|
| **God of War Sons of Sparta** | `CUSA57767` | PS4 PRO | 120 HZ ON, **CAP 120 FPS** | nothing | unlocked, runs between 90 and 120 fps on a 120 Hz output |
| **Hades** | `CUSA27387` | PS4 PRO | 120 HZ ON, **CAP 120 FPS** | nothing | runs at normal speed on a 120 Hz output with 120 fps|
| **Hollow Knight** | `CUSA13632` | PS4 PRO | 120 HZ ON, **CAP 120 FPS** | nothing | runs at normal speed on a 120 Hz output with 120 fps|
| **Hollow Knight: Silksong** | `CUSA39420` | PS4 PRO | 120 HZ ON, **CAP 120 FPS** | nothing | runs at normal speed on a 120 Hz output with 120 fps|
| **Red Dead Redemption 2** | `CUSA03041` | PS4 PRO | 120 HZ ON, **CAP 40 FPS** | GoldHEN's *Unlock FPS* patch | locked at 40 fps on a 120 Hz output |
| **Sekiro: Shadows Die Twice** | `CUSA12047` | PS4 PRO | 120 HZ ON, **CAP 40 FPS** | nothing | already unlocked on PS4 Pro; more stable at 40 fps, 120 Hz alone (cap 120) feels smoother |

More games welcome - send the name, its title ID (on the card in the app) and what
you picked. The files for each of these rows, ready to copy to the console, are
in [games/](games/README.md).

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