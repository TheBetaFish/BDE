/* SPDX-License-Identifier: 0BSD */
/*
 * bryairBSD's own typeface. Every letter is a pen stroke of even width, given
 * as a few lines and curves, so it can be drawn at any size and weight.
 *
 * The numbers are in hundredths of the text size, with y going up from the
 * baseline. They describe the middle of the stroke. The pen's commands are:
 *   M x y			go there without drawing
 *   L x y ...			lines
 *   Q cx cy x y		a curve with one control point
 *   C ax ay bx by x y		a curve with two
 *   O cx cy rx ry from to	part of an ellipse, in degrees
 */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "gfx.h"

enum { XHEIGHT = 50, CAPS = 70, BELOW = -20 };

static const char *const letters[95] = {
	[' ' - 32] = "",
	['!' - 32] = "M0 70 L0 22 M0 0 L0 1",
	['"' - 32] = "M0 70 L0 52 M14 70 L14 52",
	['#' - 32] = "M14 68 L8 2 M34 68 L28 2 M2 46 L42 46 M0 24 L40 24",
	['$' - 32] = "M37 57 C32 70 3 70 3 51 C3 32 39 40 39 19 C39 0 6 0 0 13 M20 78 L20 -8",
	['%' - 32] = "O12 56 12 14 0 360 O48 14 12 14 0 360 M50 70 L10 0",
	['&' - 32] = "M52 0 L10 46 C2 56 8 70 20 70 C32 70 37 56 28 47 L10 33 C-6 20 0 0 19 0 C34 0 46 14 46 32",
	['\'' - 32] = "M0 70 L0 52",
	['(' - 32] = "M14 76 C-4 52 -4 14 14 -12",
	[')' - 32] = "M0 76 C18 52 18 14 0 -12",
	['*' - 32] = "M14 70 L14 42 M2 63 L26 49 M26 63 L2 49",
	['+' - 32] = "M18 48 L18 12 M0 30 L36 30",
	[',' - 32] = "M5 2 L0 -12",
	['-' - 32] = "M0 28 L22 28",
	['.' - 32] = "M0 0 L0 1",
	['/' - 32] = "M0 -6 L28 76",
	['0' - 32] = "O21 35 21 35 0 360",
	['1' - 32] = "M4 56 L22 70 L22 0",
	['2' - 32] = "M1 54 C3 75 40 76 40 51 C40 34 12 20 0 0 L42 0",
	['3' - 32] = "M2 60 C8 74 38 74 38 54 C38 42 28 38 15 38 C30 38 41 32 41 19 C41 -6 5 -6 0 12",
	['4' - 32] = "M33 0 L33 70 L0 20 L44 20",
	['5' - 32] = "M38 70 L6 70 L3 38 C14 48 42 46 42 22 C42 -6 7 -6 0 10",
	['6' - 32] = "O21 22 21 22 0 360 M34 70 C16 58 0 42 0 22",
	['7' - 32] = "M0 70 L41 70 L14 0",
	['8' - 32] = "O21 53 17 17 0 360 O21 18 21 18 0 360",
	['9' - 32] = "O21 48 21 22 0 360 M42 48 C42 28 26 12 8 0",
	[':' - 32] = "M0 0 L0 1 M0 43 L0 44",
	[';' - 32] = "M5 2 L0 -12 M5 43 L5 44",
	['<' - 32] = "M32 50 L0 30 L32 10",
	['=' - 32] = "M0 39 L36 39 M0 21 L36 21",
	['>' - 32] = "M0 50 L32 30 L0 10",
	['?' - 32] = "M0 56 C4 75 36 74 36 52 C36 38 17 38 17 21 M17 0 L17 1",
	['@' - 32] = "O32 27 11 13 0 360 M43 40 L43 20 C44 10 60 12 60 30 C60 54 48 66 31 66 C12 66 0 50 0 28 C0 0 24 -14 48 -5",
	['A' - 32] = "M0 0 L27 70 L54 0 M10 24 L44 24",
	['B' - 32] = "M0 0 L0 70 L24 70 O24 54 17 16 90 -90 M0 38 L25 38 O25 19 20 19 90 -90 L0 0",
	['C' - 32] = "O31 35 31 35 48 312",
	['D' - 32] = "M0 0 L0 70 L18 70 O18 35 35 35 90 -90 L0 0",
	['E' - 32] = "M38 70 L0 70 L0 0 L39 0 M0 37 L34 37",
	['F' - 32] = "M38 70 L0 70 L0 0 M0 35 L33 35",
	['G' - 32] = "O31 35 31 35 48 360 L36 35",
	['H' - 32] = "M0 70 L0 0 M48 70 L48 0 M0 37 L48 37",
	['I' - 32] = "M0 70 L0 0",
	['J' - 32] = "M28 70 L28 18 O14 18 14 18 0 -170",
	['K' - 32] = "M0 70 L0 0 M42 70 L0 26 M14 41 L45 0",
	['L' - 32] = "M0 70 L0 0 L36 0",
	['M' - 32] = "M0 0 L0 70 L30 18 L60 70 L60 0",
	['N' - 32] = "M0 0 L0 70 L48 0 L48 70",
	['O' - 32] = "O33 35 33 35 0 360",
	['P' - 32] = "M0 0 L0 70 L24 70 O24 51 19 19 90 -90 L0 32",
	['Q' - 32] = "O33 35 33 35 0 360 M42 17 L62 -4",
	['R' - 32] = "M0 0 L0 70 L24 70 O24 51 19 19 90 -90 L0 32 M22 32 L45 0",
	['S' - 32] = "M41 57 C35 74 3 75 3 53 C3 30 44 41 44 18 C44 -5 6 -6 0 14",
	['T' - 32] = "M0 70 L50 70 M25 70 L25 0",
	['U' - 32] = "M0 70 L0 24 O24 24 24 24 180 360 L48 70",
	['V' - 32] = "M0 70 L26 0 L52 70",
	['W' - 32] = "M0 70 L19 0 L38 62 L57 0 L76 70",
	['X' - 32] = "M0 70 L46 0 M46 70 L0 0",
	['Y' - 32] = "M0 70 L24 34 L48 70 M24 34 L24 0",
	['Z' - 32] = "M2 70 L44 70 L0 0 L46 0",
	['[' - 32] = "M14 76 L0 76 L0 -12 L14 -12",
	['\\' - 32] = "M0 76 L28 -6",
	[']' - 32] = "M0 76 L14 76 L14 -12 L0 -12",
	['^' - 32] = "M0 42 L16 70 L32 42",
	['_' - 32] = "M0 -10 L44 -10",
	['`' - 32] = "M0 72 L10 60",
	['a' - 32] = "O20 25 20 25 0 360 M40 50 L40 0",
	['b' - 32] = "M0 70 L0 0 O20 25 20 25 0 360",
	['c' - 32] = "O20 25 20 25 52 308",
	['d' - 32] = "O20 25 20 25 0 360 M40 70 L40 0",
	['e' - 32] = "M0 27 L40 27 O20 25 20 25 5 316",
	['f' - 32] = "M24 70 C12 72 9 66 9 55 L9 0 M0 50 L22 50",
	['g' - 32] = "O20 25 20 25 0 360 M40 50 L40 -2 C40 -24 12 -24 4 -14",
	['h' - 32] = "M0 70 L0 0 M0 31 O18 31 18 19 180 0 L36 0",
	['i' - 32] = "M0 50 L0 0 M0 68 L0 69",
	['j' - 32] = "M10 50 L10 -8 C10 -18 6 -20 0 -20 M10 68 L10 69",
	['k' - 32] = "M0 70 L0 0 M32 50 L0 19 M12 31 L35 0",
	['l' - 32] = "M0 70 L0 0",
	['m' - 32] = "M0 50 L0 0 M0 35 O14 35 14 15 180 0 L28 0 M28 35 O42 35 14 15 180 0 L56 0",
	['n' - 32] = "M0 50 L0 0 M0 31 O18 31 18 19 180 0 L36 0",
	['o' - 32] = "O21 25 21 25 0 360",
	['p' - 32] = "M0 50 L0 -20 O20 25 20 25 0 360",
	['q' - 32] = "O20 25 20 25 0 360 M40 50 L40 -20",
	['r' - 32] = "M0 50 L0 0 M0 30 C1 44 9 51 22 50",
	['s' - 32] = "M31 41 C27 53 3 53 3 38 C3 23 33 29 33 13 C33 -4 4 -4 0 10",
	['t' - 32] = "M9 66 L9 13 C9 2 14 0 24 0 M0 50 L23 50",
	['u' - 32] = "M0 50 L0 19 O18 19 18 19 180 360 M36 50 L36 0",
	['v' - 32] = "M0 50 L19 0 L38 50",
	['w' - 32] = "M0 50 L14 0 L28 46 L42 0 L56 50",
	['x' - 32] = "M0 50 L35 0 M35 50 L0 0",
	['y' - 32] = "M0 50 L19 2 M38 50 L16 -9 C12 -19 8 -20 1 -20",
	['z' - 32] = "M1 50 L33 50 L0 0 L34 0",
	['{' - 32] = "M18 76 C6 76 9 68 9 52 C9 38 8 32 0 32 C8 32 9 26 9 12 C9 -4 6 -12 18 -12",
	['|' - 32] = "M0 76 L0 -14",
	['}' - 32] = "M0 76 C12 76 9 68 9 52 C9 38 10 32 18 32 C10 32 9 26 9 12 C9 -4 12 -12 0 -12",
	['~' - 32] = "M0 26 C8 40 16 34 20 30 C24 26 32 20 40 34",
};

