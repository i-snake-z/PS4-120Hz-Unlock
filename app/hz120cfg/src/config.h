#pragma once

/*
 * PS4 120Hz Unlock (project dir hz120cfg) - the settings app for hz120.prx.
 *
 * It shows the titles installed on the console and, per title, the two switches
 * the plugin reads from /data/hz120/<TITLE_ID>.ini (common/hzcfg.h):
 *
 *     hz120=1 / 0            ask for 1920x1080 @ 120 Hz output
 *     cap=60                 flip-rate cap: R1 steps up, L1 down, through
 *                            OFF / 30 / 40 / 60 / 120 fps - the dividers a
 *                            120 Hz output holds exactly (ui.h, UI_CAP_COUNT)
 *     trust=0x<edid>         the display this was enabled on: the plugin then
 *                            skips its 15 s keep-file countdown on that TV
 *
 * A preset fetched from the repo can also carry the GoldHEN half of the setup
 * (goldpatch.c, games/README.md): `gamever=` is the APP_VER it was measured on
 * and `patchname=` the GoldHEN patch the title needs on top. When those are
 * there the app offers, after the ini is written, to put the patch in place and
 * switch it on - the plugin never sees them, hzcfg_parse ignores both.
 *
 * Enabling also adds the plugin line under [<TITLE_ID>] in
 * /data/GoldHEN/plugins.ini (without it the plugin is never loaded) and
 * disabling removes it again. Nothing else is touched, no registry, no flash.
 *
 * The plugin itself is not part of the package: hz120.prx is copied to
 * /data/GoldHEN/plugins/ from the PC (see README, "Install and run"). The app
 * only reports whether the file is there (PLUGIN OK / PLUGIN MISSING).
 *
 * Everything the app draws itself: 1080p framebuffer, a 4x3 grid of game
 * tiles with the console's own icon0.png per title (icon.c), and bitmap text
 * rasterised from Segoe UI (font.c, tools/mkfont.py).
 */

#include "hzver.h"   /* common/: HZ120_VERSION, the release number */

#define APP_NAME    "hz120cfg"   /* internal id: log tag, dmem name */
#define APP_VERSION HZ120_VERSION /* common/hzver.h: the release, same one the plugin
                                   * logs; the .pkg's own number is VERSION in the
                                   * Makefile (01.04) - bump both together */

/* The grid lists games, not everything installed. store.c leaves a title out
 * when it is not a retail one: the title id is not CUSA and the content id in
 * param.sfo is not Sony-style (UP/EP/JP/HP/IP + a publisher number that is not
 * 0000) - that is what homebrew packages look like (IV0000-APOL00004,
 * ED1234-LAPY20009, IV0002-NPXS39041). A title that already has a
 * /data/hz120/<TID>.ini or a plugins.ini line stays listed, so setting one up
 * by hand (tools/deploy.py) keeps it reachable. 0 = old "everything" list.   */
#define STORE_HIDE_HOMEBREW 1

/* ------------------------------------------------------------- the files --- */

#define HZ_PRX          "/data/GoldHEN/plugins/hz120.prx"
#define PLUGINS_INI     "/data/GoldHEN/plugins.ini"

/*
 * GoldHEN's own game patches, which some presets need on top of the ini
 * (goldpatch.c): one xml per title, and one settings file per patch inside it
 * holding "1" or "0" - the file name is a djb2 hash of the patch's metadata.
 * The app only reads and writes these when a preset's `patchname=` asks for it
 * and the user says yes on the prompt; the patch itself is GoldHEN's, not the
 * app's, and the xml is copied verbatim from the repo (games/<TID>/<TID>.xml).
 */
#define GH_XML_DIR      "/data/GoldHEN/patches/xml"
#define GH_SET_DIR      "/data/GoldHEN/patches/settings"

/*
 * Where the console files a title. A game on internal storage is the plain
 * /user/appmeta/<TITLE_ID> (plus /system_data/priv/appmeta/<TITLE_ID>, the copy
 * that carries param.sfo) and /user/app/<TITLE_ID>. A game installed on a USB
 * HDD formatted as extended storage sits one level down instead:
 *
 *     /user/appmeta/external/<TITLE_ID>            icon0.png
 *     /system_data/priv/appmeta/external/<TITLE_ID>  param.sfo
 *     /mnt/ext0/user/app/<TITLE_ID>                app.json, the title itself
 *
 * and the drive answers under /mnt/ext0 as well (ext1 = a second drive, should
 * a console ever carry one). A readdir of /user/appmeta alone therefore sees a
 * single entry called `external` where the whole extended-storage library is -
 * that was the bug: the grid listed internal-storage games only. store.c lists
 * every root below and icon.c tries every path, in this order, internal first.
 */
