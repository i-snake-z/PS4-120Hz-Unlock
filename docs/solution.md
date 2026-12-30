# The solution: a per-game patch plugin

## What the project is now

A GoldHEN plugin (`plugin/`, builds `hz120.prx`, copied to
`/data/GoldHEN/plugins/` on the console) plus a small settings app
(`app/hz120cfg`, **PS4 120Hz Unlock**) that writes one config file per game and
the title's line in `plugins.ini`. Nothing else: no shaders, no framegen, no GPU
overlay, no engine tables.

**The plugin is the only thing that ever changes the display.** The app only
writes text.

## Why a plugin, and why per game

GoldHEN loads a plugin **only into the titles named in
`/data/GoldHEN/plugins.ini`**:

```ini
[CUSAxxxxx]
/data/GoldHEN/plugins/hz120.prx
```

That section *is* the per-game switch. A title without a section never sees the
plugin, so a patch cannot leak into the dashboard or another game, and the app
does not have to do anything clever to turn a patch on or off - it edits one
line.

Per-title settings live beside it, one flat file per title, so they are easy to
read from a PC, easy to back up and easy to delete:

```
/data/hz120/<TITLE_ID>.ini
    hz120=1      ask the console for 1920x1080 @ 120 Hz output
    cap=60       hold the title to 60 presented frames per second (0 = off)
```

The folder is created on demand: the app does `mkdir("/data/hz120")` before its
first save, and the plugin does the same at load. A console that has never run
either has no such folder, and the folder cannot be left to the plugin alone -
the plugin only loads into a title that is already in `plugins.ini`, which is
written after the ini.

## The 120 Hz mechanism

Retail firmware already knows 1080p120 - PSVR drives 120 Hz panels. What it
does not do is offer that mode to a TV. Inside a game process the mode can
nevertheless be asked for directly, and this is what works (it is the same path
VCFG uses, reverse-engineered on the console):

1. **Resolve the calls at run time** (`sceKernelDlsym`), not at link time, so the
   plugin drags no extra module into the game:
   `sceAvSettingChangeOutputMode3` (`libSceAvSetting`),
   `sceVideoOutGetCurrentOutputMode_` / `sceVideoOutGetResolutionStatus`
   (`libSceVideoOut`).
2. **Build the 32-byte mode descriptor** (`common/avs.h`): size 0x20, encoding 1
   (RGB 4:4:4), depth 24, resolution 11 (1080p), refresh ordinal **13**
   (119.88 Hz; 3 = 59.94 Hz), rest as read from the current mode.
3. **Open a credential window**: `orbis_syscall(500, 2, &backup)` (GoldHEN's
   jailbreak) upgrades the process credentials for the call, then
   `orbis_syscall(500, 3, &backup)` puts the old ones back. Inside a game this
   is required: without it `libSceAvSetting` answers "no device".
4. **Ask**: `ChangeOutputMode3(0x7000, NULL, NULL, &mode, NULL, NULL, 0)`. One
   refusal code means "that rate is not in the TV's own list" (`0x809a0005`); the
   same request with flag `0x8000` is then accepted. **Only** that code is asked
   again - any other answer is the last word, logged and left alone.
5. **Read the mode back** and compare the refresh ordinal.

### The resolution is asked for, not inherited (1.0.6)

The descriptor's `resolution` field is **11 (1080p) whatever the console is on
now** - 1080p120 is the only 120 Hz mode there is. Up to 1.0.5 that field was
copied from the current mode, which works at 1080p and is impossible at 2160p: a
PS4 Pro whose shell runs at 2160p60 was asked for 2160p120 and got `0x809a0005`.
Measured on the 4K TV (EDID `0xd47b99b7`), CUSA03173, plugin 1.0.5:

```
[hz120] cur(dev=0x7000) enc=1 range=1 color=2 depth=24 refresh=3 (60Hz) res=12
[hz120] switch: asking for res=12 refresh=13 (from refresh=3 enc=1 range=1 color=2 depth=24)
[hz120] switch: ChangeOutputMode3 rc=0x809a0005 - the mode was NOT changed
```

