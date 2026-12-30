/* SPDX-License-Identifier: 0BSD */
/* Paint: drawing with the mouse. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "look.h"

enum { SIDE = 92, UNDOS = 24, COLORS = 16 };
enum tool { BRUSH, ERASER, LINE, BOX, OVAL, FILL, PICK, TOOLS };

static const char *const tool_names[TOOLS] = { "Brush", "Eraser", "Line",
	"Box", "Oval", "Fill", "Pick" };
static const uint32_t colors[COLORS] = { 0xff000000, 0xff5a5f66, 0xff9aa1a8,
	0xffffffff, 0xffd03a30, 0xffe8792a, 0xfff2c21e, 0xff8a5a2b, 0xff2f8a3a,
	0xff7ed957, 0xff14808a, 0xff63c5f2, 0xff1f5fd0, 0xff1c2a6a, 0xff7a3fbf,
	0xfff078b0 };

struct paint {
	struct surface *canvas;
	struct surface *undo[UNDOS], *before;	/* before: a shape's start */
	int nundo, redo;		/* redo: how many can be redone */
	char path[PATH_MAX];		/* where it was saved */
	enum tool tool;
	uint32_t color;
	int size;
	bool drawing, changed;
	float x, y, x0, y0;
	struct ui ui;
	unsigned asking;
};

/* How big the drawing is shown: smaller if it doesn't fit. */
static struct rect
shown(struct window *w)
{
	struct paint *p = w->data;
	int room_w = w->w - SIDE - 20, room_h = w->h - 20;
	float sx = (float)room_w / p->canvas->w;
	float sy = (float)room_h / p->canvas->h, k = sx < sy ? sx : sy;
	int pw, ph;

	k = k > 1 ? 1 : k;
	pw = (int)(p->canvas->w * k);
	ph = (int)(p->canvas->h * k);
	return (struct rect){ SIDE + 10 + (room_w - pw) / 2, 10 + (room_h -
	    ph) / 2, pw < 1 ? 1 : pw, ph < 1 ? 1 : ph };
}

static struct surface *
copy_of(struct surface *s)
{
	struct surface *c = surface_new(s->w, s->h);

	if (c != NULL)
		blit_opaque(c, s, (struct rect){ 0, 0, s->w, s->h }, 0, 0);
	return c;
}

static void
paint_title(struct window *w)
{
	struct paint *p = w->data;
	char buf[128];

	snprintf(buf, sizeof(buf), "%s%.100s", p->changed ? "* " : "",
	    p->path[0] != '\0' ? base_name(p->path) : "New Drawing");
	window_title(w, buf);
}

/* Remember how it looks now, before it's changed. */
static void
remember(struct window *w)
{
	struct paint *p = w->data;
	int i;

	for (i = p->nundo; i < p->nundo + p->redo; i++) {
		surface_free(p->undo[i]);
		p->undo[i] = NULL;
	}
	p->redo = 0;
	if (p->nundo == UNDOS) {
		surface_free(p->undo[0]);
		memmove(p->undo, p->undo + 1, (UNDOS - 1) * sizeof(*p->undo));
		p->undo[UNDOS - 1] = NULL;
		p->nundo--;
	}
	p->undo[p->nundo] = copy_of(p->canvas);
	if (p->undo[p->nundo] != NULL)
		p->nundo++;
	p->changed = true;
	paint_title(w);
}

/* Both ways, the drawing changes places with what was remembered. */
static void
paint_undo(struct window *w, bool again)
{
	struct paint *p = w->data;
	struct surface *now = p->canvas;
	int at;

	if (p->drawing || (again ? p->redo == 0 : p->nundo == 0))
		return;
	at = again ? p->nundo++ : --p->nundo;
	p->redo += again ? -1 : 1;
	p->canvas = p->undo[at];
	p->undo[at] = now;
	p->changed = true;
	paint_title(w);
	window_dirty(w);
}

