/* SPDX-License-Identifier: 0BSD */
/* The planet with its ring. It can stand still, or move: then it turns under
 * its clouds, rocks and a moon go around it, and stars fall. The rocks are
 * spheres with a height for every direction, so they can be turned any way. */
#include <math.h>
#include <pthread.h>
#include <stddef.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "color.h"
#include "gpu.h"
#include "space.h"

bool space_here;

enum { ROCKS = 15, SHAPES = 4, TILES = 8, MOON = SHAPES - 1 };
enum { WAS_MOST = ROCKS + 1 };

/* A surface folded flat: the directions of an octahedron, put on a square. It
 * has a border of one, so that reading between two points works everywhere. */
struct shape {
	int n;
	float *high;
	struct bump { float x, y, z, bright; } *skin;
};

struct rock {
	int shape;
	float far, begin, speed;	/* its way around */
	float size, roll, start;	/* roll: turns in a millisecond */
	float ax, ay, az;		/* what it turns around */
};

/* Where a pixel is on the planet, and how much of the ground is seen there */
struct spot {
	uint16_t lon, lat;
	uint8_t seen, lit;
};

struct place {
	float unit;			/* what everything is measured in */
	float cx, cy, radius;		/* the planet */
	float rx, ry;			/* the middle of the ring */
};

struct space {
	int w, h, top;			/* top: where the planet begins */
	bool sunrise;
	struct place at;
	struct surface *still;		/* all that never moves */
	struct spot *spots;
	uint32_t *map;			/* ground and clouds, tw by th */
	int tw, th, shift;
	float lat0, lat1;		/* what the maps show */
	struct shape shapes[SHAPES];
	struct rock rocks[ROCKS];
	struct region left;		/* to be drawn once it's seen again */
	struct rect was[WAS_MOST];
	int64_t turned;			/* when the planet was drawn */
	int turn_each;
	bool drawn;
	struct gpu_planet *planet;	/* the same on the graphics card */
	int shape_at[SHAPES];
	struct surface *star;		/* the one that falls */
};

static struct place
place(int w, int h)
{
	struct place p = { .unit = h < w * 0.6f ? h : w * 0.6f };

	p.radius = p.unit * 2.6f;
	p.cx = w * 0.36f;
	p.cy = h * 0.70f + p.radius;
	p.rx = w * 0.52f;
	p.ry = h * 0.62f;
	return p;
}

/* Do some rows of something big in a few threads. This is not the pool that
 * draws the screen, because that one shouldn't have to wait. */
struct job {
	pthread_t thread;
	void (*fn)(struct space *, int row);
	struct space *s;
	int from, to, step;
	bool on;
};

static void *
job_run(void *arg)
{
	struct job *j = arg;
	int i;

	for (i = j->from; i < j->to; i += j->step)
		j->fn(j->s, i);
	return NULL;
}

static void
in_threads(struct space *s, void (*fn)(struct space *, int), int rows)
{
	enum { PARTS = 4 };
	struct job jobs[PARTS];
	int i, n = s->w * s->h > 100000 ? PARTS : 1;

	for (i = 0; i < n; i++)
		jobs[i] = (struct job){ .fn = fn, .s = s, .from = i, .to =
		    rows, .step = n };
	for (i = 1; i < n; i++)
		jobs[i].on = pthread_create(&jobs[i].thread, NULL, job_run,
		    &jobs[i]) == 0;
	for (i = 0; i < n; i++)
		if (!jobs[i].on)
			job_run(&jobs[i]);
	for (i = 1; i < n; i++)
		if (jobs[i].on)
			pthread_join(jobs[i].thread, NULL);
}

/* ---- Noise in space ---- */

static inline float
corner_at(int x, int y, int z)
{
	uint32_t v = (uint32_t)x * 0x8da6b343u ^ (uint32_t)y * 0xd8163841u ^
	    (uint32_t)z * 0xcb1ab31fu;

	v ^= v >> 13;
	v *= 0x5bd1e995u;
	v ^= v >> 15;
	return (v & 0xffff) / 65535.0f;
}

static float
noise_at(float x, float y, float z)
{
	float fx = floorf(x), fy = floorf(y), fz = floorf(z);
	int ix = (int)fx, iy = (int)fy, iz = (int)fz;
	float a, b, c, d;

	x -= fx;
	y -= fy;
	z -= fz;
	x = x * x * (3 - 2 * x);
	y = y * y * (3 - 2 * y);
	z = z * z * (3 - 2 * z);
#define ALONG(j, k) (corner_at(ix, iy + j, iz + k) * (1 - x) + \
    corner_at(ix + 1, iy + j, iz + k) * x)
	a = ALONG(0, 0);
	b = ALONG(1, 0);
	c = ALONG(0, 1);
	d = ALONG(1, 1);
#undef ALONG
	return (a * (1 - y) + b * y) * (1 - z) + (c * (1 - y) + d * y) * z;
}

/* Several sizes of it on top of each other, from 0 to 1 */
static float
rough(float x, float y, float z, int times)
{
	float sum = 0, all = 0, part = 0.5f;

	while (times-- > 0) {
		sum += part * noise_at(x, y, z);
		all += part;
		part *= 0.5f;
		x = x * 2.03f + 11.7f;
		y = y * 2.03f + 5.3f;
		z = z * 2.03f + 7.9f;
	}
	return sum / all;
}

/* ---- What never moves ---- */

/* How the ring is tilted, and where it begins and ends */
#define RING_COS	0.93590f
#define RING_SIN	-0.35227f
#define RING_INNER	0.86f
#define RING_OUTER	1.12f

/* The planet turns around an axis that is square to the ring. Its pole is
 * behind the horizon, so that the ground goes by from one side to the other. */
#define AXIS_X	(RING_SIN * 0.893f)
#define AXIS_Y	(-RING_COS * 0.893f)
#define AXIS_Z	-0.450f

