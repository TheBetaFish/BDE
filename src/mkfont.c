/* SPDX-License-Identifier: 0BSD */
/*
 * Writes the typeface as TrueType files, for every other program. It runs while
 * the desktop is built, on the computer that builds it.
 *
 *	mkfont sans|mono plain|bold file.ttf
 *
 * The letters are strokes that lie over each other, but a font file has
 * outlines. So this walks along the edge of what the strokes cover, and then
 * describes the edge with as few lines and curves as it can.
 *
 * Numbers in font files have their highest byte first. The format is in the
 * OpenType specification.
 */
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "gfx.h"
#include "letters.h"

enum {
	EM = 2048,		/* units in the text size */
	STEP = 8,		/* how far apart the edge is looked for */
	MOST_GLYPHS = 2000,
	MOST_EDGE = 20000,
	ASCENT = 1950, DESCENT = 520,	/* one line of text */
};
/* A hundredth of the text size of letters.c. Its letters are big for their
 * size, compared to other fonts. */
static const float UNIT = 18.7f;
static const float CLOSE = 0.6f;	/* how exact outlines are */

static bool bold, mono;

static void
die(const char *why, const char *what)
{
	fprintf(stderr, "mkfont: %s%s\n", why, what);
	exit(1);
}

static void *
need(void *p)
{
	if (p == NULL)
		die("not enough memory", "");
	return p;
}

/* Bytes that get longer */
struct bytes {
	uint8_t *p;
	size_t n, room;
};

static void
put(struct bytes *b, int bytes, uint32_t v)
{
	if (b->n + 4 > b->room) {
		b->room = b->room * 2 + 256;
		b->p = need(realloc(b->p, b->room));
	}
	while (bytes-- > 0)
		b->p[b->n++] = v >> bytes * 8;
}

#define PUT16(b, ...) do {						\
	const int v_[] = { __VA_ARGS__ };				\
	for (size_t i_ = 0; i_ < sizeof(v_) / sizeof(*v_); i_++)	\
		put(b, 2, v_[i_]);					\
} while (0)

static void
put_all(struct bytes *b, const struct bytes *more)
{
	size_t i;

	for (i = 0; i < more->n; i++)
		put(b, 1, more->p[i]);
}

/* A point of an outline. The normal points out of the letter. */
struct edge {
	float x, y, nx, ny;
	bool corner;
};

struct glyph {
	struct bytes data;
	int advance, x0, y0, x1, y1, points, contours;
};

static struct glyph glyphs[MOST_GLYPHS];
static int nglyphs;
static uint16_t glyph_of[0x10000];	/* 0 is the box for unknown ones */

/* How far a place is outside of all the pieces. Inside it's less than 0. */
static float
outside(const struct piece *p, int n, float x, float y, float *nx, float *ny)
{
	float best = 1e9f;
	int i, k;

	for (i = 0; i < n; i++) {
		float d = -1e9f;
		int at = 0;

		for (k = 0; k < p[i].n && d < best; k++) {
			float s = p[i].a[k] * x + p[i].b[k] * y - p[i].c[k];

			if (s > d) {
				d = s;
				at = k;
			}
		}
		if (d < best) {
			best = d;
			if (nx != NULL) {
				*nx = p[i].a[at];
				*ny = p[i].b[at];
			}
		}
	}
	return best;
}

/* Where the edge is between a place inside and one outside */
static struct edge
crossing(const struct piece *p, int n, float x0, float y0, float x1, float y1)
{
	struct edge e = { .corner = false };
	static struct piece close[LETTER_MOST];
	int i, k, m = 0;

	/* Only pieces that reach here matter. */
	for (i = 0; i < n; i++) {
		for (k = 0; k < p[i].n; k++)
			if (p[i].a[k] * x0 + p[i].b[k] * y0 - p[i].c[k] >
			    2 * STEP)
				break;
		if (k == p[i].n)
			close[m++] = p[i];
	}
	p = close;
	n = m;
	for (i = 0; i < 14; i++) {
		float x = (x0 + x1) / 2, y = (y0 + y1) / 2;

		if (outside(p, n, x, y, NULL, NULL) < 0)
			x0 = x, y0 = y;
		else
			x1 = x, y1 = y;
	}
	e.x = x1;
	e.y = y1;
	outside(p, n, x1, y1, &e.nx, &e.ny);
	return e;
}

