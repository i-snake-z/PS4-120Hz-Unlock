#pragma once

#include <stdint.h>

#include "store.h"

/*
 * The screen of the app: the four-colour swatch ribbon on both edges of a
 * teal-to-black backdrop, a header with the app name and one chip per thing
 * the console reports (video mode, TV, plugin, GoldHEN), a "GAMES  n FOUND"
 * heading with the card-state legend, the 4x3 page of glass title cards around
 * the cursor, a message / page line, and the button hint panel. Pure drawing -
 * no console calls - so the same code can be rendered on a PC for a layout
 * preview (tools/uipreview.py).
 */

/* What the app knows about the console: filled by main.c from video out, the
 * HDMI EDID and the GoldHEN probes. */
typedef struct {
	uint32_t edid;      /* avs_edid_crc of the raw EDID, 0 = not known */
	int      has_edid;
	uint32_t w, h, hz;  /* what the video-out driver reports right now */
	int      prx;       /* hz120.prx present */
	uint32_t goldhen;   /* gh_version(): 0 = no GoldHEN, 0xffffffff = there but
	                     * the version command stayed silent (goldhen.h) */
	char     upd[16];   /* version of the newer build build/latest.txt named,
	                     * "" when there is none (remote.c, main.c) - the
	                     * header shows it as an UPDATE chip after the prompt
	                     * was declined, so it stays visible for the session */
} Env;

/*
 * The flip-rate caps the app offers, in fps, in ascending order; 0 = off, the
 * title's own SetFlipRate value is passed through and off counts as "above
 * 120". R1 walks the list forward and L1 backward, wrapping at both ends, so
 * R1 from off gives 30, 40, 60, 120, off and L1 from off gives 120, 60, 40,
 * 30, off - whichever button is pressed, from wherever the title is now.
 *
 * Every nonzero entry is a vblank divider a 120 Hz output holds exactly,
 * because sceVideoOutSetFlipRate(rate) divides by rate + 1 (plugin/main.c, the
 * cap):
 *
 *     120 = a flip on every vblank   (divisor 0)
 *      60 = every 2nd vblank          (divisor 1)
 *      40 = every 3rd vblank          (divisor 2)
 *      30 = every 4th vblank          (divisor 3)
 *
 * 120 is the "no throttle" state that still overrides a title's own divider;
 * 60 is the one for titles whose logic is tied to 60 frames - the output stays
 * 120 Hz while the title runs at its intended speed. 40 stays in the list for
 * the 30 fps titles the cap was made for (Bloodborne with its 60 fps patch).
 * The ini takes any 20..120 (common/hzcfg.h); the app offers these five.
 */
#define UI_CAP_COUNT 5

extern const int ui_cap_cycle[UI_CAP_COUNT];

/* Position in ui_cap_cycle of the offered value nearest to `cap` (0 = off). */
int ui_cap_index(int cap);

/* What R1 (forward) and L1 (backward) step to from `cap`, wrapping - always
 * an offered value. */
int ui_cap_next(int cap);
int ui_cap_prev(int cap);

/* "CAP OFF" / "CAP 60 FPS" ... for the card and the message line, in the
 * current language (lang.h). A shared buffer, valid until the next call. */
const char *ui_cap_label(int cap);

/* Draw the whole screen around `sel` (0 .. n-1). `msg` may be NULL or empty. */
void ui_draw(uint8_t *fb, const Title *list, int n, int sel, const Env *e, const char *msg);

/*
 * The startup update prompt (main.c draws this instead of the grid while it
 * waits for an answer, and while a download runs). Same backdrop, same header
 * chips - the screen still says what the console reports - with one glass
 * panel in the middle:
 *
 *   UI_UPD_OFFER   "UPDATE AVAILABLE", this build -> the new one, the two
 *                  files, and (X) UPDATE NOW / (O) NOT NOW
 *   UI_UPD_BUSY    a progress bar at `pct` per cent and `line` under it
 *                  ("DOWNLOADING PLUGIN  4096 / 90 KB")
 *   UI_UPD_RESULT  `line` as the outcome ("PLUGIN UPDATED - APP IN /DATA/PKG"),
 *                  `note` under it - one line, or two separated by '\n', for
 *                  what to do next ("CLOSE THE APP, THEN INSTALL THE NEW APP"
 *                  / "SETTINGS > PACKAGE INSTALLER") - and the hints
 *                  (X) CONTINUE / (O) EXIT
 *
 * `ver` is the version build/latest.txt named (Env.upd carries it too).
 * `note` is only drawn in UI_UPD_RESULT; pass NULL or "" elsewhere.
 */
#define UI_UPD_OFFER  0
#define UI_UPD_BUSY   1
#define UI_UPD_RESULT 2
void ui_draw_update(uint8_t *fb, const Env *e, const char *ver, int state, int pct,
                    const char *line, const char *note);

/*
 * The patch prompt (main.c, goldpatch.c): the same glass panel and the same
 * header chips as ui_draw_update, with the words a GoldHEN patch needs instead
 * of the update's - asked when a preset named a `patchname=` and the app has to
 * put that patch in place or switch it on.
 *
 *   `title`  the heading, FONT_L teal ("GOLDHEN PATCH")
 *   `line`   what it is about, FONT_SB ("PATCH 60 FPS (With Deltatime)")
 *   `line2`  the question, FONT_SB in the accent colour (may be NULL)
 *   `yes`    the (X) label, `no` the (O) label. Both NULL = no buttons: a panel
 *            that only says what is going on while the app waits for the
 *            network (the xml download)
 */
void ui_draw_prompt(uint8_t *fb, const Env *e, const char *title, const char *line,
                    const char *line2, const char *yes, const char *no);
