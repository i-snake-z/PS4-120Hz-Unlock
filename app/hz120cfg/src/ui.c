#include <stdio.h>
#include <string.h>

#include "config.h"
#include "font.h"
#include "gfx.h"
#include "icon.h"
#include "lang.h"
#include "padart.h"
#include "ui.h"

/* ---------------------------------------------------------------- text --- */

/* Every string this file draws comes from the table in lang.c: tr(STR_...) is
 * the text in the console's language, English when the translation leaves the
 * key out. Numbers, title ids, "PS4", "120 HZ" and the like are not in the
 * table - they read the same everywhere. */

/* ----------------------------------------------------------- the cap --- */
/*
 * What L1 / R1 step through, in ascending fps order: off, then the rates a
 * 120 Hz output divides into evenly (ui.h has the divider arithmetic). R1 goes
 * forward along the list and L1 backward, both wrapping - so R1 from off is
 * 30, 40, 60, 120, off and L1 from off is 120, 60, 40, 30, off. An ini
 * written by hand or by an older build can hold anything 20..120; the helpers
 * below snap such a value to the nearest offered one so the card always shows
 * what a press of L1 / R1 steps from.
 */
const int ui_cap_cycle[UI_CAP_COUNT] = { 0, 30, 40, 60, 120 };

int ui_cap_index(int cap)
{
	int i, best = 0, bd = 1000;

	for (i = 0; i < UI_CAP_COUNT; i++) {
		int d = ui_cap_cycle[i] > cap ? ui_cap_cycle[i] - cap : cap - ui_cap_cycle[i];

		if (d < bd) {
			bd = d;
			best = i;
		}
	}
	return best;
}

int ui_cap_next(int cap)
{
	return ui_cap_cycle[(ui_cap_index(cap) + 1) % UI_CAP_COUNT];
}

int ui_cap_prev(int cap)
{
	return ui_cap_cycle[(ui_cap_index(cap) + UI_CAP_COUNT - 1) % UI_CAP_COUNT];
}

const char *ui_cap_label(int cap)
{
	static char buf[24];            /* shared: valid until the next call */
	int         i = ui_cap_index(cap);

	if (i == 0)
		return tr(STR_CAP_OFF);
	snprintf(buf, sizeof(buf), tr(STR_CAP_FPS), ui_cap_cycle[i]);
	return buf;
}

/* Cap-ink centre per size, in rows from the top of the cell: ('A' ink top +
 * ink bottom) / 2 as generated into font.c - xs 14..27 -> 21, s/sb 16..32 ->
 * 24, m 18..36 -> 27, l 21..43 -> 32. A label in a chip or a pill is centred
 * on its caps, not on the cell: the cell carries the descender rows, so cell
 * centring reads a few pixels low. */
static const int k_cap_mid[FONT_COUNT] = { 21, 24, 24, 27, 32 };

/* Cell top that puts the cap ink of `size` on cy. */
static int cap_y(int cy, int size)
{
	return cy - k_cap_mid[size];
}

/* Break `s` into at most two lines of `size` that fit in maxw. Spaces are the
 * only break points; a word longer than the line is cut. When text is left
 * over after the second line the tail is cut and marked with "..". `s` is
 * UTF-8 and a cut never lands inside a character - a title keeps its é or ñ
 * whole or hands it to the next line. */
#define WRAP_MAX 88             /* bytes per line, room for the ".." tail */

static void wrap2(int size, const char *s, int maxw, char out[2][WRAP_MAX + 4])
{
	int line;

	out[0][0] = 0;
	out[1][0] = 0;
	if (s == NULL)
		return;
	while (*s == ' ')
		s++;
	for (line = 0; line < 2 && *s != 0; line++) {
		char buf[WRAP_MAX + 4];
		int  n = 0, fit = 0, brk, k;

		while (s[n] != 0 && n < WRAP_MAX)
			n++;
		for (k = 1; k <= n; k++) {
			if (k < n && ((unsigned char)s[k] & 0xC0) == 0x80)
				continue;       /* the middle of a character */
			memcpy(buf, s, (size_t)k);
			buf[k] = 0;
			if (gfx_text_w(size, buf) > maxw)
				break;
			fit = k;
		}
		if (fit == 0) {         /* one character wider than the line */
			fit = 1;
			while (s[fit] != 0 && ((unsigned char)s[fit] & 0xC0) == 0x80)
				fit++;
		}
		if (fit < n) {
			/* never split a word while a space that fits exists */
			brk = fit;
			while (brk > 0 && s[brk - 1] != ' ')
				brk--;
			if (brk > 0)
				fit = brk;
		}
		while (fit > 0 && s[fit - 1] == ' ')
			fit--;
		/* the window can end in the middle of a character: hand the whole
		 * one to the next line instead of half of it */
		while (fit > 0 && ((unsigned char)s[fit] & 0xC0) == 0x80)
			fit--;
		memcpy(out[line], s, (size_t)fit);
		out[line][fit] = 0;
		s += fit;
		while (*s == ' ')
			s++;
	}
	if (line == 2 && *s != 0) {
		int k = (int)strlen(out[1]);

		while (k > 2 && gfx_text_w(size, out[1]) + gfx_text_w(size, "..") > maxw) {
			k--;
			while (k > 2 && ((unsigned char)out[1][k] & 0xC0) == 0x80)
				k--;
			out[1][k] = 0;
		}
		strcat(out[1], "..");
	}
}

