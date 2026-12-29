# Build and launch

Two pieces, one script (`.\build.ps1`), both clang-based and both verified to work
**natively on Windows** as well as on Linux/macOS:

| Part | Toolchain | Target triple | Output |
|---|---|---|---|
| `plugin/` | clang + ld.lld directly (no make), with a [GoldHEN_Plugins_SDK](https://github.com/GoldHEN/GoldHEN_Plugins_SDK) checkout compiled in | `x86_64-pc-freebsd12-elf` | `hz120.prx` |
| `app/hz120cfg` | [OpenOrbis PS4 Toolchain](https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain) v0.5.4 (headers, stubs, `bin/windows/*.exe`) | `x86_64-pc-freebsd12-elf` | `eboot.bin` + `.pkg` |

The host compiler for both is upstream **LLVM/Clang 18** (`clang` + `ld.lld`).
The Python tools need nothing but CPython 3.10+; `tools/uipreview.py` also drives
`clang` and `lld-link` from that same LLVM install.

Nothing here assumes a fixed console address: the tools take it as `--host` /
`--remote` (`<console-ip>` below). GoldHEN serves FTP on 2121 and klog on 3232.

---

## 0. What has been checked end to end

| Check | Command | Result |
|---|---|---|
| plugin builds | `.\build.ps1 -Target plugin` | `plugin/build/hz120.prx` |
| settings app builds and packages | `.\build.ps1 -Target cfg` | `app/hz120cfg/eboot.bin` + `.pkg` |
| the package holds the build it should | `python tools\pkgcheck.py <absolute path to the .pkg>` | `pkg_validate` ok, eboot hash matches, no `hz120.prx` in it (the app only) |
| the screens, without a console | `python tools\uipreview.py` | `logs/preview1..3.png`, 1920x1080 |

---

## 1. Windows native setup

All user-scope: no administrator rights and no reboot. Unpack everything into
`%USERPROFILE%\ps4build` - that is the layout `build.ps1` and `tools\pkgcheck.py`
look in when nothing is exported.

```powershell
cd $HOME\ps4build

# 1. GNU make (portable; lands in %LOCALAPPDATA%\Microsoft\WinGet\Packages)
winget install --id ezwinports.make --accept-package-agreements --accept-source-agreements

# 2. LLVM 18 for Windows: clang, ld.lld, lld-link, llvm-nm, llvm-objcopy (~4.4 GB unpacked)
curl.exe -L -o clang+llvm-18.1.8-win.tar.xz `
  https://github.com/llvm/llvm-project/releases/download/llvmorg-18.1.8/clang+llvm-18.1.8-x86_64-pc-windows-msvc.tar.xz
tar.exe -xJf clang+llvm-18.1.8-win.tar.xz

# 3. OpenOrbis toolchain: headers, library stubs, link.x, bin/windows/*.exe
curl.exe -L -o oo.tar.gz `
  https://github.com/OpenOrbis/OpenOrbis-PS4-Toolchain/releases/download/v0.5.4/toolchain-llvm-18.tar.gz
tar.exe -xzf oo.tar.gz
#   the extracted tree has to end up as OpenOrbis\PS4Toolchain (see below)

# 4. the GoldHEN plugin SDK (compiled into hz120.prx, not linked as an archive)
git clone https://github.com/GoldHEN/GoldHEN_Plugins_SDK
```

The result the build expects:

```
%USERPROFILE%\ps4build\
    OpenOrbis\PS4Toolchain\        include\, lib\, link.x, bin\windows\*.exe, samples\
    GoldHEN_Plugins_SDK\           include\, source\, crt\
    clang+llvm-18.1.8-x86_64-pc-windows-msvc\bin\      clang.exe, ld.lld.exe, ...
```

Then the environment, user scope so new shells inherit it:

```powershell
setx OO_PS4_TOOLCHAIN    C:/Users/<you>/ps4build/OpenOrbis/PS4Toolchain   # forward slashes!
setx GOLDHEN_SDK         C:/Users/<you>/ps4build/GoldHEN_Plugins_SDK
setx DOTNET_ROLL_FORWARD LatestMajor        # PkgTool.Core is a .NET Core 3.0 app
```

Both variables are optional when the directories sit where the block above puts
them: `build.ps1` falls back to `%USERPROFILE%\ps4build\OpenOrbis\PS4Toolchain`
and `%USERPROFILE%\ps4build\GoldHEN_Plugins_SDK`, and takes `-Toolchain <path>` /
`-GoldHEN <path>` to override them for one run. LLVM is found through
`$env:LLVM_BIN`, a `clang+llvm-*` folder under `%USERPROFILE%\ps4build`, or
`PATH`.

`PATH` needs three directories:

| Directory | Why |
|---|---|
| `<llvm>\bin` | `clang`, `ld.lld`, `lld-link`, `llvm-nm`, `llvm-objcopy` |
| `...\WinGet\Packages\ezwinports.make_*\bin` | `make` |
| `C:\Program Files\Git\usr\bin` | `sh.exe` — without it GNU make falls back to `CreateProcess` and every recipe dies |

Windows gotchas that each cost real time, so they are written down:

- **`OO_PS4_TOOLCHAIN` with backslashes silently breaks** — `sh.exe` eats them as
  escapes before clang sees the path. Use forward slashes.
- **`PkgTool.Core.exe` targets .NET Core 3.0** and only .NET 6/8 is present, so
  `make pkg` (and `tools/pkgcheck.py`) need `DOTNET_ROLL_FORWARD=LatestMajor`.
- **`make` needs `sh.exe` on `PATH`**; otherwise `$(shell mkdir -p build)` throws
  `process_begin: CreateProcess(...) failed` and make exits 2 with no other output.
- **`pkgcheck.py` needs an absolute path** to the `.pkg`: a relative one makes
  PkgTool.Core throw `FileNotFoundException` and the run ends in a misleading
  `pkg_validate : FAIL`.

### Linux / WSL2 / Docker (alternatives)

```bash
# WSL2 or any Debian-ish host
sudo apt-get update && sudo apt-get install -y build-essential git clang-18 lld-18 make
export OO_PS4_TOOLCHAIN=/opt/ps4-openorbis        # then the same archives as above
```

---

## 2. Build

Windows: one command does everything (it sets `OO_PS4_TOOLCHAIN`,
`DOTNET_ROLL_FORWARD` and puts `sh.exe`/`clang`/`make` on PATH for the child
`make`, so nothing has to be exported by hand):

```powershell
.\build.ps1                # plugin + the settings app (+ .pkg)
.\build.ps1 -Target plugin # just hz120.prx
.\build.ps1 -Target cfg    # just the settings app (+ .pkg)
.\build.ps1 -Target clean  # delete every build output
```

### The plugin (no makefile on purpose)

`Build-Plugin` in `build.ps1` is four commands:

1. `crt/crtprx.c` from the GoldHEN SDK, as freestanding `x86_64-pc-linux-gnu`
   (the prx entry plus the `sce_module_param` block the loader wants);
2. every `*.c` in the SDK's `source/`, then `plugin/main.c`, with
   `--target=x86_64-pc-freebsd12-elf -fPIC`;
3. `ld.lld -pie -e _init --script $OO_PS4_TOOLCHAIN/link.x --export-dynamic`,
   linking only `libSceLibcInternal`, `libkernel` and `libSceSysmodule` —
   `--export-dynamic` is what puts `plugin_load` / `plugin_unload` into `.dynsym`;
   without it GoldHEN's lookup finds nothing and the plugin loads but does nothing;
4. `create-fself -lib=hz120.prx --paid 0x3800000000000011`, which writes the
   `hz120.oelf` and the `hz120.prx`.

`libSceAvSetting` and `libSceVideoOut` are opened at run time with
`sceKernelDlsym`, so the loader never pulls them into a game.

### The settings app

`-Target cfg` runs `make -C app\hz120cfg clean pkg`. The Makefile detects the host
itself (`$(OS)` on Windows, `uname -s` elsewhere), including the `bin/windows/*.exe`
versus `bin/linux/*` tool directory, so the raw commands work everywhere:

```bash
cd app/hz120cfg
make            # -> eboot.bin (fself-wrapped PIE ELF)
make pkg        # -> installable .pkg
```

`make clean` also deletes `*.pkg`, so an eboot-only rebuild takes the package with
it — run `make pkg` (what `-Target cfg` does) before installing. `make pkg` borrows
`right.sprx` and `icon0.png` from `$OO_PS4_TOOLCHAIN/samples/system/sce_sys/` and
copies `libc.prx` + `libSceFios2.prx` from `samples/system/sce_module/` into
`sce_module/` (gitignored, like the other borrowed assets), so no binary assets are
committed here.

**The package holds the app only.** `hz120.prx` is not packed: the app used to
carry it and write `/data/GoldHEN/plugins/hz120.prx` on start-up, and that copy
was refused by GoldHEN's loader (see "The plugin the app wrote was refused"
below). The plugin now comes from the repo - the app downloads `build/hz120.prx`
at start when the file is missing (`docs/remote.md`), and with no network on the
console it is copied to `/data/GoldHEN/plugins/` from the PC. `-Target cfg`
therefore does not need the plugin to have been built; the app reports
`PLUGIN OK` / `PLUGIN MISSING` for the file it finds.

