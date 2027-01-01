/* SPDX-License-Identifier: 0BSD */
/* What Wayland programs show: their surfaces, what these are made into
 * (windows, menus, parts of others, pointers), and which of them gets the
 * mouse and the keys. */
#include <sys/mman.h>
#include <errno.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "gpu.h"
#include "look.h"
#include "programs.h"
#include "serve.h"
#include "serve-in.h"
#include "keys.h"

enum { CORNER = 13, PATIENCE = 4000, NEST_MOST = 32 };

enum role { ROLE_NONE, ROLE_CURSOR, ROLE_PART, ROLE_SHELL };

/* What was asked for, and happens all at once with the next commit */
struct state {
	bool attached, input_set, damaged;
	struct buffer *buffer;
	int dx, dy, scale;		/* a scale of 0 is no change */
	struct rect damage, damage_px;	/* in the surface, in the buffer */
	struct area *input;		/* NULL is all of it */
	struct object *callbacks;
};

struct surf {
	struct object *o;
	struct peer *peer;
	struct surf *next;		/* the program's others */
	enum role role;
	struct state now, later;	/* later: waits for the parent */
	bool waits;
	struct surface *front;		/* a copy of their last picture */
	struct buffer *held;		/* or the picture, on the card */
	int scale, w, h;
	bool input_set;
	struct area *input;
	struct object *callbacks;	/* to tell once it's on the screen */
	/* Parts of others: those under the parent come first, and then the
	 * ones over it. */
	struct surf *parent, *kids, *kin;
	struct object *part;
	int x, y, next_x, next_y;
	bool moved, under, together;
	struct shell *shell;
	struct object *kde;
	uint32_t kde_mode;
	bool entered;
};

/* A window or a popup */
struct shell {
	struct surf *surf;
	struct peer *peer;
	struct object *xdg, *top, *popup, *decoration;
	struct rect outline, geometry, next_geometry;
	bool has_geometry, new_geometry;
	uint32_t sent, acked, next_ack;
	bool begun;			/* it was told its first size */
	/* Windows */
	struct window *window;
	struct shell *parent;		/* popups have one, too */
	char title[128], id[96];
	int min_w, min_h, max_w, max_h;
	int sent_w, sent_h;
	unsigned sent_states;
	bool stale;			/* the size has changed since */
	bool settling;			/* the window follows the app */
	bool want_max, want_full;
	uint32_t decoration_mode;	/* 1 is their own */
	uint32_t asked;
	int64_t ask_at;
	/* Popups */
	struct placer place;
	struct rect at;			/* in the parent's geometry */
	bool grabs, shown;
	struct shell *lower;		/* the one shown before it */
};

static struct shell *popups;		/* the last one is the first here */
static struct surf *point;		/* the mouse is over it */
static struct surf *pressed;		/* it keeps the mouse */
static unsigned buttons;
static struct surf *keys;		/* it gets the keys */
static bool codes_down[256];
static unsigned mods_sent;
static struct surf *cursor;		/* what the mouse looks like there */
static unsigned cursor_window;
static int hot_x, hot_y;
static bool waiting;			/* somebody waits for a picture */
static float wheel_part;
static const struct app serve_app;

static void keys_update(void);
static void popup_dismiss(struct shell *sh);
static void shell_commit(struct shell *sh);

/* ---- Where things are ---- */

static struct rect
moved(struct rect r, int x, int y)
{
	r.x += x;
	r.y += y;
	return r;
}

static struct rect
either(struct rect a, struct rect b)
{
	return rect_empty(a) ? b : rect_empty(b) ? a : rect_or(a, b);
}

/* What it covers together with its parts */
static struct rect
tree_bounds(const struct surf *s)
{
	struct rect r = { 0, 0, s->front != NULL ? s->w : 0, s->h };
	const struct surf *k;

	for (k = s->kids; k != NULL; k = k->kin)
		r = either(r, moved(tree_bounds(k), k->x, k->y));
	return r;
}

/* Which part of it is the window. If it doesn't say, it's all of it; this only
 * changes with a commit, so that everything is drawn again then. */
static struct rect
geometry(const struct shell *sh)
{
	return sh->outline;
}

static void
outline_update(struct shell *sh)
{
	struct rect r = sh->has_geometry ? sh->geometry :
	    tree_bounds(sh->surf);

	r.w = r.w < 1 ? 1 : r.w > 16384 ? 16384 : r.w;
	r.h = r.h < 1 ? 1 : r.h > 16384 ? 16384 : r.h;
	sh->outline = r;
}

static struct surf *
root_of(struct surf *s, int *x, int *y)
{
	*x = *y = 0;
	while (s->role == ROLE_PART && s->parent != NULL) {
		*x += s->x;
		*y += s->y;
		s = s->parent;
	}
	return s;
}

/* The window that a popup belongs to in the end */
static struct shell *
window_shell(struct shell *sh)
{
	int depth;

	for (depth = 0; sh != NULL && sh->popup != NULL && depth < NEST_MOST;
	    depth++)
		sh = sh->parent;
	return sh != NULL && sh->window != NULL && !sh->window->dying ? sh :
	    NULL;
}

static struct window *
surf_window(struct surf *s)
{
	int x, y;

	s = root_of(s, &x, &y);
	return s->shell != NULL && window_shell(s->shell) != NULL ?
	    window_shell(s->shell)->window : NULL;
}

/* Where the surface of a popup or a window is, from the window's area */
static void
shell_origin(const struct shell *sh, int *x, int *y)
{
	struct rect g = geometry(sh);
	int depth;

	*x = -g.x;
	*y = -g.y;
	for (depth = 0; sh != NULL && sh->popup != NULL && depth < NEST_MOST;
	    depth++) {
		*x += sh->at.x;
		*y += sh->at.y;
		sh = sh->parent;
	}
}

static bool
input_at_point(const struct surf *s, int x, int y)
{
	int i;

	if (s->front == NULL || x < 0 || y < 0 || x >= s->w || y >= s->h)
		return false;
	if (s->input == NULL)
		return true;
	/* The last one that covers it counts. */
	for (i = s->input->n - 1; i >= 0; i--)
		if (rect_has(s->input->op[i].r, x, y))
			return s->input->op[i].add;
	return false;
}

/* The topmost part at a point, which becomes one in that part */
static struct surf *
surf_at(struct surf *s, int *x, int *y)
{
	struct surf *k, *found = NULL;
	int fx = 0, fy = 0, pass;

	/* Later ones are above earlier ones, so the last hit counts. */
	for (pass = 0; pass < 2; pass++) {
		if (pass == 1 && input_at_point(s, *x, *y)) {
			found = s;
			fx = *x;
			fy = *y;
		}
		for (k = s->kids; k != NULL; k = k->kin) {
			int kx = *x - k->x, ky = *y - k->y;
			struct surf *hit = k->under == (pass == 0) ?
			    surf_at(k, &kx, &ky) : NULL;

			if (hit != NULL) {
				found = hit;
				fx = kx;
				fy = ky;
			}
		}
	}
	if (found != NULL) {
		*x = fx;
		*y = fy;
	}
	return found;
}

/* ---- Drawing ---- */

/* What a window is cut off by, if its corners are round */
struct mask {
	struct rect r;
	float top, bottom;
};

/* A copy of a picture that's on the graphics card, if its pixels are in the plain
 * order: for tests, which draw everything with the processor as well, and for
 * when the card isn't used any more. */
static struct surface *
held_copy(const struct buffer *b)
{
	const struct share *from = b != NULL ? &b->share : NULL;
	struct surface *s = NULL;
	uint8_t *at;
	off_t size;
	int x, y;

	if (from == NULL || from->n != 1 || from->order != 0 || (size = lseek(
	    from->fd[0], 0, SEEK_END)) <= 0 || (uint64_t)size < from->offset[0]
	    + (uint64_t)from->stride[0] * (uint64_t)from->h)
		return NULL;
	at = mmap(NULL, (size_t)size, PROT_READ, MAP_SHARED, from->fd[0], 0);
	if (at == MAP_FAILED)
		return NULL;
	s = surface_new(from->w, from->h);
	for (y = 0; s != NULL && y < s->h; y++) {
		memcpy(s->px + (size_t)y * s->stride, at + from->offset[0] +
		    (size_t)y * from->stride[0], (size_t)s->w * 4);
		/* XR24 has nothing in its highest byte. */
		for (x = 0; x < s->w && from->format == 0x34325258; x++)
			s->px[(size_t)y * s->stride + x] |= 0xff000000;
	}
	munmap(at, (size_t)size);
	return s;
}

