#include <stdarg.h>
#include <stdio.h>

#include <orbis/libkernel.h>

#include "log.h"

#define LOG_BUF   384                 /* longest formatted message            */
#define LOG_LINE  (LOG_BUF + 32)      /* the same with the "[hz120cfg][I] "   */
#define LOG_KEEP  48                  /* boot lines held before a file is open */

static FILE *g_file;

/* The first lines of a run are logged before the app has the credentials to
 * create /data/hz120 (main.c opens the log inside the GoldHEN credential
 * window): they are kept here - the last LOG_KEEP of them - and written out
 * when a file opens, so the file starts at the top of the boot instead of at
 * the first line the app was allowed to write. */
static char g_keep[LOG_KEEP][LOG_LINE];
static int  g_nkeep, g_next;

int log_file_open(const char *path)
{
	FILE *f;
	int   i;

	if (g_file != NULL)
		return 0;                 /* already logging to a file: keep it */
	f = fopen(path, "wb");
	if (f == NULL)
		return -1;
	for (i = 0; i < g_nkeep; i++)
		fputs(g_keep[(g_next - g_nkeep + i + LOG_KEEP) % LOG_KEEP], f);
	g_nkeep = g_next = 0;
	fflush(f);
	g_file = f;
	return 0;
}

void log_line(const char *level, const char *fmt, ...)
{
	char    msg[LOG_BUF];
	char    out[LOG_LINE];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(msg, sizeof(msg), fmt, ap);
	va_end(ap);

	snprintf(out, sizeof(out), "[hz120cfg][%s] %s\n", level, msg);
	sceKernelDebugOutText(0, out);
	if (g_file != NULL) {
		fputs(out, g_file);
		/* the last line has to survive the crash it describes: a run that
		 * dies between two flushes would leave the file one line short of
		 * the one that matters */
		fflush(g_file);
	} else {
		snprintf(g_keep[g_next], LOG_LINE, "%s", out);
		g_next = (g_next + 1) % LOG_KEEP;
		if (g_nkeep < LOG_KEEP)
			g_nkeep++;
	}
}
