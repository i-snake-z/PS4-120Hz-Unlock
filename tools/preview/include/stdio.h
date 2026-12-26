/* Minimal stdio for the PC preview: snprintf only (see tools/preview/host.c). */
#pragma once
#include <stdarg.h>
#include <stddef.h>

int snprintf(char *buf, size_t n, const char *fmt, ...);