static void
direction(const struct place *p, float x, float y, float *lat, float *lon)
{
	float dx = (x + 0.5f - p->cx) / p->radius;
	float dy = (y + 0.5f - p->cy) / p->radius;
	float dd = dx * dx + dy * dy, dz = dd < 1 ? sqrtf(1 - dd) : 0;
	/* Two directions on the equator: along the ring, and square to it */
	float along = dx * RING_COS + dy * RING_SIN;
	float up = dx * AXIS_X + dy * AXIS_Y + dz * AXIS_Z;
	float over = dy * AXIS_Z * RING_COS - dx * AXIS_Z * RING_SIN + dz *
	    (AXIS_X * RING_SIN - AXIS_Y * RING_COS);

	*lat = asinf(up < -1 ? -1 : up > 1 ? 1 : up);
	*lon = atan2f(along, over);
}

/* How bright polished steel is that's turned to this side: dark and light parts
 * of what's around it, with hard changes from one to the other. */
static float
chrome(float turn)
{
	static const float at[][2] = { { -3.15f, 150 }, { -2.80f, 172 },
	    { -2.52f, 232 }, { -2.40f, 254 }, { -2.30f, 206 }, { -2.06f, 146 },
	    { -1.80f, 104 }, { -1.52f, 158 }, { -1.36f, 206 }, { -1.20f, 243 },
	    { -1.10f, 255 }, { -1.01f, 226 }, { -0.84f, 160 }, { -0.62f, 106 },
	    { -0.36f, 150 }, { -0.10f, 214 }, { 0.10f, 170 }, { 0.40f, 132 },
	    { 0.62f, 178 }, { 0.80f, 248 }, { 0.90f, 252 }, { 1.02f, 190 },
	    { 1.30f, 116 }, { 1.70f, 170 }, { 2.20f, 222 }, { 2.70f, 160 },
	    { 3.15f, 150 } };
	size_t i;

	for (i = 1; i < sizeof(at) / sizeof(at[0]) - 1; i++)
		if (turn < at[i][0])
			break;
	return at[i - 1][1] + (at[i][1] - at[i - 1][1]) * smooth((turn -
	    at[i - 1][0]) / (at[i][0] - at[i - 1][0]));
}

/* The logo's ring: a flat, thick disc of turned steel with a hole. x and y are
 * from its middle. */
static struct color
ring(struct color under, float x, float y, float unit, bool sunrise)
{
	const float ct = RING_COS, st = RING_SIN;
	const float inner = RING_INNER, outer = RING_OUTER;
	float a = unit * 1.18f, b = unit * 0.40f, k = unit / 800;
	float u = (x * ct + y * st) / a, v = (y * ct - x * st) / b;
	float e = sqrtf(u * u + v * v), slope, in, out, tone, thick = 9 * k;
	struct color c;

	if (e < inner - 0.1f || e > outer + 0.1f)
		return under;
	/* From here to its edges in pixels, so that they're sharp everywhere */
	slope = sqrtf(u * u / (a * a) + v * v / (b * b)) / e;
	in = (e - inner) / slope;
	out = (outer - e) / slope;
	tone = chrome(atan2f(v, u));
	if (in > -0.5f && out > -0.5f) {
		float t = (e - inner) / (outer - inner), wide = in + out;
		float fine = clamp(wide / 70), n = t * 26, line = fabsf(n -
		    roundf(n)) * wide / 26;
		float lip = 3.2f * k + 0.6f;

		/* Turned on a lathe: rings in the metal, and a few grooves */
		tone *= 0.88f + 0.12f * t + fine * (0.10f * (slow_noise(t * 58,
		    3) - 0.5f) + 0.12f * (slow_noise(t * 17, 9) - 0.5f));
		if ((int)roundf(n) % 4 == 2)
			tone *= 1 - 0.24f * fine * clamp(1.3f - line / (0.6f +
			    0.4f * k));
		/* Both edges are cut at an angle, and catch the light. */
		if (out < lip + 1)
			tone = out < lip ? 150 + tone * 0.5f : tone * 0.45f;
		else if (in < lip + 1)
			tone = in < lip ? 120 + tone * 0.55f : tone * 0.5f;
		tone = tone > 255 ? 255 : tone;
		c = (struct color){ tone * 0.94f + 2, tone * 0.97f + 5, tone +
		    14 };
		if (sunrise)
			c = (struct color){ tone * 1.04f + 12, tone * 0.90f +
			    2, tone * 0.82f + 4 };
		return blend(under, c, clamp(in + 0.5f) * clamp(out + 0.5f));
	}
	/* How thick it is can be seen under the edge that's above here. */
	y -= thick;
	u = (x * ct + y * st) / a;
	v = (y * ct - x * st) / b;
	e = sqrtf(u * u + v * v);
	if (in <= -0.5f ? e < inner : e > outer)
		return under;
	slope = sqrtf(u * u / (a * a) + v * v / (b * b)) / e;
	tone = tone * 0.42f + 18;
	c = (struct color){ tone * 0.80f, tone * 0.92f + 4, tone + 20 };
	if (sunrise)
		c = (struct color){ tone * 1.05f + 18, tone * 0.80f, tone *
		    0.74f };
	return blend(under, c, clamp((in <= -0.5f ? e - inner : outer - e) /
	    slope + 0.5f));
}

/* The shadow that it throws on the planet under it */
static float
ring_shade(float x, float y, float unit)
{
	float u, v, e;

	y -= unit * 0.05f;
	u = (x * RING_COS + y * RING_SIN) / (unit * 1.18f);
	v = (y * RING_COS - x * RING_SIN) / (unit * 0.40f);
	e = sqrtf(u * u + v * v);
	return smooth((e - RING_INNER + 0.07f) / 0.14f) *
	    smooth((RING_OUTER + 0.07f - e) / 0.14f);
}

/* The logo's planet, seen from close by: its edge with the air glowing over
 * it, and the steel ring crossing the sky. */
