#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include <orbis/Pad.h>
#include <orbis/SystemService.h>
#include <orbis/UserService.h>
#include <orbis/VideoOut.h>
#include <orbis/libkernel.h>

#include "avs.h"      /* common/: EDID fingerprint (avs_edid_crc) */
#include "config.h"
#include "goldhen.h"
#include "icon.h"
#include "log.h"
#include "store.h"
#include "ui.h"

/* libSceAvSetting is linked (-lSceAvSetting); the toolchain header declares its
 * entries as void f(), so the shapes used here are spelled out. */
extern int32_t sceAvSettingInit(void);
extern int32_t sceAvSettingGetHdmiRawEdid(uint8_t *edid /* 0x210 bytes */);

/* ----------------------------------------------------------------- video --- */

static uint8_t *g_fb[FB_COUNT];
static int32_t  g_vout = -1;

typedef struct {
	int32_t     type;
	size_t      align;
	const char *label;
} AllocCand;

static const AllocCand g_cand[] = {
	{ DMEM_TYPE, DMEM_ALIGN, "pool t3 align2M"  },
	{ DMEM_TYPE, 0x10000,    "pool t3 align64K" },
	{ 0,         0x10000,    "pool t0 align64K" },
	{ 0xA,       0x10000,    "pool tA align64K" },
};
#define NUM_CAND ((int)(sizeof(g_cand) / sizeof(g_cand[0])))

static int alloc_framebuffers(void)
{
	void *base = NULL;

	for (int c = 0; c < NUM_CAND; c++) {
		for (int i = 0; i < FB_COUNT; i++) {
			off_t   phys = 0;
			void   *addr = NULL;
			int32_t r = sceKernelAllocateDirectMemory(0,
			    (off_t)sceKernelGetDirectMemorySize(), FB_ALLOC,
			    g_cand[c].align, g_cand[c].type, &phys);

			if (r != 0)
				break;
			r = sceKernelMapDirectMemory(&addr, FB_ALLOC, PROT_CPU_RW_GPU_RW, 0,
			                             phys, g_cand[c].align);
			if (r != 0) {
				sceKernelReleaseDirectMemory(phys, FB_ALLOC);
				break;
			}
			g_fb[i] = (uint8_t *)addr;
			memset(g_fb[i], 0, FB_ALLOC);
		}
		if (g_fb[FB_COUNT - 1] != NULL) {
			LOGI("framebuffers from direct memory: %s", g_cand[c].label);
			return 0;
		}
		for (int i = 0; i < FB_COUNT; i++) {
			if (g_fb[i] != NULL) {
				(void)sceKernelMunmap(g_fb[i], FB_ALLOC);
				g_fb[i] = NULL;
			}
		}
	}

	/* fallback: plain flexible memory, when the direct-memory pool is gone */
	if (sceKernelMapNamedFlexibleMemory(&base, FB_ALLOC * FB_COUNT, PROT_CPU_RW_GPU_RW, 0,
	                                    "hz120cfg-fb") != 0 || base == NULL) {
		LOGE("no memory for the framebuffers");
		return -1;
	}
	for (int i = 0; i < FB_COUNT; i++) {
		g_fb[i] = (uint8_t *)base + (size_t)i * FB_ALLOC;
		memset(g_fb[i], 0, FB_ALLOC);
	}
	LOGI("framebuffers from flexible memory");
	return 0;
}

static int video_init(void)
{
	OrbisVideoOutBufferAttribute attr;
	int32_t                      r;

	g_vout = sceVideoOutOpen(ORBIS_VIDEO_USER_MAIN, ORBIS_VIDEO_OUT_BUS_MAIN, 0, NULL);
	if (g_vout < 0) {
		LOGE("sceVideoOutOpen = 0x%08X", g_vout);
		return -1;
	}
	if (alloc_framebuffers() != 0)
		return -1;

	/* the pitch argument is a pixel pitch, not a byte pitch */
	memset(&attr, 0, sizeof(attr));
	sceVideoOutSetBufferAttribute(&attr, FB_PIXEL_FORMAT,
	                              ORBIS_VIDEO_OUT_TILING_MODE_LINEAR,
	                              ORBIS_VIDEO_OUT_ASPECT_RATIO_16_9, FB_WIDTH, FB_HEIGHT,
	                              FB_WIDTH);
	r = sceVideoOutRegisterBuffers(g_vout, 0, (void **)g_fb, FB_COUNT, &attr);
	if (r != 0) {
		LOGE("sceVideoOutRegisterBuffers = 0x%08X (format 0x%08X)", r,
		     (unsigned)FB_PIXEL_FORMAT);
		return -1;
	}
	LOGI("video out %d: %d buffers %ux%u format 0x%08X", g_vout, FB_COUNT,
	     (unsigned)FB_WIDTH, (unsigned)FB_HEIGHT, (unsigned)FB_PIXEL_FORMAT);
	return 0;
}

/* ------------------------------------------------------------------ env --- */

