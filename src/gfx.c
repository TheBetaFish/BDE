/* SPDX-License-Identifier: 0BSD */
#include <math.h>
#include <stdlib.h>
#include <string.h>
#ifndef GFX_ALONE
#include <pthread.h>
#include <signal.h>
#include <unistd.h>
#endif

#include "gfx.h"

/* ---- Work for all of the processor's cores ----
 *
 * Big things are drawn in bands of rows. Threads that are started once wait
 * for them, and whoever has something to draw does its part, too. A band never
 * needs what's drawn in another one, so the picture is the same no matter how
 * many threads there are, and in which order they come. */

struct work {
	struct surface *to, *from, *other;
	struct rect r;			/* what is drawn */
	struct rect c;			/* the part of it that's seen */
	struct rect hole;
	int x, y;			/* where the source's corner goes */
	unsigned a;
	int edge;
	float tr, br, blur;
	const float *across;
	uint32_t top, bottom;
	uint64_t *sums;
	bool *changed;
	void (*rows)(void *, int, int);
	void *arg;
};

typedef void (*band_fn)(const struct work *, int from, int to);

#ifdef GFX_ALONE
static void
spread(band_fn fn, const struct work *w, int from, int to, int64_t cost)
{
	(void)cost;
	fn(w, from, to);
}
#else
enum { MOST_THREADS = 8, WORTH_IT = 50000 };

static struct {
	pthread_once_t once;
	pthread_mutex_t user;		/* held by whoever has work done */
	pthread_mutex_t lock;		/* for everything below */
	pthread_cond_t begin, end;
	int threads;			/* with the one that asks */
	band_fn fn;
	const struct work *work;
	int next, to, step;		/* rows that nobody has taken yet */
	int busy;			/* threads that are drawing */
} pool = { .once = PTHREAD_ONCE_INIT, .user = PTHREAD_MUTEX_INITIALIZER,
	.lock = PTHREAD_MUTEX_INITIALIZER, .begin = PTHREAD_COND_INITIALIZER,
	.end = PTHREAD_COND_INITIALIZER };

/* Draw bands for as long as there are any. The lock is held outside of fn. */
static void
bands_draw(void)
{
	while (pool.next < pool.to) {
		band_fn fn = pool.fn;
		const struct work *w = pool.work;
		int from = pool.next, to = from + pool.step;

		to = to > pool.to ? pool.to : to;
		pool.next = to;
		pool.busy++;
		pthread_mutex_unlock(&pool.lock);
		fn(w, from, to);
		pthread_mutex_lock(&pool.lock);
		pool.busy--;
	}
}

static void *
worker(void *arg)
{
	(void)arg;
	pthread_mutex_lock(&pool.lock);
	for (;;) {
		bands_draw();
		if (pool.busy == 0)
			pthread_cond_signal(&pool.end);
		pthread_cond_wait(&pool.begin, &pool.lock);
	}
	return NULL;
}

/* One for each core, or as many as BDE_THREADS says. */
static void
pool_start(void)
{
	const char *wish = getenv("BDE_THREADS");
	long n = wish != NULL ? atol(wish) : sysconf(_SC_NPROCESSORS_ONLN);
	pthread_attr_t attr;
	sigset_t all, before;
	pthread_t thread;

	n = n < 1 ? 1 : n > MOST_THREADS ? MOST_THREADS : n;
	pool.threads = 1;
	if (n == 1 || pthread_attr_init(&attr) != 0)
		return;
	pthread_attr_setdetachstate(&attr, PTHREAD_CREATE_DETACHED);
	/* Signals are for the others. */
	sigfillset(&all);
	pthread_sigmask(SIG_SETMASK, &all, &before);
	while (pool.threads < n && pthread_create(&thread, &attr, worker,
	    NULL) == 0)
		pool.threads++;
	pthread_sigmask(SIG_SETMASK, &before, NULL);
	pthread_attr_destroy(&attr);
}