/* -------------------------------------------------------------- colours --- */

/* c darkened towards black: w = 0 keeps the colour, 255 is black. */
static uint32_t shade(uint32_t c, int w)
{
	return gfx_mix(0xFF000000u, c, w);
}

/* The backdrop gradient at row y - what the things sitting on it (chips, the
 * legend, the halo of the cursor) are tinted against. */
static uint32_t bg_col(int y)
{
	if (y < 0)
		y = 0;
	if (y < LAY_BG_MID)
		return gfx_mix(COL_BG_TOP, COL_BG_MID, 255 - (y * 255) / LAY_BG_MID);
	return gfx_mix(COL_BG_MID, COL_BG_BOT,
	               255 - ((y - LAY_BG_MID) * 255) / (FB_HEIGHT - 1 - LAY_BG_MID));
}

/* ----------------------------------------------------------- background --- */

/* One run of the four swatch colours, cold at the left of each segment and
 * full at the right: the app's signature, along the top and bottom edge. */
static void draw_ribbon(uint8_t *fb, int y)
{
	static const uint32_t k_sw[4] = { COL_RED, COL_YELLOW, COL_TEAL, COL_BLUE };
	int seg = FB_WIDTH / 4, i;

	for (i = 0; i < 4; i++) {
		int x = i * seg;

		gfx_grad_h(fb, x, y, i == 3 ? FB_WIDTH - x : seg, LAY_RIBBON_H,
		           shade(k_sw[i], 70), k_sw[i]);
	}
}

/* Teal at the top of the screen, deep blue in the middle, near black at the
 * bottom, with the ribbon on both edges. */
static void draw_bg(uint8_t *fb)
{
	gfx_grad_v(fb, 0, 0, FB_WIDTH, LAY_BG_MID, COL_BG_TOP, COL_BG_MID);
	gfx_grad_v(fb, 0, LAY_BG_MID, FB_WIDTH, FB_HEIGHT - LAY_BG_MID,
	           COL_BG_MID, COL_BG_BOT);
	draw_ribbon(fb, 0);
	draw_ribbon(fb, FB_HEIGHT - LAY_RIBBON_H);
}

/* --------------------------------------------------------------- chips --- */

static int chip_w(const char *s)
{
	return 2 * CHIP_PAD + 2 * CHIP_DOT_R + CHIP_DOT_GAP + gfx_text_w(FONT_SB, s);
}

/* A status chip: a pill tinted with the state colour, its dot, its label. The
 * right edge lands on xr; returns the x of its left edge. */
static int draw_chip(uint8_t *fb, int xr, int y, const char *s, uint32_t sw,
                     uint32_t tx, uint32_t bg)
{
	int w = chip_w(s), x = xr - w, cy = y + CHIP_H / 2;

	gfx_round_rect(fb, x, y, w, CHIP_H, CHIP_H / 2, gfx_mix(sw, bg, 46));
	gfx_round_frame(fb, x, y, w, CHIP_H, CHIP_H / 2, 2, gfx_mix(sw, bg, 130));
	gfx_circle(fb, x + CHIP_PAD + CHIP_DOT_R, cy, CHIP_DOT_R, sw);
	gfx_text(fb, x + CHIP_PAD + 2 * CHIP_DOT_R + CHIP_DOT_GAP, cap_y(cy, FONT_SB),
	         FONT_SB, s, tx);
	return x;
}

/* --------------------------------------------------------------- cards --- */

/* The colour a card's frame carries: teal when the title asks for 120 Hz and
 * trust= matches this TV, yellow when it asks but not for this TV (or there is
 * no trust at all), the neutral off colour when it is not enabled. */