### Where the artifacts land

All inside the repo; the build outputs are git-ignored on purpose.

| Artifact | Path | What it is |
|---|---|---|
| plugin | `plugin/build/hz120.prx` | the GoldHEN plugin — the only file that changes the display; copied to `/data/GoldHEN/plugins/hz120.prx` on the console |
| settings app | `app/hz120cfg/eboot.bin` | fself-wrapped PIE ELF — packaged, never pushed as an ELF |
| package | `app/hz120cfg/IV0000-HZCF00001_00-HZ120CFG00000000.pkg` | installable package (console UI, not an ELF loader) |
| app intermediates | `app/hz120cfg/build/` | `*.o`, `hz120cfg.elf`, `hz120cfg.oelf` |
| generated sources | `app/hz120cfg/src/font.c`, `padart.c` | committed: `font.c` is regenerated by `tools/mkfont.py`, `padart.c` is the button art baked in as pixel arrays; the console build needs neither tool |
| published build | `build/hz120.prx`, `build/IV0000-…pkg`, `build/latest.txt` | committed by `python tools\mkbuild.py` - what the app's own update check reads (`docs/remote.md`); not a build output, it is the release |

If a build fails, the artifact from the previous run is still on disk unless you
ran `clean` — check the timestamp before deploying:

```powershell
Get-ChildItem plugin\build\hz120.prx, app\hz120cfg\eboot.bin, app\hz120cfg\*.pkg |
    Select-Object FullName, Length, LastWriteTime
```