static struct color
planet(int x, int y, int w, int h, bool sunrise, float *seen, float *lit)
{
	struct place at = place(w, h);
	float unit = at.unit, radius = at.radius, cx = at.cx, cy = at.cy;
	float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
	float d = (sqrtf(dx * dx + dy * dy) - radius) / unit;
	float edge = clamp(0.5f - d * unit), out = d > 0 ? d : 0;
	float sky = expf(-out * 3.2f), air = expf(-out * 26);
	/* The ring's nearer half goes over the planet, as in the logo. */
	float rx = x + 0.5f - at.rx, ry = y + 0.5f - at.ry;
	bool front = ry * RING_COS > rx * RING_SIN;
	struct color none = { 0 }, all = { 255, 255, 255 };
	struct color c = { 8 + 22 * sky + 70 * air, 12 + 48 * sky + 118 * air,
	    28 + 104 * sky + 110 * air };

	if (sunrise) {
		float sx = (x - w * 0.70f) / unit, sy = (y - h * 0.76f) / unit;
		float sun = sqrtf(sx * sx + sy * sy);
		float glow = expf(-sun * 2.6f), core = expf(-sun * sun * 160);

		c = (struct color){ 16 + 60 * sky + 120 * air + 190 * glow,
		    12 + 26 * sky + 80 * air + 96 * glow,
		    34 + 50 * sky + 70 * air + 26 * glow };
		c.r += 220 * core;
		c.g += 210 * core;
		c.b += 170 * core;
	}
	if (d > 0.12f) {
		float s = star(x, y);

		c.r += s;
		c.g += s;
		c.b += s;
	}
	if (!front)
		c = ring(c, rx, ry, unit, sunrise);
	if (edge > 0) {
		float in = -d, rim = expf(-in * 34), deep = clamp(in * 3.4f);
		float side = clamp(1.12f - fabsf(x - w * (sunrise ? 0.62f :
		    0.42f)) / w * 1.1f);
		struct color p = { 22 + 24 * (1 - deep) + 130 * rim,
		    74 + 66 * (1 - deep) + 80 * rim,
		    168 + 52 * (1 - deep) + 30 * rim };

		if (sunrise)
			p = (struct color){ 40 + 60 * (1 - deep) + 150 * rim,
			    26 + 30 * (1 - deep) + 100 * rim,
			    72 + 24 * (1 - deep) + 30 * rim };
		*seen = edge * smooth(in * 9);
		*lit = side;
		p.r *= side;
		p.g *= side;
		p.b *= 0.25f + 0.75f * side;
		if (front) {
			float shade = ring_shade(rx, ry, unit) * clamp(in *
			    12);

			*seen *= (ring(all, rx, ry, unit, sunrise).g -
			    ring(none, rx, ry, unit, sunrise).g) / 255;
			*lit *= 1 - 0.5f * shade;
			p.r *= 1 - 0.55f * shade;
			p.g *= 1 - 0.50f * shade;
			p.b *= 1 - 0.38f * shade;
		}
		c = blend(c, p, edge);
	}
	return front ? ring(c, rx, ry, unit, sunrise) : c;
}

static void
still_row(struct space *s, int y)
{
	float span = s->lat1 - s->lat0;
	int x, i;

	for (x = 0; x < s->w; x++) {
		float seen = 0, lit = 0, v[3];
		struct color c = planet(x, y, s->w, s->h, s->sunrise, &seen,
		    &lit);
		/* A little noise keeps soft colors from banding. */
		float dither = noise(y * 7919u + x);
		uint32_t px = 0xff;

		v[0] = c.r;
		v[1] = c.g;
		v[2] = c.b;
		for (i = 0; i < 3; i++) {
			float q = v[i] + dither;

			px = px << 8 | (uint32_t)(q < 0 ? 0 : q > 255 ? 255 :
			    q);
		}
		s->still->px[(size_t)y * s->still->stride + x] = px;
		if (y >= s->top) {
			struct spot *p = &s->spots[(size_t)(y - s->top) * s->w +
			    x];
			float lat, lon;

			p->seen = (uint8_t)(clamp(seen) * 255);
			p->lit = (uint8_t)(clamp(lit) * 255);
			if (p->seen == 0)
				continue;
			direction(&s->at, x, y, &lat, &lon);
			p->lat = (uint16_t)(clamp((lat - s->lat0) / span) *
			    65535);
			p->lon = (uint16_t)(int)((lon / (2 * (float)M_PI) + 1) *
			    65536);
		}
	}
}

struct layers {
	float r, g, b, a;
};

/* Another color on top */
static struct layers
layer(struct layers c, uint32_t color, float a)
{
	c.r = c.r * (1 - a) + (color >> 16 & 255) * a;
	c.g = c.g * (1 - a) + (color >> 8 & 255) * a;
	c.b = c.b * (1 - a) + (color & 255) * a;
	c.a = c.a * (1 - a) + a;
	return c;
}

/* The map of the ground, with the clouds over it and their shadows. It's
 * premultiplied, and thin where there's only water. */
static void
map_row(struct space *s, int row)
{
	float lat = s->lat0 + (s->lat1 - s->lat0) * row / (s->th - 1);
	float z = sinf(lat), r = cosf(lat);
	int i, fine = s->tw > 2000 ? 6 : s->tw > 1000 ? 5 : 4;

	for (i = 0; i < s->tw; i++) {
		float a = 2 * (float)M_PI * i / s->tw;
		float x = r * cosf(a), y = r * sinf(a), land, sky, bend;
		struct layers c = { 0 };

		land = rough(x * 3.1f + 40, y * 3.1f + 40, z * 3.1f + 40, fine);
		bend = rough(x * 2.6f + 9, y * 2.6f + 9, z * 2.6f + 9, 3) -
		    0.5f;
		/* Wind draws the clouds out along their way around. */
		sky = rough(x * 8 + bend * 7 + 20, y * 8 + bend * 7 + 20, z *
		    17 + bend * 9 + 20, fine);
		land = smooth((land - 0.50f) * 22) * (0.55f + 0.9f * clamp(land -
		    0.5f)) * 0.72f;
		c = layer(c, s->sunrise ? 0x6a4458 : 0x3f9fc4, land);
		/* The shadow is a little wider than the cloud. */
		c = layer(c, 0x041030, 0.26f * smooth((sky - 0.42f) * 3.8f));
		c = layer(c, s->sunrise ? 0xffc4a4 : 0xf4faff, 0.88f *
		    powf(smooth((sky - 0.46f) * 3.8f), 1.3f));
		s->map[(size_t)row * s->tw + i] = (uint32_t)(c.a * 255 + 0.5f)
		    << 24 | (uint32_t)(c.r + 0.5f) << 16 | (uint32_t)(c.g +
		    0.5f) << 8 | (uint32_t)(c.b + 0.5f);
	}
}

