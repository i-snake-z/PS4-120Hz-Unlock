#pragma once

#include <stdint.h>

/*
 * Button art for the hint bar: the PlayStation X, O, L1, R1, d-pad and
 * triangle icons that replaced the lettered pills. padart.c is the rasterised
 * result (its header names the button each icon draws), so there is nothing to
 * decode at run time: an icon is a plain array of 0xAARRGGBB pixels whose high
 * byte is the coverage, drawn with gfx_blit_a() over the panel.
 */

enum { PAD_X = 0, PAD_O, PAD_L1, PAD_R1, PAD_DPAD, PAD_TRIANGLE, PAD_COUNT };

typedef struct {
	int             w, h;
	const uint32_t *px;     /* w * h pixels, alpha 0 = the panel shows through */
} PadIcon;

/* The art of one button at the size the footer draws it; NULL out of range. */
const PadIcon *padart_get(int id);
