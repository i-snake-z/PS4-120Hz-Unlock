#pragma once

#include <stdint.h>

#include "net.h"

/*
 * What the app knows about the GitHub repo (config.h REMOTE_*), on top of the
 * raw HTTPS of net.c:
 *
 *   games/index.txt            "TITLE_ID hz120 cap" per title that has measured
 *                              settings in games/ and, for a title that also
 *                              needs a GoldHEN patch, " ... GAMEVER PATCH",
 *                              read once at startup; a title in it gets the
 *                              PRESET tag on its card and, when the line names
 *                              a patch, the PATCH tag as well (main.c
 *                              patch_mark looks the console's copy up)
 *   games/<TID>/<TID>.ini      one title's settings - fetched when Triangle is
 *                              pressed (remote_preset_fetch, parsed by the
 *                              plugin's own hzcfg_parse so the two always agree
 *                              about the hz120/cap half of the file; the optional
 *                              gamever= / patchname= lines goldpatch.c needs are
 *                              read out of the same text here)
 *   games/<TID>/<TID>.xml      that title's GoldHEN patch file, fetched only
 *                              when the preset named a patch and the user
 *                              accepted the prompt (remote_patch_fetch)
 *   build/latest.txt           the newest published build: version, the two
 *                              file names, their sizes and sha256
 *   build/<file>               the .prx and the .pkg, downloaded only after
 *                              the user accepts the update prompt
 *
 * Nothing here touches the console's settings: main.c takes the values and
 * goes through store_apply() like every other change, so a preset lands in the
 * same .ini + plugins.ini a manual press of X and R1 would have written,
 * trust= for this TV included.
 */

/* Titles the index can carry (games/ has five today; room for a lot more). */
#define REMOTE_MAX_PRESETS 128

/* The GoldHEN half: up to REMOTE_MAX_PATCH patch names of REMOTE_PATCH_LEN - 1
 * characters each (GoldHEN's own labels carry spaces and brackets - "60 FPS
 * (With Deltatime)"), listed in the order the ini lists them. */
#define REMOTE_MAX_PATCH 3
#define REMOTE_PATCH_LEN 64

typedef struct {
	char tid[10];
	int  hz120;
	int  cap;
	char gamever[16];                         /* gamever=01.29, "" = not given */
	char patchname[REMOTE_MAX_PATCH][REMOTE_PATCH_LEN];
	int  npatches;                            /* 0 = this preset needs no patch */
} RemotePreset;

/* The newest published build, out of build/latest.txt. */
typedef struct {
	char ver[16];
	char prx[64];
	long prx_size;
	char prx_sha[65];
	char pkg[64];
	long pkg_size;
	char pkg_sha[65];
} RemoteBuild;

/* GET games/index.txt into the preset table. Returns the number of entries
 * (0 when offline or the file is not there), -1 when nothing parsed. */
int remote_index_load(void);
int remote_index_count(void);

/* 1 = `tid` has a recommended preset; its values in *hz120 / *cap. */
int remote_index_find(const char *tid, int *hz120, int *cap);

/* The whole index line of `tid` (preset + GoldHEN half), NULL when the repo
 * has no preset for it. The pointer stays valid until the next index load. */
const RemotePreset *remote_index_entry(const char *tid);

/* Everything one games/<TID>/<TID>.ini says. hz120/cap are the preset proper;
 * the rest is the GoldHEN half (goldpatch.c), and an ini with neither line is a
 * complete preset too - npatches == 0 then, and the app never asks about a
 * patch. Up to REMOTE_MAX_PATCH patches, listed in file order. */
typedef struct {
	int  hz120;
	int  cap;
	char gamever[16];                        /* gamever=01.29, "" = not given */
	char patchname[REMOTE_MAX_PATCH][REMOTE_PATCH_LEN];
	int  npatches;
} RemoteIni;

/* Add (or update) one entry: after remote_preset_fetch() succeeded the title
 * has a preset even if games/index.txt was never read (started offline, came
 * online later) - so the tags and the next check of the card know it too. The
 * GoldHEN half (gamever=, patchname=) comes in with `ini` (NULL = leave it as
 * the index had it); `cap` is the value the card took, already snapped to a
 * step the app offers. */
void remote_index_remember(const char *tid, int hz120, int cap, const RemoteIni *ini);

/* GET games/<tid>/<tid>.ini and parse it. 0 = got it; NET_ERR_STATUS for 404
 * (no preset for that title); other NET_ERR_* for the transport. */
int remote_preset_fetch(const char *tid, RemoteIni *out);

/* GET games/<tid>/<tid>.xml into `buf` (max bytes, NUL-terminated) - the
 * GoldHEN patch file named by the preset's patchname=. 0 = got it (size in
 * *len); NET_ERR_STATUS = the repo has no xml for that title; NET_ERR_BIG = it
 * is bigger than the buffer; other NET_ERR_* = transport. */
int remote_patch_fetch(const char *tid, char *buf, int max, int *len);

/* GET build/latest.txt. 1 = the manifest names a version newer than `cur`
 * (what the running build logs, HZ120_VERSION); 0 = same or older; -1 = no
 * answer, no manifest, or one that does not parse. */
int remote_update_check(RemoteBuild *b, const char *cur);

/* Dotted number compare ("1.0.10" > "1.0.9"): <0, 0, >0 like strcmp. */
int remote_ver_cmp(const char *a, const char *b);

/* Download build/<name> to `path`, refuse more than `size` bytes, and check the
 * file's sha256 against `sha` before reporting success - a file that fails
 * either test is deleted. 0 = on disk and verified. */
#define REMOTE_ERR_HASH -6      /* the bytes do not hash to the manifest */
#define REMOTE_ERR_SIZE -7      /* manifest size missing / implausible  */
int remote_download(const char *name, long size, const char *sha, const char *path,
                    net_progress_fn progress, void *arg);
