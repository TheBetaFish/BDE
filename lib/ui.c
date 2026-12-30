/* SPDX-License-Identifier: 0BSD */
/* Buttons, fields and lists for apps. bde.h tells how to use them. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bde.h"

enum { PARTS = 64, LONGEST = 4096 };

/* What's kept of a field or a list from one time to the next */
struct part {
	const void *id;
	int at, mark;		/* a field's cursor, and where the selection
				 * began */
	int shift;		/* how far it's scrolled */
};

struct bde_ui {
	struct bde_window *w;
	struct bde_image *image;	/* NULL: this time it's an event */
	struct bde_event e;
	const struct bde_look *look;
	const void *focus, *active, *hot, *was_hot;
	int hot_row, was_row;
	int x, y;			/* the mouse, or -1 */
	const void *first, *last, *field;	/* to go around with Tab */
	int tab;			/* 1 on, -1 back, 0 done */
	bool take;
	bool used;			/* it may look different now */
	int grip;			/* where a scroll bar was taken */
	struct part parts[PARTS];
	int nparts;
};

struct bde_ui *
bde_ui_new(struct bde_window *w)
{
	struct bde_ui *u = calloc(1, sizeof(*u));

	if (u != NULL) {
		u->w = w;
		u->x = u->y = -1;
	}
	return u;
}

void
bde_ui_free(struct bde_ui *u)
{
	free(u);
}

struct bde_image *
bde_ui_image(struct bde_ui *u)
{
	return u->image;
}

bool
bde_ui_begin(struct bde_ui *u, const struct bde_event *e)
{
	if (e->window != u->w || e->window == NULL)
		return false;
	u->image = NULL;
	u->used = false;
	switch (e->type) {
	case BDE_DRAW:
		u->image = e->image;
		break;
	case BDE_MOUSE_DOWN:
	case BDE_MOUSE_UP:
	case BDE_MOUSE_MOVE:
	case BDE_WHEEL:
		u->x = e->x;
		u->y = e->y;
		break;
	case BDE_MOUSE_LEAVE:
		u->x = u->y = -1;
		break;
	case BDE_KEY:
	case BDE_PASTED:
		break;
	default:
		return false;
	}
	u->e = *e;
	u->look = bde_look(bde_of(u->w));
	u->was_hot = u->hot;
	u->was_row = u->hot_row;
	u->hot = NULL;
	u->hot_row = -1;
	u->first = u->last = u->field = NULL;
	u->take = false;
	u->tab = e->type == BDE_KEY && e->key == '\t' && !(e->mods & (BDE_CTRL |
	    BDE_ALT)) ? e->mods & BDE_SHIFT ? -1 : 1 : 0;
	bde_plate(u->image, u->look, 0, 0, bde_width(u->w), bde_height(u->w));
	return true;
}

void
bde_ui_end(struct bde_ui *u)
{
	if (u->tab != 0)
		u->focus = u->tab > 0 ? u->first : u->last;
	if (u->focus == NULL && u->field != NULL) {
		u->focus = u->field;
		u->used = true;
	}
	if (u->e.type == BDE_MOUSE_UP)
		u->active = NULL;
	if (u->used || u->hot != u->was_hot || u->hot_row != u->was_row ||
	    (u->image == NULL && u->e.type != BDE_MOUSE_MOVE))
		bde_redraw(u->w);
	u->image = NULL;
}

/* ---- What they have in common ---- */

static struct part *
part_of(struct bde_ui *u, const void *id)
{
	int i;

	for (i = 0; i < u->nparts; i++)
		if (u->parts[i].id == id)
			return &u->parts[i];
	if (u->nparts < PARTS)
		i = u->nparts++;
	else
		i = PARTS - 1;
	u->parts[i] = (struct part){ .id = id };
	return &u->parts[i];
}

/* Buttons are told apart by their place and what's on them. */
static const void *
name_id(const char *label, int x, int y)
{
	uintptr_t h = 5381 + (uintptr_t)x * 7919 + (uintptr_t)y * 104729;

	while (*label != '\0')
		h = h * 33 + (unsigned char)*label++;
	return (const void *)(h | 1);
}

