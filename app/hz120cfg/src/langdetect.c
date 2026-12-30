#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include <orbis/SystemService.h>
#include <orbis/libkernel.h>

#include "config.h"
#include "lang.h"
#include "log.h"

/*
 * Which language this console wants (lang.h and lang.c have the table side).
 *
 * Two sources, the second wins:
 *
 *   - the console's own language setting, sceSystemServiceParamGetInt(
 *     ORBIS_SYSTEM_SERVICE_PARAM_ID_LANG): 1 English (US), 2 French, 3 Spanish,
 *     4 German, 5 Italian, 6 Dutch, 7 Portuguese (Portugal), 17 Portuguese
 *     (Brazil), 18 English (UK), 20 Spanish (Latin America), 22 French
 *     (Canada). Everything else - Japanese, Russian, the Nordic languages, ... -
 *     has no table in this build and reads English.
 *   - CFG_DIR "/hz120cfg.lang", one line `lang=de`: the way out for a console
 *     whose system language is one thing and which is wanted in another (an
 *     English console that wants Portuguese), or for a language the console
 *     has no setting for.
 *
 * sceSystemServiceParamGetInt is looked up with sceKernelDlsym instead of being
 * called through its import, the way the AvSetting entries are in main.c: an
 * import that does not bind is fatal at start (docs/remote.md, FW 11.52), and
 * the worst this one should cost a console is the translation. A module that
 * does not export it, or a call that fails, leaves English.
 */

typedef int32_t (*sys_param_fn)(int32_t paramId, int32_t *value);

/* The one entry of the loaded SceSystemService, or NULL. Looked up once. */
static sys_param_fn resolve_param(void)
{
	static int          done;
	static sys_param_fn fn;
	OrbisKernelModule   handles[256];
	size_t              count = 0, i;

	if (done)
		return fn;
	done = 1;
	if (sceKernelGetModuleList(handles, 256, &count) != 0)
		return NULL;
	if (count > 256)
		count = 256;
	for (i = 0; i < count && fn == NULL; i++) {
		void *p = NULL;

		if (sceKernelDlsym((int32_t)handles[i], "sceSystemServiceParamGetInt", &p) == 0
		    && p != NULL)
			fn = (sys_param_fn)p;
	}
	return fn;
}

int lang_console_param(void)
{
	sys_param_fn fn = resolve_param();
	int32_t      v = -1;

	if (fn == NULL || fn(ORBIS_SYSTEM_SERVICE_PARAM_ID_LANG, &v) != 0)
		return -1;
	return (int)v;
}

/* The tag a console language code stands for; NULL for the codes this build
 * has no table for (English included: it is the default anyway). */
static const char *param_tag(int param)
{
	switch (param) {
	case ORBIS_SYSTEM_PARAM_LANG_FRENCH:
	case ORBIS_SYSTEM_PARAM_LANG_FRENCH_CA:
		return "fr";
	case ORBIS_SYSTEM_PARAM_LANG_SPANISH:
	case ORBIS_SYSTEM_PARAM_LANG_SPANISH_LA:
		return "es";
	case ORBIS_SYSTEM_PARAM_LANG_GERMAN:
		return "de";
	case ORBIS_SYSTEM_PARAM_LANG_ITALIAN:
		return "it";
	case ORBIS_SYSTEM_PARAM_LANG_DUTCH:
		return "nl";
	case ORBIS_SYSTEM_PARAM_LANG_PORTUGUESE_PT:
		return "pt-PT";
	case ORBIS_SYSTEM_PARAM_LANG_PORTUGUESE_BR:
		return "pt-BR";
	default:
		return NULL;
	}
}

/* `lang=` out of CFG_DIR "/hz120cfg.lang": the tag, "" when the file is not
 * there or carries no lang= line. '#' lines and blanks are skipped, the first
 * lang= wins, the tag is cut at the first space. */
static void override_tag(char *out, size_t n)
{
	FILE *f;
	char  line[128];

	out[0] = 0;
	f = fopen(CFG_DIR "/hz120cfg.lang", "r");
	if (f == NULL)
		return;
	while (fgets(line, (int)sizeof(line), f) != NULL) {
		char  *s = line, *v;
		size_t i;

		while (*s == ' ' || *s == '\t')
			s++;
		if (*s == '#' || *s == '\n' || *s == '\r' || *s == 0)
			continue;
		if (strncmp(s, "lang", 4) != 0)
			continue;
		v = s + 4;
		while (*v == ' ' || *v == '\t')
			v++;
		if (*v != '=')
			continue;
		v++;
		while (*v == ' ' || *v == '\t')
			v++;
		for (i = 0; v[i] != 0 && v[i] != '\n' && v[i] != '\r' && v[i] != ' '
		            && v[i] != '\t' && i < n - 1; i++)
			out[i] = v[i];
		out[i] = 0;
		break;
	}
	fclose(f);
}

int lang_detect(void)
{
	char        ovr[16];
	const char *tag;
	int         p, over, idx = 0;

	override_tag(ovr, sizeof(ovr));
	over = ovr[0] != 0 ? lang_by_tag(ovr) : -1;
	if (ovr[0] != 0 && over < 0)
		LOGE("lang: hz120cfg.lang says lang=%s - there is no such table, ignored",
		     ovr);
	p = lang_console_param();
	tag = p >= 0 ? param_tag(p) : NULL;
	if (over >= 0)
		idx = over;
	else if (tag != NULL && lang_by_tag(tag) >= 0)
		idx = lang_by_tag(tag);
	lang_set(idx);
	LOGI("lang: console param %d (%s), override %s -> %s", p,
	     tag != NULL ? tag : "no table", over >= 0 ? ovr : "none", lang_tag());
	return idx;
}