static uint32_t card_state(const Title *t, const Env *e)
{
	if (!t->hz120)
		return COL_OFF;
	if (t->trust == 0)
		return COL_WARN;
	if (e->has_edid && t->trust != e->edid)
		return COL_WARN;
	return COL_GOOD;
}

/* A small tag: tinted pill, its label at FONT_XS centred on the caps, like a
 * chip at a quarter of the size. Returns the x past its right edge. */
static int draw_tag(uint8_t *fb, int x, int y, const char *s, uint32_t sw, uint32_t tx,
                    uint32_t bg)
{
	int w = gfx_text_w(FONT_XS, s) + 2 * TILE_TAG_PAD;

	gfx_round_rect(fb, x, y, w, TILE_TAG_H, TILE_TAG_H / 2, gfx_mix(sw, bg, 40));
	gfx_round_frame(fb, x, y, w, TILE_TAG_H, TILE_TAG_H / 2, 1, gfx_mix(sw, bg, 120));
	gfx_text(fb, x + TILE_TAG_PAD, cap_y(y + TILE_TAG_H / 2, FONT_XS), FONT_XS, s, tx);
	return x + w;
}

/* What a card's two tags say, out of store.h's Title.preset / Title.patch:
 *
 *   preset 1  yellow  PRESET AVAILABLE   Triangle would change this card
 *   preset 2  green   PRESET APPLIED     the card already is the recommendation
 *   patch  1  yellow  PATCH NEEDED       nothing on the console for this version
 *   patch  2  red     PATCH DISABLED     the patch is there but switched off
 *   patch  3  green   PATCH ENABLED      there and on
 *
 * Yellow is "the app has something to do here" in both cases, green is "this is
 * as it should be", and the one red state is a GoldHEN patch the console has
 * and does not apply - the one that silently costs the frames. */
static const struct {
	uint32_t col;      /* the tag's own colour (mix = fill / frame)     */
	uint32_t tx;       /* the label's                                  */
	int      text;     /* STR_TAG_*                                    */
} k_tag[6] = {
	{ 0,             0,            0 },
	{ COL_YELLOW,    COL_YELLOW_TX, STR_TAG_PRESET },
	{ COL_TEAL,      COL_TEAL_TX,   STR_TAG_PRESET_OK },
	{ COL_YELLOW,    COL_YELLOW_TX, STR_TAG_PATCH_NEEDED },
	{ COL_RED,       COL_RED_TX,    STR_TAG_PATCH_OFF },
	{ COL_TEAL,      COL_TEAL_TX,   STR_TAG_PATCH_ON },
};

/* The title's first letter, for a card whose icon is missing or refused. */
static void draw_letter(uint8_t *fb, int x, int y, const Title *t, uint32_t col)
{
	const char *s = t->name[0] ? t->name : (t->tid[0] ? t->tid : "?");
	char        letter[2];

	letter[0] = s[0];
	if (letter[0] >= 'a' && letter[0] <= 'z')
		letter[0] -= 32;
	letter[1] = 0;
	gfx_text_c(fb, x + ICON_PX / 2, cap_y(y + ICON_PX / 2, FONT_L), FONT_L, letter, col);
}