static bool
inside(struct bde_ui *u, int x, int y, int w, int h)
{
	return u->x >= x && u->y >= y && u->x < x + w && u->y < y + h;
}

/* Takes part in going around with Tab. True if it has the keys. */
static bool
focusable(struct bde_ui *u, const void *id)
{
	if (u->tab > 0) {
		if (u->take) {
			u->focus = id;
			u->tab = 0;
			u->take = false;
		} else if (u->focus == id)
			u->take = true;
	} else if (u->tab < 0 && u->focus == id && u->last != NULL) {
		u->focus = u->last;
		u->tab = 0;
	}
	if (u->first == NULL)
		u->first = id;
	u->last = id;
	return u->focus == id;
}

/* True when it was clicked: pressed and let go on it. */
static bool
clicked(struct bde_ui *u, const void *id, int x, int y, int w, int h)
{
	bool on = inside(u, x, y, w, h);

	if (on && (u->active == NULL || u->active == id))
		u->hot = id;
	if (on && u->e.type == BDE_MOUSE_DOWN && u->e.button == 1) {
		u->active = u->focus = id;
		return false;
	}
	return on && u->e.type == BDE_MOUSE_UP && u->e.button == 1 &&
	    u->active == id;
}

/* The key that does what a click does */
static bool
pressed(struct bde_ui *u, bool focus)
{
	return focus && u->e.type == BDE_KEY && (u->e.key == ' ' || u->e.key ==
	    '\r') && !u->e.repeats;
}

/* How wide the first n bytes are */
static int
width_to(const char *s, int n, int size, int style)
{
	char buf[LONGEST];

	n = n < LONGEST ? n : LONGEST - 1;
	memcpy(buf, s, n);
	buf[n] = '\0';
	return bde_text_width(buf, size, style);
}

static int
step(const char *s, int at, int by)
{
	do
		at += by;
	while (at > 0 && ((unsigned char)s[at] & 0xc0) == 0x80);
	return at;
}

/* ---- The simple ones ---- */

void
bde_ui_label(struct bde_ui *u, int x, int y, int w, const char *str, int size,
    int style, uint32_t color)
{
	char buf[LONGEST + 4];
	int n = (int)strlen(str), lo = 0, hi, mid;

	if (u->image == NULL || w <= 0)
		return;
	n = n < LONGEST ? n : LONGEST - 1;
	if (width_to(str, n, size, style) <= w) {
		bde_text(u->image, x, y, str, size, style, color);
		return;
	}
	hi = n;
	w -= bde_text_width("\xe2\x80\xa6", size, style);
	while (lo < hi) {
		mid = (lo + hi + 1) / 2;
		if (width_to(str, mid, size, style) <= w)
			lo = mid;
		else
			hi = mid - 1;
	}
	while (lo > 0 && ((unsigned char)str[lo] & 0xc0) == 0x80)
		lo--;
	memcpy(buf, str, lo);
	strcpy(buf + lo, "\xe2\x80\xa6");
	bde_text(u->image, x, y, buf, size, style, color);
}

static bool
button(struct bde_ui *u, int x, int y, int w, const char *label, bool main)
{
	const void *id = name_id(label, x, y);
	bool focus = focusable(u, id);
	bool click = clicked(u, id, x, y, w, BDE_UI_HIGH);

	bde_button(u->image, u->look, x, y, w, BDE_UI_HIGH, label, u->hot ==
	    id, main);
	if (focus)
		bde_outline(u->image, x + 2, y + 2, w - 4, BDE_UI_HIGH - 4, 4,
		    1, main ? 0xb0ffffff : u->look->accent);
	return click || pressed(u, focus);
}

bool
bde_ui_button(struct bde_ui *u, int x, int y, int w, const char *label)
{
	return button(u, x, y, w, label, false);
}

bool
bde_ui_main(struct bde_ui *u, int x, int y, int w, const char *label)
{
	return button(u, x, y, w, label, true);
}

