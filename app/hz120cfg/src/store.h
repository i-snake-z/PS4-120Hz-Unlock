#pragma once

#include <stdint.h>

/*
 * The data side of the app: which titles exist, what their ini says, and the
 * two files an enable/disable writes (<TID>.ini and the [<TID>] line in
 * /data/GoldHEN/plugins.ini). The parsing of the ini is shared with the plugin
 * (common/hzcfg.h), so both always mean the same thing by a key.
 */

/* Titles the grid can hold. 64 was the first number and it was a ceiling: a
 * console with more games installed than that lost the rest without a word,
 * in readdir order - so the titles that vanished looked random, and a game
 * installed later was the one that fell off. 512 holds any real library; when
 * it does fill up, store_load() and the message line say so. */
#define STORE_MAX_TITLES 512
#define STORE_NAME_LEN   44
#define STORE_VER_LEN    16

typedef struct {
	char     tid[10];
	char     name[STORE_NAME_LEN];
	char     ver[STORE_VER_LEN];   /* APP_VER out of the title's param.sfo,
	                                * "01.29" - "" when no sfo answered.
	                                * Nothing in the grid shows it: a preset's
	                                * GoldHEN patch is chosen by version
	                                * (goldpatch.c), so this is what says which
	                                * <Metadata AppVer> of the patch file applies. */
	int      hz120;        /* from <TID>.ini, 0 when the file is absent */
	int      cap;          /* from <TID>.ini, 0 = off                  */
	uint32_t trust;        /* from <TID>.ini, the display it was enabled on */
	int      ini_found;
	int      in_plugins;   /* plugins.ini lists the prx under [<TID>] */
	int      preset;       /* recommended settings in the repo (remote.c):
	                        * 0 = none, 1 = one exists and the card differs,
	                        * 2 = the card already is the recommendation.
	                        * main.c fills it after the index is read; the card
	                        * draws the PRESET tag from it (ui.c). */
	int      patch;        /* the GoldHEN patch that preset names, and where the
	                        * console stands (goldpatch.c): 0 = the preset names
	                        * none, 1 = no patch for this version on the console
	                        * ("PATCH NEEDED"), 2 = the xml is there but the
	                        * patch is off ("PATCH DISABLED"), 3 = on
	                        * ("PATCH ENABLED"). main.c patch_mark() fills it -
	                        * at startup and after every Triangle press, the two
	                        * places /data/GoldHEN can change under the app. */
} Title;

/* Games installed on the console - internal storage and a USB HDD formatted as
 * extended storage alike (config.h lists where each keeps its appmeta) - plus
 * any title that already has an ini or a plugins.ini line, A to Z by the name
 * on the card (order_cmp in order.c).
 * Homebrew packages are left out unless set up already - see
 * STORE_HIDE_HOMEBREW in config.h. Returns the count, -1 if nothing could be
 * read at all. *dropped (may be NULL) takes the number of titles that did not
 * fit in `max` - 0 unless the list is really full. */
int store_load(Title *list, int max, int *dropped);

/* Write the title's ini and add/remove its plugins.ini line. `edid` goes in as
 * trust= (0 = leave it out). Creates /data/hz120 first if it is not there yet -
 * a console that never ran the plugin has no such folder. Returns 0 on
 * success, -1 on a write error. */
int store_apply(const Title *t, uint32_t edid);

/* Is /data/GoldHEN/plugins/hz120.prx there? */
int store_prx_present(void);