static void
tree_draw(struct surf *s, struct surface *to, int x, int y,
    const struct mask *m)
{
	struct rect at = { x, y, s->w, s->h };
	struct surface *copy = NULL;
	struct surf *k;

	for (k = s->kids; k != NULL; k = k->kin)
		if (k->under)
			tree_draw(k, to, x + k->x, y + k->y, m);
	if (s->front != NULL && m != NULL)
		gpu_masked(to, s->front, at, m->r, m->top, m->bottom);
	else if (s->front != NULL && s->front->far && !to->far) {
		copy = held_copy(s->held);
		if (copy != NULL)
			blit_stretched(to, copy, at, 255);
		surface_free(copy);
	} else if (s->front != NULL)
		blit_stretched(to, s->front, at, 255);
	for (k = s->kids; k != NULL; k = k->kin)
		if (!k->under)
			tree_draw(k, to, x + k->x, y + k->y, m);
}

static void
window_paint(struct window *w, struct surface *s)
{
	struct shell *sh = w->data;
	struct rect g;

	fill(s, (struct rect){ 0, 0, s->w, s->h }, theme.paper);
	if (sh == NULL)
		return;
	/* Only at its corners something may shine through. */
	if (w->bare && !w->maximized && !w->full && s->w > 2 * CORNER &&
	    s->h > 2 * CORNER) {
		int i;

		for (i = 0; i < 4; i++)
			surface_erase(s, (struct rect){ i & 1 ? s->w - CORNER :
			    0, i & 2 ? s->h - CORNER : 0, CORNER, CORNER });
	}
	g = geometry(sh);
	if (!window_lives(w))
		tree_draw(sh->surf, s, -g.x, -g.y, NULL);
}

static void
window_draw_live(struct window *w, struct surface *s, int x, int y,
    struct rect r, float top, float bottom)
{
	struct shell *sh = w->data;
	struct mask m = { r, top, bottom };
	struct rect g = geometry(sh);

	tree_draw(sh->surf, s, x - g.x, y - g.y, top > 0 || bottom > 0 ? &m :
	    NULL);
}

static struct rect
popup_rect(const struct shell *sh)
{
	int x, y;

	shell_origin(sh, &x, &y);
	return moved(tree_bounds(sh->surf), x, y);
}

static struct rect
window_overs(struct window *w)
{
	struct shell *sh;
	struct rect r = { 0 };

	for (sh = popups; sh != NULL; sh = sh->lower)
		if (window_shell(sh) != NULL && window_shell(sh)->window == w)
			r = either(r, popup_rect(sh));
	return r;
}

static void
overs_draw(struct shell *sh, struct window *w, struct surface *s, int x, int y)
{
	int px, py;

	if (sh == NULL)
		return;
	overs_draw(sh->lower, w, s, x, y);
	if (window_shell(sh) == NULL || window_shell(sh)->window != w)
		return;
	shell_origin(sh, &px, &py);
	tree_draw(sh->surf, s, x + px, y + py, NULL);
}

static void
window_overs_draw(struct window *w, struct surface *s, int x, int y)
{
	overs_draw(popups, w, s, x, y);
}

/* The surface at a point of the window's area, or over it */
static struct surf *
window_surf_at(struct window *w, int *x, int *y, bool only_over)
{
	struct shell *sh;
	struct surf *s;
	int ox, oy, px, py;

	for (sh = popups; sh != NULL; sh = sh->lower) {
		if (window_shell(sh) == NULL || window_shell(sh)->window != w)
			continue;
		shell_origin(sh, &ox, &oy);
		px = *x - ox;
		py = *y - oy;
		s = surf_at(sh->surf, &px, &py);
		if (s != NULL) {
			*x = px;
			*y = py;
			return s;
		}
	}
	sh = w->data;
	if (only_over || sh == NULL || !rect_has((struct rect){ 0, 0, w->w,
	    w->h }, *x, *y))
		return NULL;
	shell_origin(sh, &ox, &oy);
	*x -= ox;
	*y -= oy;
	return surf_at(sh->surf, x, y);
}

static bool
window_over_at(struct window *w, int x, int y)
{
	return window_surf_at(w, &x, &y, true) != NULL;
}

/* This part of a window's area looks different now. */
static void
window_changed(struct window *w, struct rect r)
{
	r = rect_and(r, (struct rect){ 0, 0, w->w, w->h });
	if (!window_lives(w))
		window_dirty_part(w, r);
	else if (!w->minimized)
		damage(moved(r, window_area(w).x, window_area(w).y));
}

/* A part of this surface looks different now. */
static void
surf_dirty(struct surf *s, struct rect r)
{
	struct surf *root;
	struct shell *sh;
	struct window *w;
	int x, y, ox, oy;

	root = root_of(s, &x, &y);
	sh = root->shell;
	if (rect_empty(r) || sh == NULL)
		return;
	shell_origin(sh, &ox, &oy);
	r = moved(r, x + ox, y + oy);
	if (sh->popup == NULL) {
		if (sh->window != NULL)
			window_changed(sh->window, r);
		return;
	}
	w = sh->shown && window_shell(sh) != NULL ? window_shell(sh)->window :
	    NULL;
	if (w != NULL && !w->minimized)
		damage(moved(r, window_area(w).x, window_area(w).y));
}

/* ---- The mouse ---- */

static uint32_t
stamp(void)
{
	return (uint32_t)now_ms();
}

static void
point_to(struct surf *s, int x, int y)
{
	struct window *w;

	if (point == s)
		return;
	if (point != NULL) {
		event_all(point->peer, T_POINTER, 0, 1, "uo", serial_next(),
		    point->o);
		event_all(point->peer, T_POINTER, 5, 5, "");
	}
	if (s != NULL && (point == NULL || point->peer != s->peer)) {
		/* It says what the pointer looks like when it knows. */
		w = surf_window(s);
		cursor = NULL;
		if (w != NULL) {
			w->cursor = NULL;
			w->no_cursor = false;
			w->pointer = POINTER_ARROW;
			pointer_changed();
		}
	}
	point = s;
	if (s != NULL) {
		event_all(s->peer, T_POINTER, 0, 0, "uoff", serial_next(),
		    s->o, (double)x, (double)y);
		event_all(s->peer, T_POINTER, 5, 5, "");
	}
}

static void
cursor_show(void)
{
	struct window *w = window_find(cursor_window);

	if (w == NULL || w->app != &serve_app)
		return;
	w->cursor = cursor != NULL ? cursor->front : NULL;
	w->no_cursor = w->cursor == NULL;
	w->hot_x = hot_x;
	w->hot_y = hot_y;
	pointer_changed();
}

void
pointer_request(struct object *o, int what, const union arg *a)
{
	struct surf *s;
	struct window *w;

	if (what == 1) {
		object_free(o);
		return;
	}
	/* Only who has the mouse can change it. */
	if (point == NULL || point->peer != o->peer)
		return;
	s = a[1].o != NULL ? a[1].o->data : NULL;
	if (s != NULL && s->role != ROLE_CURSOR && s->role != ROLE_NONE) {
		fail(o, 0, "a pointer can't be something else, too");
		return;
	}
	w = surf_window(point);
	if (w == NULL)
		return;
	if (s != NULL)
		s->role = ROLE_CURSOR;
	cursor = s;
	cursor_window = w->id;
	hot_x = a[2].i;
	hot_y = a[3].i;
	cursor_show();
}

