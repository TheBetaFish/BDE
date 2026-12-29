/* SPDX-License-Identifier: 0BSD */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "gfx.h"

struct surface *
surface_new(int w, int h)
{
	struct surface *s;

	if (w < 1)
		w = 1;
	if (h < 1)
		h = 1;
	s = calloc(1, sizeof(*s));
	if (s == NULL)
		return NULL;
	s->px = calloc((size_t)w * h, sizeof(*s->px));
	if (s->px == NULL) {
		free(s);
		return NULL;
	}
	s->w = w;
	s->h = h;
	s->stride = w;
	s->clip = (struct rect){ 0, 0, w, h };
	s->owned = true;
	return s;
}

struct surface
surface_view(struct surface *s, struct rect r)
{
	struct surface v;

	r = rect_and(r, (struct rect){ 0, 0, s->w, s->h });
	v.w = r.w;
	v.h = r.h;
	v.stride = s->stride;
	v.px = s->px + (size_t)r.y * s->stride + r.x;
	v.clip = (struct rect){ 0, 0, r.w, r.h };
	v.owned = false;
	return v;
}

void
surface_free(struct surface *s)
{
	if (s == NULL)
		return;
	if (s->owned)
		free(s->px);
	free(s);
}

void
surface_clear(struct surface *s, uint32_t color)
{
	int x, y;

	color = premultiply(color);
	for (y = 0; y < s->h; y++)
		for (x = 0; x < s->w; x++)
			s->px[(size_t)y * s->stride + x] = color;
}

bool
rect_empty(struct rect r)
{
	return r.w <= 0 || r.h <= 0;
}

struct rect
rect_and(struct rect a, struct rect b)
{
	int x0 = a.x > b.x ? a.x : b.x, y0 = a.y > b.y ? a.y : b.y;
	int x1 = a.x + a.w < b.x + b.w ? a.x + a.w : b.x + b.w;
	int y1 = a.y + a.h < b.y + b.h ? a.y + a.h : b.y + b.h;

	if (x1 <= x0 || y1 <= y0)
		return (struct rect){ x0, y0, 0, 0 };
	return (struct rect){ x0, y0, x1 - x0, y1 - y0 };
}

struct rect
rect_or(struct rect a, struct rect b)
{
	int x0, y0, x1, y1;

	if (rect_empty(a))
		return b;
	if (rect_empty(b))
		return a;
	x0 = a.x < b.x ? a.x : b.x;
	y0 = a.y < b.y ? a.y : b.y;
	x1 = a.x + a.w > b.x + b.w ? a.x + a.w : b.x + b.w;
	y1 = a.y + a.h > b.y + b.h ? a.y + a.h : b.y + b.h;
	return (struct rect){ x0, y0, x1 - x0, y1 - y0 };
}

bool
rect_has(struct rect r, int x, int y)
{
	return x >= r.x && y >= r.y && x < r.x + r.w && y < r.y + r.h;
}

bool
rect_contains(struct rect o, struct rect i)
{
	return i.x >= o.x && i.y >= o.y && i.x + i.w <= o.x + o.w &&
	    i.y + i.h <= o.y + o.h;
}

static unsigned
div255(unsigned v)
{
	v += 128;
	return (v + (v >> 8)) >> 8;
}

uint32_t
premultiply(uint32_t c)
{
	unsigned a = c >> 24;

	if (a == 255)
		return c;
	return a << 24 | div255((c >> 16 & 255) * a) << 16 |
	    div255((c >> 8 & 255) * a) << 8 | div255((c & 255) * a);
}

uint32_t
mix(uint32_t a, uint32_t b, int t, int of)
{
	uint32_t out = 0;
	int shift;

	if (of <= 0)
		return a;
	for (shift = 0; shift < 32; shift += 8) {
		int ca = a >> shift & 255, cb = b >> shift & 255;

		out |= (uint32_t)(ca + (cb - ca) * t / of) << shift;
	}
	return out;
}

