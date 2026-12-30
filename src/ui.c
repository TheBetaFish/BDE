/* SPDX-License-Identifier: 0BSD */
/* The parts that windows are made of. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "look.h"

/* ---- Text fields ---- */

void
field_set(struct field *f, const char *text)
{
	snprintf(f->text, sizeof(f->text), "%s", text);
	f->at = (int)strlen(f->text);
	f->all = f->at > 0;
}

/* The place before or after a letter that may have several bytes. */
static int
step_back(const char *s, int at)
{
	if (at > 0)
		at--;
	while (at > 0 && (s[at] & 0xc0) == 0x80)
		at--;
	return at;
}

static int
step_on(const char *s, int at)
{
	if (s[at] != '\0')
		at++;
	while ((s[at] & 0xc0) == 0x80)
		at++;
	return at;
}

static void
field_cut(struct field *f, int from, int to)
{
	memmove(f->text + from, f->text + to, strlen(f->text + to) + 1);
	f->at = from;
}

static void
field_insert(struct field *f, const char *s, size_t n)
{
	size_t len = strlen(f->text);

	if (len + n >= sizeof(f->text))
		return;
	memmove(f->text + f->at + n, f->text + f->at, len - f->at + 1);
	memcpy(f->text + f->at, s, n);
	f->at += (int)n;
}

bool
field_key(struct field *f, const struct key *k)
{
	int len = (int)strlen(f->text);
	bool ctrl = k->mods & MOD_CTRL, all = f->all;

	if (ctrl && k->plain == 'a') {
		f->all = len > 0;
		return false;
	}
	if (ctrl && (k->plain == 'c' || k->plain == 'x')) {
		if (len > 0)
			clipboard_set(strdup(f->text));
		if (k->plain == 'c')
			return false;
		field_set(f, "");
		return true;
	}
	f->all = false;
	if (k->ch == K_LEFT)
		f->at = all ? 0 : step_back(f->text, f->at);
	else if (k->ch == K_RIGHT)
		f->at = all ? len : step_on(f->text, f->at);
	else if (k->ch == K_HOME)
		f->at = 0;
	else if (k->ch == K_END)
		f->at = len;
	else if (k->ch == 127 || k->ch == K_DELETE) {
		if (all)
			field_cut(f, 0, len);
		else if (k->ch == 127)
			field_cut(f, step_back(f->text, f->at), f->at);
		else
			field_cut(f, f->at, step_on(f->text, f->at));
		return true;
	} else if (ctrl && k->plain == 'v') {
		const char *s = clipboard_get();

		if (all)
			field_cut(f, 0, len);
		field_insert(f, s, strcspn(s, "\r\n\t"));
		return true;
	} else if (k->ch >= ' ' && k->ch < 127 &&
	    !(k->mods & (MOD_CTRL | MOD_ALT))) {
		char c = (char)k->ch;

		if (all)
			field_cut(f, 0, len);
		field_insert(f, &c, 1);
		return true;
	}
	return false;
}

static int
width_to(const char *s, int n)
{
	char part[1024];

	memcpy(part, s, n);
	part[n] = '\0';
	return text_width(part, 14, 0);
}

/* The text moves left when the cursor would be out of sight. */
static int
field_shift(const struct field *f, struct rect r)
{
	int x = width_to(f->text, f->at), room = r.w - 20;

	return x > room ? x - room : 0;
}

void
field_click(struct field *f, struct rect r, int x)
{
	int at = 0, best = 0, least = 1 << 20;

	x += field_shift(f, r) - r.x - 9;
	for (;;) {
		int d = abs(width_to(f->text, at) - x);

		if (d < least) {
			least = d;
			best = at;
		}
		if (f->text[at] == '\0')
			break;
		at = step_on(f->text, at);
	}
	f->at = best;
	f->all = false;
}

void
field_draw(struct surface *s, struct rect r, const struct field *f,
    const char *hint, bool active)
{
	struct rect clip = s->clip;
	int round = (int)bend(5), y = r.y + (r.h + 10) / 2;
	int shift = field_shift(f, r), x = r.x + 9;

	round_fill(s, r, round, round, theme.field, theme.field);
	round_line(s, r, round, round, active ? 2 : 1, active ? theme.accent :
	    theme.line);
	surface_clip(s, (struct rect){ r.x + 4, r.y, r.w - 8, r.h });
	if (f->text[0] == '\0' && hint != NULL)
		text(s, x + 2, y, hint, 14, 0, theme.soft);
	if (f->all && active)
		fill(s, (struct rect){ x - 1, r.y + 4, text_width(f->text, 14,
		    0) + 2, r.h - 8 }, theme.hover);
	text(s, x - shift, y, f->text, 14, 0, theme.ink);
	if (active && !f->all)
		fill(s, (struct rect){ x - shift + width_to(f->text, f->at),
		    r.y + 5, 2, r.h - 10 }, theme.accent);
	s->clip = clip;
}