/* Things that could be this round are less so if the user likes it square. */
static float
bend(const struct bde_look *l, float most)
{
	return most < l->round ? most : l->round;
}

static uint32_t
mix_half(uint32_t a, uint32_t b)
{
	return (((a & 0xfefefefe) >> 1) + ((b & 0xfefefefe) >> 1)) | 0xff000000;
}

static void
box_draw(struct bde_ui *u, int x, int y, bool on, bool light)
{
	const struct bde_look *l = u->look;

	bde_round(u->image, x, y, 18, 18, bend(l, 4), on ? l->accent :
	    l->field, on ? l->accent : l->field);
	bde_outline(u->image, x, y, 18, 18, bend(l, 4), 1, light ? 0xffffffff :
	    on ? l->accent : l->dark ? l->soft : l->button_edge);
	if (on) {
		bde_line(u->image, x + 4.5f, y + 9.5f, x + 7.5f, y + 12.5f, 2,
		    0xffffffff);
		bde_line(u->image, x + 7.5f, y + 12.5f, x + 13.5f, y + 5.5f, 2,
		    0xffffffff);
	}
}

bool
bde_ui_check(struct bde_ui *u, int x, int y, const char *label, bool *on)
{
	int w = 28 + bde_text_width(label, 14, 0);
	bool focus = focusable(u, on);
	bool change = clicked(u, on, x, y, w, 22) || pressed(u, focus);

	if (change)
		*on = !*on;
	box_draw(u, x, y + 2, *on, false);
	if (focus || u->hot == on)
		bde_outline(u->image, x, y + 2, 18, 18, bend(u->look, 4), 2,
		    u->look->accent);
	bde_text(u->image, x + 27, y + 16, label, 14, 0, u->look->ink);
	return change;
}

bool
bde_ui_slider(struct bde_ui *u, int x, int y, int w, float *at)
{
	const struct bde_look *l = u->look;
	bool focus = focusable(u, at);
	float was = *at, v = was;
	int room = w - 18, k;

	clicked(u, at, x, y, w, 22);
	if (u->active == at && u->x >= 0 && (u->e.type == BDE_MOUSE_DOWN ||
	    u->e.type == BDE_MOUSE_MOVE) && room > 0)
		v = (float)(u->e.x - x - 9) / room;
	if (focus && u->e.type == BDE_KEY)
		v += u->e.key == BDE_RIGHT ? 0.05f : u->e.key == BDE_LEFT ?
		    -0.05f : 0;
	v = v < 0 ? 0 : v > 1 ? 1 : v;
	k = x + (int)(v * room);
	bde_round(u->image, x, y + 8, w, 6, bend(l, 3), l->paper_other,
	    l->paper_other);
	bde_round(u->image, x, y + 8, k - x + 9, 6, bend(l, 3), l->accent,
	    l->accent);
	bde_well(u->image, l, x, y + 8, w, 6);
	bde_button(u->image, l, k + 2, y + 1, 14, 20, "", u->hot == at,
	    false);
	if (focus)
		bde_outline(u->image, k + 2, y + 1, 14, 20, bend(l, 9), 2,
		    l->accent);
	*at = v;
	return v != was;
}

/* ---- A line to type in ---- */

static void
cut(char *text, struct part *p)
{
	int a = p->at < p->mark ? p->at : p->mark;
	int b = p->at < p->mark ? p->mark : p->at;

	memmove(text + a, text + b, strlen(text + b) + 1);
	p->at = p->mark = a;
}

/* Put this in where the cursor is, in place of what's selected. */
static void
insert(char *text, size_t room, struct part *p, const char *s, size_t n)
{
	size_t len, i;

	cut(text, p);
	len = strlen(text);
	if (len + n + 1 > room) {
		n = room - len - 1;
		while (n > 0 && ((unsigned char)s[n] & 0xc0) == 0x80)
			n--;
	}
	memmove(text + p->at + n, text + p->at, len - p->at + 1);
	for (i = 0; i < n; i++)
		text[p->at + i] = (unsigned char)s[i] < ' ' ? ' ' : s[i];
	p->at += (int)n;
	p->mark = p->at;
}

