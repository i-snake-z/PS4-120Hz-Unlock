/* PC layout preview: drives the app's own ui_draw()/gfx.c/font.c on Windows
 * and dumps the framebuffer as PPM. tools/uipreview.py builds this with
 * clang/lld-link (freestanding, no CRT), runs it and turns the PPM into PNG.
 *
 * The icons come from logs/preview_icons/<TID>.raw (ICON_PX x ICON_PX 0xAARRGGBB), which
 * the Python side prepares from real icon0.png files or generated patterns;
 * a title without a raw file exercises the letter-tile fallback. */

#include <stddef.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "config.h"
#include "gfx.h"
#include "host.h"
#include "icon.h"
#include "lang.h"
#include "order.h"
#include "sha256.h"
#include "ui.h"

/* The language the preview is drawn in: -DPREVIEW_LANG="de" from
 * tools/uipreview.py --lang de. Without it the screens are English, which is
 * also what the app shows on a console that says nothing else. */
#ifndef PREVIEW_LANG
#define PREVIEW_LANG "en"
#endif

#define N_TITLES 27

/* The build the update screens offer: anything newer than the app's own
 * HZ120_VERSION (config.h), so the rendered prompt reads like the real one. */
#define UPD_VER "1.0.6"

static Title g_list[N_TITLES] = {
	{ .tid = "APOL00004", .name = "Apollo Save Tool", .hz120 = 1, .cap = 40,
	  .trust = 0x71CC4D27u, .ini_found = 1, .in_plugins = 1 },
	{ .tid = "BLUR00001", .name = "JkFlow" },
	{ .tid = "CHTM00777", .name = "PS4 Cheats Manager", .hz120 = 1, .cap = 60,
	  .trust = 0x12345678u, .ini_found = 1, .in_plugins = 1 },
	{ .tid = "CONT00002", .name = "CONTON Mod Manager" },
	{ .tid = "CUSA00960", .name = "PlayStation Vue", .hz120 = 1, .cap = 0,
	  .ini_found = 1, .in_plugins = 1 },
	{ .tid = "CUSA01765", .name = "[PROTOTYPE2]" },
	{ .tid = "CUSA02290", .name = "Call of Duty: Black Ops III", .hz120 = 1,
	  .cap = 30, .trust = 0x71CC4D27u, .ini_found = 1, .in_plugins = 1 },
	{ .tid = "CUSA02947", .name = "Helldivers: Super-Earth Ultimate Edition",
	  .cap = 120 },
	{ .tid = "CUSA03291", .name = "Dead Island - Definitive Edition", .hz120 = 1,
	  .cap = 30, .trust = 0x71CC4D27u, .ini_found = 1, .in_plugins = 1 },
	{ .tid = "TEST00001", .name = "The Last of Us Part II Remastered" },
	{ .tid = "TEST00002", .name = "Ghost of Tsushima Director's Cut", .hz120 = 1,
	  .cap = 0, .trust = 0x71CC4D27u, .ini_found = 1, .in_plugins = 1 },
	{ .tid = "TEST00003", .name = "Shadow of the Colossus", .cap = 60 },
	{ .tid = "TEST00004", .name = "Uncharted 4: A Thief's End", .hz120 = 1,
	  .cap = 40, .trust = 0x71CC4D27u, .ini_found = 1, .in_plugins = 1 },
	{ .tid = "TEST00005", .name = "Ratchet and Clank" },
	{ .tid = "TEST00006", .name = "Gran Turismo Sport", .hz120 = 1, .cap = 120,
	  .trust = 0xDEADBEEFu, .ini_found = 1, .in_plugins = 1 },
	{ .tid = "TEST00007", .name = "Persona 5 Royal" },
	{ .tid = "TEST00008", .name = "Final Fantasy VII Remake", .hz120 = 1,
	  .cap = 0, .trust = 0x71CC4D27u, .ini_found = 1, .in_plugins = 1 },
	{ .tid = "TEST00009", .name = "Horizon Zero Dawn Complete Edition",
	  .cap = 30 },
	{ .tid = "TEST00010", .name = "God of War", .hz120 = 1, .cap = 0,
	  .trust = 0x71CC4D27u, .ini_found = 1, .in_plugins = 1 },
	{ .tid = "TEST00011", .name = "Spider-Man Remastered" },
	{ .tid = "TEST00012", .name = "Bloodborne", .hz120 = 1, .cap = 40,
	  .trust = 0x71CC4D27u, .ini_found = 1, .in_plugins = 1 },
	{ .tid = "TEST00013", .name = "Sekiro: Shadows Die Twice" },
	{ .tid = "TEST00014", .name = "Nioh 2 Complete Edition", .hz120 = 1,
	  .cap = 0, .ini_found = 1, .in_plugins = 1 },
	{ .tid = "TEST00015", .name = "Street Fighter V Champion Edition" },
	{ .tid = "TEST00016", .name = "Tekken 7", .hz120 = 1, .cap = 60,
	  .trust = 0x71CC4D27u, .ini_found = 1, .in_plugins = 1 },
	{ .tid = "TEST00017", .name = "Resident Evil 2" },
	{ .tid = "TEST00018", .name = "Doom Eternal", .hz120 = 1, .cap = 0,
	  .trust = 0x71CC4D27u, .ini_found = 1, .in_plugins = 1 },
};

