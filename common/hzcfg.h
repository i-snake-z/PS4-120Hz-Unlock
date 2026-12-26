/*
 * hzcfg.h - the per-game patch file: /data/hz120/<TITLE_ID>.ini
 *
 * One flat key=value file per title, written by the settings app and read by
 * the plugin when that title starts:
 *
 *     hz120=1            ask the console for 1920x1080 @ 120 Hz output   (0/1)
 *     cap=40             hold the game to N presented frames per second  (0=off)
 *     trust=0x71cc4d27   the display (EDID fingerprint) this title was enabled
 *                        on: with it the plugin skips the 15 s keep-file
 *                        countdown, without it (or on another display) the
 *                        countdown runs as usual                        (0=none)
 *
 * '#' or ';' starts a comment, blank lines are ignored, a key this file does
 * not know is ignored too - so a newer app can write keys an older plugin does
 * not use. The file is the whole interface: there is no other config source.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>
#include <string.h>

#define HZCFG_DIR      "/data/hz120"
#define HZCFG_CAP_MIN  20
#define HZCFG_CAP_MAX  120

typedef struct {
	int      hz120;   /* 0 = leave the output mode alone, 1 = ask for 120 Hz */
	int      cap;     /* 0 = no cap, else the fps the title is held to      */
	uint32_t trust;   /* EDID fingerprint confirmed by the app, 0 = none      */
} HzCfg;

static inline void hzcfg_default(HzCfg *c)
{
	c->hz120 = 0;
	c->cap = 0;
	c->trust = 0;
}

static inline int hzcfg_hexval(int c)
{
	if (c >= '0' && c <= '9')
		return c - '0';
	if (c >= 'a' && c <= 'f')
		return c - 'a' + 10;
	if (c >= 'A' && c <= 'F')
		return c - 'A' + 10;
	return -1;
}

/* Parse the text of one file into `c` (which must already hold the defaults).
 * Returns 1 if at least one known key was present, 0 for an empty/unknown file. */
static inline int hzcfg_parse(const char *text, size_t len, HzCfg *c)
{
	const char *p = text;
	const char *end = text + len;
	int         seen = 0;

	while (p < end) {
		const char *nl = (const char *)memchr(p, '\n', (size_t)(end - p));
		const char *le = nl ? nl : end;
		const char *s = p;
		const char *eq, *ke, *v;
		int         val = 0, digits = 0;
		size_t      klen;

		p = nl ? nl + 1 : end;
		while (s < le && (*s == ' ' || *s == '\t' || *s == '\r'))
			s++;
		if (s >= le || *s == '#' || *s == ';')
			continue;
		eq = (const char *)memchr(s, '=', (size_t)(le - s));
		if (eq == NULL)
			continue;
		ke = eq;
		while (ke > s && (ke[-1] == ' ' || ke[-1] == '\t'))
			ke--;
		v = eq + 1;
		while (v < le && (*v == ' ' || *v == '\t'))
			v++;
		klen = (size_t)(ke - s);
		if (klen == 5 && memcmp(s, "trust", 5) == 0) {
			/* hex, optionally prefixed - read it before the decimal scan
			 * below eats the leading '0' and leaves v on the 'x' */
			const char *h = v;
			uint32_t    t = 0;
			int         n = 0;

			if (h + 1 < le && h[0] == '0' && (h[1] == 'x' || h[1] == 'X'))
				h += 2;
			for (; h < le && n < 8; h++, n++) {
				int d = hzcfg_hexval((unsigned char)*h);

				if (d < 0)
					break;
				t = (t << 4) | (uint32_t)d;
			}
			if (n > 0) {
				c->trust = t;
				seen = 1;
			}
			continue;
		}
		while (v < le && *v >= '0' && *v <= '9') {
			if (val < 100000)
				val = val * 10 + (*v - '0');
			digits++;
			v++;
		}
		if (digits == 0)
			continue;                    /* a key with no number is not a value */
		if (klen == 5 && memcmp(s, "hz120", 5) == 0) {
			c->hz120 = val ? 1 : 0;
			seen = 1;
		} else if (klen == 3 && memcmp(s, "cap", 3) == 0) {
			c->cap = val;
			seen = 1;
		}
	}
	if (c->cap != 0) {
		if (c->cap < HZCFG_CAP_MIN)
			c->cap = HZCFG_CAP_MIN;
		if (c->cap > HZCFG_CAP_MAX)
			c->cap = HZCFG_CAP_MAX;
	}
	return seen;
}