/* ---- Rocks ---- */

/* From a place on the square, -1 to 1, to a direction; and back */
static void
unfold(float u, float v, float *d)
{
	float z = 1 - fabsf(u) - fabsf(v), len;

	if (z < 0) {
		float x = (1 - fabsf(v)) * (u < 0 ? -1 : 1);

		v = (1 - fabsf(u)) * (v < 0 ? -1 : 1);
		u = x;
	}
	len = sqrtf(u * u + v * v + z * z);
	d[0] = u / len;
	d[1] = v / len;
	d[2] = z / len;
}

static inline void
folded(const float *d, float *u, float *v)
{
	float all = fabsf(d[0]) + fabsf(d[1]) + fabsf(d[2]);

	*u = d[0] / all;
	*v = d[1] / all;
	if (d[2] < 0) {
		float x = (1 - fabsf(*v)) * (*u < 0 ? -1 : 1);

		*v = (1 - fabsf(*u)) * (*v < 0 ? -1 : 1);
		*u = x;
	}
}

/* How far the surface is from the middle in some direction */
static float
height(int shape, const float *d)
{
	float seed = shape * 31.7f + 3, x = d[0], y = d[1], z = d[2], h;
	int i, holes = shape == MOON ? 44 : 9;

	if (shape == MOON)
		h = 0.96f + 0.03f * (rough(x * 3 + seed, y * 3 + seed, z * 3 +
		    seed, 5) - 0.5f);
	else
		/* Longer than it's wide, with dents and edges */
		h = 0.86f / sqrtf(x * x + y * y * (1.5f + 0.2f * shape) + z *
		    z * 1.25f) * (0.72f + 0.42f * rough(x * 1.7f + seed, y *
		    1.7f + seed, z * 1.7f + seed, 5)) - 0.10f * fabsf(noise_at(
		    x * 2.6f + seed, y * 2.6f, z * 2.6f) - 0.5f);
	for (i = 0; i < holes; i++) {
		uint32_t k = (uint32_t)(shape * 100 + i);
		float cz = 2 * noise(k * 13u + 5) - 1, a = 6.2832f * noise(k *
		    29u + 1), r = sqrtf(1 - cz * cz);
		float big = shape == MOON ? 0.05f + 0.24f * powf(noise(k *
		    41u + 3), 3) : 0.14f + 0.24f * noise(k * 41u + 3);
		float dx = x - r * cosf(a), dy = y - r * sinf(a), dz = z - cz;
		float t = sqrtf(dx * dx + dy * dy + dz * dz) / big;

		if (t < 1.35f)
			h += big * 0.16f * (t < 1 ? t * t * 1.35f - 1 :
			    0.35f * (1.35f - t) / 0.35f);
	}
	return h;
}

static bool
shape_make(struct shape *s, int kind, int n)
{
	int x, y, i, side = n + 2;

	s->n = n;
	s->high = malloc(sizeof(*s->high) * side * side);
	s->skin = malloc(sizeof(*s->skin) * side * side);
	if (s->high == NULL || s->skin == NULL)
		return false;
	for (y = 0; y < side; y++)
		for (x = 0; x < side; x++) {
			float u = (x - 0.5f) * 2 / n - 1, v = (y - 0.5f) * 2 /
			    n - 1, d[3], e[3], h, len = 0, out[3];
			struct bump *b = &s->skin[y * side + x];

			/* Over the edge it goes on at the other end. */
			if (fabsf(u) > 1) {
				u = (u < 0 ? -2 : 2) - u;
				v = -v;
			}
			if (fabsf(v) > 1) {
				v = (v < 0 ? -2 : 2) - v;
				u = -u;
			}
			unfold(u, v, d);
			h = height(kind, d);
			s->high[y * side + x] = h;
			for (i = 0; i < 3; i++) {
				float step = 0.02f;

				memcpy(e, d, sizeof(e));
				e[i] += step;
				len = sqrtf(e[0] * e[0] + e[1] * e[1] + e[2] *
				    e[2]);
				e[0] /= len;
				e[1] /= len;
				e[2] /= len;
				out[i] = (height(kind, e) - h) / step;
			}
			for (len = 0, i = 0; i < 3; i++) {
				out[i] = d[i] - out[i] / h;
				len += out[i] * out[i];
			}
			len = sqrtf(len);
			b->x = out[0] / len;
			b->y = out[1] / len;
			b->z = out[2] / len;
			b->bright = 0.70f + 0.6f * rough(d[0] * 7 + kind, d[1] *
			    7, d[2] * 7, 4) - (kind == MOON ? 0.5f * smooth((
			    rough(d[0] * 1.9f + 3, d[1] * 1.9f, d[2] * 1.9f,
			    3) - 0.5f) * 7) : 0.10f);
		}
	return true;
}

static inline float
high_at(const struct shape *s, const float *d)
{
	const float *p;
	float u, v;
	int x, y, side = s->n + 2;

	folded(d, &u, &v);
	u = (u + 1) * 0.5f * s->n + 0.5f;
	v = (v + 1) * 0.5f * s->n + 0.5f;
	x = (int)u;
	y = (int)v;
	u -= x;
	v -= y;
	p = &s->high[y * side + x];
	return (p[0] * (1 - u) + p[1] * u) * (1 - v) + (p[side] * (1 - u) +
	    p[side + 1] * u) * v;
}