/* A full library - as many titles as the grid can hold - for the page-pill
 * strip to prove itself on: STORE_MAX_TITLES cards are 43 pages, far more
 * pills than fit between the message and the "PAGE x / y" label. */
static Title g_full[STORE_MAX_TITLES];

static void make_full(void)
{
	int i;

	for (i = 0; i < STORE_MAX_TITLES; i++) {
		snprintf(g_full[i].tid, sizeof(g_full[i].tid), "CUSA%05d", 10000 + i);
		snprintf(g_full[i].name, sizeof(g_full[i].name), "Installed Game %d", i + 1);
		g_full[i].hz120 = 0;
		g_full[i].cap = 0;
		g_full[i].trust = 0;
		g_full[i].ini_found = 0;
		g_full[i].in_plugins = 0;
	}
}

/* which of the titles get a real (or generated) icon tile */
#define N_ICONS 9
static const char *const k_icon_tid[N_ICONS] = {
	"APOL00004", "BLUR00001", "CHTM00777", "CONT00002", "CUSA00960",
	"CUSA01765", "CUSA02290", "CUSA02947", "CUSA03291",
};

static uint32_t g_icon[N_ICONS][ICON_PX * ICON_PX];
static char     g_icon_ok[N_ICONS];
static uint32_t g_fb[FB_WIDTH * FB_HEIGHT];
static uint8_t  g_ppm[FB_WIDTH * FB_HEIGHT * 3 + 64];

const uint32_t *icon_get(const char *tid)
{
	int i;

	for (i = 0; i < N_ICONS; i++) {
		if (strcmp(tid, k_icon_tid[i]) == 0)
			return g_icon_ok[i] ? g_icon[i] : NULL;
	}
	return NULL;
}

static void load_icons(void)
{
	int i;

	for (i = 0; i < N_ICONS; i++) {
		char     path[128];
		unsigned got;

		snprintf(path, sizeof(path), "logs/preview_icons/%s.raw", k_icon_tid[i]);
		got = host_read_file(path, g_icon[i], (unsigned)sizeof(g_icon[i]));
		g_icon_ok[i] = got == sizeof(g_icon[i]);
	}
}

/* ---- the A-Z order (order.c, the function store_load() sorts with) -------- */

/* The consoles' titles come out of a directory read in no useful order, so the
 * app sorts them A to Z by the name the card shows. order_cmp() is the rule;
 * it runs here on the host, every time the preview is built, because a broken
 * comparison cannot be seen in a picture: a table of cases for the folding,
 * then 27 real names through the same insertion sort store_load() uses, then
 * the result written to logs/preview_order.txt to be read. Returns 0 when
 * everything holds; anything else is the case that did not. */

