/* Minimal stand-ins for the few libc entry points the drawing code uses.
 * tools/uipreview.py compiles the app's font/gfx/ui sources for Windows with
 * -ffreestanding and links them against tools/preview/host.c, so the layout
 * can be rendered on the PC before a package goes to the console. */
#pragma once
#include <stddef.h>

void *memcpy(void *dst, const void *src, size_t n);
void *memset(void *dst, int c, size_t n);
size_t strlen(const char *s);
int strcmp(const char *a, const char *b);
char *strcat(char *dst, const char *src);