/* The edges of what's drawn are soft: they're a mix of what's on both sides.
 * Where one side was filled, its part of the mix has to change as well. */
static void
soften(struct surface *s, uint8_t *filled, uint32_t from, uint32_t to)
{
	static const int dirs[4][2] = { { 1, 0 }, { -1, 0 }, { 0, 1 },
	    { 0, -1 } };
	int x, y, d, k, c, i;

	for (i = 0; i < s->w * s->h * 4; i++) {
		int most = 0, at = 0;
		uint32_t other;

		x = i / 4 % s->w;
		y = i / 4 / s->w;
		d = i % 4;
		if (filled[i / 4] != 1)
			continue;
		/* Three steps from here it's what's on the other side. */
		if (x + 3 * dirs[d][0] < 0 || x + 3 * dirs[d][0] >= s->w || y +
		    3 * dirs[d][1] < 0 || y + 3 * dirs[d][1] >= s->h ||
		    filled[(y + dirs[d][1]) * s->w + x + dirs[d][0]] != 0)
			continue;
		other = s->px[(size_t)(y + 3 * dirs[d][1]) * s->stride + x +
		    3 * dirs[d][0]];
		for (c = 0; c < 24; c += 8) {
			int far = abs((int)(from >> c & 255) - (int)(other >>
			    c & 255));

			if (far > most) {
				most = far;
				at = c;
			}
		}
		for (k = 1; k < 3 && most > 0; k++) {
			int n = (y + k * dirs[d][1]) * s->w + x + k *
			    dirs[d][0];
			uint32_t *p = &s->px[(size_t)(y + k * dirs[d][1]) *
			    s->stride + x + k * dirs[d][0]];
			int part = ((int)(*p >> at & 255) - (int)(other >> at &
			    255)) * 100 / ((int)(from >> at & 255) -
			    (int)(other >> at & 255));

			if (filled[n] != 0 || part <= 0 || part > 100)
				break;
			/* Something else that only looks a bit like it? */
			for (c = 0; c < 24; c += 8)
				if (abs((int)(mix(other, from, part, 100) >> c
				    & 255) - (int)(*p >> c & 255)) > 6)
					break;
			if (c < 24)
				break;
			*p = mix(other, to, part, 100);
			filled[n] = 2;
		}
	}
}

static void
flood(struct surface *s, int x, int y, uint32_t to)
{
	uint8_t *filled = calloc(s->w, s->h);
	uint32_t from = s->px[(size_t)y * s->stride + x];
	int *todo, n = 0, room = 4096;

	todo = malloc(2 * room * sizeof(*todo));
	if (from == to || todo == NULL || filled == NULL) {
		free(todo);
		free(filled);
		return;
	}
	todo[n++] = x;
	todo[n++] = y;
	/* Whole lines at a time, noting where lines above and below begin. */
	while (n > 0) {
		uint32_t *row;
		int dir;

		y = todo[--n];
		x = todo[--n];
		row = s->px + (size_t)y * s->stride;
		if (row[x] != from)
			continue;
		while (x > 0 && row[x - 1] == from)
			x--;
		for (bool up = false, down = false; x < s->w && row[x] == from;
		    x++) {
			row[x] = to;
			filled[(size_t)y * s->w + x] = 1;
			for (dir = -1; dir <= 1; dir += 2) {
				bool *was = dir < 0 ? &up : &down, is;
				int yy = y + dir;

				is = yy >= 0 && yy < s->h && s->px[(size_t)yy *
				    s->stride + x] == from;
				if (is && !*was) {
					if (n + 2 > 2 * room) {
						int *more = realloc(todo, 4 *
						    room * sizeof(*todo));

						if (more == NULL) {
							free(todo);
							free(filled);
							return;
						}
						todo = more;
						room *= 2;
					}
					todo[n++] = x;
					todo[n++] = yy;
				}
				*was = is;
			}
		}
	}
	free(todo);
	soften(s, filled, from, to);
	free(filled);
}

