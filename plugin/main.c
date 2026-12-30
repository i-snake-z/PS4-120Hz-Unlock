/*
 * hz120.prx - per-game patch plugin for GoldHEN (FW 11.00).
 *
 * Loaded only into the titles that name it in /data/GoldHEN/plugins.ini, so a
 * title WITHOUT a line there is untouched: the ini section is the switch, no
 * in-plugin title table. What the plugin does for a title comes from that
 * title's own file /data/hz120/<TITLE_ID>.ini (common/hzcfg.h).
 *
 * STEP 2 - 120 Hz with a dead-man switch. With hz120=1 in the title's ini:
 *
 *   1. the marker /data/hz120/hz_live-<TID> is written FIRST, holding the mode
 *      that is on screen right now and the fingerprint of the display (EDID)
 *   2. change to 1080p / refresh ordinal 13 (119.88 Hz) against device 0x7000,
 *      one retry with flag 0x8000 and only on 0x809a0005
 *   3. the mode is read back; anything but ordinal 13 reverts at once
 *   4. 15 s to confirm: if /data/hz120/keep-<TID> does not appear, the old mode
 *      is restored and the marker removed
 *   5. the mode is held until the title exits (plugin_unload restores it) and a
 *      marker found at the next plugin_load is turned back first
 *
 * STEP 3 - the cap. cap=N in the same ini holds the title to at most N presented
 * frames per second by forcing the vblank divider of sceVideoOutSetFlipRate
 * (GoldHEN's force_30_fps uses the same call to hold a title at 30). cap=0
 * leaves the game's own value alone and only logs what it asked for. The hook
 * is the title's own import slot of that call - nothing in the game or in a
 * system library is patched, and no thread or timer is involved (see "pointing
 * the import" below for the measurements that ruled the alternatives out).
 *
 * STEP 4 - the title's own request. A title can ask for its own output mode
 * after plugin_load and undo step 2 (measured on CUSA20499, Cuphead): its
 * ChangeOutputMode3 import slot is then pointed at guard_change3 while 120 Hz
 * is held, and any rate but 120 is rewritten to the 120 Hz mode built from the
 * request itself. mode_census() records which of the mode-changing calls the
 * eboot imports at all - it writes nothing.
 *
 * Every failure path logs and does nothing else. There is no retry loop and no
 * second code path that could act after a failure.
 *
 * Why the log is written with sceKernelOpen/Write instead of stdio: plugin_load
 * runs before libc's stdio is usable in a game process - fopen there faults in
 * libSceLibcInternal. snprintf and the kernel calls are fine; FILE* is not.
 */
#include <Common.h>

#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include <orbis/libkernel.h>

#include "avs.h"
#include "hzcfg.h"
#include "hzver.h"

#define HZ_LOG_DIR "/data/hz120"

#define attr_public        __attribute__((visibility("default")))
#define attr_module_hidden __attribute__((weak)) __attribute__((visibility("hidden")))

/* ------------------------------------------------------------------ log --- */

static char g_title[16];
static char g_log_path[64];
static int  g_log_fd = -1;

/* One line, to the kernel log and to the title's log file. The kernel log is
 * the only channel that exists before the file is open (and when the process is
 * not a game, so no file is ever opened). */
static void hlog(const char *fmt, ...) __attribute__((format(printf, 1, 2)));
static void hlog(const char *fmt, ...)
{
	char    msg[400];
	char    line[440];
	va_list ap;
	int     n;

	va_start(ap, fmt);
	vsnprintf(msg, sizeof(msg), fmt, ap);
	va_end(ap);

	n = snprintf(line, sizeof(line), "[hz120] %s\n", msg);
	if (n <= 0)
		return;
	if ((size_t)n >= sizeof(line))
		n = (int)sizeof(line) - 1;

	sceKernelDebugOutText(0, line);
	if (g_log_fd >= 0)
		(void)sceKernelWrite(g_log_fd, line, (size_t)n);
}
/* --------------------------------------------------- credential window --- */
/*
 * A game process is sandboxed and its libSceAvSetting requests are refused
 * until it carries SceShellCore's credentials. GoldHEN's syscall 500 swaps the
 * credential block and hands the old one back; the window is the time between
 * those two calls and nothing else runs inside it.
 *
 *   full_fs = 0   upgrades cr_paid / cr_caps only, root directory untouched
 *   full_fs = 1   a real jailbreak (root + prison), used only when 0 was refused
 *
 * If the restore fails twice the credentials may be gone for good, so the plugin
 * stops switching anything for the rest of the session (g_priv_broken).
 */
static volatile int g_priv_lock;
static volatile int g_priv_broken;
static int          g_full_jb;

static int priv_enter(struct jailbreak_backup *jb, int full_fs)
{
	struct jailbreak_backup set;

	if (__atomic_load_n(&g_priv_broken, __ATOMIC_ACQUIRE))
		return 0;
	while (__atomic_exchange_n(&g_priv_lock, 1, __ATOMIC_ACQUIRE))
		sceKernelUsleep(100);
	if (__atomic_load_n(&g_priv_broken, __ATOMIC_ACQUIRE)) {
		__atomic_store_n(&g_priv_lock, 0, __ATOMIC_RELEASE);
		return 0;
	}
	memset(jb, 0, sizeof(*jb));
	if (sys_sdk_jailbreak(jb) != 0) {
		__atomic_store_n(&g_priv_lock, 0, __ATOMIC_RELEASE);
		return 0;
	}
	memset(&set, 0, sizeof(set));
	if (full_fs) {
		if (sys_sdk_jailbreak(&set) != 0)
			set = *jb;
	} else {
		set = *jb;
	}
	set.cr_paid = 0x3800000000010003ULL;   /* SceShellCore */
	set.cr_caps[0] = ~0ULL;
	set.cr_caps[1] = ~0ULL;
	(void)sys_sdk_unjailbreak(&set);
	return 1;
}

static void priv_leave(struct jailbreak_backup *jb, int had)
{
	int rc;

	if (!had)
		return;
	rc = sys_sdk_unjailbreak(jb);
	if (rc != 0)
		rc = sys_sdk_unjailbreak(jb);
	if (rc != 0) {
		__atomic_store_n(&g_priv_broken, 1, __ATOMIC_RELEASE);
		hlog("priv: ERROR credential restore failed (rc=%d) - all switching disabled for this session", rc);
	}
	__atomic_store_n(&g_priv_lock, 0, __ATOMIC_RELEASE);
}

/* ------------------------------------------------------- modules + calls --- */

static int g_vo = -1;   /* libSceVideoOut module id, <0 = not found */
static int g_av = -1;   /* libSceAvSetting module id, <0 = not found */

/*
 * Find a module that is already loaded (by the symbol it must export - module
 * names differ between firmwares), else load it: the sandbox path the system
 * uses for its own libraries, then the bare name, then the real path under a
 * full jailbreak. <0 = not available.
 */
static int mod_open(const char *base_name, const char *probe_sym)
{
	uint32_t    handles[256];
	size_t      count = 0;
	size_t      i;
	char        path[160];
	const char *sandbox = NULL;
	int         m, hm;

	if (sceKernelGetModuleList(handles, 256, &count) != 0)
		count = 0;
	if (count > 256)
		count = 256;

	for (i = 0; i < count; i++) {
		void *fn = NULL;
		if (sceKernelDlsym((int)handles[i], probe_sym, &fn) == 0 && fn != NULL)
			return (int)handles[i];
	}

	{
		typedef const char *(*sb_word_fn)(void);
		sb_word_fn sbword = NULL;

		for (i = 0; i < count && sbword == NULL; i++) {
			void *p = NULL;
			if (sceKernelDlsym((int)handles[i], "sceKernelGetFsSandboxRandomWord", &p) == 0 && p != NULL)
				sbword = (sb_word_fn)p;
		}
		if (sbword != NULL)
			sandbox = sbword();
	}

	if (sandbox != NULL && sandbox[0]) {
		snprintf(path, sizeof(path), "/%s/common/lib/%s", sandbox, base_name);
		m = (int)sceKernelLoadStartModule(path, 0, NULL, 0, NULL, NULL);
		if (m > 0)
			return m;
		hm = 0;
		if (sys_dynlib_load_prx(path, &hm) == 0 && hm > 0)
			return hm;
	}

	m = (int)sceKernelLoadStartModule(base_name, 0, NULL, 0, NULL, NULL);
	if (m > 0)
		return m;
	hm = 0;
	if (sys_dynlib_load_prx(base_name, &hm) == 0 && hm > 0)
		return hm;

	snprintf(path, sizeof(path), "/system/common/lib/%s", base_name);
	{
		struct jailbreak_backup jb;
		int had = priv_enter(&jb, 1);

		m = (int)sceKernelLoadStartModule(path, 0, NULL, 0, NULL, NULL);
		if (m <= 0) {
			hm = 0;
			if (sys_dynlib_load_prx(path, &hm) == 0 && hm > 0)
				m = hm;
		}
		priv_leave(&jb, had);
	}
	return m;
}

/* Each call below runs inside the credential window. An answer that is a refusal
 * gets ONE second try with the full jailbreak; if that works, every later call
 * in this session uses it straight away (g_full_jb). */
static int32_t call_init(avs_init_fn fn)
{
	struct jailbreak_backup jb;
	int     had = priv_enter(&jb, g_full_jb);
	int32_t r = fn();

	priv_leave(&jb, had);
	if (r < 0 && !g_full_jb && !__atomic_load_n(&g_priv_broken, __ATOMIC_ACQUIRE)) {
		had = priv_enter(&jb, 1);
		r = fn();
		priv_leave(&jb, had);
		if (r >= 0)
			g_full_jb = 1;
	}
	return r;
}

static int32_t call_get_cur(avs_get_cur_fn fn, AvsMode *mode)
{
	struct jailbreak_backup jb;
	int     had = priv_enter(&jb, g_full_jb);
	int32_t r = fn(AVS_DEVICE, mode);

	priv_leave(&jb, had);
	if (r != 0 && !g_full_jb && !__atomic_load_n(&g_priv_broken, __ATOMIC_ACQUIRE)) {
		had = priv_enter(&jb, 1);
		r = fn(AVS_DEVICE, mode);
		priv_leave(&jb, had);
		if (r == 0)
			g_full_jb = 1;
	}
	return r;
}

static int32_t call_get_edid(avs_get_edid_fn fn, uint8_t *edid)
{
	struct jailbreak_backup jb;
	int     had = priv_enter(&jb, g_full_jb);
	int32_t r = fn(edid);

	priv_leave(&jb, had);
	if (r != 0 && !g_full_jb && !__atomic_load_n(&g_priv_broken, __ATOMIC_ACQUIRE)) {
		had = priv_enter(&jb, 1);
		r = fn(edid);
		priv_leave(&jb, had);
		if (r == 0)
			g_full_jb = 1;
	}
	return r;
}

/* The one call that changes the display. Same credential window and the same
 * single full-jailbreak retry as above. */
static avs_change3_fn g_fn_change;

static int32_t call_change(const AvsMode *mode, uint64_t flags)
{
	struct jailbreak_backup jb;
	int     had, r;

	if (g_fn_change == NULL)
		return -1;
	had = priv_enter(&jb, g_full_jb);
	r = g_fn_change(AVS_DEVICE, NULL, NULL, mode, NULL, NULL, flags);
	priv_leave(&jb, had);
	if (r != 0 && !g_full_jb && !__atomic_load_n(&g_priv_broken, __ATOMIC_ACQUIRE)) {
		had = priv_enter(&jb, 1);
		r = g_fn_change(AVS_DEVICE, NULL, NULL, mode, NULL, NULL, flags);
		priv_leave(&jb, had);
		if (r == 0)
			g_full_jb = 1;
	}
	return r;
}