### Where a build can still surprise you

Every row was checked against the exact versions in section 0. They are recorded
because the next toolchain bump can change them:

| Symbol | Status here | If a future toolchain disagrees |
|---|---|---|
| `OrbisVideoOutBufferAttribute`, `OrbisVideoOutResolutionStatus`, `OrbisVideoOutFlipStatus` | present in `orbis/_types/video.h` | older headers named these `SceVideoOut*` |
| `sceVideoOutWaitVblank()` | takes **no** arguments | do not pass the handle |
| `sceKernelAllocateMainDirectMemory` | **prototype is wrong upstream**: out-param declared `off_t`, not `off_t *` | `main.c` uses `sceKernelAllocateDirectMemory(0, sceKernelGetDirectMemorySize(), ...)`, correct prototype, same effect |
| `sceVideoOutSetFlipRate` | the plugin hooks a title's import slot of this call; it is resolved at load with `sceKernelDlsym` from `libSceVideoOut` | if a title ignores the cap, check that the symbol is still found |
| `bin/windows/PkgTool.Core.exe` | needs `DOTNET_ROLL_FORWARD=LatestMajor` | or install the .NET Core 3.0 runtime |

Never "fix" one of these by inventing a constant — read the toolchain header.

---

## 3. Install the app and launch it

