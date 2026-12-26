# Safety

The design goal is that a bad experiment costs a reboot, never a console, and a
bad *plugin* costs one game session - never the dashboard.

## Blast radius, per component

| Component | Worst realistic outcome | Recovery |
|---|---|---|
| `hz120.prx` step 1 (read-only build) | nothing - it is read-only: it logs and returns | none needed |
| `hz120.prx` 120 Hz switch | that game shows a black or wrong picture | 15 s auto-revert, the marker file, revert on unload; last resort: close the game |
| `hz120.prx` cap (import-slot hook) | that game crashes at start or holds a wrong frame rate | delete `cap=` from the title's ini (or `hz120=0`); the whole plugin is one line in `plugins.ini` |
| the app (config writer) | a wrong line in one `<TITLE_ID>.ini` | delete the line; nothing else reads it |

Why closing the game is enough: **the video mode a title asks for is
per-process and transient**. The OS persists nothing about it, so there is no
state to unwind - and a reboot resets everything.

## Never do (in this repo, at any point)

- **Never write to flash or NAND.** Not "just the settings partition".
- **Never write the registry** (`/system/registry`). That is the only place a bad
  video setting could survive a reboot, and it buys nothing here.
- **Never patch ShellUI, the compositor, or a system module.** A plugin loaded
  into one game is both the target and the safe place to fail.
- **Never run a mode change outside the credential window**, and never put
  anything else inside it: the window is the two syscall-500 calls and one
  `libSceAvSetting` call.
- **Never retry a refused change.** One retry exists for exactly one code
  (`0x809a0005`, "rate not in the TV's own list") with flag `0x8000`; any other
  answer is final and logged.
- **Never inline-hook a system library export** (the GoldHEN SDK `Detour` /
  `HOOK32` route). Measured on CUSA03041: the prologue of
  `sceVideoOutSetFlipRate` has a `call rel32` inside the 14 bytes a detour has to
  copy, the SDK copies it to a stub 25 GB away and the title dies on the first
  call; a hook on the `sceVideoOutSubmitFlip` export installed cleanly and never
  fired. The cap therefore points the **title's own import slot** (one 8-byte
  write in its data, restored on unload) at the hook - no instruction of the
  game or of a system library is modified.
- **Never add a thread, a timer or a spin loop to the frame path.** The cap is
  the display's own vblank divider (`sceVideoOutSetFlipRate`); nothing in the
  plugin sleeps, polls or counts per frame.
- **Never conclude "it works" from a picture.** The verdict is the mode read
  back (`refresh` ordinal 13) plus the flip-interval statistics.

## The countdown contract

Any code that changes a mode must behave like an ATM, not like a save button:

1. write the marker file (`hz_live-<TITLE>`: the pre-switch descriptor + EDID
   fingerprint) **before** touching anything
2. apply the change and read the mode back
3. start a **15 s** countdown for a `keep-<TITLE>` file
4. no file within 15 s -> restore the pre-switch mode
5. revert again on `plugin_unload` and on the next `plugin_load`

A game that hangs cannot run its own countdown - that is what the marker file at
the next start is for.

Measured, not assumed: **GoldHEN 2.4b18 does not call `plugin_unload` when a
title exits** (the process is terminated; the plugin log ends at `plugin_load`,
and the marker file is still on disk afterwards). So step 5 means, in practice,
"the next `plugin_load` turns the mode back first". The shell also re-takes the
display when the title exits, which is why nothing is left on screen in the
meantime.

## Failure modes and what they look like

| Symptom | Meaning | Do |
|---|---|---|
| game starts, 60 Hz, log says `cur(dev=0x7000)` refused | device id wrong inside a game | answered on this console: `0x7000` does answer in a game (refresh 3 = 60 Hz) |
| game starts, 120 Hz, picture fine | the switch worked | read back the mode, keep the file |
| game starts, black picture, reverts after 15 s | the sink refused the timing | treat as a sink-level reject; record it |
| game starts, black picture, does not revert | countdown did not run | close the game; the marker is on disk for the next start |
| `hz120-<TITLE>.log` has `priv: ERROR` | credential restore failed | switching is disabled for that session by design; reboot and read the log |

## Before each console run

- [ ] `python tools\klogrec.py --host <console> --out klog_live.txt` running
- [ ] TV input is Enhanced HDMI (otherwise you are testing the TV, not the console)
- [ ] for one title only: the `[<TITLE_ID>]` section in `/data/GoldHEN/plugins.ini`
      is the only one, and you can delete that line again
- [ ] you know how you will revert: delete the ini line, or close the game