/* Have fn draw these rows. The cost is about how many pixels it is; it's not
 * worth waking anyone for a few. */
static void
spread(band_fn fn, const struct work *w, int from, int to, int64_t cost)
{
	int bands;

	if (from >= to)
		return;
	if (cost >= WORTH_IT)
		pthread_once(&pool.once, pool_start);
	/* Another thread may be using them, such as the one that draws the
	 * background. Then it's done without them. */
	if (cost < WORTH_IT || pool.threads < 2 ||
	    pthread_mutex_trylock(&pool.user) != 0) {
		fn(w, from, to);
		return;
	}
	/* More bands than threads, because some are done sooner. */
	bands = cost / (WORTH_IT / 4) < pool.threads * 3 ? (int)(cost /
	    (WORTH_IT / 4)) : pool.threads * 3;
	pthread_mutex_lock(&pool.lock);
	pool.fn = fn;
	pool.work = w;
	pool.next = from;
	pool.to = to;
	pool.step = (to - from + bands - 1) / bands;
	pthread_cond_broadcast(&pool.begin);
	bands_draw();
	while (pool.busy > 0)
		pthread_cond_wait(&pool.end, &pool.lock);
	pthread_mutex_unlock(&pool.lock);
	pthread_mutex_unlock(&pool.user);
}

static void
other_rows(const struct work *w, int from, int to)
{
	w->rows(w->arg, from, to);
}

void
rows_spread(void (*rows)(void *, int, int), void *arg, int from, int to,
    int64_t cost)
{
	struct work w = { .rows = rows, .arg = arg };

	spread(other_rows, &w, from, to, cost);
}
#endif

const struct painter *painter;

static int64_t
area(struct rect r)
{
	return (int64_t)r.w * r.h;
}

/* ---- Pictures ---- */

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
	v.clip = rect_and(r, s->clip);
	v.clip.x -= r.x;
	v.clip.y -= r.y;
	v.owned = v.far = false;
	v.sums = NULL;
	v.card = NULL;
	return v;
}

void
surface_touched(struct surface *s, struct rect r)
{
	if (s->card != NULL && !s->far)
		painter->touched(s, r);
}

struct rect
surface_clip(struct surface *s, struct rect r)
{
	struct rect before = s->clip;

	s->clip = rect_and(before, r);
	return before;
}

