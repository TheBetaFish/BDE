/* SPDX-License-Identifier: 0BSD */
/* Text: the letters of letters.c as pixels. */
#include <math.h>
#include <stdlib.h>

#include "gfx.h"
#include "letters.h"

struct glyph {
	struct glyph *next;
	uint32_t ch;
	short size, style;
	short left, top, w, h;	/* top is above the baseline */
	short advance;
	uint8_t *mask;
};

static struct glyph *cache[1024];

/* Move the heights that most letters share to the middle of a pixel, so that
 * small text is sharp. */
static float
fit_height(float y, float scale)
{
	static const int at[] = { BELOW, 0, XHEIGHT, CAPS };
	float to[4];
	int i;

	for (i = 0; i < 4; i++)
		to[i] = roundf(at[i] * scale) + 0.5f;
	for (i = 0; i < 2; i++)
		if (y < at[i + 1])
			break;
	return to[i] + (y - at[i]) * (to[i + 1] - to[i]) / (at[i + 1] - at[i]);
}

/* How much of each pixel is covered, in the row whose upper edge is at "top".
 * It's cut into thin lines, and on each of them this is exact. */
static void
cover_row(const struct piece *pieces, int count, int left, int top, float *row,
    int w)
{
	enum { LINES = 16, MOST = 64 };
	struct { float from, to; } part[MOST], a;
	int i, j, k, n, line;

	for (i = 0; i < w; i++)
		row[i] = 0;
	for (line = 0; line < LINES; line++) {
		float y = top - (line + 0.5f) / LINES, end = 0;

		for (i = n = 0; i < count && n < MOST; i++) {
			const struct piece *p = &pieces[i];

			a.from = 0;
			a.to = w;
			for (k = 0; k < p->n && a.from < a.to; k++) {
				float room = p->c[k] - p->b[k] * y;

				if (fabsf(p->a[k]) < 1e-5f)
					a.to = room > 0 ? a.to : 0;
				else if (p->a[k] > 0)
					a.to = fminf(a.to, room / p->a[k] -
					    left);
				else
					a.from = fmaxf(a.from, room / p->a[k] -
					    left);
			}
			if (a.from >= a.to)
				continue;
			for (j = n++; j > 0 && part[j - 1].from > a.from; j--)
				part[j] = part[j - 1];
			part[j] = a;
		}
		/* What several of them cover counts once. */
		for (i = 0; i < n; i++) {
			float x = fmaxf(part[i].from, end);

			for (; x < part[i].to; x = end) {
				end = fminf(part[i].to, floorf(x) + 1);
				row[(int)x] += (end - x) / LINES;
			}
		}
	}
}

static struct glyph *
glyph_get(uint32_t ch, int size, int style)
{
	unsigned slot = (ch * 131 + size * 17 + style * 7) % 1024;
	struct point p[LETTER_MOST / LETTER_FINEST];
	struct piece *pieces;
	float scale = size / 100.0f, width, minx = 1e9f, maxx = -1e9f, x0, x1;
	float y0 = 1e9f, y1 = -1e9f, half, *row;
	struct glyph *g;
	int n, body, i, x, y, count;

	for (g = cache[slot]; g != NULL; g = g->next)
		if (g->ch == ch && g->size == size && g->style == style)
			return g;
	g = calloc(1, sizeof(*g));
	if (g == NULL)
		abort();
	g->ch = ch;
	g->size = size;
	g->style = style;
	g->next = cache[slot];
	cache[slot] = g;

	width = scale * (style & TEXT_BOLD ? PEN_BOLD : PEN_PLAIN);
	if (width < 1.1f)
		width = 1.1f;
	half = width / 2;
	n = letter_points(ch, style & TEXT_MONO, 1, p, &body);
	for (i = 0; i < body; i++) {
		minx = fminf(minx, p[i].x);
		maxx = fmaxf(maxx, p[i].x);
	}
	if (n == 0) {
		g->advance = (int)roundf(size * 0.28f);
		if (style & TEXT_MONO)
			text_cell(size, &x, NULL, NULL), g->advance = x;
		return g;
	}

	/* The outer strokes go in the middle of a pixel too. */
	if (style & TEXT_MONO) {
		int cell;
		float w, room;

		text_cell(size, &cell, NULL, NULL);
		room = cell - width - 0.4f;
		w = (maxx - minx) * scale;
		if (w > room)
			w = room;
		w = roundf(w);
		x0 = floorf((cell - w) / 2) + 0.5f;
		x1 = x0 + w;
		if (x1 + half > cell + 0.3f)
			x0--, x1--;
		g->advance = cell;
	} else {
		/* Room at both sides. Digits all take the same. */
		float more = style & TEXT_BOLD ? 2 : 0, left, right;

		letter_sides(p, body, &left, &right);
		x0 = fmaxf(floorf((left + more) * scale), 1) + 0.5f;
		x1 = x0 + roundf((maxx - minx) * scale);
		g->advance = (int)roundf(x1 + (right + more) *
		    scale);
		if (ch >= '0' && ch <= '9') {
			int all = (int)roundf(size * 0.62f);
			int shift = (all - g->advance) / 2;

			x0 += shift;
			x1 += shift;
			g->advance = all;
		}
	}
	/* The accent keeps its own width, around the middle. */
	for (i = body; i < n; i++)
		p[i].x = (x0 + x1) / 2 + (p[i].x - (minx + maxx) / 2) * scale;
	for (i = 0; i < n; i++) {
		if (i < body)
			p[i].x = maxx > minx ? x0 + (p[i].x - minx) * (x1 -
			    x0) / (maxx - minx) : x0;
		p[i].y = fit_height(p[i].y, scale);
		y0 = fminf(y0, p[i].y);
		y1 = fmaxf(y1, p[i].y);
	}
	for (i = body; i < n; i++) {
		x0 = fminf(x0, p[i].x);
		x1 = fmaxf(x1, p[i].x);
	}
	/* One that's wide on a letter that's narrow needs more room. */
	if (!(style & TEXT_MONO) && ch != 0x10f && x0 < half) {
		int more = (int)ceilf(half - x0);

		for (i = 0; i < n; i++)
			p[i].x += more;
		x0 += more;
		x1 += more;
		g->advance += 2 * more;
	}
	g->left = (int)floorf(x0 - half - 1);
	g->w = (int)ceilf(x1 + half + 1) - g->left;
	g->top = (int)ceilf(y1 + half + 1);
	g->h = g->top - (int)floorf(y0 - half - 1);
	g->mask = malloc((size_t)g->w * g->h);
	pieces = malloc(n * sizeof(*pieces));
	row = malloc(g->w * sizeof(*row));
	if (g->mask == NULL || pieces == NULL || row == NULL)
		abort();
	count = letter_pieces(p, body, width, fmaxf(width * PEN_HEIGHT, 1),
	    pieces);
	if (style & TEXT_BOLD)
		width = fmaxf(width * PEN_ACCENT, 1.1f);
	count += letter_pieces(p + body, n - body, width, fmaxf(width *
	    PEN_HEIGHT, 1), pieces + count);
	for (y = 0; y < g->h; y++) {
		cover_row(pieces, count, g->left, g->top - y, row, g->w);
		for (x = 0; x < g->w; x++)
			g->mask[y * g->w + x] = (uint8_t)(fminf(row[x], 1) *
			    255 + 0.5f);
	}
	free(row);
	free(pieces);
	return g;
}

