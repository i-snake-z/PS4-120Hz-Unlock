#pragma once

#include "lang_ids.h"   /* STR_* - from lang/en.txt by tools/mklang.py */

/*
 * The app's text, one table per language.
 *
 * lang/<tag>.txt holds the strings of one language - en.txt is the master, the
 * one file that has every key - and tools/mklang.py compiles them into
 * lang_tab.c (this build ships en, pt-PT, pt-BR, es, fr, de, it, nl). The
 * screen is drawn with tr(STR_...); a key a translation lacks comes back in
 * English, so a half-finished language is never a blank line.
 *
 * Which language runs is picked once at start: the console's own language
 * setting, or the file /data/hz120/hz120cfg.lang with `lang=de` in it for a
 * console whose system language is not the one wanted. Anything unknown - a
 * mistyped tag, a language the table does not have, a console that will not
 * say - leaves English, which is also what the PC preview draws unless it is
 * told otherwise.
 */

/* The languages in the table, in lang_tags[]'s order: index 0 is always en. */
extern const char *const lang_tags[];
extern const int lang_count;

/* The raw table entry: NULL when that language leaves the key out. */
const char *lang_raw(int lang, int id);

/* The string `id` (STR_*) in the current language, English when the translation
 * leaves it out. Never NULL. */
const char *tr(int id);

/* Index of the language file called `tag` ("pt-PT" - case and the - _ spaces do
 * not matter: pt-br, PT_BR, "pt BR" all find it), -1 when there is none. */
int lang_by_tag(const char *tag);

/* Make `lang` (an index into lang_tags[]) the current language; anything out
 * of range leaves English. */
void lang_set(int lang);

/* Tag of the current language; "en" until lang_set() says otherwise. */
const char *lang_tag(void);

/*
 * Console only (langdetect.c - the PC preview is not compiled with it): pick
 * the language for this console from its system language setting, overridden
 * by CFG_DIR "/hz120cfg.lang" (`lang=de`) when that file is there, and log the
 * choice. Returns the index it set. Call it before the first ui_draw.
 */
int lang_detect(void);

/* The console's language setting (ORBIS_SYSTEM_SERVICE_PARAM_ID_LANG):
 * 1 English (US), 4 German, 7 Portuguese (Portugal) ... - -1 when the system
 * service will not say (langdetect.c). */
int lang_console_param(void);