/* Where the edge turns between two points, the corner is where the two straight
 * parts of it would meet. */
static int
add_corners(const struct edge *in, int n, struct edge *out)
{
	int i, m = 0;

	for (i = 0; i < n; i++) {
		struct edge a = in[i], b = in[(i + 1) % n];
		float turn = a.nx * b.ny - a.ny * b.nx;
		float same = a.nx * b.nx + a.ny * b.ny;

		out[m++] = a;
		if (same > 0.96f || fabsf(turn) < 0.02f)
			continue;
		{
			float c = a.nx * a.x + a.ny * a.y;
			float d = b.nx * b.x + b.ny * b.y;
			struct edge e = { (c * b.ny - d * a.ny) / turn,
			    (a.nx * d - b.nx * c) / turn, 0, 0, true };

			if (hypotf(e.x - a.x, e.y - a.y) < 4 * STEP &&
			    hypotf(e.x - b.x, e.y - b.y) < 4 * STEP)
				out[m++] = e;
		}
	}
	return m;
}

static float
off_line(struct edge p, struct edge a, struct edge b)
{
	float dx = b.x - a.x, dy = b.y - a.y, len = dx * dx + dy * dy;
	float t = len > 0 ? ((p.x - a.x) * dx + (p.y - a.y) * dy) / len : 0;

	t = t < 0 ? 0 : t > 1 ? 1 : t;
	return hypotf(p.x - a.x - t * dx, p.y - a.y - t * dy);
}

/* A curve from a to b that has the edge's direction at both. */
static bool
bend(const struct edge *e, int n, int from, int to, struct edge *middle)
{
	struct edge a = e[from], b = e[to % n], at[17];
	float turn, c, d;
	int i, k;

	/* A corner has no direction, but the points next to it do. */
	if (a.corner)
		a.nx = e[(from + 1) % n].nx, a.ny = e[(from + 1) % n].ny;
	if (b.corner)
		b.nx = e[(to - 1) % n].nx, b.ny = e[(to - 1) % n].ny;
	turn = a.nx * b.ny - a.ny * b.nx;
	if (fabsf(turn) < 0.02f || a.nx * b.nx + a.ny * b.ny < 0.1f)
		return false;
	c = a.nx * a.x + a.ny * a.y;
	d = b.nx * b.x + b.ny * b.y;
	middle->x = (c * b.ny - d * a.ny) / turn;
	middle->y = (a.nx * d - b.nx * c) / turn;
	/* It has to be between them. */
	if ((middle->x - a.x) * (b.x - a.x) + (middle->y - a.y) *
	    (b.y - a.y) < 0 || (middle->x - b.x) * (a.x - b.x) +
	    (middle->y - b.y) * (a.y - b.y) < 0)
		return false;
	for (i = 0; i <= 16; i++) {
		float t = i / 16.0f, u = 1 - t;

		at[i].x = u * u * a.x + 2 * u * t * middle->x + t * t * b.x;
		at[i].y = u * u * a.y + 2 * u * t * middle->y + t * t * b.y;
	}
	for (k = from + 1; k < to; k++) {
		float best = 1e9f;

		for (i = 0; i < 16; i++)
			best = fminf(best, off_line(e[k % n], at[i],
			    at[i + 1]));
		if (best > CLOSE)
			return false;
	}
	return true;
}

static bool
straight(const struct edge *e, int n, int from, int to)
{
	int k;

	for (k = from + 1; k < to; k++)
		if (off_line(e[k % n], e[from], e[to % n]) > CLOSE / 2)
			return false;
	return true;
}

struct outline {
	int x[4000], y[4000];
	bool on[4000];
	int n, ends[100], contours;
};

