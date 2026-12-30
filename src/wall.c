/* SPDX-License-Identifier: 0BSD */
/* The backgrounds. Apart from the user's own pictures, each one is a formula,
 * so it fits any screen. */
#include <fcntl.h>
#include <math.h>
#include <pthread.h>
#include <signal.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "wall.h"

const char *const wall_names[WALL_COUNT] = { "Planet", "Sunrise", "Aurora",
	"Hills", "Waves", "Steel", "Soft", "One color", "My picture" };

struct color {
	float r, g, b;
};

static float
noise(uint32_t v)
{
	v ^= v >> 15;
	v *= 0x2c1b3c6du;
	v ^= v >> 12;
	v *= 0x297a2d39u;
	v ^= v >> 15;
	return (v & 0xffff) / 65535.0f;
}

static float
clamp(float v)
{
	return v < 0 ? 0 : v > 1 ? 1 : v;
}

static float
smooth(float v)
{
	v = clamp(v);
	return v * v * (3 - 2 * v);
}

static struct color
blend(struct color a, struct color b, float t)
{
	return (struct color){ a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t,
	    a.b + (b.b - a.b) * t };
}

static struct color
rgb(uint32_t c)
{
	return (struct color){ c >> 16 & 255, c >> 8 & 255, c & 255 };
}

/* Noise that changes slowly from one place to the next. */
static float
slow_noise(float x, uint32_t seed)
{
	float f = floorf(x), t = smooth(x - f);
	uint32_t i = (uint32_t)(int)f;

	return noise(i * 7919u + seed) * (1 - t) + noise((i + 1) * 7919u +
	    seed) * t;
}

static float
star(int x, int y)
{
	return noise(y * 104729u + x * 31u) > 0.99955f ?
	    60 + 170 * noise(x * 17u + y) : 0;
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

/* How the ring is tilted, and where it begins and ends */
#define RING_COS	0.93590f
#define RING_SIN	-0.35227f
#define RING_INNER	0.86f
#define RING_OUTER	1.12f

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
planet(int x, int y, int w, int h, bool sunrise)
{
	float unit = h < w * 0.6f ? h : w * 0.6f;
	float radius = unit * 2.6f, cx = w * 0.36f, cy = h * 0.70f + radius;
	float dx = x + 0.5f - cx, dy = y + 0.5f - cy;
	float d = (sqrtf(dx * dx + dy * dy) - radius) / unit;
	float edge = clamp(0.5f - d * unit), out = d > 0 ? d : 0;
	float sky = expf(-out * 3.2f), air = expf(-out * 26);
	/* The ring's nearer half goes over the planet, as in the logo. */
	float rx = x + 0.5f - w * 0.52f, ry = y + 0.5f - h * 0.62f;
	bool front = ry * RING_COS > rx * RING_SIN;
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
		p.r *= side;
		p.g *= side;
		p.b *= 0.25f + 0.75f * side;
		if (front) {
			float shade = ring_shade(rx, ry, unit) * clamp(in *
			    12);

			p.r *= 1 - 0.55f * shade;
			p.g *= 1 - 0.50f * shade;
			p.b *= 1 - 0.38f * shade;
		}
		c = blend(c, p, edge);
	}
	return front ? ring(c, rx, ry, unit, sunrise) : c;
}

static struct color
aurora(int x, int y, int w, int h)
{
	float fx = (float)x / h, fy = (float)y / h, s = star(x, y);
	struct color c = blend(rgb(0x060a1c), rgb(0x12304a), fy);
	float land = 0.90f - 0.05f * slow_noise(fx * 5, 7) - 0.03f *
	    slow_noise(fx * 17, 9);
	int i;

	(void)w;
	c.r += s;
	c.g += s;
	c.b += s;
	for (i = 0; i < 3; i++) {
		/* A curtain that hangs down from a wavy line. */
		float base = 0.50f + 0.13f * i + 0.13f * sinf(fx * (1.7f +
		    0.5f * i) + i * 2.1f) + 0.05f * sinf(fx * 5.3f + i);
		float up = base - fy;
		float rays = 0.55f + 0.45f * slow_noise(fx * 34 + i * 50,
		    i * 131) * (0.6f + 0.4f * slow_noise(fx * 120, i));
		float light = up > 0 ? expf(-up * (4.6f + i)) :
		    expf(up * 70);
		struct color low = i == 1 ? rgb(0x2ad0b0) : rgb(0x38e08a);
		struct color high = i == 2 ? rgb(0x9a50e0) : rgb(0x3a78e0);
		struct color hue = blend(low, high, clamp(up * 2.6f));

		light *= rays * (0.75f - 0.16f * i);
		c.r += hue.r * light;
		c.g += hue.g * light;
		c.b += hue.b * light;
	}
	return blend(c, rgb(0x05090f), clamp((fy - land) * h));
}

