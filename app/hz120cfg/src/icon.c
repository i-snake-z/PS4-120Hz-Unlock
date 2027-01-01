#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <orbis/libkernel.h>    /* sceKernelGetProcessTime: decode timing */

/* stb_image, PNG only, from memory, no HDR/LINEAR (the toolchain has no libm).
 * The implementation lives here: it is the only translation unit that needs it. */
#define STBI_ONLY_PNG
#define STBI_NO_STDIO
#define STBI_NO_LINEAR
#define STBI_ASSERT(x) ((void)0)
#define STB_IMAGE_IMPLEMENTATION
#include <stb/stb_image.h>

#include "icon.h"
#include "log.h"

#define ICON_SLOTS    12                          /* one page: 12 * 72 KiB   */
#define ICON_FILE_MAX (4 * 1024 * 1024)           /* icon0.png sanity limit  */
#define ICON_SRC_MAX  1024                        /* bigger: not a tile icon */

#if ICON_SLOTS != LAY_PAGE
#error "ICON_SLOTS must hold exactly one page of tiles (LAY_PAGE, config.h)"
#endif

typedef struct {
	char      tid[10];
	uint32_t *px;          /* NULL = looked up, nothing to draw */
	uint32_t  used;        /* LRU stamp                         */
} IconSlot;

static IconSlot g_slot[ICON_SLOTS];
static uint32_t g_clock;

static IconSlot *slot_find(const char *tid)
{
	int i;

	for (i = 0; i < ICON_SLOTS; i++) {
		if (g_slot[i].tid[0] != 0 && strcmp(g_slot[i].tid, tid) == 0)
			return &g_slot[i];
	}
	return NULL;
}

/* A free slot, else the least recently drawn one. */
static IconSlot *slot_take(void)
{
	IconSlot *victim = &g_slot[0];
	int       i;

	for (i = 0; i < ICON_SLOTS; i++) {
		if (g_slot[i].tid[0] == 0)
			return &g_slot[i];
		if (g_slot[i].used < victim->used)
			victim = &g_slot[i];
	}
	free(victim->px);
	memset(victim, 0, sizeof(*victim));
	return victim;
}

void icon_reset(void)
{
	int i;

	for (i = 0; i < ICON_SLOTS; i++) {
		free(g_slot[i].px);
		memset(&g_slot[i], 0, sizeof(g_slot[i]));
	}
	g_clock = 0;
}

static uint8_t *file_slurp(const char *path, long *len)
{
	FILE   *f = fopen(path, "rb");
	long    n;
	uint8_t *buf;
	size_t  got;

	if (f == NULL)
		return NULL;
	if (fseek(f, 0, SEEK_END) != 0) {
		fclose(f);
		return NULL;
	}
	n = ftell(f);
	if (n <= 0 || n > ICON_FILE_MAX || fseek(f, 0, SEEK_SET) != 0) {
		fclose(f);
		return NULL;
	}
	buf = (uint8_t *)malloc((size_t)n);
	if (buf == NULL) {
		LOGE("icon read: no memory for %ld bytes (%s)", n, path);
		fclose(f);
		return NULL;
	}
	got = fread(buf, 1, (size_t)n, f);
	fclose(f);
	if (got != (size_t)n) {
		free(buf);
		return NULL;
	}
	*len = n;
	return buf;
}

/* One averaged source pixel, alpha blended over the tile background. */
static uint32_t pixel_over(uint32_t bg, unsigned r, unsigned g, unsigned b, unsigned a)
{
	unsigned br = (bg >> 16) & 0xFFu, bgc = (bg >> 8) & 0xFFu, bb = bg & 0xFFu;
	unsigned rr = (r * a + br * (255u - a)) / 255u;
	unsigned gg = (g * a + bgc * (255u - a)) / 255u;
	unsigned bl = (b * a + bb * (255u - a)) / 255u;

	return 0xFF000000u | (rr << 16) | (gg << 8) | bl;
}

/* Box filter: each destination pixel averages the source pixels it covers and
 * is blended over `bg`. Writes the ow x oh rectangle at (ox, oy) of dw-wide dst. */
static void box_scale(uint32_t *dst, int dw, const uint8_t *src, int sw, int sh,
                      int ox, int oy, int ow, int oh, uint32_t bg)
{
	int x, y;

	for (y = 0; y < oh; y++) {
		int      sy0 = (int)((long)y * sh / oh), sy1 = (int)((long)(y + 1) * sh / oh);
		uint32_t *out = dst + (size_t)(oy + y) * dw + ox;
		int      sy;

		if (sy1 <= sy0)
			sy1 = sy0 + 1;
		for (x = 0; x < ow; x++) {
			int      sx0 = (int)((long)x * sw / ow), sx1 = (int)((long)(x + 1) * sw / ow);
			unsigned sr = 0, sg = 0, sb = 0, sa = 0, cnt = 0;
			int      sx;

			if (sx1 <= sx0)
				sx1 = sx0 + 1;
			for (sy = sy0; sy < sy1 && sy < sh; sy++) {
				const uint8_t *p = src + ((size_t)sy * sw + sx0) * 4u;

				for (sx = sx0; sx < sx1 && sx < sw; sx++, p += 4) {
					sr += p[0];
					sg += p[1];
					sb += p[2];
					sa += p[3];
					cnt++;
				}
			}
			if (cnt != 0)
				out[x] = pixel_over(bg, sr / cnt, sg / cnt, sb / cnt, sa / cnt);
		}
	}
}

