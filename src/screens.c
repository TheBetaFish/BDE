/* SPDX-License-Identifier: 0BSD */
/* See screens.h. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "screens.h"

#ifdef __FreeBSD__
#include <kenv.h>
#endif

struct screen_info screens[MONITORS];
int nscreens;

enum { TRY = 15000 };
static char old[sizeof(settings.screens)];
static int64_t until;
static int left;

/* One in the settings: its key, if it's on, width, height, hertz and if it's the
 * main one, with "|" in between and ";" at the end */
struct kept {
	char key[64];
	int on, w, h, hz, main;
};

static const char *
kept_read(const char *p, struct kept *k)
{
	const char *end = strchr(p, ';');

	*k = (struct kept){ .key = "" };
	if (end == NULL)
		return NULL;
	if (sscanf(p, "%63[^|;]|%d|%d|%d|%d|%d", k->key, &k->on, &k->w, &k->h,
	    &k->hz, &k->main) != 6)
		k->key[0] = '\0';
	return end + 1;
}

static int
mode_find(const struct screen_info *s, int w, int h, int hz)
{
	int i, best = -1;

	for (i = 0; i < s->nmodes; i++)
		if (s->modes[i].w == w && s->modes[i].h == h && (best < 0 ||
		    abs(s->modes[i].hz - hz) < abs(s->modes[best].hz - hz)))
			best = i;
	return best;
}

void
screens_place(int *w, int *h)
{
	int i, main = -1;

	*w = *h = nmonitors = 0;
	memset(monitors, 0, sizeof(monitors));
	for (i = 0; i < nscreens; i++) {
		struct screen_info *s = &screens[i];

		if (!s->on)
			continue;
		s->at = (struct rect){ *w, 0, s->modes[s->mode].w,
		    s->modes[s->mode].h };
		*w += s->at.w;
		*h = s->at.h > *h ? s->at.h : *h;
		if (main < 0 || (s->main && !screens[main].main))
			main = i;
	}
	for (i = 0; i < nscreens; i++)
		screens[i].main = i == main;
	if (main < 0)
		return;
	monitors[nmonitors++] = screens[main].at;
	for (i = 0; i < nscreens; i++)
		if (screens[i].on && i != main)
			monitors[nmonitors++] = screens[i].at;
}

void
screens_choose(int *w, int *h)
{
	const char *p = settings.screens;
	struct kept k;
	int i, m, done = 0;
	bool any = false;

	for (i = 0; i < nscreens; i++) {
		screens[i].mode = screens[i].usual;
		screens[i].on = true;
		screens[i].main = false;
	}
	/* Those that are known get their places first. */
	while ((p = kept_read(p, &k)) != NULL) {
		for (i = done; i < nscreens; i++)
			if (k.key[0] != '\0' && strcmp(screens[i].key, k.key) ==
			    0)
				break;
		if (i >= nscreens)
			continue;
		struct screen_info s = screens[i];

		memmove(&screens[done + 1], &screens[done], (size_t)(i - done) *
		    sizeof(s));
		m = mode_find(&s, k.w, k.h, k.hz);
		if (m >= 0)
			s.mode = m;
		s.on = k.on != 0;
		s.main = k.main != 0;
		screens[done++] = s;
	}
	for (i = 0; i < nscreens; i++)
		any |= screens[i].on;
	/* The only one that's left isn't off. */
	if (!any && nscreens > 0)
		screens[0].on = true;
	screens_place(w, h);
}

void
screens_keep(void)
{
	char new[sizeof(settings.screens)] = "";
	const char *p = settings.screens, *from;
	size_t n = 0;
	struct kept k;
	int i;

	for (i = 0; i < nscreens; i++) {
		const struct screen_info *s = &screens[i];
		const struct screen_mode *m = &s->modes[s->mode];

		n += (size_t)snprintf(new + n, sizeof(new) - n,
		    "%s|%d|%d|%d|%d|%d;", s->key, s->on, m->w, m->h, m->hz,
		    s->main);
		if (n >= sizeof(new))
			return;
	}
	/* What was set for others, that aren't plugged in now */
	while (from = p, (p = kept_read(p, &k)) != NULL) {
		for (i = 0; i < nscreens; i++)
			if (strcmp(screens[i].key, k.key) == 0)
				break;
		if (i < nscreens || k.key[0] == '\0' || n + (size_t)(p - from)
		    >= sizeof(new))
			continue;
		memcpy(new + n, from, (size_t)(p - from));
		n += (size_t)(p - from);
		new[n] = '\0';
	}
	memcpy(settings.screens, new, sizeof(new));
}

void
screens_apply(void)
{
	if (output.arrange != NULL)
		output.arrange();
}

void
screens_try(void)
{
	if (until == 0)
		memcpy(old, settings.screens, sizeof(old));
	screens_keep();
	until = now_ms() + TRY;
	screens_apply();
}

int
screens_trying(void)
{
	return until == 0 ? 0 : left < 1 ? 1 : left;
}

void
screens_good(bool yes)
{
	if (until == 0)
		return;
	until = 0;
	if (!yes) {
		memcpy(settings.screens, old, sizeof(old));
		screens_apply();
	}
	settings_save();
}

bool
screens_step(int64_t now)
{
	int before = left;

	if (until == 0)
		return false;
	left = (int)((until - now + 999) / 1000);
	if (left <= 0)
		screens_good(false);
	return left != before;
}

int
boot_sizes(struct screen_mode *m, int room)
{
	char name[32], text[512];
	const char *p;
	int n = 0, i, used;

	for (i = 0; i < 9; i++) {
		snprintf(name, sizeof(name), "screen_sizes.%d", i);
		text[0] = '\0';
#ifdef __FreeBSD__
		if (kenv(KENV_GET, name, text, sizeof(text)) < 0)
			break;
#else
		if (getenv("BDE_SIZES") == NULL || i > 0)
			break;
		snprintf(text, sizeof(text), "%s", getenv("BDE_SIZES"));
#endif
		for (p = text; n < room && sscanf(p, "%dx%d%n", &m[n].w,
		    &m[n].h, &used) == 2; p += used) {
			m[n++].hz = 0;
		}
	}
	return n;
}
