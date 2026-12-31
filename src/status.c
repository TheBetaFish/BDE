/* SPDX-License-Identifier: 0BSD */
#include <math.h>

#include "net.h"
#include "status.h"

/* Nobody can see through a sign that isn't lit, but it's still there. */
static uint32_t
faint(uint32_t ink)
{
	return (ink & 0xffffff) | (ink >> 24) * 72 / 255 << 24;
}

/* Part of a circle. Angles are in degrees, and 0 is to the right. */
static void
arc(struct surface *s, float cx, float cy, float radius, float from, float to,
    float width, uint32_t color)
{
	struct point2 p[34];
	int n = 16, i;

	for (i = 0; i <= n; i++) {
		float a = (from + (to - from) * (float)i / (float)n) *
		    (float)M_PI / 180;
		float outer = radius + width / 2, inner = radius - width / 2;

		p[i] = (struct point2){ cx + cosf(a) * outer, cy + sinf(a) *
		    outer };
		p[2 * n + 1 - i] = (struct point2){ cx + cosf(a) * inner, cy +
		    sinf(a) * inner };
	}
	polygon(s, p, 2 * n + 2, color);
}

void
sign_off(struct surface *s, int x, int y, int size, uint32_t ink)
{
	float u = (float)size / 20;

	line(s, x + 3 * u, y + 3 * u, x + 17 * u, y + 17 * u, 2 * u, ink);
}

void
sign_sound(struct surface *s, int x, int y, int size, int volume, bool muted,
    uint32_t ink)
{
	float u = (float)size / 20;
	struct point2 horn[] = { { 2, 7.5f }, { 5, 7.5f }, { 9.5f, 3.5f },
	    { 9.5f, 16.5f }, { 5, 12.5f }, { 2, 12.5f } };
	int i;

	for (i = 0; i < 6; i++) {
		horn[i].x = x + horn[i].x * u;
		horn[i].y = y + horn[i].y * u;
	}
	polygon(s, horn, 6, ink);
	if (muted) {
		line(s, x + 12.5f * u, y + 7.5f * u, x + 17.5f * u, y + 12.5f *
		    u, 1.8f * u, ink);
		line(s, x + 17.5f * u, y + 7.5f * u, x + 12.5f * u, y + 12.5f *
		    u, 1.8f * u, ink);
		return;
	}
	for (i = 0; i < 3; i++)
		arc(s, x + 9.5f * u, y + 10 * u, (3 + i * 2.8f) * u, -42, 42,
		    1.6f * u, volume > i * 33 ? ink : faint(ink));
}

void
sign_wifi(struct surface *s, int x, int y, int size, int bars, uint32_t ink)
{
	float u = (float)size / 20, cx = x + 10 * u, cy = y + 16 * u;
	int i;

	arc(s, cx, cy - 0.4f * u, 0.95f * u, 0, 360, 1.9f * u, bars > 0 ? ink :
	    faint(ink));
	for (i = 1; i < 4; i++)
		arc(s, cx, cy, (1.2f + i * 3.7f) * u, -135, -45, 2.1f * u,
		    bars > i ? ink : faint(ink));
}

/* A plug, as it looks from the side: three computers on one line */
void
sign_cable(struct surface *s, int x, int y, int size, uint32_t ink)
{
	float u = (float)size / 20;
	static const float box[3][2] = { { 7, 2.5f }, { 1.5f, 12.5f },
	    { 12.5f, 12.5f } };
	int i;

	for (i = 0; i < 3; i++) {
		float l = x + box[i][0] * u, t = y + box[i][1] * u;
		struct point2 p[4] = { { l, t }, { l + 6 * u, t }, { l + 6 * u,
		    t + 5 * u }, { l, t + 5 * u } };

		polygon(s, p, 4, ink);
	}
	line(s, x + 10 * u, y + 7 * u, x + 10 * u, y + 10 * u, 1.6f * u, ink);
	line(s, x + 4.5f * u, y + 10 * u, x + 15.5f * u, y + 10 * u, 1.6f * u,
	    ink);
	line(s, x + 4.5f * u, y + 9.4f * u, x + 4.5f * u, y + 13 * u, 1.6f * u,
	    ink);
	line(s, x + 15.5f * u, y + 9.4f * u, x + 15.5f * u, y + 13 * u, 1.6f *
	    u, ink);
}

void
sign_lock(struct surface *s, int x, int y, int size, uint32_t ink)
{
	float u = (float)size / 20, l = x + 4 * u, t = y + 9 * u;
	struct point2 p[4] = { { l, t }, { l + 12 * u, t }, { l + 12 * u, t +
	    9 * u }, { l, t + 9 * u } };

	polygon(s, p, 4, ink);
	arc(s, x + 10 * u, y + 7.5f * u, 3.8f * u, -180, 0, 2 * u, ink);
	line(s, x + 6.2f * u, y + 7 * u, x + 6.2f * u, y + 10 * u, 2 * u, ink);
	line(s, x + 13.8f * u, y + 7 * u, x + 13.8f * u, y + 10 * u, 2 * u,
	    ink);
}

void
sign_net(struct surface *s, int x, int y, int size, uint32_t ink)
{
	const struct net_spot *p = net_find(net.name);
	int i;

	if (net.wifi >= WIFI_JOINING) {
		/* Until it's joined, it isn't lit. */
		sign_wifi(s, x, y, size, net.wifi < WIFI_JOINED ? 1 : p !=
		    NULL ? p->bars : 4, ink);
		return;
	}
	for (i = 0; i < net.nwires; i++)
		if (net.wires[i].plugged) {
			sign_cable(s, x, y, size, net.wires[i].address[0] !=
			    '\0' ? ink : faint(ink));
			return;
		}
	if (net.wifi == WIFI_NONE) {
		sign_cable(s, x, y, size, faint(ink));
		sign_off(s, x, y, size, ink);
	} else {
		sign_wifi(s, x, y, size, 0, ink);
		if (net.wifi <= WIFI_OFF)
			sign_off(s, x, y, size, ink);
	}
}