static struct color
hills(int x, int y, int w, int h)
{
	float fx = (float)x / h, fy = (float)y / h;
	float sx = (x - w * 0.68f) / h, sy = fy - 0.40f;
	float sun = sqrtf(sx * sx + sy * sy);
	struct color c = blend(rgb(0x35568c), rgb(0xf2b48a), smooth(fy *
	    1.55f));
	static const uint32_t shade[5] = { 0x8f84a6, 0x6a6a94, 0x475580,
	    0x2c3d63, 0x172741 };
	int i;

	c = blend(c, rgb(0xffe8bc), 0.75f * expf(-sun * 5));
	c = blend(c, rgb(0xfff6e0), clamp((0.055f - sun) * h));
	for (i = 0; i < 5; i++) {
		float far = 2.0f + i * 0.35f, off = i * 13.7f;
		float top = 0.50f + 0.098f * i - 0.17f * slow_noise(fx * far +
		    off, i * 77) - 0.055f * slow_noise(fx * far * 3.1f + off,
		    i * 91) - 0.018f * slow_noise(fx * far * 11 + off, i * 53);
		float in = clamp((fy - top) * h);
		struct color haze = blend(rgb(shade[i]), rgb(0xe0b0a0),
		    0.42f * smooth((fy - top) * (3.4f - 0.4f * i)) *
		    (1 - i * 0.19f));

		c = blend(c, haze, in);
	}
	return c;
}

static struct color
waves(int x, int y, int w, int h, struct color base)
{
	float fx = (float)x / w, fy = (float)y / h;
	struct color dark = blend(base, rgb(0x04070d), 0.80f);
	struct color c = blend(dark, blend(base, rgb(0x04070d), 0.45f), fy);
	int i;

	for (i = 0; i < 6; i++) {
		float line = 0.24f + 0.125f * i + 0.10f * sinf(fx * (3.0f +
		    0.35f * i) + i * 1.05f) + 0.035f * sinf(fx * 8.2f +
		    i * 2.3f);
		float below = fy - line;
		float in = clamp(below * h);
		struct color hue = blend(blend(base, rgb(0xffffff), 0.10f +
		    0.05f * i), dark, clamp(below * (2.2f + 0.2f * i)));

		c = blend(c, hue, in * 0.62f);
		c = blend(c, rgb(0xffffff), 0.45f * expf(-fabsf(below) * h /
		    1.4f) * (0.3f + 0.7f * smooth(1 - fabsf(fx - 0.2f -
		    0.12f * i) * 2.4f)));
	}
	return c;
}

static struct color
steel_sheet(int x, int y, int w, int h)
{
	float fx = (float)x / w, fy = (float)y / h, tone;
	float streak = slow_noise(x / 90.0f + noise(y * 31u) * 64, y * 8191u);
	float light = expf(-powf((fx - 0.30f - 0.25f * fy) * 3.2f, 2)) +
	    0.6f * expf(-powf((fx - 0.88f - 0.2f * fy) * 4.5f, 2));

	tone = 92 + 88 * light - 26 * fy + 15 * (streak - 0.5f) + 9 *
	    (noise(y * 77u) - 0.5f);
	return (struct color){ tone, tone * 1.025f + 2, tone * 1.05f + 6 };
}

static struct color
soft(int x, int y, int w, int h, struct color base)
{
	float fx = (float)x / w, fy = (float)y / h;
	float a = expf(-(powf(fx - 0.15f, 2) + powf(fy - 0.10f, 2)) * 2.4f);
	float b = expf(-(powf(fx - 0.90f, 2) + powf(fy - 0.95f, 2)) * 2.0f);
	struct color turned = { base.b, base.r, base.g };
	struct color c = blend(base, rgb(0x0a0e18), 0.42f);

	c = blend(c, blend(base, rgb(0xffffff), 0.35f), 0.85f * a);
	return blend(c, blend(turned, rgb(0x101826), 0.25f), 0.8f * b);
}

struct part {
	pthread_t thread;
	const struct settings *with;
	struct surface *to;
	int from, step;
};

static void *
draw_part(void *arg)
{
	struct part *p = arg;
	struct color accent = rgb(accents[p->with->accent]), c = { 0 };
	int w = p->to->w, h = p->to->h, x, y, i;

	for (y = p->from; y < h; y += p->step)
		for (x = 0; x < w; x++) {
			/* A little noise keeps soft colors from banding. */
			float dither = noise(y * 7919u + x) - 0.5f, v[3];
			uint32_t px = 0xff;

			switch (p->with->wallpaper) {
			case WALL_PLANET:
				c = planet(x, y, w, h, false);
				break;
			case WALL_SUNRISE:
				c = planet(x, y, w, h, true);
				break;
			case WALL_AURORA:
				c = aurora(x, y, w, h);
				break;
			case WALL_HILLS:
				c = hills(x, y, w, h);
				break;
			case WALL_WAVES:
				c = waves(x, y, w, h, accent);
				break;
			case WALL_STEEL:
				c = steel_sheet(x, y, w, h);
				break;
			case WALL_SOFT:
				c = soft(x, y, w, h, accent);
				break;
			default:
				c = rgb(wall_colors[p->with->wall_color]);
				dither = 0;
				break;
			}
			v[0] = c.r;
			v[1] = c.g;
			v[2] = c.b;
			for (i = 0; i < 3; i++) {
				float q = v[i] + dither + 0.5f;

				px = px << 8 | (uint32_t)(q < 0 ? 0 : q > 255 ?
				    255 : q);
			}
			p->to->px[(size_t)y * p->to->stride + x] = px;
		}
	return NULL;
}