void
shape_request(struct object *o, int what, const union arg *a)
{
	/* The numbers are the protocol's, from "default" on. */
	static const uint8_t kinds[] = { [9] = POINTER_TEXT,
	    [18] = POINTER_WIDTH, [19] = POINTER_HEIGHT,
	    [20] = POINTER_RISING, [21] = POINTER_FALLING,
	    [22] = POINTER_HEIGHT, [23] = POINTER_FALLING,
	    [24] = POINTER_RISING, [25] = POINTER_WIDTH,
	    [26] = POINTER_WIDTH, [27] = POINTER_HEIGHT,
	    [28] = POINTER_RISING, [29] = POINTER_FALLING,
	    [30] = POINTER_WIDTH, [31] = POINTER_HEIGHT };
	struct window *w;

	if (what == 0)
		object_free(o);
	else if (o->type == T_SHAPES)
		object_new(o, a[0].u, T_SHAPE_DEVICE, NULL);
	else if (point != NULL && point->peer == o->peer &&
	    (w = surf_window(point)) != NULL) {
		cursor = NULL;
		w->cursor = NULL;
		w->no_cursor = false;
		w->pointer = a[1].u < sizeof(kinds) ? kinds[a[1].u] :
		    POINTER_ARROW;
		pointer_changed();
	}
}

static void
window_mouse(struct window *w, const struct mouse *m)
{
	int x = m->x, y = m->y, ox, oy, px, py;
	uint32_t code = m->button == 1 ? 0x110 : m->button == 3 ? 0x111 :
	    0x112;
	unsigned bit = 1u << m->button;
	struct surf *s, *root;
	struct peer *p;

	if (w->data == NULL)
		return;
	if (m->what == MOUSE_LEAVE) {
		if (pressed == NULL)
			point_to(NULL, 0, 0);
		return;
	}
	if (pressed != NULL) {
		/* Also outside of it, until all buttons are up. */
		s = pressed;
		root = root_of(s, &px, &py);
		if (root->shell != NULL) {
			shell_origin(root->shell, &ox, &oy);
			x -= ox + px;
			y -= oy + py;
		}
	} else
		s = window_surf_at(w, &x, &y, false);
	if (s != point)
		point_to(s, x, y);
	if (s == NULL)
		return;
	p = s->peer;
	switch (m->what) {
	case MOUSE_MOVE:
		event_all(p, T_POINTER, 0, 2, "uff", stamp(), (double)x,
		    (double)y);
		break;
	case MOUSE_DOWN:
		pressed = s;
		buttons |= bit;
		event_all(p, T_POINTER, 0, 3, "uuuu", serial_next(), stamp(),
		    code, 1);
		break;
	case MOUSE_UP:
		if (!(buttons & bit))
			return;
		buttons &= ~bit;
		event_all(p, T_POINTER, 0, 3, "uuuu", serial_next(), stamp(),
		    code, 0);
		if (buttons == 0)
			pressed = NULL;
		break;
	case MOUSE_WHEEL:
		event_all(p, T_POINTER, 5, 6, "u", 0);
		wheel_part -= m->wheel;
		if (wheel_part >= 1 || wheel_part <= -1) {
			event_all(p, T_POINTER, 5, 8, "ui", 0,
			    (int)wheel_part);
			wheel_part -= (int)wheel_part;
		}
		event_all(p, T_POINTER, 0, 4, "uuf", stamp(), 0, m->wheel *
		    -10.0);
		break;
	default:
		return;
	}
	event_all(p, T_POINTER, 5, 5, "");
}

/* The desktop moves the window now, so it lost the mouse. */
static void
mouse_taken(void)
{
	pressed = NULL;
	buttons = 0;
	point_to(NULL, 0, 0);
}

/* ---- The keys ---- */

struct peer *
keys_peer(void)
{
	return keys != NULL ? keys->peer : NULL;
}

static void
mods_send(bool anyway)
{
	bool caps;
	unsigned mods = input_mods(&caps);
	/* In the order of X11: Shift, Lock, Control, Mod1 (Alt), Mod4 */
	unsigned held = (mods & MOD_SHIFT ? 1 : 0) | (mods & MOD_CTRL ? 4 : 0) |
	    (mods & MOD_ALT ? 8 : 0) | (mods & MOD_SUPER ? 64 : 0) |
	    (mods & MOD_ALTGR ? 128 : 0);
	unsigned all = held | (caps ? 256 : 0) | (keys_which() ? 512 : 0);

	if (!anyway && mods_sent == all)
		return;
	mods_sent = all;
	event_all(keys->peer, T_KEYBOARD, 0, 4, "uuuuu", serial_next(), held,
	    0, caps ? 2 : 0, keys_which());
}

/* The layout, too: it's told in the same way. */
void
mods_changed(void)
{
	if (keys != NULL)
		mods_send(false);
}

static void
keys_to(struct surf *s)
{
	struct peer *had = keys_peer();

	if (keys == s)
		return;
	if (keys != NULL)
		event_all(keys->peer, T_KEYBOARD, 0, 2, "uo", serial_next(),
		    keys->o);
	keys = s;
	memset(codes_down, 0, sizeof(codes_down));
	if (s == NULL)
		return;
	if (s->peer != had)
		selection_send(s->peer);
	event_all(s->peer, T_KEYBOARD, 0, 1, "uoa", serial_next(), s->o, 0,
	    NULL);
	mods_send(true);
}

/* They go to the focused window, or to the menu that it has open. */
static void
keys_update(void)
{
	struct window *w = NULL;
	struct shell *sh, *top;

	while ((w = window_next(&serve_app, w)) != NULL)
		if (window_focused(w))
			break;
	if (w == NULL || w->data == NULL) {
		keys_to(NULL);
		return;
	}
	top = w->data;
	for (sh = popups; sh != NULL; sh = sh->lower)
		if (sh->grabs && window_shell(sh) == top)
			break;
	keys_to(sh != NULL ? sh->surf : top->surf);
}

static void
window_code(struct window *w, int code, bool down)
{
	(void)w;
	if (keys == NULL || codes_down[code] == down)
		return;
	codes_down[code] = down;
	event_all(keys->peer, T_KEYBOARD, 0, 3, "uuuu", serial_next(), stamp(),
	    code, down);
	mods_send(false);
}

/* ---- Windows ---- */

static bool
is_bare(const struct shell *sh)
{
	if (sh->decoration != NULL)
		return sh->decoration_mode == 1;
	if (sh->surf->kde != NULL)
		return sh->surf->kde_mode != 2;
	return true;
}

/* Tell a window how big it is, and what state it's in. */
static void
configure(struct shell *sh, bool anyway)
{
	struct window *w = sh->window;
	uint32_t states[3];
	unsigned bits = 0;
	int n = 0, i, width = 0, height = 0;

	if (sh->top == NULL || !sh->begun)
		return;
	if (w != NULL) {
		width = w->w;
		height = w->h;
		if (w->maximized)
			states[n++] = 1;
		if (w->full)
			states[n++] = 2;
		if (window_focused(w))
			states[n++] = 4;
	}
	for (i = 0; i < n; i++)
		bits |= 1u << states[i];
	if (!anyway && width == sh->sent_w && height == sh->sent_h && bits ==
	    sh->sent_states)
		return;
	/* One at a time: the next when it has drawn this one. */
	if (!anyway && sh->acked != sh->sent && bits == sh->sent_states) {
		sh->stale = true;
		return;
	}
	sh->stale = false;
	sh->sent_w = width;
	sh->sent_h = height;
	sh->sent_states = bits;
	sh->sent = serial_next();
	if (w == NULL) {
		static const uint32_t can[] = { 1, 2, 3, 4 };

		/* How big it may be, and that there are buttons for all */
		if (sh->top->version >= 4)
			event(sh->top, 2, "ii", work_area().w - 40,
			    work_area().h - 40);
		if (sh->top->version >= 5)
			event(sh->top, 3, "a", 4, can);
	}
	event(sh->top, 0, "iia", width, height, n, states);
	event(sh->xdg, 0, "u", sh->sent);
}