static const struct {
	const char *a, *b;       /* the two names, as the cards would show them */
	const char *ta, *tb;     /* their title ids */
	int         sign;        /* the sign order_cmp() has to return */
} k_order[] = {
	{ "Apollo Save Tool", "Bloodborne", "CUSA00001", "CUSA00002", -1 },
	{ "Zelda", "apple", "CUSA00001", "CUSA00002", 1 },            /* case does not count */
	{ "[PROTOTYPE2]", "Apollo Save Tool", "CUSA00001", "CUSA00002", 1 },  /* nor '[' */
	{ "God of War", "Godzilla", "CUSA00001", "CUSA00002", -1 },   /* nor spaces */
	{ "13 Sentinels", "3D Dot Game Heroes", "CUSA00001", "CUSA00002", -1 },
	{ "3D Dot Game Heroes", "Assassin's Creed", "CUSA00001", "CUSA00002", -1 },
	{ "Nioh 2", "Nioh2", "CUSA00009", "CUSA00001", -1 },          /* written form... */
	{ "Doom", "doom", "CUSA00001", "CUSA00002", -1 },             /* ...then the id */
	{ "The Last of Us Part II", "Tekken 7", "CUSA00001", "CUSA00002", 1 },
	{ "", "Bloodborne", "CUSA00003", "CUSA00001", 1 },            /* no name: the id */
};

static void mk_title(Title *t, const char *tid, const char *name)
{
	memset(t, 0, sizeof(*t));
	snprintf(t->tid, sizeof(t->tid), "%s", tid);
	snprintf(t->name, sizeof(t->name), "%s", name);
}

/* store_load()'s insertion sort, over order_cmp() */
static void sort_titles(Title *list, int n)
{
	int i;

	for (i = 1; i < n; i++) {
		Title t = list[i];
		int   j = i - 1;

		while (j >= 0 && order_cmp(&list[j], &t) > 0) {
			list[j + 1] = list[j];
			j--;
		}
		list[j + 1] = t;
	}
}

static int order_check(void)
{
	static Title sorted[N_TITLES];
	Title        a, b;
	char         out[2048];
	int          i, j, o = 0;

	for (i = 0; i < (int)(sizeof(k_order) / sizeof(k_order[0])); i++) {
		int r;

		mk_title(&a, k_order[i].ta, k_order[i].a);
		mk_title(&b, k_order[i].tb, k_order[i].b);
		r = order_cmp(&a, &b);
		if ((r > 0) - (r < 0) != k_order[i].sign)
			return 1 + i;                 /* the case that failed */
	}

	for (i = 0; i < N_TITLES; i++)
		sorted[i] = g_list[i];
	sort_titles(sorted, N_TITLES);
	/* strictly increasing: the 27 names are all different ... */
	for (i = 1; i < N_TITLES; i++) {
		if (order_cmp(&sorted[i - 1], &sorted[i]) >= 0)
			return 50 + i;
	}
	/* ... and the sort kept every one of them: same tids, new order */
	for (i = 0; i < N_TITLES; i++) {
		int found = 0;

		for (j = 0; j < N_TITLES; j++)
			if (strcmp(sorted[i].tid, g_list[j].tid) == 0) {
				found = 1;
				break;
			}
		if (!found)
			return 90;
	}

	for (i = 0; i < N_TITLES; i++) {
		int k = snprintf(out + o, sizeof(out) - (size_t)o, "%d  %s  [%s]\n",
		                 i + 1, sorted[i].name, sorted[i].tid);

		if (k <= 0 || (size_t)(o + k) >= sizeof(out))
			return 95;
		o += k;
	}
	if (host_write_file("logs/preview_order.txt", out, (unsigned)o) != 0)
		return 96;
	return 0;
}

/* ---- the download hash (sha256.c, what verifies a downloaded build) ------- */

