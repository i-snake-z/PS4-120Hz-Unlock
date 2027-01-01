#include <stdio.h>
#include <string.h>
#include <sys/stat.h>

#include "config.h"
#include "goldpatch.h"
#include "log.h"

/* One buffer for every xml: the console's copy while it is scanned, the repo's
 * while it is looked through, and the bytes in between. Static, not on the
 * stack - the main loop has a 512-title list on its own frame. */
static char g_xml[GH_XML_MAX];

char *gh_xml_buf(void)
{
	return g_xml;
}

/* ------------------------------------------------------------------ io --- */

static long gp_read(const char *path, char *buf, long max)
{
	FILE *f = fopen(path, "rb");
	long  n;

	if (f == NULL)
		return -1;
	n = (long)fread(buf, 1, (size_t)(max - 1), f);
	if (fclose(f) != 0)
		return -1;
	if (n < 0)
		return -1;
	buf[n] = 0;
	return n;
}

static int gp_write(const char *path, const char *data, long len)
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

/* --------------------------------------------------------------- the hash --- */

/* djb2, 64 bit - GoldHEN's settings-file name (Itemzflow's patcher.cpp builds it
 * the same way, and the files already in /data/GoldHEN/patches/settings match
 * it for every patch this repo has, tools/ghpatch.py). One string at a time:
 * the recurrence is per character, so the five calls are the one concatenated
 * string. */
static uint64_t djb2(const char *s, uint64_t h)
{
	while (*s != 0)
		h = h * 33u ^ (uint64_t)(unsigned char)*s++;
	return h;
}

uint64_t gh_patch_hash(const char *title, const char *name, const char *ver,
                       const char *tid, const char *appelf)
{
	char     path[GH_NAME_LEN + 64];
	uint64_t h = 5381;

	snprintf(path, sizeof(path), GH_PATCH_XML, tid);
	h = djb2(title, h);
	h = djb2(name, h);
	h = djb2(ver, h);
	h = djb2(path, h);
	return djb2(appelf, h);
}

int gh_patch_is_on(uint64_t hash)
{
	char path[GH_NAME_LEN + 64], buf[16];
	long n;

	snprintf(path, sizeof(path), GH_PATCH_SETTING, (unsigned long)hash);
	n = gp_read(path, buf, (long)sizeof(buf));
	if (n <= 0)
		return 0;
	for (long i = 0; i < n; i++) {
		if (buf[i] == ' ' || buf[i] == '\t' || buf[i] == '\r' || buf[i] == '\n')
			continue;
		return buf[i] == '1';
	}
	return 0;
}

/* --------------------------------------------------------------- the xml --- */

/* Copy the value of attribute `key` out of the attribute text [s, e) of a
 * <Metadata ...> tag: 1 = found. The 4-space aligned values the GoldHEN repo
 * writes (Name="..." on a line of its own) and the one-line form both parse -
 * only the key's left edge has to be a blank, which is what tells `AppVer`
 * apart from the same letters inside a Note. */
static int attr(const char *s, const char *e, const char *key, char *out, size_t outn)
{
	size_t      klen = strlen(key);
	const char *p;

	if (outn < 2)
		return 0;
	for (p = s; p < e; p++) {
		const char *v;
		size_t      i = 0;
		char        q;

		if (p > s && p[-1] != ' ' && p[-1] != '\t' && p[-1] != '\n' && p[-1] != '\r')
			continue;
		if ((size_t)(e - p) <= klen || memcmp(p, key, klen) != 0)
			continue;
		v = p + klen;
		while (v < e && (*v == ' ' || *v == '\t'))
			v++;
		if (v >= e || *v != '=')
			continue;
		v++;
		while (v < e && (*v == ' ' || *v == '\t'))
			v++;
		if (v >= e || (*v != '"' && *v != '\''))
			continue;
		q = *v++;
		while (v < e && *v != q && i + 1 < outn)
			out[i++] = *v++;
		out[i] = 0;
		return 1;
	}
	return 0;
}

static int ci_eq(const char *a, const char *b)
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

/* 1 = the document's <TitleID> list names `tid`. A document without such a list
 * (none of GoldHEN's have none, but a hand-written file could) is given the
 * benefit of the doubt - the file name is the title id anyway. */
static int has_tid(const char *xml, const char *tid)
{
	const char *p = strstr(xml, "<TitleID>");

	if (p == NULL)
		return 1;
	for (;;) {
		const char *s = strstr(p, "<ID>"), *e;
		char        id[GH_VER_LEN + 4];
		size_t      n;

		if (s == NULL)
			return 0;
		e = strstr(s, "</ID>");
		if (e == NULL)
			return 0;
		n = (size_t)(e - (s + 4));
		if (n >= sizeof(id))
			n = sizeof(id) - 1;
		memcpy(id, s + 4, n);
		id[n] = 0;
		while (n > 0 && (id[n - 1] == ' ' || id[n - 1] == '\t'))
			id[--n] = 0;
		if (ci_eq(id, tid))
			return 1;
		p = e + 5;
	}
}