static void
limits_apply(struct shell *sh)
{
	struct window *w = sh->window;
	bool was;

	if (w == NULL)
		return;
	was = w->fixed;
	w->fixed = sh->min_w > 0 && sh->min_h > 0 && sh->min_w == sh->max_w &&
	    sh->min_h == sh->max_h;
	w->min_w = sh->min_w > 0 ? sh->min_w : 1;
	w->min_h = sh->min_h > 0 ? sh->min_h : 1;
	if (!w->bare && w->min_w < 120 && !w->fixed)
		w->min_w = 120;		/* there's a title to be seen */
	if (w->fixed != was)
		w->frame_dirty = true;	/* its buttons change */
}

static void
window_open(struct shell *sh)
{
	struct rect g = geometry(sh);
	struct window *w;

	w = window_new(&serve_app, sh, sh->title[0] != '\0' ? sh->title :
	    sh->id, g.w, g.h);
	if (w == NULL) {
		event(sh->top, 1, "");
		return;
	}
	sh->window = w;
	sh->settling = true;
	window_bare(w, is_bare(sh));
	limits_apply(sh);
	w->pic_icon = program_icon_for(sh->id);
	if (sh->parent != NULL && sh->parent->window != NULL)
		window_center(w);
	sh->settling = false;
	sh->sent_w = g.w;
	sh->sent_h = g.h;
	if (sh->want_max && !w->fixed)
		window_toggle_max(w);
	if (sh->want_full)
		window_full(w, true);
	configure(sh, false);
	keys_update();
}

/* It isn't shown any more, but it may be again. */
static void
window_gone(struct shell *sh)
{
	if (sh->window == NULL)
		return;
	window_keep(sh->window);
	sh->window->data = NULL;
	sh->window->cursor = NULL;
	window_kill(sh->window);
	sh->window = NULL;
}

static void
window_resized(struct window *w)
{
	struct shell *sh = w->data;

	if (sh != NULL && !sh->settling)
		configure(sh, false);
}

static void
window_focus(struct window *w, bool on)
{
	struct shell *sh = w->data;

	if (sh == NULL || sh->window != w)
		return;		/* it's just being opened */
	if (!on)
		serve_app.elsewhere(w);
	configure(sh, false);
	keys_update();
}

static void
window_elsewhere(struct window *w)
{
	struct shell *sh, *lower;

	for (sh = popups; sh != NULL; sh = lower) {
		lower = sh->lower;
		if (sh->grabs && window_shell(sh) != NULL &&
		    window_shell(sh)->window == w) {
			popup_dismiss(sh);
			lower = popups;
		}
	}
}

static void
close_anyway(unsigned id, const char *arg)
{
	struct window *w = window_find(id);
	struct shell *sh;
	pid_t pid;

	(void)arg;
	if (w == NULL || w->app != &serve_app || w->data == NULL)
		return;
	sh = w->data;
	pid = link_peer(&sh->peer->link);
	if (pid > 1 && pid != getpid())
		kill(pid, SIGTERM);
	sh->peer->link.broken = true;
}

/* It may have something to save, so it's up to the app. */
static bool
window_closing(struct window *w)
{
	struct shell *sh = w->data;
	struct peer *p;
	uint32_t i;

	if (sh == NULL)
		return true;
	p = sh->peer;
	event(sh->top, 1, "");
	if (sh->asked == 0) {
		sh->asked = p->pinged = serial_next();
		sh->ask_at = now_ms() + PATIENCE;
		for (i = 1; i < p->nobjects; i++)
			if (p->objects[i] != NULL && p->objects[i]->type ==
			    T_WM_BASE) {
				event(p->objects[i], 0, "u", sh->asked);
				break;
			}
		window_tick(w, PATIENCE);
	}
	return false;
}

static void
window_ticked(struct window *w)
{
	struct shell *sh = w->data;
	char question[192];
	int64_t left;

	if (sh == NULL || sh->asked == 0)
		return;
	left = sh->ask_at - now_ms();
	if (left > 0 && sh->peer->ponged < sh->asked) {
		window_tick(w, (int)left);
		return;
	}
	if (sh->peer->ponged < sh->asked) {
		snprintf(question, sizeof(question), "%.100s isn't answering. "
		    "Close it anyway?", w->title);
		ask_for(question, "Close It", close_anyway, w->id, "");
	}
	sh->asked = 0;
}

static void
window_closed(struct window *w)
{
	struct shell *sh = w->data;

	if (sh != NULL && sh->window == w)
		sh->window = NULL;
}

static const struct app serve_app = {
	.icon = ICON_APP, .paint = window_paint, .resized = window_resized,
	.mouse = window_mouse, .focus = window_focus, .code = window_code,
	.over = window_overs, .over_at = window_over_at,
	.over_draw = window_overs_draw, .live = window_draw_live, .elsewhere = window_elsewhere,
	.tick = window_ticked, .closing = window_closing,
	.closed = window_closed,
};

bool
serve_ask_all(void)
{
	struct window *w = NULL;
	bool any = false;

	while ((w = window_next(&serve_app, w)) != NULL) {
		any = true;
		window_close(w);
	}
	return any;
}

/* ---- Popups ---- */

/* Along one of the two directions: where it begins if it's next to a side of
 * the anchor (-1 is the lower one, 1 the upper, 0 the middle), and grows to
 * one */
static int
next_to(int from, int length, int side, int grows, int size, int off)
{
	int at = side < 0 ? from : side > 0 ? from + length : from + length / 2;

	return off + (grows < 0 ? at - size : grows > 0 ? at : at - size / 2);
}

static void
place_along(int from, int length, int side, int grows, int off, uint32_t adjust,
    int least, int most, int *at, int *size)
{
	int other;

	*at = next_to(from, length, side, grows, *size, off);
	if (*at >= least && *at + *size <= most)
		return;
	if (adjust & 4) {
		other = next_to(from, length, -side, -grows, *size, off);
		if (other >= least && other + *size <= most) {
			*at = other;
			return;
		}
	}
	if (adjust & 1) {
		if (*at + *size > most)
			*at = most - *size;
		if (*at < least)
			*at = least;
	}
	if (adjust & 16) {
		if (*at < least) {
			*size -= least - *at;
			*at = least;
		}
		if (*at + *size > most)
			*size = most - *at;
		if (*size < 1)
			*size = 1;
	}
}

static void
popup_place(struct shell *sh)
{
	const struct placer *p = &sh->place;
	/* By the protocol's numbers for sides and corners */
	static const int8_t across[] = { 0, 0, 0, -1, 1, -1, -1, 1, 1 };
	static const int8_t down[] = { 0, -1, 1, 0, 0, -1, 1, -1, 1 };
	struct shell *top = window_shell(sh);
	struct rect in = work_area();
	int x, y;

	if (top != NULL) {
		/* The screen as seen from the parent */
		in = monitor_at(top->window->at.x + top->window->at.w / 2,
		    top->window->at.y + top->window->at.h / 2);
		if (!top->window->full)
			in = work_area_on(in);
		shell_origin(sh->parent, &x, &y);
		x += geometry(sh->parent).x + window_area(top->window).x;
		y += geometry(sh->parent).y + window_area(top->window).y;
		in = moved(in, -x, -y);
	}
	sh->at.w = p->w;
	sh->at.h = p->h;
	place_along(p->anchor.x, p->anchor.w, across[p->at],
	    across[p->gravity], p->dx, p->adjust, in.x, in.x + in.w, &sh->at.x,
	    &sh->at.w);
	place_along(p->anchor.y, p->anchor.h, down[p->at], down[p->gravity],
	    p->dy, p->adjust >> 1, in.y, in.y + in.h, &sh->at.y, &sh->at.h);
}

static void
popup_configure(struct shell *sh)
{
	sh->sent = serial_next();
	event(sh->popup, 0, "iiii", sh->at.x, sh->at.y, sh->at.w, sh->at.h);
	event(sh->xdg, 0, "u", sh->sent);
}

static void
popup_damage(struct shell *sh)
{
	struct shell *top = window_shell(sh);

	if (sh->shown && top != NULL)
		window_over(top->window);
}

static void
popup_show(struct shell *sh)
{
	sh->shown = true;
	sh->lower = popups;
	popups = sh;
	popup_damage(sh);
	keys_update();
}