static int read_edid(uint8_t *edid, int gh)
{
	if (sceAvSettingGetHdmiRawEdid(edid) == 0)
		return 1;
	if (gh) {
		struct jailbreak_backup jb;

		if (gh_jailbreak(&jb)) {
			int ok = sceAvSettingGetHdmiRawEdid(edid) == 0;

			gh_unjailbreak(&jb);
			return ok;
		}
	}
	return 0;
}

static void env_init(Env *e)
{
	uint8_t                     edid[0x210];
	OrbisVideoOutResolutionStatus res;
	int32_t                     r;

	memset(e, 0, sizeof(*e));
	e->goldhen = gh_version();
	r = sceAvSettingInit();
	LOGI("goldhen=0x%08x%s sceAvSettingInit=0x%08X", e->goldhen,
	     e->goldhen == GH_VERSION_UNKNOWN ? " (cmd 0 silent, credential door ok)" : "", r);

	memset(edid, 0, sizeof(edid));
	e->has_edid = read_edid(edid, e->goldhen != 0);
	if (e->has_edid) {
		e->edid = avs_edid_crc(edid, sizeof(edid));
		LOGI("edid crc=0x%08x mfg=%02x%02x", e->edid, edid[8], edid[9]);
	} else {
		LOGE("EDID not readable - trust= will not be written");
	}

	memset(&res, 0, sizeof(res));
	if (sceVideoOutGetResolutionStatus(g_vout, &res) == 0) {
		e->w = res.width;
		e->h = res.height;
		e->hz = res.refreshRate;               /* ordinal: 3 = 59.94, 13 = 119.88 */
		LOGI("mode %ux%u refresh ordinal %u -> %d Hz", e->w, e->h, (unsigned)res.refreshRate,
		     avs_hz_from_code(res.refreshRate));
		e->hz = (uint32_t)avs_hz_from_code(res.refreshRate);
	}
	e->prx = store_prx_present();
	LOGI("prx on console: %d", e->prx);
}

/* ------------------------------------------------------------------ pad --- */

static int32_t g_pad = -1;

static void pad_open(void)
{
	int32_t      user = -1;
	int32_t      r0, r1, r2, r3;
	OrbisPadData pd;

	r0 = sceUserServiceInitialize(NULL);           /* required before GetInitialUser */
	r1 = sceUserServiceGetInitialUser(&user);
	if (r1 != 0)
		user = 0x10000000;                     /* fallback: the first PS4 user id */
	r2 = scePadInit();                             /* required before scePadOpen */
	g_pad = scePadOpen(user, 0, 0, NULL);
	memset(&pd, 0, sizeof(pd));
	r3 = -1;
	if (g_pad >= 0)
		r3 = scePadReadState(g_pad, &pd);
	LOGI("user service init=0x%08X user=0x%08X (uid %d) pad init=0x%08X handle=%d "
	     "read=0x%08X buttons=0x%08X",
	     r0, r1, user, r2, g_pad, r3, pd.buttons);
}

/* The files this app needs are not all reachable with an app's own rights
 * (measured: /user/appmeta is 0700 root, an app cannot list it). goldhen's
 * syscall 500 gives a short window of SceShellCore credentials, the same way
 * the plugin wraps its libSceAvSetting calls. */
static int apply_title(const Title *t)
{
	struct jailbreak_backup jb;
	int                     had = gh_jailbreak(&jb);
	int                     r = store_apply(t, 0);

	if (had)
		gh_unjailbreak(&jb);
	return r;
}

/* ------------------------------------------------------------------- ui --- */

/* The page of LAY_PAGE cards around `sel` is decoded once per page, inside the
 * credential window: /user/appmeta is root-only, and decoding a PNG while
 * drawing would make every frame crawl. icon.c keeps the tiles afterwards. */
static void prefetch_page(const Title *list, int n, int sel, int *loaded)
{
	struct jailbreak_backup jb;
	int                     page, first, last, had;

	if (n <= 0)
		return;
	page = sel / LAY_PAGE;
	if (page == *loaded)
		return;
	first = page * LAY_PAGE;
	last = first + LAY_PAGE - 1;
	if (last > n - 1)
		last = n - 1;
	had = gh_jailbreak(&jb);
	(void)icon_prefetch(list, first, last, LAY_PAGE);
	if (had)
		gh_unjailbreak(&jb);
	*loaded = page;
}

/* ----------------------------------------------------------------- main --- */