static inline struct bump
skin_at(const struct shape *s, const float *d)
{
	const struct bump *p, *q;
	struct bump b;
	float u, v, k0, k1, k2, k3;
	int x, y, side = s->n + 2;

	folded(d, &u, &v);
	u = (u + 1) * 0.5f * s->n + 0.5f;
	v = (v + 1) * 0.5f * s->n + 0.5f;
	x = (int)u;
	y = (int)v;
	u -= x;
	v -= y;
	p = &s->skin[y * side + x];
	q = p + side;
	k0 = (1 - u) * (1 - v);
	k1 = u * (1 - v);
	k2 = (1 - u) * v;
	k3 = u * v;
	b.x = p[0].x * k0 + p[1].x * k1 + q[0].x * k2 + q[1].x * k3;
	b.y = p[0].y * k0 + p[1].y * k1 + q[0].y * k2 + q[1].y * k3;
	b.z = p[0].z * k0 + p[1].z * k1 + q[0].z * k2 + q[1].z * k3;
	b.bright = p[0].bright * k0 + p[1].bright * k1 + q[0].bright * k2 +
	    q[1].bright * k3;
	return b;
}

/* What's drawn of a rock at some moment */
struct seen {
	const struct shape *shape;
	float x, y, r;			/* in pixels */
	float m[3][3];			/* how it's turned */
	float lx, ly, lz;		/* where the light is */
	bool behind;			/* the planet can be before it */
	bool moon;
	struct rect box;
};

struct fall {				/* a star that falls */
	float x0, y0, x1, y1, light;
	struct rect box;
};

struct moment {
	struct space *s;
	struct surface *to;
	struct rect r;
	uint32_t turn;
	struct seen seen[ROCKS];
	struct fall fall;
};

static void
rocks_make(struct space *s)
{
	int i;

	for (i = 0; i < ROCKS; i++) {
		struct rock *r = &s->rocks[i];
		uint32_t k = (uint32_t)i * 97 + 11;
		float a = 6.2832f * noise(k + 5), z = 1.4f * noise(k + 6) -
		    0.7f, q = sqrtf(1 - z * z);

		r->shape = i % (SHAPES - 1);
		/* Most are inside of the ring, and a few are outside. */
		r->far = i % 4 == 3 ? 1.24f + 0.22f * noise(k + 1) : 0.40f +
		    0.36f * noise(k + 1);
		/* All over the way around, with some chance in it */
		r->begin = 6.2832f * (i * 0.382f + 0.10f * noise(k + 2));
		r->speed = 6.2832f / (1000 * (150 + 110 * r->far));
		r->size = 0.0045f + 0.022f * powf(noise(k + 3), 2.6f);
		r->start = 6.2832f * noise(k + 4);
		r->roll = 6.2832f / (1000 * (9 + 14 * noise(k + 7)));
		r->ax = q * cosf(a);
		r->ay = q * sinf(a);
		r->az = z;
	}
	s->rocks[0].shape = MOON;
	s->rocks[0].far = 0.60f;
	s->rocks[0].begin = 4.05f;
	s->rocks[0].speed = 6.2832f / 420000;
	s->rocks[0].size = 0.056f;
	s->rocks[0].roll = 6.2832f / 90000;
	/* One big one that comes close */
	s->rocks[1].far = 0.70f;
	s->rocks[1].begin = 5.45f;
	s->rocks[1].size = 0.047f;
	s->rocks[2].far = 0.52f;
	s->rocks[2].begin = 3.42f;
	s->rocks[2].size = 0.021f;
}

static void
rock_look(const struct space *s, const struct rock *r, int64_t ms,
    struct seen *o)
{
	float unit = s->at.unit, a = r->begin + (float)fmod(ms * (double)
	    r->speed, 2 * M_PI);
	float u = r->far * cosf(a) * unit * 1.18f;
	float v = r->far * sinf(a) * unit * 0.40f;
	float t = r->start + (float)fmod(ms * (double)r->roll, 2 * M_PI);
	float c = cosf(t), q = sinf(t), k = 1 - c, len, reach;
	float x = r->ax, y = r->ay, z = r->az;

	o->shape = &s->shapes[r->shape];
	o->moon = r->shape == MOON;
	o->x = s->at.rx + u * RING_COS - v * RING_SIN;
	o->y = s->at.ry + u * RING_SIN + v * RING_COS;
	o->behind = v < 0;
	/* What's nearer is bigger. */
	o->r = r->size * unit * (1 + 0.42f * sinf(a));
	o->m[0][0] = c + x * x * k;
	o->m[0][1] = x * y * k - z * q;
	o->m[0][2] = x * z * k + y * q;
	o->m[1][0] = y * x * k + z * q;
	o->m[1][1] = c + y * y * k;
	o->m[1][2] = y * z * k - x * q;
	o->m[2][0] = z * x * k - y * q;
	o->m[2][1] = z * y * k + x * q;
	o->m[2][2] = c + z * z * k;
	if (s->sunrise) {
		o->lx = s->w * 0.70f - o->x;
		o->ly = s->h * 0.76f - o->y;
		o->lz = unit * 0.10f;
	} else {
		o->lx = -0.62f;
		o->ly = -0.58f;
		o->lz = 0.52f;
	}
	len = sqrtf(o->lx * o->lx + o->ly * o->ly + o->lz * o->lz);
	o->lx /= len;
	o->ly /= len;
	o->lz /= len;
	reach = o->r * 1.12f + 2;
	o->box = rect_and((struct rect){ (int)floorf(o->x - reach),
	    (int)floorf(o->y - reach), (int)(2 * reach) + 2, (int)(2 * reach) +
	    2 }, (struct rect){ 0, 0, s->w, s->h });
	if (rect_empty(o->box))
		o->box = (struct rect){ 0 };
}