static void draw_card(uint8_t *fb, const Title *t, int x, int y, int selected, const Env *e)
{
	char            title[2][WRAP_MAX + 4];
	const uint32_t *icon;
	uint32_t        st = card_state(t, e);
	uint32_t        top = selected ? COL_CARD_SEL_TOP : COL_CARD_TOP;
	uint32_t        bot = selected ? COL_CARD_SEL_BOT : COL_CARD_BOT;
	int             tx = x + TILE_TEXT_X;
	int             ix = x + TILE_ICON_X, iy = y + TILE_ICON_Y;
	int             one, ty, dy;

	if (selected) {                /* halo, so the cursor reads at a glance */
		int m = 5;

		gfx_round_rect(fb, x - m, y - m, LAY_TILE_W + 2 * m, LAY_TILE_H + 2 * m,
		               TILE_RADIUS + m,
		               gfx_mix(COL_ACCENT_TX, bg_col(y + LAY_TILE_H / 2), 84));
	}
	gfx_round_grad_v(fb, x, y, LAY_TILE_W, LAY_TILE_H, TILE_RADIUS, top, bot);
	gfx_round_frame(fb, x, y, LAY_TILE_W, LAY_TILE_H, TILE_RADIUS, selected ? 3 : 2,
	                selected ? COL_ACCENT_TX : gfx_mix(st, top, 120));

	/* the icon sits in a dark rounded well, whatever its own edges look like */
	gfx_round_rect(fb, ix - TILE_ICON_PAD, iy - TILE_ICON_PAD,
	               ICON_PX + 2 * TILE_ICON_PAD, ICON_PX + 2 * TILE_ICON_PAD,
	               TILE_ICON_R, COL_ICON_BG);
	gfx_round_frame(fb, ix - TILE_ICON_PAD, iy - TILE_ICON_PAD,
	                ICON_PX + 2 * TILE_ICON_PAD, ICON_PX + 2 * TILE_ICON_PAD,
	                TILE_ICON_R, 1, gfx_mix(st, top, 70));

	icon = icon_get(t->tid);
	if (icon != NULL)
		gfx_blit(fb, ix, iy, ICON_PX, ICON_PX, icon);
	else
		draw_letter(fb, ix, iy, t, gfx_mix(COL_DIM, st, 90));

	/* the name, then the title id and the two state lines: a one-line name
	 * sits lower and those three rows come up, so the card keeps one rhythm */
	wrap2(FONT_M, t->name[0] ? t->name : t->tid, TILE_TEXT_W, title);
	one = title[1][0] == 0;
	ty = y + TILE_TITLE_Y0 + (one ? TILE_ONE_DY_TITLE : 0);
	dy = one ? TILE_ONE_DY_INFO : 0;
	gfx_text(fb, tx, ty, FONT_M, title[0], COL_TEXT);
	if (!one)
		gfx_text(fb, tx, ty + TILE_TITLE_DY, FONT_M, title[1], COL_TEXT);

	gfx_text(fb, tx, y + TILE_TID_Y + dy, FONT_S, t->tid, COL_DIM);

	/* the tags, on the row across the top of the card (config.h TILE_TAG_Y):
	 * the repo's preset for this title (games/index.txt, remote.c) and, when
	 * the preset names one, the GoldHEN patch the console needs. Both fit
	 * side by side - the row is the whole card, 404 px - and one that would
	 * not is dropped rather than drawn over its neighbour. */
	{
		int    px = x + TILE_ICON_X;
		int    py = y + TILE_TAG_Y;
		int    i, idx[2], k = 0, used = 0;

		if (t->preset >= 1 && t->preset <= 2)
			idx[k++] = (int)t->preset;
		if (t->patch >= 1 && t->patch <= 3)
			idx[k++] = 2 + (int)t->patch;
		for (i = 0; i < k; i++) {
			const char *word = tr(k_tag[idx[i]].text);
			int         w = gfx_text_w(FONT_XS, word) + 2 * TILE_TAG_PAD;

			if (used + w > TILE_TAG_W)
				break;
			draw_tag(fb, px, py, word, k_tag[idx[i]].col, k_tag[idx[i]].tx, top);
			px = px + w + TILE_TAG_GAP;
			used += w + TILE_TAG_GAP;
		}
	}

	/* state line 1: the 120 Hz switch and whether trust= names this display */
	if (t->hz120) {
		int ex = gfx_text(fb, tx, y + TILE_STATE1_Y + dy, FONT_SB, tr(STR_ST_120_ON),
		                  COL_TEAL_TX);

		if (t->trust == 0)
			gfx_text(fb, ex + 12, y + TILE_STATE1_Y + dy, FONT_SB, tr(STR_ST_NO_TRUST),
			         COL_YELLOW_TX);
		else if (e->has_edid)
			gfx_text(fb, ex + 12, y + TILE_STATE1_Y + dy, FONT_SB,
			         t->trust == e->edid ? tr(STR_ST_THIS_TV) : tr(STR_ST_OTHER_TV),
			         t->trust == e->edid ? COL_DIM : COL_YELLOW_TX);
	} else {
		gfx_text(fb, tx, y + TILE_STATE1_Y + dy, FONT_SB, tr(STR_ST_120_OFF), COL_DIM);
	}

	/* state line 2: the flip-rate cap - the fps it holds the title to, or off */
	gfx_text(fb, tx, y + TILE_STATE2_Y + dy, FONT_SB, ui_cap_label(t->cap),
	         t->cap != 0 ? COL_ACCENT_TX : COL_DIM);
}

/* --------------------------------------------------------------- chrome --- */

/* App name on the left, what the console outputs right now on the right: the
 * video mode, the TV's EDID fingerprint, the plugin and GoldHEN. */