/* The three FIPS 180-4 test vectors the app's own sha256() runs on here, every
 * time the preview is built: the empty string, "abc", and the 56-byte message
 * that fills the padding into a second block - the edge cases of the tail
 * handling. A broken hash would refuse every update on the console with no way
 * to see why, so it is checked on the PC instead. Returns 0 when all pass. */
static int sha256_check(void)
{
	static const struct {
		const char *msg;
		const char *hex;
	} k_vec[] = {
		{ "", "e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855" },
		{ "abc", "ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad" },
		{ "abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq",
		  "248d6a61d20638b8e5c026930c3e6039a33ce45964ff2167f6ecedd419db06c1" },
	};
	char got[65];
	int  i;

	for (i = 0; i < (int)(sizeof(k_vec) / sizeof(k_vec[0])); i++) {
		sha256_hex(k_vec[i].msg, strlen(k_vec[i].msg), got);
		if (strcmp(got, k_vec[i].hex) != 0)
			return 1 + i;
	}
	return 0;
}

/* The two tags of a card are drawn from Title.preset and Title.patch (store.h):
 * preset 1 = the repo has settings the card does not, 2 = the card already is
 * the recommendation; patch 1 = the console has no patch for the version,
 * 2 = the patch is there but off, 3 = on. The app fills both (main.c
 * preset_mark / patch_mark); the preview sets them on a few titles by id, so
 * every tag look - and the pair of them on one card - is in the pictures. */
static void mark_preset(Title *list, int n, const char *tid, int state)
{
	int i;

	for (i = 0; i < n; i++) {
		if (strcmp(list[i].tid, tid) == 0)
			list[i].preset = state;
	}
}

static void mark_patch(Title *list, int n, const char *tid, int state)
{
	int i;

	for (i = 0; i < n; i++) {
		if (strcmp(list[i].tid, tid) == 0)
			list[i].patch = state;
	}
}

static int write_ppm(const char *path)
{
	char hdr[32];
	int  n = snprintf(hdr, sizeof(hdr), "P6\n%d %d\n255\n", FB_WIDTH, FB_HEIGHT);
	int  i;

	memcpy(g_ppm, hdr, (size_t)n);
	for (i = 0; i < FB_WIDTH * FB_HEIGHT; i++) {
		uint32_t v = g_fb[i];

		g_ppm[n + i * 3 + 0] = (uint8_t)((v >> 16) & 0xFF);
		g_ppm[n + i * 3 + 1] = (uint8_t)((v >> 8) & 0xFF);
		g_ppm[n + i * 3 + 2] = (uint8_t)(v & 0xFF);
	}
	return host_write_file(path, g_ppm, (unsigned)(n + FB_WIDTH * FB_HEIGHT * 3));
}

