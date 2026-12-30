#pragma once

#include <stdint.h>

/* Linear 32bpp framebuffer drawing: rectangles and rounded shapes, blitted
 * image tiles, and the bitmap text of font.h. Every call clips to the screen,
 * so a tile at the edge of the grid cannot corrupt the framebuffer. */

void gfx_fill(uint8_t *fb, uint32_t color);
void gfx_rect(uint8_t *fb, int x, int y, int w, int h, uint32_t color);
void gfx_frame(uint8_t *fb, int x, int y, int w, int h, int t, uint32_t color);

/* Filled / outlined rectangle with corner radius r (r = 0 is a plain rect). */
void gfx_round_rect(uint8_t *fb, int x, int y, int w, int h, int r, uint32_t color);
void gfx_round_frame(uint8_t *fb, int x, int y, int w, int h, int r, int t, uint32_t color);

/* Blend two 0xAARRGGBB colours: w is the weight of a, 0..255 (0 gives b, 255
 * gives a). The result is always opaque. Tints and shades of the palette are
 * this one call: a colour 20% over the panel is gfx_mix(c, panel, 51). */
uint32_t gfx_mix(uint32_t a, uint32_t b, int w);

/* Gradients, colour lerped from one edge to the other: gfx_grad_h left to
 * right over w columns, gfx_grad_v top to bottom over h rows,
 * gfx_round_grad_v a corner-radius-r rectangle with a vertical gradient and
 * gfx_pill_grad_h a pill (radius h/2) with a horizontal one. */
void gfx_grad_h(uint8_t *fb, int x, int y, int w, int h, uint32_t left, uint32_t right);
void gfx_grad_v(uint8_t *fb, int x, int y, int w, int h, uint32_t top, uint32_t bottom);
void gfx_round_grad_v(uint8_t *fb, int x, int y, int w, int h, int r, uint32_t top,
                      uint32_t bottom);
void gfx_pill_grad_h(uint8_t *fb, int x, int y, int w, int h, uint32_t left, uint32_t right);

/* Filled circle and ring of radius r, ring thickness t. */
void gfx_circle(uint8_t *fb, int cx, int cy, int r, uint32_t color);
void gfx_ring(uint8_t *fb, int cx, int cy, int r, int t, uint32_t color);

/* Copy a w x h block of 0xAARRGGBB pixels (opaque) from src to (x, y). */
void gfx_blit(uint8_t *fb, int x, int y, int w, int h, const uint32_t *src);

/* Same, but the high byte of each source pixel is its coverage: 0 keeps the
 * framebuffer pixel, 255 replaces it, anything between blends the two. Used for
 * the button art (padart.c), whose corners are transparent. */
void gfx_blit_a(uint8_t *fb, int x, int y, int w, int h, const uint32_t *src);

/* Text at (x, y), UTF-8, with y the TOP of the glyph cell for `size` (FONT_*
 * in font.h), not the baseline. gfx_text returns the x just past the last
 * glyph, gfx_text_w the ink width without drawing, gfx_text_h the cell height.
 * gfx_text_c centres on cx, gfx_text_r puts the right ink edge at xr. */
int gfx_text(uint8_t *fb, int x, int y, int size, const char *s, uint32_t color);
int gfx_text_w(int size, const char *s);
int gfx_text_h(int size);
int gfx_text_c(uint8_t *fb, int cx, int y, int size, const char *s, uint32_t color);
int gfx_text_r(uint8_t *fb, int xr, int y, int size, const char *s, uint32_t color);