The app is the documented OpenOrbis path: build an `eboot.bin`, pack it into a
`.pkg`, install it with the console's package installer. Do not push `eboot.bin`
anywhere — it is an fSELF, not an ELF.

```powershell
.\build.ps1 -Target cfg
# copy the .pkg to the console (GoldHEN FTP, 2121, anonymous, passive mode)
python tools\pkgcheck.py "<absolute path>\app\hz120cfg\IV0000-HZCF00001_00-HZ120CFG00000000.pkg" `
    --remote <console-ip> --remote-path /data/pkg/IV0000-HZCF00001_00-HZ120CFG00000000.pkg
```

`TITLE_ID`/`CONTENT_ID` live at the top of `app/hz120cfg/Makefile` — change them if
they collide with something already installed.

GoldHEN's FTP server takes **one client at a time** and stops answering once a
client has been served (measured: after a session the port answers `Connection
Refused` until the server is toggled off/on in GoldHEN's settings). So: one
operation per toggle, always end the session with `QUIT` — a client that drops
without it leaves the server refusing too — and toggle before each of the
recipes below. FileZilla works for the same reason: it holds the single slot
while its window is connected.

**The plugin on the console**

The `.pkg` is the app only. On a console with a network the app fetches
`build/hz120.prx` from the repo itself at start, so nothing has to be copied; the
hand copy below is for a console with no internet - FileZilla (binary, the
default) or curl:

```powershell
curl.exe --ftp-method nocwd -T plugin\build\hz120.prx `
    ftp://<console-ip>:2121/data/GoldHEN/plugins/
```

Either way the app then shows `PLUGIN OK` in the top bar. With the klog open
(section 4) a title enabled in the app logs the load, and the plugin its own
lines:

```
<118>[GoldHEN] <Plugins Loader> Starting /data/GoldHEN/plugins/hz120.prx
<118>[GoldHEN] <Plugins Loader> Loaded Plugin /data/GoldHEN/plugins/hz120.prx
<118>[GoldHEN] <Plugins Loader> plugin_load Dlsym 0x00000000 @ 0x80082dbf0
<118>[GoldHEN] <Plugins Loader> plugin_load returned with 0x00000000
[hz120] plugin_load 1.0.2 (hz120 + 15s keep + fliprate cap + VideoOut mode guard + flip watch) title=CUSA03173 name=eboot.bin appver=01.09 goldhen_sdk=0xffffffff
[hz120] cfg: hz120=1 cap=40 trust=0x71cc4d27
[hz120] switch: readback refresh=13 (120Hz) res=11 enc=1 depth=24
[hz120] keep: display 0x71cc4d27 is trusted by the ini - holding 120 Hz, no countdown
[hz120] cap: want=40 display=120Hz -> divisor=2 gives=40 fps
```

**Why the app no longer installs the plugin** (tried, and it does not work)

An early build of the app carried `hz120.prx` inside the `.pkg` and wrote it to
`/data/GoldHEN/plugins/hz120.prx` at start-up — missing → written, different →
replaced, same bytes → left alone. All three cases worked and the file read back
byte-identical. The game still got no patch, because GoldHEN's loader refused the
file every time:

```
<118>[GoldHEN] <Plugins Loader> Starting /data/GoldHEN/plugins/hz120.prx
[rtld] <110> ERROR self_load_shared_object:1643: VOP_ACCESS() error (path=/data/GoldHEN/plugins/hz120.prx)
<118>[GoldHEN] <Plugins Loader> Error loading Plugin /data/GoldHEN/plugins/hz120.prx! Error code 0x8002000d (-2147352563)
<118>[GoldHEN] <Plugins Loader> Loaded 0 plugin(s)
```

`0x8002000d` is EACCES. The file the credential window created came out `0600`,
so the app chmod'ed it to `0666` and logged the mode it found: `found, mode 0666`
— rtld answered `VOP_ACCESS()` all the same, and the identical bytes uploaded by
FileZilla load fine. Something about a file created inside that window is
refused by rtld, not its permission bits (owner/label — never pinned down).
Rather than keep burning console time on it the feature was dropped: the package
holds the app only. `hz120.prx` gets to the console another way now - the app
downloads the repo's copy at start when the plugin is missing (`docs/remote.md`),
and without a network it is copied by hand.