static void
popup_hide(struct shell *sh)
{
	struct shell **p;

	if (!sh->shown)
		return;
	popup_damage(sh);
	for (p = &popups; *p != NULL && *p != sh; p = &(*p)->lower)
		;
	if (*p == sh)
		*p = sh->lower;
	sh->shown = false;
	if (point != NULL) {
		int x, y;

		if (root_of(point, &x, &y) == sh->surf) {
			pressed = NULL;
			buttons = 0;
			point_to(NULL, 0, 0);
		}
	}
	keys_update();
}

static void
popup_dismiss(struct shell *sh)
{
	event(sh->popup, 1, "");
	popup_hide(sh);
	sh->grabs = false;
}

/* ---- Commits ---- */

static void
state_clear(struct state *st)
{
	struct object *o;

	if (st->buffer != NULL)
		buffer_release(st->buffer);
	free(st->input);
	while ((o = st->callbacks) != NULL) {
		st->callbacks = o->next;
		object_free(o);
	}
	*st = (struct state){ 0 };
}

static struct object **
last(struct object **list)
{
	while (*list != NULL)
		list = &(*list)->next;
	return list;
}

/* What was asked for later goes over what was before. */
static void
state_merge(struct state *to, struct state *from)
{
	if (from->attached) {
		if (to->buffer != NULL)
			buffer_release(to->buffer);
		to->attached = true;
		to->buffer = from->buffer;
	}
	to->dx += from->dx;
	to->dy += from->dy;
	if (from->scale != 0)
		to->scale = from->scale;
	to->damaged |= from->damaged;
	to->damage = either(to->damage, from->damage);
	to->damage_px = either(to->damage_px, from->damage_px);
	if (from->input_set) {
		free(to->input);
		to->input = from->input;
		to->input_set = true;
	}
	*last(&to->callbacks) = from->callbacks;
	*from = (struct state){ 0 };
}

static bool
read_all(int fd, void *to, size_t size, int64_t at)
{
	uint8_t *p = to;

	while (size > 0) {
		ssize_t n = pread(fd, p, size, (off_t)at);

		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0)
			return false;
		p += n;
		size -= (size_t)n;
		at += n;
	}
	return true;
}

/* Colors are multiplied by how solid they are, so none can be more than that.
 * If they were, they'd run over when they're mixed. */
static uint32_t
color_possible(uint32_t c)
{
	uint32_t a = c >> 24, r = c >> 16 & 255, g = c >> 8 & 255, b = c & 255;

	return a << 24 | (r > a ? a : r) << 16 | (g > a ? a : g) << 8 | (b > a ?
	    a : b);
}

/* Copy what they drew, so that the memory is theirs again at once. */
static bool
buffer_read(struct surf *s, const struct buffer *b, struct rect d)
{
	struct surface *f = s->front;
	int y, x;

	if (f == NULL || f->far || f->w != b->w || f->h != b->h) {
		if (cursor == s)
			cursor = NULL;
		f = surface_new(b->w, b->h);
		if (f == NULL)
			return false;
		surface_free(s->front);
		s->front = f;
		d = f->clip;
	}
	d = rect_and(d, f->clip);
	if (rect_empty(d))
		return true;
	if (d.w == b->w && b->stride == b->w * 4 && f->stride == b->w) {
		if (!read_all(b->pool->fd, f->px + (size_t)d.y * f->stride,
		    (size_t)d.h * b->stride, b->offset + (int64_t)d.y *
		    b->stride))
			return false;
	} else
		for (y = d.y; y < d.y + d.h; y++)
			if (!read_all(b->pool->fd, f->px + (size_t)y *
			    f->stride + d.x, (size_t)d.w * 4, b->offset +
			    (int64_t)y * b->stride + d.x * 4))
				return false;
	for (y = d.y; y < d.y + d.h; y++) {
		uint32_t *row = f->px + (size_t)y * f->stride;

		for (x = d.x; x < d.x + d.w; x++)
			if (!b->see_through)
				row[x] |= 0xff000000;
			else if (row[x] < 0xff000000)
				row[x] = color_possible(row[x]);
	}
	surface_touched(f, d);
	return true;
}

int
surf_fence(const struct surf *s)
{
	const struct buffer *b = s->now.buffer;
	struct pollfd p = { b != NULL && b->pool == NULL ? b->share.fd[0] : -1,
	    POLLIN, 0 };

	/* Such a file can be read when nobody draws on it any more. */
	return p.fd >= 0 && poll(&p, 1, 0) == 0 ? p.fd : -1;
}

/* The buffer that's on the screen now. The last one is theirs again; the card
 * has finished with it, since it never works while we're here. */
static void
surf_hold(struct surf *s, struct buffer *b)
{
	struct buffer *old = s->held;

	s->held = b;
	if (old == b && old != NULL)
		old->refs--;
	else if (old != NULL)
		buffer_release(old);
}

/* Show what they drew where it is, on the graphics card. */
static void
buffer_show(struct surf *s, struct buffer *b)
{
	struct surface *f;

	if (gpu_on() && !gpu_alive(b->card)) {
		gpu_forget(b->card);
		b->card = gpu_import(&b->share);
	}
	f = gpu_alive(b->card) ? gpu_seen(b->card) : held_copy(b);
	if (f == NULL)
		f = surface_new(1, 1);
	if (cursor == s)
		cursor = NULL;
	surface_free(s->front);
	s->front = f;
}

void
surfs_card(void)
{
	struct surf *s;
	int i;

	for (i = 0; i < SERVE_PEERS; i++)
		for (s = peers[i] != NULL ? peers[i]->surfs : NULL; s != NULL;
		    s = s->next)
			if (s->held != NULL) {
				bool was_cursor = cursor == s;

				buffer_show(s, s->held);
				if (was_cursor) {
					cursor = s;
					cursor_show();
				}
			}
}

bool
serve_needs_card(void)
{
	struct surf *s;
	int i;

	for (i = 0; i < SERVE_PEERS; i++)
		for (s = peers[i] != NULL ? peers[i]->surfs : NULL; s != NULL;
		    s = s->next)
			if (s->held != NULL && (s->held->share.order != 0 ||
			    s->held->share.n != 1))
				return true;
	return false;
}

static void
state_apply(struct surf *s, struct state *st)
{
	struct surf *k;
	bool had = s->front != NULL, was_cursor = cursor == s;
	int w = s->w, h = s->h;
	struct rect d;

	if (st->scale != 0)
		s->scale = st->scale;
	if (st->input_set) {
		free(s->input);
		s->input = st->input;
		st->input = NULL;
		s->input_set = true;
	}
	/* From the surface to the picture, and one more for rounding */
	d = st->damage;
	d = (struct rect){ (d.x < 0 ? 0 : d.x > 16384 ? 16384 : d.x), (d.y <
	    0 ? 0 : d.y > 16384 ? 16384 : d.y), d.w > 16384 ? 16384 : d.w,
	    d.h > 16384 ? 16384 : d.h };
	d = (struct rect){ d.x * s->scale, d.y * s->scale, d.w * s->scale,
	    d.h * s->scale };
	d = either(d, st->damage_px);
	if (st->attached) {
		if (st->buffer == NULL) {
			if (was_cursor)
				cursor = NULL;
			surface_free(s->front);
			s->front = NULL;
			surf_hold(s, NULL);
			s->w = s->h = 0;
		} else {
			struct buffer *b = st->buffer;

			if (b->pool == NULL)
				buffer_show(s, b);
			else if (!buffer_read(s, b, d))
				fail(s->o, 2, "its picture can't be read");
			s->w = b->w / s->scale;
			s->h = b->h / s->scale;
			s->w = s->w < 1 ? 1 : s->w;
			s->h = s->h < 1 ? 1 : s->h;
			surf_hold(s, b->pool == NULL ? b : NULL);
			if (b->pool != NULL)
				buffer_release(b);
			st->buffer = NULL;
		}
	}
	if (was_cursor) {
		cursor = s;
		hot_x -= st->dx;
		hot_y -= st->dy;
		cursor_show();
	}
	*last(&s->callbacks) = st->callbacks;
	st->callbacks = NULL;
	if (s->callbacks != NULL)
		waiting = true;
	if (w != s->w || h != s->h || had != (s->front != NULL) ||
	    (s->scale != 1 && !rect_empty(d))) {
		surf_dirty(s, (struct rect){ 0, 0, w > s->w ? w : s->w, h >
		    s->h ? h : s->h });
	} else
		surf_dirty(s, (struct rect){ d.x / s->scale - 1, d.y /
		    s->scale - 1, d.w / s->scale + 3, d.h / s->scale + 3 });
	state_clear(st);
	for (k = s->kids; k != NULL; k = k->kin) {
		if (k->moved) {
			surf_dirty(k, tree_bounds(k));
			k->x = k->next_x;
			k->y = k->next_y;
			k->moved = false;
			surf_dirty(k, tree_bounds(k));
		}
		if (k->waits) {
			k->waits = false;
			state_apply(k, &k->later);
		}
	}
}

