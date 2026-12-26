#include <stdarg.h>
#include <stdio.h>

#include <orbis/libkernel.h>

#include "log.h"

#define LOG_BUF 384

void log_line(const char *level, const char *fmt, ...)
{
	char    msg[LOG_BUF];
	char    out[LOG_BUF + 32];
	va_list ap;

	va_start(ap, fmt);
	vsnprintf(msg, sizeof(msg), fmt, ap);
	va_end(ap);

	snprintf(out, sizeof(out), "[hz120cfg][%s] %s\n", level, msg);
	sceKernelDebugOutText(0, out);
}