/* ---- Scrolling ---- */

static float
within(const struct scroll *c, float at)
{
	float most = c->all - c->view;

	return at < 0 || most <= 0 ? 0 : at > most ? most : at;
}

void
scroll_size(struct scroll *c, int all, int view)
{
	c->all = all;
	c->view = view;
	c->to = within(c, c->to);
	c->at = within(c, c->at);
}

static void
scroll_go(struct window *w, struct scroll *c)
{
	if (settings.motion == 0)
		c->at = c->to;
	if (c->at != c->to)
		window_tick(w, 0);
	window_dirty(w);
}

void
scroll_by(struct window *w, struct scroll *c, float by)
{
	c->to = within(c, c->to + by);
	scroll_go(w, c);
}

void
scroll_show(struct window *w, struct scroll *c, int from, int to)
{
	if (from < c->to)
		c->to = within(c, from);
	else if (to > c->to + c->view)
		c->to = within(c, to - c->view);
	else
		return;
	scroll_go(w, c);
}

/* Each step goes a part of what's left, so it starts at once and ends
 * softly. */
void
scroll_step(struct window *w, struct scroll *c)
{
	if (c->at == c->to)
		return;
	c->at += (c->to - c->at) * 0.30f;
	if (fabsf(c->to - c->at) < 0.6f)
		c->at = c->to;
	else
		window_tick(w, 15);
	window_dirty(w);
}

struct rect
scroll_thumb(const struct scroll *c, struct rect track)
{
	int h, y;

	if (c->all <= c->view || track.h < 40)
		return (struct rect){ 0 };
	h = (int)((int64_t)track.h * c->view / c->all);
	h = h < 30 ? 30 : h;
	y = (int)((track.h - h) * c->at / (c->all - c->view));
	return (struct rect){ track.x + 2, track.y + y + 2, track.w - 4,
	    h - 4 };
}

void
scroll_draw(struct surface *s, const struct scroll *c, struct rect track)
{
	struct rect r = scroll_thumb(c, track);
	uint32_t color = c->dragging ? theme.accent : mix(theme.paper,
	    theme.soft, 55, 100);

	if (!rect_empty(r))
		round_fill(s, r, bend(r.w / 2.0f), bend(r.w / 2.0f), color,
		    color);
}

bool
scroll_mouse(struct window *w, struct scroll *c, struct rect track,
    const struct mouse *m)
{
	struct rect r = scroll_thumb(c, track);

	if (c->dragging && m->what == MOUSE_UP) {
		c->dragging = false;
		window_dirty(w);
		return true;
	}
	if (m->what == MOUSE_DOWN && m->button == 1 && !rect_empty(r) &&
	    rect_has(track, m->x, m->y)) {
		c->dragging = true;
		c->grip = m->y >= r.y && m->y < r.y + r.h ? m->y - r.y :
		    r.h / 2;
	} else if (!c->dragging || m->what != MOUSE_MOVE)
		return false;
	if (track.h > r.h + 4)
		c->at = c->to = within(c, (float)(m->y - c->grip - track.y) *
		    (c->all - c->view) / (track.h - r.h - 4));
	window_dirty(w);
	return true;
}

/* ---- Controls ---- */

enum { ROW = 40, CONTROL = 28 };

void
ui_begin(struct ui *u, struct surface *s, const struct mouse *m, int x, int y,
    int width)
{
	u->s = s;
	u->m = m;
	u->x = x;
	u->y = y;
	u->width = width;
	u->next = 0;
	u->was_hot = u->hot;
	u->was_active = u->active;
	if (m != NULL)
		u->hot = 0;
}

void
ui_end(struct ui *u)
{
	if (u->m != NULL && u->m->what == MOUSE_UP)
		u->active = 0;
	if (u->hot != u->was_hot || u->active != u->was_active)
		window_dirty(u->w);
}

int
ui_touch(struct ui *u, struct rect r)
{
	int id = ++u->next, state = 0;

	if (u->m != NULL && u->m->what != MOUSE_LEAVE && rect_has(r, u->m->x,
	    u->m->y)) {
		u->hot = id;
		if (u->m->what == MOUSE_DOWN && u->m->button == 1)
			u->active = id;
		if (u->m->what == MOUSE_UP && u->active == id)
			state |= UI_CLICK;
	}
	if (u->hot == id)
		state |= UI_HOT;
	if (u->active == id)
		state |= UI_DOWN;
	return state;
}

void
ui_heading(struct ui *u, const char *title)
{
	if (u->next > 0)
		u->y += 10;
	if (u->s != NULL) {
		text(u->s, u->x, u->y + 22, title, 17, TEXT_BOLD, theme.ink);
		fill(u->s, (struct rect){ u->x, u->y + 32, u->width, 1 },
		    theme.line);
	}
	u->y += 40;
}