/* Does it change only together with its parent? */
static bool
waits_for_parent(const struct surf *s)
{
	int depth;

	for (depth = 0; s != NULL && s->role == ROLE_PART && depth < NEST_MOST;
	    depth++) {
		if (s->together)
			return true;
		s = s->parent;
	}
	return false;
}

static void
surf_commit(struct surf *s)
{
	struct shell *sh = s->shell;

	if (s->role == ROLE_PART && waits_for_parent(s)) {
		state_merge(&s->later, &s->now);
		s->waits = true;
		return;
	}
	if (s->waits) {
		state_merge(&s->later, &s->now);
		s->now = s->later;
		s->later = (struct state){ 0 };
		s->waits = false;
	}
	if (sh != NULL && s->now.buffer != NULL && sh->next_ack == 0 &&
	    sh->acked == 0) {
		fail(sh->xdg, 3, "it has a picture before it knows its size");
		return;
	}
	if (sh != NULL && sh->popup != NULL)
		popup_damage(sh);
	state_apply(s, &s->now);
	if (sh != NULL)
		shell_commit(sh);
}

static void
shell_commit(struct shell *sh)
{
	struct window *w = sh->window;
	struct surf *s = sh->surf;
	struct rect was = geometry(sh), is;

	if (sh->new_geometry) {
		sh->geometry = sh->next_geometry;
		sh->has_geometry = true;
		sh->new_geometry = false;
	}
	outline_update(sh);
	if (sh->next_ack != 0) {
		sh->acked = sh->next_ack;
		sh->next_ack = 0;
	}
	if (sh->top == NULL && sh->popup == NULL)
		return;
	if (!sh->begun) {
		/* Without a picture yet, it asks for a size. */
		sh->begun = true;
		if (sh->popup != NULL) {
			popup_place(sh);
			popup_configure(sh);
		} else
			configure(sh, true);
		return;
	}
	if (sh->popup != NULL) {
		if (s->front != NULL && !sh->shown && window_shell(sh) != NULL)
			popup_show(sh);
		else if (s->front == NULL && sh->shown)
			popup_hide(sh);
		else
			popup_damage(sh);
		return;
	}
	if (s->front == NULL) {
		if (w != NULL) {
			window_gone(sh);
			keys_update();
			sh->begun = false;
			sh->acked = 0;
		}
		return;
	}
	if (w == NULL) {
		window_open(sh);
		return;
	}
	is = geometry(sh);
	if (memcmp(&was, &is, sizeof(is)) != 0)
		window_changed(w, (struct rect){ 0, 0, w->w, w->h });
	if (sh->acked != sh->sent)
		return;
	if (sh->stale)
		configure(sh, true);
	else if ((is.w != w->w || is.h != w->h) && !w->maximized && !w->full) {
		/* It would rather have this size. */
		sh->settling = true;
		window_sized(w, is.w, is.h);
		sh->settling = false;
		sh->sent_w = w->w;
		sh->sent_h = w->h;
	}
}

/* ---- Surfaces ---- */

struct surf *
surf_new(struct object *o)
{
	struct surf *s = calloc(1, sizeof(*s));

	if (s == NULL)
		return NULL;
	s->o = o;
	s->peer = o->peer;
	s->scale = 1;
	s->next = o->peer->surfs;
	o->peer->surfs = s;
	o->data = s;
	return s;
}

static void
kid_unlink(struct surf *s)
{
	struct surf **p;

	if (s->parent == NULL)
		return;
	surf_dirty(s, tree_bounds(s));
	for (p = &s->parent->kids; *p != s; p = &(*p)->kin)
		;
	*p = s->kin;
	s->kin = NULL;
	s->parent = NULL;
}

/* Everything that points to a surface that goes */
static void
surf_forget(struct surf *s)
{
	if (cursor == s) {
		cursor = NULL;
		cursor_show();
	}
	if (pressed == s) {
		pressed = NULL;
		buttons = 0;
	}
	if (point == s)
		point = NULL;
	if (keys == s)
		keys = NULL;
}

static void
shell_unlink(struct shell *sh)
{
	struct shell *other;
	struct surf *s;

	popup_hide(sh);
	window_gone(sh);
	/* Its popups and dialogs go on without it. */
	for (s = sh->peer->surfs; s != NULL; s = s->next) {
		other = s->shell;
		if (other != NULL && other->parent == sh) {
			popup_hide(other);
			other->parent = NULL;
		}
	}
}

/* Once none of its objects is left */
static void
shell_free(struct shell *sh)
{
	if (sh->xdg != NULL || sh->top != NULL || sh->popup != NULL ||
	    sh->decoration != NULL)
		return;
	shell_unlink(sh);
	if (sh->surf != NULL)
		sh->surf->shell = NULL;
	free(sh);
}

void
surf_free(struct surf *s)
{
	struct surf **p;

	while (s->kids != NULL)
		kid_unlink(s->kids);
	kid_unlink(s);
	if (s->shell != NULL) {
		shell_unlink(s->shell);
		s->shell->surf = NULL;
	}
	surf_forget(s);
	if (s->part != NULL)
		s->part->data = NULL;
	if (s->kde != NULL)
		s->kde->data = NULL;
	state_clear(&s->now);
	state_clear(&s->later);
	*last(&s->now.callbacks) = s->callbacks;
	state_clear(&s->now);
	free(s->input);
	surface_free(s->front);
	surf_hold(s, NULL);
	for (p = &s->peer->surfs; *p != s; p = &(*p)->next)
		;
	*p = s->next;
	free(s);
	keys_update();
}

void
surf_request(struct object *o, int what, const union arg *a)
{
	struct surf *s = o->data;
	struct state *n = &s->now;
	struct object *made;
	struct rect r = { a[0].i, a[1].i, a[2].i, a[3].i };

	switch (what) {
	case 0:
		surf_free(s);
		object_free(o);
		break;
	case 1:
		if (n->buffer != NULL)
			buffer_release(n->buffer);
		n->attached = true;
		n->buffer = a[0].o != NULL ? a[0].o->data : NULL;
		if (n->buffer != NULL)
			n->buffer->refs++;
		n->dx += a[1].i;
		n->dy += a[2].i;
		break;
	case 2: case 9:
		/* They may say "everything" with very big numbers. */
		r.x = r.x < 0 ? 0 : r.x > 16384 ? 16384 : r.x;
		r.y = r.y < 0 ? 0 : r.y > 16384 ? 16384 : r.y;
		r.w = r.w > 16384 ? 16384 : r.w;
		r.h = r.h > 16384 ? 16384 : r.h;
		if (what == 2)
			n->damage = either(n->damage, r);
		else
			n->damage_px = either(n->damage_px, r);
		break;
	case 3:
		made = object_new(o, a[0].u, T_CALLBACK, NULL);
		if (made != NULL)
			*last(&n->callbacks) = made;
		break;
	case 5:
		free(n->input);
		n->input = a[0].o != NULL ? area_copy(a[0].o->data) : NULL;
		n->input_set = true;
		break;
	case 6:
		surf_commit(s);
		break;
	case 7:
		if (a[0].i < 0 || a[0].i > 7)
			fail(o, 1, "a picture can't be turned like that");
		else if (a[0].i != 0)
			fprintf(stderr, "bryair-desktop: %s: turned pictures "
			    "aren't supported yet\n", s->peer->name);
		break;
	case 8:
		if (a[0].i < 1 || a[0].i > 16)
			fail(o, 0, "a scale isn't possible");
		else
			n->scale = a[0].i;
		break;
	case 10:
		n->dx += a[0].i;
		n->dy += a[1].i;
		break;
	}
}