#define APPMETA_DIR      "/user/appmeta"
#define APPMETA_EXT      "/user/appmeta/external"
#define APPMETA_PRIV     "/system_data/priv/appmeta"
#define APPMETA_PRIV_EXT "/system_data/priv/appmeta/external"
#define APP_DIR          "/user/app"
#define APPMETA_EXT0     "/mnt/ext0/user/appmeta"
#define APPMETA_EXT1     "/mnt/ext1/user/appmeta"
#define APP_DIR_EXT0     "/mnt/ext0/user/app"
#define APP_DIR_EXT1     "/mnt/ext1/user/app"
#define CFG_DIR         "/data/hz120"

/* The app's own log, beside the inis: every LOGI / LOGE line of the run, one
 * per line, flushed as it is written (log.c) - so a console that has no klog
 * server pointed at it can still say how far a run got, which is the one thing
 * a "CE-34878-0 when it opens" report has to answer. main.c creates the folder
 * before the file is opened and starts a fresh file on every run. */
#define LOG_FILE        CFG_DIR "/hz120cfg.log"

/* Where a downloaded build's package is put: the folder the console's own
 * Package Installer lists (the same place tools/push_pkg.py uploads to). The
 * app never installs it itself - main.c has what sceAppInstUtilAppInstallPkg()
 * did to the installed title when it tried (docs/remote.md). */
#define PKG_DIR         "/data/pkg"
#define PKG_FILE        "IV0000-HZCF00001_00-HZ120CFG00000000.pkg"

/* ------------------------------------------------------------- network --- */
/*
 * Two things the app asks GitHub for, both plain HTTPS GETs against the repo's
 * raw files (net.c, remote.c):
 *
 *   games/index.txt           one line per title with measured settings
 *                             (TITLE_ID hz120 cap) - the "PRESET" tag on a card
 *   games/<TID>/<TID>.ini     that title's settings, fetched when Triangle is
 *                             pressed on the card
 *   games/<TID>/<TID>.xml     the GoldHEN patch file, fetched only when the ini
 *                             named a `patchname=` and the prompt was accepted
 *                             (goldpatch.c)
 *   build/latest.txt          the newest published build: version, the two file
 *                             names, their sizes and sha256 (tools/mkbuild.py)
 *   build/<file>              the .prx and the .pkg themselves - taken when the
 *                             update is accepted, and the .prx alone also at
 *                             startup when /data/GoldHEN/plugins/hz120.prx is
 *                             not there at all (main.c)
 *
 * REMOTE_BASE has to end in '/'. Change the branch here if the repo's default
 * branch ever moves off main.
 *
 * PROVISIONAL (branch goldhen-patch, 2027-01-01): the base points at the
 * branch that carries the GoldHEN patch half of a preset (games/<TID>/<TID>.xml
 * + gamever=/patchname=), so a build of this tree can be tried on the console
 * before the branch is merged. It goes back to main in the merge commit - do
 * not release a build with this line pointing anywhere else. */
#define REMOTE_BASE     "https://raw.githubusercontent.com/i-snake-z/PS4-120Hz-Unlock/goldhen-patch/"

/* What hangs under that base (remote.c joins the two). */
#define REMOTE_INDEX_PATH    "games/index.txt"
#define REMOTE_MANIFEST_PATH "build/latest.txt"
#define REMOTE_GAMES_DIR     "games/"
#define REMOTE_BUILD_DIR     "build/"

/* Where the app fetches from is one switch, and it is a text file on the
 * console: /data/hz120/remote.txt. One line, either
 *
 *     github                                     the repo (REMOTE_BASE above)
 *     http://192.168.1.50:8080/                  a mirror of it, or a folder
 *                                                served off a PC (python -m
 *                                                http.server in the repo root)
 *
 * The URL has to be a full http:// or https:// base ending in '/'; it replaces
 * REMOTE_BASE for the index, the presets, the manifest and both downloads.
 * Missing file, empty file, or a line that is neither = GitHub. Blank lines
 * and '#' comments are skipped, so the file can keep its own note. remote.c,
 * remote_base() reads it once per run and logs which base it took. */
#define REMOTE_OVERRIDE CFG_DIR "/remote.txt"