static void
stroke(struct paint *p, float x, float y)
{
	struct surface *s = p->canvas;
	uint32_t c = p->tool == ERASER ? 0xffffffff : p->color;
	float size = p->tool == ERASER ? p->size * 2.5f : p->size;
	float cx = (p->x0 + x) / 2, cy = (p->y0 + y) / 2;
	float rx = fabsf(x - p->x0) / 2, ry = fabsf(y - p->y0) / 2;
	int i, n;

	if (p->tool == BRUSH || p->tool == ERASER) {
		line(s, p->x, p->y, x + 0.01f, y, size, c);
		return;
	}
	/* A shape is drawn anew over what was there before it. */
	if (p->before == NULL)
		return;
	blit_opaque(s, p->before, (struct rect){ 0, 0, s->w, s->h }, 0, 0);
	if (p->tool == LINE)
		line(s, p->x0, p->y0, x + 0.01f, y, size, c);
	else if (p->tool == BOX) {
		line(s, p->x0, p->y0, x + 0.01f, p->y0, size, c);
		line(s, x, p->y0, x, y + 0.01f, size, c);
		line(s, x, y, p->x0 + 0.01f, y, size, c);
		line(s, p->x0, y, p->x0, p->y0 + 0.01f, size, c);
	} else {
		n = 24 + (int)(rx + ry) / 3;
		for (i = 0; i < n; i++) {
			float a = (float)M_PI * 2 * i / n;
			float b = (float)M_PI * 2 * (i + 1) / n;

			line(s, cx + rx * cosf(a), cy + ry * sinf(a), cx + rx *
			    cosf(b), cy + ry * sinf(b), size, c);
		}
	}
}

/* ---- Saving ---- */

static bool
paint_save(struct window *w)
{
	struct paint *p = w->data;
	char folder[PATH_MAX];

	if (p->path[0] == '\0') {
		pictures_folder(folder, sizeof(folder));
		if (!free_name(p->path, sizeof(p->path), folder,
		    "Drawing.png")) {
			p->path[0] = '\0';
			return false;
		}
	}
	if (!png_save(p->path, p->canvas)) {
		toast("It can't be saved as %s", short_path(p->path));
		p->path[0] = '\0';
		return false;
	}
	p->changed = false;
	paint_title(w);
	toast("Saved as %s", short_path(p->path));
	return true;
}

static void
close_answer(unsigned id, const char *answer)
{
	struct window *w = window_find(id);

	if (w != NULL && (answer[0] == '\0' || paint_save(w)))
		window_kill(w);
}

static bool
paint_closing(struct window *w)
{
	struct paint *p = w->data;
	struct window *ask = window_find(p->asking);

	if (!p->changed)
		return true;
	if (ask != NULL)
		window_show(ask);
	else
		p->asking = ask_save(p->path[0] != '\0' ? base_name(p->path) :
		    "this drawing", close_answer, w->id);
	return false;
}

enum { P_SAVE, P_UNDO, P_REDO, P_CLEAR, P_BACKGROUND };

static void
paint_do(unsigned id, int cmd)
{
	struct window *w = window_find(id);
	struct paint *p;

	if (w == NULL)
		return;
	p = w->data;
	if (cmd == P_SAVE)
		paint_save(w);
	else if (cmd == P_UNDO || cmd == P_REDO)
		paint_undo(w, cmd == P_REDO);
	else if (cmd == P_CLEAR) {
		remember(w);
		surface_clear(p->canvas, 0xffffffff);
		window_dirty(w);
	} else if (cmd == P_BACKGROUND && (!p->changed || paint_save(w)) &&
	    p->path[0] != '\0') {
		snprintf(settings.picture, sizeof(settings.picture), "%s",
		    p->path);
		settings.wallpaper = WALL_PICTURE;
		desk_settings();
	}
}

/* ---- The window ---- */