static void
add_point(struct outline *o, int first, float x, float y, bool on)
{
	int ix = (int)roundf(x), iy = (int)roundf(y);

	if (o->n == 4000)
		die("a letter has too many points", "");
	if (o->n > first && on && o->on[o->n - 1] && o->x[o->n - 1] == ix &&
	    o->y[o->n - 1] == iy)
		return;
	o->x[o->n] = ix;
	o->y[o->n] = iy;
	o->on[o->n++] = on;
}

/* Turn a closed edge into lines and curves. */
static void
add_contour(struct outline *o, const struct edge *raw, int nraw)
{
	static struct edge e[2 * MOST_EDGE], mid[2 * MOST_EDGE];
	float area = 0;
	int n, i, k, start = 0, first = o->n;

	n = add_corners(raw, nraw, mid);
	for (i = 0; i < n; i++)
		area += mid[i].x * mid[(i + 1) % n].y - mid[(i + 1) % n].x *
		    mid[i].y;
	if (fabsf(area) < 2 * 250)	/* a hole that's nearly closed */
		return;
	/* Start at a corner, or else at the lowest point. */
	for (i = 0; i < n; i++)
		if (mid[i].corner > mid[start].corner || (mid[i].corner ==
		    mid[start].corner && mid[i].y < mid[start].y))
			start = i;
	for (i = 0; i < n; i++)
		e[i] = mid[(start + i) % n];
	add_point(o, first, e[0].x, e[0].y, true);
	for (i = 0; i < n; i = k) {
		struct edge c, middle = { 0 };
		bool curved = false;
		int to, miss = 0;

		k = i + 1;
		for (to = i + 1; to <= n && miss < 6; to++) {
			if (straight(e, n, i, to)) {
				k = to;
				curved = false;
				miss = 0;
			} else if (bend(e, n, i, to, &c)) {
				k = to;
				curved = true;
				middle = c;
				miss = 0;
			} else
				miss++;
			/* Not over corners, nor past the top, bottom or sides
			 * of a curve, where hinting looks for points. */
			if (e[to % n].corner)
				break;
			if (to > i + 1 && to < n && !e[to - 1].corner &&
			    k == to && (e[to].nx * e[to - 1].nx < -1e-6f ||
			    e[to].ny * e[to - 1].ny < -1e-6f))
				break;
		}
		if (curved)
			add_point(o, first, middle.x, middle.y, false);
		if (k < n)
			add_point(o, first, e[k].x, e[k].y, true);
	}
	while (o->n > first + 1 && o->on[o->n - 1] && o->x[o->n - 1] ==
	    o->x[first] && o->y[o->n - 1] == o->y[first])
		o->n--;
	if (o->n < first + 3) {
		o->n = first;
		return;
	}
	if (o->contours == 100)
		die("a letter has too many outlines", "");
	o->ends[o->contours++] = o->n - 1;
}