and the same console and title with 1.0.6:

```
[hz120] switch: console is at res=12 - asking for 1080p with the 120 Hz (the 120 Hz mode exists at 1080p only)
[hz120] switch: asking for res=11 refresh=13 (from refresh=3 res=12 enc=1 range=1 color=2 depth=24)
[hz120] switch: readback refresh=13 (120Hz) res=11 enc=1 depth=24
[hz120] plugin_load done: 120 Hz is on, cap=40 -> 40 fps
```

The way back did not change: the marker holds the descriptor that was on screen
(2160p included) and `avs_mode_build_60()` restores it, so closing the title
returns the shell to 2160p60. One rule was added to `recover_from_marker()`: the
saved descriptor is only replayed while the display is still on 120 Hz. A display
already back in the 60 Hz family is the shell's own mode, and the marker is only
dropped - which also keeps a resolution changed in the meantime from being
overwritten with the stale one:

```
[hz120] marker: display is already back at 60 Hz (refresh=3 res=12) - dropping the marker (saved refresh=3 res=11)
```

That line is CUSA03041 at 1.0.6: its marker had been written on the 1080p monitor
(res=11) and the next launch came on the 4K TV (res=12). The 1.0.5 code replayed
that marker always - `revert_mode(&pre, ...)` restores the saved descriptor as it
is, resolution included - so the console would have been asked for the saved
1080p@60 before the switch. That is the path the 1.0.6 rule closes.

### HDR at 1080p120 (1.0.7)

A title asks for HDR with `sceVideoOutConfigureOutputMode_`: a 32-byte mode
struct on its stack with `colorimetry = 12` (BT.2020 + PQ) and its resolution
and refresh left `0xff`/`~0` ("any") - CUSA03041's request at `0x7eeb1fd80`.
That call is only a **colour-space switch**: the resolution and refresh in it
are the console's system mode, and any concrete value is refused. Measured on a
4K shell (EDID `0xd47b99b7`, CUSA03041, 1.0.6 probe), every form with a
resolution in it came back `0x80290016`
(`ORBIS_VIDEO_OUT_ERROR_UNSUPPORTED_OUTPUT_MODE`): `res=11 refresh=13
colorimetry=12 depth=36`, the same at `depth=24`, and `res=11` with the refresh
left "any". So the console's HDR is 2160p60 HDR - a mode a 1080p120 display
cannot lock - and passing the request through is a black screen.

The colour space is therefore applied by `sceAvSettingChangeOutputMode3`, the
call that owns the display, on the 1080p120 mode already on screen
(`guard_vout_config` in `plugin/main.c`):

1. the descriptor is the **current** mode (`read_cur`) with `colorimetry` set to
   12 for an HDR ask and to the console's own SDR value otherwise, `depth` 36
   for the HDR ask (24 for SDR), `resolution=11`, `refresh=13`;
2. `ask_mode()` makes the call - the `Ask` fails with `0x809a0005` on flag 0 and
   is taken with flag `0x8000` - and retries once at `depth=24` if 36 is refused;
3. `read_cur` reads the result back: **`colorimetry` becomes 13** where SDR
   reads 2, and `depth` 36. That readback is what says HDR is on;
4. the title's own call is then answered by the plugin on a 4K shell (it would
   otherwise go to 2160p60 HDR), and forwarded on a shell set to 1080p, where it
   lands on 1080p60 HDR and the re-ask brings it back to 1080p120 at depth 36.

Measured on the 4K shell, CUSA03041 (RDR2, `logs/run6.log` in the working
session): `rc=0x0`, `readback refresh=13 res=11 colorimetry=13 depth=36`, HDR on
at 1080p120 without leaving the mode, and no 2160p or 60 Hz step in the log.
Byte 6 of the descriptor is the colour space in both directions after all
(`common/avs.h` said it was request-only), which is why the readback is the
HDR indicator. With HDR off in the PS4 settings, or a display without HDR, the
colour space is left alone: the game's HDR switch is not even offered there
(1080p SDR monitor, CUSA03041).