/* One row of a rock: each pixel looks for the place where it hits it. */
static void
rock_row(const struct moment *m, const struct seen *o, int y, int from, int to)
{
	const struct space *s = m->s;
	uint32_t *row = m->to->px + (size_t)y * m->to->stride;
	float dy = (y + 0.5f - o->y) / o->r;
	int x, i, k;

	for (x = from; x < to; x++) {
		float dx = (x + 0.5f - o->x) / o->r, dd = dx * dx + dy * dy;
		float p[3], d[3] = { 0, 0, 1 }, cover, sun, glow;
		float h = o->moon ? 0.96f : 0.85f;
		float n[3], g, blue;
		struct bump b;
		struct color c;

		if (dd > 1.3f)
			continue;
		for (i = o->moon ? 1 : 0; i < 3; i++) {
			float z = h * h - dd, len;

			p[0] = dx;
			p[1] = dy;
			p[2] = z > 0 ? sqrtf(z) : 0;
			len = sqrtf(dd + p[2] * p[2]) + 1e-6f;
			for (k = 0; k < 3; k++)
				d[k] = (o->m[0][k] * p[0] + o->m[1][k] * p[1] +
				    o->m[2][k] * p[2]) / len;
			h = high_at(o->shape, d);
		}
		cover = clamp((h - sqrtf(dd)) * o->r + 0.5f);
		if (cover <= 0)
			continue;
		if (o->behind) {
			float ex = x + 0.5f - s->at.cx, ey = y + 0.5f -
			    s->at.cy;

			cover *= clamp(sqrtf(ex * ex + ey * ey) -
			    s->at.radius + 0.5f);
			if (cover <= 0)
				continue;
		}
		b = skin_at(o->shape, d);
		for (k = 0; k < 3; k++)
			n[k] = o->m[k][0] * b.x + o->m[k][1] * b.y +
			    o->m[k][2] * b.z;
		sun = n[0] * o->lx + n[1] * o->ly + n[2] * o->lz;
		sun = sun > 0 ? sun * (1.16f - 0.16f * sun) : 0;
		/* From below comes what the planet throws back. */
		glow = n[1] > -0.2f ? (n[1] + 0.2f) * 0.8f : 0;
		blue = 0.05f + 0.05f * n[2];
		g = b.bright * (o->moon ? 1.08f : 0.86f);
		if (s->sunrise)
			c = (struct color){ g * (300 * sun + 60 * glow + 200 *
			    blue), g * (205 * sun + 26 * glow + 130 * blue),
			    g * (160 * sun + 44 * glow + 190 * blue) };
		else
			c = (struct color){ g * (250 * sun + 22 * glow + 120 *
			    blue), g * (246 * sun + 66 * glow + 190 * blue),
			    g * (o->moon ? 246 : 232) * sun + g * (150 * glow +
			    330 * blue) };
		blend_pixel(&row[x], 0xff000000 |
		    (uint32_t)fminf(c.r, 255) << 16 |
		    (uint32_t)fminf(c.g, 255) << 8 |
		    (uint32_t)fminf(c.b, 255), (unsigned)(cover * 255));
	}
}

/* ---- Falling stars ---- */

/* They're fast. Everything else is slow, and doesn't need so many pictures. */

enum { FALL_EACH = 11000, FALL_FOR = 1100 };

static struct fall
fall_look(const struct space *s, int64_t ms)
{
	uint32_t k = (uint32_t)(ms / FALL_EACH) * 53 + 7;
	float t = (float)(ms % FALL_EACH) / FALL_FOR, unit = s->at.unit;
	float a = 0.35f + 0.5f * noise(k + 2), x, y, len, tail;
	struct fall f = { 0 };

	/* The first one takes a while, and not every one comes. */
	if (t >= 1 || ms < FALL_EACH || noise(k) < 0.25f)
		return f;
	/* It begins in the open sky inside of the ring. */
	x = s->at.rx + unit * (0.20f + 0.42f * noise(k + 1));
	y = s->at.ry - unit * (0.26f + 0.14f * noise(k + 3));
	len = unit * 0.42f * t;
	tail = unit * 0.13f * smooth(t * 4);
	f.x0 = x - cosf(a) * len;
	f.y0 = y + sinf(a) * len;
	f.x1 = f.x0 + cosf(a) * tail;
	f.y1 = f.y0 - sinf(a) * tail;
	f.light = smooth(t * 6) * smooth((1 - t) * 2.5f);
	f.box = rect_and((struct rect){ (int)f.x0 - 3, (int)f.y1 - 3,
	    (int)(f.x1 - f.x0) + 7, (int)(f.y0 - f.y1) + 7 }, (struct rect){ 0,
	    0, s->w, s->h });
	if (rect_empty(f.box))
		f = (struct fall){ 0 };
	return f;
}

static void
fall_row(const struct moment *m, int y, int from, int to)
{
	const struct fall *f = &m->fall;
	uint32_t *row = m->to->px + (size_t)y * m->to->stride;
	const struct color none = { 0, 0, 0 }, all = { 255, 255, 255 };
	float dx = f->x1 - f->x0, dy = f->y1 - f->y0, dd = dx * dx + dy * dy;
	int x;

	for (x = from; x < to && dd > 1; x++) {
		float px = x + 0.5f - f->x0, py = y + 0.5f - f->y0;
		float t = clamp((px * dx + py * dy) / dd), off, wide;

		px -= t * dx;
		py -= t * dy;
		off = sqrtf(px * px + py * py);
		wide = 1.5f - 1.1f * t;
		off = f->light * clamp(wide - off + 0.5f) * (1 - t) * (1 - t);
		if (off <= 0)
			continue;
		/* It's farther away than the ring. */
		px = x + 0.5f - m->s->at.rx;
		py = y + 0.5f - m->s->at.ry;
		off *= clamp((ring(all, px, py, m->s->at.unit, false).g -
		    ring(none, px, py, m->s->at.unit, false).g) / 255);
		blend_pixel(&row[x], 0xffe8f4ff, (unsigned)(255 * off));
	}
}

/* ---- One moment of it ---- */

/* Four channels with 16 bits for each, so that one multiplication does all */
static inline uint64_t
wide(uint32_t p)
{
	uint64_t v = p;

	v = (v | v << 16) & 0x0000ffff0000ffffu;
	return (v | v << 8) & 0x00ff00ff00ff00ffu;
}

static inline uint32_t
narrow(uint64_t v)
{
	v = v >> 8 & 0x00ff00ff00ff00ffu;
	v = (v | v >> 8) & 0x0000ffff0000ffffu;
	return (uint32_t)(v | v >> 16);
}

