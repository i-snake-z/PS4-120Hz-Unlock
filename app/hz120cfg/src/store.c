#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "hzcfg.h"     /* common/: the ini parser the plugin uses too */

#include "config.h"
#include "log.h"
#include "order.h"
#include "store.h"

#define INI_MAX 65536

/* ------------------------------------------------------------------ io --- */

static long file_read(const char *path, char *buf, long max)
{
	FILE *f = fopen(path, "rb");
	long  n;

	if (f == NULL)
		return -1;
	n = (long)fread(buf, 1, (size_t)(max - 1), f);
	fclose(f);
	if (n < 0)
		return -1;
	buf[n] = 0;
	return n;
}

static int file_write(const char *path, const char *data, long len)
{
	FILE *f = fopen(path, "wb");
	int   ok;

	if (f == NULL)
		return -1;
	ok = fwrite(data, 1, (size_t)len, f) == (size_t)len;
	if (fclose(f) != 0)
		ok = 0;
	return ok ? 0 : -1;
}

int store_prx_present(void)
{
	FILE *f = fopen(HZ_PRX, "rb");   /* access() is not reliable in this libc */

	if (f == NULL)
		return 0;
	fclose(f);
	return 1;
}

/* ------------------------------------------------------------- titles --- */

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

static uint32_t le32(const uint8_t *p)
{
	return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static uint16_t le16(const uint8_t *p)
{
	return (uint16_t)(p[0] | (p[1] << 8));
}

/* One string entry out of a param.sfo (PSF, little endian). 1 = found. */
static int sfo_str(const uint8_t *d, long n, const char *want, char *out, size_t outn)
{
	uint32_t key_off, data_off, entries, i;

	if (n < 20 || memcmp(d, "\0PSF", 4) != 0 || outn < 2)
		return 0;
	key_off  = le32(d + 8);
	data_off = le32(d + 12);
	entries  = le32(d + 16);
	for (i = 0; i < entries && (long)(20 + (i + 1) * 16) <= n; i++) {
		const uint8_t *e = d + 20 + (long)i * 16;
		uint32_t       len = le32(e + 4), datarel = le32(e + 12);
		uint32_t       kpos = key_off + le16(e), dpos = data_off + datarel;
		const char    *key;
		size_t         k;

		if ((long)kpos >= n || (long)dpos >= n || (long)(dpos + len) > n)
			continue;
		key = (const char *)d + kpos;
		if (strcmp(key, want) != 0)
			continue;
		k = len < outn - 1 ? len : outn - 1;
		memcpy(out, d + dpos, k);
		out[k] = 0;
		while (k > 0 && (out[k - 1] == '\n' || out[k - 1] == '\r' || out[k - 1] == ' '))
			out[--k] = 0;
		return out[0] != 0;
	}
	return 0;
}

/* The package file name is the fallback for a readable label: app.json holds
 * the .pkg it was installed from ("/user/app/.../app.json"). */
static int appjson_name(const char *path, char *out, size_t outn)
{
	char  buf[1024], *p, *q, *base;
	size_t k = 0;

	if (file_read(path, buf, sizeof(buf)) < 0)
		return 0;
	p = strstr(buf, "\"url\"");
	if (p == NULL || (p = strchr(p, ':')) == NULL || (p = strchr(p, '"')) == NULL)
		return 0;
	base = p + 1;
	q = strchr(base, '"');
	if (q == NULL)
		return 0;
	for (p = base; p < q; p++) {
		if (*p == '/')
			base = p + 1;
	}
	if (q - base > 4 && (base[q - base - 4] == '.'))     /* ".pkg" */
		q -= 4;
	for (p = base; p < q && k < outn - 1; p++) {
		char c = *p;
		if (c == '.' || c == '_')
			c = ' ';
		out[k++] = c;
	}
	out[k] = 0;
	return k > 0;
}

/* The app.json fallback, in every place the title can be installed to: internal
 * storage first, then an extended-storage drive. 1 = a name came out of one. */
static int pkg_name(const char *tid, char *out, size_t outn)
{
	static const char *const k_paths[] = {
		APP_DIR      "/%s/app.json",
		APP_DIR_EXT0 "/%s/app.json",
		APP_DIR_EXT1 "/%s/app.json",
	};
	char   path[160];
	size_t k;

	for (k = 0; k < sizeof(k_paths) / sizeof(k_paths[0]); k++) {
		snprintf(path, sizeof(path), k_paths[k], tid);
		if (appjson_name(path, out, outn))
			return 1;
	}
	return 0;
}

/* The readable name, the content id and the installed version (APP_VER) out of
 * the console's own metadata. The private appmeta is the copy that carries
 * param.sfo (measured: /user/appmeta/<tid> holds icon0.png but no sfo); the
 * public one is still asked second. A title on extended storage keeps the same
 * two copies under an `external` folder, and the drive itself answers under
 * /mnt/ext0 (ext1: a second drive) - a title is filed in one of these places
 * only, so each is asked until one has the name. APP_VER is the number a
 * GoldHEN patch is picked by (goldpatch.c, tools/gamever.py reads the same
 * entry off the console's FTP for the repo's .ini files). */
static void title_meta(const char *tid, char *name, size_t namen, char *cid, size_t cidn,
                       char *ver, size_t vern)
{
	static const char *const k_sfo[] = {
		APPMETA_PRIV     "/%s/param.sfo",
		APPMETA_PRIV_EXT "/%s/param.sfo",
		APPMETA_DIR      "/%s/param.sfo",
		APPMETA_EXT      "/%s/param.sfo",
		APPMETA_EXT0     "/%s/param.sfo",
		APPMETA_EXT1     "/%s/param.sfo",
	};
	char    path[160];
	uint8_t sfo[4096];
	size_t  k;

	name[0] = cid[0] = ver[0] = 0;
	for (k = 0; k < sizeof(k_sfo) / sizeof(k_sfo[0]); k++) {
		long n;

		snprintf(path, sizeof(path), k_sfo[k], tid);
		if ((n = file_read(path, (char *)sfo, (long)sizeof(sfo))) <= 0)
			continue;
		if (name[0] == 0)
			(void)sfo_str(sfo, n, "TITLE", name, namen);
		if (cid[0] == 0)
			(void)sfo_str(sfo, n, "CONTENT_ID", cid, cidn);
		if (ver[0] == 0)
			(void)sfo_str(sfo, n, "APP_VER", ver, vern);
		if (name[0] != 0 && ver[0] != 0)
			return;
	}
	if (pkg_name(tid, name, namen))
		return;
	name[0] = 0;
}

/* ------------------------------------------------------ the title text --- */

/*
 * A TITLE in a param.sfo is UTF-8; the bitmap font holds ASCII 0x20..0x7e and
 * Latin-1 0xa0..0xff (font.c), and gfx.c decodes UTF-8 and draws '?' for a
 * character with no glyph. So the name is reduced here, once, as it is read, to
 * what the screen can draw: a Latin-1 letter keeps its accent ("Pokémon" stays
 * "Pokémon", "Ação" keeps its cedilla - it goes out as the same two UTF-8 bytes
 * it came in as), the letters just outside Latin-1 (Ōkami's Ō, U+0100..U+017F)
 * lose it, the punctuation that has an ASCII twin is mapped, and everything
 * else is dropped (™ ® © ° and other symbols, "?" included - it cannot be told
 * apart from the '?' of a missing glyph). A byte that is not UTF-8 at all is
 * read as Latin-1 and folded to ASCII. Spaces left by a dropped character
 * collapse into one.
 */

/* U+00C0..U+00FF -> ASCII, one char per codepoint, 0 = nothing to show. Only
 * for a byte that came in as Latin-1 rather than UTF-8: a UTF-8 Latin-1 letter
 * is kept as it is (title_clean below). */
static const char k_lat1[] = "AAAAAAACEEEEIIIIDNOOOOO" "\0" "OUUUUYTs"
                             "aaaaaaaceeeeiiiidnooooo" "\0" "ouuuuyty";

/* U+0100..U+017F -> ASCII: Ā->A ... Ō->O ... Ž->Z */
static const char k_lat_a[] = "AaAaAaCcCcCcCcDdDdEeEeEeEeEeGgGgGgGgHhHh"
                              "IiIiIiIiIiIiJjKkkLlLlLlLlLlNnNnNnnNn"
                              "OoOoOoOoRrRrRrSsSsSsSsTtTtTtUuUuUuUuUuUu"
                              "WwYyYZzZzZzs";

/* codepoints outside those ranges; anything not listed is dropped. The 0x8x
 * and 0x9x entries are the same marks as Windows-1252 bytes, for a title that
 * was not written as UTF-8. */
static const struct {
	uint16_t cp;
	char     a;
} k_xlat[] = {
	{ 0x00A0, ' '  },                                            /* no-break space */
	{ 0x00B7, '-'  }, { 0x2022, '-'  }, { 0x2212, '-'  }, { 0x0095, '-'  },
	{ 0x2010, '-'  }, { 0x2011, '-'  }, { 0x2012, '-'  }, { 0x2013, '-'  },
	{ 0x2014, '-'  }, { 0x2015, '-'  }, { 0x0096, '-'  }, { 0x0097, '-'  },
	{ 0x2018, '\'' }, { 0x2019, '\'' }, { 0x201A, '\'' }, { 0x2032, '\'' },
	{ 0x0091, '\'' }, { 0x0092, '\'' },
	{ 0x201C, '"'  }, { 0x201D, '"'  }, { 0x201E, '"'  }, { 0x2033, '"'  },
	{ 0x0093, '"'  }, { 0x0094, '"'  },
	{ 0x2026, '.'  }, { 0x0085, '.'  },
};

/* ASCII for one codepoint, 0 when there is none. */
static char xlat(uint32_t cp)
{
	size_t i;

	if (cp < 0x80)
		return (char)cp;
	if (cp >= 0xC0 && cp <= 0xFF)
		return k_lat1[cp - 0xC0];
	if (cp >= 0x100 && cp <= 0x17F)
		return k_lat_a[cp - 0x100];
	for (i = 0; i < sizeof(k_xlat) / sizeof(k_xlat[0]); i++) {
		if (k_xlat[i].cp == cp)
			return k_xlat[i].a;
	}
	return 0;
}

/* Reduce a title to the ASCII the font can draw (see above). In place: the
 * result is never longer than the input. */
static void title_clean(char *s)
{
	int len = (int)strlen(s);
	int i = 0, o = 0, gap = 1;    /* gap: the last char written is a space */

	while (i < len) {
		unsigned char c = (unsigned char)s[i];
		uint32_t      cp = c;
		char          a;
		int           n = 1, j;

		if (c >= 0xC0 && c < 0xF8) {          /* a UTF-8 lead byte */
			int need = c >= 0xF0 ? 4 : c >= 0xE0 ? 3 : 2;

			if (i + need > len)
				break;                /* cut off mid-character by the name
				                       * buffer: there is no letter to
				                       * show, so the tail goes too */
			for (j = 1; j < need && ((unsigned char)s[i + j] & 0xC0) == 0x80; j++)
				;
			if (j == need) {          /* one whole character */
				cp = (uint32_t)(c & (need == 2 ? 0x1F : need == 3 ? 0x0F : 0x07));
				for (j = 1; j < need; j++)
					cp = (cp << 6) | (uint32_t)((unsigned char)s[i + j] & 0x3F);
				n = need;
			}
			/* not UTF-8 after all: read the byte as Latin-1 and go on */
		}
		i += n;

		if (n == 2 && cp >= 0xC0 && cp <= 0xFF && cp != 0xD7 && cp != 0xF7) {
			/* a Latin-1 letter the font draws: keep the accent, in the two
			 * bytes it came in as (never longer, so in place is safe) */
			s[o++] = (char)(0xC0 | ((cp >> 6) & 0x1F));
			s[o++] = (char)(0x80 | (cp & 0x3F));
			gap = 0;
			continue;
		}

		a = (cp < 0x20 || cp == 0x7F) ? 0 : xlat(cp);
		if (a == '?')
			a = 0;                        /* never show a '?' in a title */
		if (a == ' ') {
			if (gap)
				continue;
			gap = 1;
		} else if (a == 0) {
			continue;
		} else {
			gap = 0;
		}
		s[o++] = a;
	}
	if (o > 0 && s[o - 1] == ' ')
		o--;
	s[o] = 0;
}

#if STORE_HIDE_HOMEBREW
/* 1 = a title the console itself would call a retail game: a CUSA title id, or
 * a Sony-style content id (UP/EP/JP/HP/IP + a publisher number that is not
 * 0000). Homebrew packages carry a made-up id instead - IV0000-APOL00004,
 * ED1234-LAPY20009, IV0002-NPXS39041 - which is what tells them apart here. */
static int is_retail(const char *tid, const char *cid)
{
	static const char *pub[] = { "UP", "EP", "JP", "HP", "IP" };
	size_t            i;

	if (strncmp(tid, "CUSA", 4) == 0)
		return 1;
	if (strlen(cid) < 6)
		return 0;
	for (i = 0; i < sizeof(pub) / sizeof(pub[0]); i++) {
		const char *d = cid + 2;
		int         j;

		if (strncmp(cid, pub[i], 2) != 0)
			continue;
		for (j = 0; j < 4; j++) {
			if (d[j] < '0' || d[j] > '9')
				return 0;
		}
		return strncmp(d, "0000", 4) != 0;
	}
	return 0;
}
#endif

/* ------------------------------------------------ the plugins.ini text --- */

static char *trim(char *s)
{
	char *e;

	while (*s == ' ' || *s == '\t' || *s == '\r')
		s++;
	e = s + strlen(s);
	while (e > s && (e[-1] == ' ' || e[-1] == '\t' || e[-1] == '\r' || e[-1] == '\n'))
		*--e = 0;
	return s;
}

static int eq_nocase(const char *a, const char *b)
{
	while (*a != 0 && *b != 0) {
		char ca = *a++, cb = *b++;
		if (ca >= 'A' && ca <= 'Z')
			ca = (char)(ca + 32);
		if (cb >= 'A' && cb <= 'Z')
			cb = (char)(cb + 32);
		if (ca != cb)
			return 0;
	}
	return *a == 0 && *b == 0;
}

/* 1 = plugins.ini lists HZ_PRX under [tid]. */
static int plugins_has(const char *buf, const char *tid)
{
	char        head[24];
	int         inside = 0;
	const char *p = buf;

	snprintf(head, sizeof(head), "[%s]", tid);
	while (*p != 0) {
		const char *nl = strchr(p, '\n');
		char        line[256];
		size_t      len = nl ? (size_t)(nl - p) : strlen(p);
		char       *t;

		if (len >= sizeof(line))
			len = sizeof(line) - 1;
		memcpy(line, p, len);
		line[len] = 0;
		t = trim(line);
		if (t[0] == '[')
			inside = eq_nocase(t, head);
		else if (inside && eq_nocase(t, HZ_PRX))
			return 1;
		if (nl == NULL)
			break;
		p = nl + 1;
	}
	return 0;
}

/*
 * Add (want = 1) or remove (want = 0) the HZ_PRX line under [tid]. Everything
 * else in the file is kept byte for byte, comments included. 0 = written,
 * 1 = nothing to change, -1 = a file error.
 */
static int plugins_edit(const char *tid, int want)
{
	static char buf[INI_MAX];
	static char out[INI_MAX];
	char        head[24];
	char       *p, *nl, *sec = NULL, *sec_end = NULL;
	long        n, o = 0;
	int         has_prx = 0, others = 0, skip_section;

	n = file_read(PLUGINS_INI, buf, INI_MAX);
	if (n < 0) {
		buf[0] = 0;
		n = 0;
	}
	/* file_read stops one byte short of INI_MAX: that many bytes means the
	 * rest of the file is not in the copy, and rewriting it from there would
	 * cut the tail off a file that is not ours alone. Nothing to change,
	 * then - a failure the caller reports instead of a silent truncation. */
	if (n >= INI_MAX - 1) {
		LOGE("%s is bigger than %d bytes - not editing it", PLUGINS_INI, INI_MAX - 1);
		return -1;
	}
	snprintf(head, sizeof(head), "[%s]", tid);

	/* pass 1: where the section is, and what it holds today */
	p = buf;
	while (p < buf + n) {
		char   line[256];
		char  *t;
		size_t len;

		nl = strchr(p, '\n');
		len = nl ? (size_t)(nl - p) : (size_t)((buf + n) - p);
		if (len >= sizeof(line))
			len = sizeof(line) - 1;
		memcpy(line, p, len);
		line[len] = 0;
		t = trim(line);

		if (sec == NULL) {
			if (eq_nocase(t, head))
				sec = p;
		} else if (t[0] == '[') {
			sec_end = p;
			break;
		} else if (eq_nocase(t, HZ_PRX)) {
			has_prx = 1;
		} else if (t[0] != 0) {
			others++;
		}
		if (nl == NULL)
			break;
		p = nl + 1;
	}
	if (sec != NULL && sec_end == NULL)
		sec_end = buf + n;
	skip_section = (!want && sec != NULL && has_prx && others == 0);

	/* pass 2: rebuild, every line that is not ours kept as it was */
	p = buf;
	while (p < buf + n) {
		char   line[256];
		char  *t;
		size_t len;
		int    skip = 0;

		nl = strchr(p, '\n');
		len = nl ? (size_t)(nl - p) : (size_t)((buf + n) - p);
		if (len >= sizeof(line))
			len = sizeof(line) - 1;
		memcpy(line, p, len);
		line[len] = 0;
		t = trim(line);

		if (sec != NULL && p >= sec && p < sec_end) {
			if (skip_section)
				skip = 1;
			else if (!want && eq_nocase(t, HZ_PRX))
				skip = 1;
		}
		if (!skip) {
			memcpy(out + o, p, len);
			o += (long)len;
			if (nl != NULL)
				out[o++] = '\n';
			/* the prx line goes first in its section */
			if (want && sec != NULL && p == sec && !has_prx) {
				if (nl == NULL)
					out[o++] = '\n';
				memcpy(out + o, HZ_PRX "\n", sizeof(HZ_PRX "\n") - 1);
				o += (long)(sizeof(HZ_PRX "\n") - 1);
			}
		}
		if (nl == NULL)
			break;
		p = nl + 1;
	}

	/* enabled but the file has no section for this title yet */
	if (want && sec == NULL) {
		if (o > 0 && out[o - 1] != '\n')
			out[o++] = '\n';
		if (o > 0)
			out[o++] = '\n';
		if (snprintf(out + o, (size_t)(INI_MAX - o), "[%s]\n" HZ_PRX "\n", tid) > 0)
			o += (long)strlen(out + o);
	}

	if (o == n && (n == 0 || memcmp(out, buf, (size_t)n) == 0))
		return 1;                             /* already exactly that */
	return file_write(PLUGINS_INI, out, o);
}

/* ------------------------------------------------------------ the list --- */

/* 1 = added, 0 = already listed, -1 = homebrew (left out), -2 = the list is
 * full - the two "nothing happened" cases have to be told apart, or a title
 * that did not fit looks exactly like a title that was already there. */
static int add_title(Title *list, int *n, int max, const char *tid, const char *plugins)
{
	char        path[128], buf[512], cid[64];
	long        k;
	int         i;
	HzCfg       cfg;

	for (i = 0; i < *n; i++) {
		if (strcmp(list[i].tid, tid) == 0)
			return 0;
	}
	if (*n >= max)
		return -2;

	hzcfg_default(&cfg);
	snprintf(path, sizeof(path), CFG_DIR "/%s.ini", tid);
	k = file_read(path, buf, (long)sizeof(buf));
	if (k > 0)
		hzcfg_parse(buf, (size_t)k, &cfg);

	memset(&list[*n], 0, sizeof(list[*n]));
	snprintf(list[*n].tid, sizeof(list[*n].tid), "%s", tid);
	title_meta(tid, list[*n].name, sizeof(list[*n].name), cid, sizeof(cid),
	           list[*n].ver, sizeof(list[*n].ver));
	title_clean(list[*n].name);
	list[*n].in_plugins = plugins_has(plugins, tid);

#if STORE_HIDE_HOMEBREW
	/* the plugin is for games; a title the user already set up (an ini, or the
	 * prx line in plugins.ini) stays so nothing they touched goes unreachable */
	if (k <= 0 && !list[*n].in_plugins && !is_retail(tid, cid)) {
		LOGI("store: %s (%s) is not a retail title - left out", tid,
		     cid[0] != 0 ? cid : "no content id");
		return -1;
	}
#endif
	list[*n].ini_found = k > 0;
	list[*n].hz120 = cfg.hz120;
	list[*n].cap = cfg.cap;
	list[*n].trust = cfg.trust;
	(*n)++;
	return 1;
}

/*
 * Every folder a title's appmeta can be filed in, in the order they are listed
 * (config.h has the layout): internal storage, the `external` folder that holds
 * the titles installed on a USB HDD formatted as extended storage - the one a
 * readdir of /user/appmeta alone sees only as a directory named `external`,
 * which is why those titles never reached the grid - and the drive itself
 * under /mnt/ext0 (ext1: a second drive). A console without an extended drive
 * answers ENOENT to the three external roots and the loop just goes on; the
 * two views of the same drive add the title once (add_title drops a title id
 * it already has), so listing both costs nothing.
 */
static const char *const k_appmeta_roots[] = {
	APPMETA_DIR,
	APPMETA_EXT,
	APPMETA_EXT0,
	APPMETA_EXT1,
};

int store_load(Title *list, int max, int *dropped)
{
	static char      plugins[INI_MAX];
	DIR             *d;
	struct dirent   *de;
	long             pn;
	int              n = 0, scanned = 0, hidden = 0, full = 0, listed = 0;
	int              roots = (int)(sizeof(k_appmeta_roots) / sizeof(k_appmeta_roots[0]));
	int              r;

	if (dropped != NULL)
		*dropped = 0;
	pn = file_read(PLUGINS_INI, plugins, INI_MAX);
	if (pn < 0) {
		plugins[0] = 0;
		pn = 0;
	}

	for (r = 0; r < roots; r++) {
		d = opendir(k_appmeta_roots[r]);
		if (d == NULL)
			continue;
		listed++;
		scanned = 1;
		while ((de = readdir(d)) != NULL) {
			int res;

			if (!tid_ok(de->d_name))
				continue;
			res = add_title(list, &n, max, de->d_name, plugins);
			if (res == -1)
				hidden++;
			else if (res == -2)
				full++;
		}
		closedir(d);
	}
	LOGI("store: appmeta %d/%d roots listed -> %d titles, %d homebrew left out",
	     listed, roots, n, hidden);
	d = opendir(CFG_DIR);
	if (d != NULL) {
		scanned = 1;
		while ((de = readdir(d)) != NULL) {
			char   tid[10];
			size_t l = strlen(de->d_name);

			if (l < 5 || l > 13 || strcmp(de->d_name + l - 4, ".ini") != 0)
				continue;
			memcpy(tid, de->d_name, l - 4);
			tid[l - 4] = 0;
			if (tid_ok(tid) && add_title(list, &n, max, tid, plugins) == -2)
				full++;
		}
		closedir(d);
	}
	if (!scanned)
		return -1;
	/* the only case in which the grid is not the whole library: say it in the
	 * log and, through *dropped, on the message line (main.c) */
	if (dropped != NULL)
		*dropped = full;
	if (full > 0)
		LOGE("store: list FULL at %d titles - %d installed title(s) not shown, raise STORE_MAX_TITLES",
		     n, full);

	/* A to Z by the name on the card, not by title id (order.c: case,
	 * spaces and punctuation folded away; the title id as the last tie-break
	 * so the order never depends on the readdir order this list came in).
	 * Insertion sort: the list is at most STORE_MAX_TITLES long. */
	for (int i = 1; i < n; i++) {
		Title t = list[i];
		int   j = i - 1;

		while (j >= 0 && order_cmp(&list[j], &t) > 0) {
			list[j + 1] = list[j];
			j--;
		}
		list[j + 1] = t;
	}
	(void)pn;
	return n;
}

int store_apply(const Title *t, uint32_t edid)
{
	char path[128], body[192];
	int  k;

	(void)edid;   /* the caller has already put it into t->trust */
	snprintf(path, sizeof(path), CFG_DIR "/%s.ini", t->tid);

	/* A console that has never run the plugin has no /data/hz120 yet: the only
	 * other mkdir is the plugin's own, and the plugin only loads into a title
	 * that is already in plugins.ini - which is written below, after this. So
	 * without this line the very first save fails with ENOENT and the folder is
	 * never created. EEXIST comes back as -1 and is ignored. */
	(void)mkdir(CFG_DIR, 0777);
	if (t->trust != 0)
		k = snprintf(body, sizeof(body), "hz120=%d\ncap=%d\ntrust=0x%08x\n", t->hz120, t->cap,
		             (unsigned)t->trust);
	else
		k = snprintf(body, sizeof(body), "hz120=%d\ncap=%d\n", t->hz120, t->cap);
	if (k <= 0 || k >= (int)sizeof(body))
		return -1;
	if (file_write(path, body, k) != 0) {
		LOGE("cannot write %s", path);
		return -1;
	}
	if (plugins_edit(t->tid, t->hz120 ? 1 : 0) < 0) {
		LOGE("cannot write %s", PLUGINS_INI);
		return -1;
	}
	return 0;
}
