#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "hzcfg.h"     /* common/: the ini parser the plugin uses too */

#include "config.h"
#include "log.h"
#include "net.h"
#include "remote.h"
#include "sha256.h"

/* The preset index, as read at startup: one entry per games/<TID>/ folder that
 * games/index.txt lists. */
static RemotePreset g_idx[REMOTE_MAX_PRESETS];
static int          g_n;

/* A title id as the list and the repo both spell it: CUSA + 5 digits. */
static int tid_ok(const char *s)
{
	int i;

	for (i = 0; i < 4; i++) {
		if (s[i] < 'A' || s[i] > 'Z')
			return 0;
	}
	for (; i < 9; i++) {
		if (s[i] < '0' || s[i] > '9')
			return 0;
	}
	return s[9] == 0;
}

static char *trim(char *s)
{
	char *e;

	while (*s == ' ' || *s == '\t' || *s == '\r' || *s == '\n')
		s++;
	e = s + strlen(s);
	while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n'))
		*--e = 0;
	return s;
}

/* Where everything is fetched from: REMOTE_BASE (GitHub), or what
 * /data/hz120/remote.txt says (config.h): the word `github` for the repo again,
 * or one http:// / https:// base ending in '/' - a mirror, or the repo served
 * off a PC. Blank lines and '#' comments are skipped; the first other line
 * decides. Read once per run; anything that is neither of the two falls back to
 * GitHub rather than breaking the features. */
static const char *remote_base(void)
{
	static char base[192];
	static int  loaded = 0;
	FILE       *f;
	char        line[192];

	if (loaded)
		return base;
	loaded = 1;
	snprintf(base, sizeof(base), "%s", REMOTE_BASE);
	f = fopen(REMOTE_OVERRIDE, "rb");
	if (f == NULL)
		return base;
	while (fgets(line, sizeof(line), f) != NULL) {
		char  *u = trim(line);
		size_t n = strlen(u);

		if (*u == 0 || *u == '#' || *u == ';')
			continue;
		if (strcmp(u, "github") == 0 || strcmp(u, "repo") == 0) {
			LOGI("remote: base: GitHub (%s says %s)", REMOTE_OVERRIDE, u);
		} else if ((strncmp(u, "http://", 7) == 0 || strncmp(u, "https://", 8) == 0) &&
		           n > 8 && n < sizeof(base) && u[n - 1] == '/') {
			snprintf(base, sizeof(base), "%s", u);
			LOGI("remote: base from %s: %s", REMOTE_OVERRIDE, base);
		} else {
			LOGE("remote: %s: '%s' is not an http(s) base ending in '/' nor "
			     "'github' - using GitHub", REMOTE_OVERRIDE, u);
		}
		break;
	}
	fclose(f);
	return base;
}

/* A file name out of the manifest, before it is turned into a URL and a path:
 * letters, digits, '.', '_', '-' only, no leading dot - so nothing in
 * build/latest.txt can walk out of build/ or /data/hz120. */