/* dst = src + dst * (1 - alpha of src), for premultiplied src */
static inline uint32_t
over(uint32_t dst, uint32_t src)
{
	unsigned inv = 255 - (src >> 24);
	uint32_t rb, ag;

	if (inv == 0)
		return src;
	if (inv == 255)
		return dst;
	rb = (dst & 0x00ff00ff) * inv + 0x00800080;
	ag = (dst >> 8 & 0x00ff00ff) * inv + 0x00800080;
	rb = (rb + (rb >> 8 & 0x00ff00ff)) >> 8 & 0x00ff00ff;
	ag = (ag + (ag >> 8 & 0x00ff00ff)) & 0xff00ff00;
	return src + (rb | ag);
}

void
blend_pixel(uint32_t *dst, uint32_t color, unsigned coverage)
{
	unsigned a = div255((color >> 24) * coverage);

	if (a != 0)
		*dst = over(*dst, premultiply((color & 0xffffff) | a << 24));
}

void
fill(struct surface *s, struct rect r, uint32_t color)
{
	gradient(s, r, color, color);
}

void
gradient(struct surface *s, struct rect r, uint32_t top, uint32_t bottom)
{
	struct rect c = rect_and(r, s->clip);
	int x, y;

	for (y = c.y; y < c.y + c.h; y++) {
		uint32_t p = premultiply(mix(top, bottom, y - r.y, r.h - 1));
		uint32_t *row = s->px + (size_t)y * s->stride;

		if (p >> 24 == 255)
			for (x = c.x; x < c.x + c.w; x++)
				row[x] = p;
		else
			for (x = c.x; x < c.x + c.w; x++)
				row[x] = over(row[x], p);
	}
}

/* How far the pixel at x, y is outside the rounded rectangle, in pixels. */
static float
round_distance(struct rect r, float top_radius, float bottom_radius, int x,
    int y)
{
	float px = x + 0.5f - r.x, py = y + 0.5f - r.y;
	float radius = py < r.h / 2.0f ? top_radius : bottom_radius;
	float dx = fabsf(px - r.w / 2.0f) - (r.w / 2.0f - radius);
	float dy = fabsf(py - r.h / 2.0f) - (r.h / 2.0f - radius);
	float ox = dx > 0 ? dx : 0, oy = dy > 0 ? dy : 0;
	float in = dx > dy ? dx : dy;

	return sqrtf(ox * ox + oy * oy) + (in < 0 ? in : 0) - radius;
}

static unsigned
coverage(float distance)
{
	float c = 0.5f - distance;

	return c <= 0 ? 0 : c >= 1 ? 255 : (unsigned)(c * 255 + 0.5f);
}

void
round_fill(struct surface *s, struct rect r, float tr, float br, uint32_t top,
    uint32_t bottom)
{
	struct rect c = rect_and(r, s->clip);
	int x, y, edge = (int)ceilf(tr > br ? tr : br) + 1;

	for (y = c.y; y < c.y + c.h; y++) {
		uint32_t color = mix(top, bottom, y - r.y, r.h - 1);
		uint32_t p = premultiply(color);
		uint32_t *row = s->px + (size_t)y * s->stride;
		bool corner = y - r.y < edge || r.y + r.h - 1 - y < edge;

		for (x = c.x; x < c.x + c.w; x++) {
			if (corner && (x - r.x < edge ||
			    r.x + r.w - 1 - x < edge))
				blend_pixel(&row[x], color, coverage(
				    round_distance(r, tr, br, x, y)));
			else
				row[x] = over(row[x], p);
		}
	}
}

void
round_line(struct surface *s, struct rect r, float tr, float br, float width,
    uint32_t color)
{
	struct rect c = rect_and(r, s->clip);
	int x, y, edge = (int)ceilf((tr > br ? tr : br) + width) + 1;

	for (y = c.y; y < c.y + c.h; y++) {
		uint32_t *row = s->px + (size_t)y * s->stride;
		bool ends = y - r.y < edge || r.y + r.h - 1 - y < edge;

		for (x = c.x; x < c.x + c.w; x++) {
			float d;

			/* Nothing is drawn in the middle. */
			if (!ends && x - r.x >= edge &&
			    r.x + r.w - 1 - x >= edge) {
				x = r.x + r.w - 1 - edge;
				continue;
			}
			d = round_distance(r, tr, br, x, y);
			blend_pixel(&row[x], color, coverage(
			    fabsf(d + width / 2) - width / 2));
		}
	}
}