/* Walk along all edges, on a grid. The letter is always on the right. */
static void
trace(struct outline *o, const struct piece *p, int n, int x0, int y0, int x1,
    int y1)
{
	static struct edge walk[MOST_EDGE];
	int w = (x1 - x0) / STEP + 3, h = (y1 - y0) / STEP + 3, x, y, d, i, k;
	bool *in = need(calloc((size_t)w * h, sizeof(*in)));
	bool *seen = need(calloc((size_t)w * h, sizeof(*seen)));
	/* A shift, so that no edge is right on the grid */
	float ox = x0 - STEP + 0.37f, oy = y0 - STEP + 0.41f;

	/* On each line, a piece covers what's between two of its sides. */
	for (i = 0; i < n; i++)
		for (y = 0; y < h; y++) {
			float from = 0, to = w - 1;

			for (k = 0; k < p[i].n; k++) {
				float a = p[i].a[k];
				float room = p[i].c[k] - p[i].b[k] * (oy + y *
				    STEP);

				if (fabsf(a) < 1e-5f)
					to = room > 0 ? to : -1;
				else if (a > 0)
					to = fminf(to, (room / a - ox) / STEP);
				else
					from = fmaxf(from, (room / a - ox) /
					    STEP);
			}
			for (x = (int)ceilf(from); x <= to; x++)
				in[y * w + x] = true;
		}
#define IN(x, y) ((x) >= 0 && (y) >= 0 && (x) < w && (y) < h &&		\
	in[(y) * w + (x)])
	/* Each outline crosses the line up from a place inside to one outside
	 * somewhere, which is where the walk around it starts. */
	for (y = 0; y < h; y++)
		for (x = 0; x < w; x++) {
			static const int dx[] = { 0, 1, 0, -1 };
			static const int dy[] = { 1, 0, -1, 0 };
			int cx = x, cy = y, len = 0;

			if (!IN(x, y) || IN(x, y + 1) || seen[y * w + x])
				continue;
			/* Inside at (cx, cy), outside in direction d. Turning
			 * right finds the next such pair. */
			d = 0;
			do {
				int r = (d + 1) % 4;

				if (d == 0)
					seen[cy * w + cx] = true;
				if (len == MOST_EDGE)
					die("a letter's edge is too long", "");
				walk[len++] = crossing(p, n, ox + cx * STEP,
				    oy + cy * STEP, ox + (cx + dx[d]) * STEP,
				    oy + (cy + dy[d]) * STEP);
				if (!IN(cx + dx[r], cy + dy[r]))
					d = r;
				else if (!IN(cx + dx[r] + dx[d], cy + dy[r] +
				    dy[d])) {
					cx += dx[r];
					cy += dy[r];
				} else {
					cx += dx[r] + dx[d];
					cy += dy[r] + dy[d];
					d = (d + 3) % 4;
				}
			} while (cx != x || cy != y || d != 0);
			add_contour(o, walk, len);
		}
#undef IN
	free(in);
	free(seen);
}

static void
glyph_data(struct glyph *g, const struct outline *o)
{
	int i, x = 0, y = 0;

	if (o->n == 0)
		return;
	g->x0 = g->x1 = o->x[0];
	g->y0 = g->y1 = o->y[0];
	for (i = 0; i < o->n; i++) {
		g->x0 = o->x[i] < g->x0 ? o->x[i] : g->x0;
		g->x1 = o->x[i] > g->x1 ? o->x[i] : g->x1;
		g->y0 = o->y[i] < g->y0 ? o->y[i] : g->y0;
		g->y1 = o->y[i] > g->y1 ? o->y[i] : g->y1;
	}
	g->points = o->n;
	g->contours = o->contours;
	PUT16(&g->data, o->contours, g->x0, g->y0, g->x1, g->y1);
	for (i = 0; i < o->contours; i++)
		put(&g->data, 2, o->ends[i]);
	put(&g->data, 2, 0);		/* no instructions */
	/* Each point is a step from the last one: 1 byte if it's short, and
	 * none if it's 0. */
	for (i = 0; i < o->n; i++) {
		int dx = o->x[i] - x, dy = o->y[i] - y, kind = o->on[i];

		if (dx == 0)
			kind |= 0x10;
		else if (abs(dx) < 256)
			kind |= 0x02 | (dx > 0) << 4;
		if (dy == 0)
			kind |= 0x20;
		else if (abs(dy) < 256)
			kind |= 0x04 | (dy > 0) << 5;
		put(&g->data, 1, kind);
		x = o->x[i];
		y = o->y[i];
	}
	for (i = x = 0; i < o->n; x = o->x[i++]) {
		int dx = o->x[i] - x;

		if (dx != 0)
			put(&g->data, abs(dx) < 256 ? 1 : 2, abs(dx) < 256 ?
			    abs(dx) : dx);
	}
	for (i = y = 0; i < o->n; y = o->y[i++]) {
		int dy = o->y[i] - y;

		if (dy != 0)
			put(&g->data, abs(dy) < 256 ? 1 : 2, abs(dy) < 256 ?
			    abs(dy) : dy);
	}
	while (g->data.n % 4 != 0)
		put(&g->data, 1, 0);
}

