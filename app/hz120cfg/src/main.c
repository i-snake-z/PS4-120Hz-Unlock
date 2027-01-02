#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include <orbis/Pad.h>
#include <orbis/SystemService.h>
#include <orbis/UserService.h>
#include <orbis/VideoOut.h>
#include <orbis/libkernel.h>

#include "avs.h"      /* common/: EDID fingerprint (avs_edid_crc) */
#include "config.h"
#include "goldhen.h"
#include "goldpatch.h"
#include "icon.h"
#include "lang.h"
#include "log.h"
#include "net.h"
#include "remote.h"
#include "store.h"
#include "ui.h"

/*
 * libSceAvSetting is not linked: the two entries this app asks of it are looked
 * up with sceKernelDlsym() and called through pointers of their own (av_resolve
 * below), so nothing in the executable's import table depends on that library.
 * The shapes come from common/avs.h - the same ones the plugin uses.
 *
 * Why: an import that resolves to nothing kills the app at its first call
 * (measured on FW 11.00 with SceAppInstUtil, docs/remote.md), and the EDID is
 * the one thing this app asks AvSetting for that it can live without - no EDID
 * means TV UNKNOWN and no trust= line, and the plugin's own 15 s countdown
 * still covers the mode. A firmware whose AvSetting does not answer for those
 * imports (an 11.52 console reported CE-34878-0 the moment the app opened,
 * which is what an unresolved import looks like) now loses the TV chip, not the
 * app.
 */
static avs_init_fn     g_av_init;
static avs_get_edid_fn g_av_edid;

/* The handle of the loaded module that `probe` is exported by, or -1. */
static int av_module(const char *probe)
{
	OrbisKernelModule handles[256];
	size_t            count = 0, i;
	void             *fn;

	if (sceKernelGetModuleList(handles, 256, &count) != 0)
		return -1;
	if (count > 256)
		count = 256;
	for (i = 0; i < count; i++) {
		if (sceKernelDlsym((int32_t)handles[i], probe, &fn) == 0 && fn != NULL)
			return (int)handles[i];
	}
	return -1;
}

/* Look the two entries up, once. When nothing loaded exports them the module is
 * opened by name - the call the plugin makes (plugin/main.c, mod_open), without
 * its sandbox word: an app is not sandboxed out of /system/common/lib. */