static void draw_header(uint8_t *fb, const Env *e)
{
	char line[64], app[48];
	uint32_t bg = bg_col(LAY_HEAD_Y + LAY_HEAD_H / 2);
	int  cy = LAY_HEAD_Y + LAY_HEAD_H / 2;
	int  chip_y = cy - CHIP_H / 2;
	int  x = FB_WIDTH - LAY_MARGIN_X;
	int  px, mode_good = e->hz >= 120;

	px = gfx_text(fb, LAY_MARGIN_X, cap_y(cy, FONT_L), FONT_L, "PS4", COL_TEAL_TX);
	snprintf(app, sizeof(app), " %s", tr(STR_HDR_APP));
	gfx_text(fb, px, cap_y(cy, FONT_L), FONT_L, app, COL_TEXT);

	if (e->prx)
		x = draw_chip(fb, x, chip_y, tr(STR_CHIP_PLUGIN_OK), COL_TEAL, COL_TEAL_TX, bg)
		    - CHIP_GAP;
	else
		x = draw_chip(fb, x, chip_y, tr(STR_CHIP_PLUGIN_MISSING), COL_RED, COL_RED_TX, bg)
		    - CHIP_GAP;
	if (e->goldhen == 0)
		x = draw_chip(fb, x, chip_y, tr(STR_CHIP_NO_GOLDHEN), COL_RED, COL_RED_TX, bg)
		    - CHIP_GAP;
	/* a newer build in build/latest.txt (remote.c): yellow, because it is a
	 * thing worth a look, not an error - it stays after the prompt is declined */
	if (e->upd[0] != 0) {
		snprintf(line, sizeof(line), tr(STR_CHIP_UPDATE), e->upd);
		x = draw_chip(fb, x, chip_y, line, COL_YELLOW, COL_YELLOW_TX, bg) - CHIP_GAP;
	}
	if (e->has_edid) {
		snprintf(line, sizeof(line), tr(STR_CHIP_TV), e->edid);
		x = draw_chip(fb, x, chip_y, line, COL_ACCENT, COL_ACCENT_TX, bg) - CHIP_GAP;
	} else {
		x = draw_chip(fb, x, chip_y, tr(STR_CHIP_TV_UNKNOWN), COL_YELLOW,
		              COL_YELLOW_TX, bg) - CHIP_GAP;
	}
	snprintf(line, sizeof(line), "%uX%u @ %u HZ", (unsigned)e->w, (unsigned)e->h,
	         (unsigned)e->hz);
	draw_chip(fb, x, chip_y, line, mode_good ? COL_TEAL : COL_YELLOW,
	          mode_good ? COL_TEAL_TX : COL_YELLOW_TX, bg);
}

/* "GAMES  [n FOUND]" on the left, the card-state legend on the right. */
static void draw_section(uint8_t *fb, int n)
{
	static const int      k_leg[3] = { STR_LEG_OFF, STR_LEG_OTHER_TV, STR_LEG_120 };
	static const uint32_t k_col[3] = { COL_OFF, COL_WARN, COL_GOOD };
	char badge[32];
	int  cy = LAY_SEC_Y + 32;      /* cap centre of FONT_L below the cell top    */
	int  x, pw, px, py, i;

	x = gfx_text(fb, LAY_MARGIN_X, LAY_SEC_Y, FONT_L, tr(STR_SEC_GAMES), COL_TEXT);

	snprintf(badge, sizeof(badge), tr(STR_SEC_FOUND), n);
	pw = gfx_text_w(FONT_SB, badge) + 36;
	px = x + 24;
	py = cy - PILL_H / 2;
	gfx_pill_grad_h(fb, px, py, pw, PILL_H, COL_ACCENT,
	                gfx_mix(COL_ACCENT_TX, COL_ACCENT, 110));
	gfx_text(fb, px + 18, cap_y(cy, FONT_SB), FONT_SB, badge, 0xFFFFFFFFu);

	x = FB_WIDTH - LAY_MARGIN_X;
	for (i = 0; i < 3; i++) {
		const char *leg = tr(k_leg[i]);
		int         tw = gfx_text_w(FONT_XS, leg);

		gfx_text(fb, x - tw, cap_y(cy, FONT_XS), FONT_XS, leg,
		         gfx_mix(k_col[i], COL_TEXT, 140));
		x -= tw + 8 + 10;
		gfx_circle(fb, x + 5, cy, 5, k_col[i]);
		x -= 26;
	}
}