### 0x7000

`0x7000` is the device id the working call is made against. It was the one value
in this chain not confirmed **on this console** inside a game, and step 1 of the
plugin was that check. Answered on CUSA03041 (RDR2, appver 01.29, FW 11.00,
GoldHEN 2.4b18):

```
[hz120] sceAvSettingInit rc=0x00000000 (full_jb=0 broken=0)
[hz120] cur(dev=0x7000) rc=0x00000000 size=0x20 enc=1 range=1 color=2 depth=24 refresh=3 (60Hz) res=11
[hz120] edid rc=0 crc32=0x71cc4d27 mfg=001e
```

So the device answers inside a game, the credential window is accepted, and the
mode that comes back is the one on screen (ordinal 3 = 59.94 Hz).

## Safety rails (the same ones the working implementation uses)

- The **marker file** `/data/hz120/hz_live-<TITLE_ID>` is written *before* the
  display is touched: the pre-switch descriptor plus the EDID fingerprint, so a
  revert knows what to go back to and refuses to apply one monitor's mode to
  another one.
- **15 second confirm**: after the switch the plugin waits for a `keep-<TITLE>`
  file. No file, no keep: it reverts by itself.
- **Revert on unload** and on the next `plugin_load`, so a console that was
  switched and then crashed or rebooted comes back on its own.
- If restoring the credentials fails, the plugin stops switching anything for the
  rest of the session and logs it.
- Every failure path is *log and do nothing*. No retry loops, no second path.

`safety.md` keeps the standing prohibitions: no flash, no registry, no system
module patching.

## What is done, in order

| Step | State | What it proves |
|---|---|---|
| 1. read-only plugin | **done** (console, CUSA03041) | the plugin loads into one game only; `0x7000` answers; the credential window works; the ini is read |
| 2. 120 Hz write + 15 s revert + marker | **done** (console, CUSA03041) | the display goes to 120 Hz, the readback says so, and it comes back by itself |
| 3. keep-file and revert on next load | **done** (console, CUSA03041) | the switch survives a normal session and a crash |
| 4. `cap` (vblank divider, import hook) | **done** (console, CUSA03041) | `cap=40` on 120 Hz holds the title at 40 fps |
| 5. the app UI | to do | toggling a patch is one line in a file |
| 6. overlay (optional) | deferred | an on-screen countdown for step 2 |

Measured for step 2 (`/data/hz120/hz120-CUSA03041.log`):

```
[hz120] switch: asking for res=11 refresh=13 (from refresh=3 enc=1 range=1 color=2 depth=24)
[hz120] ask: 0x809a0005 not in the display's own list - one retry with flag 0x8000
[hz120] switch: readback refresh=13 (120Hz) res=11 enc=1 depth=24
[hz120] keep: no keep file after 15 s - reverting by itself     <- run without a keep file
[hz120] revert(no-keep): ChangeOutputMode3 rc=0x00000000 -> refresh=3 res=11
```

and with a keep file written 2 s after the marker appeared:

```
[hz120] switch: readback refresh=13 (120Hz) res=11 enc=1 depth=24
[hz120] keep: confirmed - holding 120 Hz until the title exits
[hz120] plugin_load done: 120 Hz is on
```

One thing the console taught us that the design assumed otherwise: GoldHEN
2.4b18 does **not** call `plugin_unload` when the title exits. The process is
terminated and the log simply ends, so `recover_from_marker()` at the next load
is the path that actually puts the display back (the shell re-takes the display
at title exit anyway). That recovery, with the marker left on disk from the
previous session, logs:

```
[hz120] marker: left behind (saved refresh=3 res=11) - restoring it
[hz120] revert(marker): ChangeOutputMode3 rc=0x00000000 -> refresh=3 res=11
```