/* One request, and the only retry the whole plugin allows: the answer that says
 * "that rate is not in the TV's own list" is asked once more with flag 0x8000.
 * Any other answer is the last word. */
static int32_t ask_mode(const AvsMode *mode)
{
	int32_t r = call_change(mode, 0);

	if (r == (int32_t)AVS_NOT_OFFERED) {
		hlog("ask: 0x809a0005 not in the display's own list - one retry with flag 0x8000");
		r = call_change(mode, AVS_FLAG_CONFIRM);
	}
	return r;
}

/*
 * The 120 Hz request as avs_mode_build_120 built it, depth included: a depth
 * above 24 bits is the console's HDR mode (36 = 12 bpc deep colour, measured on
 * CUSA03041 at 1080p60). Whether 1080p120 exists at that depth is the console's
 * answer; when it says no, the request is repeated at 24 bits so that 120 Hz
 * itself is not lost to the HDR attempt. `want` is left holding the mode that
 * was finally asked for, so the caller's log and readback describe the real
 * request. A depth of 24 (SDR) is asked once, exactly as before.
 */
static int32_t ask_120(AvsMode *want, const char *why)
{
	int32_t r = ask_mode(want);

	if (r != 0 && want->depth != AVS_DEPTH_SDR) {
		hlog("%s: depth=%u at res=11 refresh=13 was refused (rc=0x%08x) - asking again at depth=24 (SDR, no HDR)",
		     why, (unsigned)want->depth, (unsigned)r);
		want->depth = AVS_DEPTH_SDR;
		r = ask_mode(want);
	}
	return r;
}
/* --------------------------------------------------- the calls, resolved --- */

static avs_init_fn     g_fn_init;
static avs_get_cur_fn  g_fn_cur;
static avs_get_edid_fn g_fn_edid;
static void           *g_fn_fliprate;   /* sceVideoOutSetFlipRate              */
static void           *g_fn_flipstatus; /* sceVideoOutGetFlipStatus            */
static void           *g_fn_submitflip; /* sceVideoOutSubmitFlip               */
static void           *g_fn_vout_config;/* sceVideoOutConfigureOutputMode_     */
static void           *g_fn_vout_setany;/* sceVideoOutModeSetAny_              */
static void           *g_fn_resstat;    /* sceVideoOutGetResolutionStatus      */
static void           *g_fn_devcap;     /* sceVideoOutGetDeviceCapabilityInfo_ */
static uint64_t        g_base;          /* the eboot's load address            */

static int sym(int mod, const char *name, void **out)
{
	*out = NULL;
	return mod > 0 && sceKernelDlsym(mod, name, out) == 0 && *out != NULL;
}

static void resolve_calls(void)
{
	void *fn;

	g_vo = mod_open("libSceVideoOut.sprx", "sceVideoOutGetResolutionStatus");
	g_av = mod_open("libSceAvSetting.sprx", "sceAvSettingChangeOutputMode3");
	hlog("mods: videoOut=%d avSetting=%d", g_vo, g_av);

	if (sym(g_av, "sceAvSettingInit", &fn))
		g_fn_init = (avs_init_fn)fn;
	if (sym(g_av, "sceAvSettingChangeOutputMode3", &fn))
		g_fn_change = (avs_change3_fn)fn;
	if (sym(g_av, "sceAvSettingGetHdmiRawEdid", &fn))
		g_fn_edid = (avs_get_edid_fn)fn;
	if (sym(g_vo, "sceVideoOutGetCurrentOutputMode_", &fn))
		g_fn_cur = (avs_get_cur_fn)fn;
	if (sym(g_vo, "sceVideoOutSetFlipRate", &fn))
		g_fn_fliprate = fn;
	if (sym(g_vo, "sceVideoOutGetFlipStatus", &fn))
		g_fn_flipstatus = fn;
	if (sym(g_vo, "sceVideoOutSubmitFlip", &fn))
		g_fn_submitflip = fn;
	if (sym(g_vo, "sceVideoOutConfigureOutputMode_", &fn))
		g_fn_vout_config = fn;
	if (sym(g_vo, "sceVideoOutModeSetAny_", &fn))
		g_fn_vout_setany = fn;
	if (sym(g_vo, "sceVideoOutGetResolutionStatus", &fn))
		g_fn_resstat = fn;
	if (sym(g_vo, "sceVideoOutGetDeviceCapabilityInfo_", &fn))
		g_fn_devcap = fn;
	hlog("sym: init=%d change3=%d edid=%d cur=%d fliprate=%d flipstatus=%d submitflip=%d voutcfg=%d setany=%d resstat=%d devcap=%d",
	     g_fn_init != NULL, g_fn_change != NULL, g_fn_edid != NULL, g_fn_cur != NULL,
	     g_fn_fliprate != NULL, g_fn_flipstatus != NULL, g_fn_submitflip != NULL,
	     g_fn_vout_config != NULL, g_fn_vout_setany != NULL, g_fn_resstat != NULL,
	     g_fn_devcap != NULL);
}

/* 0 and *m filled = the mode that is on screen, -1 = no answer. */
static int read_cur(AvsMode *m)
{
	memset(m, 0xff, sizeof(*m));
	m->size = (uint32_t)sizeof(*m);
	if (g_fn_cur == NULL || call_get_cur(g_fn_cur, m) != 0 || !avs_mode_valid(m)) {
		memset(m, 0, sizeof(*m));
		return -1;
	}
	return 0;
}

/* Fingerprint of the display, 0 = unknown. */
static uint32_t read_edid_crc(void)
{
	uint8_t edid[0x210];

	if (g_fn_edid == NULL)
		return 0;
	memset(edid, 0, sizeof(edid));
	if (call_get_edid(g_fn_edid, edid) != 0)
		return 0;
	return avs_edid_crc(edid, sizeof(edid));
}

/*
 * The raw EDID (the 0x210 bytes the console hands out) is written next to the
 * log: which timings, which deep-colour depths and whether an HDR block is in
 * it is what decides if HDR can exist at 1080p120 at all - the mode is asked
 * for with the "not in the display's list" flag, so the display's own list is
 * the thing to read.
 */
static void dump_edid_file(const uint8_t *edid, size_t len)
{
	char path[64];
	int  fd;
	size_t w;

	snprintf(path, sizeof(path), HZ_LOG_DIR "/edid-%s.bin", g_title);
	fd = sceKernelOpen(path, 0x601 /*O_WRONLY|O_CREAT|O_TRUNC*/, 0666);
	if (fd < 0) {
		hlog("edid: %s cannot be created - not written", path);
		return;
	}
	w = sceKernelWrite(fd, edid, len);
	sceKernelClose(fd);
	if (w != len) {
		hlog("edid: %s short write (%zu of %zu)", path, w, len);
		return;
	}
	hlog("edid: %s written (%zu bytes)", path, len);
}

static void log_state(void)
{
	AvsMode  cur;
	uint8_t  edid[0x210];
	int32_t  r;

	if (g_fn_init != NULL) {
		r = call_init(g_fn_init);
		hlog("sceAvSettingInit rc=0x%08x (full_jb=%d broken=%d)", (unsigned)r, g_full_jb,
		     __atomic_load_n(&g_priv_broken, __ATOMIC_ACQUIRE));
	}
	if (read_cur(&cur) == 0)
		hlog("cur(dev=0x%x) enc=%u range=%u color=%u depth=%u refresh=%llu (%dHz) res=%llu", (unsigned)AVS_DEVICE,
		     (unsigned)cur.encoding, (unsigned)cur.range, (unsigned)cur.colorimetry, (unsigned)cur.depth,
		     (unsigned long long)cur.refresh_rate, avs_hz_from_code(cur.refresh_rate),
		     (unsigned long long)cur.resolution);
	else
		hlog("cur(dev=0x%x): no answer", (unsigned)AVS_DEVICE);

	if (g_fn_edid != NULL) {
		memset(edid, 0, sizeof(edid));
		r = call_get_edid(g_fn_edid, edid);
		if (r == 0) {
			hlog("edid crc32=0x%08x mfg=%02x%02x", (unsigned)avs_edid_crc(edid, sizeof(edid)), edid[8],
			     edid[9]);
			dump_edid_file(edid, sizeof(edid));
		}
		else
			hlog("edid rc=0x%08x", (unsigned)r);
	}
}

/* ------------------------------------------------------ files and markers --- */

#define HZ_KEEP_MS 15000   /* how long the new mode has to be confirmed  */

static AvsMode g_saved;      /* the mode that was on screen before the switch */
static int     g_have_saved;
static int     g_switched;   /* this session changed the output mode */

static void path_marker(char *out, size_t n)
{
	snprintf(out, n, HZ_LOG_DIR "/hz_live-%s", g_title);
}

static void path_keep(char *out, size_t n)
{
	snprintf(out, n, HZ_LOG_DIR "/keep-%s", g_title);
}

static int file_exists(const char *path)
{
	int fd = sceKernelOpen(path, 0 /*O_RDONLY*/, 0);

	if (fd < 0)
		return 0;
	sceKernelClose(fd);
	return 1;
}

static int file_write(const char *path, const char *data, size_t len)
{
	int  fd = sceKernelOpen(path, 0x601 /*O_WRONLY|O_CREAT|O_TRUNC*/, 0666);
	long w;

	if (fd < 0)
		return 0;
	w = (long)sceKernelWrite(fd, data, len);
	sceKernelClose(fd);
	return w == (long)len;
}

static void hex_encode(const void *p, size_t n, char *out)
{
	static const char d[] = "0123456789abcdef";
	const uint8_t    *b = (const uint8_t *)p;
	size_t            i;

	for (i = 0; i < n; i++) {
		out[i * 2] = d[b[i] >> 4];
		out[i * 2 + 1] = d[b[i] & 15];
	}
	out[n * 2] = 0;
}