/* message on the left, page pills in the middle, "PAGE x / y" on the right */
static void draw_status(uint8_t *fb, const char *msg, int n, int sel)
{
	char line[32];
	int  y = LAY_MSG_Y;
	int  cy = y + 24;               /* cap centre of FONT_S below the cell top    */
	int  npages = n > 0 ? (n + LAY_PAGE - 1) / LAY_PAGE : 1;
	int  page = n > 0 ? sel / LAY_PAGE : 0;

	if (msg != NULL && msg[0] != 0)
		gfx_text(fb, LAY_MARGIN_X, y, FONT_S, msg, COL_ACCENT_TX);

	if (npages > 1) {
		int sp = 34, i, first = 0, count = npages, cx;

		/* One pill per page stops fitting quickly: a full list of 512 titles
		 * is 43 pages and 42 gaps of 34 px is 1,450 px, which runs into the
		 * message on the left and the "PAGE x / y" label on the right. Past
		 * PILL_MAX pages the strip is a window of PILL_MAX pills around the
		 * current page instead - the label still says exactly where it is. */
		if (npages > PILL_MAX) {
			count = PILL_MAX;
			first = page - PILL_MAX / 2;
			if (first < 0)
				first = 0;
			if (first > npages - PILL_MAX)
				first = npages - PILL_MAX;
		}
		cx = FB_WIDTH / 2 - (count - 1) * sp / 2;

		for (i = 0; i < count; i++) {
			if (first + i == page)
				gfx_round_rect(fb, cx + i * sp - 13, cy - 5, 26, 10, 5, COL_ACCENT_TX);
			else
				gfx_circle(fb, cx + i * sp, cy, 4, gfx_mix(COL_DIM, bg_col(cy), 90));
		}
	}

	snprintf(line, sizeof(line), tr(STR_PAGE_LABEL), page + 1, npages);
	gfx_text_r(fb, FB_WIDTH - LAY_MARGIN_X, y, FONT_S, line, COL_DIM);
}

/* one button icon, centred on (cx, cy) */
static void draw_pad(uint8_t *fb, int id, int cx, int cy)
{
	const PadIcon *p = padart_get(id);

	if (p != NULL)
		gfx_blit_a(fb, cx - p->w / 2, cy - p->h / 2, p->w, p->h, p->px);
}

/* the hints at the bottom: button icon on top, what it does underneath, with a
 * teal-to-blue light strip along the top of the panel */
static void draw_footer(uint8_t *fb)
{
	enum { CELLS = 5 };            /* X, L1/R1, triangle, d-pad, O            */
	int            x0 = LAY_MARGIN_X, w = FB_WIDTH - 2 * LAY_MARGIN_X, cell = w / CELLS;
	int            y = LAY_FOOT_Y, h = LAY_FOOT_H, i;
	int            cy = y + 30, ly = y + 49;
	int            c, px;
	const PadIcon *l1, *r1;

	gfx_round_grad_v(fb, x0, y, w, h, TILE_RADIUS, COL_FOOT_TOP, COL_FOOT_BOT);
	gfx_round_frame(fb, x0, y, w, h, TILE_RADIUS, 1, COL_FOOT_EDGE);
	gfx_grad_h(fb, x0 + 24, y + 2, w - 48, 3, COL_TEAL, COL_BLUE);
	for (i = 1; i < CELLS; i++)
		gfx_rect(fb, x0 + i * cell, y + 16, 1, h - 30, COL_SEP);

	/* X: enable / disable the selected title */
	c = x0 + cell / 2;
	draw_pad(fb, PAD_X, c, cy);
	gfx_text_c(fb, c, ly, FONT_SB, tr(STR_HINT_ENABLE), COL_TEXT);

	/* L1 / R1: step the flip-rate cap down / up the offered values */
	c = x0 + cell + cell / 2;
	l1 = padart_get(PAD_L1);
	r1 = padart_get(PAD_R1);
	if (l1 != NULL && r1 != NULL) {
		px = c - (l1->w + PAD_GAP + r1->w) / 2;
		draw_pad(fb, PAD_L1, px + l1->w / 2, cy);
		draw_pad(fb, PAD_R1, px + l1->w + PAD_GAP + r1->w / 2, cy);
	}
	gfx_text_c(fb, c, ly, FONT_SB, tr(STR_HINT_CAP), COL_TEXT);

	/* triangle: fetch and apply the repo's recommended settings for the
	 * selected title (games/<TID>/<TID>.ini, remote.c and main.c) */
	c = x0 + 2 * cell + cell / 2;
	draw_pad(fb, PAD_TRIANGLE, c, cy);
	gfx_text_c(fb, c, ly, FONT_SB, tr(STR_HINT_PRESET), COL_TEXT);

	/* d-pad: move the cursor */
	c = x0 + 3 * cell + cell / 2;
	draw_pad(fb, PAD_DPAD, c, cy);
	gfx_text_c(fb, c, ly, FONT_SB, tr(STR_HINT_MOVE), COL_TEXT);

	/* O: leave the app */
	c = x0 + 4 * cell + cell / 2;
	draw_pad(fb, PAD_O, c, cy);
	gfx_text_c(fb, c, ly, FONT_SB, tr(STR_HINT_EXIT), COL_TEXT);
}