static int name_ok(const char *s)
{
	size_t i, n = strlen(s);

	if (n == 0 || n > 63 || s[0] == '.')
		return 0;
	for (i = 0; i < n; i++) {
		char c = s[i];

		if (!((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') ||
		      (c >= '0' && c <= '9') || c == '.' || c == '_' || c == '-'))
			return 0;
	}
	return 1;
}

static int hex64_ok(const char *s)
{
	int i;

	for (i = 0; s[i] != 0; i++) {
		char c = s[i];

		if (!((c >= '0' && c <= '9') || (c >= 'a' && c <= 'f')))
			return 0;
	}
	return i == 64;
}

/* ------------------------------------------------------------- the index --- */

/* One patch name, or ';'-separated names, out of the rest of an ini line (or
 * of an index line - the syntax is the same). A value is the rest of the line,
 * trimmed: GoldHEN's patch labels carry spaces and brackets ("60 FPS (With
 * Deltatime)"), so nothing is tokenised here. */
static void names_parse(char names[REMOTE_MAX_PATCH][REMOTE_PATCH_LEN], int *count,
                        char *v)
{
	for (;;) {
		char *semi = strchr(v, ';');
		char *nm;

		if (semi != NULL)
			*semi = 0;
		nm = trim(v);
		if (*nm != 0 && *count < REMOTE_MAX_PATCH) {
			snprintf(names[*count], REMOTE_PATCH_LEN, "%s", nm);
			(*count)++;
		}
		if (semi == NULL)
			return;
		v = semi + 1;
	}
}

/* Past `n` whitespace-separated words of `p`, at the first character of the
 * next one (the terminating NUL when the line ends there). */
static char *skip_words(char *p, int n)
{
	while (n-- > 0) {
		while (*p == ' ' || *p == '\t')
			p++;
		while (*p != 0 && *p != ' ' && *p != '\t')
			p++;
	}
	while (*p == ' ' || *p == '\t')
		p++;
	return p;
}

int remote_index_load(void)
{
	static char buf[NET_TEXT_MAX];
	char        url[256];
	char       *p;
	int         len = 0, status = 0, r, n = 0;

	g_n = 0;
	snprintf(url, sizeof(url), "%s%s", remote_base(), REMOTE_INDEX_PATH);
	r = net_get(url, buf, (int)sizeof(buf), &len, &status);
	if (r != NET_OK) {
		LOGI("remote: index: %s (status %d)",
		     r == NET_ERR_STATUS ? "not there" : "no answer", status);
		return r == NET_ERR_STATUS ? 0 : -1;
	}

	p = buf;
	while (*p != 0 && n < REMOTE_MAX_PRESETS) {
		char  tid[16];
		int   hz = 0, cap = 0;
		char *nl = strchr(p, '\n');
		char *line;

		if (nl != NULL)
			*nl = 0;
		line = trim(p);
		if (*line != 0 && *line != '#' && *line != ';' &&
		    sscanf(line, "%15s %d %d", tid, &hz, &cap) == 3 && tid_ok(tid)) {
			RemotePreset *e = &g_idx[n];
			char         *rest = skip_words(line, 3);

			memset(e, 0, sizeof(*e));
			snprintf(e->tid, sizeof(e->tid), "%s", tid);
			e->hz120 = hz ? 1 : 0;
			e->cap = cap;
			/* the GoldHEN half of the line, when the preset needs a
			 * patch (tools/mkgames.py):
			 *   TITLE_ID hz120 cap GAMEVER PATCH[;PATCH]
			 * the version is '-' when the ini has no gamever= */
			if (*rest != 0) {
				char *sp = rest;

				while (*sp != 0 && *sp != ' ' && *sp != '\t')
					sp++;
				if (*sp != 0) {
					*sp = 0;
					if (strcmp(rest, "-") != 0)
						snprintf(e->gamever,
						         sizeof(e->gamever), "%s", rest);
					names_parse(e->patchname, &e->npatches, sp + 1);
				}
			}
			n++;
		}
		if (nl == NULL)
			break;
		p = nl + 1;
	}
	g_n = n;
	LOGI("remote: index: %d preset(s) of %d bytes", n, len);
	return n;
}

int remote_index_count(void)
{
	return g_n;
}

const RemotePreset *remote_index_entry(const char *tid)
{
	int i;

	for (i = 0; i < g_n; i++) {
		if (strcmp(g_idx[i].tid, tid) == 0)
			return &g_idx[i];
	}
	return NULL;
}

int remote_index_find(const char *tid, int *hz120, int *cap)
{
	int i;

	for (i = 0; i < g_n; i++) {
		if (strcmp(g_idx[i].tid, tid) != 0)
			continue;
		if (hz120 != NULL)
			*hz120 = g_idx[i].hz120;
		if (cap != NULL)
			*cap = g_idx[i].cap;
		return 1;
	}
	return 0;
}

void remote_index_remember(const char *tid, int hz120, int cap, const RemoteIni *ini)
{
	RemotePreset *e = NULL;
	int           i, k;

	if (!tid_ok(tid))
		return;
	for (i = 0; i < g_n; i++) {
		if (strcmp(g_idx[i].tid, tid) == 0) {
			e = &g_idx[i];
			break;
		}
	}
	if (e == NULL) {
		if (g_n >= REMOTE_MAX_PRESETS)
			return;
		e = &g_idx[g_n++];
		memset(e, 0, sizeof(*e));
		snprintf(e->tid, sizeof(e->tid), "%s", tid);
	}
	e->hz120 = hz120 ? 1 : 0;
	e->cap = cap;
	if (ini != NULL) {
		snprintf(e->gamever, sizeof(e->gamever), "%s", ini->gamever);
		for (k = 0; k < ini->npatches && k < REMOTE_MAX_PATCH; k++)
			snprintf(e->patchname[k], REMOTE_PATCH_LEN, "%s", ini->patchname[k]);
		e->npatches = k;
	}
}

/* -------------------------------------------------------------- a preset --- */

/* The optional GoldHEN half of a preset, out of the same text hzcfg_parse has
 * just read:
 *
 *     gamever=01.29                  the APP_VER the preset was measured on
 *     patchname=Unlock FPS           the GoldHEN patch the title needs
 *     patchname=60 FPS;30 FPS Fix    two of them, one line or two
 *
 * They are read here and not in common/hzcfg.h because the plugin has no use
 * for them - hzcfg_parse ignores a key it does not know, which is the whole
 * reason the file can grow a half the plugin does not read. A value is the rest
 * of the line, trimmed: GoldHEN's patch names carry spaces and brackets
 * ("60 FPS (With Deltatime)"), so no tokenising, and ';' separates two names. */
static void preset_extra(char *text, RemoteIni *out)
{
	char *p = text;

	out->gamever[0] = 0;
	out->npatches = 0;
	while (*p != 0) {
		char *nl = strchr(p, '\n');
		char *line, *eq;

		if (nl != NULL)
			*nl = 0;
		line = trim(p);
		if (*line != 0 && *line != '#' && *line != ';' &&
		    (eq = strchr(line, '=')) != NULL) {
			char *k, *v;

			*eq = 0;
			k = trim(line);
			v = eq + 1;
			if (strcmp(k, "gamever") == 0)
				snprintf(out->gamever, sizeof(out->gamever), "%s", trim(v));
			else if (strcmp(k, "patchname") == 0)
				names_parse(out->patchname, &out->npatches, v);
		}
		if (nl == NULL)
			break;
		p = nl + 1;
	}
}

int remote_preset_fetch(const char *tid, RemoteIni *out)
{
	static char buf[NET_TEXT_MAX];
	char        url[256];
	HzCfg       cfg;
	int         len = 0, status = 0, r;

	memset(out, 0, sizeof(*out));
	if (!tid_ok(tid))
		return NET_ERR_NET;
	snprintf(url, sizeof(url), "%s%s%s/%s.ini", remote_base(), REMOTE_GAMES_DIR, tid, tid);
	r = net_get(url, buf, (int)sizeof(buf), &len, &status);
	if (r != NET_OK) {
		LOGI("remote: %s: %s (status %d)", url,
		     r == NET_ERR_STATUS ? "not there" : "no answer", status);
		return r;
	}
	hzcfg_default(&cfg);
	if (!hzcfg_parse(buf, (size_t)len, &cfg)) {
		LOGE("remote: %s has no hz120= / cap= line", url);
		return NET_ERR_STATUS;          /* an ini with nothing in it is no preset */
	}
	out->hz120 = cfg.hz120;
	out->cap = cfg.cap;
	preset_extra(buf, out);
	LOGI("remote: %s: hz120=%d cap=%d gamever=%s patch=%s%s (%d bytes)", tid, out->hz120,
	     out->cap, out->gamever[0] != 0 ? out->gamever : "-",
	     out->npatches > 0 ? out->patchname[0] : "-",
	     out->npatches > 1 ? " ..." : "", len);
	return NET_OK;
}

int remote_patch_fetch(const char *tid, char *buf, int max, int *len)
{
	char url[256];
	int  status = 0, r, n = 0;

	if (len != NULL)
		*len = 0;
	if (!tid_ok(tid))
		return NET_ERR_NET;
	snprintf(url, sizeof(url), "%s%s%s/%s.xml", remote_base(), REMOTE_GAMES_DIR, tid, tid);
	r = net_get(url, buf, max, &n, &status);
	if (r != NET_OK) {
		LOGI("remote: %s: %s (status %d)", url,
		     r == NET_ERR_STATUS ? "not there" : "no answer", status);
		return r;
	}
	if (len != NULL)
		*len = n;
	LOGI("remote: %s: %d bytes", url, n);
	return NET_OK;
}

/* --------------------------------------------------------------- a build --- */

/* Dotted numbers, so 1.0.10 is newer than 1.0.9 (a string compare is not);
 * a missing component counts as 0, so 1.0 == 1.0.0. */
int remote_ver_cmp(const char *a, const char *b)
{
	for (;;) {
		long va = 0, vb = 0;

		while (*a >= '0' && *a <= '9')
			va = va * 10 + (*a++ - '0');
		while (*b >= '0' && *b <= '9')
			vb = vb * 10 + (*b++ - '0');
		if (va != vb)
			return va < vb ? -1 : 1;
		if (*a == '.')
			a++;
		if (*b == '.')
			b++;
		if (*a == 0 && *b == 0)
			return 0;
		/* something that is neither a digit nor a dot: not a version */
		if ((*a < '0' || *a > '9') && (*b < '0' || *b > '9'))
			return 0;
	}
}

/* build/latest.txt -> b. Every field is checked: a manifest with a missing or
 * malformed prx_sha256= is no manifest, not a licence to download whatever
 * the server sends. 1 = usable. */
static int manifest_parse(char *text, RemoteBuild *b)
{
	char *p = text;

	memset(b, 0, sizeof(*b));
	while (*p != 0) {
		char *nl = strchr(p, '\n');
		char *line, *eq;

		if (nl != NULL)
			*nl = 0;
		line = trim(p);
		if (*line != 0 && *line != '#' && (eq = strchr(line, '=')) != NULL) {
			char *k, *v;

			*eq = 0;
			k = trim(line);
			v = trim(eq + 1);
			if (strcmp(k, "version") == 0)
				snprintf(b->ver, sizeof(b->ver), "%s", v);
			else if (strcmp(k, "prx") == 0)
				snprintf(b->prx, sizeof(b->prx), "%s", v);
			else if (strcmp(k, "prx_size") == 0)
				b->prx_size = atol(v);
			else if (strcmp(k, "prx_sha256") == 0)
				snprintf(b->prx_sha, sizeof(b->prx_sha), "%s", v);
			else if (strcmp(k, "pkg") == 0)
				snprintf(b->pkg, sizeof(b->pkg), "%s", v);
			else if (strcmp(k, "pkg_size") == 0)
				b->pkg_size = atol(v);
			else if (strcmp(k, "pkg_sha256") == 0)
				snprintf(b->pkg_sha, sizeof(b->pkg_sha), "%s", v);
		}
		if (nl == NULL)
			break;
		p = nl + 1;
	}
	if (b->ver[0] == 0 || !name_ok(b->prx) || !name_ok(b->pkg))
		return 0;
	if (!hex64_ok(b->prx_sha) || !hex64_ok(b->pkg_sha))
		return 0;
	if (b->prx_size <= 0 || b->prx_size > (16L << 20) ||
	    b->pkg_size <= 0 || b->pkg_size > (128L << 20))
		return 0;
	return 1;
}

int remote_update_check(RemoteBuild *b, const char *cur)
{
	static char buf[NET_TEXT_MAX];
	char        url[256];
	int         len = 0, status = 0, r;

	memset(b, 0, sizeof(*b));
	snprintf(url, sizeof(url), "%s%s", remote_base(), REMOTE_MANIFEST_PATH);
	r = net_get(url, buf, (int)sizeof(buf), &len, &status);
	if (r != NET_OK) {
		LOGI("remote: manifest: %s (status %d)",
		     r == NET_ERR_STATUS ? "not there" : "no answer", status);
		return -1;
	}
	if (!manifest_parse(buf, b)) {
		LOGE("remote: manifest: %d bytes, nothing usable in them", len);
		return -1;
	}
	LOGI("remote: latest is %s, this build is %s (prx %ld B, pkg %ld B)", b->ver, cur,
	     b->prx_size, b->pkg_size);
	return remote_ver_cmp(b->ver, cur) > 0 ? 1 : 0;
}

/* ----------------------------------------------------------- a download --- */

/* sha256 of exactly `expect` bytes in the file at `path`, as hex. 0 = hashed. */
static int file_hash(const char *path, long expect, char hex[65])
{
	FILE          *f = fopen(path, "rb");
	unsigned char *mem;
	size_t         got;
	int            r = -1;

	if (f == NULL)
		return -1;
	mem = malloc((size_t)expect);
	if (mem == NULL) {
		fclose(f);
		return -1;
	}
	got = fread(mem, 1, (size_t)expect, f);
	if (got == (size_t)expect && fgetc(f) == EOF) {   /* exactly, no more either */
		sha256_hex(mem, got, hex);
		r = 0;
	}
	free(mem);
	fclose(f);
	return r;
}

int remote_download(const char *name, long size, const char *sha, const char *path,
                    net_progress_fn progress, void *arg)
{
	char url[256], hex[65];
	long got = 0;
	int  status = 0, r;

	if (!name_ok(name) || size <= 0 || size > (128L << 20) || !hex64_ok(sha))
		return REMOTE_ERR_SIZE;
	snprintf(url, sizeof(url), "%s%s%s", remote_base(), REMOTE_BUILD_DIR, name);
	r = net_save(url, path, size, &got, &status, progress, arg);
	if (r != NET_OK) {
		LOGE("remote: %s: download failed (%d, status %d)", name, r, status);
		return r;
	}
	if (got != size) {
		LOGE("remote: %s: %ld bytes, the manifest says %ld", name, got, size);
		remove(path);
		return REMOTE_ERR_SIZE;
	}
	if (file_hash(path, size, hex) != 0) {
		LOGE("remote: %s: cannot read back %ld bytes to hash them", name, size);
		remove(path);
		return REMOTE_ERR_HASH;
	}
	if (strcmp(hex, sha) != 0) {
		LOGE("remote: %s: sha256 %s, the manifest says %s", name, hex, sha);
		remove(path);
		return REMOTE_ERR_HASH;
	}
	LOGI("remote: %s: %ld bytes, sha256 verified", name, got);
	return NET_OK;
}