static void
copy(struct bde_ui *u, const char *text, const struct part *p)
{
	int a = p->at < p->mark ? p->at : p->mark;
	int n = p->at < p->mark ? p->mark - a : p->at - a;
	char *s = n > 0 ? malloc(n + 1) : NULL;

	if (s == NULL)
		return;
	memcpy(s, text + a, n);
	s[n] = '\0';
	bde_copy(u->w, s);
	free(s);
}

static int
put_utf8(char *s, uint32_t c)
{
	if (c < 0x80) {
		s[0] = (char)c;
		return 1;
	}
	if (c < 0x800) {
		s[0] = (char)(0xc0 | c >> 6);
		s[1] = (char)(0x80 | (c & 63));
		return 2;
	}
	s[0] = (char)(0xe0 | c >> 12);
	s[1] = (char)(0x80 | (c >> 6 & 63));
	s[2] = (char)(0x80 | (c & 63));
	return 3;
}

static int
field_key(struct bde_ui *u, char *text, size_t room, struct part *p)
{
	const struct bde_event *e = &u->e;
	int len = (int)strlen(text), to = -1;
	bool some = p->at != p->mark;
	char s[4];

	if (e->mods & BDE_CTRL) {
		switch (e->plain) {
		case 'a':
			p->mark = 0;
			p->at = len;
			break;
		case 'c':
			copy(u, text, p);
			break;
		case 'x':
			copy(u, text, p);
			cut(text, p);
			return some ? BDE_UI_CHANGED : 0;
		case 'v':
			bde_paste(u->w);
			break;
		}
		return 0;
	}
	if (e->mods & (BDE_ALT | BDE_SUPER))
		return 0;
	switch (e->key) {
	case '\r':
		return BDE_UI_ENTER;
	case BDE_LEFT:
		to = p->at > 0 ? step(text, p->at, -1) : 0;
		break;
	case BDE_RIGHT:
		to = p->at < len ? step(text, p->at, 1) : len;
		break;
	case BDE_HOME:
		to = 0;
		break;
	case BDE_END:
		to = len;
		break;
	case 127:
	case BDE_DELETE:
		if (!some && e->key == 127 && p->at > 0)
			p->mark = step(text, p->at, -1);
		else if (!some && e->key == BDE_DELETE && p->at < len)
			p->mark = step(text, p->at, 1);
		some = p->at != p->mark;
		cut(text, p);
		return some ? BDE_UI_CHANGED : 0;
	default:
		if (e->key < ' ' || e->key >= 0x10000)
			return 0;
		insert(text, room, p, s, put_utf8(s, e->key));
		return BDE_UI_CHANGED;
	}
	/* Without shift, the arrows go to an end of what's selected. */
	if (!(e->mods & BDE_SHIFT) && some && (e->key == BDE_LEFT || e->key ==
	    BDE_RIGHT))
		to = (e->key == BDE_LEFT) == (p->at < p->mark) ? p->at :
		    p->mark;
	p->at = to;
	if (!(e->mods & BDE_SHIFT))
		p->mark = to;
	return 0;
}

static int
place_at(const char *text, int x)
{
	int at = 0, next, w = 0, len = (int)strlen(text);

	while (at < len) {
		int more;

		next = step(text, at, 1);
		more = width_to(text, next, 14, 0);
		if (x < (w + more) / 2)
			break;
		at = next;
		w = more;
	}
	return at;
}

