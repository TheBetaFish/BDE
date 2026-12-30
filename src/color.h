/* SPDX-License-Identifier: 0BSD */
/* Colors with fractions, and noise, for what draws the backgrounds. */
#ifndef COLOR_H
#define COLOR_H

#include <math.h>
#include <stdint.h>

struct color {
	float r, g, b;
};

static inline float
noise(uint32_t v)
{
	v ^= v >> 15;
	v *= 0x2c1b3c6du;
	v ^= v >> 12;
	v *= 0x297a2d39u;
	v ^= v >> 15;
	return (v & 0xffff) / 65535.0f;
}

static inline float
clamp(float v)
{
	return v < 0 ? 0 : v > 1 ? 1 : v;
}

static inline float
smooth(float v)
{
	v = clamp(v);
	return v * v * (3 - 2 * v);
}

static inline struct color
blend(struct color a, struct color b, float t)
{
	return (struct color){ a.r + (b.r - a.r) * t, a.g + (b.g - a.g) * t,
	    a.b + (b.b - a.b) * t };
}

static inline struct color
rgb(uint32_t c)
{
	return (struct color){ c >> 16 & 255, c >> 8 & 255, c & 255 };
}

/* Noise that changes slowly from one place to the next. */
static inline float
slow_noise(float x, uint32_t seed)
{
	float f = floorf(x), t = smooth(x - f);
	uint32_t i = (uint32_t)(int)f;

	return noise(i * 7919u + seed) * (1 - t) + noise((i + 1) * 7919u +
	    seed) * t;
}

static inline float
star(int x, int y)
{
	return noise(y * 104729u + x * 31u) > 0.99955f ?
	    60 + 170 * noise(x * 17u + y) : 0;
}

#endif