## The FPS cap: a vblank divider, not a timer

`sceVideoOutSetFlipRate(handle, rate)` is a **vblank divider**: 0 = a flip on
every vblank, 1 = every 2nd, 2 = every 3rd, so the rate a title can present is
`refresh / (rate + 1)`. GoldHEN's own `force_30_fps.prx` is 20 lines that pass
`1` on a 60 Hz output; that is where the arithmetic comes from. On a 120 Hz
output the same call gives **120 / 60 / 40 / 30** fps for rate 0 / 1 / 2 / 3.

So `cap=N` in the title's ini becomes `k = ceil(refresh / N)` vblanks per frame
and rate `k - 1`: `cap=40` on 120 Hz is rate **2**. A cap that does not divide
the refresh rounds **down** to one that does (a cap is "at most") and the log
line says what it really gives. No timer, no `sceKernelUsleep` shortfall, no
frame jitter, nothing spinning: the pacing is the display's own.

The app steps a title through exactly those four dividers plus off - **OFF /
30 / 40 / 60 / 120** in ascending order (`ui_cap_cycle` in
`app/hz120cfg/src/ui.h`), R1 walking it forward and L1 backward, both wrapping
(`ui_cap_next` / `ui_cap_prev`); any other value in an ini (20..120 is accepted
by `common/hzcfg.h`) is shown as the nearest offered one and rewritten on the
next save. `cap=60` is the one for a title whose 60 fps logic breaks when frames
arrive twice as fast as it expects: the output stays 1920x1080 @ 120 Hz, each
rendered frame is held for 2 vblanks, and the game loop settles at 60.
`cap=120` is the opposite extreme - it passes rate 0 even if the title asks for
a divider itself.

### How it is hooked (and how it is not)

Measured on CUSA03041 with the title running (three attempts, all in the log):

1. **Inline hook of `sceVideoOutSetFlipRate` (0x80045fde0) - dead end.** The
   export is an ordinary function whose first 14 bytes are
   `55 48 89 e5 41 57 41 56 53 50 41 89 f6 e8 xx xx xx xx`, i.e. a `call rel32`
   inside the window a detour has to copy. The GoldHEN plugin-SDK detour copies
   those bytes to a stub page 25 GB away; the relative call lands elsewhere and
   the title dies on its first call. Refusing a prologue that is not
   position-independent fixed the crash and left the cap doing nothing - that
   call cannot be relocated from that address at all.
2. **A hook on the `sceVideoOutSubmitFlip` export never fires** (0x80045f8a0,
   relocatable prologue, hook installs cleanly): the game does not call its
   frames through that export, so the export is not where a title's frames are.
3. **What works: the eboot's own import slot.** One 8-byte slot in the title's
   data (`0x7aeec20` for this build of CUSA03041) holds the address of
   `sceVideoOutSetFlipRate`. Writing the address of the hook function there is
   enough: no instruction is patched, nothing is relocated, the original is
   reached by its real address, the hook is a plain C call. The eboot cannot be
   walked by its ELF header (at the load address `0x400000` there is no
   `7f 45 4c 46`), so the segments come from `sceKernelGetModuleInfo` (module
   whose first segment is at the load address); executable segments are never
   scanned, and the slot pages are made writable with `sceKernelMprotect`. The
   original pointers are restored on unload.

Nothing in the plugin asks the kernel for a thread, and nothing modifies code.

Measured, with `cap=40` and the game's own "Unlock FPS" patch on:

```
[hz120] cap: want=40 display=120Hz -> divisor=2 gives=40 fps
[hz120] import setfliprate: module 'eboot.bin' base 0x400000 segments=3
[hz120] import setfliprate: slot 0x7aeec20 -> hook 800844a20
[hz120] plugin_load done: 120 Hz is on, cap=40 -> 40 fps
[hz120] fliprate: game asked 0 (handle=1309737472) -> passed 2; cap=40 on 120 Hz gives 40 fps (divisor 2, t=7128523)
```