Two things learned while trying, worth keeping:

- the bundled copy had to be read *before* the credential window: `/app0` is a
  path of the app's own sandbox (`/mnt/sandbox/pfsmnt/<title>-app0-patch0-union`)
  and does not resolve with SceShellCore credentials;
- the app's own `prx on console: 0|1` line in the klog (`env_init`) is the same
  check the `PLUGIN OK` / `PLUGIN MISSING` badge comes from.

**When the console says CE-36244-9 ("the data is corrupted")**

That is the console's whole verdict when a package fails a digest check, and it
never says which file failed. It covers unrelated faults, so verify in this order
instead of rebuilding on a hunch: run the `pkgcheck.py` line above (drop
`--remote` to check the file locally only).

`pkgcheck.py` prints the local size and SHA-256, runs the toolchain's own
`pkg_validate` (hashes *and* signatures), lists the package entries, unpacks the
embedded `eboot.bin` and compares it with the `eboot.bin` beside the `.pkg`, pulls
the copy back off GoldHEN's FTP and compares hashes, and finally checks whether
`/user/app/<TITLE_ID>` exists — the only proof that an install actually finished.

How to read the result:

| What it says | What it means | What to do |
|---|---|---|
| `pkg_validate` FAIL | the build is broken (or the path was relative) | re-run with an absolute path, read the output |
| local sha256 == console sha256 | the transfer is fine | stop chasing it |
| `eboot.bin DIFFERS` | the `.pkg` holds a stale build | rebuild (`make clean` deletes `*.pkg`) |
| `/user/app/<TITLE>` MISSING | no install completed | install again, then re-check |

Two traps behind this error:

* **The install is asynchronous.** Package Installer queues the job and the
  installed state lands later. Opening the tile while the job is still queued
  fails with CE-36244-9 even though the package is perfect — on this console the
  install completed by itself minutes later, while these checks were running.
  Never believe a tile: confirm `/user/app/HZCF00001` over FTP.
* **A failed install still leaves a tile.** The tile outlives the package, so
  "it is installed" and "opening it errors" can both be true with nothing
  installed at all.

**"The data is corrupted" *after* a finished install: the app has no `sce_module`**

A completed install can still refuse to launch, with the same misleading wording
and no error code. Nothing is corrupt in that case either — the kernel kills the
process right after `exec`. klog says why:

```
<72> EXEC /app0/eboot.bin [user], vm#1, dmem#1
[Sysmodule(72) 959] Loading /app0/sce_module/libSceFios2.prx fails (0x80020002)
[Sysmodule(72) 966] This process is terminated by an error.
[Sysmodule(72) 720] PRX (libSceFios2) cannot be loaded
# exception: 0xa0020102 (PRX_SCE_MODULE_LOAD_ERROR)
# === Lack of a .prx file in /app0/sce_module is detected!!!
```

`0x80020002` is ENOENT: user modules have to be in the package's own
`sce_module/` directory. The toolchain's statically linked musl libc still calls
into `libSceFios2`, so a `.pkg` holding only `eboot.bin` + `sce_sys` execs and is
killed on the spot; `SceLncService` then logs
`PrxModuleLoadError: ... going to be killed` and the shell shows the corruption
dialog. Every OpenOrbis sample ships the pair, which is why they do not hit it:

```
samples/system/sce_module/libc.prx           52800
samples/system/sce_module/libSceFios2.prx    52816
```

The Makefile copies both (`LIBMODULES`; gitignored like the other borrowed
assets) and passes them to `create-gp4`, so they land in the package image next
to `eboot.bin`. Verify with `pkgcheck.py`: `pkg_extract` must show
`sce_module/libc.prx` and `sce_module/libSceFios2.prx`.

Two facts from klog worth knowing before blaming a package at all:
`[PFS] mount ... finished 1 1 1 1 0 1 0` means it decrypted and mounted fine,
and an empty `/data/sce_coredumps` plus `Game_Starts = 0` in
`/data/GoldHEN/stats/<TITLE_ID>.ini` means the app never actually ran.