/* Network timeouts, microseconds (sceHttpSetConnectTimeOut and friends): the
 * app is single threaded, so a console that is offline or has a dead route
 * must fail out quickly instead of freezing the grid. */
#define NET_TIMEOUT_CONNECT 6000000
#define NET_TIMEOUT_IO      10000000

/* Longest manifest / index the app will read; both are a few hundred bytes. */
#define NET_TEXT_MAX    4096

/* ----------------------------------------------------------------- video --- */

#define FB_WIDTH   1920
#define FB_HEIGHT  1080
#define FB_BPP     4                          /* 32bpp, one 0xAARRGGBB word   */
#define FB_PITCH   (FB_WIDTH * FB_BPP)
#define FB_BYTES   (FB_PITCH * FB_HEIGHT)
#define FB_COUNT   3                          /* front buffer + 2 in the flip loop */

/* The buffer attribute's pixel format. 0x80000000 is the constant the OpenOrbis
 * samples (samples/_common/graphics.cpp) and ps4-plugins-manager pair with
 * 0xAARRGGBB words. ORBIS_VIDEO_OUT_PIXEL_FORMAT_A8B8G8R8_SRGB (0x80002200)
 * takes the same buffers but shows red as blue and blue as red.               */
#define FB_PIXEL_FORMAT 0x80000000u

#define DMEM_ALIGN 0x200000
#define FB_ALLOC   (((FB_BYTES) + DMEM_ALIGN - 1) & ~((size_t)DMEM_ALIGN - 1))
#define PROT_CPU_RW_GPU_RW (0x01 | 0x02 | 0x10 | 0x20)
#define DMEM_TYPE 3

/* -------------------------------------------------------------- palette --- */
/* The four-colour swatch the app is built from: red, yellow, teal, blue.
 * They are what the UI is built from, not just a highlight on a dark list:
 *
 *   - the swatch runs as a 12 px ribbon along the top and the bottom edge of
 *     the screen (red | yellow | teal | blue), the app's signature;
 *   - the backdrop is a teal-to-black aurora (COL_BG_TOP -> COL_BG_MID ->
 *     COL_BG_BOT), so the screen is visibly blue-green, not flat navy;
 *   - every card is glass with a coloured frame that carries its state:
 *       teal   #00AB9F   120 HZ ON and trust= matches this TV
 *       yellow #F3C300   120 HZ ON but other TV / no trust
 *       COL_OFF          not enabled
 *     and the card under the cursor gets the bright accent frame plus a halo;
 *   - the header's status chips and the "n FOUND" pill are tinted gradients of
 *     the same four, red #DF0024 being reserved for what is wrong (plugin
 *     missing, no GoldHEN).
 *
 * Where a swatch colour is used as text on dark ground it is lightened
 * (COL_*_TX): the printed swatch values are tuned for fills, and red in
 * particular is too dim to read at 24 px. */

#define COL_RED       0xFFDF0024u   /* swatch 1: something is wrong          */
#define COL_YELLOW    0xFFF3C300u   /* swatch 2: needs a look                */
#define COL_TEAL      0xFF00AB9Fu   /* swatch 3: on / ready                  */
#define COL_BLUE      0xFF2E6DB4u   /* swatch 4: the accent                  */

#define COL_RED_TX    0xFFFF5A6Eu   /* red lightened for text                */
#define COL_TEAL_TX   COL_TEAL
#define COL_YELLOW_TX COL_YELLOW

#define COL_ACCENT    COL_BLUE      /* pill, dot, ribbon, section marks      */
#define COL_ACCENT_TX 0xFF5AA7F0u   /* accent lightened: cursor frame, text  */

/* the aurora backdrop, top to bottom, with the deep-blue stop at LAY_BG_MID */
#define COL_BG_TOP    0xFF0D3E4Cu
#define COL_BG_MID    0xFF0B2136u
#define COL_BG_BOT    0xFF05080Du
#define LAY_BG_MID    400

/* glass cards: a shade lighter than the backdrop, more so under the cursor */
#define COL_CARD_TOP     0xFF17293Eu
#define COL_CARD_BOT     0xFF0C1521u
#define COL_CARD_SEL_TOP 0xFF25496Fu
#define COL_CARD_SEL_BOT 0xFF12233Au
#define COL_OFF          0xFF4C6889u   /* state colour of a card that is off  */
#define COL_ICON_BG   0xFF091119u   /* the well a card's icon sits in        */