/* A row of the planet: what the map has there now, over what's there always */
static void
planet_row(const struct space *s, uint32_t *row, const struct spot *spots,
    uint32_t turn, int from, int to)
{
	const uint32_t *map = s->map;
	unsigned shift = s->shift, last = s->tw - 1, high = s->th - 1;
	int x;

	for (x = from; x < to; x++) {
		const struct spot p = spots[x];
		uint32_t lon = (p.lon + turn) & 0xffff, lat = p.lat * high;
		unsigned x0 = lon >> shift, x1 = (x0 + 1) & last;
		unsigned fx = (lon << 8 >> shift) & 255, fy = lat >> 8 & 255;
		const uint32_t *a = map + (size_t)(lat >> 16) * s->tw;
		const uint32_t *b = a + s->tw;
		unsigned k3 = fx * fy >> 8, k2 = fy - k3, k1 = fx - k3;
		uint64_t v;

		if (p.seen == 0)
			continue;
		v = wide(a[x0]) * (256 - fx - k2) + wide(a[x1]) * k1 +
		    wide(b[x0]) * k2 + wide(b[x1]) * k3;
		v = (v >> 8 & 0x00ff00ff00ff00ffu) * (p.seen + (p.seen >> 7));
		/* How much of it covers stays, and its colors get darker. */
		fx = (unsigned)(v >> 56);
		v = (v >> 8 & 0x000000ff00ff00ffu) * (p.lit + (p.lit >> 7));
		v += wide(row[x]) * (256 - fx - (fx >> 7));
		row[x] = 0xff000000 | narrow(v);
	}
}

static void
moment_rows(void *arg, int from, int to)
{
	const struct moment *m = arg;
	const struct space *s = m->s;
	int y, i, x0 = m->r.x, x1 = m->r.x + m->r.w;

	for (y = from; y < to; y++) {
		uint32_t *row = m->to->px + (size_t)y * m->to->stride;

		memcpy(row + x0, s->still->px + (size_t)y * s->still->stride +
		    x0, sizeof(*row) * m->r.w);
		if (y >= s->top)
			planet_row(s, row, s->spots + (size_t)(y - s->top) *
			    s->w, m->turn, x0, x1);
		/* The ones behind come first. */
		for (i = 0; i < 2 * ROCKS; i++) {
			const struct seen *o = &m->seen[i % ROCKS];
			int l = o->box.x > x0 ? o->box.x : x0;
			int r = o->box.x + o->box.w < x1 ? o->box.x + o->box.w :
			    x1;

			if (o->behind == (i < ROCKS) && l < r && y >= o->box.y &&
			    y < o->box.y + o->box.h)
				rock_row(m, o, y, l, r);
		}
		if (y >= m->fall.box.y && y < m->fall.box.y + m->fall.box.h) {
			int l = m->fall.box.x > x0 ? m->fall.box.x : x0;
			int r = m->fall.box.x + m->fall.box.w;

			fall_row(m, y, l, r < x1 ? r : x1);
		}
	}
}

static struct moment
moment_at(struct space *s, struct surface *to, int64_t ms)
{
	struct moment m = { .s = s, .to = to };
	int i;

	/* Once around in five minutes */
	m.turn = (uint32_t)(s->turned * 65536 / 300000);
	for (i = 0; i < ROCKS; i++)
		rock_look(s, &s->rocks[i], ms, &m.seen[i]);
	m.fall = fall_look(s, ms);
	return m;
}

/* ---- The same on the graphics card ---- */

void
space_far(struct space *s)
{
	struct gpu_shapes all = { .n = 0 };
	struct gpu_spot *spots;
	struct bump *skin;
	float *high;
	size_t n = (size_t)s->w * (s->h - s->top), k;
	int i;

	gpu_planet_free(s->planet);
	s->planet = NULL;
	s->drawn = false;
	if (!gpu_on())
		return;
	for (i = 0; i < SHAPES; i++) {
		s->shape_at[i] = all.n;
		all.n += (s->shapes[i].n + 2) * (s->shapes[i].n + 2);
	}
	spots = malloc(sizeof(*spots) * (n + s->w));
	high = malloc(sizeof(*high) * all.n);
	skin = malloc(sizeof(*skin) * all.n);
	if (spots != NULL && high != NULL && skin != NULL) {
		for (k = 0; k < n; k++) {
			const struct spot *p = &s->spots[k];

			spots[k] = (struct gpu_spot){ p->lon, p->lat, p->seen,
			    p->lit };
		}
		memset(spots + n, 0, sizeof(*spots) * s->w);
		for (i = 0; i < SHAPES; i++) {
			const struct shape *p = &s->shapes[i];

			k = (size_t)(p->n + 2) * (p->n + 2);
			memcpy(high + s->shape_at[i], p->high, k *
			    sizeof(*high));
			memcpy(skin + s->shape_at[i], p->skin, k *
			    sizeof(*skin));
		}
		all.high = high;
		all.skin = &skin[0].x;
		s->planet = gpu_planet_new(s->still, spots, s->top, s->map,
		    s->tw, s->th, &all);
	}
	free(spots);
	free(high);
	free(skin);
}

static void
moment_far(const struct moment *m)
{
	const struct space *s = m->s;
	struct rect fall = m->fall.box;
	int i;

	gpu_planet_draw(s->planet, m->to, m->r, m->turn, s->shift);
	for (i = 0; i < 2 * ROCKS; i++) {
		const struct seen *o = &m->seen[i % ROCKS];
		int which = (int)(o->shape - s->shapes), k;
		struct gpu_rock r = {
			.at = { o->x, o->y, o->r, s->at.radius },
			.planet = { s->at.cx, s->at.cy },
			.how = (o->moon ? 1 : 0) | (o->behind ? 2 : 0) |
			    (s->sunrise ? 4 : 0),
			.shape = (uint32_t)s->shape_at[which] |
			    (uint32_t)o->shape->n << 24 };

		if (o->behind != (i < ROCKS) || rect_empty(rect_and(o->box,
		    m->r)))
			continue;
		for (k = 0; k < 3; k++)
			memcpy(r.turned[k], o->m[k], sizeof(o->m[k]));
		r.turned[0][3] = o->lx;
		r.turned[1][3] = o->ly;
		r.turned[2][3] = o->lz;
		gpu_rock_draw(s->planet, m->to, rect_and(o->box, m->r), &r);
	}
	if (s->star != NULL)
		painter->picture(m->to, s->star, fall, m->r, 256, false);
}