**Video out from an app: the traps between "installs" and "shows a picture"**

Once the package launches, a failure here is an error code in klog and a black
screen that exits. The ones this app's framebuffer path had to get right:

| klog | Cause | Fix |
|---|---|---|
| `AllocateMainDirectMemory = 0x80020016`, `AllocateDirectMemory = 0x80020016` | direct memory is only granted in whole alignment units: 1920·1080·4 = 8,294,400 B is not a multiple of 0x200000, so the request is refused however free the pool is (a 1 MiB request succeeds on the same pool) | round the size up: `FB_ALLOC` in `app/hz120cfg/src/config.h` (what `samples/_common/graphics.cpp:116` does) |
| `sceVideoOutRegisterBuffers = 0x80290013` | the last argument of `sceVideoOutSetBufferAttribute` is a **pixel** pitch (`OrbisVideoOutBufferAttribute::pixelPitch`), not a byte stride — 7680 for a 1920-wide buffer is rejected | pass `FB_WIDTH` |
| flicker/tearing along the top of the picture | with 2 buffers and 1 flip in flight, the remaining buffer *is* the one being scanned out | `FB_COUNT = 3` |

Order matters too: `sceVideoOutOpen` first, then allocate direct memory, then
register — the order `samples/_common/graphics.cpp` uses. Allocating before the
handle exists returns the same ENOMEM as the alignment trap, which is what made
that one hard to spot.

---

## 4. Network

| Port | Direction | Purpose |
|---|---|---|
| 2121 | PC -> console | GoldHEN FTP (anonymous, passive): the `.pkg` transfer, `pkgcheck.py --remote`, `tools/deploy.py` |
| 3232 | console -> PC | klog stream (`tools/klogrec.py`) |

Sanity check before blaming anything:

```powershell
Test-NetConnection -ComputerName <console-ip> -Port 2121
```

Two rules the hard way:

- **klog (3232) serves one client at a time.** A second connection steals the
  stream from the first, so a stray reader hides the lines you are waiting for.
  Hold the stream with `klogrec.py` and read that file:

  ```powershell
  python tools\klogrec.py --host <console-ip> --seconds 1200 --out klog_live.txt
  ```

- **Transfer the `.pkg` in binary mode and verify it.** A text-mode or truncated
  upload installs as CE-36244-9 with a perfectly good build behind it; the
  `--remote` run of `pkgcheck.py` is what tells the two apart.

The plugin's own log for one title is `/data/hz120/hz120-<TITLE_ID>.log`;
`python tools\deploy.py --host <console-ip> --title CUSA03041 --pull` fetches it.

The app writes its own log to `/data/hz120/hz120cfg.log` - the same lines its
`LOGI` / `LOGE` send to the klog, flushed as they are written - so a report of
"the app closes with CE-34878-0" can be read off the console itself (any FTP
client, port 2121) and says how far the run got. A file that is missing means
the app died before the credential window opened the log.

---

## 5. Check the PC-side tools without a console

```powershell
python tools\uipreview.py                       # renders the app's screens with clang + lld-link
python tools\pkgcheck.py <absolute .pkg path>   # local hash + pkg_validate, no console needed
```

`uipreview.py` compiles `app/hz120cfg/src` against the tiny host in
`tools/preview/` and writes `logs/preview1..7.png` (1920x1080) plus the `_small`
copies — the layout check to run before a package goes anywhere near the PS4.
The same run checks the two things a picture cannot: `order.c`'s A-Z rule
against a table of cases and `sha256.c` against the FIPS 180-4 vectors (the
hash that verifies a downloaded build). `python tools\mkgames.py --check` and
`python tools\mkbuild.py --check` say whether `games/index.txt` and `build/` are
current before anything is committed.
`mkfont.py` is deterministic: running it again on the same input rewrites
`font.c` byte for byte, so a diff there means the input changed. `padart.c` (the
hint-bar button art) is committed as pixel arrays and is not regenerated by any
tool in this repo.