/* Decode one icon0.png into an ICON_PX square, or NULL. Each candidate path is
 * tried in turn; a file that exists but does not decode ends the search. */
static uint32_t *icon_decode(const char *tid)
{
	static const char *const k_paths[] = {
		APPMETA_DIR "/%s/icon0.png",        /* what the launcher shows     */
		APPMETA_PRIV "/%s/icon0.png",
		APPMETA_EXT "/%s/icon0.png",        /* the same, extended storage  */
		APPMETA_PRIV_EXT "/%s/icon0.png",
		APPMETA_EXT0 "/%s/icon0.png",       /* the drive itself            */
		APPMETA_EXT1 "/%s/icon0.png",
		APP_DIR "/%s/sce_sys/icon0.png",    /* the installed package copy  */
		APP_DIR_EXT0 "/%s/sce_sys/icon0.png",
		APP_DIR_EXT1 "/%s/sce_sys/icon0.png",
	};
	char   path[160];
	size_t k;

	for (k = 0; k < sizeof(k_paths) / sizeof(k_paths[0]); k++) {
		uint8_t       *file;
		unsigned char *rgba;
		uint32_t      *tile;
		const char    *why;
		long           len = 0;
		int            w = 0, h = 0, comp = 0, sw = 0, sh = 0, sc = 0, ow, oh;
		uint64_t       t0;
		size_t         i;

		snprintf(path, sizeof(path), k_paths[k], tid);
		file = file_slurp(path, &len);
		if (file == NULL)
			continue;
		t0 = sceKernelGetProcessTime();
		if (!stbi_info_from_memory(file, (int)len, &w, &h, &comp) ||
		    w <= 0 || h <= 0 || w > ICON_SRC_MAX || h > ICON_SRC_MAX) {
			LOGE("icon %s: %s unusable (%dx%d)", tid, path, w, h);
			free(file);
			return NULL;
		}
		rgba = stbi_load_from_memory(file, (int)len, &sw, &sh, &sc, 4);
		free(file);
		if (rgba == NULL) {
			why = stbi_failure_reason();
			LOGE("icon %s: %s: %s", tid, path, why != NULL ? why : "decode failed");
			return NULL;
		}
		tile = (uint32_t *)malloc((size_t)ICON_PX * ICON_PX * sizeof(uint32_t));
		if (tile == NULL) {
			stbi_image_free(rgba);
			LOGE("icon %s: no memory for a %dx%d tile", tid, ICON_PX, ICON_PX);
			return NULL;
		}
		for (i = 0; i < (size_t)ICON_PX * ICON_PX; i++)
			tile[i] = COL_ICON_BG;
		if (sw >= sh) {
			ow = ICON_PX;
			oh = (int)((long)sh * ICON_PX / sw);
		} else {
			oh = ICON_PX;
			ow = (int)((long)sw * ICON_PX / sh);
		}
		if (ow < 1)
			ow = 1;
		if (oh < 1)
			oh = 1;
		box_scale(tile, ICON_PX, rgba, sw, sh, (ICON_PX - ow) / 2, (ICON_PX - oh) / 2,
		          ow, oh, COL_ICON_BG);
		stbi_image_free(rgba);
		LOGI("icon %s: %dx%d from %s, %u ms", tid, sw, sh, path,
		     (unsigned)((sceKernelGetProcessTime() - t0) / 1000));
		return tile;
	}
	return NULL;
}

const uint32_t *icon_get(const char *tid)
{
	IconSlot *s = slot_find(tid);

	if (s == NULL)
		return NULL;
	s->used = ++g_clock;
	return s->px;
}

int icon_prefetch(const Title *list, int first, int last, int budget)
{
	int      done = 0, missing = 0, i;
	uint64_t t0;

	if (list == NULL || first < 0 || last < first)
		return 0;
	if (budget <= 0)
		budget = 1;
	t0 = sceKernelGetProcessTime();
	for (i = first; i <= last && done + missing < budget; i++) {
		const Title *t = &list[i];
		IconSlot    *s;

		if (slot_find(t->tid) != NULL)
			continue;                       /* decoded, or known without icon */
		s = slot_take();
		memset(s, 0, sizeof(*s));
		memcpy(s->tid, t->tid, sizeof(s->tid));
		s->tid[sizeof(s->tid) - 1] = 0;
		s->used = ++g_clock;
		s->px = icon_decode(t->tid);
		if (s->px != NULL)
			done++;
		else
			missing++;
	}
	if (done + missing > 0) {
		LOGI("icons %d..%d: %d decoded, %d without icon, %u ms", first, last, done,
		     missing, (unsigned)((sceKernelGetProcessTime() - t0) / 1000));
	}
	return done;
}