/* footer panel, dividers */
#define COL_FOOT_TOP  0xFF13212Fu
#define COL_FOOT_BOT  0xFF0B1420u
#define COL_FOOT_EDGE 0xFF233950u
#define COL_SEP       0xFF1D3146u

#define COL_TEXT      0xFFF2F7FFu
#define COL_DIM       0xFF93A6BCu
#define COL_GOOD      COL_TEAL      /* 120 Hz on, plugin present             */
#define COL_WARN      COL_YELLOW    /* other TV, missing pieces              */
#define COL_BAD       COL_RED

/* --------------------------------------------------------------- layout --- */

#define ICON_PX       136          /* icon square inside a tile; icon.c uses it */
#define TILE_RADIUS   16           /* card corner radius                        */

#define LAY_MARGIN_X  60
#define LAY_COLS      4            /* 4 x 3 = 12 cards per page: 4 * 432 + 3 * 24 */
#define LAY_ROWS      3
#define LAY_PAGE      (LAY_COLS * LAY_ROWS)
#define LAY_TILE_W    432
#define LAY_TILE_H    240
#define LAY_GAP_X     24
#define LAY_GAP_Y     14

#define LAY_RIBBON_H  12           /* swatch ribbon on both screen edges        */
#define LAY_HEAD_Y    12           /* below the top ribbon                      */
#define LAY_HEAD_H    84           /* app name left, status chips right         */
#define LAY_SEC_Y     100          /* "GAMES  n FOUND" + the state legend       */
#define LAY_GRID_Y    158          /* top of the first card row                 */
#define LAY_MSG_Y     908          /* message line + "PAGE x / y"               */
#define LAY_FOOT_Y    958          /* hint panel                                */
#define LAY_FOOT_H    88           /* icon at +30, label cell at +49            */
#define PAD_GAP       10           /* gap between the L1 and R1 icons           */

/* header chips and the "n FOUND" pill */
#define CHIP_H        46
#define CHIP_PAD      20
#define CHIP_DOT_R    7
#define CHIP_DOT_GAP  12
#define CHIP_GAP      14
#define PILL_H        36

/* Page pills in the message line (ui.c, draw_status): one per page while they
 * fit, and a window of this many around the current page after that. 20 pills
 * are 19 * 34 + 26 = 672 px, clear of the message and the "PAGE x / y" label. */
#define PILL_MAX      20

/* card internals, relative to the card's top left corner */
#define TILE_ICON_X    14
#define TILE_ICON_Y    52          /* plate is 148 px: 46..194, centred on 120  */
#define TILE_ICON_PAD  6           /* dark plate around the icon                */
#define TILE_ICON_R    16
#define TILE_TEXT_X    172         /* TILE_ICON_X + ICON_PX + 2 * TILE_ICON_PAD + 10 */
#define TILE_TEXT_W    (LAY_TILE_W - TILE_TEXT_X - 18)
#define TILE_TITLE_Y0  40
#define TILE_TITLE_DY  35         /* FONT_M line pitch (its cell is 43 rows;    */
                                   /* the extra 6 are the descender rows) - 35 so */
                                   /* two lines clear the tag row above them      */
#define TILE_TID_Y     120
#define TILE_STATE1_Y  158
#define TILE_STATE2_Y  194
/* The tags (ui.c, draw_tag) have a row of their own across the top of the card,
 * above the icon and the name: the PRESET one (PRESET AVAILABLE / PRESET
 * APPLIED) and the GoldHEN patch one (PATCH NEEDED / PATCH DISABLED / PATCH
 * ENABLED). There the row is TILE_TAG_W wide - the whole card, not the 242 px
 * text column the tag used to share with the title id - so the longer words
 * fit, both tags fit together, and the id row stays clean. A tag is a small
 * pill, TILE_TAG_H high, TILE_TAG_PAD of padding each side, TILE_TAG_GAP of
 * air between two of them. */
#define TILE_TAG_Y     10
#define TILE_TAG_H     26
#define TILE_TAG_PAD   8
#define TILE_TAG_GAP   8
#define TILE_TAG_W     (LAY_TILE_W - 2 * TILE_ICON_X)   /* 404 px */
/* A title that fits on one line drops into the second title slot and the three
 * rows under it come up, so the ink of a one-line card spans 46..194 - the
 * same rhythm as a two-line card instead of a hole under the name. */
#define TILE_ONE_DY_TITLE  2
#define TILE_ONE_DY_INFO  -28