int gh_patch_scan(const char *xml, const char *tid, const char *name, const char *ver,
                  GhPatch *out)
{
	const char *p;
	GhPatch     mask;
	int         have_mask = 0;

	if (xml == NULL)
		return GH_ERR_NOXML;
	if (!has_tid(xml, tid)) {
		LOGE("goldpatch: the xml is not for %s", tid);
		return GH_ERR_TID;
	}
	memset(&mask, 0, sizeof(mask));
	for (p = strstr(xml, "<Metadata"); p != NULL; p = strstr(p + 1, "<Metadata")) {
		const char *end = strchr(p, '>');
		GhPatch     c;

		if (end == NULL)
			break;
		memset(&c, 0, sizeof(c));
		if (!attr(p, end, "Name", c.name, sizeof(c.name)) || !ci_eq(c.name, name))
			continue;
		if (!attr(p, end, "AppVer", c.ver, sizeof(c.ver)))
			c.ver[0] = 0;
		attr(p, end, "Title", c.title, sizeof(c.title));
		attr(p, end, "AppElf", c.appelf, sizeof(c.appelf));
		c.hash = gh_patch_hash(c.title, c.name, c.ver, tid, c.appelf);
		c.on = gh_patch_is_on(c.hash);

		/* the version the patch was written for has to be the installed
		 * one; "mask" is GoldHEN's word for a patch it applies to every
		 * version, so it is kept as the second choice. An unknown
		 * installed version ("" - no param.sfo, no gamever=) takes the
		 * first entry by that name: the patch half of a preset only runs
		 * at all when the ini named the patch. */
		if (ver[0] == 0 || strcmp(c.ver, ver) == 0) {
			*out = c;
			LOGI("goldpatch: %s '%s' AppVer=%s -> 0x%016lx%s", tid, c.name,
			     c.ver[0] != 0 ? c.ver : "?", (unsigned long)c.hash,
			     c.on ? " (on)" : "");
			return GH_OK;
		}
		if (!have_mask && strcmp(c.ver, "mask") == 0) {
			mask = c;
			have_mask = 1;
		}
	}
	if (have_mask) {
		*out = mask;
		LOGI("goldpatch: %s '%s' AppVer=mask -> 0x%016lx%s", tid, mask.name,
		     (unsigned long)mask.hash, mask.on ? " (on)" : "");
		return GH_OK;
	}
	LOGI("goldpatch: %s: no '%s' patch for version %s in its xml", tid, name,
	     ver[0] != 0 ? ver : "any");
	return GH_ERR_NOMATCH;
}

int gh_patch_installed(const char *tid, const char *name, const char *ver, GhPatch *out)
{
	char path[GH_NAME_LEN + 64];
	long n;
	int  r;

	snprintf(path, sizeof(path), GH_PATCH_XML, tid);
	n = gp_read(path, g_xml, GH_XML_MAX);
	if (n < 0)
		return GH_ERR_NOXML;
	if (n >= GH_XML_MAX - 1) {
		LOGE("goldpatch: %s is bigger than %d bytes - not read", path, GH_XML_MAX - 1);
		return GH_ERR_BIG;
	}
	r = gh_patch_scan(g_xml, tid, name, ver, out);
	LOGI("goldpatch: %s (%ld bytes): '%s' %s -> %d", path, n, name,
	     ver[0] != 0 ? ver : "any", r);
	return r;
}

/* -------------------------------------------------------------- the files --- */

int gh_patch_activate(const GhPatch *p)
{
	char path[GH_NAME_LEN + 64];
	int  r;

	(void)mkdir(GH_SET_DIR, 0777);      /* only when GoldHEN wrote none yet */
	snprintf(path, sizeof(path), GH_PATCH_SETTING, (unsigned long)p->hash);
	r = gp_write(path, "1\n", 2);
	if (r != 0)
		LOGE("goldpatch: cannot write %s", path);
	else
		LOGI("goldpatch: %s = 1 ('%s')", path, p->name);
	return r == 0 ? GH_OK : GH_ERR_IO;
}

int gh_patch_save_xml(const char *tid, const char *data, int len)
{
	char path[GH_NAME_LEN + 64], bak[GH_NAME_LEN + 72], old[16];
	long n;
	int  r;

	(void)mkdir(GH_XML_DIR, 0777);
	snprintf(path, sizeof(path), GH_PATCH_XML, tid);
	snprintf(bak, sizeof(bak), "%s.bak", path);
	n = gp_read(path, old, (long)sizeof(old));
	if (n >= 0) {
		/* what is there may be the console's own copy, with patches the
		 * user switched on: keep it as .bak (GoldHEN reads *.xml only)
		 * before it is replaced */
		(void)remove(bak);
		if (rename(path, bak) != 0)
			LOGE("goldpatch: cannot keep %s as %s", path, bak);
	}
	r = gp_write(path, data, (long)len);
	if (r != 0) {
		LOGE("goldpatch: cannot write %s", path);
		(void)rename(bak, path);
		return GH_ERR_IO;
	}
	LOGI("goldpatch: %s: %d bytes written", path, len);
	return GH_OK;
}

