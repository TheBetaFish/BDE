/* SPDX-License-Identifier: 0BSD */
/* A clock with hands. */
#include <math.h>
#include <stdio.h>
#include <time.h>

#include "bde.h"

enum { SECONDS, DATE, SMOOTH };

static bool seconds = true, date = true, smooth = true;

static void
hand(struct bde_image *s, float cx, float cy, float turn, float from, float to,
    float width, uint32_t color)
{
	float a = turn * 2 * (float)M_PI;

	bde_line(s, cx + from * sinf(a), cy - from * cosf(a), cx + to *
	    sinf(a), cy - to * cosf(a), width, color);
}

static void
draw(struct bde_image *s, const struct bde_look *look)
{
	int low = date ? 34 : 0, i;
	float r = (s->w < s->h - low ? s->w : s->h - low) / 2.0f - 5;
	float cx = s->w / 2.0f, cy = (s->h - low) / 2.0f, sec;
	struct timespec now;
	struct tm tm;
	char str[64];

	clock_gettime(CLOCK_REALTIME, &now);
	localtime_r(&now.tv_sec, &tm);
	sec = tm.tm_sec + (smooth ? now.tv_nsec / 1e9f : 0);
	bde_plate(s, look, 0, 0, s->w, s->h);
	if (r < 20)
		return;
	bde_round(s, (int)(cx - r), (int)(cy - r), (int)(2 * r), (int)(2 * r),
	    r, look->paper, look->paper_other);
	/* It's set into the steel: dark at the top, and light below. */
	bde_outline(s, (int)(cx - r), (int)(cy - r) + 1, (int)(2 * r), (int)(2 *
	    r), r, 3, look->dark ? 0x26ffffff : 0xa0ffffff);
	bde_outline(s, (int)(cx - r), (int)(cy - r), (int)(2 * r), (int)(2 *
	    r), r, 4, 0x28000000);
	bde_outline(s, (int)(cx - r), (int)(cy - r), (int)(2 * r), (int)(2 *
	    r), r, 2, look->button_edge);
	for (i = 0; i < 60; i++)
		hand(s, cx, cy, i / 60.0f, r * (i % 5 == 0 ? 0.84f : 0.92f),
		    r * 0.95f, i % 5 == 0 ? r * 0.03f : r * 0.012f, i % 5 ==
		    0 ? look->ink : look->soft);
	hand(s, cx, cy, (tm.tm_hour % 12 + tm.tm_min / 60.0f) / 12, 0, r *
	    0.5f, r * 0.07f, look->ink);
	hand(s, cx, cy, (tm.tm_min + tm.tm_sec / 60.0f) / 60, 0, r * 0.75f, r *
	    0.045f, look->ink);
	if (seconds) {
		hand(s, cx, cy, sec / 60, -r * 0.15f, r * 0.82f, r * 0.018f,
		    look->accent);
		hand(s, cx, cy, 0, 0, 0.1f, r * 0.09f, look->accent);
	}
	if (date) {
		strftime(str, sizeof(str), "%A, %d %B", &tm);
		bde_glass(s, look, 1, s->h - 30, s->w - 2, 28);
		bde_text(s, (s->w - bde_text_width(str, 14, BDE_BOLD)) / 2,
		    s->h - 11, str, 14, BDE_BOLD, bde_glass_ink(look));
	}
}

/* Until something on it changes */
static int
wait_for(void)
{
	struct timespec now;

	clock_gettime(CLOCK_REALTIME, &now);
	return 1000 - (int)(now.tv_nsec / 1000000);
}

int
main(void)
{
	struct bde *b = bde_connect("Clock");
	struct bde_window *w;
	struct bde_event e;

	if (b == NULL) {
		perror("bde-clock: there is no desktop");
		return 1;
	}
	w = bde_open(b, "Clock", 220, 252, 0);
	if (w == NULL)
		return 1;
	bde_least(w, 140, 160);
	while (bde_next(b, &e, wait_for())) {
		const struct bde_item items[] = {
			{ "Second Hand", NULL, SECONDS, false, seconds },
			{ "Smooth", NULL, SMOOTH, !seconds, smooth },
			{ "Date", NULL, DATE, false, date },
		};

		switch (e.type) {
		case BDE_DRAW:
			draw(e.image, bde_look(b));
			if (seconds && smooth)
				bde_redraw(w);
			break;
		case BDE_NOTHING:
			bde_redraw(w);
			break;
		case BDE_MOUSE_DOWN:
			if (e.button == 3)
				bde_menu(w, items, 3);
			break;
		case BDE_CHOSEN:
			seconds ^= e.command == SECONDS;
			smooth ^= e.command == SMOOTH;
			date ^= e.command == DATE;
			bde_redraw(w);
			break;
		case BDE_CLOSE:
			bde_close(w);
			break;
		default:
			break;
		}
	}
	bde_disconnect(b);
	return 0;
}
