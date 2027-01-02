# Per-game settings

One folder per title tested with this plugin: the settings that were measured
to work on it, plus any patch file written for it (as a GoldHEN game patch).
Nothing in here is loaded automatically - it is the copy-to-the-console recipe
for each game, and the place to add the next title.

| Folder | Game | Title ID | `.ini` (this plugin) | `.xml` (GoldHEN patch) | Result |
|---|---|---|---|---|---|
| [`CUSA07707/`](CUSA07707/) | Baja: Edge of Control HD 01.00 | `CUSA07707` | `hz120=1 cap=120` | - | 90-100 fps, no patch |
| [`CUSA03173/`](CUSA03173/) | Bloodborne 01.09 | `CUSA03173` | `hz120=1 cap=40` | `CUSA03173.xml` | needs GoldHEN's *60 FPS (With Deltatime)* patch first; locked at 40 fps |
| [`CUSA57547/`](CUSA57547/) | Call of Duty: Black Ops 01.08 | `CUSA57547` | `hz120=1 cap=60` | - | locked at 60 fps, no patch; cap 120 does not work on this title, 60 fps on 120 Hz still has lower input lag than 60 Hz |
| [`CUSA20499/`](CUSA20499/) | Cuphead 01.04 | `CUSA20499` | `hz120=1 cap=120` | - | 120 fps, no patch |
| [`CUSA13795/`](CUSA13795/) | Crash Team Racing Nitro-Fueled 01.21 | `CUSA13795` | `hz120=1 cap=40` | - | locked at 40 fps, no patch |
| [`CUSA07439/`](CUSA07439/) | DARK SOULS III: The Fire Fades Edition 01.03 | `CUSA07439` | `hz120=1 cap=40` | - | already unlocked on PS4 Pro; more stable at 40 fps, 120 Hz alone (cap 120) feels smoother |
| [`CUSA10484/`](CUSA10484/) | Dead Cells 01.51 | `CUSA10484` | `hz120=1 cap=120` | - | 120 fps, no patch |
| [`CUSA26506/`](CUSA26506/) | Disco Elysium 01.24 | `CUSA26506` | `hz120=1 cap=60` | - | 60 fps with cap 60, no patch |
| [`CUSA18723/`](CUSA18723/) | Elden Ring 01.24 | `CUSA18723` | `hz120=1 cap=40` | `CUSA18723.xml` | needs GoldHEN's *60 FPS* + *Resolution: 1080p (PS4 Pro)* patches first; mostly locked at 40 fps, turn the forced 1080p off for 30-40 fps and better graphics, still smoother on 120 Hz |
| [`CUSA13323/`](CUSA13323/) | Ghost of Tsushima: Director's Cut 02.24 | `CUSA13323` | `hz120=1 cap=40` | - | holds about 40 fps in the opening cutscene, around 30 fps in gameplay, no patch |
| [`CUSA57767/`](CUSA57767/) | God of War Sons of Sparta 01.01 | `CUSA57767` | `hz120=1 cap=120` | - | runs between 90 and 120 fps, no patch |
| [`CUSA27387/`](CUSA27387/) | Hades 01.03 | `CUSA27387` | `hz120=1 cap=120` | - | 120 fps, no patch |
| [`CUSA12771/`](CUSA12771/) | Hogwarts Legacy 01.02 | `CUSA12771` | `hz120=1 cap=40` | - | holds 40 fps at stock resolution, no patch; with GoldHEN's resolution patch at 25% it runs 90-100 fps at cap 120, but the image is very blurry |
| [`CUSA13632/`](CUSA13632/) | Hollow Knight 01.02 | `CUSA13632` | `hz120=1 cap=120` | - | 120 fps, no patch |
| [`CUSA39420/`](CUSA39420/) | Hollow Knight: Silksong 01.11 | `CUSA39420` | `hz120=1 cap=120` | - | 120 fps, no patch |
| [`CUSA11275/`](CUSA11275/) | Horizon Chase Turbo 02.50 | `CUSA11275` | `hz120=1 cap=120` | - | 120 fps, no patch |
| [`CUSA10211/`](CUSA10211/) | Horizon Zero Dawn 01.54 | `CUSA10211` | `hz120=1 cap=120` | `CUSA10211.xml` | needs GoldHEN's *60 FPS Unlock* patch first; 30 fps, 40 looking at the sky |
| [`CUSA00265/`](CUSA00265/) | Minecraft 03.43 | `CUSA00265` | `hz120=1 cap=120` | - | 60-80 fps in game, 120 fps in the menus, no patch |
| [`CUSA15090/`](CUSA15090/) | Need for Speed: Heat 01.07 | `CUSA15090` | `hz120=1 cap=120` | `CUSA15090.xml` | needs GoldHEN's *60 FPS* patch first; 35-40 fps, 50-52 at times |
| [`CUSA23265/`](CUSA23265/) | Need for Speed: Hot Pursuit Remastered 01.03 | `CUSA23265` | `hz120=1 cap=60` | - | the game's Performance mode (1080p @ 60) holds a locked 60 fps, no patch |
| [`CUSA01073/`](CUSA01073/) | Ratchet & Clank 01.09 | `CUSA01073` | `hz120=1 cap=40` | `CUSA01073.xml` | needs GoldHEN's *60 FPS Unlock* patch first; locked at 40 fps |
| [`CUSA36843/`](CUSA36843/) | Red Dead Redemption 01.03 | `CUSA36843` | `hz120=1 cap=40` | `CUSA36843.xml` | needs GoldHEN's *60 FPS* + *1080p for PS4 Pro on 4K Display* patches first; locked at 40 fps, 120 Hz alone (cap 60) feels smoother than a 60 Hz output |
| [`CUSA03041/`](CUSA03041/) | Red Dead Redemption 2 01.29 | `CUSA03041` | `hz120=1 cap=40` | `CUSA03041.xml` | needs GoldHEN's *Unlock FPS* patch first; locked at 40 fps |
| [`CUSA12047/`](CUSA12047/) | Sekiro: Shadows Die Twice 01.00 | `CUSA12047` | `hz120=1 cap=40` | - | already unlocked on PS4 Pro; more stable at 40 fps, 120 Hz alone (cap 120) feels smoother |
| [`CUSA17576/`](CUSA17576/) | Spirit of the North 01.07 | `CUSA17576` | `hz120=1 cap=40` | - | targets 60 fps but runs 45-55; holds 40 fps, no patch |
| [`CUSA08652/`](CUSA08652/) | Wreckfest 02.22 | `CUSA08652` | `hz120=1 cap=120` | - | 90-100 fps, no patch; about 50-60 fps in a race against 23 opponents |