static void
side_do(struct window *w, struct surface *s, const struct mouse *m)
{
	struct paint *p = w->data;
	struct ui *u = &p->ui;
	int i, y = 10, cmd = -1;

	u->w = w;
	ui_begin(u, s, m, 0, 0, SIDE);
	for (i = 0; i < TOOLS; i++) {
		struct rect r = { 8, y, SIDE - 16, 24 };
		int state = ui_touch(u, r);

		if (state & UI_CLICK) {
			p->tool = i;
			window_dirty(w);
		}
		if (s != NULL) {
			bool on = (int)p->tool == i;

			if (on)
				accent_fill(s, r, false);
			else if (state & UI_HOT)
				round_fill(s, r, bend(5), bend(5), theme.hover,
				    theme.hover);
			text(s, r.x + 10, r.y + 17, tool_names[i], 14, 0, on ?
			    0xffffffff : theme.ink);
		}
		y += 25;
	}
	y += 6;
	for (i = 0; i < 4; i++) {
		static const int sizes[4] = { 2, 5, 11, 22 };
		struct rect r = { 8 + i * 19, y, 19, 26 };

		if (ui_touch(u, r) & UI_CLICK) {
			p->size = sizes[i];
			window_dirty(w);
		}
		if (s != NULL) {
			float d = 4 + i * 3.6f;

			if (p->size == sizes[i])
				round_fill(s, r, bend(4), bend(4), theme.hover,
				    theme.hover);
			line(s, r.x + 9.5f, y + 13, r.x + 9.6f, y + 13, d,
			    p->size == sizes[i] ? theme.accent : theme.soft);
		}
	}
	y += 32;
	for (i = 0; i < COLORS; i++) {
		struct rect r = { 8 + i % 4 * 19, y + i / 4 * 19, 17, 17 };

		if (ui_touch(u, r) & UI_CLICK) {
			p->color = colors[i];
			if (p->tool == ERASER || p->tool == PICK)
				p->tool = BRUSH;
			window_dirty(w);
		}
		if (s != NULL) {
			round_fill(s, r, bend(3), bend(3), colors[i], colors[i]);
			round_line(s, r, bend(3), bend(3), 1, theme.button_edge);
		}
	}
	y += 80;
	if (s != NULL) {
		struct rect r = { 8, y, 74, 18 };

		round_fill(s, r, bend(4), bend(4), p->color, p->color);
		round_line(s, r, bend(4), bend(4), 1, theme.button_edge);
	}
	y += 26;
	if (ui_button(u, (struct rect){ 8, y, 74, 25 }, "Undo", false))
		cmd = P_UNDO;
	if (ui_button(u, (struct rect){ 8, y + 29, 74, 25 }, "Clear", false))
		cmd = P_CLEAR;
	if (ui_button(u, (struct rect){ 8, y + 58, 74, 25 }, "Save",
	    p->changed))
		cmd = P_SAVE;
	ui_end(u);
	if (cmd >= 0)
		paint_do(w->id, cmd);
}

static void
paint_paint(struct window *w, struct surface *s)
{
	struct paint *p = w->data;
	struct rect r = shown(w);

	fill(s, (struct rect){ 0, 0, s->w, s->h }, theme.dark ? 0xff14181d :
	    0xffaab1b8);
	blit_stretched(s, p->canvas, r, 255);
	round_line(s, (struct rect){ r.x - 1, r.y - 1, r.w + 2, r.h + 2 }, 0, 0,
	    1, 0x60000000);
	gradient(s, (struct rect){ 0, 0, SIDE - 1, s->h }, theme.panel_top,
	    theme.panel_bottom);
	fill(s, (struct rect){ SIDE - 1, 0, 1, s->h }, theme.line);
	side_do(w, s, NULL);
}