/* In a terminal the narrow letters get feet, and zero gets a dot, so that
 * lines of code can be read. */
static const struct {
	char ch;
	const char *pen;
} mono_letters[] = {
	{ 'i', "M4 50 L19 50 L19 0 M2 0 L36 0 M18 68 L18 69" },
	{ 'l', "M4 70 L19 70 L19 0 M2 0 L36 0" },
	{ 'I', "M2 70 L34 70 M18 70 L18 0 M2 0 L34 0" },
	{ '1', "M4 58 L20 70 L20 0 M4 0 L36 0" },
	{ '0', "O19 35 19 35 0 360 M19 33 L19 37" },
	{ 'j', "M8 50 L24 50 L24 -6 C24 -18 16 -20 6 -20 M23 68 L23 69" },
	{ 'r', "M4 50 L4 0 M4 30 C5 44 14 52 32 49" },
	{ 'f', "M34 70 C18 72 13 66 13 55 L13 0 M0 50 L32 50" },
	{ 't', "M12 66 L12 13 C12 2 18 0 34 0 M0 50 L33 50" },
};

/* Characters beyond ASCII. */
static const struct {
	uint32_t ch;
	const char *pen;
} others[] = {
	{ 0x2013, "M0 28 L36 28" },			/* en dash */
	{ 0x2014, "M0 28 L62 28" },			/* em dash */
	{ 0x2018, "M5 70 L0 56" },
	{ 0x2019, "M5 70 L0 56" },
	{ 0x201c, "M5 70 L0 56 M18 70 L13 56" },
	{ 0x201d, "M5 70 L0 56 M18 70 L13 56" },
	{ 0x2022, "O6 30 3 3 0 360 M6 30 L6 31" },
	{ 0x2026, "M0 0 L0 1 M20 0 L20 1 M40 0 L40 1" },
	{ 0x00a9, "O33 35 33 35 0 360 O33 35 15 17 48 312" },
	{ 0x00b0, "O9 60 9 10 0 360" },
	{ 0x00b7, "M0 30 L0 31" },
	{ 0x00d7, "M0 46 L32 14 M32 46 L0 14" },
	{ 0x2190, "M44 30 L0 30 M16 46 L0 30 L16 14" },
	{ 0x2191, "M16 0 L16 60 M0 44 L16 60 L32 44" },
	{ 0x2192, "M0 30 L44 30 M28 46 L44 30 L28 14" },
	{ 0x2193, "M16 60 L16 0 M0 16 L16 0 L32 16" },
	{ 0x2713, "M0 28 L16 6 L44 60" },
};