/* The strokes' middle is moved so that the letters of every weight stand on the
 * line, and are equally high. */
static float
height(float y, float half)
{
	const float thin = PEN_PLAIN * PEN_HEIGHT / 2;
	const float at[] = { 0, XHEIGHT, CAPS };
	const float to[] = { half, XHEIGHT + 2 * thin - half,
	    CAPS + 2 * thin - half };
	int i = y < XHEIGHT ? 0 : 1;

	if (y <= 0)
		return y + half;
	if (y >= CAPS)
		return y - CAPS + to[2];
	return to[i] + (y - at[i]) * (to[i + 1] - to[i]) / (at[i + 1] - at[i]);
}

/* Make a glyph of a letter, and say which one it is. */
static int
make_glyph(uint32_t ch)
{
	static struct point p[LETTER_MOST];
	static struct piece pieces[LETTER_MOST];
	static struct outline o;
	float width = bold ? PEN_BOLD : PEN_PLAIN, thick = width * PEN_HEIGHT;
	float accent = bold ? width * PEN_ACCENT : width;
	float x0 = 1e9f, x1 = -1e9f, y0 = 1e9f, y1 = -1e9f, left, right, shift;
	float squeeze = 1, advance, middle;
	struct glyph *g = &glyphs[nglyphs];
	int n, body, i;

	if (nglyphs == MOST_GLYPHS)
		die("too many letters", "");
	memset(g, 0, sizeof(*g));
	o.n = o.contours = 0;
	n = letter_points(ch, mono, LETTER_FINEST, p, &body);
	if (n == 0) {
		g->advance = (int)roundf((mono ? 58 : 28) * UNIT);
		return nglyphs++;
	}
	for (i = 0; i < body; i++) {
		x0 = fminf(x0, p[i].x);
		x1 = fmaxf(x1, p[i].x);
	}
	letter_sides(p, body, &left, &right);
	left += bold ? 2 : 0;
	right += bold ? 2 : 0;
	advance = left + x1 - x0 + right;
	if (mono) {
		advance = 58;
		if (x1 - x0 > advance - width - 2)
			squeeze = (advance - width - 2) / (x1 - x0);
		left = (advance - (x1 - x0) * squeeze) / 2;
	} else if (ch >= '0' && ch <= '9') {
		left += (62 - advance) / 2;
		advance = 62;
	}
	middle = (x0 + x1) / 2;
	shift = left + (x1 - x0) * squeeze / 2;
	x0 = 1e9f;
	x1 = -1e9f;
	for (i = 0; i < n; i++) {
		/* The accent keeps its own width. */
		p[i].x = shift + (p[i].x - middle) * (i < body ? squeeze : 1);
		x0 = fminf(x0, p[i].x);
		x1 = fmaxf(x1, p[i].x);
	}
	/* A wide accent on a narrow letter needs more room. */
	if (!mono && ch != 0x10f && x0 < width / 2 + 1) {
		float more = width / 2 + 1 - x0;

		for (i = 0; i < n; i++)
			p[i].x += more;
		x1 += more;
		advance += 2 * more;
	}
	for (i = 0; i < n; i++) {
		p[i].x *= UNIT;
		p[i].y = height(p[i].y, thick / 2) * UNIT;
		y0 = fminf(y0, p[i].y);
		y1 = fmaxf(y1, p[i].y);
	}
	i = letter_pieces(p, body, width * UNIT, thick * UNIT, pieces);
	n = i + letter_pieces(p + body, n - body, accent * UNIT, accent *
	    PEN_HEIGHT * UNIT, pieces + i);
	/* Corners go further than half a stroke, but not than a whole one. */
	i = (int)(width * UNIT);
	trace(&o, pieces, n, (int)(x0 - width * UNIT / 2) - i, (int)y0 - i,
	    (int)(x1 * UNIT) + i, (int)y1 + i);
	glyph_data(g, &o);
	g->advance = (int)roundf(advance * UNIT);
	/* Greek and Cyrillic have some of the same letters. */
	for (i = 1; i < nglyphs; i++)
		if (glyphs[i].advance == g->advance && glyphs[i].data.n ==
		    g->data.n && g->data.n > 0 && memcmp(glyphs[i].data.p,
		    g->data.p, g->data.n) == 0) {
			free(g->data.p);
			return i;
		}
	return nglyphs++;
}