/* It's small and seldom there, so it's drawn here and copied. */
static void
star_draw(struct space *s, const struct moment *m)
{
	struct rect box = m->fall.box;
	struct surface shifted;
	struct moment one = *m;
	int y;

	surface_free(s->star);
	s->star = rect_empty(box) ? NULL : surface_new(box.w, box.h);
	if (s->star == NULL)
		return;
	for (y = 0; y < box.h; y++) {
		/* A row that begins where the screen does */
		shifted = *s->star;
		shifted.px += (ptrdiff_t)y * s->star->stride - box.x;
		shifted.stride = 0;
		one.to = &shifted;
		fall_row(&one, box.y + y, box.x, box.x + box.w);
	}
}

int
space_draw(struct space *s, struct surface *to, int64_t ms,
    bool (*hidden)(struct rect), struct region *changed)
{
	struct region draw = s->left, now = { .n = 0 };
	struct timespec begin, end;
	struct moment m;
	bool turns = !s->drawn || ms >= s->turned + s->turn_each;
	int i;

	/* The planet is big and slow, so it takes a step less often than the
	 * rocks; and even less if this computer needs long for it. */
	if (turns)
		s->turned = ms;
	m = moment_at(s, to, ms);
	if (s->planet != NULL)
		star_draw(s, &m);
	clock_gettime(CLOCK_MONOTONIC, &begin);

	s->left.n = 0;
	if (!s->drawn)
		region_add(&draw, (struct rect){ 0, 0, s->w, s->h });
	for (i = 0; i < TILES && turns; i++) {
		int x = s->w * i / TILES;

		region_add(&draw, (struct rect){ x, s->top, s->w * (i + 1) /
		    TILES - x, s->h - s->top });
	}
	for (i = 0; i < WAS_MOST; i++) {
		struct rect box = i < ROCKS ? m.seen[i].box : m.fall.box;

		if (!rect_empty(box) || !rect_empty(s->was[i]))
			region_add(&draw, rect_empty(box) ? s->was[i] :
			    rect_empty(s->was[i]) ? box : rect_or(box,
			    s->was[i]));
		s->was[i] = box;
	}
	for (i = 0; i < draw.n; i++) {
		if (s->drawn && hidden != NULL && hidden(draw.r[i]))
			region_add(&s->left, draw.r[i]);
		else
			region_add(&now, draw.r[i]);
	}
	/* Some may overlap. Each one is drawn from nothing, so it's fine. */
	for (i = 0; i < now.n; i++) {
		m.r = now.r[i];
		if (s->planet != NULL)
			moment_far(&m);
		if (s->planet == NULL || space_here)
			rows_spread(moment_rows, &m, m.r.y, m.r.y + m.r.h,
			    (int64_t)m.r.w * m.r.h * (m.r.y + m.r.h > s->top ?
			    5 : 2));
		if (changed != NULL)
			region_add(changed, m.r);
	}
	s->drawn = true;
	/* The card is fast enough to take each step with the screen. */
	if (s->planet != NULL) {
		s->turn_each = 0;
		return now.n > 0 ? 0 : 50;
	}
	if (turns) {
		clock_gettime(CLOCK_MONOTONIC, &end);
		i = (int)((end.tv_sec - begin.tv_sec) * 1000 + (end.tv_nsec -
		    begin.tv_nsec) / 1000000) * 12;
		s->turn_each = i < 66 ? 66 : i > 160 ? 160 : i;
	}
	return m.fall.light > 0 ? 16 : 50;
}

struct space *
space_new(int w, int h, bool sunrise)
{
	struct space *s = calloc(1, sizeof(*s));
	float lat, lon;
	int i, x, y;

	if (s == NULL)
		return NULL;
	s->w = w;
	s->h = h;
	s->sunrise = sunrise;
	s->at = place(w, h);
	s->top = (int)(s->at.cy - s->at.radius) - 2;
	s->top = s->top < 0 ? 0 : s->top > h ? h : s->top;
	/* Only as much of the planet as can be seen needs a map. */
	s->lat0 = 2;
	s->lat1 = -2;
	for (i = 0; i <= 64; i++)
		for (y = s->top; y <= h; y += (h - s->top) / 32 + 1) {
			x = w * i / 64;
			if (hypotf(x - s->at.cx, y - s->at.cy) >
			    s->at.radius + 40)
				continue;
			direction(&s->at, x, y, &lat, &lon);
			s->lat0 = fminf(s->lat0, lat - 0.02f);
			s->lat1 = fmaxf(s->lat1, lat + 0.02f);
		}
	s->tw = w >= 1000 ? 4096 : w >= 400 ? 2048 : 512;
	for (s->shift = 16, i = s->tw; i > 1; i /= 2)
		s->shift--;
	s->th = (int)(s->tw * (s->lat1 - s->lat0) / 6.2832f);
	s->th = s->th < 2 ? 2 : s->th;
	s->still = surface_new(w, h);
	s->spots = calloc((size_t)w * (h - s->top) + 1, sizeof(*s->spots));
	s->map = malloc(sizeof(*s->map) * s->tw * (s->th + 1));
	for (i = 0; i < SHAPES; i++)
		if (!shape_make(&s->shapes[i], i, w < 400 ? 24 : i == MOON ?
		    160 : 72)) {
			space_free(s);
			return NULL;
		}
	if (s->still == NULL || s->spots == NULL || s->map == NULL) {
		space_free(s);
		return NULL;
	}
	rocks_make(s);
	in_threads(s, still_row, h);
	in_threads(s, map_row, s->th + 1);
	return s;
}

void
space_free(struct space *s)
{
	int i;

	if (s == NULL)
		return;
	for (i = 0; i < SHAPES; i++) {
		free(s->shapes[i].high);
		free(s->shapes[i].skin);
	}
	gpu_planet_free(s->planet);
	surface_free(s->star);
	surface_free(s->still);
	free(s->spots);
	free(s->map);
	free(s);
}