static void av_resolve(void)
{
	static const char *const k_mod[] = {
		"libSceAvSetting.sprx", "/system/common/lib/libSceAvSetting.sprx"
	};
	static int done;
	int32_t    h;
	void      *fn;
	size_t     i;

	if (done)
		return;
	done = 1;
	h = (int32_t)av_module("sceAvSettingInit");
	for (i = 0; h < 0 && i < sizeof(k_mod) / sizeof(k_mod[0]); i++) {
		uint32_t r = sceKernelLoadStartModule(k_mod[i], 0, NULL, 0, NULL, NULL);

		if ((int32_t)r > 0)
			h = (int32_t)r;
	}
	if (h >= 0) {
		if (sceKernelDlsym(h, "sceAvSettingInit", &fn) == 0 && fn != NULL)
			g_av_init = (avs_init_fn)fn;
		if (sceKernelDlsym(h, "sceAvSettingGetHdmiRawEdid", &fn) == 0 && fn != NULL)
			g_av_edid = (avs_get_edid_fn)fn;
	}
	LOGI("avsetting: module %d, init %d, edid %d", h, g_av_init != NULL,
	     g_av_edid != NULL);
}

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
	if (g_av_edid == NULL)
		return 0;
	if (g_av_edid(edid) == 0)
		return 1;
	if (gh) {
		struct jailbreak_backup jb;

		if (gh_jailbreak(&jb)) {
			int ok = g_av_edid(edid) == 0;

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
	av_resolve();
	r = g_av_init != NULL ? g_av_init() : (int32_t)-1;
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

/* ---------------------------------------------------------------- repo --- */

/* What the network part needs from main(): where to draw and how to flip. */
typedef struct {
	uint8_t *const *fb;       /* the flip ring (g_fb)                       */
	const Env      *env;
	const char     *ver;      /* the version build/latest.txt named         */
	int            *index;    /* ring position - main.c's                   */
	int64_t        *flip;     /* flip argument - main.c's                   */
	const char     *what;     /* "DOWNLOADING PLUGIN" / "DOWNLOADING APP"   */
} Upd;

/* One frame of the update panel in its busy state: `line` under the bar, the
 * bar at `pct` per cent. */
static void upd_show(Upd *u, int pct, const char *line)
{
	ui_draw_update(u->fb[*u->index], u->env, u->ver, UI_UPD_BUSY, pct, line, NULL);
	(void)sceVideoOutSubmitFlip(g_vout, *u->index, ORBIS_VIDEO_OUT_FLIP_VSYNC, (*u->flip)++);
	*u->index = (*u->index + 1) % FB_COUNT;
}

/* net_progress_fn of the two downloads: the panel with the bar and the byte
 * count, redrawn once per 64 KB block. */
static void upd_progress(long got, long total, void *arg)
{
	Upd  *u = (Upd *)arg;
	char  line[64];
	int   pct = total > 0 ? (int)((got * 100) / total) : 0;

	snprintf(line, sizeof(line), tr(STR_DL_COUNT), u->what, got / 1024,
	         total > 0 ? total / 1024 : 0);
	upd_show(u, pct, line);
}

/* One button-press edge, blocking - the prompt screens have nothing else to
 * come back to main() with. A pad that never opened cannot answer, so O is
 * reported at once rather than waiting for ever. */
static uint32_t pad_press(uint32_t *prev)
{
	OrbisPadData pd;
	uint32_t     b, press;

	if (g_pad < 0)
		return ORBIS_PAD_BUTTON_CIRCLE;
	for (;;) {
		memset(&pd, 0, sizeof(pd));
		b = 0;
		if (scePadReadState(g_pad, &pd) == 0)
			b = pd.buttons;
		press = b & ~*prev;
		*prev = b;
		if (press != 0)
			return press;
		sceKernelUsleep(8000);
	}
}

/* What the card's PRESET tag says (store.h, Title.preset): 0 no preset in the
 * repo, 1 the repo has settings this card does not have yet, 2 the card
 * already is the recommendation - same hz120 and cap, and trust= for this TV
 * (no EDID to stamp: nothing a fetch could add either). Recomputed after
 * every change to the card, so the tag follows X, L1/R1 and Triangle. */
static void preset_mark(Title *t, const Env *env)
{
	int hz = 0, cap = 0;

	t->preset = 0;
	if (!remote_index_find(t->tid, &hz, &cap))
		return;
	t->preset = 1;
	if (t->hz120 == hz && t->cap == cap && (!env->has_edid || t->trust == env->edid))
		t->preset = 2;
}

/* ------------------------------------------------------- the GoldHEN patch --- */

/*
 * The second half of a preset (config.h, goldpatch.c): a few titles hold 120
 * Hz only with a GoldHEN patch in front of them, and games/<TID>/<TID>.ini names
 * which one with `patchname=`. The ini half is already written when this runs;
 * the patch is offered, never installed behind the user's back, and the panel
 * says which patch and what will be done before anything touches /data/GoldHEN.
 *
 * Which version the patch has to be for: `gamever=` of the preset when the ini
 * has one - the version the preset was measured on - else the installed APP_VER
 * the card read out of the title's param.sfo (store.c, Title.ver). A patch xml
 * carries one <Metadata> per version; only the entry the version matches (or
 * GoldHEN's own AppVer="mask") is switched on.
 */

/* Every call that touches /data/GoldHEN goes through the credential window the
 * way apply_title() does: the folder belongs to root. */
static int patch_probe(const char *tid, const char *name, const char *ver, GhPatch *gp)
{
	struct jailbreak_backup jb;
	int                     had = gh_jailbreak(&jb);
	int                     r = gh_patch_installed(tid, name, ver, gp);

	if (had)
		gh_unjailbreak(&jb);
	return r;
}

static int patch_scan(const char *tid, const char *name, const char *ver, GhPatch *gp)
{
	struct jailbreak_backup jb;
	int                     had = gh_jailbreak(&jb);
	int                     r = gh_patch_scan(gh_xml_buf(), tid, name, ver, gp);

	if (had)
		gh_unjailbreak(&jb);
	return r;
}

static int patch_save(const char *tid, const char *xml, int len)
{
	struct jailbreak_backup jb;
	int                     had = gh_jailbreak(&jb);
	int                     r = gh_patch_save_xml(tid, xml, len);

	if (had)
		gh_unjailbreak(&jb);
	return r;
}

static int patch_switch(const GhPatch *gp)
{
	struct jailbreak_backup jb;
	int                     had = gh_jailbreak(&jb);
	int                     r = gh_patch_activate(gp);

	if (had)
		gh_unjailbreak(&jb);
	return r;
}

/* What the card's PATCH tag says (store.h, Title.patch), read off the console
 * with the same lookup the patch panel runs: for every patch the preset names
 * (games/index.txt carries them, remote.c), the xml in /data/GoldHEN/patches
 * has to hold one for the preset's version - gamever= when the ini has one,
 * else the installed APP_VER - and its settings file has to say 1.
 *
 *   1 "PATCH NEEDED"    nothing on the console for this version yet
 *   2 "PATCH DISABLED"  the patch is there, off
 *   3 "PATCH ENABLED"   there and on
 *
 * Any patch missing means NEEDED, even when another of the preset's patches is
 * on: that is the state a Triangle press would still have something to do in.
 * Called for every title once the index is in, and again for the card after a
 * Triangle press - nothing else in the app touches /data/GoldHEN. */
static void patch_mark(Title *t)
{
	const RemotePreset *p = remote_index_entry(t->tid);
	const char         *ver;
	int                 i, off = 0;

	t->patch = 0;
	if (p == NULL || p->npatches == 0)
		return;
	ver = p->gamever[0] != 0 ? p->gamever : t->ver;
	t->patch = 3;
	for (i = 0; i < p->npatches; i++) {
		GhPatch gp;
		int     r = patch_probe(t->tid, p->patchname[i], ver, &gp);

		if (r != GH_OK) {          /* no xml, or no such patch for `ver` */
			LOGI("patch: %s: %s: not on the console (%d)", t->tid,
			     p->patchname[i], r);
			t->patch = 1;
			break;
		}
		if (!gp.on)
			off = 1;
	}
	if (t->patch == 3 && off)
		t->patch = 2;
	LOGI("patch: %s: %s", t->tid,
	     t->patch == 3 ? "enabled" : t->patch == 2 ? "disabled" : "needed");
}

/* One frame of the patch panel on the ring - the same flip the grid and the
 * update panel use, so the loop's `index` is never out of step. */
static void patch_show(Upd *u, const char *line, const char *line2, const char *yes,
                       const char *no)
{
	ui_draw_prompt(u->fb[*u->index], u->env, tr(STR_PATCH_TITLE), line, line2, yes, no);
	(void)sceVideoOutSubmitFlip(g_vout, *u->index, ORBIS_VIDEO_OUT_FLIP_VSYNC, (*u->flip)++);
	*u->index = (*u->index + 1) % FB_COUNT;
}

/* The panel until X or O: 1 = yes, 0 = no. O, or a pad that cannot answer. */
static int patch_ask(Upd *u, uint32_t *prev, const char *line, const char *line2,
                     const char *yes)
{
	for (;;) {
		uint32_t hit;

		patch_show(u, line, line2, yes, tr(STR_PATCH_NOT_NOW));
		hit = pad_press(prev);
		if (hit & ORBIS_PAD_BUTTON_CROSS)
			return 1;
		if (hit & ORBIS_PAD_BUTTON_CIRCLE)
			return 0;
	}
}

/* The patch half of a Triangle press, run after the ini is written. Writes
 * `msg` and returns 1 when it had something to say; returns 0 and leaves `msg`
 * (the preset's own line) alone when every patch the preset named is already in
 * place and switched on. The ini half stays written whatever happens here. */
static int patch_flow(const Title *t, const RemoteIni *ini, Upd *u, uint32_t *prev,
                      char *msg, int msgn)
{
	const char *ver = ini->gamever[0] != 0 ? ini->gamever : t->ver;
	char        what[REMOTE_PATCH_LEN + 24];
	int         i, len = 0, r;

	for (i = 0; i < ini->npatches; i++) {
		const char *name = ini->patchname[i];
		GhPatch     gp;
		int         dl;

		r = patch_probe(t->tid, name, ver, &gp);
		if (r == GH_OK && gp.on)
			continue;                 /* there and on: nothing to ask   */
		dl = r == GH_ERR_NOXML;           /* no xml for the title at all    */
		if (r != GH_OK && !dl) {
			/* the xml is there but has no such patch for this version -
			 * or is another title's: say so, change nothing */
			LOGE("patch: %s: %s: nothing matches (r=%d)", t->tid, name, r);
			snprintf(msg, msgn, tr(STR_MSG_PATCH_NO_MATCH), t->tid, name);
			return 1;
		}
		snprintf(what, sizeof(what), tr(STR_PATCH_LINE_NAME), name);
		if (!patch_ask(u, prev, what,
		               dl ? tr(STR_PATCH_LINE_DL) : tr(STR_PATCH_LINE_OFF),
		               dl ? tr(STR_PATCH_YES_DL) : tr(STR_PATCH_YES_ON))) {
			/* O: the console keeps the xml and the settings it had */
			snprintf(msg, msgn, tr(STR_MSG_PATCH_SKIPPED), t->tid, name);
			return 1;
		}
		if (dl) {
			/* the repo's copy of the patch file - the games/<TID>/<TID>.xml
			 * next to the preset's .ini - taken only now, after the yes */
			patch_show(u, what, tr(STR_PATCH_BUSY), NULL, NULL);
			r = remote_patch_fetch(t->tid, gh_xml_buf(), GH_XML_MAX, &len);
			if (r != NET_OK) {
				LOGE("patch: %s: xml fetch failed (%d)", t->tid, r);
				snprintf(msg, msgn, tr(STR_MSG_PATCH_DL_FAILED), t->tid);
				return 1;
			}
			/* the preset names the patch; the xml has to be able to
			 * deliver it for this very version before it is written */
			r = patch_scan(t->tid, name, ver, &gp);
			if (r != GH_OK) {
				LOGE("patch: %s: %s: repo xml has no match (r=%d)",
				     t->tid, name, r);
				snprintf(msg, msgn, tr(STR_MSG_PATCH_NO_MATCH), t->tid, name);
				return 1;
			}
			if (patch_save(t->tid, gh_xml_buf(), len) != GH_OK) {
				snprintf(msg, msgn, tr(STR_MSG_PATCH_WRITE_FAILED), t->tid);
				return 1;
			}
		}
		if (patch_switch(&gp) != GH_OK) {
			snprintf(msg, msgn, tr(STR_MSG_PATCH_WRITE_FAILED), t->tid);
			return 1;
		}
		snprintf(msg, msgn, tr(STR_MSG_PATCH_ON), t->tid, gp.name);
		return 1;
	}
	return 0;
}

/*
 * Why the app is never installed by the app itself (all of it measured on
 * FW 11.00, klog kept in docs/remote.md):
 *
 *   - linking -lSceAppInstUtil and calling sceAppInstUtilInitialize() is a
 *     fatal PRX_NOT_RESOLVED_FUNCTION (0xa0020101) - the import does not bind;
 *   - loaded with sceKernelLoadStartModule + dlsym both functions do resolve
 *     and sceAppInstUtilAppInstallPkg() runs, does MoveFile(/data/pkg/<pkg>,
 *     /user/app/HZCF00001/app.pkg) - EXDEV (0x80020012) from /data, and
 *   - from /user/app/HZCF00001 it "succeeds" and replaces app.pkg, but the
 *     title then cannot be started at all: PfsMountGameData() = 0x8002000c.
 *     A fake-signed homebrew package needs the Package Installer's own path.
 *
 * So the update downloads, verifies and stages: the plugin is replaced in
 * place, the package is left in /data/pkg - the folder Settings -> Package
 * Installer lists - and the screen says to install it from there.
 */

/* ----------------------------------------------------------------- files --- */

/*
 * What the files this app puts into the console's own folders have to look
 * like.
 *
 * A file fopen("wb") creates is 0666. In /data/GoldHEN/plugins that is not
 * enough: GoldHEN's plugins loader opens the prx with the access check of the
 * title that is starting up, and the load of a 0666 file fails with
 *
 *     [rtld] ERROR self_load_shared_object:1643: VOP_ACCESS() error
 *            (path=/data/GoldHEN/plugins/hz120.prx)
 *     [GoldHEN] <Plugins Loader> Error loading Plugin … 0x8002000d (EACCES)
 *
 * - the game then runs at 60 Hz and the plugin never runs at all (klog of a
 * CUSA03173 run right after an in-app update; docs/remote.md, "The plugin has
 * to be executable"). Every plugin that already sits in that folder, from the
 * FTP uploads up, is 0777, so the copy goes in as 0777 too: the mode is set
 * while the file is still empty, and a copy that cannot be given it fails
 * instead of leaving a plugin that loads for nobody.
 *
 * The .pkg needs none of that - Package Installer runs as root and only reads
 * it - so it is staged the way an FTP upload arrives, 0666 (mode 0 below).
 */
#define FILE_MODE_PRX 0777

/* The plugin already on the console may be a 0666 file: every release up to
 * 1.0.3 wrote it with a plain fopen() and the loader refused it. The
 * credential window is open for store_load() anyway, so the mode is set on
 * every start - one chmod, which changes nothing when the file is 0777 already
 * - and a game started after the app works again without an update having to
 * run first. 1 = the file is there, which is what Env.prx and the PLUGIN OK
 * chip read, whether the chmod worked or not.
 *
 * Nothing stats the file first: the mode it would print is not needed for the
 * call, and sceKernelStat() fills an OrbisKernelStat whose layout is the
 * firmware's rather than the toolchain header's - not something an app that
 * has to survive a newer firmware should hand a kernel struct for. */
static int prx_ready(void)
{
	int32_t rc;

	if (!store_prx_present())
		return 0;
	rc = sceKernelChmod(HZ_PRX, (OrbisKernelMode)FILE_MODE_PRX);
	if (rc != 0)
		LOGE("plugin chmod 0%03o = 0x%08X (%s)", (unsigned)FILE_MODE_PRX, rc, HZ_PRX);
	return 1;
}

/* Copy `src` over `dst` in 64 KB blocks, with `mode` on the copy (0 = as
 * fopen() makes it, 0666); 0 = all of it is there. Puts a verified download
 * where the app itself cannot write (the plugins folder, the package
 * installer's directory) while the credential window is open. */
static int file_copy(const char *src, const char *dst, int mode)
{
	static char buf[65536];
	FILE       *in = fopen(src, "rb"), *out;
	size_t      n;
	int         ok = 0;

	if (in == NULL)
		return -1;
	out = fopen(dst, "wb");
	if (out == NULL) {
		fclose(in);
		return -1;
	}
	if (mode != 0) {
		int32_t rc = sceKernelChmod(dst, (OrbisKernelMode)mode);

		if (rc != 0) {
			LOGE("chmod %s to 0%03o = 0x%08X", dst, (unsigned)mode, rc);
			ok = -1;
		}
	}
	while (ok == 0 && (n = fread(buf, 1, sizeof(buf), in)) > 0) {
		if (fwrite(buf, 1, n, out) != n)
			ok = -1;
	}
	if (ok == 0 && ferror(in))
		ok = -1;
	if (fclose(out) != 0)
		ok = -1;
	fclose(in);
	if (ok != 0)
		remove(dst);           /* a partial or non-executable file is no file */
	return ok;
}

/* Download the build's plugin, check it against the manifest and put it in
 * /data/GoldHEN/plugins/hz120.prx as FILE_MODE_PRX, inside the GoldHEN
 * credential window. The busy panel is up while the bytes arrive. 0 = replaced;
 * -1 = the download failed; -2 = the copy or its chmod failed. In both failure
 * cases nothing is left behind: remote_download() deletes a file that does not
 * match its size and hash, file_copy() deletes one it could not write. */
static int prx_install(Upd *u, const RemoteBuild *b)
{
	struct jailbreak_backup jb;
	char                     tmp[128];
	int                      had, r;

	u->what = tr(STR_DL_PLUGIN);
	upd_show(u, 0, tr(STR_DL_PLUGIN));
	snprintf(tmp, sizeof(tmp), CFG_DIR "/hz120.new");
	if (remote_download(b->prx, b->prx_size, b->prx_sha, tmp, upd_progress, u) != NET_OK)
		return -1;
	had = gh_jailbreak(&jb);
	r = file_copy(tmp, HZ_PRX, FILE_MODE_PRX);
	if (had)
		gh_unjailbreak(&jb);
	remove(tmp);
	return r == 0 ? 0 : -2;
}

/* What the result panel says when it is over: `line` the outcome, `note` the
 * sentence under it (one line, or two split at '\n') and `msg` on the grid's
 * message line once the user presses X to continue. */
typedef struct {
	char *line;
	int   linen;
	char *note;
	int   noten;
	char *msg;
	int   msgn;
} Outcome;

/* a failure: the same words on the panel and on the grid, no note under it */
static void outcome_fail(Outcome *o, const char *line)
{
	snprintf(o->line, (size_t)o->linen, "%s", line);
	o->note[0] = 0;
	snprintf(o->msg, (size_t)o->msgn, "%s", line);
}

/* The update the user accepted: the plugin first (small, straight over
 * /data/GoldHEN/plugins/hz120.prx), then the package - downloaded into
 * /data/hz120, verified, copied to /data/pkg where Settings -> Package
 * Installer lists it. Neither file is handed to an installer: the paragraph
 * above has what sceAppInstUtilAppInstallPkg() did. Both downloads are size-
 * and sha256-checked by remote_download() before anything is written into
 * place, so a failed one changes nothing. 0 = plugin replaced and the .pkg
 * staged in /data/pkg; `o` carries what the two screens say after it. */
static int update_install(Upd *u, const RemoteBuild *b, Outcome *o)
{
	struct jailbreak_backup jb;
	char                     tmp[128], pkg[128];
	int                      had, r;

	r = prx_install(u, b);
	if (r != 0) {
		outcome_fail(o, r == -1 ? tr(STR_RES_PLUGIN_DL_FAILED)
		                        : tr(STR_RES_PLUGIN_WRITE_FAILED));
		return -1;
	}
	LOGI("plugin updated to %s (%s, mode 0%03o)", b->ver, HZ_PRX, (unsigned)FILE_MODE_PRX);

	/* the app: verified download, then staged in the folder Settings ->
	 * Package Installer lists. The app does not try to install it - the
	 * paragraph above has what sceAppInstUtilAppInstallPkg() did to it. */
	snprintf(tmp, sizeof(tmp), CFG_DIR "/update.pkg");
	snprintf(pkg, sizeof(pkg), PKG_DIR "/" PKG_FILE);
	u->what = tr(STR_DL_APP);
	upd_show(u, 0, tr(STR_DL_APP));
	if (remote_download(b->pkg, b->pkg_size, b->pkg_sha, tmp, upd_progress, u) != NET_OK) {
		outcome_fail(o, tr(STR_RES_APP_DL_FAILED));
		return -1;
	}

	upd_show(u, 100, tr(STR_DL_SAVING));
	had = gh_jailbreak(&jb);
	(void)mkdir(PKG_DIR, 0777);
	r = file_copy(tmp, pkg, 0);   /* 0666 like an FTP upload: the installer reads it */
	if (had)
		gh_unjailbreak(&jb);
	remove(tmp);
	if (r != 0) {
		LOGE("cannot write %s", pkg);
		outcome_fail(o, tr(STR_RES_APP_WRITE_FAILED));
		return -1;
	}
	LOGI("app %s staged at %s (%ld bytes)", b->ver, pkg, b->pkg_size);

	/* the result panel: what was done, then what the user has to do about the
	 * one half the app cannot do itself (install its own package) */
	snprintf(o->line, (size_t)o->linen, "%s", tr(STR_RES_DONE));
	snprintf(o->note, (size_t)o->noten, "%s", tr(STR_RES_DONE_NOTE));
	snprintf(o->msg, (size_t)o->msgn, tr(STR_MSG_APP_STAGED), b->ver);
	return 0;
}

/* ----------------------------------------------------------------- main --- */

int main(void)
{
	static Title list[STORE_MAX_TITLES];
	Env          env;
	RemoteBuild  updb;
	char         msg[96];
	int          n, sel = 0, index = 0, dirty = 1, loaded = -1, dropped = 0, upd_avail = 0;
	uint32_t     prev = 0;
	int64_t      flip_arg = 1;

	msg[0] = 0;
	/* the app's own log (log.c, LOG_FILE): best effort here - /data may not be
	 * the app's to write yet - and the credential window below opens it for
	 * certain. The lines of the boot that came before the file opened are
	 * held in log.c and written out with it. */
	(void)mkdir(CFG_DIR, 0777);
	(void)log_file_open(LOG_FILE);
	LOGI("%s %s starting", APP_NAME, APP_VERSION);
	/* the language of everything the screen says (langdetect.c): the console's
	 * own setting, or `lang=` in CFG_DIR "/hz120cfg.lang"; English on any
	 * doubt. Before the first ui_draw, after the log is open so it is on file. */
	(void)lang_detect();

	if (video_init() != 0)
		goto done;
	pad_open();
	env_init(&env);

	{
		struct jailbreak_backup jb;
		int                     had = gh_jailbreak(&jb);

		LOGI("credential window: %d", had);
		/* /data/hz120 has to be there before anything downloads into it: the
		 * plugin copy the startup path makes lands in /data/hz120/hz120.new,
		 * and a console that never ran the plugin has no such folder yet (the
		 * only other mkdir is store_apply()'s, and the plugin's own). Without
		 * this the first start ended in "PLUGIN MISSING - DOWNLOAD FAILED"
		 * until a game had been set up once - store_apply() created the
		 * folder - and the app was opened again. 0777 inside the window: the
		 * download itself runs after it closes, with the app's own rights. */
		(void)mkdir(CFG_DIR, 0777);
		(void)sceKernelChmod(CFG_DIR, (OrbisKernelMode)0777);
		(void)log_file_open(LOG_FILE);     /* no-op when the file is open */
		n = store_load(list, STORE_MAX_TITLES, &dropped);
		env.prx = prx_ready();      /* 0777 the plugin an older build left 0666 */
		if (had)
			gh_unjailbreak(&jb);
	}
	LOGI("titles: %d, prx: %d", n, env.prx);
	if (n < 0) {
		snprintf(msg, sizeof(msg), "%s", tr(STR_MSG_CANNOT_LIST));
		n = 0;
	} else if (dropped > 0) {
		/* store_load() only counts titles into `dropped` when they did not
		 * fit: say so, instead of letting the grid look like the whole
		 * library (it is the one way a game can be installed and not here) */
		snprintf(msg, sizeof(msg), tr(STR_MSG_LIST_FULL), n, dropped);
	}
	/* the app offers five caps (off / 30 / 40 / 60 / 120): an ini written by
	 * hand or by an older build may hold any 20..120 - snap it to the nearest
	 * offered value, so the card shows what a press of L1 / R1 steps from */
	for (int i = 0; i < n; i++)
		list[i].cap = ui_cap_cycle[ui_cap_index(list[i].cap)];
	prefetch_page(list, n, sel, &loaded);

	/* The first frame goes up before any network call: on a console that is
	 * offline the grid is there at once and only the PRESET tags are missing,
	 * instead of a black screen while DNS times out. Then the repo: the preset
	 * index (what the PRESET tags are drawn from) and build/latest.txt. */
	ui_draw(g_fb[index], list, n, sel, &env, msg);
	(void)sceVideoOutSubmitFlip(g_vout, index, ORBIS_VIDEO_OUT_FLIP_VSYNC, flip_arg++);
	index = (index + 1) % FB_COUNT;

	if (net_init() == 0) {
		int mr;

		(void)remote_index_load();
		for (int i = 0; i < n; i++) {
			preset_mark(&list[i], &env);
			patch_mark(&list[i]);
		}
		mr = remote_update_check(&updb, APP_VERSION);

		/* The plugin is not in /data/GoldHEN/plugins at all: put the repo's
		 * copy there, the one build/latest.txt names - newer than this app or
		 * not, an update is not what makes a missing plugin missing. A console
		 * that has the app but not the plugin (fresh install, a wiped folder)
		 * is then usable without an FTP client; the message line says so. */
		if (!env.prx) {
			if (mr < 0) {
				snprintf(msg, sizeof(msg), "%s", tr(STR_MSG_PLUGIN_NO_MANIFEST));
			} else {
				Upd u = { g_fb, &env, updb.ver, &index, &flip_arg, "" };
				int r = prx_install(&u, &updb);

				if (r == 0) {
					env.prx = 1;
					LOGI("plugin installed from %s (%s, mode 0%03o)", updb.ver,
					     HZ_PRX, (unsigned)FILE_MODE_PRX);
					snprintf(msg, sizeof(msg), tr(STR_MSG_PLUGIN_INSTALLED),
					         updb.ver);
				} else if (r == -1) {
					snprintf(msg, sizeof(msg), "%s", tr(STR_MSG_PLUGIN_DL_FAILED));
				} else {
					snprintf(msg, sizeof(msg), "%s",
					         tr(STR_MSG_PLUGIN_WRITE_FAILED));
				}
			}
			dirty = 1;
		}
		if (mr > 0) {
			upd_avail = 1;
			snprintf(env.upd, sizeof(env.upd), "%s", updb.ver);
		}
	} else {
		LOGE("net: no stack - presets and the update check are off");
	}

	/* the update prompt: a newer build in the repo is offered every start until
	 * it is taken - X downloads and stages, O leaves it for later (the header
	 * keeps the yellow UPDATE chip for the rest of the session) */
	if (upd_avail) {
		Upd      u;
		char     line[96], note[128];
		uint32_t hit = 0;
		int      go = 0, quit = 0;

		while (!go) {
			ui_draw_update(g_fb[index], &env, updb.ver, UI_UPD_OFFER, 0, "", NULL);
			(void)sceVideoOutSubmitFlip(g_vout, index, ORBIS_VIDEO_OUT_FLIP_VSYNC,
			                            flip_arg++);
			index = (index + 1) % FB_COUNT;
			hit = pad_press(&prev);
			if (hit & ORBIS_PAD_BUTTON_CROSS)
				go = 1;
			else if (hit & ORBIS_PAD_BUTTON_CIRCLE)
				break;
		}
		if (go) {
			Outcome out = { line, (int)sizeof(line), note, (int)sizeof(note),
			                msg, (int)sizeof(msg) };

			line[0] = note[0] = 0;
			u.fb = g_fb;
			u.env = &env;
			u.ver = updb.ver;
			u.index = &index;
			u.flip = &flip_arg;
			u.what = "";
			(void)update_install(&u, &updb, &out);
			for (;;) {                 /* the result: X continues, O exits */
				ui_draw_update(g_fb[index], &env, updb.ver, UI_UPD_RESULT, 0, line,
				                note);
				(void)sceVideoOutSubmitFlip(g_vout, index, ORBIS_VIDEO_OUT_FLIP_VSYNC,
				                            flip_arg++);
				index = (index + 1) % FB_COUNT;
				hit = pad_press(&prev);
				if (hit & ORBIS_PAD_BUTTON_CIRCLE) {
					quit = 1;
					break;
				}
				if (hit & ORBIS_PAD_BUTTON_CROSS)
					break;
			}
			env.prx = store_prx_present();
			if (quit)                /* O on the result screen leaves the app */
				goto done;
		}
		dirty = 1;
	}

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
						snprintf(msg, sizeof(msg), tr(STR_MSG_ON_TV_UNKNOWN),
						         t->tid);
					else
						snprintf(msg, sizeof(msg), tr(STR_MSG_SAVED), t->tid,
						         t->hz120 ? tr(STR_WORD_ON) : tr(STR_WORD_OFF),
						         ui_cap_label(t->cap));
				} else {
					/* nothing reached the disk - the card must not show a
					 * state that a reboot would not bring back */
					t->hz120 = was_hz120;
					t->trust = was_trust;
					snprintf(msg, sizeof(msg), tr(STR_MSG_WRITE_FAILED), t->tid);
				}
				preset_mark(t, &env);
				dirty = 1;
			}
			if (press & (ORBIS_PAD_BUTTON_L1 | ORBIS_PAD_BUTTON_R1)) {
				/* R1 steps the cap up (off, 30, 40, 60, 120, off), L1 down.
				 * Both pressed in the same poll: R1 wins. */
				int was_cap = t->cap;

				t->cap = (press & ORBIS_PAD_BUTTON_R1) ? ui_cap_next(t->cap)
				                                       : ui_cap_prev(t->cap);
				if (apply_title(t) == 0)
					snprintf(msg, sizeof(msg), tr(STR_MSG_CAP_SAVED),
					         t->tid, ui_cap_label(t->cap));
				else {
					t->cap = was_cap;
					snprintf(msg, sizeof(msg), tr(STR_MSG_WRITE_FAILED), t->tid);
				}
				preset_mark(t, &env);
				dirty = 1;
			}
			if (press & ORBIS_PAD_BUTTON_TRIANGLE) {
				/* the repo's recommended settings for this title: fetch
				 * games/<TID>/<TID>.ini, take its hz120=, cap= (and the
				 * optional gamever=/patchname= of a title that needs a
				 * GoldHEN patch), stamp trust= for this TV the way X does,
				 * write the same two files (store_apply) - the card must
				 * not show anything a reboot would not bring back. The
				 * patch the preset named is offered afterwards, patch_flow
				 * - it is GoldHEN's file, on top of a preset that already
				 * works without it, so it is asked for, never assumed. */
				RemoteIni ini;
				int       r = remote_preset_fetch(t->tid, &ini);

				if (r != NET_OK) {
					if (r == NET_ERR_STATUS)
						snprintf(msg, sizeof(msg), tr(STR_MSG_NO_PRESET), t->tid);
					else
						snprintf(msg, sizeof(msg), tr(STR_MSG_OFFLINE_NO_PRESET),
						         t->tid);
				} else {
					int      was_hz120 = t->hz120, was_cap = t->cap;
					uint32_t was_trust = t->trust;

					t->hz120 = ini.hz120;
					t->cap = ui_cap_cycle[ui_cap_index(ini.cap)];
					t->trust = t->hz120 && env.has_edid ? env.edid : 0;
					if (apply_title(t) == 0) {
						remote_index_remember(t->tid, t->hz120, t->cap, &ini);
						if (t->hz120 && t->trust == 0)
							snprintf(msg, sizeof(msg),
							         tr(STR_MSG_PRESET_TV_UNKNOWN), t->tid);
						else
							snprintf(msg, sizeof(msg), tr(STR_MSG_PRESET_SAVED),
							         t->tid,
							         t->hz120 ? tr(STR_WORD_ON) : tr(STR_WORD_OFF),
							         ui_cap_label(t->cap));
						if (ini.npatches > 0) {
							Upd u = { g_fb, &env, "", &index,
							          &flip_arg, "" };

							(void)patch_flow(t, &ini, &u, &prev, msg,
							                 (int)sizeof(msg));
						}
					} else {
						t->hz120 = was_hz120;
						t->cap = was_cap;
						t->trust = was_trust;
						snprintf(msg, sizeof(msg), tr(STR_MSG_WRITE_FAILED), t->tid);
					}
					preset_mark(t, &env);
					patch_mark(t);   /* patch_flow may have switched it on */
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