/* Which glyph each character has. Runs of characters whose glyphs also follow
 * each other take one entry. */
static void
table_cmap(struct bytes *b)
{
	static int from[MOST_GLYPHS * 2], to[MOST_GLYPHS * 2];
	int n = 0, c, i, power = 1, log = 0;

	for (c = 0; c < 0xffff; c++) {
		if (glyph_of[c] == 0)
			continue;
		if (n > 0 && to[n - 1] == c - 1 && glyph_of[c] == glyph_of[c -
		    1] + 1)
			to[n - 1] = c;
		else
			from[n] = to[n] = c, n++;
	}
	from[n] = to[n] = 0xffff;	/* the last one is always this */
	n++;
	while (power * 2 <= n)
		power *= 2, log++;
	PUT16(b, 0, 2, 0, 3, 0, 20, 3, 1, 0, 20);
	PUT16(b, 4, 16 + 8 * n, 0, 2 * n, 2 * power, log, 2 * (n - power));
	for (i = 0; i < n; i++)
		put(b, 2, to[i]);
	put(b, 2, 0);
	for (i = 0; i < n; i++)
		put(b, 2, from[i]);
	for (i = 0; i < n; i++)
		put(b, 2, i == n - 1 ? 1 : glyph_of[from[i]] - from[i]);
	for (i = 0; i < n; i++)
		put(b, 2, 0);
}

static void
table_name(struct bytes *b)
{
	const char *family = mono ? "Bryair Mono" : "Bryair Sans";
	const char *style = bold ? "Bold" : "Regular";
	char full[60], script[60];
	const struct {
		int id;
		const char *text;
	} names[] = {
		{ 0, "By the bryairBSD project. No rights reserved." },
		{ 1, family }, { 2, style }, { 3, full }, { 4, full },
		{ 5, "Version 0.01" }, { 6, script },
		{ 11, "https://bryairbsd.org/" },
		{ 13, "0BSD: Permission to use, copy, modify, and/or "
		    "distribute this software for any purpose with or without "
		    "fee is hereby granted." },
		{ 14, "https://spdx.org/licenses/0BSD.html" },
	};
	int n = sizeof(names) / sizeof(*names), i, at = 0;
	const char *c;

	snprintf(full, sizeof(full), "%s%s", family, bold ? " Bold" : "");
	snprintf(script, sizeof(script), "Bryair%s-%s", mono ? "Mono" : "Sans",
	    style);
	PUT16(b, 0, n, 6 + 12 * n);
	for (i = 0; i < n; i++) {
		int len = 2 * (int)strlen(names[i].text);

		PUT16(b, 3, 1, 0x409, names[i].id, len, at);
		at += len;
	}
	for (i = 0; i < n; i++)
		for (c = names[i].text; *c != '\0'; c++)
			put(b, 2, *c);
}

