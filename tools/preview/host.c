/* Freestanding Windows host for the PC layout preview (tools/uipreview.py).
 *
 * There is no C runtime here: only the handful of library calls the drawing
 * code needs (memcpy, memset, strlen, strcmp, strcat, snprintf) and two file
 * helpers backed by kernel32. The entry point is `entry`, not `main`, so
 * lld-link needs no CRT startup. */

#include <stdarg.h>
#include <stddef.h>
#include <stdint.h>

#include "host.h"

/* ------------------------------------------------------------- kernel32 --- */

typedef unsigned long DWORD;
typedef void         *HANDLE;
typedef int           BOOL;

__declspec(dllimport) HANDLE __stdcall CreateFileA(const char *name, DWORD access,
                                                  DWORD share, void *sec, DWORD disp,
                                                  DWORD flags, HANDLE tmpl);
__declspec(dllimport) BOOL __stdcall WriteFile(HANDLE h, const void *buf, DWORD n,
                                               DWORD *written, void *ov);
__declspec(dllimport) BOOL __stdcall ReadFile(HANDLE h, void *buf, DWORD n,
                                              DWORD *read, void *ov);
__declspec(dllimport) BOOL __stdcall CloseHandle(HANDLE h);
__declspec(dllimport) void __stdcall ExitProcess(unsigned code);

#define GENERIC_READ   0x80000000u
#define GENERIC_WRITE  0x40000000u
#define CREATE_ALWAYS  2u
#define OPEN_EXISTING  3u
#define FILE_ATTR_NORMAL 0x80u

int host_write_file(const char *path, const void *data, unsigned len)
{
	HANDLE h = CreateFileA(path, GENERIC_WRITE, 0, NULL, CREATE_ALWAYS, FILE_ATTR_NORMAL, NULL);
	DWORD  done = 0;
	BOOL   ok;

	if (h == (HANDLE)-1)
		return -1;
	ok = WriteFile(h, data, len, &done, NULL);
	CloseHandle(h);
	return (ok && done == len) ? 0 : -1;
}

unsigned host_read_file(const char *path, void *buf, unsigned max)
{
	HANDLE  h = CreateFileA(path, GENERIC_READ, 1, NULL, OPEN_EXISTING, FILE_ATTR_NORMAL, NULL);
	DWORD   got = 0;

	if (h == (HANDLE)-1)
		return 0;
	if (!ReadFile(h, buf, max, &got, NULL))
		got = 0;
	CloseHandle(h);
	return (unsigned)got;
}

/* ----------------------------------------------------------------- libc --- */

void *memcpy(void *dst, const void *src, size_t n)
{
	unsigned char *d = (unsigned char *)dst;
	const unsigned char *s = (const unsigned char *)src;

	while (n--)
		*d++ = *s++;
	return dst;
}

void *memset(void *dst, int c, size_t n)
{
	unsigned char *d = (unsigned char *)dst;

	while (n--)
		*d++ = (unsigned char)c;
	return dst;
}

size_t strlen(const char *s)
{
	const char *p = s;

	while (*p != 0)
		p++;
	return (size_t)(p - s);
}

int strcmp(const char *a, const char *b)
{
	while (*a != 0 && *a == *b) {
		a++;
		b++;
	}
	return (int)(unsigned char)*a - (int)(unsigned char)*b;
}

char *strcat(char *dst, const char *src)
{
	char *p = dst + strlen(dst);

	while ((*p++ = *src++) != 0)
		;
	return dst;
}

/* printf subset the drawing code uses: %d %u %x %X %s %% with '-', '0' flags,
 * a field width and an optional 'l' length modifier. */
int snprintf(char *buf, size_t n, const char *fmt, ...)
{
	va_list ap;
	size_t  pos = 0;
	const char *p = fmt;

	if (n == 0)
		return 0;
	va_start(ap, fmt);
	while (*p != 0 && pos + 1 < n) {
		char        tmp[32];
		int         len = 0, pad, i;
		int         left = 0, zero = 0, width = 0;

		if (*p != '%') {
			buf[pos++] = *p++;
			continue;
		}
		p++;
		while (*p == '-' || *p == '0') {
			if (*p == '-')
				left = 1;
			else
				zero = 1;
			p++;
		}
		while (*p >= '0' && *p <= '9') {
			width = width * 10 + (*p - '0');
			p++;
		}
		if (*p == 'l')
			p++;
		switch (*p) {
		case 'd': {
			int          v = va_arg(ap, int);
			unsigned int uv = v < 0 ? (unsigned int)(-(long long)v) : (unsigned int)v;

			if (v < 0)
				tmp[len++] = '-';
			{
				char    digs[16];
				int     dn = 0;

				if (uv == 0)
					digs[dn++] = '0';
				while (uv != 0) {
					digs[dn++] = (char)('0' + uv % 10);
					uv /= 10;
				}
				while (dn > 0)
					tmp[len++] = digs[--dn];
			}
			break;
		}
		case 'u':
		case 'x':
		case 'X': {
			unsigned int uv = va_arg(ap, unsigned int);
			unsigned int base = (*p == 'u') ? 10 : 16;
			char         digs[16];
			int          dn = 0;

			if (uv == 0)
				digs[dn++] = '0';
			while (uv != 0) {
				unsigned int d = uv % base;

				digs[dn++] = (char)(d < 10 ? '0' + d
				                           : ((*p == 'X' ? 'A' : 'a') + d - 10));
				uv /= base;
			}
			while (dn > 0)
				tmp[len++] = digs[--dn];
			break;
		}
		case 's': {
			const char *s = va_arg(ap, const char *);

			if (s == NULL)
				s = "(null)";
			pad = width - (int)strlen(s);
			if (!left)
				while (pad-- > 0 && pos + 1 < n)
					buf[pos++] = ' ';
			for (; *s != 0 && pos + 1 < n; s++)
				buf[pos++] = *s;
			if (left)
				while (pad-- > 0 && pos + 1 < n)
					buf[pos++] = ' ';
			if (*p != 0)
				p++;
			continue;
		}
		case '%':
			buf[pos++] = '%';
			break;
		default:
			buf[pos++] = '%';
			if (*p != 0)
				buf[pos++] = *p;
			break;
		}
		if (*p != 0)
			p++;
		if (len == 0)
			continue;
		pad = width - len;
		if (!left) {
			for (i = 0; i < pad && pos + 1 < n; i++)
				buf[pos++] = zero ? '0' : ' ';
		}
		for (i = 0; i < len && pos + 1 < n; i++)
			buf[pos++] = tmp[i];
		if (left) {
			for (i = 0; i < pad && pos + 1 < n; i++)
				buf[pos++] = ' ';
		}
	}
	va_end(ap);
	buf[pos] = 0;
	return (int)pos;
}

/* ----------------------------------------------------------------- entry --- */

int preview_main(void);

void entry(void)
{
	ExitProcess((unsigned)preview_main());
}