/* ----------------------------------------------------------------- api --- */

void ui_draw(uint8_t *fb, const Title *list, int n, int sel, const Env *e, const char *msg)
{
	int page, first, i;

	draw_bg(fb);
	draw_header(fb, e);
	draw_section(fb, n);

	if (n <= 0) {
		gfx_text_c(fb, FB_WIDTH / 2, cap_y((LAY_GRID_Y + LAY_MSG_Y) / 2, FONT_L),
		           FONT_L, tr(STR_NO_TITLES), COL_WARN);
	} else {
		page = sel / LAY_PAGE;
		first = page * LAY_PAGE;
		for (i = 0; i < LAY_PAGE && first + i < n; i++) {
			int col = i % LAY_COLS, row = i / LAY_COLS;
			int x = LAY_MARGIN_X + col * (LAY_TILE_W + LAY_GAP_X);
			int y = LAY_GRID_Y + row * (LAY_TILE_H + LAY_GAP_Y);

			draw_card(fb, &list[first + i], x, y, first + i == sel, e);
		}
	}

	draw_status(fb, msg, n, sel);
	draw_footer(fb);
}

/* --------------------------------------------------------------- update --- */

/* two pad hints on one row, centred as a pair: (pad) text   (pad) text */
static void draw_choice(uint8_t *fb, int cx, int cy, int pad1, const char *t1, int pad2,
                        const char *t2, uint32_t col)
{
	const PadIcon *a = padart_get(pad1), *b = padart_get(pad2);
	int            wa = a != NULL ? a->w : 0, wb = b != NULL ? b->w : 0;
	int            w1 = wa + PAD_GAP + gfx_text_w(FONT_SB, t1);
	int            w2 = wb + PAD_GAP + gfx_text_w(FONT_SB, t2);
	int            gap = 96;
	int            x = cx - (w1 + gap + w2) / 2;

	if (a != NULL)
		draw_pad(fb, pad1, x + wa / 2, cy);
	gfx_text(fb, x + wa + PAD_GAP, cap_y(cy, FONT_SB), FONT_SB, t1, col);
	x += w1 + gap;
	if (b != NULL)
		draw_pad(fb, pad2, x + wb / 2, cy);
	gfx_text(fb, x + wb + PAD_GAP, cap_y(cy, FONT_SB), FONT_SB, t2, col);
}

/* `note` under the outcome: one line, or two split at the first '\n'. */
static void draw_note(uint8_t *fb, int cx, int y, const char *note)
{
	char first[80];
	int  i = 0;

	if (note == NULL || note[0] == 0)
		return;
	while (note[i] != 0 && note[i] != '\n' && i < (int)sizeof(first) - 1) {
		first[i] = note[i];
		i++;
	}
	while (i > 0 && ((unsigned char)note[i] & 0xC0) == 0x80)
		i--;                    /* a UTF-8 character is not cut in half */
	first[i] = 0;
	gfx_text_c(fb, cx, y, FONT_SB, first, COL_WARN);
	if (note[i] == '\n' && note[i + 1] != 0)
		gfx_text_c(fb, cx, y + 42, FONT_SB, note + i + 1, COL_WARN);
}