int
bde_ui_field(struct bde_ui *u, int x, int y, int w, char *text, size_t room,
    const char *hint)
{
	const struct bde_look *l = u->look;
	struct part *p = part_of(u, text);
	bool focus = focusable(u, text);
	int len = (int)strlen(text), result = 0, cursor, in = w - 18;
	struct bde_image part;

	if (u->field == NULL)
		u->field = text;
	/* The app may have changed it. */
	p->at = p->at > len ? len : p->at;
	p->mark = p->mark > len ? len : p->mark;
	clicked(u, text, x, y, w, BDE_UI_HIGH);
	if (u->active == text && (u->e.type == BDE_MOUSE_DOWN || u->e.type ==
	    BDE_MOUSE_MOVE)) {
		if (u->e.type == BDE_MOUSE_DOWN && u->e.clicks == 2) {
			p->mark = 0;
			p->at = len;
			u->active = NULL;
		} else {
			p->at = place_at(text, u->e.x - x - 9 + p->shift);
			if (u->e.type == BDE_MOUSE_DOWN)
				p->mark = p->at;
		}
		u->used = true;
	} else if (focus && u->e.type == BDE_KEY)
		result = field_key(u, text, room, p);
	else if (focus && u->e.type == BDE_PASTED) {
		insert(text, room, p, u->e.text, strcspn(u->e.text, "\r\n"));
		result = BDE_UI_CHANGED;
	}
	if (u->image == NULL)
		return result;

	cursor = width_to(text, p->at, 14, 0);
	if (cursor - p->shift > in)
		p->shift = cursor - in;
	if (cursor < p->shift)
		p->shift = cursor;
	bde_round(u->image, x, y, w, BDE_UI_HIGH, bend(l, 5), l->field,
	    l->field);
	bde_well(u->image, l, x, y, w, BDE_UI_HIGH);
	if (focus)
		bde_outline(u->image, x, y, w, BDE_UI_HIGH, bend(l, 3), 2,
		    l->accent);
	/* Only what's in the field is seen. */
	part = *u->image;
	if (x < 0 || y < 0 || x + 5 >= part.w || w <= 10)
		return result;
	part.px += x + 5;
	part.w = part.w - x - 5 < w - 10 ? part.w - x - 5 : w - 10;
	if (p->at != p->mark && focus) {
		int other = width_to(text, p->mark, 14, 0);
		int a = cursor < other ? cursor : other;
		int b = cursor < other ? other : cursor;

		bde_fill(&part, 4 + a - p->shift, y + 5, b - a, BDE_UI_HIGH -
		    10, l->hover);
	}
	if (text[0] == '\0' && hint != NULL)
		bde_text(&part, 6, y + 19, hint, 14, 0, l->soft);
	bde_text(&part, 4 - p->shift, y + 19, text, 14, 0, l->ink);
	if (focus)
		bde_fill(&part, 4 + cursor - p->shift, y + 6, 2, BDE_UI_HIGH -
		    12, l->accent);
	return result;
}

/* ---- Lists ---- */