void
ui_label(struct ui *u, const char *label, int h)
{
	if (u->s != NULL)
		text_fit(u->s, u->x, u->y + h / 2 + 5, u->width, label, 14, 0,
		    theme.ink);
}

bool
ui_switch(struct ui *u, const char *label, int *value)
{
	struct rect r = { u->x + u->width - 48, u->y + 8, 46, 24 };
	int state = ui_touch(u, (struct rect){ u->x, u->y, u->width, ROW });

	if (state & UI_CLICK)
		*value = !*value;
	if (u->s != NULL) {
		uint32_t top = *value ? theme.accent_top : theme.dark ?
		    0xff3b444e : 0xffb4bbc2;
		uint32_t low = *value ? theme.accent_bottom : theme.dark ?
		    0xff4a545f : 0xffd2d7dc;

		ui_label(u, label, ROW);
		round_fill(u->s, r, bend(12), bend(12), top, low);
		round_line(u->s, r, bend(12), bend(12), 1, *value ?
		    theme.accent_edge : theme.button_edge);
		glass_draw(u->s, r.x + (*value ? 34 : 12), r.y + 12, 9.5f,
		    state & UI_HOT ? 0xffa9b2bb : 0xff98a1aa, 0xffffffff);
	}
	u->y += ROW;
	return state & UI_CLICK;
}

bool
ui_choice(struct ui *u, const char *label, const char *const *options, int n,
    int *value)
{
	int wide[8], all = 0, i, x, was = *value;
	struct rect r;

	for (i = 0; i < n; i++)
		all += wide[i] = text_width(options[i], 14, 0) + 24;
	x = u->x + u->width - all - 2;
	r = (struct rect){ x, u->y + 6, all, CONTROL };
	if (u->s != NULL) {
		int round = (int)bend(7);

		ui_label(u, label, ROW);
		round_fill(u->s, r, round, round, theme.button_top,
		    theme.button_bottom);
		round_line(u->s, r, round, round, 1, theme.button_edge);
	}
	for (i = 0; i < n; i++) {
		struct rect part = { x, r.y, wide[i], r.h };
		int state = ui_touch(u, part);

		if (state & UI_CLICK)
			*value = i;
		if (u->s != NULL) {
			bool on = *value == i;
			struct rect in = { part.x + 2, part.y + 2, part.w - 4,
			    part.h - 4 };

			if (on)
				accent_fill(u->s, in, false);
			else if (state & UI_HOT)
				round_fill(u->s, in, bend(5), bend(5),
				    theme.hover, theme.hover);
			text(u->s, x + 12, r.y + 19, options[i], 14, 0, on ?
			    0xffffffff : theme.ink);
		}
		x += wide[i];
	}
	u->y += ROW;
	return *value != was;
}

bool
ui_slider(struct ui *u, const char *label, int least, int most, int step,
    const char *unit, int *value)
{
	struct rect r = { u->x + u->width - 200, u->y + 8, 196, 24 };
	int state = ui_touch(u, r), was = *value, x;
	char buf[32];

	if ((state & UI_DOWN) && u->m != NULL && u->m->what != MOUSE_UP) {
		float t = (float)(u->m->x - r.x - 9) / (r.w - 18);
		int v;

		t = t < 0 ? 0 : t > 1 ? 1 : t;
		v = least + (int)(t * (most - least) / step + 0.5f) * step;
		*value = v > most ? most : v;
	}
	if (u->s != NULL) {
		struct rect track = { r.x, r.y + 9, r.w, 6 };

		ui_label(u, label, ROW);
		x = r.x + 9 + (r.w - 18) * (*value - least) / (most - least);
		round_fill(u->s, track, bend(3), bend(3), theme.line,
		    theme.line);
		track.w = x - r.x;
		round_fill(u->s, track, bend(3), bend(3), theme.accent_top,
		    theme.accent_bottom);
		glass_draw(u->s, x, r.y + 12, 9.5f, state & (UI_HOT |
		    UI_DOWN) ? theme.accent_bottom : 0xff8b949d, 0xffffffff);
		if (unit != NULL) {
			snprintf(buf, sizeof(buf), "%d%s", *value, unit);
			text(u->s, r.x - 14 - text_width(buf, 13, 0), r.y + 17,
			    buf, 13, 0, theme.soft);
		}
	}
	u->y += ROW;
	return *value != was;
}

bool
ui_button(struct ui *u, struct rect r, const char *label, bool main)
{
	int state = ui_touch(u, r);

	if (u->s != NULL)
		button_draw(u->s, r, label, state & (UI_HOT | UI_DOWN), main);
	return state & UI_CLICK;
}