void ui_draw_update(uint8_t *fb, const Env *e, const char *ver, int state, int pct,
                    const char *line, const char *note)
{
	const int pw = 1040, ph = 400;
	int       x = (FB_WIDTH - pw) / 2, y = 336;
	int       cx = FB_WIDTH / 2;
	uint32_t  bg = bg_col(y + ph / 2);
	char      buf[96];

	draw_bg(fb);
	draw_header(fb, e);            /* the chips still say what the console is */

	/* the glass and halo of the card under the cursor, one size up */
	gfx_round_rect(fb, x - 6, y - 6, pw + 12, ph + 12, TILE_RADIUS + 6,
	               gfx_mix(COL_ACCENT_TX, bg, 84));
	gfx_round_grad_v(fb, x, y, pw, ph, TILE_RADIUS, COL_CARD_SEL_TOP, COL_CARD_SEL_BOT);
	gfx_round_frame(fb, x, y, pw, ph, TILE_RADIUS, 3, COL_ACCENT_TX);
	gfx_grad_h(fb, x + 24, y + 2, pw - 48, 3, COL_TEAL, COL_BLUE);

	if (state != UI_UPD_RESULT) {
		/* the offer, and the same panel while the bytes are coming in */
		gfx_text_c(fb, cx, y + 34, FONT_L, tr(STR_UPD_AVAILABLE), COL_TEAL_TX);
		snprintf(buf, sizeof(buf), tr(STR_UPD_BUILD), APP_VERSION, ver);
		gfx_text_c(fb, cx, y + 98, FONT_M, buf, COL_TEXT);
		gfx_text_c(fb, cx, y + 152, FONT_SB, tr(STR_UPD_FILES), COL_DIM);
	}

	if (state == UI_UPD_OFFER) {
		draw_choice(fb, cx, y + 266, PAD_X, tr(STR_UPD_NOW), PAD_O,
		            tr(STR_UPD_NOT_NOW), COL_TEXT);
		gfx_text_c(fb, cx, y + 326, FONT_XS, tr(STR_UPD_SOURCE), COL_DIM);
	} else if (state == UI_UPD_BUSY) {
		int bx = cx - 360, bw = 720, by = y + 246, bh = 22, fw;

		if (pct < 0)
			pct = 0;
		if (pct > 100)
			pct = 100;
		if (line != NULL)
			gfx_text_c(fb, cx, y + 206, FONT_SB, line, COL_ACCENT_TX);
		snprintf(buf, sizeof(buf), "%d%%", pct);
		gfx_text_r(fb, bx + bw, y + 206, FONT_SB, buf, COL_TEXT);
		gfx_round_rect(fb, bx, by, bw, bh, bh / 2, gfx_mix(COL_ACCENT, bg, 90));
		fw = bw * pct / 100;
		if (fw >= bh)
			gfx_pill_grad_h(fb, bx, by, fw, bh, COL_TEAL, COL_ACCENT_TX);
		else if (fw > 0)
			gfx_round_rect(fb, bx, by, fw, bh, bh / 2, COL_TEAL);
	} else {                      /* UI_UPD_RESULT: what happened, what next */
		if (line != NULL)
			gfx_text_c(fb, cx, y + 56, FONT_L, line, COL_TEXT);
		draw_note(fb, cx, y + 158, note);
		draw_choice(fb, cx, y + 300, PAD_X, tr(STR_UPD_CONTINUE), PAD_O,
		            tr(STR_HINT_EXIT), COL_TEXT);
	}
}

/* --------------------------------------------------------------- prompt --- */

void ui_draw_prompt(uint8_t *fb, const Env *e, const char *title, const char *line,
                    const char *line2, const char *yes, const char *no)
{
	const int pw = 1040, ph = 400;
	int       x = (FB_WIDTH - pw) / 2, y = 336;
	int       cx = FB_WIDTH / 2;
	uint32_t  bg = bg_col(y + ph / 2);

	draw_bg(fb);
	draw_header(fb, e);
	gfx_round_rect(fb, x - 6, y - 6, pw + 12, ph + 12, TILE_RADIUS + 6,
	               gfx_mix(COL_ACCENT_TX, bg, 84));
	gfx_round_grad_v(fb, x, y, pw, ph, TILE_RADIUS, COL_CARD_SEL_TOP, COL_CARD_SEL_BOT);
	gfx_round_frame(fb, x, y, pw, ph, TILE_RADIUS, 3, COL_ACCENT_TX);
	gfx_grad_h(fb, x + 24, y + 2, pw - 48, 3, COL_TEAL, COL_BLUE);

	if (title != NULL)
		gfx_text_c(fb, cx, y + 34, FONT_L, title, COL_TEAL_TX);
	/* no buttons = the busy panel (the fetch runs in this frame): the two
	 * lines sit where the buttons' row would otherwise be empty below them */
	if (line != NULL)
		gfx_text_c(fb, cx, y + (yes != NULL ? 124 : 160), FONT_SB, line, COL_TEXT);
	if (line2 != NULL)
		gfx_text_c(fb, cx, y + (yes != NULL ? 174 : 214), FONT_SB, line2, COL_ACCENT_TX);
	if (yes != NULL && no != NULL)
		draw_choice(fb, cx, y + 300, PAD_X, yes, PAD_O, no, COL_TEXT);
}
