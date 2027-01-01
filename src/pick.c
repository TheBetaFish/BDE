/* SPDX-License-Identifier: 0BSD */
/* See pick.h. */
#include <ctype.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "keys.h"
#include "pick.h"
#include "place.h"

enum { FIND_H = 30 };

static struct rect
list_rect(struct rect r)
{
	return (struct rect){ r.x, r.y + FIND_H + 8, r.w, r.h - FIND_H - 8 };
}

static struct rect
track_rect(struct rect r)
{
	struct rect l = list_rect(r);

	return (struct rect){ l.x + l.w - 12, l.y + 2, 10, l.h - 4 };
}

/* Does one of these have the other in it? Accents aren't looked at. */
static bool
has(const char *text, const char *word, size_t n)
{
	size_t i;

	for (; *text != '\0'; text++) {
		for (i = 0; i < n && text[i] != '\0'; i++)
			if (tolower((unsigned char)text[i]) !=
			    tolower((unsigned char)word[i]))
				break;
		if (i == n)
			return true;
	}
	return n == 0;
}

static void
search(struct picker *p)
{
	const char *name, *more, *word;
	int i, turn;
	size_t n;

	p->nfound = 0;
	/* What begins like that is first. */
	for (turn = 0; turn < 2; turn++)
		for (i = 0; i < p->n && p->found != NULL; i++) {
			bool all = true, first;

			name = p->row(i, &more);
			first = strncasecmp(name, p->find.text,
			    strlen(p->find.text)) == 0;
			for (word = p->find.text; *word != '\0' && all; word +=
			    n + (word[n] == ' ')) {
				n = strcspn(word, " ");
				all = has(name, word, n) || has(more, word, n);
			}
			if (all && first == (turn == 0))
				p->found[p->nfound++] = i;
		}
}

static void
sizes(struct picker *p, struct rect r)
{
	int i, view = list_rect(r).h;

	scroll_size(&p->scroll, p->nfound * PICK_ROW, view);
	if (p->started)
		return;
	p->started = true;
	for (i = 0; i < p->nfound; i++)
		if (p->found[i] == p->chosen)
			p->scroll.at = p->scroll.to = (float)(i * PICK_ROW -
			    (view - PICK_ROW) / 2);
	scroll_size(&p->scroll, p->nfound * PICK_ROW, view);
}

void
picker_begin(struct picker *p, const char *(*row)(int, const char **), int n,
    int chosen, const char *hint)
{
	*p = (struct picker){ .row = row, .n = n, .chosen = chosen,
	    .hint = hint, .hover = -1 };
	p->found = calloc((size_t)n + 1, sizeof(int));
	search(p);
}

void
picker_end(struct picker *p)
{
	free(p->found);
	p->found = NULL;
}

void
picker_draw(struct picker *p, struct surface *s, struct rect r)
{
	struct rect list = list_rect(r), clip = s->clip;
	const char *name, *more;
	int i;

	sizes(p, r);
	field_draw(s, (struct rect){ r.x, r.y, r.w, FIND_H }, &p->find,
	    p->hint, true);
	surface_clip(s, list);
	fill(s, list, theme.paper);
	for (i = 0; i < p->nfound; i++) {
		struct rect row = { list.x, list.y + i * PICK_ROW -
		    (int)p->scroll.at, list.w, PICK_ROW };
		bool on = p->found[i] == p->chosen;
		int x;

		if (row.y >= list.y + list.h || row.y + row.h <= list.y)
			continue;
		if (on)
			accent_fill(s, row, false);
		else if (i == p->hover)
			fill(s, row, 0x30000000 | (theme.accent & 0xffffff));
		name = p->row(p->found[i], &more);
		x = row.x + 12;
		x += text_fit(s, x, row.y + 19, row.w - 30, name, 14, on ?
		    TEXT_BOLD : 0, on ? 0xffffffff : theme.ink);
		if (more[0] != '\0')
			text_fit(s, row.x + 24 + text_width(name, 14, on ?
			    TEXT_BOLD : 0), row.y + 19, row.w - 42 -
			    text_width(name, 14, TEXT_BOLD), more, 13, 0, on ?
			    0xd0ffffff : theme.soft);
		(void)x;
	}
	if (p->nfound == 0)
		text(s, list.x + 12, list.y + 24, "Nothing is called that.",
		    14, 0, theme.soft);
	scroll_draw(s, &p->scroll, track_rect(r));
	well_draw(s, list);
	s->clip = clip;
}

static int
row_at(const struct picker *p, struct rect r, int x, int y)
{
	struct rect list = list_rect(r);
	int i;

	list.w -= p->scroll.all > p->scroll.view ? 14 : 0;
	if (!rect_has(list, x, y))
		return -1;
	i = (y - list.y + (int)p->scroll.at) / PICK_ROW;
	return i < p->nfound ? i : -1;
}

