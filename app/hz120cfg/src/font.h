#pragma once

#include <stdint.h>

/*
 * Text for the settings app: Segoe UI rasterised into 1-bit row masks by
 * tools/mkfont.py - font.c is generated, do not edit it by hand. Five sizes,
 * each a full ASCII 0x20..0x7e set; every glyph of one size shares a cell
 * height so one top-left origin positions a whole line. A cell holds the whole
 * ink of the set: the ascenders, and below the baseline the descender rows of
 * 'y', 'g', 'p', 'j' and ',', which is why it is a few rows taller than the
 * font's ascent + descent.
 *
 * A glyph covers columns [xoff, xoff + w) from the pen, bit c of a row is
 * column c. y is the top of the cell, not the baseline.
 */
#define FONT_GLYPHS 95

enum {
	FONT_XS = 0,    /* 20 px regular:   top bar, pill captions        */
	FONT_S  = 1,    /* 24 px regular:   title id, message, page label */
	FONT_SB = 2,    /* 24 px semibold:  state lines, footer hints     */
	FONT_M  = 3,    /* 27 px semibold:  card titles                   */
	FONT_L  = 4,    /* 32 px semibold:  section heading, app name     */
	FONT_COUNT
};

typedef struct {
	int8_t  xoff;
	uint8_t w;
	uint8_t adv;
} FontGlyph;

typedef struct {
	int              height;   /* rows per glyph cell            */
	const FontGlyph *glyph;    /* FONT_GLYPHS entries            */
	const uint32_t  *rows;     /* FONT_GLYPHS * height row masks */
} Font;

/* NULL when size is out of range. */
const Font *font_get(int size);