static struct surface *
place_picture(struct surface *pic, const struct settings *with, int w, int h)
{
	struct surface *out = surface_new(w, h), *scaled = pic;
	float sx = (float)w / pic->w, sy = (float)h / pic->h, k;
	int pw, ph, x, y;

	if (out == NULL)
		return NULL;
	surface_clear(out, wall_colors[with->wall_color]);
	if (with->fit == FIT_TILE) {
		for (y = 0; y < h; y += pic->h)
			for (x = 0; x < w; x += pic->w)
				blit(out, pic, (struct rect){ 0, 0, pic->w,
				    pic->h }, x, y);
		return out;
	}
	if (with->fit != FIT_CENTER) {
		k = with->fit == FIT_FILL ? fmaxf(sx, sy) : fminf(sx, sy);
		pw = (int)ceilf(pic->w * k);
		ph = (int)ceilf(pic->h * k);
		if (k < 1)
			scaled = surface_scaled(pic, pw, ph);
		else {
			blit_stretched(out, pic, (struct rect){ (w - pw) / 2,
			    (h - ph) / 2, pw, ph }, 255);
			return out;
		}
	}
	if (scaled != NULL)
		blit(out, scaled, (struct rect){ 0, 0, scaled->w, scaled->h },
		    (w - scaled->w) / 2, (h - scaled->h) / 2);
	if (scaled != pic)
		surface_free(scaled);
	return out;
}

struct surface *
wall_draw(const struct settings *with, int w, int h)
{
	enum { PARTS = 4 };
	struct part parts[PARTS];
	struct surface *s, *pic;
	int i, n;

	if (with->wallpaper == WALL_PICTURE) {
		pic = picture_load(with->picture);
		if (pic == NULL)
			return NULL;
		s = place_picture(pic, with, w, h);
		surface_free(pic);
		return s;
	}
	s = surface_new(w, h);
	if (s == NULL)
		return NULL;
	n = w * h > 100000 ? PARTS : 1;
	for (i = 0; i < n; i++) {
		parts[i] = (struct part){ .with = with, .to = s, .from = i,
		    .step = n };
		if (i == n - 1 || pthread_create(&parts[i].thread, NULL,
		    draw_part, &parts[i]) != 0) {
			parts[i].step = -n;	/* do this one here */
		}
	}
	for (i = 0; i < n; i++)
		if (parts[i].step < 0) {
			parts[i].step = n;
			draw_part(&parts[i]);
			parts[i].step = 0;
		}
	for (i = 0; i < n; i++)
		if (parts[i].step != 0)
			pthread_join(parts[i].thread, NULL);
	return s;
}

/* ---- On the side ---- */

static struct {
	bool busy;
	pthread_t thread;
	int pipe[2];
	struct settings with;
	int w, h;
	struct surface *result;
} job = { .pipe = { -1, -1 } };

static void *
job_run(void *arg)
{
	char done = 1;

	(void)arg;
	job.result = wall_draw(&job.with, job.w, job.h);
	while (write(job.pipe[1], &done, 1) < 0)
		;
	return NULL;
}

int
wall_start(int w, int h)
{
	sigset_t all, old;

	if (job.pipe[0] < 0 && pipe2(job.pipe, O_CLOEXEC) < 0)
		return -1;
	if (job.busy)
		return job.pipe[0];
	job.with = settings;
	job.w = w;
	job.h = h;
	/* Signals are for the main thread. */
	sigfillset(&all);
	pthread_sigmask(SIG_SETMASK, &all, &old);
	job.busy = pthread_create(&job.thread, NULL, job_run, NULL) == 0;
	pthread_sigmask(SIG_SETMASK, &old, NULL);
	if (!job.busy)
		job_run(NULL);
	return job.pipe[0];
}

bool
wall_busy(void)
{
	return job.busy;
}

struct surface *
wall_take(bool *failed)
{
	struct surface *s;
	char done;

	if (read(job.pipe[0], &done, 1) != 1)
		return NULL;
	if (job.busy)
		pthread_join(job.thread, NULL);
	job.busy = false;
	s = job.result;
	job.result = NULL;
	*failed = s == NULL;
	return s;
}