int
bde_ui_list(struct bde_ui *u, int x, int y, int w, int h,
    const struct bde_row *rows, int n, int *selected)
{
	const struct bde_look *l = u->look;
	struct part *p = part_of(u, selected);
	bool focus = focusable(u, selected), bar;
	int most = n * BDE_UI_ROW + 2 - h, result = 0, i, was = *selected, to;
	int page = h / BDE_UI_ROW - 1, length = 0, top = 0, bw;
	const void *grip = (const char *)selected + 1;
	struct bde_image part;

	most = most < 0 ? 0 : most;
	bar = most > 0;
	bw = w - (bar ? 13 : 0);
	if (bar) {
		length = h * h / (n * BDE_UI_ROW + 2);
		length = length < 24 ? 24 : length;
	}
	if (u->e.type == BDE_WHEEL && inside(u, x, y, w, h))
		p->shift -= (int)(u->e.wheel * 3 * BDE_UI_ROW);
	if (bar) {
		top = p->shift * (h - 4 - length) / most;
		if (u->e.type == BDE_MOUSE_DOWN && u->e.button == 1 &&
		    inside(u, x + bw, y, 13, h)) {
			u->active = grip;
			u->grip = u->y - y - 2 - top;
			if (u->grip < 0 || u->grip > length)
				u->grip = length / 2;
		}
		if (u->active == grip && (u->e.type == BDE_MOUSE_DOWN ||
		    u->e.type == BDE_MOUSE_MOVE) && h - 4 - length > 0) {
			p->shift = (u->e.y - y - 2 - u->grip) * most / (h - 4 -
			    length);
			u->used = true;
		}
	}
	clicked(u, selected, x, y, bw, h);
	p->shift = p->shift > most ? most : p->shift < 0 ? 0 : p->shift;
	i = u->hot == selected ? (u->y - y - 1 + p->shift) / BDE_UI_ROW : -1;
	if (i >= n)
		i = -1;
	if (i >= 0)
		u->hot_row = i;
	if (u->e.type == BDE_MOUSE_DOWN && u->e.button == 1 && u->active ==
	    selected) {
		*selected = i;
		if (i >= 0 && rows[i].box != 0 && u->x < x + 30)
			result |= BDE_UI_MARKED;
		else if (i >= 0 && u->e.clicks == 2)
			result |= BDE_UI_ENTER;
	}
	if (focus && u->e.type == BDE_KEY && n > 0) {
		to = *selected;
		switch (u->e.key) {
		case BDE_UP:
			to = to < 0 ? n - 1 : to - 1;
			break;
		case BDE_DOWN:
			to++;
			break;
		case BDE_PAGE_UP:
			to -= page;
			break;
		case BDE_PAGE_DOWN:
			to += page;
			break;
		case BDE_HOME:
			to = 0;
			break;
		case BDE_END:
			to = n - 1;
			break;
		case ' ':
			if (to >= 0 && to < n && rows[to].box != 0)
				result |= BDE_UI_MARKED;
			break;
		case '\r':
			if (to >= 0 && to < n)
				result |= BDE_UI_ENTER;
			break;
		}
		if (to != *selected) {
			to = to < 0 ? 0 : to >= n ? n - 1 : to;
			*selected = to;
			if (to * BDE_UI_ROW < p->shift)
				p->shift = to * BDE_UI_ROW;
			if ((to + 1) * BDE_UI_ROW + 2 - h > p->shift)
				p->shift = (to + 1) * BDE_UI_ROW + 2 - h;
		}
	}
	if (*selected != was)
		result |= BDE_UI_CHANGED;
	if (u->image == NULL || x < 0 || y < 0 || w < 3 || h < 3)
		return result;

	bde_fill(u->image, x, y, w, h, l->paper);
	/* Rows that are half in are cut off. */
	part = *u->image;
	if (x + 1 >= part.w || y + 1 >= part.h)
		return result;
	part.px += (size_t)(y + 1) * part.stride + x + 1;
	part.w = part.w - x - 1 < bw - 2 ? part.w - x - 1 : bw - 2;
	part.h = part.h - y - 1 < h - 2 ? part.h - y - 1 : h - 2;
	u->image = &part;
	for (i = p->shift / BDE_UI_ROW; i < n && i * BDE_UI_ROW - p->shift < h;
	    i++) {
		int ry = i * BDE_UI_ROW - p->shift, tx = 10, right = part.w -
		    10;
		bool on = i == *selected;
		uint32_t ink = on ? 0xffffffff : rows[i].box == 2 ? l->soft :
		    l->ink;

		bde_fill(&part, 0, ry, part.w, BDE_UI_ROW, on ? l->accent :
		    u->hot_row == i && u->hot == selected ? l->hover : i % 2 ?
		    l->paper_other : l->paper);
		if (rows[i].box != 0) {
			box_draw(u, 8, ry + 3, rows[i].box == 2, on);
			tx = 34;
		}
		if (rows[i].more != NULL) {
			right -= bde_text_width(rows[i].more, 13, 0);
			bde_text(&part, right, ry + 17, rows[i].more, 13, 0,
			    on ? 0xffffffff : l->soft);
			right -= 10;
		}
		bde_ui_label(u, tx, ry + 17, right - tx, rows[i].text, 14, 0,
		    ink);
	}
	u->image = u->e.image;
	if (bar) {
		top = p->shift * (h - 4 - length) / most;
		bde_fill(u->image, x + bw + 1, y + 1, 11, h - 2, mix_half(
		    l->line, l->soft));
		bde_button(u->image, l, x + bw + 2, y + 2 + top, 10, length,
		    "", u->active == grip, u->active == grip);
	}
	bde_well(u->image, l, x, y, w, h);
	return result;
}