static void
table_os2(struct bytes *b, int top, int bottom)
{
	/* Which bit stands for which characters */
	static const struct {
		int from, to, bit, page;
	} ranges[] = {
		{ 0x20, 0x7e, 0, 0 }, { 0xa0, 0xff, 1, 0 },
		{ 0x100, 0x17f, 2, 1 }, { 0x180, 0x24f, 3, -1 },
		{ 0x370, 0x3ff, 7, 3 }, { 0x400, 0x4ff, 9, 2 },
		{ 0x1e00, 0x1eff, 29, -1 }, { 0x2000, 0x206f, 31, -1 },
		{ 0x20a0, 0x20cf, 33, -1 }, { 0x2190, 0x21ff, 37, -1 },
		{ 0x2200, 0x22ff, 38, -1 }, { 0x2700, 0x27bf, 47, -1 },
	};
	uint32_t has[4] = { 0 }, pages = 0;
	int first = 0, last = 0, c, average = 0, used = 0;
	size_t i;

	for (c = 0x20; c < 0xffff; c++) {
		if (glyph_of[c] == 0)
			continue;
		first = first == 0 ? c : first;
		last = c;
		for (i = 0; i < sizeof(ranges) / sizeof(*ranges); i++)
			if (c >= ranges[i].from && c <= ranges[i].to) {
				has[ranges[i].bit / 32] |= 1u << ranges[i].bit %
				    32;
				if (ranges[i].page >= 0)
					pages |= 1u << ranges[i].page;
			}
	}
	for (c = 0; c < nglyphs; c++)
		if (glyphs[c].advance > 0) {
			average += glyphs[c].advance;
			used++;
		}
	PUT16(b, 4, average / used, bold ? 700 : 400, 5, 0);
	PUT16(b, 1331, 1434, 0, 287, 1331, 1434, 0, 983);	/* small ones */
	PUT16(b, (int)(6 * UNIT), (int)(28 * UNIT));		/* struck out */
	put(b, 2, 0);
	/* A sans serif, its weight, and whether all are equally wide */
	put(b, 4, 0x020b0000 | (bold ? 8 : 6) << 8 | (mono ? 9 : 0));
	put(b, 4, 0);
	put(b, 2, 0);
	for (i = 0; i < 4; i++)
		put(b, 4, has[i]);
	put(b, 4, 'B' << 24 | 'R' << 16 | 'Y' << 8 | 'A');
	/* Bold or regular, and that the heights here are the ones to use */
	PUT16(b, 0x80 | (bold ? 0x20 : 0x40), first, last, ASCENT, -DESCENT, 0,
	    top > ASCENT ? top : ASCENT, -bottom > DESCENT ? -bottom : DESCENT);
	put(b, 4, pages);
	put(b, 4, 0);
	PUT16(b, (int)((XHEIGHT + 7.7f) * UNIT), (int)((CAPS + 7.7f) * UNIT), 0,
	    ' ', 1);
}

static uint32_t
sum(const uint8_t *p, size_t n)
{
	uint32_t total = 0;
	size_t i;

	for (i = 0; i < n; i++)
		total += (uint32_t)p[i] << (3 - i % 4) * 8;
	return total;
}