static void
glyph_draw(struct surface *s, struct glyph *g, int x, int y, uint32_t color)
{
	struct rect at = { x + g->left, y - g->top, g->w, g->h };
	struct rect r = rect_and(at, s->clip);
	int i, j;

	for (j = r.y; j < r.y + r.h; j++)
		for (i = r.x; i < r.x + r.w; i++) {
			unsigned m = g->mask[(j - at.y) * g->w + i - at.x];

			if (m != 0)
				blend_pixel(&s->px[(size_t)j * s->stride + i],
				    color, m);
		}
}

uint32_t
utf8_next(const char **s)
{
	const unsigned char *p = (const unsigned char *)*s;
	int more = p[0] < 0x80 ? 0 : p[0] >= 0xf0 ? 3 : p[0] >= 0xe0 ? 2 :
	    p[0] >= 0xc0 ? 1 : -1, i;
	uint32_t ch = more <= 0 ? p[0] : p[0] & (0x3f >> more);

	*s += 1;
	if (more < 0)
		return 0xfffd;
	for (i = 1; i <= more; i++) {
		if ((p[i] & 0xc0) != 0x80)
			return 0xfffd;
		ch = ch << 6 | (p[i] & 0x3f);
		*s += 1;
	}
	return ch;
}

int
text_width(const char *str, int size, int style)
{
	int w = 0;

	while (*str != '\0')
		w += glyph_get(utf8_next(&str), size, style)->advance;
	return w;
}

int
text(struct surface *s, int x, int y, const char *str, int size, int style,
    uint32_t color)
{
	while (*str != '\0') {
		struct glyph *g = glyph_get(utf8_next(&str), size, style);

		glyph_draw(s, g, x, y, color);
		x += g->advance;
	}
	return x;
}

int
text_fit(struct surface *s, int x, int y, int width, const char *str, int size,
    int style, uint32_t color)
{
	int dots, end = x + width;

	if (text_width(str, size, style) <= width)
		return text(s, x, y, str, size, style, color);
	dots = text_width("\xe2\x80\xa6", size, style);
	while (*str != '\0') {
		struct glyph *g = glyph_get(utf8_next(&str), size, style);

		if (x + g->advance + dots > end)
			break;
		glyph_draw(s, g, x, y, color);
		x += g->advance;
	}
	return text(s, x, y, "\xe2\x80\xa6", size, style, color);
}

void
text_glyph(struct surface *s, int x, int y, uint32_t ch, int size, int style,
    uint32_t color)
{
	glyph_draw(s, glyph_get(ch, size, style), x, y, color);
}

void
text_cell(int size, int *w, int *h, int *ascent)
{
	if (w != NULL)
		*w = (int)roundf(size * 0.58f);
	if (h != NULL)
		*h = (int)roundf(size * 1.24f);
	if (ascent != NULL)
		*ascent = (int)roundf(size * 0.94f);
}