void
round_cut(struct surface *s, struct rect r, float tr, float br)
{
	struct rect c = rect_and(r, s->clip);
	int x, y, i;

	for (y = c.y; y < c.y + c.h; y++) {
		uint32_t *row = s->px + (size_t)y * s->stride;

		for (x = c.x; x < c.x + c.w; x++) {
			unsigned cover = coverage(round_distance(r, tr, br, x,
			    y));
			uint32_t p = 0;

			if (cover == 255)
				continue;
			for (i = 0; i < 32; i += 8)
				p |= div255((row[x] >> i & 255) * cover) << i;
			row[x] = p;
		}
	}
}

void
polygon(struct surface *s, const struct point2 *p, int n, uint32_t color)
{
	float x0 = 1e9f, y0 = 1e9f, x1 = -1e9f, y1 = -1e9f;
	struct rect r;
	int x, y, i, j, k;

	for (i = 0; i < n; i++) {
		x0 = fminf(x0, p[i].x);
		y0 = fminf(y0, p[i].y);
		x1 = fmaxf(x1, p[i].x);
		y1 = fmaxf(y1, p[i].y);
	}
	r = (struct rect){ (int)floorf(x0), (int)floorf(y0),
	    (int)ceilf(x1 - x0) + 2, (int)ceilf(y1 - y0) + 2 };
	r = rect_and(r, s->clip);
	/* Sixteen samples for every pixel. */
	for (y = r.y; y < r.y + r.h; y++) {
		for (x = r.x; x < r.x + r.w; x++) {
			int hits = 0;

			for (k = 0; k < 16; k++) {
				float px = x + (k % 4 + 0.5f) / 4;
				float py = y + (k / 4 + 0.5f) / 4;
				bool in = false;

				for (i = 0, j = n - 1; i < n; j = i++)
					if ((p[i].y > py) != (p[j].y > py) &&
					    px < (p[j].x - p[i].x) * (py -
					    p[i].y) / (p[j].y - p[i].y) +
					    p[i].x)
						in = !in;
				hits += in;
			}
			if (hits > 0)
				blend_pixel(&s->px[(size_t)y * s->stride + x],
				    color, hits * 255 / 16);
		}
	}
}

static float
segment_distance(float px, float py, float x0, float y0, float x1, float y1)
{
	float dx = x1 - x0, dy = y1 - y0, len = dx * dx + dy * dy, t = 0;

	if (len > 0) {
		t = ((px - x0) * dx + (py - y0) * dy) / len;
		t = t < 0 ? 0 : t > 1 ? 1 : t;
	}
	dx = px - x0 - t * dx;
	dy = py - y0 - t * dy;
	return sqrtf(dx * dx + dy * dy);
}

void
line(struct surface *s, float x0, float y0, float x1, float y1, float width,
    uint32_t color)
{
	float m = width / 2 + 1;
	struct rect r = {
		(int)floorf(fminf(x0, x1) - m), (int)floorf(fminf(y0, y1) - m),
		(int)ceilf(fabsf(x1 - x0) + 2 * m) + 1,
		(int)ceilf(fabsf(y1 - y0) + 2 * m) + 1
	};
	int x, y;

	r = rect_and(r, s->clip);
	for (y = r.y; y < r.y + r.h; y++)
		for (x = r.x; x < r.x + r.w; x++)
			blend_pixel(&s->px[(size_t)y * s->stride + x], color,
			    coverage(segment_distance(x + 0.5f, y + 0.5f, x0,
			    y0, x1, y1) - width / 2));
}

void
shadow(struct surface *s, struct rect r, float blur, uint32_t color,
    struct rect hole)
{
	int m = (int)ceilf(blur * 2.5f), x, y;
	struct rect all = { r.x - m, r.y - m, r.w + 2 * m, r.h + 2 * m };
	struct rect c = rect_and(all, s->clip);
	float *across;