int main(void)
{
	static Title list[STORE_MAX_TITLES];
	Env          env;
	char         msg[96];
	int          n, sel = 0, index = 0, dirty = 1, loaded = -1, dropped = 0;
	uint32_t     prev = 0;
	int64_t      flip_arg = 1;

	msg[0] = 0;
	LOGI("%s %s starting", APP_NAME, APP_VERSION);

	if (video_init() != 0)
		goto done;
	pad_open();
	env_init(&env);

	{
		struct jailbreak_backup jb;
		int                     had = gh_jailbreak(&jb);

		LOGI("credential window: %d", had);
		n = store_load(list, STORE_MAX_TITLES, &dropped);
		env.prx = store_prx_present();
		if (had)
			gh_unjailbreak(&jb);
	}
	LOGI("titles: %d, prx: %d", n, env.prx);
	if (n < 0) {
		snprintf(msg, sizeof(msg), "CANNOT LIST TITLES");
		n = 0;
	} else if (dropped > 0) {
		/* store_load() only counts titles into `dropped` when they did not
		 * fit: say so, instead of letting the grid look like the whole
		 * library (it is the one way a game can be installed and not here) */
		snprintf(msg, sizeof(msg), "LIST FULL: %d TITLES, %d LEFT OUT", n, dropped);
	}
	/* the app offers five caps (off / 30 / 40 / 60 / 120): an ini written by
	 * hand or by an older build may hold any 20..120 - snap it to the nearest
	 * offered value, so the card shows what a press of L1 / R1 steps from */
	for (int i = 0; i < n; i++)
		list[i].cap = ui_cap_cycle[ui_cap_index(list[i].cap)];
	prefetch_page(list, n, sel, &loaded);

	for (;;) {
		OrbisPadData pd;
		uint32_t     b = 0, press;

		for (;;) {
			memset(&pd, 0, sizeof(pd));
			if (g_pad >= 0 && scePadReadState(g_pad, &pd) == 0)
				b = pd.buttons;
			press = b & ~prev;
			prev = b;
			if (press != 0)
				break;
			if (dirty)
				break;
			sceKernelUsleep(8000);          /* idle: no redraw, no spin */
		}

		if (press & ORBIS_PAD_BUTTON_CIRCLE)
			break;

		if (n > 0) {
			Title *t;
			int    moved = 0;

			/* cursor: one card left/right, one row up/down, clamped */
			if ((press & ORBIS_PAD_BUTTON_LEFT) && sel > 0) {
				sel--;
				moved = 1;
			}
			if ((press & ORBIS_PAD_BUTTON_RIGHT) && sel + 1 < n) {
				sel++;
				moved = 1;
			}
			if ((press & ORBIS_PAD_BUTTON_UP) && sel >= LAY_COLS) {
				sel -= LAY_COLS;
				moved = 1;
			}
			if ((press & ORBIS_PAD_BUTTON_DOWN) && sel + LAY_COLS < n) {
				sel += LAY_COLS;
				moved = 1;
			}
			if (moved)
				dirty = 1;
			t = &list[sel];

			if (press & ORBIS_PAD_BUTTON_CROSS) {
				int      was_hz120 = t->hz120;
				uint32_t was_trust = t->trust;

				t->hz120 = t->hz120 ? 0 : 1;
				if (t->hz120)
					t->trust = env.has_edid ? env.edid : 0;
				if (apply_title(t) == 0) {
					if (t->hz120 && t->trust == 0)
						snprintf(msg, sizeof(msg),
						         "%s ON - TV UNKNOWN, 15 S COUNTDOWN APPLIES",
						         t->tid);
					else
						snprintf(msg, sizeof(msg),
						         "%s: 120 HZ %s, %s - SAVED", t->tid,
						         t->hz120 ? "ON" : "OFF",
						         ui_cap_label(t->cap));
				} else {
					/* nothing reached the disk - the card must not show a
					 * state that a reboot would not bring back */
					t->hz120 = was_hz120;
					t->trust = was_trust;
					snprintf(msg, sizeof(msg), "WRITE FAILED FOR %s", t->tid);
				}
				dirty = 1;
			}
			if (press & (ORBIS_PAD_BUTTON_L1 | ORBIS_PAD_BUTTON_R1)) {
				/* R1 steps the cap up (off, 30, 40, 60, 120, off), L1 down.
				 * Both pressed in the same poll: R1 wins. */
				int was_cap = t->cap;

				t->cap = (press & ORBIS_PAD_BUTTON_R1) ? ui_cap_next(t->cap)
				                                       : ui_cap_prev(t->cap);
				if (apply_title(t) == 0)
					snprintf(msg, sizeof(msg), "%s: %s - SAVED",
					         t->tid, ui_cap_label(t->cap));
				else {
					t->cap = was_cap;
					snprintf(msg, sizeof(msg), "WRITE FAILED FOR %s", t->tid);
				}
				dirty = 1;
			}
		}

		prefetch_page(list, n, sel, &loaded);   /* no-op unless the page changed */

		if (dirty) {
			ui_draw(g_fb[index], list, n, sel, &env, msg);
			(void)sceVideoOutSubmitFlip(g_vout, index, ORBIS_VIDEO_OUT_FLIP_VSYNC,
			                            flip_arg++);
			index = (index + 1) % FB_COUNT;
			dirty = 0;
		}
		sceVideoOutWaitVblank();
	}

done:
	if (g_pad >= 0)
		scePadClose(g_pad);
	if (g_vout >= 0)
		sceVideoOutClose(g_vout);
	sceSystemServiceLoadExec("exit", NULL);
	return 0;
}