struct point {
	float x, y;
	bool up;		/* move here without drawing */
};

#define MAXPOINTS 400

struct glyph {
	struct glyph *next;
	uint32_t ch;
	short size, style;
	short left, top, w, h;	/* top is above the baseline */
	short advance;
	uint8_t *mask;
};

static struct glyph *cache[1024];

static const char *
glyph_pen(uint32_t ch, int style)
{
	size_t i;

	if (style & TEXT_MONO)
		for (i = 0; i < sizeof(mono_letters) / sizeof(*mono_letters);
		    i++)
			if ((unsigned char)mono_letters[i].ch == ch)
				return mono_letters[i].pen;
	if (ch >= 32 && ch < 127)
		return letters[ch - 32];
	for (i = 0; i < sizeof(others) / sizeof(*others); i++)
		if (others[i].ch == ch)
			return others[i].pen;
	return "M0 0 L0 70 L34 70 L34 0 L0 0";	/* a box: not in the font */
}

static int
pen_points(const char *pen, struct point *out)
{
	float v[6], x = 0, y = 0;
	int n = 0, i, k, need;
	char cmd = 'M', *end;

	while (*pen != '\0') {
		if (*pen == ' ') {
			pen++;
			continue;
		}
		if (*pen >= 'A' && *pen <= 'Z')
			cmd = *pen++;
		need = cmd == 'C' || cmd == 'O' ? 6 : cmd == 'Q' ? 4 : 2;
		for (i = 0; i < need; i++) {
			v[i] = strtof(pen, &end);
			pen = end;
		}
		k = need == 2 ? 1 : cmd == 'O' ? 40 : 14;
		for (i = 1; i <= k && n < MAXPOINTS - 1; i++) {
			float t = (float)i / k, u = 1 - t;
			struct point p = { v[0], v[1], cmd == 'M' };

			if (cmd == 'Q') {
				p.x = u * u * x + 2 * u * t * v[0] + t * t *
				    v[2];
				p.y = u * u * y + 2 * u * t * v[1] + t * t *
				    v[3];
			} else if (cmd == 'C') {
				p.x = u * u * u * x + 3 * u * u * t * v[0] +
				    3 * u * t * t * v[2] + t * t * t * v[4];
				p.y = u * u * u * y + 3 * u * u * t * v[1] +
				    3 * u * t * t * v[3] + t * t * t * v[5];
			} else if (cmd == 'O') {
				float a;

				if (i == 1) {
					a = v[4] * (float)M_PI / 180;
					out[n++] = (struct point){
					    v[0] + v[2] * cosf(a),
					    v[1] + v[3] * sinf(a), true };
				}
				a = (v[4] + (v[5] - v[4]) * t) * (float)M_PI /
				    180;
				p.x = v[0] + v[2] * cosf(a);
				p.y = v[1] + v[3] * sinf(a);
			}
			out[n++] = p;
		}
		x = out[n - 1].x;
		y = out[n - 1].y;
	}
	return n;
}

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