void
surface_free(struct surface *s)
{
	if (s == NULL)
		return;
	if (s->card != NULL)
		painter->forget(s->card);
	if (s->owned)
		free(s->px);
	free(s->sums);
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

void
surface_erase(struct surface *s, struct rect r)
{
	int y;

	r = rect_and(r, s->clip);
	for (y = r.y; y < r.y + r.h; y++)
		memset(s->px + (size_t)y * s->stride + r.x, 0, r.w *
		    sizeof(*s->px));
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

void
region_add(struct region *g, struct rect r)
{
	int i;

	if (rect_empty(r))
		return;
	for (i = 0; i < g->n; i++) {
		struct rect both = rect_or(g->r[i], r);

		if (rect_contains(g->r[i], r))
			return;
		/* One for both, unless that's a lot more than the two. */
		if (area(both) <= area(g->r[i]) + area(r) + REGION_SLACK) {
			r = both;
			g->r[i] = g->r[--g->n];
			i = -1;
		}
	}
	if (g->n == REGION_MOST) {
		for (i = 0; i < g->n; i++)
			r = rect_or(r, g->r[i]);
		g->n = 0;
	}
	g->r[g->n++] = r;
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

static void
gradient_rows(const struct work *w, int from, int to)
{
	int x, y, x0 = w->c.x, x1 = w->c.x + w->c.w;

	for (y = from; y < to; y++) {
		uint32_t p = premultiply(mix(w->top, w->bottom, y - w->r.y,
		    w->r.h - 1));
		uint32_t *row = w->to->px + (size_t)y * w->to->stride;

		if (p >> 24 == 255)
			for (x = x0; x < x1; x++)
				row[x] = p;
		else
			for (x = x0; x < x1; x++)
				row[x] = over(row[x], p);
	}
}

void
gradient(struct surface *s, struct rect r, uint32_t top, uint32_t bottom)
{
	struct work w = { .to = s, .r = r, .c = rect_and(r, s->clip),
	    .top = top, .bottom = bottom };

	if (s->far) {
		painter->round(s, r, 0, 0, 0, top, bottom);
		return;
	}
	spread(gradient_rows, &w, w.c.y, w.c.y + w.c.h, area(w.c) / 2);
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

static void
round_rows(const struct work *w, int from, int to)
{
	struct rect r = w->r;
	int x, y, edge = w->edge;

	for (y = from; y < to; y++) {
		uint32_t color = mix(w->top, w->bottom, y - r.y, r.h - 1);
		uint32_t p = premultiply(color);
		uint32_t *row = w->to->px + (size_t)y * w->to->stride;
		bool corner = y - r.y < edge || r.y + r.h - 1 - y < edge;

		for (x = w->c.x; x < w->c.x + w->c.w; x++) {
			if (corner && (x - r.x < edge ||
			    r.x + r.w - 1 - x < edge))
				blend_pixel(&row[x], color, coverage(
				    round_distance(r, w->tr, w->br, x, y)));
			else
				row[x] = over(row[x], p);
		}
	}
}

void
round_fill(struct surface *s, struct rect r, float tr, float br, uint32_t top,
    uint32_t bottom)
{
	struct work w = { .to = s, .r = r, .c = rect_and(r, s->clip),
	    .top = top, .bottom = bottom, .tr = tr, .br = br,
	    .edge = (int)ceilf(tr > br ? tr : br) + 1 };

	if (s->far) {
		painter->round(s, r, tr, br, 0, top, bottom);
		return;
	}
	spread(round_rows, &w, w.c.y, w.c.y + w.c.h, area(w.c));
}

void
round_line(struct surface *s, struct rect r, float tr, float br, float width,
    uint32_t color)
{
	struct rect c = rect_and(r, s->clip);
	int x, y, edge = (int)ceilf((tr > br ? tr : br) + width) + 1;

	if (s->far) {
		painter->round(s, r, tr, br, width, color, color);
		return;
	}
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

static void
shadow_rows(const struct work *w, int from, int to)
{
	struct rect r = w->r, c = w->c, hole = w->hole;
	int x, y;

	for (y = from; y < to; y++) {
		float p = y + 0.5f;
		float down = 255 * 0.5f * (erff((p - r.y) / w->blur) -
		    erff((p - r.y - r.h) / w->blur));
		uint32_t *row = w->to->px + (size_t)y * w->to->stride;

		for (x = 0; x < c.w; x++) {
			if (rect_has(hole, c.x + x, y)) {
				x = hole.x + hole.w - 1 - c.x;
				continue;
			}
			blend_pixel(&row[c.x + x], w->top,
			    (unsigned)(w->across[x] * down + 0.5f));
		}
	}
}

void
shadow(struct surface *s, struct rect r, float blur, uint32_t color,
    struct rect hole)
{
	int m = (int)ceilf(blur * 2.5f), x;
	struct rect all = { r.x - m, r.y - m, r.w + 2 * m, r.h + 2 * m };
	struct work w = { .to = s, .r = r, .c = rect_and(all, s->clip),
	    .hole = hole, .blur = blur, .top = color };
	float *across;

	if (rect_empty(w.c) || rect_contains(hole, w.c))
		return;
	if (s->far) {
		painter->shadow(s, r, blur, color, all, hole);
		return;
	}
	/* A blurred rectangle is one blurred edge times the other. */
	across = malloc(sizeof(*across) * w.c.w);
	if (across == NULL)
		return;
	for (x = 0; x < w.c.w; x++) {
		float p = w.c.x + x + 0.5f;

		across[x] = 0.5f * (erff((p - r.x) / blur) -
		    erff((p - r.x - r.w) / blur));
	}
	w.across = across;
	spread(shadow_rows, &w, w.c.y, w.c.y + w.c.h, (area(w.c) -
	    area(rect_and(hole, w.c))) * 3);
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

static void
steel_rows(const struct work *w, int from, int to)
{
	int x, y, streaks = w->edge;

	for (y = from; y < to; y++) {
		uint32_t *row = w->to->px + (size_t)y * w->to->stride;
		int line_tone = (int)(hash(y - w->r.y + 77) % (2 * streaks +
		    1)) - streaks;

		for (x = w->c.x; x < w->c.x + w->c.w; x++) {
			/* Long streaks, faded into each other. */
			unsigned at = x - w->r.x + hash(y * 31u) % 64;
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
steel(struct surface *s, struct rect r, uint32_t top, uint32_t bottom,
    int streaks)
{
	struct work w = { .to = s, .r = r, .c = rect_and(r, s->clip),
	    .edge = streaks };

	gradient(s, r, top, bottom);
	spread(steel_rows, &w, w.c.y, w.c.y + w.c.h, area(w.c) * 4);
}

static void
lip_draw(struct surface *s, struct rect r, float radius, uint32_t lip)
{
	int in = (int)radius;

	fill(s, (struct rect){ r.x + in, r.y + r.h, r.w - 2 * in, 1 }, lip);
}

void
raised(struct surface *s, struct rect r, float radius, uint32_t top,
    uint32_t bottom, uint32_t edge, uint32_t lip, bool down)
{
	int in = (int)radius < 1 ? 1 : (int)radius, half = r.h / 2;
	float inner = radius > 1 ? radius - 1 : 0;

	if (down) {
		round_fill(s, r, radius, radius, mix(bottom, edge, 30, 100),
		    mix(bottom, top, 30, 100));
		sunken(s, r, radius, edge, lip, 0x50);
		return;
	}
	round_fill(s, r, radius, radius, top, bottom);
	/* The lower half begins darker, so the upper one shines. */
	round_fill(s, (struct rect){ r.x + 1, r.y + half, r.w - 2, r.h - half -
	    1 }, 0, inner, 0x1c000000, 0x04000000);
	fill(s, (struct rect){ r.x + in, r.y + 1, r.w - 2 * in, 1 },
	    0x90ffffff);
	fill(s, (struct rect){ r.x + in, r.y + r.h - 2, r.w - 2 * in, 1 },
	    0x20000000);
	round_line(s, r, radius, radius, 1, edge);
	lip_draw(s, r, radius, lip);
}

void
sunken(struct surface *s, struct rect r, float radius, uint32_t edge,
    uint32_t lip, int shade)
{
	int in = (int)radius < 1 ? 1 : (int)radius, i;

	for (i = 0; i < 4; i++, shade = shade * 45 / 100) {
		fill(s, (struct rect){ r.x + in, r.y + 1 + i, r.w - 2 * in,
		    1 }, (uint32_t)shade << 24);
		if (i < 2)
			fill(s, (struct rect){ r.x + 1 + i, r.y + in, 1, r.h -
			    2 * in }, (uint32_t)(shade / 2) << 24);
	}
	round_line(s, r, radius, radius, 1, edge);
	lip_draw(s, r, radius, lip);
}

void
pane(struct surface *s, struct rect r, float radius, uint32_t top,
    uint32_t bottom, uint32_t lip)
{
	float inner = radius > 1 ? radius - 1 : 0;

	round_fill(s, r, radius, radius, top, bottom);
	round_fill(s, (struct rect){ r.x + 1, r.y + 1, r.w - 2, r.h * 45 /
	    100 }, inner, 0, 0x38ffffff, 0x10ffffff);
	sunken(s, r, radius, mix(top, 0xff000000, 60, 100), lip, 0x40);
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

/* Four channels with 16 bits for each, so that one multiplication does all. */
static inline uint64_t
wide(uint32_t p)
{
	return (p | (uint64_t)p << 24) & 0x00ff00ff00ff00ff;
}

static inline uint32_t
narrow(uint64_t w)
{
	return (uint32_t)(w | w >> 24);
}

/* t of 0 is a, 256 is b. */
static inline uint64_t
wide_between(uint64_t a, uint64_t b, unsigned t)
{
	return (a * (256 - t) + b * t) >> 8 & 0x00ff00ff00ff00ff;
}

/* All four channels times a/256. */
static inline uint32_t
fade(uint32_t p, unsigned a)
{
	return ((p & 0x00ff00ff) * a >> 8 & 0x00ff00ff) |
	    ((p >> 8 & 0x00ff00ff) * a & 0xff00ff00);
}

static void
blit_rows(const struct work *w, int from, int to)
{
	int i, y;

	for (y = from; y < to; y++) {
		uint32_t *d = w->to->px + (size_t)y * w->to->stride + w->c.x;
		const uint32_t *p = w->from->px + (size_t)(y - w->y) *
		    w->from->stride + w->c.x - w->x;

		if (w->a >= 256)
			for (i = 0; i < w->c.w; i++)
				d[i] = over(d[i], p[i]);
		else
			for (i = 0; i < w->c.w; i++)
				d[i] = over(d[i], fade(p[i], w->a));
	}
}

static void
copy_rows(const struct work *w, int from, int to)
{
	int y;

	for (y = from; y < to; y++)
		memcpy(w->to->px + (size_t)y * w->to->stride + w->c.x,
		    w->from->px + (size_t)(y - w->y) * w->from->stride +
		    w->c.x - w->x, sizeof(uint32_t) * w->c.w);
}

/* What there is of "from", with its corner at x, y */
static struct work
blit_work(struct surface *dst, struct surface *src, struct rect from, int x,
    int y, unsigned a)
{
	struct rect r = rect_and(from, (struct rect){ 0, 0, src->w, src->h });

	return (struct work){ .to = dst, .from = src, .a = a, .x = x - from.x,
	    .y = y - from.y, .c = rect_and((struct rect){ x + r.x - from.x,
	    y + r.y - from.y, r.w, r.h }, dst->clip) };
}

/* Has it been done on the graphics card, or can't it be done here? */
static bool
far_away(const struct work *w, bool opaque)
{
	struct surface *f = w->from;

	if (w->to->far)
		painter->picture(w->to, f, (struct rect){ w->x, w->y, f->w,
		    f->h }, w->c, w->a, opaque);
	return w->to->far || f->far;
}

void
blit(struct surface *dst, struct surface *src, struct rect from, int x, int y)
{
	struct work w = blit_work(dst, src, from, x, y, 256);

	if (!far_away(&w, false))
		spread(blit_rows, &w, w.c.y, w.c.y + w.c.h, area(w.c));
}

void
blit_opaque(struct surface *dst, struct surface *src, struct rect from, int x,
    int y)
{
	struct work w = blit_work(dst, src, from, x, y, 256);

	if (!far_away(&w, true))
		spread(copy_rows, &w, w.c.y, w.c.y + w.c.h, area(w.c) / 3);
}

void
blit_alpha(struct surface *dst, struct surface *src, int x, int y, int alpha)
{
	struct work w = blit_work(dst, src, (struct rect){ 0, 0, src->w,
	    src->h }, x, y, alpha + (alpha >> 7));

	if (!far_away(&w, false))
		spread(blit_rows, &w, w.c.y, w.c.y + w.c.h, area(w.c));
}

static void
stretch_rows(const struct work *w, int from, int to)
{
	struct surface *src = w->from;
	/* Positions in the source have 16 bits after the point. */
	int64_t sx = ((int64_t)src->w << 16) / w->r.w;
	int64_t sy = ((int64_t)src->h << 16) / w->r.h;
	int x, y;

	for (y = from; y < to; y++) {
		int64_t fy = (y - w->r.y) * sy + sy / 2 - 32768;
		int64_t fx = (w->c.x - w->r.x) * sx + sx / 2 - 32768;
		int y0 = (int)(fy >> 16), y1 = y0 + 1, last = -9;
		unsigned ty = fy >> 8 & 255;
		uint32_t *d = w->to->px + (size_t)y * w->to->stride;
		const uint32_t *p, *q;
		uint64_t left = 0, right = 0;

		y0 = y0 < 0 ? 0 : y0;
		y1 = y1 >= src->h ? src->h - 1 : y1;
		p = src->px + (size_t)y0 * src->stride;
		q = src->px + (size_t)y1 * src->stride;
		for (x = w->c.x; x < w->c.x + w->c.w; x++, fx += sx) {
			int x0 = (int)(fx >> 16), x1 = x0 + 1;
			uint32_t c;

			/* Often it's still between the same two columns, or
			 * between the next two. */
			if (x0 != last) {
				int a = x0 < 0 ? 0 : x0;

				x1 = x1 >= src->w ? src->w - 1 : x1;
				left = x0 == last + 1 ? right : wide_between(
				    wide(p[a]), wide(q[a]), ty);
				right = wide_between(wide(p[x1]), wide(q[x1]),
				    ty);
				last = x0;
			}
			c = narrow(wide_between(left, right, fx >> 8 & 255));
			d[x] = over(d[x], w->a >= 256 ? c : fade(c, w->a));
		}
	}
}

void
blit_stretched(struct surface *dst, struct surface *src, struct rect to,
    int alpha)
{
	struct work w = { .to = dst, .from = src, .r = to, .c = rect_and(to,
	    dst->clip), .a = alpha + (alpha >> 7) };

	if (to.w == src->w && to.h == src->h)
		blit_alpha(dst, src, to.x, to.y, alpha);
	else if (!rect_empty(to) && dst->far)
		painter->picture(dst, src, to, w.c, w.a, false);
	else if (!rect_empty(to) && !src->far)
		spread(stretch_rows, &w, w.c.y, w.c.y + w.c.h, area(w.c) * 3);
}

static void
between_rows(const struct work *w, int from, int to)
{
	int x, y;

	for (y = from; y < to; y++) {
		uint32_t *d = w->to->px + (size_t)y * w->to->stride;
		const uint32_t *p = w->from->px + (size_t)y * w->from->stride;
		const uint32_t *q = w->other->px + (size_t)y *
		    w->other->stride;

		for (x = w->c.x; x < w->c.x + w->c.w; x++)
			d[x] = narrow(wide_between(wide(p[x]), wide(q[x]),
			    w->a)) | 0xff000000;
	}
}

void
blit_between(struct surface *dst, struct surface *a, struct surface *b,
    struct rect r, int t)
{
	struct work w = { .to = dst, .from = a, .other = b, .a = t,
	    .c = rect_and(r, dst->clip) };

	spread(between_rows, &w, w.c.y, w.c.y + w.c.h, area(w.c));
}

/* ---- What has changed ----
 *
 * A picture is often drawn again when little of it is any different. It's
 * divided into tiles, and there's a number for each that depends on all of its
 * pixels: when that's the same as before, then so is the tile. (Two different
 * tiles in a row would have the same number once in 2^64 times or so.) */

enum { TILE_W = 64, TILE_H = 16 };

static uint64_t
tile_sum(const struct surface *s, int x, int y)
{
	static const uint64_t odd = 0x9e3779b97f4a7c15;
	uint64_t h[4] = { 1, 2, 3, 4 }, v[4];
	int w = s->w - x < TILE_W ? s->w - x : TILE_W, i, k, end = y + TILE_H;

	for (end = end > s->h ? s->h : end; y < end; y++) {
		const uint32_t *p = s->px + (size_t)y * s->stride + x;

		for (i = 0; i < w; i += 8) {
			if (w - i >= 8)
				memcpy(v, p + i, sizeof(v));
			else {
				memset(v, 0, sizeof(v));
				memcpy(v, p + i, (w - i) * sizeof(*p));
			}
			for (k = 0; k < 4; k++) {
				h[k] = (h[k] ^ v[k]) * odd;
				h[k] ^= h[k] >> 29;
			}
		}
	}
	for (i = 1; i < 4; i++) {
		h[0] = (h[0] ^ h[i]) * odd;
		h[0] ^= h[0] >> 29;
	}
	return h[0];
}

/* The rows are rows of tiles here. */
static void
tile_rows(const struct work *w, int from, int to)
{
	int across = (w->to->w + TILE_W - 1) / TILE_W, x, y;

	for (y = from; y < to; y++)
		for (x = w->c.x; x < w->c.x + w->c.w; x++) {
			uint64_t sum = tile_sum(w->to, x * TILE_W, y * TILE_H);
			size_t i = (size_t)y * across + x;

			w->changed[i] = sum != w->sums[i];
			w->sums[i] = sum;
		}
}

void
surface_changes(struct surface *s, struct rect r, struct region *g)
{
	int across = (s->w + TILE_W - 1) / TILE_W;
	int down = (s->h + TILE_H - 1) / TILE_H, x, y, x0;
	struct rect all = { 0, 0, s->w, s->h };
	size_t n = (size_t)across * down;
	struct work w = { .to = s };
	bool first = s->sums == NULL;

	r = rect_and(r, all);
	if (rect_empty(r))
		return;
	if (first) {
		/* The marks are kept behind the numbers. */
		s->sums = calloc(n, sizeof(*s->sums) + sizeof(bool));
		region_add(g, all);
		if (s->sums == NULL)
			return;
		r = all;
	}
	w.sums = s->sums;
	w.changed = (bool *)(s->sums + n);
	w.c.x = r.x / TILE_W;
	w.c.y = r.y / TILE_H;
	w.c.w = (r.x + r.w - 1) / TILE_W + 1 - w.c.x;
	w.c.h = (r.y + r.h - 1) / TILE_H + 1 - w.c.y;
	spread(tile_rows, &w, w.c.y, w.c.y + w.c.h, area(w.c) * TILE_W *
	    TILE_H / 2);
	if (first)
		return;
	for (y = w.c.y; y < w.c.y + w.c.h; y++) {
		const bool *row = w.changed + (size_t)y * across;

		for (x = w.c.x; x < w.c.x + w.c.w; x++) {
			if (!row[x])
				continue;
			for (x0 = x; x < w.c.x + w.c.w && row[x]; x++)
				;
			region_add(g, rect_and(r, (struct rect){ x0 * TILE_W,
			    y * TILE_H, (x - x0) * TILE_W, TILE_H }));
		}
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

static void
scale_rows(const struct work *w, int from, int to)
{
	const struct surface *src = w->from;
	struct surface *out = w->to;
	int x, y, i, j, c;

	for (y = from; y < to; y++) {
		/* The average of the area that each pixel covers. */
		float y0 = (float)y * src->h / out->h;
		float y1 = (float)(y + 1) * src->h / out->h;

		for (x = 0; x < out->w; x++) {
			float x0 = (float)x * src->w / out->w;
			float x1 = (float)(x + 1) * src->w / out->w;
			float sum[4] = { 0 }, all = 0;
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
					all += a;
				}
			}
			for (c = 0; c < 4 && all > 0; c++)
				p |= (uint32_t)(sum[c] / all + 0.5f) <<
				    (8 * c);
			out->px[(size_t)y * out->stride + x] = p;
		}
	}
}

struct surface *
surface_scaled(struct surface *src, int w, int h)
{
	struct surface *out = surface_new(w, h);
	struct work work = { .to = out, .from = src };

	if (out != NULL)
		spread(scale_rows, &work, 0, out->h, (int64_t)src->w * src->h *
		    2);
	return out;
}