The number after a title is the game version (`APP_VER`) the `.ini` was measured
on. `python tools/gamever.py` reads it off the console over FTP (it pulls
`param.sfo` for every folder here), and the same number is in the first comment
line of each `.ini`.

## Using one

The short way is the app, with nothing copied at all: the list of titles here is
in `games/index.txt` (written by `tools/mkgames.py`), so a card for one of them
carries the **`PRESET AVAILABLE`** tag - press **Triangle** on it and the app
fetches `games/<TITLE_ID>/<TITLE_ID>.ini`, writes its `hz120=` / `cap=` and
stamps `trust=` for your TV ([docs/remote.md](../docs/remote.md)). The long way,
if you prefer the buttons: **X** switches 120 Hz on for the title, **R1/L1**
step the cap - those two writes are all an `.ini` here contains.

A preset can also carry the **GoldHEN half** of a title whose row says *needs
GoldHEN's ... patch first*:

```
gamever=01.29               the APP_VER the preset was measured on
patchname=Unlock FPS        the <Metadata Name="..."> in the folder's .xml
```

With those two lines the app does the ini half first and then **offers** - never
does by itself - to put `games/<TITLE_ID>/<TITLE_ID>.xml` at
`/data/GoldHEN/patches/xml/<TITLE_ID>.xml` and switch that patch on; with neither
line the preset is an ordinary one and the app never mentions a patch
([docs/remote.md](../docs/remote.md#the-goldhen-patch-half-gamever-patchname)).
`patchname=` is GoldHEN's own menu label for the patch, `;`-separated for two of
them (a title can need two: a 60 fps unlock and a resolution fix), and
`gamever=` is only optional for a title whose `param.sfo` the app can read.

By hand, over FTP:

1. `<TITLE_ID>.ini` -> `/data/hz120/<TITLE_ID>.ini`
2. `<TITLE_ID>.xml` (only where a folder has one) -> `/data/GoldHEN/patches/xml/<TITLE_ID>.xml`,
   then enable that patch for the title in GoldHEN's Cheat Manager.

The `.ini` files here are what the app writes, minus the `trust=` line: that one
is the EDID fingerprint of the display the title was enabled on, so only the app
can stamp it, on your own screen. **A copied `.ini` needs that line to stick**:
with no `trust=` (or one from another TV) the plugin still switches, but gives
the new mode 15 s to be confirmed by a `/data/hz120/keep-<TITLE_ID>` file and
puts the old mode back if nothing creates it. So after copying a file, open the
app on that card and press **X** twice - off and on again - and it rewrites the
`.ini` with your display's `trust=`. `#` comment lines are allowed, and a key the
plugin does not know is ignored.

## Adding a title

Make `games/<TITLE_ID>/`, drop in the `<TITLE_ID>.ini` that worked (with the
tested game version in its first comment line), add any patch XML that belongs
with it, and a line in the table above with the version after the name.
`python tools/gamever.py` prints the version (`APP_VER`) of every folder from
the console's `param.sfo` over FTP. A title that needs a GoldHEN patch gets the
patch's xml in its folder **and** `gamever=` / `patchname=` in the `.ini` (the
name has to be the one GoldHEN's Cheat Manager shows - the `<Metadata Name=...>`
inside the xml, e.g. `60 FPS (With Deltatime)`); `python tools/ghpatch.py
--check` checks the pair against the xml (title id, version, GoldHEN's
settings-file name) before you commit. Rules that held for every title so far: the
cap is a vblank divider of the 120 Hz output, so 30, 40, 60 and 120 are the even
cadences; a title whose logic breaks above 60 gets `cap=60`; a title that needs
to render above 30 first needs its own FPS unlock patch, which is a GoldHEN
patch and not this plugin's business.