static void
write_font(const char *path)
{
	enum { OS2, CMAP, GASP, GLYF, HEAD, HHEA, HMTX, LOCA, MAXP, NAME, POST,
		TABLES };
	static const char tags[] = "OS/2cmapgaspglyfheadhheahmtxlocamaxpname"
	    "post";
	struct bytes t[TABLES] = { 0 }, file = { 0 };
	int x0 = 0, y0 = 0, x1 = 0, y1 = 0, widest = 0, points = 0;
	int contours = 0, left = 9999, right = 9999, i;
	size_t at = 12 + 16 * TABLES, head_at = 0;
	uint32_t whole;
	FILE *f;

	for (i = 0; i < nglyphs; i++) {
		const struct glyph *g = &glyphs[i];

		put(&t[LOCA], 4, t[GLYF].n);
		put_all(&t[GLYF], &g->data);
		PUT16(&t[HMTX], g->advance, g->x0);
		widest = g->advance > widest ? g->advance : widest;
		if (g->points == 0)
			continue;
		x0 = g->x0 < x0 ? g->x0 : x0;
		x1 = g->x1 > x1 ? g->x1 : x1;
		y0 = g->y0 < y0 ? g->y0 : y0;
		y1 = g->y1 > y1 ? g->y1 : y1;
		points = g->points > points ? g->points : points;
		contours = g->contours > contours ? g->contours : contours;
		left = g->x0 < left ? g->x0 : left;
		right = g->advance - g->x1 < right ? g->advance - g->x1 : right;
	}
	put(&t[LOCA], 4, t[GLYF].n);

	put(&t[HEAD], 4, 0x10000);
	put(&t[HEAD], 4, 0x10000 / 100);	/* 0.01 */
	put(&t[HEAD], 4, 0);		/* the sum of the file, below */
	put(&t[HEAD], 4, 0x5f0f3cf5);
	PUT16(&t[HEAD], 0x000b, EM);
	/* The same date every time, so that the same source makes the same
	 * file: 2026-12-30, in seconds since 1904 */
	for (i = 0; i < 2; i++) {
		put(&t[HEAD], 4, 0);
		put(&t[HEAD], 4, 3881433600u);
	}
	PUT16(&t[HEAD], x0, y0, x1, y1, bold, 6, 2, 1, 0);

	put(&t[HHEA], 4, 0x10000);
	PUT16(&t[HHEA], ASCENT, -DESCENT, 0, widest, left, right, x1, 1, 0, 0,
	    0, 0, 0, 0, 0, nglyphs);
	put(&t[MAXP], 4, 0x10000);
	PUT16(&t[MAXP], nglyphs, points, contours, 0, 0, 2, 0, 0, 0, 0, 0, 0, 0,
	    0);
	/* Smooth edges at every size */
	PUT16(&t[GASP], 1, 1, 0xffff, 0x000a);
	put(&t[POST], 4, 0x30000);
	put(&t[POST], 4, 0);
	PUT16(&t[POST], (int)(-9 * UNIT), (int)(6 * UNIT));	/* underline */
	put(&t[POST], 4, mono);
	for (i = 0; i < 4; i++)
		put(&t[POST], 4, 0);
	table_cmap(&t[CMAP]);
	table_name(&t[NAME]);
	table_os2(&t[OS2], y1, y0);

	put(&file, 4, 0x10000);
	PUT16(&file, TABLES, 128, 3, 16 * TABLES - 128);
	for (i = 0; i < TABLES; i++) {
		if (i == HEAD)
			head_at = at;
		put(&file, 4, (uint32_t)tags[4 * i] << 24 | tags[4 * i + 1] <<
		    16 | tags[4 * i + 2] << 8 | tags[4 * i + 3]);
		put(&file, 4, sum(t[i].p, t[i].n));
		put(&file, 4, at);
		put(&file, 4, t[i].n);
		at += (t[i].n + 3) / 4 * 4;
	}
	for (i = 0; i < TABLES; i++) {
		put_all(&file, &t[i]);
		while (file.n % 4 != 0)
			put(&file, 1, 0);
	}
	whole = 0xb1b0afba - sum(file.p, file.n);
	for (i = 0; i < 4; i++)
		file.p[head_at + 8 + i] = whole >> (3 - i) * 8;

	f = fopen(path, "wb");
	if (f == NULL || fwrite(file.p, 1, file.n, f) != file.n ||
	    fclose(f) != 0) {
		int e = errno;

		remove(path);
		errno = e;
		die("can't write ", path);
	}
	for (i = 0; i < TABLES; i++)
		free(t[i].p);
	free(file.p);
}

int
main(int argc, char **argv)
{
	int c;

	if (argc != 4 || (strcmp(argv[1], "sans") != 0 && strcmp(argv[1],
	    "mono") != 0) || (strcmp(argv[2], "plain") != 0 && strcmp(argv[2],
	    "bold") != 0)) {
		fprintf(stderr, "usage: mkfont sans|mono plain|bold file\n");
		return 2;
	}
	mono = argv[1][0] == 'm';
	bold = argv[2][0] == 'b';
	make_glyph(0xffff);		/* the box */
	for (c = ' '; c < 0xffff; c++)
		if (letter_known(c))
			glyph_of[c] = make_glyph(c);
	/* A space that lines don't break at */
	if (glyph_of[0xa0] == 0)
		glyph_of[0xa0] = glyph_of[' '];
	write_font(argv[3]);
	for (c = 0; c < nglyphs; c++)
		free(glyphs[c].data.p);
	return 0;
}
