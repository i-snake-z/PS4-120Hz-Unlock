#include <stddef.h>
#include <string.h>

#include "lang.h"

/* The current language: an index into lang_tags[] (lang_tab.c). 0 is English,
 * the master table, which is also the fallback for any key another language
 * does not carry. */

static int g_lang;

/* `s` lowercased with the separators out: "pt-BR", "pt_br" and "ptbr" are one
 * tag. Returns the length written. */
static int norm(const char *s, char *out, int n)
{
	int i = 0;

	for (; *s != 0 && i < n - 1; s++) {
		if (*s == '-' || *s == '_' || *s == ' ')
			continue;
		if (*s >= 'A' && *s <= 'Z')
			out[i++] = (char)(*s + 32);
		else
			out[i++] = *s;
	}
	out[i] = 0;
	return i;
}

int lang_by_tag(const char *tag)
{
	char want[16], have[16];
	int  i;

	if (tag == NULL || norm(tag, want, (int)sizeof(want)) == 0)
		return -1;
	for (i = 0; i < lang_count; i++) {
		norm(lang_tags[i], have, (int)sizeof(have));
		if (strcmp(want, have) == 0)
			return i;
	}
	return -1;
}

void lang_set(int lang)
{
	g_lang = lang >= 0 && lang < lang_count ? lang : 0;
}

const char *lang_tag(void)
{
	return lang_tags[g_lang];
}

const char *tr(int id)
{
	const char *s;

	if (id < 0 || id >= STR_COUNT)
		return "";
	s = lang_raw(g_lang, id);
	if (s == NULL)
		s = lang_raw(0, id);
	return s != NULL ? s : "";
}