bool
picker_mouse(struct picker *p, struct window *w, struct rect r,
    const struct mouse *m)
{
	struct rect find = { r.x, r.y, r.w, FIND_H };

	sizes(p, r);
	if (m->what == MOUSE_WHEEL) {
		scroll_by(w, &p->scroll, -m->wheel * 3 * PICK_ROW);
		if (w == NULL)
			p->scroll.at = p->scroll.to;
		return false;
	}
	if (scroll_mouse(w, &p->scroll, track_rect(r), m))
		return false;
	p->hover = m->what == MOUSE_LEAVE ? -1 : row_at(p, r, m->x, m->y);
	if (m->what != MOUSE_DOWN || m->button != 1)
		return false;
	if (rect_has(find, m->x, m->y))
		field_click(&p->find, find, m->x);
	if (p->hover < 0)
		return false;
	p->chosen = p->found[p->hover];
	return true;
}

bool
picker_key(struct picker *p, struct rect r, const struct key *k)
{
	int i, step = k->ch == K_DOWN ? 1 : k->ch == K_UP ? -1 : k->ch ==
	    K_PAGEDOWN ? 8 : k->ch == K_PAGEUP ? -8 : 0;

	sizes(p, r);
	if (step == 0) {
		if (!field_key(&p->find, k))
			return false;
		search(p);
		p->scroll.at = p->scroll.to = 0;
		p->hover = -1;
		/* What's shown first is what Enter takes. */
		if (p->find.text[0] != '\0' && p->nfound > 0)
			p->chosen = p->found[0];
		return false;
	}
	for (i = 0; i < p->nfound && p->found[i] != p->chosen; i++)
		;
	i = i == p->nfound ? 0 : i + step;
	i = i < 0 ? 0 : i >= p->nfound ? p->nfound - 1 : i;
	if (i < 0)
		return false;
	p->chosen = p->found[i];
	scroll_show(NULL, &p->scroll, i * PICK_ROW, (i + 1) * PICK_ROW);
	p->scroll.at = p->scroll.to;
	return true;
}

/* ---- The lists ---- */

const char *
keyboard_row(int i, const char **more)
{
	*more = "";
	return layouts[i].name;
}

const char *
zone_row(int i, const char **more)
{
	*more = zone_at(i)->more;
	return zone_at(i)->name;
}

/* ---- The window ---- */

struct pick_window {
	struct picker p;
	struct ui ui;
	void (*done)(int);
};

static struct rect
window_list(const struct window *w)
{
	return (struct rect){ 12, 12, w->w - 24, w->h - 24 - 40 };
}

static bool
window_do(struct window *w, struct surface *s, const struct mouse *m)
{
	struct pick_window *d = w->data;
	int half = (w->w - 34) / 2, y = w->h - 42;
	bool yes, no;

	ui_begin(&d->ui, s, m, 12, y, w->w - 24);
	d->ui.w = w;
	no = ui_button(&d->ui, (struct rect){ 12, y, half, 30 }, "Cancel",
	    BUTTON_PLAIN);
	yes = ui_button(&d->ui, (struct rect){ 22 + half, y, half, 30 },
	    "Choose", BUTTON_MAIN);
	ui_end(&d->ui);
	if (no)
		window_close(w);
	return yes;
}

static void
window_take(struct window *w)
{
	struct pick_window *d = w->data;
	void (*done)(int) = d->done;
	int chosen = d->p.chosen;

	window_close(w);
	if (chosen >= 0)
		done(chosen);
}

static void
pick_paint(struct window *w, struct surface *s)
{
	struct pick_window *d = w->data;

	plate_draw(s, (struct rect){ 0, 0, s->w, s->h });
	picker_draw(&d->p, s, window_list(w));
	window_do(w, s, NULL);
}

static void
pick_mouse(struct window *w, const struct mouse *m)
{
	struct pick_window *d = w->data;

	if (picker_mouse(&d->p, w, window_list(w), m) && m->clicks == 2) {
		window_take(w);
		return;
	}
	if (window_do(w, NULL, m))
		window_take(w);
	else
		window_dirty(w);
}

static void
pick_key(struct window *w, const struct key *k)
{
	struct pick_window *d = w->data;

	if (k->ch == 27)
		window_close(w);
	else if (k->ch == '\r')
		window_take(w);
	else {
		picker_key(&d->p, window_list(w), k);
		window_dirty(w);
	}
}

static void
pick_tick(struct window *w)
{
	scroll_step(w, &((struct pick_window *)w->data)->p.scroll);
}

static void
pick_closed(struct window *w)
{
	picker_end(&((struct pick_window *)w->data)->p);
	free(w->data);
}

static const struct app pick_app = {
	.icon = ICON_SETTINGS, .paint = pick_paint, .key = pick_key,
	.mouse = pick_mouse, .tick = pick_tick, .closed = pick_closed,
};

void
pick_open(const char *title, const char *(*row)(int, const char **), int n,
    int chosen, const char *hint, void (*done)(int chosen))
{
	struct pick_window *d;
	struct window *w = NULL;

	/* There's only ever one of them. */
	while ((w = window_next(&pick_app, w)) != NULL)
		if (!w->dying) {
			window_close(w);
			break;
		}
	d = calloc(1, sizeof(*d));
	if (d == NULL)
		return;
	picker_begin(&d->p, row, n, chosen, hint);
	d->done = done;
	w = window_new(&pick_app, d, title, 460, 440);
	if (w == NULL) {
		picker_end(&d->p);
		free(d);
		return;
	}
	w->min_w = 360;
	w->min_h = 300;
	window_center(w);
}
