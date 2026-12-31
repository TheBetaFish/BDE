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
		if (f->hidden)
			return false;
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

enum { MOST_DOTS = 300, DOT_SIZE = 24 };

/* What a field shows: a password is only dots. */
static const char *
shown(const struct field *f)
{
	static char dots[MOST_DOTS * 3 + 1];
	size_t n;

	if (!f->hidden)
		return f->text;
	n = strlen(f->text);
	n = n > MOST_DOTS ? MOST_DOTS : n;
	dots[n * 3] = '\0';
	while (n-- > 0)
		memcpy(dots + n * 3, "\342\200\242", 3);
	return dots;
}

static int
width_to(const struct field *f, int n)
{
	char part[1024];

	n = f->hidden ? (n > MOST_DOTS ? MOST_DOTS : n) * 3 : n;
	memcpy(part, shown(f), n);
	part[n] = '\0';
	return text_width(part, f->hidden ? DOT_SIZE : 14, 0);
}

/* The text moves left when the cursor would be out of sight. */
static int
field_shift(const struct field *f, struct rect r)
{
	int x = width_to(f, f->at), room = r.w - 20;

	return x > room ? x - room : 0;
}

void
field_click(struct field *f, struct rect r, int x)
{
	int at = 0, best = 0, least = 1 << 20;

	x += field_shift(f, r) - r.x - 9;
	for (;;) {
		int d = abs(width_to(f, at) - x);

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
	sunken(s, r, round, theme.rim, theme.lip, theme.dark ? 0x60 : 0x30);
	if (active)
		round_line(s, r, round, round, 2, theme.accent);
	surface_clip(s, (struct rect){ r.x + 4, r.y, r.w - 8, r.h });
	if (f->text[0] == '\0' && hint != NULL)
		text(s, x + 2, y, hint, 14, 0, theme.soft);
	if (f->all && active)
		fill(s, (struct rect){ x - 1, r.y + 4, width_to(f, (int)
		    strlen(f->text)) + 2, r.h - 8 }, theme.hover);
	text(s, x - shift, f->hidden ? y + 4 : y, shown(f), f->hidden ? DOT_SIZE :
	    14, 0, theme.ink);
	if (active && !f->all)
		fill(s, (struct rect){ x - shift + width_to(f, f->at),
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
	return (struct rect){ track.x, track.y + y + 2, track.w, h - 4 };
}

void
scroll_draw(struct surface *s, const struct scroll *c, struct rect track)
{
	struct rect r = scroll_thumb(c, track);
	int i;

	if (rect_empty(r))
		return;
	fill(s, (struct rect){ track.x - 1, track.y - 1, track.w + 2, track.h +
	    2 }, theme.trough);
	fill(s, (struct rect){ track.x - 1, track.y - 1, 1, track.h + 2 },
	    theme.groove);
	raised(s, r, bend(r.w / 2.0f), c->dragging ? theme.accent_top :
	    theme.button_top, c->dragging ? theme.accent :
	    theme.button_bottom, c->dragging ? theme.accent_edge :
	    theme.button_edge, 0, false);
	for (i = -1; i < 2 && r.h > 24; i++) {
		int y = r.y + r.h / 2 + i * 3;

		fill(s, (struct rect){ r.x + 3, y, r.w - 6, 1 }, 0x60000000);
		fill(s, (struct rect){ r.x + 3, y + 1, r.w - 6, 1 },
		    0x60ffffff);
	}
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

enum { ROW = 34, CONTROL = 24 };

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
	if (u->w != NULL && (u->hot != u->was_hot || u->active !=
	    u->was_active))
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
		u->y += 8;
	if (u->s != NULL) {
		int end = steel_text(u->s, u->x, u->y + 17, title, 14,
		    TEXT_BOLD, theme.ink);

		groove_draw(u->s, end + 10, u->y + 12, u->x + u->width - end -
		    10);
	}
	u->y += 27;
}

void
ui_label(struct ui *u, const char *label, int h)
{
	if (u->s != NULL)
		steel_text(u->s, u->x, u->y + h / 2 + 5, label, 14, 0,
		    theme.ink);
}

bool
ui_switch(struct ui *u, const char *label, int *value)
{
	struct rect r = { u->x + u->width - 46, u->y + 6, 46, 22 };
	int state = ui_touch(u, (struct rect){ u->x, u->y, u->width, ROW });

	if (state & UI_CLICK)
		*value = !*value;
	if (u->s != NULL) {
		float round = bend(11);

		ui_label(u, label, ROW);
		round_fill(u->s, r, round, round, *value ? theme.accent_bottom :
		    theme.trough, *value ? theme.accent_top : theme.trough);
		sunken(u->s, r, round, *value ? theme.accent_edge : theme.rim,
		    theme.lip, 0x50);
		raised(u->s, (struct rect){ r.x + (*value ? 23 : 0), r.y, 23,
		    22 }, round, theme.button_top, state & UI_HOT ?
		    theme.button_over : theme.button_bottom,
		    theme.button_edge, 0, false);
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
	x = u->x + u->width - all;
	r = (struct rect){ x, u->y + 5, all, CONTROL };
	if (u->s != NULL) {
		ui_label(u, label, ROW);
		raised_draw(u->s, r, bend(7), 0, BUTTON_PLAIN);
	}
	for (i = 0; i < n; i++) {
		struct rect part = { x, r.y, wide[i], r.h };
		int state = ui_touch(u, part);

		if (state & UI_CLICK)
			*value = i;
		if (u->s != NULL) {
			bool on = *value == i;

			/* The one that's chosen is pressed in. */
			if (on) {
				accent_fill(u->s, part, false);
				sunken(u->s, part, settings.shape ==
				    SHAPE_SQUARE ? 0 : small_corner(part, 6),
				    theme.accent_edge, 0, 0x50);
			} else {
				if (state & UI_HOT)
					fill(u->s, (struct rect){ x + 1, r.y +
					    1, wide[i] - 2, r.h - 2 },
					    0x40000000 | (theme.accent &
					    0xffffff));
				if (i + 1 < n && *value != i + 1)
					fill(u->s, (struct rect){ x + wide[i] -
					    1, r.y + 1, 1, r.h - 2 },
					    theme.groove);
			}
			text(u->s, x + 12, r.y + 17, options[i], 14, 0, on ?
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
	struct rect r = { u->x + u->width - 196, u->y + 5, 196, 24 };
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
		round_fill(u->s, track, bend(3), bend(3), theme.trough,
		    theme.trough);
		round_fill(u->s, (struct rect){ track.x, track.y, x - r.x,
		    track.h }, bend(3), bend(3), theme.accent_top,
		    theme.accent_bottom);
		sunken(u->s, track, bend(3), theme.rim, theme.lip, 0x40);
		raised_draw(u->s, (struct rect){ x - 7, r.y + 2, 14, 20 },
		    bend(7), state & (UI_HOT | UI_DOWN) ? UI_HOT : 0,
		    BUTTON_PLAIN);
		if (unit != NULL) {
			snprintf(buf, sizeof(buf), "%d%s", *value, unit);
			steel_text(u->s, r.x - 14 - text_width(buf, 13, 0),
			    r.y + 17, buf, 13, 0, theme.soft);
		}
	}
	u->y += ROW;
	return *value != was;
}

bool
ui_button(struct ui *u, struct rect r, const char *label, int kind)
{
	int state = ui_touch(u, r);

	if (u->s != NULL)
		button_draw(u->s, r, label, state & UI_HOT ? state : 0, kind);
	return state & UI_CLICK;
}

int
text_lines(struct surface *s, int x, int y, int w, const char *str, int size,
    uint32_t color)
{
	char line[200], word[80];
	int high = 0, n;

	line[0] = '\0';
	for (;;) {
		n = (int)strcspn(str, " ");
		n = n > (int)sizeof(word) - 1 ? (int)sizeof(word) - 1 : n;
		memcpy(word, str, n);
		word[n] = '\0';
		if (line[0] != '\0') {
			char both[sizeof(line) + sizeof(word)];

			snprintf(both, sizeof(both), "%s %s", line, word);
			if (n > 0 && strlen(both) < sizeof(line) &&
			    text_width(both, size, 0) <= w) {
				memcpy(line, both, strlen(both) + 1);
				n = -n;
			}
		}
		if (n >= 0) {
			if (line[0] != '\0') {
				high += size + 6;
				if (s != NULL)
					steel_text(s, x, y + high - 6, line,
					    size, 0, color);
			}
			if (n == 0)
				return high;
			memcpy(line, word, n + 1);
		}
		str += abs(n);
		str += *str == ' ';
	}
}