	if (rect_empty(c))
		return;
	/* A blurred rectangle is one blurred edge times the other. */
	across = malloc(sizeof(*across) * c.w);
	if (across == NULL)
		return;
	for (x = 0; x < c.w; x++) {
		float p = c.x + x + 0.5f;

		across[x] = 0.5f * (erff((p - r.x) / blur) -
		    erff((p - r.x - r.w) / blur));
	}
	for (y = c.y; y < c.y + c.h; y++) {
		float p = y + 0.5f;
		float down = 255 * 0.5f * (erff((p - r.y) / blur) -
		    erff((p - r.y - r.h) / blur));
		uint32_t *row = s->px + (size_t)y * s->stride;

		for (x = 0; x < c.w; x++) {
			if (rect_has(hole, c.x + x, y)) {
				x = hole.x + hole.w - 1 - c.x;
				continue;
			}
			blend_pixel(&row[c.x + x], color,
			    (unsigned)(across[x] * down + 0.5f));
		}
	}
	free(across);
}

static uint32_t
hash(uint32_t v)
{
	v ^= v >> 16;
	v *= 0x45d9f3bu;
	v ^= v >> 16;
	v *= 0x45d9f3bu;
	return v ^ v >> 16;
}

void
steel(struct surface *s, struct rect r, uint32_t top, uint32_t bottom,
    int streaks)
{
	struct rect c = rect_and(r, s->clip);
	int x, y;

	gradient(s, r, top, bottom);
	for (y = c.y; y < c.y + c.h; y++) {
		uint32_t *row = s->px + (size_t)y * s->stride;
		int line_tone = (int)(hash(y - r.y + 77) % (2 * streaks + 1)) -
		    streaks;

		for (x = c.x; x < c.x + c.w; x++) {
			/* Long streaks, faded into each other. */
			unsigned at = x - r.x + hash(y * 31u) % 64;
			int a = (int)(hash(y * 8191u + at / 64) %
			    (2 * streaks + 1)) - streaks;
			int b = (int)(hash(y * 8191u + at / 64 + 1) %
			    (2 * streaks + 1)) - streaks;
			int tone = (line_tone + a + (b - a) * (int)(at % 64) /
			    64) / 2;

			blend_pixel(&row[x], tone > 0 ? 0xffffffff : 0xff000000,
			    (tone > 0 ? tone : -tone) * 3);
		}
	}
}

void
glass_ball(struct surface *s, float cx, float cy, float radius, uint32_t dark,
    uint32_t light)
{
	struct rect r = { (int)floorf(cx - radius - 1),
	    (int)floorf(cy - radius - 1), (int)ceilf(2 * radius) + 3,
	    (int)ceilf(2 * radius) + 3 };
	int x, y;

	r = rect_and(r, s->clip);
	for (y = r.y; y < r.y + r.h; y++) {
		for (x = r.x; x < r.x + r.w; x++) {
			float dx = (x + 0.5f - cx) / radius;
			float dy = (y + 0.5f - cy) / radius;
			float d = sqrtf(dx * dx + dy * dy), hx, hy, shine;
			uint32_t *p = &s->px[(size_t)y * s->stride + x];
			unsigned cover = coverage((d - 1) * radius);
			uint32_t color;

			if (cover == 0)
				continue;
			color = mix(dark, light, (int)((dy + 1) * 127), 255);
			/* Darker at the rim, lit from above. */
			if (d > 0.75f)
				color = mix(color, 0xff000000 |
				    (dark & 0xffffff),
				    (int)((d - 0.75f) * 700), 255);
			blend_pixel(p, color, cover);
			hx = dx / 0.72f;
			hy = (dy + 0.48f) / 0.42f;
			shine = 1 - sqrtf(hx * hx + hy * hy);
			if (shine > 0)
				blend_pixel(p, 0xffffffff, (unsigned)(fminf(
				    shine * radius * 0.42f, 1) *
				    (150 - 90 * (dy + 1))));
		}
	}
}