/* ---- Parts of surfaces ---- */

static void
kid_put(struct surf *s, struct surf *parent, struct surf *by, bool above)
{
	struct surf **p = &parent->kids;

	s->under = by == parent ? !above : by->under;
	if (by == parent) {
		/* Next to the parent: after all that are under it */
		while (*p != NULL && (*p)->under)
			p = &(*p)->kin;
	} else {
		while (*p != by)
			p = &(*p)->kin;
		if (above)
			p = &(*p)->kin;
	}
	s->kin = *p;
	*p = s;
	s->parent = parent;
}

void
sub_request(struct object *o, int what, const union arg *a)
{
	struct surf *s, *by, *k;
	int depth = 0;

	if (o->type == T_SUBCOMPOSITOR) {
		if (what == 0) {
			object_free(o);
			return;
		}
		s = a[1].o->data;
		by = a[2].o->data;
		for (k = by; k != NULL && k != s && depth < NEST_MOST; k =
		    k->parent)
			depth++;
		if ((s->role != ROLE_NONE && s->role != ROLE_PART) || s->part !=
		    NULL || s->shell != NULL || k != NULL) {
			fail(o, 0, "this surface can't be a part of another");
			return;
		}
		s->part = object_new(o, a[0].u, T_SUBSURFACE, s);
		if (s->part == NULL)
			return;
		s->role = ROLE_PART;
		s->x = s->y = 0;
		s->together = true;
		/* On top of the others */
		for (k = by->kids; k != NULL && k->kin != NULL; k = k->kin)
			;
		kid_put(s, by, k != NULL && !k->under ? k : by, true);
		return;
	}
	s = o->data;
	if (what == 0) {
		if (s != NULL) {
			kid_unlink(s);
			s->part = NULL;
		}
		object_free(o);
		return;
	}
	if (s == NULL || s->parent == NULL)
		return;		/* the parent is gone */
	switch (what) {
	case 1:
		s->next_x = a[0].i < -16384 ? -16384 : a[0].i > 16384 ? 16384 :
		    a[0].i;
		s->next_y = a[1].i < -16384 ? -16384 : a[1].i > 16384 ? 16384 :
		    a[1].i;
		s->moved = true;
		break;
	case 2: case 3:
		by = a[0].o->data;
		if (by == s || (by != s->parent && by->parent != s->parent)) {
			fail(o, 0, "this isn't next to it");
			return;
		}
		k = s->parent;
		kid_unlink(s);
		kid_put(s, k, by, what == 2);
		surf_dirty(s, tree_bounds(s));
		break;
	case 4:
		s->together = true;
		break;
	case 5:
		s->together = false;
		if (s->waits && !waits_for_parent(s)) {
			s->waits = false;
			state_apply(s, &s->later);
		}
		break;
	}
}

/* ---- What makes windows and popups of them ---- */

static void
text_set(char *to, size_t room, const char *from)
{
	size_t i;

	snprintf(to, room, "%s", from);
	for (i = 0; to[i] != '\0'; i++)
		if ((unsigned char)to[i] < ' ' || to[i] == 127)
			to[i] = ' ';
}

/* What it wants its frame to be may have changed. */
static void
frame_update(struct shell *sh)
{
	if (sh->window == NULL)
		return;
	sh->settling = true;
	window_bare(sh->window, is_bare(sh));
	limits_apply(sh);
	sh->settling = false;
	configure(sh, false);
}

static void
base_request(struct object *o, int what, const union arg *a)
{
	struct object *made;
	struct placer *place;
	struct shell *sh;
	struct surf *s;

	switch (what) {
	case 0:
		object_free(o);
		break;
	case 1:
		place = calloc(1, sizeof(*place));
		if (place == NULL || object_new(o, a[0].u, T_POSITIONER,
		    place) == NULL)
			free(place);
		break;
	case 2:
		s = a[1].o->data;
		if ((s->role != ROLE_NONE && s->role != ROLE_SHELL) ||
		    s->shell != NULL) {
			fail(o, 0, "this surface is something else already");
			return;
		}
		if (s->front != NULL || s->now.buffer != NULL) {
			fail(o, 4, "this surface has a picture already");
			return;
		}
		sh = calloc(1, sizeof(*sh));
		made = sh != NULL ? object_new(o, a[0].u, T_XDG_SURFACE, sh) :
		    NULL;
		if (made == NULL) {
			free(sh);
			return;
		}
		sh->xdg = made;
		sh->surf = s;
		sh->peer = o->peer;
		s->shell = sh;
		s->role = ROLE_SHELL;
		break;
	case 3:
		if (a[0].u <= o->peer->pinged)
			o->peer->ponged = a[0].u;
		break;
	}
}

static void
placer_request(struct object *o, int what, const union arg *a)
{
	struct placer *p = o->data;

	switch (what) {
	case 0:
		free(p);
		object_free(o);
		break;
	case 1:
		if (a[0].i < 1 || a[1].i < 1 || a[0].i > 16384 || a[1].i >
		    16384)
			fail(o, 0, "a popup has an impossible size");
		p->w = a[0].i;
		p->h = a[1].i;
		break;
	case 2:
		if (a[2].i < 0 || a[3].i < 0)
			fail(o, 0, "a popup is next to nothing");
		p->anchor = (struct rect){ a[0].i % 32768, a[1].i % 32768,
		    a[2].i % 32768, a[3].i % 32768 };
		break;
	case 3: case 4:
		if (a[0].u > 8)
			fail(o, 0, "there is no such side");
		else if (what == 3)
			p->at = a[0].u;
		else
			p->gravity = a[0].u;
		break;
	case 5:
		p->adjust = a[0].u;
		break;
	case 6:
		p->dx = a[0].i % 32768;
		p->dy = a[1].i % 32768;
		break;
	}
}

static void
xdg_request(struct object *o, int what, const union arg *a)
{
	struct shell *sh = o->data, *parent, *up;
	int depth = 0;

	if (what == 0) {
		sh->xdg = NULL;
		if (sh->top != NULL || sh->popup != NULL) {
			fail(o, 6, "its window is still there");
			return;
		}
		object_free(o);
		shell_free(sh);
		return;
	}
	if (sh->surf == NULL)
		return;
	switch (what) {
	case 1:
		if (sh->top != NULL || sh->popup != NULL) {
			fail(o, 2, "it's a window or a popup already");
			return;
		}
		sh->top = object_new(o, a[0].u, T_TOPLEVEL, sh);
		break;
	case 2:
		if (sh->top != NULL || sh->popup != NULL || a[1].o == NULL) {
			fail(o, 2, "it can't be a popup");
			return;
		}
		parent = a[1].o->data;
		/* A menu of a menu, and so on, until there's a window */
		for (up = parent; up != NULL && up != sh && up->popup != NULL &&
		    depth < NEST_MOST; up = up->parent)
			depth++;
		if (up == sh || depth == NEST_MOST || parent->surf == NULL) {
			fail(o, 2, "its parent isn't possible");
			return;
		}
		sh->place = *(struct placer *)a[2].o->data;
		if (sh->place.w == 0) {
			fail(o, 5, "a popup has no size");
			return;
		}
		sh->popup = object_new(o, a[0].u, T_POPUP, sh);
		sh->parent = parent;
		break;
	case 3:
		if (a[2].i < 1 || a[3].i < 1) {
			fail(o, 5, "a window has an impossible size");
			return;
		}
		sh->next_geometry = (struct rect){ a[0].i % 32768, a[1].i %
		    32768, a[2].i > 16384 ? 16384 : a[2].i, a[3].i > 16384 ?
		    16384 : a[3].i };
		sh->new_geometry = true;
		break;
	case 4:
		if (a[0].u <= sh->sent && a[0].u > sh->acked)
			sh->next_ack = a[0].u;
		break;
	}
}