static void
paint_mouse(struct window *w, const struct mouse *m)
{
	struct paint *p = w->data;
	struct rect r = shown(w);
	float x = (m->x + 0.5f - r.x) * p->canvas->w / r.w;
	float y = (m->y + 0.5f - r.y) * p->canvas->h / r.h;
	bool in = rect_has(r, m->x, m->y);
	int px = (int)x, py = (int)y;

	if (!p->drawing)
		side_do(w, NULL, m);
	if (m->what == MOUSE_DOWN && m->button == 3 && !p->drawing) {
		struct item items[] = {
			{ ICON_NONE, "Undo", "Ctrl+Z", P_UNDO, p->nundo == 0,
			    false },
			{ ICON_NONE, "Redo", "Ctrl+Y", P_REDO, p->redo == 0,
			    false },
			{ ICON_NONE, "Clear", NULL, P_CLEAR, false, false },
			{ 0 },
			{ ICON_NONE, "Save", "Ctrl+S", P_SAVE, false, false },
			{ ICON_PICTURE, "Use as Background", NULL,
			    P_BACKGROUND, false, false },
		};

		popup_open(items, 6, paint_do, w->id);
	} else if (m->what == MOUSE_DOWN && m->button == 1 && in) {
		if (p->tool == PICK) {
			p->color = p->canvas->px[(size_t)py *
			    p->canvas->stride + px] | 0xff000000;
			p->tool = BRUSH;
			window_dirty(w);
			return;
		}
		remember(w);
		if (p->tool == FILL) {
			flood(p->canvas, px, py, p->color);
			window_dirty(w);
			return;
		}
		p->drawing = true;
		p->x = p->x0 = x;
		p->y = p->y0 = y;
		surface_free(p->before);
		p->before = p->tool >= LINE ? copy_of(p->canvas) : NULL;
		stroke(p, x, y);
		window_dirty(w);
	} else if (m->what == MOUSE_MOVE && p->drawing) {
		stroke(p, x, y);
		p->x = x;
		p->y = y;
		window_dirty(w);
	} else if (m->what == MOUSE_UP && m->button == 1)
		p->drawing = false;
}

static void
paint_key(struct window *w, const struct key *k)
{
	struct paint *p = w->data;

	if (!(k->mods & MOD_CTRL)) {
		if (k->ch >= '1' && k->ch < '1' + TOOLS && !p->drawing) {
			p->tool = k->ch - '1';
			window_dirty(w);
		}
		return;
	}
	if (k->plain == 'z')
		paint_undo(w, k->mods & MOD_SHIFT);
	else if (k->plain == 'y')
		paint_undo(w, true);
	else if (k->plain == 's')
		paint_save(w);
}

static void
paint_closed(struct window *w)
{
	struct paint *p = w->data;
	int i;

	for (i = 0; i < UNDOS; i++)
		surface_free(p->undo[i]);
	surface_free(p->before);
	surface_free(p->canvas);
	free(p);
}

static const struct app paint_app = {
	.icon = ICON_PAINT, .paint = paint_paint, .key = paint_key,
	.mouse = paint_mouse, .closing = paint_closing, .closed = paint_closed,
};

void
paint_open(const char *path)
{
	struct paint *p = calloc(1, sizeof(*p));
	struct surface *pic = NULL;
	struct window *w;

	if (p == NULL)
		return;
	if (path != NULL && (pic = picture_load(path)) == NULL) {
		toast("%s can't be read", base_name(path));
		free(p);
		return;
	}
	p->canvas = surface_new(pic != NULL ? pic->w : 860, pic != NULL ?
	    pic->h : 540);
	if (p->canvas == NULL) {
		surface_free(pic);
		free(p);
		return;
	}
	surface_clear(p->canvas, 0xffffffff);
	if (pic != NULL)
		blit(p->canvas, pic, (struct rect){ 0, 0, pic->w, pic->h }, 0,
		    0);
	surface_free(pic);
	p->color = colors[0];
	p->size = 5;
	/* Saving makes a new file: the picture it came from stays as it is. */
	w = window_new(&paint_app, p, "Paint", SIDE + 880, 560);
	if (w == NULL) {
		surface_free(p->canvas);
		free(p);
		return;
	}
	w->min_w = 380;
	w->min_h = 452;
	paint_title(w);
}
