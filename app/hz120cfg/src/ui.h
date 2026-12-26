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
} Env;

/* The flip-rate cap the app offers, in fps; 0 in a Title means off. 40 is the
 * only one worth having: on a 120 Hz output it is a flip every third vblank. */
#define UI_CAP_ON 40

/* Draw the whole screen around `sel` (0 .. n-1). `msg` may be NULL or empty. */
void ui_draw(uint8_t *fb, const Title *list, int n, int sel, const Env *e, const char *msg);
