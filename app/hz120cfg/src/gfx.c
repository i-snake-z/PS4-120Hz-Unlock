#include <stddef.h>

#include "config.h"
#include "font.h"
#include "gfx.h"

/* framebuffer is linear untiled 32bpp, one 0xAARRGGBB word per pixel (format
 * FB_PIXEL_FORMAT in config.h): a pixel is one uint32 store, and the row loop
 * below is the whole renderer. */

void gfx_fill(uint8_t *fb, uint32_t color)
{
	uint32_t *p = (uint32_t *)fb;
	size_t    n = (size_t)FB_WIDTH * FB_HEIGHT;

	while (n--)
		*p++ = color;
}

void gfx_rect(uint8_t *fb, int x, int y, int w, int h, uint32_t color)
{
	int cy, cx;

	if (w <= 0 || h <= 0)
		return;
	if (x < 0) { w += x; x = 0; }
	if (y < 0) { h += y; y = 0; }
	if (x + w > FB_WIDTH)  w = FB_WIDTH - x;
	if (y + h > FB_HEIGHT) h = FB_HEIGHT - y;
	if (w <= 0 || h <= 0)
		return;

	for (cy = 0; cy < h; cy++) {
		uint32_t *row = (uint32_t *)fb + (size_t)(y + cy) * FB_WIDTH + x;
		for (cx = 0; cx < w; cx++)
			row[cx] = color;
	}
}

void gfx_frame(uint8_t *fb, int x, int y, int w, int h, int t, uint32_t color)
{
	gfx_rect(fb, x, y, w, t, color);
	gfx_rect(fb, x, y + h - t, w, t, color);
	gfx_rect(fb, x, y, t, h, color);
	gfx_rect(fb, x + w - t, y, t, h, color);
}

/* ------------------------------------------------- shape arithmetic ------ */

static int isqrt(int v)
{
	int r = 0;

	if (v <= 0)
		return 0;
	while ((r + 1) * (r + 1) <= v)
		r++;
	return r;
}

/* How far a row of a height-h rounded rectangle (radius r) is inset from its
 * sides; 0 in the straight middle, r at the very top/bottom row. */
static int rrect_inset(int dy, int h, int r)
{
	int d;

	if (r <= 0)
		return 0;
	if (r * 2 > h)
		r = h / 2;
	if (dy >= r && dy < h - r)
		return 0;
	d = dy < r ? r - 1 - dy : dy - (h - r);
	return r - isqrt(r * r - d * d);
}

/* ---------------------------------------------------------- gradients --- */

uint32_t gfx_mix(uint32_t a, uint32_t b, int w)
{
	unsigned ar, ag, ab, br, bg, bb, iw;

	if (w <= 0)
		return b;
	if (w >= 255)
		return a;
	iw = 255u - (unsigned)w;
	ar = (a >> 16) & 0xFFu; ag = (a >> 8) & 0xFFu; ab = a & 0xFFu;
	br = (b >> 16) & 0xFFu; bg = (b >> 8) & 0xFFu; bb = b & 0xFFu;
	ar = (ar * (unsigned)w + br * iw + 127u) / 255u;
	ag = (ag * (unsigned)w + bg * iw + 127u) / 255u;
	ab = (ab * (unsigned)w + bb * iw + 127u) / 255u;
	return 0xFF000000u | (ar << 16) | (ag << 8) | ab;
}

void gfx_grad_h(uint8_t *fb, int x, int y, int w, int h, uint32_t left, uint32_t right)
{
	int cx;

	if (w <= 0 || h <= 0)
		return;
	for (cx = 0; cx < w; cx++) {
		int wt = w > 1 ? 255 - (cx * 255) / (w - 1) : 255;

		gfx_rect(fb, x + cx, y, 1, h, gfx_mix(left, right, wt));
	}
}

void gfx_grad_v(uint8_t *fb, int x, int y, int w, int h, uint32_t top, uint32_t bottom)
{
	int cy;

	if (w <= 0 || h <= 0)
		return;
	for (cy = 0; cy < h; cy++) {
		int wt = h > 1 ? 255 - (cy * 255) / (h - 1) : 255;

		gfx_rect(fb, x, y + cy, w, 1, gfx_mix(top, bottom, wt));
	}
}

void gfx_round_grad_v(uint8_t *fb, int x, int y, int w, int h, int r, uint32_t top,
                      uint32_t bottom)
{
	int dy;

	if (w <= 0 || h <= 0)
		return;
	if (r * 2 > h)
		r = h / 2;
	if (r * 2 > w)
		r = w / 2;
	for (dy = 0; dy < h; dy++) {
		int in = rrect_inset(dy, h, r);
		int wt = h > 1 ? 255 - (dy * 255) / (h - 1) : 255;

		gfx_rect(fb, x + in, y + dy, w - 2 * in, 1, gfx_mix(top, bottom, wt));
	}
}