void
blit(struct surface *dst, struct surface *src, struct rect from, int x, int y)
{
	struct rect r = rect_and(from, (struct rect){ 0, 0, src->w, src->h });
	struct rect to;
	int i, j;

	x += r.x - from.x;
	y += r.y - from.y;
	to = rect_and((struct rect){ x, y, r.w, r.h }, dst->clip);
	for (j = 0; j < to.h; j++) {
		uint32_t *d = dst->px + (size_t)(to.y + j) * dst->stride + to.x;
		uint32_t *p = src->px + (size_t)(r.y + to.y - y + j) *
		    src->stride + r.x + to.x - x;

		for (i = 0; i < to.w; i++)
			d[i] = over(d[i], p[i]);
	}
}

void
blit_opaque(struct surface *dst, struct surface *src, struct rect from, int x,
    int y)
{
	struct rect r = rect_and(from, (struct rect){ 0, 0, src->w, src->h });
	struct rect to;
	int j;

	x += r.x - from.x;
	y += r.y - from.y;
	to = rect_and((struct rect){ x, y, r.w, r.h }, dst->clip);
	for (j = 0; j < to.h; j++)
		memcpy(dst->px + (size_t)(to.y + j) * dst->stride + to.x,
		    src->px + (size_t)(r.y + to.y - y + j) * src->stride + r.x +
		    to.x - x, sizeof(uint32_t) * to.w);
}

/* All four channels times a/256. */
static inline uint32_t
fade(uint32_t p, unsigned a)
{
	return ((p & 0x00ff00ff) * a >> 8 & 0x00ff00ff) |
	    ((p >> 8 & 0x00ff00ff) * a & 0xff00ff00);
}

void
blit_alpha(struct surface *dst, struct surface *src, int x, int y, int alpha)
{
	struct rect to = rect_and((struct rect){ x, y, src->w, src->h },
	    dst->clip);
	unsigned a = alpha + (alpha >> 7);
	int i, j;

	if (alpha >= 255) {
		blit(dst, src, (struct rect){ 0, 0, src->w, src->h }, x, y);
		return;
	}
	for (j = to.y; j < to.y + to.h; j++) {
		uint32_t *d = dst->px + (size_t)j * dst->stride + to.x;
		uint32_t *p = src->px + (size_t)(j - y) * src->stride + to.x -
		    x;

		for (i = 0; i < to.w; i++)
			d[i] = over(d[i], fade(p[i], a));
	}
}

static inline uint32_t
between(uint32_t a, uint32_t b, unsigned t)
{
	return fade(a, 256 - t) + fade(b, t);
}

void
blit_stretched(struct surface *dst, struct surface *src, struct rect to,
    int alpha)
{
	struct rect r = rect_and(to, dst->clip);
	unsigned a = alpha + (alpha >> 7);
	int64_t sx, sy;
	int x, y;

	if (to.w == src->w && to.h == src->h) {
		blit_alpha(dst, src, to.x, to.y, alpha);
		return;
	}
	if (rect_empty(to))
		return;
	/* Positions in the source have 16 bits after the point. */
	sx = ((int64_t)src->w << 16) / to.w;
	sy = ((int64_t)src->h << 16) / to.h;
	for (y = r.y; y < r.y + r.h; y++) {
		int64_t fy = (y - to.y) * sy + sy / 2 - 32768;
		int64_t fx = (r.x - to.x) * sx + sx / 2 - 32768;
		int y0 = (int)(fy >> 16), y1 = y0 + 1;
		unsigned ty = fy >> 8 & 255;
		uint32_t *d = dst->px + (size_t)y * dst->stride;
		const uint32_t *p, *q;

		y0 = y0 < 0 ? 0 : y0;
		y1 = y1 >= src->h ? src->h - 1 : y1;
		p = src->px + (size_t)y0 * src->stride;
		q = src->px + (size_t)y1 * src->stride;
		for (x = r.x; x < r.x + r.w; x++, fx += sx) {
			int x0 = (int)(fx >> 16), x1 = x0 + 1;
			unsigned tx = fx >> 8 & 255;
			uint32_t c;

			x0 = x0 < 0 ? 0 : x0;
			x1 = x1 >= src->w ? src->w - 1 : x1;
			c = between(between(p[x0], p[x1], tx),
			    between(q[x0], q[x1], tx), ty);
			d[x] = over(d[x], a >= 256 ? c : fade(c, a));
		}
	}
}