int preview_main(void)
{
	Env  env;
	char msg[96];

	lang_set(lang_by_tag(PREVIEW_LANG));   /* --lang; English when unknown */

	env.edid = 0x71CC4D27u;
	env.has_edid = 1;
	env.w = 1920;
	env.h = 1080;
	env.hz = 120;
	env.prx = 1;
	env.goldhen = 0x11000000u;
	env.upd[0] = 0;

	load_icons();

	/* the app hands ui_draw() a list already A to Z (store_load sorts it);
	 * the 27 titles above are written in title-id order so that sorting
	 * them here is a real run of the rule, not a list that was A-Z to
	 * begin with - and order_check() fails the build's run if it is not */
	if (order_check() != 0)
		return 1;
	if (sha256_check() != 0)
		return 2;
	sort_titles(g_list, N_TITLES);

	/* the tags: Bloodborne (PRESET AVAILABLE + PATCH NEEDED) and Doom Eternal
	 * (PRESET AVAILABLE + PATCH DISABLED) on the first page, Ghost of Tsushima
	 * (PRESET APPLIED + PATCH ENABLED) next to them, Tekken 7 alone with the
	 * preset tag on the second page - every look, and both tags on one card */
	mark_preset(g_list, N_TITLES, "TEST00012", 1);
	mark_patch(g_list, N_TITLES, "TEST00012", 1);
	mark_preset(g_list, N_TITLES, "TEST00018", 1);
	mark_patch(g_list, N_TITLES, "TEST00018", 2);
	mark_preset(g_list, N_TITLES, "TEST00002", 2);
	mark_patch(g_list, N_TITLES, "TEST00002", 3);
	mark_preset(g_list, N_TITLES, "TEST00016", 1);

	snprintf(msg, sizeof(msg), tr(STR_MSG_CAP_SAVED), g_list[0].tid, ui_cap_label(60));
	ui_draw((uint8_t *)g_fb, g_list, N_TITLES, 0, &env, msg);
	write_ppm("logs/preview1.ppm");

	ui_draw((uint8_t *)g_fb, g_list, N_TITLES, 13, &env, "");
	write_ppm("logs/preview2.ppm");

	env.has_edid = 0;
	env.prx = 0;
	env.goldhen = 0;
	ui_draw((uint8_t *)g_fb, g_list, 0, 0, &env, "");
	write_ppm("logs/preview3.ppm");

	/* the ceiling itself: a full list, the last page of it, and the message
	 * main.c puts up when store_load() had to leave titles out */
	env.has_edid = 1;
	env.prx = 1;
	env.goldhen = 0x11000000u;
	make_full();
	snprintf(msg, sizeof(msg), tr(STR_MSG_LIST_FULL), STORE_MAX_TITLES, 100);
	ui_draw((uint8_t *)g_fb, g_full, STORE_MAX_TITLES, STORE_MAX_TITLES - 1, &env, msg);
	write_ppm("logs/preview4.ppm");

	/* the update prompt (main.c's startup check): the offer, the progress
	 * panel of a download, and the result panel (outcome, what to do next,
	 * X continue / O exit), with the header's yellow UPDATE chip on all three.
	 * Every word of them comes from the table, so --lang draws them all. */
	snprintf(env.upd, sizeof(env.upd), UPD_VER);
	ui_draw_update((uint8_t *)g_fb, &env, UPD_VER, UI_UPD_OFFER, 0, "", NULL);
	write_ppm("logs/preview5.ppm");
	snprintf(msg, sizeof(msg), tr(STR_DL_COUNT), tr(STR_DL_APP), 4096L, 6464L);
	ui_draw_update((uint8_t *)g_fb, &env, UPD_VER, UI_UPD_BUSY, 37, msg, NULL);
	write_ppm("logs/preview6.ppm");
	ui_draw_update((uint8_t *)g_fb, &env, UPD_VER, UI_UPD_RESULT, 0,
	               tr(STR_RES_DONE), tr(STR_RES_DONE_NOTE));
	write_ppm("logs/preview7.ppm");
	env.upd[0] = 0;

	/* the GoldHEN patch prompt (main.c's patch_flow): ui_draw_prompt() is the
	 * same glass panel as the update prompt, with the patch named on its own
	 * line and the two answers the flow gives - the patch is on the console
	 * but off, the patch has to come from the repo first, and the busy panel
	 * of the download (no buttons, the same frame the fetch runs in). */
	snprintf(msg, sizeof(msg), tr(STR_PATCH_LINE_NAME), "Unlock FPS");
	ui_draw_prompt((uint8_t *)g_fb, &env, tr(STR_PATCH_TITLE), msg,
	               tr(STR_PATCH_LINE_OFF), tr(STR_PATCH_YES_ON), tr(STR_PATCH_NOT_NOW));
	write_ppm("logs/preview8.ppm");
	ui_draw_prompt((uint8_t *)g_fb, &env, tr(STR_PATCH_TITLE), msg,
	               tr(STR_PATCH_LINE_DL), tr(STR_PATCH_YES_DL), tr(STR_PATCH_NOT_NOW));
	write_ppm("logs/preview9.ppm");
	ui_draw_prompt((uint8_t *)g_fb, &env, tr(STR_PATCH_TITLE), msg,
	               tr(STR_PATCH_BUSY), NULL, NULL);
	write_ppm("logs/preview10.ppm");

	return 0;
}