void gfx_pill_grad_h(uint8_t *fb, int x, int y, int w, int h, uint32_t left, uint32_t right)
{
	int r = h / 2, dx;

	if (w <= 0 || h <= 0)
		return;
	for (dx = 0; dx < w; dx++) {
		int in = rrect_inset(dx, w, r);
		int wt = w > 1 ? 255 - (dx * 255) / (w - 1) : 255;

		gfx_rect(fb, x + dx, y + in, 1, h - 2 * in, gfx_mix(left, right, wt));
	}
}

/* ------------------------------------------------------------- shapes --- */

void gfx_round_rect(uint8_t *fb, int x, int y, int w, int h, int r, uint32_t color)
{
	int dy;

	if (w <= 0 || h <= 0)
		return;
	if (r * 2 > h)
		r = h / 2;
	if (r * 2 > w)
		r = w / 2;
	for (dy = 0; dy < h; dy++) {
		int in = rrect_inset(dy, h, r);

		gfx_rect(fb, x + in, y + dy, w - 2 * in, 1, color);
	}
}

void gfx_round_frame(uint8_t *fb, int x, int y, int w, int h, int r, int t, uint32_t color)
{
	int dy;

	if (w <= 0 || h <= 0 || t <= 0)
		return;
	if (r * 2 > h)
		r = h / 2;
	if (r * 2 > w)
		r = w / 2;
	if (t * 2 >= h || t * 2 >= w) {
		gfx_round_rect(fb, x, y, w, h, r, color);
		return;
	}
	for (dy = 0; dy < h; dy++) {
		int outer = rrect_inset(dy, h, r);
		int inner;

		if (dy < t || dy >= h - t) {
			gfx_rect(fb, x + outer, y + dy, w - 2 * outer, 1, color);
			continue;
		}
		inner = t + rrect_inset(dy - t, h - 2 * t, r - t > 0 ? r - t : 0);
		if (inner <= outer) {
			gfx_rect(fb, x + outer, y + dy, w - 2 * outer, 1, color);
			continue;
		}
		gfx_rect(fb, x + outer, y + dy, inner - outer, 1, color);
		gfx_rect(fb, x + w - inner, y + dy, inner - outer, 1, color);
	}
}

void gfx_circle(uint8_t *fb, int cx, int cy, int r, uint32_t color)
{
	int dy;

	if (r <= 0)
		return;
	for (dy = -r; dy <= r; dy++) {
		int half = isqrt(r * r - dy * dy);

		gfx_rect(fb, cx - half, cy + dy, 2 * half + 1, 1, color);
	}
}

void gfx_ring(uint8_t *fb, int cx, int cy, int r, int t, uint32_t color)
{
	int dy, ri;

	if (r <= 0 || t <= 0)
		return;
	if (t > r)
		t = r;
	ri = r - t;
	for (dy = -r; dy <= r; dy++) {
		int outer = isqrt(r * r - dy * dy);
		int inner = (dy >= -ri && dy <= ri) ? isqrt(ri * ri - dy * dy) : -1;

		if (inner < 0) {
			gfx_rect(fb, cx - outer, cy + dy, 2 * outer + 1, 1, color);
		} else if (outer > inner) {
			gfx_rect(fb, cx - outer, cy + dy, outer - inner, 1, color);
			gfx_rect(fb, cx + inner + 1, cy + dy, outer - inner, 1, color);
		}
	}
}

void gfx_blit(uint8_t *fb, int x, int y, int w, int h, const uint32_t *src)
{
	int row;

	if (src == NULL || w <= 0 || h <= 0)
		return;
	for (row = 0; row < h; row++) {
		int dy = y + row;
		int x0 = x, w0 = w, ox = 0;

		if (dy < 0 || dy >= FB_HEIGHT)
			continue;
		if (x0 < 0) { ox = -x0; w0 += x0; x0 = 0; }
		if (x0 + w0 > FB_WIDTH)
			w0 = FB_WIDTH - x0;
		if (w0 <= 0)
			continue;
		{
			uint32_t       *dst = (uint32_t *)fb + (size_t)dy * FB_WIDTH + x0;
			const uint32_t *s = src + (size_t)row * w + ox;
			int             i;

			for (i = 0; i < w0; i++)
				dst[i] = s[i];
		}
	}
}