void
blit_between(struct surface *dst, struct surface *a, struct surface *b,
    struct rect r, int t)
{
	int x, y;

	r = rect_and(r, dst->clip);
	for (y = r.y; y < r.y + r.h; y++) {
		uint32_t *d = dst->px + (size_t)y * dst->stride;
		uint32_t *p = a->px + (size_t)y * a->stride;
		uint32_t *q = b->px + (size_t)y * b->stride;

		for (x = r.x; x < r.x + r.w; x++)
			d[x] = between(p[x], q[x], t) | 0xff000000;
	}
}

/* Average each pixel with its neighbors in a line of n, step apart. */
static void
blur_line(uint32_t *px, int n, int step, int radius, uint32_t *copy)
{
	int sum[4] = { 0 }, i, c, size = 2 * radius + 1;

	for (i = 0; i < n; i++)
		copy[i] = px[(size_t)i * step];
	for (i = -radius; i <= radius; i++)
		for (c = 0; c < 4; c++)
			sum[c] += copy[i < 0 ? 0 : i >= n ? n - 1 : i] >>
			    (8 * c) & 255;
	for (i = 0; i < n; i++) {
		uint32_t out = 0;
		uint32_t old = copy[i - radius < 0 ? 0 : i - radius];
		uint32_t new = copy[i + radius + 1 >= n ? n - 1 :
		    i + radius + 1];

		for (c = 0; c < 4; c++) {
			out |= (uint32_t)(sum[c] / size) << (8 * c);
			sum[c] += (int)(new >> (8 * c) & 255) -
			    (int)(old >> (8 * c) & 255);
		}
		px[(size_t)i * step] = out;
	}
}

void
blur(struct surface *s, int radius)
{
	uint32_t *copy = malloc(sizeof(*copy) * (s->w > s->h ? s->w : s->h));
	int i, pass;

	if (copy == NULL)
		return;
	for (pass = 0; pass < 3; pass++) {
		for (i = 0; i < s->h; i++)
			blur_line(s->px + (size_t)i * s->stride, s->w, 1,
			    radius, copy);
		for (i = 0; i < s->w; i++)
			blur_line(s->px + i, s->h, s->stride, radius, copy);
	}
	free(copy);
}

struct surface *
surface_scaled(struct surface *src, int w, int h)
{
	struct surface *out = surface_new(w, h);
	int x, y, i, j, c;

	if (out == NULL)
		return NULL;
	for (y = 0; y < out->h; y++) {
		/* The average of the area that each pixel covers. */
		float y0 = (float)y * src->h / out->h;
		float y1 = (float)(y + 1) * src->h / out->h;

		for (x = 0; x < out->w; x++) {
			float x0 = (float)x * src->w / out->w;
			float x1 = (float)(x + 1) * src->w / out->w;
			float sum[4] = { 0 }, area = 0;
			uint32_t p = 0;

			for (j = (int)y0; j < src->h && j < y1; j++) {
				float hy = fminf(y1, j + 1) - fmaxf(y0, j);

				for (i = (int)x0; i < src->w && i < x1; i++) {
					float a = hy * (fminf(x1, i + 1) -
					    fmaxf(x0, i));
					uint32_t v = src->px[(size_t)j *
					    src->stride + i];

					for (c = 0; c < 4; c++)
						sum[c] += a *
						    (v >> (8 * c) & 255);
					area += a;
				}
			}
			for (c = 0; c < 4 && area > 0; c++)
				p |= (uint32_t)(sum[c] / area + 0.5f) <<
				    (8 * c);
			out->px[(size_t)y * out->stride + x] = p;
		}
	}
	return out;
}