The GoldHEN FPS counter then reads **~40**. RDR2 asks for rate 0 on one launch
and rate 1 on another (60 fps on a 120 Hz output); with a cap both become the
divider the ini asks for. The plugin also tries to point a hook at
`sceVideoOutGetFlipStatus` to log the presented rate itself - this eboot does
not import it, so the reading is the overlay's; in titles that do poll it the
log gets `flips: N in 2.000 s = X fps` lines.

#### A title that imports no `SetFlipRate` at all (1.0.8)

CUSA57547 (Call of Duty: Black Ops) imports **4 of the 41 VideoOut names** -
`Open`, `SubmitFlip`, `SetBufferAttribute`, `RegisterBuffers` - and
`sceVideoOutSetFlipRate` is not one of them. There is no slot to point, so the
1.0.7 plugin logged:

```
[hz120] cap: want=60 display=120Hz -> divisor=1 gives=60 fps
[hz120] import setfliprate: no data slot in the eboot holds 0x80045fde0 - nothing pointed
[hz120] cap: the SetFlipRate import of this title was not found - no cap
```

and the cap did nothing: the title ran free, the overlay read 30-150 fps. The
SubmitFlip slot *is* imported, so its hook fires on every frame
(`g_flip_hooked`). When the SetFlipRate import is missing but that slot was
hooked, `cap_install` sets `g_cap_direct` and `watch_submitflip` makes the same
call itself, **once**, on the handle the title's own first flip carries:

```
[hz120] cap: SetFlipRate(handle=1309737216, rate=1) rc=0x00000000 -> 60 fps (cap=60)
```

Same divisor arithmetic as the hooked path (`120 / (divisor + 1)`), so the cap
means what it always did; `cap=0` and every title that does import the call are
untouched (`g_cap_direct` is only set when the import is absent). Measured: at
`cap=60` the title holds a steady 60 fps on 120 Hz. At `cap=120` (rate 0 = a
flip on every vblank = the console's default) there is nothing to set and the
title still swings 30-150: its limiter is its own, so the preset for it is
`cap=60`. A one-flip-in-flight pacer in the SubmitFlip hook (hold the flip while
more than one earlier one is still pending, judged on `sceVideoOutGetFlipStatus`)
was tried for the 120 case and dropped - the game still swung.

A title that steps its logic by a fixed 1/60 s per presented frame cannot be
helped by a setting: at 120 fps it runs at double speed, so the answer is
`cap=60` on a 120 Hz output - the display never leaves 1080p120 and the game
runs at the 60 it was written for. Changing what a title does at 120 fps is its
own business, not the plugin's: the plugin chooses the display mode and the
vblank divider and does not write game code. A per-title eboot patch belongs in
GoldHEN's game-patch list - `/data/GoldHEN/patches/xml/<TITLEID>.xml`, a byte
patch list keyed on `AppVer` / `AppElf`, the format of the
[PS-Game-Patch](https://github.com/illusionyy/ps-game-patch) collection.

## Reference

The 120 Hz request path - the mode descriptor and the
`sceAvSettingChangeOutputMode3` call with the credential window - comes from
**VCFG** - [vcfg-labs/vcfg](https://github.com/vcfg-labs/vcfg), released by
Melnikoff07; 120 Hz output arrived there in
[v2.38-beta2](https://github.com/vcfg-labs/vcfg/releases/tag/v2.38-beta2). VCFG is
a per-title GoldHEN plugin with an in-game menu, frame generation and render
scaling; this repo is its small neighbour - one flat ini per title, no menu, no
frame generation, only the mode switch and the vblank-divider cap.

Written and measured in this repo: the keep/revert marker contract, the
import-slot hook for the cap and the arithmetic behind it (`refresh / (rate + 1)`,
the same call GoldHEN's `force_30_fps.prx` uses for 30 fps on a 60 Hz output), the
ini layout, the app and the tools.
