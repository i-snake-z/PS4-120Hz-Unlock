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
#include "ui.h"

#define N_TITLES 27

static Title g_list[N_TITLES] = {
	{ "APOL00004", "Apollo Save Tool", 1, 40, 0x71CC4D27u, 1, 1 },
	{ "BLUR00001", "JkFlow", 0, 0, 0, 0, 0 },
	{ "CHTM00777", "PS4 Cheats Manager", 1, 60, 0x12345678u, 1, 1 },
	{ "CONT00002", "CONTON Mod Manager", 0, 0, 0, 0, 0 },
	{ "CUSA00960", "PlayStation Vue", 1, 0, 0, 1, 1 },
	{ "CUSA01765", "[PROTOTYPE2]", 0, 0, 0, 0, 0 },
	{ "CUSA02290", "Call of Duty: Black Ops III", 1, 30, 0x71CC4D27u, 1, 1 },
	{ "CUSA02947", "Helldivers: Super-Earth Ultimate Edition", 0, 120, 0, 0, 0 },
	{ "CUSA03291", "Dead Island - Definitive Edition", 1, 24, 0x71CC4D27u, 1, 1 },
	{ "TEST00001", "The Last of Us Part II Remastered", 0, 0, 0, 0, 0 },
	{ "TEST00002", "Ghost of Tsushima Director's Cut", 1, 0, 0x71CC4D27u, 1, 1 },
	{ "TEST00003", "Shadow of the Colossus", 0, 60, 0, 0, 0 },
	{ "TEST00004", "Uncharted 4: A Thief's End", 1, 40, 0x71CC4D27u, 1, 1 },
	{ "TEST00005", "Ratchet and Clank", 0, 0, 0, 0, 0 },
	{ "TEST00006", "Gran Turismo Sport", 1, 120, 0xDEADBEEFu, 1, 1 },
	{ "TEST00007", "Persona 5 Royal", 0, 0, 0, 0, 0 },
	{ "TEST00008", "Final Fantasy VII Remake", 1, 0, 0x71CC4D27u, 1, 1 },
	{ "TEST00009", "Horizon Zero Dawn Complete Edition", 0, 30, 0, 0, 0 },
	{ "TEST00010", "God of War", 1, 0, 0x71CC4D27u, 1, 1 },
	{ "TEST00011", "Spider-Man Remastered", 0, 0, 0, 0, 0 },
	{ "TEST00012", "Bloodborne", 1, 24, 0x71CC4D27u, 1, 1 },
	{ "TEST00013", "Sekiro: Shadows Die Twice", 0, 0, 0, 0, 0 },
	{ "TEST00014", "Nioh 2 Complete Edition", 1, 0, 0, 1, 1 },
	{ "TEST00015", "Street Fighter V Champion Edition", 0, 0, 0, 0, 0 },
	{ "TEST00016", "Tekken 7", 1, 60, 0x71CC4D27u, 1, 1 },
	{ "TEST00017", "Resident Evil 2", 0, 0, 0, 0, 0 },
	{ "TEST00018", "Doom Eternal", 1, 0, 0x71CC4D27u, 1, 1 },
};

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

	env.edid = 0x71CC4D27u;
	env.has_edid = 1;
	env.w = 1920;
	env.h = 1080;
	env.hz = 120;
	env.prx = 1;
	env.goldhen = 0x11000000u;

	load_icons();

	snprintf(msg, sizeof(msg), "%s: CAP AT 40 ON - SAVED", g_list[0].tid);
	ui_draw((uint8_t *)g_fb, g_list, N_TITLES, 0, &env, msg);
	write_ppm("logs/preview1.ppm");

	ui_draw((uint8_t *)g_fb, g_list, N_TITLES, 13, &env, "");
	write_ppm("logs/preview2.ppm");

	env.has_edid = 0;
	env.prx = 0;
	env.goldhen = 0;
	snprintf(msg, sizeof(msg), "NO TITLES FOUND");
	ui_draw((uint8_t *)g_fb, g_list, 0, 0, &env, "");
	write_ppm("logs/preview3.ppm");

	return 0;
}