static int hex_nibble(int c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

static int hex_decode(void *p, size_t n, const char *in)
{
	uint8_t *b = (uint8_t *)p;
	size_t   i;

	for (i = 0; i < n; i++) {
		int hi = hex_nibble((unsigned char)in[i * 2]);
		int lo = hex_nibble((unsigned char)in[i * 2 + 1]);

		if (hi < 0 || lo < 0)
			return 0;
		b[i] = (uint8_t)((hi << 4) | lo);
	}
	return 1;
}

/* Reads up to eight hex digits without touching libc's strtoul. */
static uint32_t hex_u32(const char *s)
{
	uint32_t v = 0;
	int      i;

	for (i = 0; i < 8; i++) {
		int d = hex_nibble((unsigned char)s[i]);

		if (d < 0)
			break;
		v = (v << 4) | (uint32_t)d;
	}
	return v;
}

/*
 * The marker: the mode on screen before the switch and the display it belonged
 * to. Written before the display is touched, removed as soon as the mode is
 * back. Text so it can be read over FTP in the middle of an experiment.
 *
 *     hz120 v1
 *     edid=0x71cc4d27
 *     mode=<32 bytes, hex>
 */
static int marker_write(const AvsMode *pre, uint32_t edid_crc)
{
	char path[64], hex[65], body[160];
	int  n;

	path_marker(path, sizeof(path));
	hex_encode(pre, sizeof(*pre), hex);
	n = snprintf(body, sizeof(body), "hz120 v1\nedid=0x%08x\nmode=%s\n", (unsigned)edid_crc, hex);
	if (n <= 0 || (size_t)n >= sizeof(body))
		return 0;
	return file_write(path, body, (size_t)n);
}

static int marker_read(AvsMode *pre, uint32_t *edid_crc)
{
	char path[64], buf[160];
	int  fd;
	long n;
	char *p;

	path_marker(path, sizeof(path));
	fd = sceKernelOpen(path, 0 /*O_RDONLY*/, 0);
	if (fd < 0)
		return 0;
	n = (long)sceKernelRead(fd, buf, sizeof(buf) - 1);
	sceKernelClose(fd);
	if (n <= 0)
		return 0;
	buf[n] = 0;

	*edid_crc = 0;
	p = strstr(buf, "edid=0x");
	if (p != NULL)
		*edid_crc = hex_u32(p + 7);
	p = strstr(buf, "mode=");
	if (p == NULL)
		return 0;
	memset(pre, 0, sizeof(*pre));
	return hex_decode(pre, sizeof(*pre), p + 5) && avs_mode_valid(pre);
}

static void marker_remove(void)
{
	char path[64];

	path_marker(path, sizeof(path));
	(void)sceKernelUnlink(path);
}

/* ----------------------------------------------------------- the ini file --- */

static void read_title_cfg(HzCfg *cfg)
{
	char  path[64];
	char  buf[512];
	int   fd;
	long  n;

	hzcfg_default(cfg);
	snprintf(path, sizeof(path), HZCFG_DIR "/%s.ini", g_title);
	fd = sceKernelOpen(path, 0 /*O_RDONLY*/, 0);
	if (fd < 0) {
		hlog("cfg: %s absent -> no patch for this title", path);
		return;
	}
	n = (long)sceKernelRead(fd, buf, sizeof(buf) - 1);
	sceKernelClose(fd);
	if (n < 0)
		n = 0;
	buf[n] = 0;
	if (!hzcfg_parse(buf, (size_t)n, cfg))
		hlog("cfg: %s has no known key", path);
	hlog("cfg: hz120=%d cap=%d trust=0x%08x", cfg->hz120, cfg->cap, (unsigned)cfg->trust);
}

/* ------------------------------------------------------------- the switch --- */

/* Put the display back to refresh ordinal 3 - the saved descriptor when there
 * is one, otherwise the safest 1080p the console knows. `why` is only logged. */
static int revert_mode(const AvsMode *pre, const char *why)
{
	AvsMode cur, back;
	int32_t r;

	if (g_fn_change == NULL) {
		hlog("revert(%s): no change3 call - nothing done", why);
		return 0;
	}
	if (read_cur(&cur) != 0)
		memset(&cur, 0, sizeof(cur));          /* unknown: build_60 falls back */
	avs_mode_build_60(&back, pre, &cur);
	r = ask_mode(&back);
	hlog("revert(%s): ChangeOutputMode3 rc=0x%08x -> refresh=%llu res=%llu", why, (unsigned)r,
	     (unsigned long long)back.refresh_rate, (unsigned long long)back.resolution);
	return r == 0;
}

/* A marker on disk means an earlier load switched the mode and never put it
 * back: undo that first, before anything else is considered.
 *
 * Whether there is anything left to undo is read from the display itself: a
 * refresh in the 60 Hz family is the shell's own mode (the shell re-takes the
 * display when a title exits), so the marker has nothing to do any more and is
 * only dropped - which also keeps a resolution the user changed in the
 * meantime from being overwritten with the stale saved one. A display still on
 * 120 Hz - the session that switched it never got its mode back - is what the
 * saved descriptor is put back onto. */
static void recover_from_marker(void)
{
	char     path[64];
	AvsMode  pre, cur;
	uint32_t crc = 0, now;
	int      hz;

	path_marker(path, sizeof(path));
	if (!file_exists(path))
		return;
	if (!marker_read(&pre, &crc)) {
		hlog("marker: %s unreadable - going to 60 Hz and dropping it", path);
		revert_mode(NULL, "marker/bad");
		marker_remove();
		return;
	}
	now = read_edid_crc();
	if (crc != 0 && now != 0 && crc != now) {
		hlog("marker: display changed (saved 0x%08x, now 0x%08x) - not restoring the old mode", crc, now);
		revert_mode(NULL, "marker/other-display");
	} else {
		hz = (read_cur(&cur) == 0) ? avs_hz_from_code(cur.refresh_rate) : -1;
		if (hz == 60) {
			hlog("marker: display is already back at 60 Hz (refresh=%llu res=%llu) - dropping the marker (saved refresh=%llu res=%llu)",
			     (unsigned long long)cur.refresh_rate, (unsigned long long)cur.resolution,
			     (unsigned long long)pre.refresh_rate, (unsigned long long)pre.resolution);
		} else {
			hlog("marker: left behind (saved refresh=%llu res=%llu) - restoring it",
			     (unsigned long long)pre.refresh_rate, (unsigned long long)pre.resolution);
			revert_mode(&pre, "marker");
		}
	}
	marker_remove();
}

static void switch_to_120(const HzCfg *cfg)
{
	AvsMode  cur, want, back;
	char     keep[64];
	uint32_t crc;
	int32_t  r;
	int      i, kept = 0;

	if (g_fn_change == NULL || g_fn_cur == NULL) {
		hlog("switch: calls missing (change3=%d cur=%d) - nothing done", g_fn_change != NULL,
		     g_fn_cur != NULL);
		return;
	}
	if (read_cur(&cur) != 0) {
		hlog("switch: no current mode - nothing done");
		return;
	}
	if (cur.refresh_rate == AVS_HZ_120_CODE) {
		hlog("switch: already at 120 Hz - nothing done");
		return;
	}

	path_keep(keep, sizeof(keep));
	(void)sceKernelUnlink(keep);               /* a stale keep never confirms this run */

	crc = read_edid_crc();
	avs_mode_build_120(&want, &cur);
	if (!marker_write(&cur, crc)) {
		hlog("switch: marker could not be written - REFUSING to touch the display");
		return;
	}
	g_saved = cur;
	g_have_saved = 1;
	if (cur.resolution != (uint64_t)AVS_RES_1080P)
		hlog("switch: console is at res=%llu - asking for 1080p with the 120 Hz (the 120 Hz mode exists at 1080p only)",
		     (unsigned long long)cur.resolution);
	hlog("switch: asking for res=%llu refresh=13 (from refresh=%llu res=%llu enc=%u range=%u color=%u depth=%u)",
	     (unsigned long long)want.resolution, (unsigned long long)cur.refresh_rate,
	     (unsigned long long)cur.resolution, (unsigned)want.encoding, (unsigned)want.range,
	     (unsigned)want.colorimetry, (unsigned)want.depth);

	r = ask_120(&want, "switch");
	if (r != 0) {
		hlog("switch: ChangeOutputMode3 rc=0x%08x - the mode was NOT changed", (unsigned)r);
		marker_remove();
		g_have_saved = 0;
		return;
	}

	/* the readback is the only proof the console has */
	if (read_cur(&back) != 0) {
		hlog("switch: readback failed - reverting");
		revert_mode(&cur, "readback-failed");
		marker_remove();
		g_have_saved = 0;
		return;
	}
	hlog("switch: readback refresh=%llu (%dHz) res=%llu enc=%u range=%u color=%u depth=%u",
	     (unsigned long long)back.refresh_rate, avs_hz_from_code(back.refresh_rate),
	     (unsigned long long)back.resolution, (unsigned)back.encoding, (unsigned)back.range,
	     (unsigned)back.colorimetry, (unsigned)back.depth);
	if (back.refresh_rate != AVS_HZ_120_CODE) {
		hlog("switch: the console did not take 120 Hz - reverting");
		revert_mode(&cur, "not-120");
		marker_remove();
		g_have_saved = 0;
		return;
	}
	g_switched = 1;

	/* The settings app is not running while the game is: when the user enabled
	 * this title there, it wrote the fingerprint of the display it was looking
	 * at into the ini. Same display now = the confirmation already happened. A
	 * different display (or no trust at all) counts down as before. */
	if (cfg->trust != 0) {
		if (cfg->trust == crc) {
			(void)sceKernelUnlink(keep);
			hlog("keep: display 0x%08x is trusted by the ini - holding 120 Hz, no countdown",
			     (unsigned)crc);
			return;
		}
		hlog("keep: ini trusts 0x%08x but the display is 0x%08x - countdown as usual",
		     (unsigned)cfg->trust, (unsigned)crc);
	}

	for (i = 0; i < HZ_KEEP_MS / 250; i++) {
		if (file_exists(keep)) {
			kept = 1;
			break;
		}
		sceKernelUsleep(250000);
	}
	if (!kept) {
		hlog("keep: no keep file after %d s - reverting by itself", HZ_KEEP_MS / 1000);
		revert_mode(&cur, "no-keep");
		marker_remove();
		g_switched = 0;
		g_have_saved = 0;
		return;
	}
	(void)sceKernelUnlink(keep);
	hlog("keep: confirmed - holding 120 Hz until the title exits");
}

/*
 * On unload the mode goes back. If that is refused the marker stays on disk for
 * the next load to retry.
 *
 * Measured on the console (GoldHEN 2.4b18, FW 11.00, CUSA03041): plugin_unload
 * is NOT called when a title exits - the process is terminated and the plugin
 * log ends at plugin_load. So in practice recover_from_marker() at the next
 * load is the path that puts the display back; this hook stays for loaders that
 * do call it.
 */
static void revert_on_unload(void)
{
	if (g_switched && g_have_saved) {
		if (revert_mode(&g_saved, "unload")) {
			marker_remove();
			g_switched = 0;
			g_have_saved = 0;
		} else {
			hlog("unload: revert refused - the marker stays for the next load");
		}
		return;
	}
	recover_from_marker();                     /* does nothing without a marker */
}

/* --------------------------------------------------------------- the cap --- */
/*
 * sceVideoOutSetFlipRate(handle, rate) is a vblank divider: 0 = a flip on every
 * vblank, 1 = every 2nd, 2 = every 3rd, so the rate a title can present is
 * refresh / (rate + 1). GoldHEN's force_30_fps passes 1 on a 60 Hz output to
 * hold a title at 30 fps, which is where that arithmetic comes from. On a 120 Hz
 * output the same call gives 120 / 60 / 40 / 30 fps for rate 0 / 1 / 2 / 3.
 *
 * The hook replaces the game's own rate with the divider the ini asks for.
 * cap=0 (or no cap possible) passes the game's value through untouched and only
 * logs what it asked for. A cap that does not divide the refresh is rounded
 * DOWN to the next rate that does - a cap is "at most" - and the log line says
 * what it really gives.
 *
 * How it is hooked: see "pointing the import" below. No code is patched.
 */
typedef int32_t (*vo_setfliprate_fn)(int32_t handle, int32_t rate);
typedef int32_t (*vo_getflipstatus_fn)(int32_t handle, void *status);

/* sceVideoOutGetFlipStatus' own struct: num is the presented-flip counter. */
typedef struct {
	uint64_t num;
	uint64_t ptime;
	uint64_t stime;
	int64_t  flipArg;
	uint64_t reserved[2];
	int32_t  numGpuFlipPending;
	int32_t  numFlipPending;
	int32_t  currentBuffer;
	uint32_t reserved1;
} VoFlipStatus;

static int g_cap_want;      /* what the ini asked for, 0 = off               */
static int g_cap_div = -1;  /* forced rate, -1 = pass the game's own value   */
static int g_cap_gives;     /* fps that divider really gives on this display */
static int g_hz_seen;       /* refresh the divisor was computed for          */
static int g_flip_hooked;   /* the SubmitFlip import slot was pointed        */
static int g_cap_direct;    /* no SetFlipRate import in the title (CUSA57547):
                             * the divider is set on the handle the title
                             * flips with, at its first SubmitFlip           */

static volatile int     g_fr_calls;
static volatile int     g_fr_last = -1;
static volatile int32_t g_vout_handle;   /* handle the game passed to SetFlipRate */

/* The function the eboot's SetFlipRate import slot is pointed at. */
static int32_t cap_setfliprate(int32_t handle, int32_t rate)
{
	int      pass = rate;
	int      n;
	uint64_t t = sceKernelGetProcessTime();

	n = __atomic_fetch_add(&g_fr_calls, 1, __ATOMIC_RELAXED) + 1;
	if (g_vout_handle == 0)
		__atomic_store_n(&g_vout_handle, handle, __ATOMIC_RELEASE);
	if (g_cap_div >= 0)
		pass = g_cap_div;
	if (n <= 12 || rate != g_fr_last) {
		g_fr_last = rate;
		hlog("fliprate: game asked %d (handle=%d) -> passed %d; cap=%d on %d Hz gives %d fps (divisor %d, t=%llu)",
		     rate, handle, pass, g_cap_want, g_hz_seen, g_cap_gives, g_cap_div, (unsigned long long)t);
	}
	return ((vo_setfliprate_fn)g_fn_fliprate)(handle, pass);
}

/* -------------------------------------------------- pointing the import --- */
/*
 * Measured on CUSA03041 (GoldHEN 2.4b18, 21:13 and 21:16):
 *
 *  - An inline hook of sceVideoOutSetFlipRate (0x80045fde0) is a dead end. The
 *    export is an ordinary function whose first 14 bytes are
 *    55 48 89 e5 41 57 41 56 53 50 41 89 f6 e8 xx xx xx xx - a `call rel32`
 *    inside the window a detour has to copy. The SDK detour copies those bytes
 *    to a stub page 25 GB away, the relative call lands somewhere else and the
 *    title dies on its first call (the log ended right after the hook ran).
 *    Refusing a prologue that is not position-independent fixed the crash and
 *    left the cap doing nothing: that call cannot be relocated from there at
 *    all, so no inline hook of this export is possible.
 *
 *  - The export is not where the game calls from either: a hook on the
 *    sceVideoOutSubmitFlip export (0x80045f8a0, relocatable prologue, hook
 *    installed) never fired once while the game was presenting frames.
 *
 * What the game does use is its own import table: an 8-byte slot in the eboot's
 * data that holds the address of the export. Writing the address of the hook
 * function there is enough. No instruction is patched, nothing is relocated,
 * the original is reached by its real address and the hook is a plain C call.
 */
static void    *g_slot[16];
static uint64_t g_slot_orig[16];
static int      g_slot_n;

/* The eboot's own module: the one whose first segment starts at the load address
 * GoldHEN reported (see the note below on why its header is not there). 1 =
 * found, mi filled. */
static int eboot_info(OrbisKernelModuleInfo *mi)
{
	OrbisKernelModule handles[256];
	size_t            count = 0, i;

	if (sceKernelGetModuleList(handles, 256, &count) != 0)
		count = 0;
	if (count > 256)
		count = 256;

	for (i = 0; i < count; i++) {
		memset(mi, 0, sizeof(*mi));
		mi->size = sizeof(*mi);
		if (sceKernelGetModuleInfo(handles[i], mi) != 0)
			continue;
		if ((uint64_t)mi->segmentInfo[0].address == g_base)
			return 1;
	}
	return 0;
}

/*
 * The eboot itself cannot be found by an ELF header: measured on CUSA03041, at
 * the load address GoldHEN reports (0x400000) there is no 7f 45 4c 46 - the
 * loader maps the title's segments and leaves the header out. So the segments
 * come from the kernel: the module whose first segment starts at that address
 * is the eboot, and sceKernelGetModuleInfo gives its segments and protection.
 */
static int import_point(uint64_t orig, uint64_t repl, const char *what)
{
	OrbisKernelModule     handles[256];
	OrbisKernelModuleInfo mi;
	size_t                count = 0, i;
	uint32_t              s;
	int                   n = 0;

	if (sceKernelGetModuleList(handles, 256, &count) != 0)
		count = 0;
	if (count > 256)
		count = 256;

	for (i = 0; i < count; i++) {
		memset(&mi, 0, sizeof(mi));
		mi.size = sizeof(mi);
		if (sceKernelGetModuleInfo(handles[i], &mi) != 0)
			continue;
		if ((uint64_t)mi.segmentInfo[0].address != g_base)
			continue;
		hlog("import %s: module '%s' base 0x%llx segments=%u", what, mi.name,
		     (unsigned long long)g_base, (unsigned)mi.segmentCount);

		for (s = 0; s < mi.segmentCount && s < 4; s++) {
			uint64_t a, end;

			if (mi.segmentInfo[s].prot & 0x4)
				continue;              /* executable: never scanned */
			a = ((uint64_t)mi.segmentInfo[s].address + 7) & ~7ULL;
			end = (uint64_t)mi.segmentInfo[s].address + mi.segmentInfo[s].size;
			for (; a + 8 <= end; a += 8) {
				uintptr_t page;

				if (*(const uint64_t *)a != orig)
					continue;
				page = (uintptr_t)a & ~(uintptr_t)0x3fff;
				if (sceKernelMprotect((void *)page, 0x4000, VM_PROT_ALL) != 0) {
					hlog("import %s: slot 0x%llx not writable - skipped", what,
					     (unsigned long long)a);
					continue;
				}
				if (g_slot_n < 16) {
					g_slot[g_slot_n] = (void *)a;
					g_slot_orig[g_slot_n] = orig;
					g_slot_n++;
				}
				*(uint64_t *)a = repl;
				n++;
				hlog("import %s: slot 0x%llx -> hook %p", what, (unsigned long long)a,
				     (void *)repl);
			}
		}
		break;
	}
	if (n == 0)
		hlog("import %s: no data slot in the eboot holds 0x%llx - nothing pointed", what,
		     (unsigned long long)orig);
	return n;
}

/* ------------------------------------------------------------- eboot dump --- */
/*
 * A retail eboot cannot be read off the console: app.pkg holds it inside an
 * encrypted image, so the pkg over FTP is no use. The plugin runs inside the
 * title's process, where the eboot is mapped and decrypted, so one marker file
 * is enough to get a copy out:
 *
 *     /data/hz120/dump      present -> the next title that loads the plugin
 *                           writes /data/hz120/eboot-<TITLE>.bin and removes
 *                           the marker, so it happens once
 *
 * The file is the image as the kernel mapped it: file offset X is virtual
 * address (segment 0 address + X) and the gaps between segments stay zero, so a
 * disassembler works at the load addresses with no base adjustment. Nothing is
 * written without the marker.
 */
/*
 * The calls that pace a title: the GPU flip that ends a frame and the clocks a
 * loop can time itself with. A dump reports where the eboot keeps their
 * addresses (its import slots), because that slot address is what the code
 * reads - the only way to find the frame loop in a dump without symbols.
 * Reported only when a dump happens, so a normal log stays as it is.
 */
static const struct { const char *lib; const char *name; }
g_dump_probe[] = {
	{ "libSceGnmDriver.sprx", "sceGnmSubmitAndFlipCommandBuffers" },
	{ "libSceGnmDriver.sprx", "sceGnmSubmitCommandBuffers" },
	{ "libSceGnmDriver.sprx", "sceGnmSubmitDone" },
	{ "libSceVideoOut.sprx",  "sceVideoOutSubmitEopFlip" },
	{ "libSceVideoOut.sprx",  "sceVideoOutSubmitFlip" },
	{ "libSceVideoOut.sprx",  "sceVideoOutGetFlipStatus" },
	{ "libkernel.sprx",       "sceKernelUsleep" },
	{ "libkernel.sprx",       "sceKernelGetProcessTime" },
	{ "libSceRtc.sprx",       "sceRtcGetCurrentTick" },
};

static void dump_probe_slots(const char *lib, const char *name)
{
	OrbisKernelModuleInfo mi;
	void                 *fn = NULL;
	uint32_t              s;
	uint64_t              first = 0;
	int                   m, n = 0;

	m = mod_open(lib, name);
	if (!sym(m, name, &fn)) {
		hlog("dump: probe %s!%s not resolvable", lib, name);
		return;
	}
	if (eboot_info(&mi)) {
		for (s = 0; s < mi.segmentCount && s < 4; s++) {
			uint64_t a, end;

			if (mi.segmentInfo[s].prot & 0x4)
				continue;              /* executable: slots are data */
			a = ((uint64_t)mi.segmentInfo[s].address + 7) & ~7ULL;
			end = (uint64_t)mi.segmentInfo[s].address + mi.segmentInfo[s].size;
			for (; a + 8 <= end; a += 8) {
				if (*(const volatile uint64_t *)a != (uint64_t)fn)
					continue;
				if (n++ == 0)
					first = a;
			}
		}
	}
	hlog("dump: probe %s!%s fn=0x%llx slots=%d first=0x%llx", lib, name,
	     (unsigned long long)(uint64_t)fn, n, (unsigned long long)first);
}

static void dump_eboot_if_asked(void)
{
	enum { DUMP_CHUNK = 0x10000 };
	OrbisKernelModuleInfo mi;
	char                  path[64];
	uint32_t              s;
	uint64_t              base, end = 0, total = 0;
	unsigned              want = 0, done = 0;
	int                   fd, i;

	if (!file_exists(HZ_LOG_DIR "/dump"))
		return;
	if (!eboot_info(&mi) || mi.segmentCount == 0) {
		hlog("dump: eboot module not found - nothing written");
		return;
	}
	base = (uint64_t)mi.segmentInfo[0].address;
	for (s = 0; s < mi.segmentCount && s < 4; s++) {
		uint64_t e = (uint64_t)mi.segmentInfo[s].address + mi.segmentInfo[s].size;

		if (e > end)
			end = e;
	}
	for (i = 0; i < (int)(sizeof(g_dump_probe) / sizeof(g_dump_probe[0])); i++)
		dump_probe_slots(g_dump_probe[i].lib, g_dump_probe[i].name);
	snprintf(path, sizeof(path), HZ_LOG_DIR "/eboot-%s.bin", g_title);
	fd = sceKernelOpen(path, 0x601 /*O_WRONLY|O_CREAT|O_TRUNC*/, 0666);
	if (fd < 0) {
		hlog("dump: %s cannot be created - nothing written", path);
		return;
	}
	for (s = 0; s < mi.segmentCount && s < 4; s++) {
		uint64_t a = (uint64_t)mi.segmentInfo[s].address;
		uint64_t left = mi.segmentInfo[s].size;
		unsigned prot = (unsigned)mi.segmentInfo[s].prot;

		hlog("dump: segment %u at 0x%llx size %llu prot 0x%x", (unsigned)s,
		     (unsigned long long)a, (unsigned long long)left, prot);
		if (left == 0)
			continue;
		want++;
		if (prot == 0) {
			/* PROT_NONE: a read would fault, the region stays zero */
			hlog("dump: segment %u is not readable - left as zero", (unsigned)s);
			continue;
		}
		if (sceKernelLseek(fd, (off_t)(a - base), 0) != (off_t)(a - base)) {
			hlog("dump: seek to 0x%llx failed - stopping", (unsigned long long)(a - base));
			break;
		}
		while (left > 0) {
			size_t n = left > DUMP_CHUNK ? DUMP_CHUNK : (size_t)left;
			size_t w = sceKernelWrite(fd, (const void *)(uintptr_t)a, n);

			if (w != n) {
				hlog("dump: write failed at 0x%llx (%zu of %zu) - stopping",
				     (unsigned long long)a, w, n);
				left = 0;
				break;
			}
			a += (uint64_t)n;
			total += (uint64_t)n;
			left -= (uint64_t)n;
		}
		done++;
	}
	sceKernelClose(fd);
	if (done != 0 && done == want) {
		hlog("dump: %s written, %llu bytes (image 0x%llx at 0x%llx)", path,
		     (unsigned long long)total, (unsigned long long)(end - base),
		     (unsigned long long)base);
		(void)sceKernelUnlink(HZ_LOG_DIR "/dump");
	} else {
		hlog("dump: incomplete (%u of %u segments) - marker kept", done, want);
	}
}


/* ------------------------------------------- who else asks for a mode? --- */
/*
 * A title can ask for its own output mode after plugin_load and undo step 2
 * without this plugin logging a revert at all: measured on CUSA20499 (Cuphead),
 * the switch was made, the readback confirmed 120 Hz, the keep was trusted, the
 * log had no revert line - and the display was back at 60 Hz once the game's
 * own video init had run.
 *
 * The calls below are the ones that can do that. mode_census() resolves them and
 * reads the eboot's data segments for their addresses (the same slots
 * import_point writes); it only reports which of them this title imports and
 * writes nothing.
 */
typedef struct {
	const char *name;
	int         vo;      /* 1 = libSceVideoOut, 0 = libSceAvSetting */
	void       *fn;
	int         slots;
	uint64_t    first;
} ModeCall;

static ModeCall g_mode_call[] = {
	/* libSceAvSetting: the exported names of AvSetting.h, nothing invented */
	{ "sceAvSettingChangeOutputMode3",                           0, NULL, 0, 0 },
	{ "sceAvSettingChangeOutputMode2",                           0, NULL, 0, 0 },
	{ "sceAvSettingChangeOutputMode",                            0, NULL, 0, 0 },
	{ "sceAvSettingNotifyVideoOutMode",                          0, NULL, 0, 0 },
	{ "sceAvSettingNotifyAudioOutMode",                          0, NULL, 0, 0 },
	{ "sceAvSettingGetCurrentHdmiDeviceId",                      0, NULL, 0, 0 },
	{ "sceAvSettingGetDeviceInfo",                               0, NULL, 0, 0 },
	{ "sceAvSettingGetHdmiMonitorInfo",                          0, NULL, 0, 0 },
	{ "sceAvSettingIsSupportedVideoOutModeByHdmiMonitorInfo",    0, NULL, 0, 0 },
	{ "sceAvSettingIsSuspendedProcessOutputModeAvailable",       0, NULL, 0, 0 },
	{ "sceAvSettingIsSuspendedProcessOutputModeAvailable2",      0, NULL, 0, 0 },
	{ "sceAvSettingRemoveProcessOutputMode",                     0, NULL, 0, 0 },
	{ "sceAvSettingSetVideoOutputColorEffect",                   0, NULL, 0, 0 },
	/* libSceVideoOut: everything that can set, ask for or tear down a mode */
	{ "sceVideoOutConfigureOutputMode_",                         1, NULL, 0, 0 },
	{ "sceVideoOutConfigureOutputModeEx_",                       1, NULL, 0, 0 },
	{ "sceVideoOutConfigureOutputModeExSubmitDoneUnsafe_",       1, NULL, 0, 0 },
	{ "sceVideoOutSysConfigureOutputMode_",                      1, NULL, 0, 0 },
	{ "sceVideoOutModeSetAny_",                                  1, NULL, 0, 0 },
	{ "sceVideoOutSysUpdateRenderingMode",                       1, NULL, 0, 0 },
	{ "sceVideoOutSysUpdateDisplayParameter_",                   1, NULL, 0, 0 },
	{ "sceVideoOutSysUpdatePrivilege",                           1, NULL, 0, 0 },
	{ "sceVideoOutSysSetOutputCsc",                              1, NULL, 0, 0 },
	{ "sceVideoOutSysSetDcePipeMode",                            1, NULL, 0, 0 },
	{ "sceVideoOutSysSetDisplayParameters",                      1, NULL, 0, 0 },
	{ "sceVideoOutSysSetOverscanRatio",                          1, NULL, 0, 0 },
	{ "sceVideoOutOpen",                                         1, NULL, 0, 0 },
	{ "sceVideoOutClose",                                        1, NULL, 0, 0 },
	{ "sceVideoOutSetFlipRate",                                  1, NULL, 0, 0 },
	{ "sceVideoOutSubmitFlip",                                   1, NULL, 0, 0 },
	{ "sceVideoOutSubmitEopFlip",                                1, NULL, 0, 0 },
	{ "sceVideoOutGetFlipStatus",                                1, NULL, 0, 0 },
	{ "sceVideoOutGetResolutionStatus",                          1, NULL, 0, 0 },
	{ "sceVideoOutGetCurrentOutputMode_",                        1, NULL, 0, 0 },
	{ "sceVideoOutSysGetCurrentOutputMode_",                     1, NULL, 0, 0 },
	{ "sceVideoOutSysGetResolutionStatus",                       1, NULL, 0, 0 },
	{ "sceVideoOutSetBufferAttribute",                           1, NULL, 0, 0 },
	{ "sceVideoOutRegisterBuffers",                              1, NULL, 0, 0 },
	{ "sceVideoOutGetPortStatusInfo_",                           1, NULL, 0, 0 },
	{ "sceVideoOutGetHdmiMonitorInfo_",                          1, NULL, 0, 0 },
	{ "sceVideoOutGetCoredumpOutputMode",                        1, NULL, 0, 0 },
	{ "sceVideoOutSetWindowModeMargins",                         1, NULL, 0, 0 },
	/* libSceVideoOut names that are about HDR or about what the display can
	 * do: which of them a title imports is what says whether its HDR switch is
	 * a mode call, a tone map call or nothing at all (CUSA03041 imports none
	 * of the AvSetting ones and only the two mode calls above of the rest) */
	{ "sceVideoOutGetDeviceCapabilityInfo_",                     1, NULL, 0, 0 },
	{ "sceVideoOutSetToneMap_",                                  1, NULL, 0, 0 },
	{ "sceVideoOutSetGamutMetadata_",                            1, NULL, 0, 0 },
	{ "sceVideoOutGetHdmiMonitorInfoNoMask_",                    1, NULL, 0, 0 },
	{ "sceVideoOutHdmiMonitorInfoIsSupportedVideoOutMode_",      1, NULL, 0, 0 },
	{ "sceVideoOutGetDeviceInfoEx_",                             1, NULL, 0, 0 },
	{ "sceVideoOutSysGetMonitorInfo_",                           1, NULL, 0, 0 },
	{ "sceVideoOutSysGetDeviceCapabilityInfoByBusSpecifier_",    1, NULL, 0, 0 },
	{ "sceVideoOutSysIsSupportedByMonitorInfo_",                 1, NULL, 0, 0 },
	{ "sceVideoOutSysSetBlackLevel",                             1, NULL, 0, 0 },
};
#define MODE_CALL_N ((int)(sizeof(g_mode_call) / sizeof(g_mode_call[0])))

static void mode_census(void)
{
	OrbisKernelModuleInfo mi;
	uint32_t              s;
	int                   i, n = 0, missing = 0;

	for (i = 0; i < MODE_CALL_N; i++) {
		void *fn = NULL;
		if (sym(g_mode_call[i].vo ? g_vo : g_av, g_mode_call[i].name, &fn))
			g_mode_call[i].fn = fn;
		else
			missing++;
	}
	if (!eboot_info(&mi)) {
		hlog("census: no module starts at 0x%llx - nothing scanned",
		     (unsigned long long)g_base);
		return;
	}
	for (s = 0; s < mi.segmentCount && s < 4; s++) {
		uint64_t a, end;

		if (mi.segmentInfo[s].prot & 0x4)
			continue;
		a = ((uint64_t)mi.segmentInfo[s].address + 7) & ~7ULL;
		end = (uint64_t)mi.segmentInfo[s].address + mi.segmentInfo[s].size;
		for (; a + 8 <= end; a += 8) {
			uint64_t v = *(const volatile uint64_t *)a;

			if (v < 0x800000000ULL || v >= 0x900000000ULL)
				continue;              /* module addresses only */
			for (i = 0; i < MODE_CALL_N; i++) {
				if (g_mode_call[i].fn == NULL || (uint64_t)g_mode_call[i].fn != v)
					continue;
				if (g_mode_call[i].slots++ == 0) {
					g_mode_call[i].first = a;
					n++;
				}
			}
		}
	}
	for (i = 0; i < MODE_CALL_N; i++) {
		if (g_mode_call[i].slots > 0)
			hlog("census: imports %s (%d slot(s), first 0x%llx)", g_mode_call[i].name,
			     g_mode_call[i].slots, (unsigned long long)g_mode_call[i].first);
	}
	hlog("census: %d of %d names imported by this eboot, %d names not exported here", n,
	     MODE_CALL_N, missing);
}

/* How many data slots of the eboot hold this call's address (0 = not imported). */
static int mode_slots(const char *name)
{
	int i;

	for (i = 0; i < MODE_CALL_N; i++) {
		if (strcmp(g_mode_call[i].name, name) == 0)
			return g_mode_call[i].slots;
	}
	return 0;
}

/* ------------------------------------------------- watching the display --- */
/*
 * The question "who put the display back to 60 Hz" cannot be answered from the
 * mode calls alone when the title imports none of them (measured: CUSA20499
 * imports no ChangeOutputMode and no ConfigureOutputMode at all). So the mode is
 * read back during play: the title's own sceVideoOutSubmitFlip import slot is
 * the tick - every frame passes through it - and every 64th call the display
 * mode is read and a line is written when it differs from the last one seen.
 * Both the tick and the read are diagnostic; the flip itself is passed straight
 * through with the title's own arguments.
 */
typedef int32_t (*vo_submitflip_fn)(int32_t handle, int32_t buffer, int32_t flip_mode, int64_t flip_arg);

static volatile int g_flip_calls;
static uint64_t     g_watch_key;
static int          g_watch_have;
static uint64_t     g_watch_next;      /* sdk process time of the next read */

/* The whole descriptor is compared, depth included: a display that has been
 * moved to HDR (depth=36) or back to SDR (depth=24) is a change worth a line
 * even when the refresh and the resolution are the same as before. */
static void watch_poll(int force)
{
	AvsMode  m;
	uint64_t now = sceKernelGetProcessTime();
	uint64_t key;
	int      hz;

	if (!force && now < g_watch_next)
		return;
	g_watch_next = now + 500000ULL;    /* two reads a second at most */
	if (read_cur(&m) != 0)
		return;
	hz = avs_hz_from_code(m.refresh_rate);
	key = ((uint64_t)m.encoding << 56) | ((uint64_t)m.range << 48) |
	      ((uint64_t)m.colorimetry << 40) | ((uint64_t)m.depth << 32) |
	      ((uint64_t)m.refresh_rate << 16) | ((uint64_t)m.resolution & 0xffu);
	if (g_watch_have && key == g_watch_key)
		return;
	g_watch_have = 1;
	g_watch_key = key;
	hlog("watch: t=%llu ms after %d flips the display is refresh=%llu (%dHz) res=%llu enc=%u range=%u color=%u depth=%u",
	     (unsigned long long)(now / 1000ULL), (int)g_flip_calls,
	     (unsigned long long)m.refresh_rate, hz, (unsigned long long)m.resolution,
	     (unsigned)m.encoding, (unsigned)m.range, (unsigned)m.colorimetry, (unsigned)m.depth);
}

/*
 * cap=120 on a 120 Hz output is one flip per vblank: there is no divider to
 * set (rate 0 is the console's own default), and nothing in the VideoOut API
 * holds back a title that sends frames faster than the display presents them.
 * Measured on CUSA57547: the fps counter reads 150 and the game stalls to 30.
 *
 * So for that case only - the title has no SetFlipRate import and the divider
 * is 0 - the title's own flip status is the judge: the next flip is passed on
 * only while at most one earlier one is still pending. A title that waits for
 * its flips (what a vsynced title does) has nothing pending and is never
 * delayed; 20 ms is the ceiling, after that the flip goes through regardless,
 * and nothing here runs for caps other than 120 or for the hooked divider.
 */
static volatile uint64_t g_pace_sent;
static uint64_t          g_pace_base_num;
static uint64_t          g_pace_base_sent;
static int               g_pace_set;
static int               g_pace_lines;

static void pace_one_flip_in_flight(int32_t handle)
{
	VoFlipStatus st;
	uint64_t     t0 = sceKernelGetProcessTime(), now = t0;
	uint64_t     sent, done;
	int          held = 0;

	for (;;) {
		memset(&st, 0, sizeof(st));
		if (((vo_getflipstatus_fn)g_fn_flipstatus)(handle, &st) != 0)
			return;
		if (!g_pace_set) {
			g_pace_set = 1;
			g_pace_base_num = st.num;
			g_pace_base_sent = __atomic_load_n(&g_pace_sent, __ATOMIC_RELAXED);
		}
		sent = __atomic_load_n(&g_pace_sent, __ATOMIC_RELAXED) - g_pace_base_sent;
		done = st.num - g_pace_base_num;      /* a reset wraps huge: no wait */
		if (sent <= done + 1)
			break;
		if (now - t0 > 20000ULL)
			break;
		sceKernelUsleep(100);
		held++;
		now = sceKernelGetProcessTime();
	}
	if (held > 0 && g_pace_lines < 24) {
		g_pace_lines++;
		hlog("cap: pace: held the flip %llu us (%d flips in flight, budget 20000)",
		     (unsigned long long)(now - t0), held);
	}
}

static int32_t watch_submitflip(int32_t handle, int32_t buffer, int32_t flip_mode, int64_t flip_arg)
{
	int n = __atomic_fetch_add(&g_flip_calls, 1, __ATOMIC_RELAXED) + 1;

	/* No SetFlipRate import to point (CUSA57547 imports 4 of 41 VideoOut
	 * names and that is not one of them): the divider is set once, here, on
	 * the handle the title itself flips with. Same call and same arithmetic
	 * as the hooked path - only the caller differs. A title that never asks
	 * for a rate of its own never puts it back. cap=0 leaves this alone. */
	if (g_cap_direct && g_cap_div >= 0 && g_fn_fliprate != NULL) {
		static int done;
		if (__atomic_exchange_n(&done, 1, __ATOMIC_RELAXED) == 0) {
			int rc = ((vo_setfliprate_fn)g_fn_fliprate)(handle, g_cap_div);
			hlog("cap: SetFlipRate(handle=%d, rate=%d) rc=0x%08x -> %d fps (cap=%d)",
			     handle, g_cap_div, (unsigned)rc, g_cap_gives, g_cap_want);
		}
	}
	if (g_cap_direct && g_cap_div == 0 && g_fn_flipstatus != NULL)
		pace_one_flip_in_flight(handle);
	__atomic_fetch_add(&g_pace_sent, 1, __ATOMIC_RELAXED);
	if ((n & 0x3f) == 1)
		watch_poll(n == 1);
	return ((vo_submitflip_fn)g_fn_submitflip)(handle, buffer, flip_mode, flip_arg);
}

/*
 * sceVideoOutConfigureOutputMode_ and sceVideoOutModeSetAny_ - the pair Unity
 * uses on PS4 instead of the AvSetting calls. Measured on CUSA20499: the eboot
 * imports both (their addresses sit in its .data at 0x1a3d6c8 / 0x1a3d6b0), and
 * the display drops to 60 Hz within the first ten seconds of the title's video
 * init, right before the burst of SetFlipRate calls.
 *
 * ConfigureOutputMode_ is where a title asks for HDR: the mode struct on
 * CUSA03041's stack is ff0cffff00000020 - size 0x20, encoding/range "any",
 * colorimetry 12 (BT.2020 PQ), depth "any", refresh and resolution "any" -
 * while its ModeSetAny_ call carries colorimetry 0xff ("no HDR"). The call used
 * to be swallowed while 120 Hz was held (answered 0 without calling the
 * console), and that is why the HDR switch did nothing. Passed straight through
 * (the 1.0.6 probe) it does switch HDR - but the "any" resolution and refresh
 * are filled in by the console with its own system mode: with the console set
 * to 4K that is 2160p60, and 2160p60 with the HDR colour space is a mode this
 * project's monitor cannot lock at all, so the picture died. Hence the request
 * is rewritten here so that the console cannot pick 2160p (see
 * guard_vout_config); ModeSetAny_ carries no colour space and is passed through,
 * with the display put back on 120 Hz if the call left it.
 */
typedef int64_t (*vo_generic_fn)(uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5,
                                 uint64_t a6);

/*
 * The mode arguments of the two VideoOut calls below are structures on the
 * title's stack (0x7eeb1fd80, size 0x20 on CUSA03041): eight qwords are written
 * to the log so the shape of a request - an HDR one above all - can be read
 * back. Nothing outside the stack window is ever read, so a pointer that is not
 * a stack one is simply not dumped.
 */
static void dump_stack_qwords(const char *what, uint64_t p)
{
	if (p < 0x7e0000000ULL || p + 64ULL > 0x800000000ULL || (p & 7u) != 0)
		return;
	hlog("%s at 0x%llx: %llx %llx %llx %llx | %llx %llx %llx %llx", what, (unsigned long long)p,
	     (unsigned long long)((const uint64_t *)p)[0], (unsigned long long)((const uint64_t *)p)[1],
	     (unsigned long long)((const uint64_t *)p)[2], (unsigned long long)((const uint64_t *)p)[3],
	     (unsigned long long)((const uint64_t *)p)[4], (unsigned long long)((const uint64_t *)p)[5],
	     (unsigned long long)((const uint64_t *)p)[6], (unsigned long long)((const uint64_t *)p)[7]);
}

/*
 * The same 32 bytes read as fields. The qword dumps above show that the mode a
 * title hands to ConfigureOutputMode_ / ModeSetAny_ is the AvsMode layout, and
 * the byte that says HDR is the colour space: CUSA03041's ConfigureOutputMode_
 * call carries colorimetry=12 (BT.2020 PQ) while its ModeSetAny_ call carries
 * 0xff ("any"). Only the title's stack and the eboot image are read here; a
 * pointer from anywhere else is left alone.
 */
static void decode_mode(const char *what, uint64_t p)
{
	const AvsMode *m;
	int            ok = (p >= 0x400000ULL && p < 0x2000000ULL) ||
	                    (p >= 0x7e0000000ULL && p + 32ULL <= 0x800000000ULL);

	if (!ok || (p & 3u) != 0)
		return;
	m = (const AvsMode *)p;
	hlog("%s at 0x%llx: size=0x%x enc=%u range=%u colorimetry=%u (%s) depth=%u refresh=0x%llx resolution=0x%llx",
	     what, (unsigned long long)p, (unsigned)m->size, (unsigned)m->encoding,
	     (unsigned)m->range, (unsigned)m->colorimetry,
	     m->colorimetry == AVS_COLOR_BT2020PQ ? "HDR BT.2020 PQ" : "no HDR ask",
	     (unsigned)m->depth, (unsigned long long)m->refresh_rate,
	     (unsigned long long)m->resolution);
}

/*
 * Put the display back on 120 Hz if the title has just moved it, and say so.
 * `depth_hint` is the depth the title's request needs (AVS_DEPTH_HDR when it
 * asked for HDR, 0 = whatever the console reports): without it a re-ask made
 * from a 2160p60 descriptor - the mode a ConfigureOutputMode_ call falls back to
 * when the console is set to 4K - would be built at depth 24 and lose the HDR
 * the title had just turned on.
 */
static void reassert_120(const char *why, uint8_t depth_hint)
{
	AvsMode cur, want, back;
	int32_t r;

	if (g_fn_change == NULL || g_fn_cur == NULL)
		return;
	if (read_cur(&cur) != 0) {
		hlog("%s: display could not be read back - nothing done", why);
		return;
	}
	if (cur.refresh_rate == AVS_HZ_120_CODE && cur.resolution == (uint64_t)AVS_RES_1080P &&
	    (depth_hint == 0u || cur.depth == depth_hint)) {
		hlog("%s: display is refresh=13 (120Hz) res=%llu depth=%u - nothing to redo", why,
		     (unsigned long long)cur.resolution, (unsigned)cur.depth);
		return;
	}
	hlog("%s: display is refresh=%llu (%dHz) res=%llu depth=%u - asking for 120 Hz again", why,
	     (unsigned long long)cur.refresh_rate, avs_hz_from_code(cur.refresh_rate),
	     (unsigned long long)cur.resolution, (unsigned)cur.depth);
	avs_mode_build_120(&want, &cur);
	if (depth_hint != 0u && want.depth != depth_hint) {
		hlog("%s: depth %u from that mode -> %u (the colour space the title asked for)", why,
		     (unsigned)want.depth, (unsigned)depth_hint);
		want.depth = depth_hint;
	}
	r = ask_120(&want, why);
	if (r != 0) {
		hlog("%s: re-ask rc=0x%08x - the display stays at %dHz", why, (unsigned)r,
		     avs_hz_from_code(cur.refresh_rate));
		return;
	}
	if (read_cur(&back) == 0)
		hlog("%s: readback refresh=%llu (%dHz) res=%llu depth=%u", why,
		     (unsigned long long)back.refresh_rate, avs_hz_from_code(back.refresh_rate),
		     (unsigned long long)back.resolution, (unsigned)back.depth);
}

/*
 * The console's own system mode - the one it applies when a title's
 * ConfigureOutputMode_ request leaves resolution and refresh "any" - is the
 * mode that was on screen before the switch to 120 Hz. A shell set to 4K is
 * that, and it is what makes the title's own call land on 2160p60.
 */
static int system_mode_is_4k(void)
{
	return g_have_saved && g_saved.resolution != (uint64_t)AVS_RES_1080P;
}

/*
 * sceVideoOutConfigureOutputMode_(handle, reserved, const Mode *mode, options,
 * size_mode, size_options) - the mode is the third argument on the stack
 * (shadPS4's HLE reads the same six arguments; measured on CUSA03041 as
 * (0x4e110200, 0, 0x7eeb1fd80, 0, 0x20, 0x10)).
 *
 * The mode a title passes says "any" (0xff) for resolution and refresh and
 * carries the colour space it wants: 12 = BT.2020 PQ for HDR, 0xff = no HDR.
 * Handed to the console as it is, the "any" fields come back as the console's
 * own system mode - 2160p60 on a console set to 4K.
 *
 * Measured on CUSA03041 (FW 11.00, probes 3 and 4): the mode is not the
 * caller's to choose. Every form with a resolution in it was answered
 * 0x80290016 = ORBIS_VIDEO_OUT_ERROR_UNSUPPORTED_OUTPUT_MODE - res=11
 * refresh=13 at depth 36, the same at depth 24, and res=11 with the refresh
 * left "any" - so the resolution and refresh of this call are the console's
 * system mode, always, and the call is a colour-space switch made on top of
 * it. Handed the title's own "any" request the console switches to that system
 * mode with HDR: 1080p60 on a 1080p shell (and the re-ask below makes it
 * 1080p120 HDR - that is what works there), but 2160p60 on a 4K shell, a mode
 * this project's monitor cannot lock at all (EDID: TMDS tops out at 300 MHz).
 *
 * So the colour space is applied without ConfigureOutputMode_: the descriptor
 * that owns the display is sent again by sceAvSettingChangeOutputMode3 with the
 * title's colour space in it - byte 6, the same field and the same value as the
 * title's own mode struct - and nothing else changed: res=11, refresh=13,
 * encoding and range from the mode that is running, depth 36 for the HDR ask
 * (the depth the console's own HDR mode reports) with one retry at 24 if that
 * is refused. One switch at 1080p120: no 2160p, no 60 Hz step.
 *
 * A console set to 1080p still gets the title's own call as well, exactly as
 * before; a console set to 4K does not - its answer to that call is the 2160p60
 * HDR black screen - so the request is answered 0 with the display left on
 * 1080p120.
 */
static int64_t guard_vout_config(uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5,
                                 uint64_t a6)
{
	vo_generic_fn orig = (vo_generic_fn)g_fn_vout_config;
	int64_t       r;
	AvsMode       save, m, cur, back;
	int           fill, hdr, have_cur, stack_ok;

	hlog("game: sceVideoOutConfigureOutputMode_(0x%llx, 0x%llx, 0x%llx, 0x%llx, 0x%llx, 0x%llx) switched=%d",
	     (unsigned long long)a1, (unsigned long long)a2, (unsigned long long)a3,
	     (unsigned long long)a4, (unsigned long long)a5, (unsigned long long)a6, g_switched);
	decode_mode("game: ConfigureOutputMode_ mode", a3);
	dump_stack_qwords("game: cfg arg3 stack", a3);

	stack_ok = a3 >= 0x7e0000000ULL && a3 + 32ULL <= 0x800000000ULL && (a3 & 3u) == 0;

	fill = g_switched && stack_ok && *(const uint32_t *)a3 == (uint32_t)sizeof(AvsMode);
	if (fill) {
		memcpy(&save, (const void *)a3, sizeof(save));
		if (save.resolution == (uint64_t)AVS_RES_1080P &&
		    save.refresh_rate == AVS_HZ_120_CODE) {
			hlog("game: the mode the title made already is res=11 refresh=13 - passed unchanged");
			fill = 0;
		}
	}
	if (!fill) {
		r = orig(a1, a2, a3, a4, a5, a6);
		hlog("game: ConfigureOutputMode_ rc=0x%x - the title's own call was applied", (unsigned)r);
	} else {
		hdr = (save.colorimetry == AVS_COLOR_BT2020PQ);
		have_cur = (read_cur(&cur) == 0);

		/* the colour space the title asked for, put on the 1080p120 that is
		 * on screen by the call that owns the display */
		memset(&m, 0xff, sizeof(m));
		m.size = (uint32_t)sizeof(m);
		m.encoding = have_cur ? cur.encoding : 1u;
		m.range = have_cur ? cur.range : 1u;
		m.colorimetry = hdr ? AVS_COLOR_BT2020PQ
		                    : (g_have_saved ? g_saved.colorimetry
		                                    : (have_cur ? cur.colorimetry : 2u));
		m.depth = hdr ? AVS_DEPTH_HDR : AVS_DEPTH_SDR;
		m.resolution = (uint64_t)AVS_RES_1080P;
		m.refresh_rate = AVS_HZ_120_CODE;
		m.reserved[0] = 0u;
		r = ask_mode(&m);
		hlog("game: the title's colour space (%s) asked for on top of 1080p120: res=%llu refresh=%llu enc=%u range=%u colorimetry=%u depth=%u -> rc=0x%x",
		     hdr ? "HDR BT.2020 PQ" : "no HDR", (unsigned long long)m.resolution,
		     (unsigned long long)m.refresh_rate, (unsigned)m.encoding, (unsigned)m.range,
		     (unsigned)m.colorimetry, (unsigned)m.depth, (unsigned)r);
		if (r != 0 && m.depth != AVS_DEPTH_SDR) {
			m.depth = AVS_DEPTH_SDR;
			r = ask_mode(&m);
			hlog("game: the same request at depth=%u: rc=0x%x", (unsigned)m.depth,
			     (unsigned)r);
		}
		if (r == 0 && read_cur(&back) == 0)
			hlog("game: readback refresh=%llu res=%llu colorimetry=%u depth=%u",
			     (unsigned long long)back.refresh_rate, (unsigned long long)back.resolution,
			     (unsigned)back.colorimetry, (unsigned)back.depth);

		if (!system_mode_is_4k()) {
			r = orig(a1, a2, a3, a4, a5, a6);
			hlog("game: ConfigureOutputMode_ rc=0x%x - the title's own call was applied (console set to 1080p)",
			     (unsigned)r);
		} else {
			hlog("game: the title's own call was not made - a console set to 4K applies it as 2160p60%s; the display stays on 1080p120",
			     hdr ? " HDR" : "");
			r = 0;
		}
	}
	if (g_switched)
		reassert_120("after the title's ConfigureOutputMode_", 0u);
	return r;
}

static int64_t guard_vout_setany(uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5,
                                 uint64_t a6)
{
	vo_generic_fn orig = (vo_generic_fn)g_fn_vout_setany;
	int64_t       r = orig(a1, a2, a3, a4, a5, a6);

	hlog("game: sceVideoOutModeSetAny_(0x%llx, 0x%llx, 0x%llx, 0x%llx) rc=0x%llx switched=%d",
	     (unsigned long long)a1, (unsigned long long)a2, (unsigned long long)a3,
	     (unsigned long long)a4, (unsigned long long)r, g_switched);
	decode_mode("game: ModeSetAny_ mode", a1);
	if (g_switched)
		reassert_120("after the title's ModeSetAny_", 0u);
	return r;
}

/*
 * The two questions a title can ask before it offers an HDR switch: what the
 * device is capable of and what the port is running now. Both are passed
 * straight through and only logged - the answer is the console's, and the
 * capability word is written into a buffer that is usually a stack local, so
 * the dump is taken after the call. GetResolutionStatus is called often, so a
 * line is written only when what it returned has changed.
 */
static int64_t guard_resstat(uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5,
                             uint64_t a6)
{
	static uint32_t lw, lh, lflags;
	static uint64_t lhz;
	static int      have;
	vo_generic_fn   orig = (vo_generic_fn)g_fn_resstat;
	int64_t         r = orig(a1, a2, a3, a4, a5, a6);

	if (a2 >= 0x7e0000000ULL && a2 + 48ULL <= 0x800000000ULL && (a2 & 3u) == 0) {
		const uint32_t *s = (const uint32_t *)a2;
		uint64_t        hz = (uint64_t)s[4] | ((uint64_t)s[5] << 32);
		uint32_t        fl = s[7] & 0xffffu;

		if (!have || s[0] != lw || s[1] != lh || hz != lhz || fl != lflags) {
			have = 1;
			lw = s[0];
			lh = s[1];
			lhz = hz;
			lflags = fl;
			hlog("game: GetResolutionStatus(0x%x) rc=0x%x -> %ux%u refresh=%llu flags=0x%x",
			     (unsigned)a1, (unsigned)r, (unsigned)s[0], (unsigned)s[1],
			     (unsigned long long)hz, (unsigned)fl);
		}
	}
	return r;
}

static int64_t guard_devcap(uint64_t a1, uint64_t a2, uint64_t a3, uint64_t a4, uint64_t a5,
                            uint64_t a6)
{
	vo_generic_fn orig = (vo_generic_fn)g_fn_devcap;
	int64_t       r = orig(a1, a2, a3, a4, a5, a6);

	hlog("game: sceVideoOutGetDeviceCapabilityInfo_(0x%llx, 0x%llx, 0x%llx, 0x%llx) rc=0x%x",
	     (unsigned long long)a1, (unsigned long long)a2, (unsigned long long)a3,
	     (unsigned long long)a4, (unsigned)r);
	dump_stack_qwords("game: devcap arg2 stack", a2);
	dump_stack_qwords("game: devcap arg3 stack", a3);
	return r;
}

/*
 * The rewrite as the title's own call: the title's arguments, only the mode
 * replaced - with the same HDR-depth fallback ask_120 makes for the plugin's
 * own request (a depth the console refuses is asked again at 24 bits).
 */
static int32_t ask_as_game(avs_change3_fn orig, uint64_t dev, const void *p1, const uint32_t *p2,
                           AvsMode *want, const uint32_t *p4, const void *p5, uint64_t flags)
{
	int32_t r = orig(dev, p1, p2, want, p4, p5, flags);

	if (r == (int32_t)AVS_NOT_OFFERED) {
		hlog("game: 120 Hz rewrite answered 0x809a0005 - one retry with flag 0x8000");
		r = orig(dev, p1, p2, want, p4, p5, flags | AVS_FLAG_CONFIRM);
	}
	if (r != 0 && want->depth != AVS_DEPTH_SDR) {
		hlog("game: depth=%u at res=11 refresh=13 was refused (rc=0x%08x) - asking again at depth=24 (SDR, no HDR)",
		     (unsigned)want->depth, (unsigned)r);
		want->depth = AVS_DEPTH_SDR;
		r = orig(dev, p1, p2, want, p4, p5, flags);
		if (r == (int32_t)AVS_NOT_OFFERED)
			r = orig(dev, p1, p2, want, p4, p5, flags | AVS_FLAG_CONFIRM);
	}
	return r;
}

/*
 * The title's own ChangeOutputMode3, taken at its import slot while 120 Hz is
 * held. Any rate but 120 is rewritten to the 120 Hz mode built from the request
 * itself (the title's resolution, encoding, range, colorimetry and depth are
 * kept, only the rate changes - the rule avs_mode_build_120 already uses), and
 * the title still gets 0 back so it carries on as if its own mode had been
 * taken. If the rewrite is refused, 0 is returned as well: the title believes
 * it got what it asked for while the display stays where this plugin put it.
 * With g_switched clear (hz120 off, or a switch that was reverted) the call is
 * passed through untouched.
 */
static int32_t guard_change3(uint64_t dev, const void *p1, const uint32_t *p2, const AvsMode *mode,
                             const uint32_t *p4, const void *p5, uint64_t flags)
{
	avs_change3_fn orig = (avs_change3_fn)g_fn_change;
	AvsMode        want;
	int32_t        r;

	if (mode == NULL || !avs_mode_valid(mode)) {
		hlog("game: ChangeOutputMode3 without a usable mode (%p) flags=0x%llx - passed on",
		     (const void *)mode, (unsigned long long)flags);
		return orig(dev, p1, p2, mode, p4, p5, flags);
	}
	hlog("game: ChangeOutputMode3 asks refresh=%llu (%dHz) res=%llu enc=%u range=%u color=%u depth=%u flags=0x%llx",
	     (unsigned long long)mode->refresh_rate, avs_hz_from_code(mode->refresh_rate),
	     (unsigned long long)mode->resolution, (unsigned)mode->encoding, (unsigned)mode->range,
	     (unsigned)mode->colorimetry, (unsigned)mode->depth, (unsigned long long)flags);
	if (!g_switched || mode->refresh_rate == AVS_HZ_120_CODE)
		return orig(dev, p1, p2, mode, p4, p5, flags);

	avs_mode_build_120(&want, mode);
	r = ask_as_game(orig, dev, p1, p2, &want, p4, p5, flags);
	if (r != 0)
		hlog("game: 120 Hz rewrite rc=0x%08x - answering 0, the display is left at 120 Hz",
		     (unsigned)r);
	else
		hlog("game: request rewritten to refresh=13 (120Hz) res=%llu depth=%u - 120 Hz stays on",
		     (unsigned long long)want.resolution, (unsigned)want.depth);
	return 0;
}

/*
 * Presented frames, read where the game itself reads them: the flip counter of
 * sceVideoOutGetFlipStatus. Only called when the game polls its flip status; if
 * it never does there is simply no "flips:" line and GoldHEN's own on-screen
 * counter is the reading. Nothing here changes anything the game asked for.
 */
static int32_t cap_getflipstatus(int32_t handle, void *status)
{
	static uint64_t t0;
	static uint64_t last;
	static int      lines;
	uint64_t        now, dt, dnum;
	int32_t         r = ((vo_getflipstatus_fn)g_fn_flipstatus)(handle, status);

	if (r != 0 || g_cap_div < 0 || lines >= 90)
		return r;
	now = sceKernelGetProcessTime();
	dnum = ((const VoFlipStatus *)status)->num - last;
	last = ((const VoFlipStatus *)status)->num;
	if (t0 == 0) {
		t0 = now;
		return r;
	}
	dt = now - t0;
	if (dt < 2000000ULL)
		return r;
	if (dnum > 0 || lines == 0)
		hlog("flips: %llu in %u.%03u s = %llu fps (cap=%d, divisor %d)", (unsigned long long)dnum,
		     (unsigned)(dt / 1000000ULL), (unsigned)((dt % 1000000ULL) / 1000ULL),
		     (unsigned long long)(dnum * 1000000ULL / dt), g_cap_want, g_cap_div);
	lines++;
	t0 = now;
	return r;
}

static void cap_install(const HzCfg *cfg)
{
	AvsMode cur;
	int     hz = 0, k;

	g_cap_want = cfg->cap;
	if (g_fn_fliprate == NULL) {
		hlog("cap: sceVideoOutSetFlipRate not resolved - no cap in this title");
		return;
	}
	if (read_cur(&cur) == 0)
		hz = avs_hz_from_code(cur.refresh_rate);
	g_hz_seen = hz;
	if (g_cap_want > 0 && hz > 0) {
		k = (hz + g_cap_want - 1) / g_cap_want;   /* vblanks per presented frame */
		if (k < 1)
			k = 1;
		g_cap_gives = hz / k;
		g_cap_div = (k - 1 <= 8) ? k - 1 : -1;
	}
	hlog("cap: want=%d display=%dHz -> divisor=%d gives=%d fps", g_cap_want, hz, g_cap_div, g_cap_gives);

	if (import_point((uint64_t)g_fn_fliprate, (uint64_t)cap_setfliprate, "setfliprate") == 0) {
		/* Measured on CUSA57547: the eboot imports Open / SubmitFlip /
		 * SetBufferAttribute / RegisterBuffers and no SetFlipRate at all, so
		 * there is no slot to point and the cap used to be a no-op however it
		 * was set (cap=120 on a 120 Hz display ran free at 30-150 fps). The
		 * divider then goes on the handle the title flips with, once, from
		 * watch_submitflip - which needs the SubmitFlip slot to exist. */
		if (g_cap_div >= 0 && g_flip_hooked) {
			g_cap_direct = 1;
			hlog("cap: no SetFlipRate import in this title - divisor %d goes on the title's flip handle",
			     g_cap_div);
		} else {
			hlog("cap: the SetFlipRate import of this title was not found - no cap");
		}
		return;
	}
	if (g_cap_div >= 0 && g_fn_flipstatus != NULL)
		(void)import_point((uint64_t)g_fn_flipstatus, (uint64_t)cap_getflipstatus,
				   "getflipstatus");
}

/* The prx is about to be unloaded: the eboot must not keep calling the hook. */
static void cap_remove(void)
{
	int i;

	for (i = 0; i < g_slot_n; i++)
		*(uint64_t *)g_slot[i] = g_slot_orig[i];
	if (g_slot_n > 0)
		hlog("cap: %d import slot(s) restored", g_slot_n);
	g_slot_n = 0;
}

/* --------------------------------------------------------------- exports --- */

static int is_cusa_title(const char *t)
{
	int i;

	/* titleid is a 16-byte field: check the terminator at 9, never strlen. */
	if (t == NULL || strncmp(t, "CUSA", 4) != 0 || t[9] != 0)
		return 0;
	for (i = 4; i < 9; i++) {
		if (t[i] < '0' || t[i] > '9')
			return 0;
	}
	return 1;
}

int32_t attr_public __attribute__((force_align_arg_pointer))
plugin_load(int32_t argc, const char *argv[])
{
	struct proc_info pi;
	HzCfg            cfg;
	char             name[41];
	char             ver[7];
	int              pi_rc;
	uint32_t         sdk;

	(void)argc;
	(void)argv;

	sdk = sys_sdk_version();
	memset(&pi, 0, sizeof(pi));
	pi_rc = sys_sdk_proc_info(&pi);
	if (pi_rc != 0 || pi.titleid[0] == 0) {
		hlog("inert: GoldHEN proc_info failed (rc=%d) - nothing done", pi_rc);
		return 0;
	}
	/* the name/version fields are fixed-size and may not be terminated */
	memcpy(name, pi.name, sizeof(name) - 1);
	name[sizeof(name) - 1] = 0;
	memcpy(ver, pi.version, sizeof(ver) - 1);
	ver[sizeof(ver) - 1] = 0;

	if (!is_cusa_title(pi.titleid) || strstr(name, "SceShell") != NULL ||
	    strstr(name, "RemotePlay") != NULL || strstr(name, "SceSys") != NULL) {
		hlog("inert: process '%s' (title '%.15s') is not a game - nothing done", name, pi.titleid);
		return 0;
	}

	memcpy(g_title, pi.titleid, sizeof(g_title) - 1);
	g_base = pi.base_address;
	snprintf(g_log_path, sizeof(g_log_path), HZ_LOG_DIR "/hz120-%s.log", g_title);
	sceKernelMkdir(HZ_LOG_DIR, 0777);
	g_log_fd = sceKernelOpen(g_log_path, 0x209 /*O_WRONLY|O_CREAT|O_APPEND*/, 0666);

	/* HZ120_VERSION (common/hzcfg.h) is the release number the app logs too;
	 * the old internal "vN" build counter it replaces is in git history */
	hlog("plugin_load " HZ120_VERSION " (hz120 + 15s keep + fliprate cap + VideoOut mode guard + flip watch + HDR depth + HDR colour) title=%s name=%s appver=%s goldhen_sdk=0x%08x",
	     g_title, name, ver, (unsigned)sdk);

	read_title_cfg(&cfg);
	dump_eboot_if_asked();   /* no-op unless /data/hz120/dump exists */
	resolve_calls();
	log_state();

	/* a mode left switched by an earlier session goes back before anything new */
	recover_from_marker();

	if (cfg.hz120)
		switch_to_120(&cfg);
	else
		hlog("hz120=0 - the output mode is left alone");

	/* a title that asks for its own output mode from here on would undo that:
	 * the census reports which of those calls this eboot imports at all, the
	 * guard takes the one call whose argument shape is known, and the flip tick
	 * reads the display back while the title runs */
	if (cfg.hz120) {
		mode_census();
		if (g_switched && g_fn_change != NULL && mode_slots("sceAvSettingChangeOutputMode3") > 0)
			(void)import_point((uint64_t)g_fn_change, (uint64_t)guard_change3, "change3");
		if (g_fn_submitflip != NULL)
			g_flip_hooked =
				import_point((uint64_t)g_fn_submitflip, (uint64_t)watch_submitflip,
					     "submitflip") > 0;
		if (g_fn_vout_config != NULL && mode_slots("sceVideoOutConfigureOutputMode_") > 0)
			(void)import_point((uint64_t)g_fn_vout_config, (uint64_t)guard_vout_config, "voutcfg");
		if (g_fn_vout_setany != NULL && mode_slots("sceVideoOutModeSetAny_") > 0)
			(void)import_point((uint64_t)g_fn_vout_setany, (uint64_t)guard_vout_setany, "voutsetany");
		if (g_fn_resstat != NULL && mode_slots("sceVideoOutGetResolutionStatus") > 0)
			(void)import_point((uint64_t)g_fn_resstat, (uint64_t)guard_resstat, "resstat");
		if (g_fn_devcap != NULL && mode_slots("sceVideoOutGetDeviceCapabilityInfo_") > 0)
			(void)import_point((uint64_t)g_fn_devcap, (uint64_t)guard_devcap, "devcap");
	}

	/* the cap is computed from the mode the console ends up in, not the one we
	 * asked for: after a refused or reverted switch the divisor must still match
	 * the refresh that is really on screen */
	cap_install(&cfg);

	if (g_switched)
		hlog("plugin_load done: 120 Hz is on, cap=%d -> %d fps", g_cap_want, g_cap_gives);
	else
		hlog("plugin_load done: output mode unchanged, cap=%d -> %d fps", g_cap_want, g_cap_gives);
	return 0;
}

int32_t attr_public __attribute__((force_align_arg_pointer))
plugin_unload(int32_t argc, const char *argv[])
{
	(void)argc;
	(void)argv;

	hlog("plugin_unload: title is exiting");
	revert_on_unload();
	cap_remove();
	hlog("plugin_unload done (switched=%d, fliprate calls=%d)", g_switched, g_fr_calls);
	if (g_log_fd >= 0) {
		sceKernelClose(g_log_fd);
		g_log_fd = -1;
	}
	return 0;
}

/* The prx entry points (crt/crtprx.c calls these from _init/_fini). All the work
 * is in plugin_load, which GoldHEN calls with the plugin's arguments. */
int32_t attr_module_hidden module_start(int64_t argc, const void *args)
{
	(void)argc;
	(void)args;
	return 0;
}

int32_t attr_module_hidden module_stop(int64_t argc, const void *args)
{
	(void)argc;
	(void)args;
	return 0;
}