static struct glyph *
glyph_get(uint32_t ch, int size, int style)
{
	unsigned slot = (ch * 131 + size * 17 + style * 7) % 1024;
	struct point p[MAXPOINTS];
	float scale = size / 100.0f, width, minx = 1e9f, maxx = -1e9f, x0, x1;
	float y0 = 1e9f, y1 = -1e9f, half;
	struct glyph *g;
	int n, i, x, y;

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

	width = size * (style & TEXT_BOLD ? 0.135f : 0.088f);
	if (width < 1.1f)
		width = 1.1f;
	half = width / 2;
	n = pen_points(glyph_pen(ch, style), p);
	for (i = 0; i < n; i++) {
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
		float side = size * (style & TEXT_BOLD ? 0.115f : 0.095f);

		x0 = floorf(side) + 0.5f;
		x1 = x0 + roundf((maxx - minx) * scale);
		g->advance = (int)roundf(x1 + side);
		if (ch >= '0' && ch <= '9') {
			int all = (int)roundf(size * 0.62f);
			int shift = (all - g->advance) / 2;

			x0 += shift;
			x1 += shift;
			g->advance = all;
		}
	}
	for (i = 0; i < n; i++) {
		p[i].x = maxx > minx ? x0 + (p[i].x - minx) * (x1 - x0) /
		    (maxx - minx) : x0;
		p[i].y = fit_height(p[i].y, scale);
		y0 = fminf(y0, p[i].y);
		y1 = fmaxf(y1, p[i].y);
	}
	g->left = (int)floorf(x0 - half - 1);
	g->w = (int)ceilf(x1 + half + 1) - g->left;
	g->top = (int)ceilf(y1 + half + 1);
	g->h = g->top - (int)floorf(y0 - half - 1);
	g->mask = calloc(g->w, g->h);
	if (g->mask == NULL)
		abort();
	for (y = 0; y < g->h; y++) {
		for (x = 0; x < g->w; x++) {
			float px = g->left + x + 0.5f, py = g->top - y - 0.5f;
			float best = 1e9f, c;

			for (i = 0; i < n; i++) {
				float ax, ay, dx, dy, len, t;

				if (p[i].up)
					continue;
				ax = p[i - 1].x;
				ay = p[i - 1].y;
				dx = p[i].x - ax;
				dy = p[i].y - ay;
				len = dx * dx + dy * dy;
				t = len > 0 ? ((px - ax) * dx + (py - ay) *
				    dy) / len : 0;
				t = t < 0 ? 0 : t > 1 ? 1 : t;
				dx = px - ax - t * dx;
				dy = py - ay - t * dy;
				best = fminf(best, dx * dx + dy * dy);
			}
			c = half + 0.5f - sqrtf(best);
			g->mask[y * g->w + x] = c <= 0 ? 0 : c >= 1 ? 255 :
			    (uint8_t)(c * 255);
		}
	}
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