void gfx_blit_a(uint8_t *fb, int x, int y, int w, int h, const uint32_t *src)
{
	int row;

	if (src == NULL || w <= 0 || h <= 0)
		return;
	for (row = 0; row < h; row++) {
		int dy = y + row;
		int x0 = x, w0 = w, ox = 0;

		if (dy < 0 || dy >= FB_HEIGHT)
			continue;
		if (x0 < 0) { ox = -x0; w0 += x0; x0 = 0; }
		if (x0 + w0 > FB_WIDTH)
			w0 = FB_WIDTH - x0;
		if (w0 <= 0)
			continue;
		{
			uint32_t       *dst = (uint32_t *)fb + (size_t)dy * FB_WIDTH + x0;
			const uint32_t *s = src + (size_t)row * w + ox;
			int             i;

			for (i = 0; i < w0; i++) {
				uint32_t p = s[i];
				int      a = (int)(p >> 24);

				if (a != 0)
					dst[i] = gfx_mix(p, dst[i], a);
			}
		}
	}
}

/* --------------------------------------------------------------- text --- */

/* One glyph of 1-bit rows: every run of lit pixels on a row becomes a rect, so
 * a line of text costs a few hundred small rects instead of one per pixel. */
static void glyph_draw(uint8_t *fb, int x, int y, const Font *f, int idx, uint32_t color)
{
	const FontGlyph *g = &f->glyph[idx];
	const uint32_t  *rows = f->rows + (size_t)idx * f->height;
	int              r;

	if (g->w == 0)
		return;
	for (r = 0; r < f->height; r++) {
		uint32_t m = rows[r];
		int      c = 0;

		while (m != 0) {
			int len = 0;

			while ((m & 1u) == 0) {
				m >>= 1;
				c++;
			}
			while ((m & 1u) != 0) {
				m >>= 1;
				c++;
				len++;
			}
			gfx_rect(fb, x + g->xoff + c - len, y + r, len, 1, color);
		}
	}
}

/* One UTF-8 character: the code point, *s moved past its bytes. A byte that
 * does not start a well-formed sequence is read as Latin-1 and costs one byte,
 * so an 8-bit string still shows something instead of a '?' per byte. */
static uint32_t utf8_next(const char **s)
{
	const unsigned char *p = (const unsigned char *)*s;
	uint32_t             cp = p[0];
	int                  need, i;

	if (cp < 0x80) {
		*s += 1;
		return cp;
	}
	need = cp >= 0xF0 ? 4 : cp >= 0xE0 ? 3 : cp >= 0xC2 ? 2 : 0;
	if (need == 0 || (need == 4 && cp > 0xF4)) {
		*s += 1;
		return cp;
	}
	cp &= need == 2 ? 0x1F : need == 3 ? 0x0F : 0x07;
	for (i = 1; i < need; i++) {
		if ((p[i] & 0xC0) != 0x80) {    /* cut off: the lead byte alone */
			*s += 1;
			return (uint32_t)p[0];
		}
		cp = (cp << 6) | (uint32_t)(p[i] & 0x3F);
	}
	*s += need;
	return cp;
}

int gfx_text(uint8_t *fb, int x, int y, int size, const char *s, uint32_t color)
{
	const Font *f = font_get(size);

	if (f == NULL || s == NULL)
		return x;
	while (*s != 0) {
		int idx = font_glyph_index(utf8_next(&s));

		glyph_draw(fb, x, y, f, idx, color);
		x += f->glyph[idx].adv;
	}
	return x;
}

int gfx_text_w(int size, const char *s)
{
	const Font *f = font_get(size);
	int         w = 0, last = 0;

	if (f == NULL || s == NULL)
		return 0;
	while (*s != 0) {
		last = font_glyph_index(utf8_next(&s));
		w += f->glyph[last].adv;
	}
	if (w == 0)
		return 0;
	/* ink width, not advance: drop the right side bearing of the last glyph */
	w -= f->glyph[last].adv - f->glyph[last].xoff - f->glyph[last].w;
	return w;
}

int gfx_text_h(int size)
{
	const Font *f = font_get(size);

	return f != NULL ? f->height : 0;
}

int gfx_text_c(uint8_t *fb, int cx, int y, int size, const char *s, uint32_t color)
{
	return gfx_text(fb, cx - gfx_text_w(size, s) / 2, y, size, s, color);
}

int gfx_text_r(uint8_t *fb, int xr, int y, int size, const char *s, uint32_t color)
{
	return gfx_text(fb, xr - gfx_text_w(size, s), y, size, s, color);
}