/* Did the user just press a mouse button in there? */
static bool
has_mouse(const struct shell *sh)
{
	int x, y;

	return pressed != NULL && root_of(pressed, &x, &y) == sh->surf;
}

static void
top_request(struct object *o, int what, const union arg *a)
{
	struct shell *sh = o->data, *other;
	struct window *w = sh->window;

	switch (what) {
	case 0:
		window_gone(sh);
		keys_update();
		sh->top = NULL;
		sh->begun = false;
		sh->acked = 0;
		object_free(o);
		shell_free(sh);
		break;
	case 1:
		other = a[0].o != NULL ? a[0].o->data : NULL;
		if (other != sh)
			sh->parent = other;
		break;
	case 2:
		text_set(sh->title, sizeof(sh->title), a[0].s);
		if (w != NULL)
			window_title(w, sh->title);
		break;
	case 3:
		text_set(sh->id, sizeof(sh->id), a[0].s);
		snprintf(o->peer->name, sizeof(o->peer->name), "%.60s",
		    sh->id);
		if (w != NULL)
			w->pic_icon = program_icon_for(sh->id);
		break;
	case 4:
		if (w != NULL && window_focused(w)) {
			mouse_taken();
			window_menu(w);
		}
		break;
	case 5:
		if (w != NULL && has_mouse(sh)) {
			mouse_taken();
			window_drag(w, 0);
		}
		break;
	case 6:
		if (a[2].u > 10 || a[2].u == 3 || a[2].u == 7) {
			fail(o, 0, "there is no such edge");
			return;
		}
		if (w != NULL && a[2].u != 0 && has_mouse(sh)) {
			mouse_taken();
			window_drag(w, (a[2].u & 4 ? EDGE_LEFT : 0) | (a[2].u &
			    8 ? EDGE_RIGHT : 0) | (a[2].u & 1 ? EDGE_TOP : 0) |
			    (a[2].u & 2 ? EDGE_BOTTOM : 0));
		}
		break;
	case 7: case 8:
		if (a[0].i < 0 || a[1].i < 0) {
			fail(o, 2, "a window can't be that small");
			return;
		}
		if (what == 7) {
			sh->max_w = a[0].i;
			sh->max_h = a[1].i;
		} else {
			sh->min_w = a[0].i > 8192 ? 8192 : a[0].i;
			sh->min_h = a[1].i > 8192 ? 8192 : a[1].i;
		}
		limits_apply(sh);
		break;
	case 9: case 10:
		sh->want_max = what == 9;
		if (w != NULL && !w->fixed && w->maximized != sh->want_max)
			window_toggle_max(w);
		configure(sh, true);
		break;
	case 11: case 12:
		sh->want_full = what == 11;
		if (w != NULL)
			window_full(w, sh->want_full);
		configure(sh, true);
		break;
	case 13:
		if (w != NULL)
			window_minimize(w);
		break;
	}
}

static void
popup_request(struct object *o, int what, const union arg *a)
{
	struct shell *sh = o->data;
	struct window *w;

	switch (what) {
	case 0:
		popup_hide(sh);
		sh->popup = NULL;
		sh->begun = false;
		sh->acked = 0;
		object_free(o);
		shell_free(sh);
		break;
	case 1:
		/* Only a window that's used may take the keys. */
		w = window_shell(sh) != NULL ? window_shell(sh)->window : NULL;
		if (w == NULL || !window_focused(w)) {
			event(o, 1, "");
			return;
		}
		sh->grabs = true;
		keys_update();
		break;
	case 2:
		if (sh->surf == NULL)
			return;
		popup_damage(sh);
		sh->place = *(struct placer *)a[0].o->data;
		if (sh->place.w == 0)
			sh->place.w = sh->place.h = 1;
		popup_place(sh);
		popup_damage(sh);
		event(o, 2, "u", a[1].u);
		popup_configure(sh);
		break;
	}
}

static void
decoration_request(struct object *o, int what, const union arg *a)
{
	struct shell *sh;

	if (o->type == T_DECORATIONS) {
		if (what == 0) {
			object_free(o);
			return;
		}
		sh = a[1].o->data;
		if (sh->decoration != NULL) {
			fail(o, 1, "its frame has been asked for already");
			return;
		}
		sh->decoration = object_new(o, a[0].u, T_DECORATION, sh);
		sh->decoration_mode = 2;
		event(sh->decoration, 0, "u", 2);
		frame_update(sh);
		return;
	}
	sh = o->data;
	if (what == 0) {
		sh->decoration = NULL;
		object_free(o);
		frame_update(sh);
		shell_free(sh);
		return;
	}
	if (what == 1 && a[0].u != 1 && a[0].u != 2) {
		fail(o, 3, "there is no such frame");
		return;
	}
	/* Ours, unless it wants to have its own. */
	sh->decoration_mode = what == 1 ? a[0].u : 2;
	event(o, 0, "u", sh->decoration_mode);
	frame_update(sh);
	if (sh->sent != 0)
		configure(sh, true);
}

void
shell_request(struct object *o, int what, const union arg *a)
{
	switch (o->type) {
	case T_WM_BASE:
		base_request(o, what, a);
		break;
	case T_POSITIONER:
		placer_request(o, what, a);
		break;
	case T_XDG_SURFACE:
		xdg_request(o, what, a);
		break;
	case T_TOPLEVEL:
		top_request(o, what, a);
		break;
	case T_POPUP:
		popup_request(o, what, a);
		break;
	default:
		decoration_request(o, what, a);
	}
}

/* The older way to ask who draws the frame, which GTK 3 knows: 0 is nobody, 1
 * is the app, 2 is the desktop. */
void
kde_request(struct object *o, int what, const union arg *a)
{
	struct surf *s;

	if (o->type == T_KDE_DECORATIONS) {
		s = a[1].o->data;
		if (s->kde != NULL)
			s->kde->data = NULL;
		s->kde = object_new(o, a[0].u, T_KDE_DECORATION, s);
		s->kde_mode = 2;
		event(s->kde, 0, "u", 2);
	} else {
		s = o->data;
		if (what == 0) {
			if (s != NULL)
				s->kde = NULL;
			object_free(o);
		} else if (s != NULL && a[0].u <= 2) {
			s->kde_mode = a[0].u;
			event(o, 0, "u", a[0].u);
		}
	}
	if (s != NULL && s->shell != NULL)
		frame_update(s->shell);
}

void
surfaces_drop(struct peer *p)
{
	uint32_t i;

	/* The objects themselves are freed by who called this. */
	for (i = 1; i < p->nobjects; i++) {
		struct object *o = p->objects[i];
		struct shell *sh;

		if (o == NULL)
			continue;
		sh = o->data;
		if (o->type == T_XDG_SURFACE)
			sh->xdg = NULL;
		else if (o->type == T_TOPLEVEL)
			sh->top = NULL;
		else if (o->type == T_POPUP) {
			popup_hide(sh);
			sh->popup = NULL;
		} else if (o->type == T_DECORATION)
			sh->decoration = NULL;
		else
			continue;
		shell_free(sh);
	}
	while (p->surfs != NULL)
		surf_free(p->surfs);
}

/* ---- Pictures ---- */

bool
serve_waiting(void)
{
	return waiting;
}

void
serve_shown(void)
{
	struct surf *s;
	struct object *o;
	struct window *w;
	int i;

	if (!waiting)
		return;
	waiting = false;
	for (i = 0; i < SERVE_PEERS; i++)
		for (s = peers[i] != NULL ? peers[i]->surfs : NULL; s != NULL;
		    s = s->next) {
			/* What nobody sees doesn't have to move. */
			w = surf_window(s);
			if (w != NULL && w->minimized)
				continue;
			while ((o = s->callbacks) != NULL) {
				s->callbacks = o->next;
				event(o, 0, "u", stamp());
				object_free(o);
			}
		}
}
