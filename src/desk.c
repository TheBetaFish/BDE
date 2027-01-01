/* SPDX-License-Identifier: 0BSD */
/* The windows, the mouse and the keyboard, and putting it all on the
 * screen. */
#include <errno.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "clients.h"
#include "gate.h"
#include "install.h"
#include "gpu.h"
#include "keys.h"
#include "serve.h"
#include "session.h"
#include "shell.h"
#include "wall.h"

enum { GRIP = 5, GHOSTS = 8 };

enum hit { HIT_NONE = 0, HIT_LEFT = 1, HIT_RIGHT = 2, HIT_TOP = 4,
	HIT_BOTTOM = 8, HIT_TITLE = 16, HIT_INSIDE, HIT_CLOSE, HIT_MAX,
	HIT_MIN };

struct output output;
struct surface *logo, *screen, *wallpaper;

static struct surface *old_wall, *mixed_wall;	/* while one becomes the other */
static int64_t wall_since;
static int wall_mixed;			/* how far that is, of 256 */
/* A copy of the screen when that's on the graphics card */
static struct gpu_out *copy;
static struct surface copied;
static bool wall_again;
static struct space *space;		/* what moves the background */
static int64_t space_ms, space_last, space_at;
static int wall_fd = -1;
static struct settings applied;
static int64_t save_at;

static struct surface *pointers[POINTER_COUNT];
static enum pointer pointer;
static bool no_pointer;
static bool own_pointer;		/* the one of the app that it's over */
static struct surface *own_pic;
static struct rect own_at;
static struct window *stack[MAXWINDOWS];	/* the last one is on top */
struct window *tasks[MAXWINDOWS];
int nwindows;
static struct window *focused;
static unsigned uses, ids;
static struct region damaged;
static bool quitting;
static bool moved_under;	/* the pointer may be over something else now */

/* Windows that were closed, until they have faded. */
static struct ghost {
	struct surface *pic;
	struct motion motion;
} ghosts[GHOSTS];

static float mouse_x, mouse_y;
static bool held[768];
static unsigned mods;
static bool caps, super_alone;
static int repeat_code;
static int64_t repeat_at, next_frame;

static struct window *hover_window, *grab, *drag;
static enum hit hover_hit, drag_hit;
static int drag_dx, drag_dy, down_x, down_y;
static bool drag_moved;
static struct rect drag_from, snap;
static struct motion snap_motion;
static int64_t click_at;
static int click_x, click_y, clicks, click_button;
static char *clipboard;

static void set_pointer(enum hit hit, struct window *w);
static void window_place(struct window *w, struct rect at);

/* ---- Damage: the parts of the screen that have to be drawn again ---- */

void
damage(struct rect r)
{
	region_add(&damaged, rect_and(r, (struct rect){ 0, 0, screen->w,
	    screen->h }));
}

/* This part of a picture was painted again, and its corner is at x, y on the
 * screen. Only what's different there now has to be drawn. */
void
damage_changes(struct surface *pic, struct rect part, int x, int y)
{
	struct region changes = { .n = 0 };
	int i;

	surface_changes(pic, part, &changes);
	for (i = 0; i < changes.n; i++) {
		surface_touched(pic, changes.r[i]);
		changes.r[i].x += x;
		changes.r[i].y += y;
		damage(changes.r[i]);
	}
}

void
output_redraw(void)
{
	damaged.n = 0;
	damage((struct rect){ 0, 0, screen->w, screen->h });
}

/* ---- Several screens ---- */

struct rect monitors[MONITORS];
int nmonitors;

struct rect
monitor_main(void)
{
	return nmonitors > 0 ? monitors[0] : (struct rect){ 0, 0, screen->w,
	    screen->h };
}

/* How far it is from a rectangle */
static int
away_from(struct rect r, int x, int y)
{
	int dx = x < r.x ? r.x - x : x >= r.x + r.w ? x - r.x - r.w + 1 : 0;
	int dy = y < r.y ? r.y - y : y >= r.y + r.h ? y - r.y - r.h + 1 : 0;

	return dx + dy;
}

struct rect
monitor_at(int x, int y)
{
	struct rect best = monitor_main();
	int i;

	for (i = 1; i < nmonitors; i++)
		if (away_from(monitors[i], x, y) < away_from(best, x, y))
			best = monitors[i];
	return best;
}

static struct rect
monitor_of(const struct window *w)
{
	return monitor_at(w->at.x + w->at.w / 2, w->at.y + w->at.h / 2);
}

static struct rect
area_of(const struct window *w)
{
	return work_area_on(monitor_of(w));
}

static void compose(struct rect r);
static void card_change(bool on);

static struct rect
whole_screen(void)
{
	return (struct rect){ 0, 0, screen->w, screen->h };
}

static void
copy_free(void)
{
	gpu_out_free(copy);
	copy = NULL;
}

/* Finish the screen, and get these parts of it from the graphics card. */
static struct surface *
screen_copy(const struct rect *r, int n)
{
	struct rect all = whole_screen();

	if (copy == NULL) {
		copy = gpu_out_new(screen->w, screen->h);
		copied = (struct surface){ .w = screen->w, .h = screen->h,
		    .stride = screen->w, .clip = all };
		r = &all;
		n = 1;
	}
	if (copy == NULL || !gpu_finish(screen, copy, r, n))
		return NULL;
	copied.px = gpu_out_px(copy);
	return &copied;
}

const struct surface *
output_picture(void)
{
	struct rect all = whole_screen();
	const struct surface *s = screen->far ? screen_copy(&all, 1) : screen;

	if (s == NULL) {
		/* The card has just stopped working. */
		card_change(false);
		compose(whole_screen());
		s = screen;
	}
	return s;
}

struct rect
grown(struct rect r, int by)
{
	return (struct rect){ r.x - by, r.y - by, r.w + 2 * by, r.h + 2 * by };
}

/* The frame's parts, which some windows don't have */
static int
side(const struct window *w)
{
	return w->bare || w->full ? 0 : BORDER;
}

static int
head(const struct window *w)
{
	return w->bare || w->full ? 0 : TITLE;
}

struct rect
window_area(struct window *w)
{
	return (struct rect){ w->at.x + side(w), w->at.y + head(w), w->w,
	    w->h };
}

/* Where nothing shines through, not even at its corners */
static struct rect
solid(const struct window *w)
{
	return w->maximized || w->full ? w->at : grown(w->at, -14);
}

void
window_over(struct window *w)
{
	struct rect r;

	if (w->app->over == NULL)
		return;
	moved_under = true;
	r = w->app->over(w);
	r.x += window_area(w).x;
	r.y += window_area(w).y;
	damage(r);
}

static void
damage_window(struct window *w)
{
	moved_under = true;
	damage(grown(w->motion.length > 0 ? w->motion.at : w->at, SHADOW));
	window_over(w);
}

/* ---- Windows on the graphics card ---- */

/* What's drawn has to be complete, for tests. */
static bool flat_only;

bool
window_lives(const struct window *w)
{
	return w->app->live != NULL && w->data != NULL && screen != NULL &&
	    screen->far && !flat_only;
}

/* Everything that belongs to a window, on something else than the screen. */
static bool
window_flatten(struct window *w)
{
	bool plain = w->maximized || w->full || w->bare;
	struct rect all = { 0, 0, w->pic->w, w->pic->h };
	struct surface *f = w->flat;

	if (f == NULL || f->w != all.w || f->h != all.h) {
		surface_free(f);
		f = w->flat = gpu_surface(all.w, all.h);
	} else
		gpu_wipe(f);
	if (f == NULL)
		return false;
	blit(f, w->pic, all, 0, 0);
	f->clip = rect_and(all, (struct rect){ side(w), head(w), w->w, w->h });
	w->app->live(w, f, side(w), head(w), all, plain ? 0 : corner(), plain ?
	    0 : corner_low());
	f->clip = all;
	return true;
}

void
window_keep(struct window *w)
{
	if (w->pic == NULL || !window_lives(w) || !window_flatten(w))
		return;
	(void)gpu_finish(NULL, NULL, NULL, 0);
	surface_free(w->pic);
	w->pic = w->flat;
	w->flat = NULL;
}

/* While it moves it's one picture, so that it can get smaller and fade. */
static void
windows_flatten(void)
{
	int i;

	for (i = 0; i < nwindows; i++) {
		struct window *w = stack[i];

		if (w->motion.length > 0 && w->pic != NULL && window_lives(w))
			(void)window_flatten(w);
		else if (w->flat != NULL) {
			surface_free(w->flat);
			w->flat = NULL;
			damage_window(w);
		}
	}
}

/* ---- Movement ---- */

int
motion_time(int usual)
{
	static const int percent[] = { 0, 60, 100, 180 };

	return usual * percent[settings.motion] / 100;
}

void
motion_begin(struct motion *m, struct rect from, struct rect to,
    int alpha_from, int alpha_to, int ms)
{
	m->from = m->at = from;
	m->to = to;
	m->alpha_from = m->alpha = alpha_from;
	m->alpha_to = alpha_to;
	m->start = 0;			/* with the next picture */
	m->length = motion_time(ms);
	if (m->length == 0) {
		m->at = to;
		m->alpha = alpha_to;
	}
}

bool
motion_step(struct motion *m, int64_t now)
{
	float t;

	if (m->length == 0)
		return false;
	if (m->start == 0)
		m->start = now - 8;
	t = (float)(now - m->start) / m->length;
	if (t >= 1) {
		m->length = 0;
		m->at = m->to;
		m->alpha = m->alpha_to;
		return false;
	}
	/* Quick at first, and slower toward the end. */
	t = 1 - (1 - t) * (1 - t) * (1 - t);
#define PART(what) m->at.what = (int)roundf(m->from.what + \
    (m->to.what - m->from.what) * t)
	PART(x);
	PART(y);
	PART(w);
	PART(h);
#undef PART
	m->alpha = (int)(m->alpha_from + (m->alpha_to - m->alpha_from) * t);
	return true;
}

/* The same rectangle, a little smaller. */
static struct rect
shrunk(struct rect r, int percent)
{
	int w = r.w * percent / 100, h = r.h * percent / 100;

	return (struct rect){ r.x + (r.w - w) / 2, r.y + (r.h - h) / 2, w, h };
}

/* ---- Windows ---- */

bool
window_focused(struct window *w)
{
	return focused == w;
}

static void
frame_changed(struct window *w)
{
	if (w != NULL)
		w->frame_dirty = true;
	bar_changed();
}

struct window *
window_full_now(void)
{
	return focused != NULL && focused->full && !focused->minimized &&
	    !focused->dying && focused->at.x == monitor_main().x ? focused :
	    NULL;
}

static void
set_focus(struct window *w)
{
	struct window *old = focused;

	if (w != NULL)
		w->used = ++uses;
	if (old == w)
		return;
	focused = w;
	frame_changed(old);
	frame_changed(w);
	if (old != NULL && !old->dying && old->app->focus != NULL)
		old->app->focus(old, false);
	if (w != NULL && w->app->focus != NULL)
		w->app->focus(w, true);
	if (old != NULL)
		damage_window(old);
	if (w != NULL)
		damage_window(w);
	if ((old != NULL && old->full) || (w != NULL && w->full))
		output_redraw();	/* the bar comes or goes */
}

/* The one that was used last gets the keys. */
static void
focus_other(void)
{
	struct window *best = NULL;
	int i;

	for (i = 0; i < nwindows; i++)
		if (!stack[i]->minimized && !stack[i]->dying &&
		    (best == NULL || stack[i]->used > best->used))
			best = stack[i];
	set_focus(best);
}

int
last_used(struct window **list)
{
	int n, i;

	for (n = 0; n < nwindows; n++) {
		for (i = n; i > 0 && list[i - 1]->used < stack[n]->used; i--)
			list[i] = list[i - 1];
		list[i] = stack[n];
	}
	return n;
}

struct window *
window_find(unsigned id)
{
	int i;

	for (i = 0; i < nwindows; i++)
		if (stack[i]->id == id && !stack[i]->dying)
			return stack[i];
	return NULL;
}

struct window *
window_next(const struct app *app, struct window *after)
{
	int i;

	for (i = 0; i < nwindows && after != NULL; i++)
		if (tasks[i] == after) {
			i++;
			break;
		}
	for (; i < nwindows; i++)
		if (tasks[i]->app == app && !tasks[i]->dying)
			return tasks[i];
	return NULL;
}

void
window_dirty(struct window *w)
{
	if (w != NULL)		/* what's on the login screen isn't in one */
		window_dirty_part(w, (struct rect){ 0, 0, w->w, w->h });
}

void
window_dirty_part(struct window *w, struct rect r)
{
	w->part = w->dirty ? rect_or(w->part, r) : r;
	w->dirty = true;
}

void
windows_redraw(void)
{
	int i;

	for (i = 0; i < nwindows; i++)
		stack[i]->dirty = stack[i]->frame_dirty = true;
	bar_changed();
}

void
window_title(struct window *w, const char *title)
{
	if (strcmp(w->title, title) == 0)
		return;
	snprintf(w->title, sizeof(w->title), "%s", title);
	frame_changed(w);
}

void
window_tick(struct window *w, int ms)
{
	int64_t at = now_ms() + ms;

	if (w->tick_at == 0 || at < w->tick_at)
		w->tick_at = at;
}

/* On top of all others, except for those that stay above. */
static void
to_top(struct window *w)
{
	int i, j;

	for (i = j = 0; i < nwindows; i++)
		if (stack[i] != w)
			stack[j++] = stack[i];
	for (i = nwindows - 1; i > 0 && stack[i - 1]->above && !w->above; i--)
		stack[i] = stack[i - 1];
	stack[i] = w;
}

/* Out of the bar, or from where it is if it's still on its way there. */
static void
come_back(struct window *w)
{
	bool in_bar = w->motion.length == 0;

	if (!in_bar)
		damage_window(w);
	motion_begin(&w->motion, in_bar ? task_place(w) : w->motion.at, w->at,
	    in_bar ? 0 : w->motion.alpha, 255, 220);
}

void
window_show(struct window *w)
{
	w->put_away = false;
	if (stack[nwindows - 1] != w) {
		to_top(w);
		damage_window(w);
	}
	if (w->minimized) {
		w->minimized = false;
		come_back(w);
		damage_window(w);
	}
	set_focus(w);
}

void
window_minimize(struct window *w)
{
	if (w->minimized)
		return;
	w->minimized = true;
	damage(grown(w->at, SHADOW));
	damage_window(w);
	motion_begin(&w->motion, w->motion.length > 0 ? w->motion.at : w->at,
	    task_place(w), w->motion.length > 0 ? w->motion.alpha : 255, 0,
	    220);
	moved_under = true;
	frame_changed(w);
	focus_other();
}

void
show_desktop(void)
{
	bool any = false;
	int i;

	for (i = 0; i < nwindows; i++)
		any |= !stack[i]->minimized;
	for (i = 0; i < nwindows; i++)
		if (any && !stack[i]->minimized) {
			window_minimize(stack[i]);
			stack[i]->put_away = true;
		}
	if (any)
		return;
	for (i = 0; i < nwindows; i++) {
		struct window *w = stack[i];

		if (!w->put_away)
			continue;
		w->put_away = w->minimized = false;
		come_back(w);
		damage_window(w);
	}
	focus_other();
	bar_changed();
}

static void
window_place(struct window *w, struct rect at)
{
	int width, height;

	if (at.w < w->min_w + 2 * side(w))
		at.w = w->min_w + 2 * side(w);
	if (at.h < w->min_h + head(w) + side(w))
		at.h = w->min_h + head(w) + side(w);
	width = at.w - 2 * side(w);
	height = at.h - head(w) - side(w);
	damage_window(w);
	w->motion.length = 0;
	w->at = at;
	damage_window(w);
	if (width != w->w || height != w->h) {
		w->w = width;
		w->h = height;
		w->frame_dirty = true;
		if (w->app->resized != NULL)
			w->app->resized(w);
	}
}

/* Give it a part of the screen, or put it back where it was. */
static void
window_snap(struct window *w, struct rect to)
{
	struct rect from = w->motion.length > 0 ? w->motion.at : w->at;

	if (w->fixed)
		return;
	if (w->full)
		window_full(w, false);
	if (rect_empty(to)) {
		if (!w->maximized)
			return;
		w->maximized = false;
		to = w->restore;
	} else {
		if (!w->maximized)
			w->restore = w->at;
		w->maximized = true;
	}
	w->whole = to.w == area_of(w).w;
	w->frame_dirty = true;
	window_place(w, to);
	if (!w->minimized)
		motion_begin(&w->motion, from, w->at, 255, 255, 200);
}

void
window_center(struct window *w)
{
	struct window *list[MAXWINDOWS];
	struct rect area = work_area_on(monitor_at((int)mouse_x,
	    (int)mouse_y)), at = w->at, on = area;

	if (last_used(list) > 1 && list[0] == w && !list[1]->minimized) {
		area = area_of(list[1]);
		on = list[1]->at;
	}
	at.x = on.x + (on.w - at.w) / 2;
	at.y = on.y + (on.h - at.h) * 2 / 5;
	if (at.x + at.w > area.x + area.w)
		at.x = area.x + area.w - at.w;
	if (at.y + at.h > area.y + area.h)
		at.y = area.y + area.h - at.h;
	at.x = at.x < area.x ? area.x : at.x;
	at.y = at.y < area.y ? area.y : at.y;
	window_place(w, at);
	motion_begin(&w->motion, shrunk(w->at, 93), w->at, 0, 255, 170);
	damage_window(w);
}

/* Another size for what's in it, around the same middle */
void
window_fit(struct window *w, int width, int height)
{
	struct rect area = area_of(w), from = w->motion.length > 0 ?
	    w->motion.at : w->at, to = { 0, w->at.y, width + 2 * side(w),
	    height + head(w) + side(w) };

	if (w->maximized || (width == w->w && height == w->h))
		return;
	to.x = w->at.x + (w->at.w - to.w) / 2;
	if (to.x + to.w > area.x + area.w)
		to.x = area.x + area.w - to.w;
	if (to.y + to.h > area.y + area.h)
		to.y = area.y + area.h - to.h;
	to.x = to.x < area.x ? area.x : to.x;
	to.y = to.y < area.y ? area.y : to.y;
	window_place(w, to);
	if (!w->minimized)
		motion_begin(&w->motion, from, w->at, 255, 255, 140);
}

void
window_sized(struct window *w, int width, int height)
{
	struct rect to = { w->at.x, w->at.y, width + 2 * side(w), height +
	    head(w) + side(w) };

	if (w->maximized || w->full || (width == w->w && height == w->h))
		return;
	/* The edge that isn't being pulled stays where it is. */
	if (drag == w && drag_hit < HIT_TITLE) {
		if (drag_hit & HIT_LEFT)
			to.x += w->at.w - to.w;
		if (drag_hit & HIT_TOP)
			to.y += w->at.h - to.h;
	}
	window_place(w, to);
}

void
window_full(struct window *w, bool on)
{
	struct rect from = w->motion.length > 0 ? w->motion.at : w->at;

	if (w->full == on || drag == w)
		return;
	if (on)
		w->before = w->at;
	damage_window(w);
	w->full = on;
	w->frame_dirty = true;
	window_place(w, on ? monitor_of(w) : w->maximized && w->whole ?
	    area_of(w) : w->before);
	if (!w->minimized)
		motion_begin(&w->motion, from, w->at, 255, 255, 200);
	bar_changed();
	output_redraw();
}

void
window_bare(struct window *w, bool on)
{
	struct rect to = w->at;
	int was_side = side(w), was_head = head(w);

	if (w->bare == on)
		return;
	damage_window(w);
	w->bare = on;
	w->frame_dirty = true;
	if (w->maximized || w->full) {
		window_place(w, to);
		return;
	}
	to.w += 2 * (side(w) - was_side);
	to.h += head(w) + side(w) - was_head - was_side;
	window_place(w, to);
}

static struct rect
half(struct rect r, bool right)
{
	int w = r.w / 2;

	return right ? (struct rect){ r.x + w, r.y, r.w - w, r.h } :
	    (struct rect){ r.x, r.y, w, r.h };
}

static struct rect
quarter(struct rect area, bool right, bool low)
{
	struct rect r = half(area, right);
	int h = r.h / 2;

	return low ? (struct rect){ r.x, r.y + h, r.w, r.h - h } :
	    (struct rect){ r.x, r.y, r.w, h };
}

void
window_half(struct window *w, bool right)
{
	window_snap(w, half(area_of(w), right));
}

void
window_toggle_max(struct window *w)
{
	window_snap(w, w->maximized ? (struct rect){ 0 } : area_of(w));
}

struct window *
window_new(const struct app *app, void *data, const char *title, int width,
    int height)
{
	struct rect area = work_area_on(monitor_at((int)mouse_x,
	    (int)mouse_y));
	struct window *w;
	static int step;

	if (nwindows == MAXWINDOWS || (w = calloc(1, sizeof(*w))) == NULL)
		return NULL;
	if (width > area.w - 40)
		width = area.w - 40;
	if (height > area.h - TITLE - 20)
		height = area.h - TITLE - 20;
	w->app = app;
	w->data = data;
	w->id = ++ids;
	w->w = width;
	w->h = height;
	w->min_w = 160;
	w->min_h = 60;
	snprintf(w->title, sizeof(w->title), "%s", title);
	w->at.w = width + 2 * BORDER;
	w->at.h = height + TITLE + BORDER;
	/* Each one a little further down than the last. */
	w->at.x = (area.w - w->at.w) / 2 + (step % 5 - 2) * 34;
	w->at.y = (area.h - w->at.h) / 2 + (step % 5 - 2) * 30;
	step += 3;
	if (w->at.x + w->at.w > area.w)
		w->at.x = area.w - w->at.w;
	if (w->at.y + w->at.h > area.h)
		w->at.y = area.h - w->at.h;
	w->at.x = w->at.x < 0 ? 0 : w->at.x;
	w->at.x += area.x;
	w->at.y = (w->at.y < 0 ? 0 : w->at.y) + area.y;
	w->dirty = w->frame_dirty = true;
	tasks[nwindows] = w;
	stack[nwindows++] = w;
	to_top(w);
	motion_begin(&w->motion, shrunk(w->at, 93), w->at, 0, 255, 170);
	damage_window(w);
	set_focus(w);
	return w;
}

void
window_close(struct window *w)
{
	if (!w->dying && (w->app->closing == NULL || w->app->closing(w)))
		w->dying = true;
}

void
window_kill(struct window *w)
{
	w->dying = true;
}

static void
window_reap(struct window *w)
{
	struct ghost *g = NULL;
	int i, j;

	damage_window(w);
	for (i = j = 0; i < nwindows; i++)
		if (stack[i] != w)
			stack[j++] = stack[i];
	for (i = j = 0; i < nwindows; i++)
		if (tasks[i] != w)
			tasks[j++] = tasks[i];
	nwindows--;
	if (hover_window == w) {
		hover_window = NULL;
		hover_hit = HIT_NONE;
		set_pointer(HIT_NONE, NULL);
	}
	if (grab == w)
		grab = NULL;
	if (drag == w) {
		drag = NULL;
		damage(snap);
		snap = (struct rect){ 0 };
	}
	shell_forget();
	if (focused == w)
		focused = NULL;
	if (w->app->closed != NULL)
		w->app->closed(w);
	for (i = 0; i < GHOSTS; i++)
		if (ghosts[i].pic == NULL)
			g = &ghosts[i];
	surface_free(w->flat);
	if (g != NULL && w->pic != NULL && !w->minimized &&
	    settings.motion > 0) {
		g->pic = w->pic;
		motion_begin(&g->motion, w->at, shrunk(w->at, 94), 255, 0,
		    140);
	} else
		surface_free(w->pic);
	free(w);
	bar_changed();
	if (focused == NULL)
		focus_other();
}

static struct rect
title_button(struct window *w, int i)
{
	int x = settings.buttons_left ? 3 + i * 21 : w->at.w - 25 - i * 21;

	return (struct rect){ x, 2, 22, 22 };
}

static void
frame_paint(struct window *w, struct surface *s, bool active)
{
	static const uint32_t ball[3][2] = { { 0xffa3201a, 0xffff8272 },
	    { 0xff1b3f9a, 0xff6cc0fa }, { 0xff59626c, 0xffe4e9ee } };
	int width = w->at.w, i, room, tw, x;

	/* It goes on into the rest of the window without an edge: they're one
	 * piece of steel. */
	steel(s, (struct rect){ 0, 0, width, TITLE }, active ? theme.title_top :
	    theme.dim_top, theme.steel, 3);
	fill(s, (struct rect){ 0, 1, width, 1 }, theme.shine);
	for (i = 0; i < 3; i++) {
		struct rect r = title_button(w, i);
		float cx = r.x + 11, cy = r.y + 11;
		bool over = hover_window == w && (int)hover_hit == HIT_CLOSE +
		    i;
		uint32_t pale = settings.shape == SHAPE_SQUARE && !theme.dark ?
		    0xd0626b74 : 0xb0ffffff;
		uint32_t mark = active || over ? 0xf0ffffff : pale;

		if (w->fixed && i > 0)
			break;
		if (over)
			glass_draw(s, cx, cy, 9.5f, 0x501b3f9a, 0x50a0d8ff);
		if (active || over)
			glass_draw(s, cx, cy, 7.5f, ball[i][0], ball[i][1]);
		else
			glass_draw(s, cx, cy, 7.5f, theme.dark ? 0xff3a424b :
			    0xff9aa1a8, theme.dark ? 0xff66717c : 0xffd3d8dc);
		if (i == 2)
			mark = active || over ? 0xff2c333a : pale;
		if (i == 0) {
			line(s, cx - 2.5f, cy - 2.5f, cx + 2.5f, cy + 2.5f,
			    1.5f, mark);
			line(s, cx - 2.5f, cy + 2.5f, cx + 2.5f, cy - 2.5f,
			    1.5f, mark);
		} else {
			line(s, cx - 3, cy, cx + 3, cy, 1.5f, mark);
			if (i == 1)
				line(s, cx, cy - 3, cx, cy + 3, 1.5f, mark);
		}
	}
	window_icon(s, w, settings.buttons_left ? width - 25 : 9, 5, 16);
	room = width - 2 * (w->fixed ? 32 : 76);
	tw = text_width(w->title, 13, TEXT_BOLD);
	x = tw < room ? (width - tw) / 2 : (width - room) / 2;
	if (!theme.dark)
		text_fit(s, x, 19, room, w->title, 13, TEXT_BOLD, 0xb0ffffff);
	text_fit(s, x, 18, room, w->title, 13, TEXT_BOLD, active ?
	    theme.title_ink : theme.dim_ink);
}

static void picture_check(const char *, const struct surface *,
    const struct surface *);

/* Everything in this part of the window's picture */
static void
window_draw(struct window *w, struct surface *s, struct rect part)
{
	bool active = window_focused(w);
	int round = w->maximized ? 0 : corner(), i;
	int low = w->maximized ? 0 : corner_low();
	struct rect frame = { 0, 0, s->w, s->h };
	struct surface view;

	s->clip = part;
	if (w->bare || w->full) {
		surface_erase(s, part);
		view = surface_view(s, frame);
		w->app->paint(w, &view);
		s->clip = frame;
		return;
	}
	/* The line around it is a bit see-through, so it can't be drawn over the
	 * last one. */
	surface_erase(s, (struct rect){ 0, TITLE, BORDER, s->h - TITLE });
	surface_erase(s, (struct rect){ s->w - BORDER, TITLE, BORDER, s->h -
	    TITLE });
	surface_erase(s, (struct rect){ 0, s->h - BORDER, s->w, BORDER });
	frame_paint(w, s, active);
	plate_draw(s, (struct rect){ 0, TITLE, BORDER, s->h - TITLE });
	plate_draw(s, (struct rect){ s->w - BORDER, TITLE, BORDER, s->h -
	    TITLE });
	plate_draw(s, (struct rect){ 0, s->h - BORDER, s->w, BORDER });
	fill(s, (struct rect){ 1, 2, 1, s->h - 3 }, theme.lip);
	fill(s, (struct rect){ s->w - 2, TITLE, 1, s->h - TITLE - 1 },
	    0x20000000);
	fill(s, (struct rect){ 1, s->h - 2, s->w - 2, 1 }, 0x30000000);
	view = surface_view(s, (struct rect){ BORDER, TITLE, w->w, w->h });
	w->app->paint(w, &view);
	for (i = 0; i < 4; i++) {
		int c = (i & 2 ? low : round) + 1;

		if (c == 1)
			continue;
		surface_clip(s, (struct rect){ i & 1 ? s->w - c : 0, i & 2 ?
		    s->h - c : 0, c, c });
		round_cut(s, frame, round, low);
		s->clip = part;
	}
	round_line(s, frame, round, low, 1, active ? theme.frame :
	    theme.frame_dim);
	s->clip = frame;
}

/* For tests: a window that was painted in part looks as if it was painted
 * from scratch. */
static void
window_check(struct window *w)
{
	struct surface *s = surface_new(w->pic->w, w->pic->h);

	if (s == NULL)
		die("no memory for a window");
	window_draw(w, s, s->clip);
	picture_check(w->title, w->pic, s);
	surface_free(s);
}

static void
window_paint(struct window *w)
{
	int width = w->at.w, height = w->at.h;
	struct rect all = { 0, 0, width, height }, part = w->part;

	if (w->pic == NULL || w->pic->w != width || w->pic->h != height) {
		surface_free(w->pic);
		w->pic = surface_new(width, height);
		if (w->pic == NULL)
			die("no memory for a window");
		w->frame_dirty = true;
	}
	/* The border goes with what's beside it. */
	part = rect_and((struct rect){ part.x, part.y + head(w), part.w + 2 *
	    side(w), part.h + side(w) }, (struct rect){ 0, head(w), width,
	    height - head(w) });
	if (w->frame_dirty)
		part = all;
	window_draw(w, w->pic, part);
	if (output.check && part.h < height - head(w))
		window_check(w);
	w->dirty = w->frame_dirty = false;
	damage_changes(w->pic, part, w->at.x, w->at.y);
	if (w->motion.length > 0)
		damage_window(w);
}

/* ---- The background ---- */

/* Until the new one is there, the old one is stretched. */
static void
wall_fit(int w, int h)
{
	struct surface *s = surface_new(w, h);

	if (s == NULL)
		die("no memory for a screen of %dx%d", w, h);
	surface_clear(s, 0xff101a30);
	if (wallpaper != NULL)
		blit_stretched(s, wallpaper, (struct rect){ 0, 0, w, h }, 255);
	surface_free(wallpaper);
	surface_free(old_wall);
	surface_free(mixed_wall);
	old_wall = mixed_wall = NULL;
	wallpaper = s;
	space_free(space);
	space = NULL;
}

static void
wall_change(void)
{
	if (wall_busy())
		wall_again = true;
	else
		wall_fd = wall_start(screen->w, screen->h);
}

static void
wall_arrived(void)
{
	bool failed = false;
	struct space *moves = NULL;
	struct surface *s = wall_take(&failed, &moves);

	if (wall_again) {
		surface_free(s);
		space_free(moves);
		wall_again = false;
		wall_change();
		return;
	}
	if (failed) {
		if (settings.wallpaper == WALL_PICTURE) {
			toast("This picture can't be read: %s",
			    base_name(settings.picture));
			settings.wallpaper = WALL_PLANET;
			desk_settings();
		}
		return;
	}
	if (s == NULL || s->w != screen->w || s->h != screen->h) {
		surface_free(s);
		space_free(moves);
		return;
	}
	space_free(space);
	space = moves;
	if (space != NULL && gpu_on())
		space_far(space);
	space_ms = space_last = space_at = 0;
	surface_free(old_wall);
	old_wall = NULL;
	if (settings.motion > 0) {
		old_wall = wallpaper;
		if (mixed_wall == NULL)
			mixed_wall = surface_new(s->w, s->h);
		wall_since = 0;
	} else
		surface_free(wallpaper);
	wallpaper = s;
	bar_wallpaper();
	output_redraw();
}

/* ---- Putting it together ---- */

static struct rect
pointer_rect(void)
{
	if (own_pointer)
		return (struct rect){ (int)mouse_x - own_at.x, (int)mouse_y -
		    own_at.y, own_at.w, own_at.h };
	return (struct rect){ (int)mouse_x - POINTER_HOT,
	    (int)mouse_y - POINTER_HOT, POINTER_SIZE, POINTER_SIZE };
}

void
box_shadow(struct surface *s, struct rect r, int size, int alpha)
{
	struct rect hole = grown(r, -14);

	if (!settings.shadows || alpha <= 0)
		return;
	if (hole.w <= 0 || hole.h <= 0)
		hole = (struct rect){ 0 };
	r.y += size * 2 / 5;
	shadow(s, r, size, (uint32_t)((size > 10 ? 0xa0 : 0x70) * alpha / 255)
	    << 24 | 0x000814, hole);
}

/* What the window shows, on the screen as it is */
static void
window_live(struct window *w)
{
	bool plain = w->maximized || w->full || w->bare;
	struct rect before = surface_clip(screen, window_area(w));

	if (!rect_empty(screen->clip))
		w->app->live(w, screen, window_area(w).x, window_area(w).y,
		    w->at, plain ? 0 : corner(), plain ? 0 : corner_low());
	screen->clip = before;
}

static void
picture_draw(struct surface *pic, struct rect at, int alpha, bool flat,
    bool active)
{
	if (pic == NULL || rect_empty(rect_and(grown(at, SHADOW),
	    screen->clip)))
		return;
	if (!flat)
		box_shadow(screen, at, active ? 16 : 9, alpha);
	blit_stretched(screen, pic, at, alpha);
}

static bool
window_visible(struct window *w)
{
	return w->pic != NULL && (!w->minimized || w->motion.length > 0);
}

/* Nothing of the background is seen here, so it doesn't have to move. */
static bool
covered(struct rect r)
{
	int i;

	if (rect_contains(bar_rect(), r))
		return true;
	for (i = 0; i < nwindows; i++) {
		struct window *w = stack[i];

		if (window_visible(w) && w->motion.length == 0 &&
		    rect_contains(solid(w), r))
			return true;
	}
	return false;
}

static void
space_step(int64_t now)
{
	struct region changed = { .n = 0 };
	int i, next;

	/* While it installs, the computer has better things to do. */
	if (space != NULL && install_busy())
		space_at = now + 1000;
	if (space == NULL || now < space_at)
		return;
	/* It rests while nobody can see it, and then goes on from there. */
	if (space_last != 0)
		space_ms += now - space_last < 100 ? now - space_last : 100;
	space_last = now;
	next = space_draw(space, wallpaper, space_ms, covered, &changed);
	for (i = 0; i < changed.n; i++)
		damage(changed.r[i]);
	space_at = now + next;
}

/* The background and the windows from the lowest to this one. What a window
 * covers completely isn't drawn at all, however many are under it. */
static void
compose_windows(struct rect r, int top)
{
	struct rect in = { 0 }, around;
	struct window *w = NULL;
	bool moves;

	if (rect_empty(r))
		return;
	for (; top >= 0; top--) {
		w = stack[top];
		moves = w->motion.length > 0;
		around = moves ? w->motion.at : w->at;
		if (window_visible(w) && !rect_empty(rect_and(grown(around,
		    SHADOW), r)))
			break;
	}
	if (top < 0) {
		bool mixed = old_wall != NULL && mixed_wall != NULL;

		screen->clip = r;
		if (mixed && screen->far) {
			blit_opaque(screen, old_wall, r, r.x, r.y);
			blit_alpha(screen, wallpaper, 0, 0, wall_mixed);
		} else
			blit_opaque(screen, mixed ? mixed_wall : wallpaper, r,
			    r.x, r.y);
		return;
	}
	/* The corners are round, so only what's inside of them is solid. */
	if (!moves)
		in = rect_and(solid(w), r);
	if (rect_empty(in))
		compose_windows(r, top - 1);
	else {
		int right = in.x + in.w, below = in.y + in.h;

		compose_windows((struct rect){ r.x, r.y, r.w, in.y - r.y },
		    top - 1);
		compose_windows((struct rect){ r.x, below, r.w, r.y + r.h -
		    below }, top - 1);
		compose_windows((struct rect){ r.x, in.y, in.x - r.x, in.h },
		    top - 1);
		compose_windows((struct rect){ right, in.y, r.x + r.w - right,
		    in.h }, top - 1);
	}
	screen->clip = r;
	picture_draw(w->flat != NULL ? w->flat : w->pic, around, moves ?
	    w->motion.alpha : 255, !moves && (w->maximized || w->full),
	    window_focused(w));
	if (w->flat == NULL && window_lives(w))
		window_live(w);
}

static void
compose(struct rect r)
{
	bool behind = gate_shut();	/* nothing of the windows is seen */
	int i;

	compose_windows(r, behind || quitting ? -1 : nwindows - 1);
	screen->clip = r;
	if (quitting)
		goto done;
	if (behind) {
		gate_draw(screen);
		goto pointer;
	}
	for (i = 0; i < GHOSTS; i++)
		if (ghosts[i].pic != NULL)
			picture_draw(ghosts[i].pic, ghosts[i].motion.at,
			    ghosts[i].motion.alpha, false, true);
	for (i = 0; i < nwindows; i++)
		if (stack[i]->app->over_draw != NULL && !stack[i]->minimized)
			stack[i]->app->over_draw(stack[i], screen,
			    window_area(stack[i]).x, window_area(stack[i]).y);
	if (!rect_empty(snap)) {
		struct rect in = grown(snap_motion.at, -8);
		int a = snap_motion.alpha * 0x58 / 255;

		round_fill(screen, in, corner(), corner_low(), (uint32_t)a <<
		    24 | (theme.accent_top & 0xffffff), (uint32_t)a << 24 |
		    (theme.accent & 0xffffff));
		round_line(screen, in, corner(), corner_low(), 2, (uint32_t)a * 2
		    << 24 | (theme.accent_top & 0xffffff));
	}
	shell_draw(screen);
pointer:
	if (own_pointer && !no_pointer) {
		if (own_pic != NULL)
			blit_stretched(screen, own_pic, pointer_rect(), 255);
	} else if (!no_pointer)
		blit(screen, pointers[pointer], (struct rect){ 0, 0,
		    POINTER_SIZE, POINTER_SIZE }, pointer_rect().x,
		    pointer_rect().y);
done:
	screen->clip = (struct rect){ 0, 0, screen->w, screen->h };
}

/* For tests: these are the same. */
static void
picture_check(const char *what, const struct surface *is,
    const struct surface *should)
{
	int x, y;

	for (y = 0; y < is->h; y++)
		for (x = 0; x < is->w; x++) {
			uint32_t a = is->px[(size_t)y * is->stride + x];
			uint32_t b = should->px[(size_t)y * should->stride + x];

			if (a != b)
				die("%s is out of date at %d, %d: %08x, not "
				    "%08x", what, x, y, a, b);
		}
}

/* The graphics card rounds in its own way, and the edges of rocks may come out a
 * little different. Nothing else may. */
static void
card_check(const struct surface *is, const struct surface *should)
{
	int x, y, i, many = 0, most = 0, mx = 0, my = 0;

	for (y = 0; y < is->h; y++)
		for (x = 0; x < is->w; x++) {
			uint32_t a = is->px[(size_t)y * is->stride + x];
			uint32_t b = should->px[(size_t)y * should->stride + x];
			int off = 0;

			for (i = 0; i < 24 && a != b; i += 8) {
				int d = abs((int)(a >> i & 255) - (int)(b >> i &
				    255));

				off = d > off ? d : off;
			}
			many += off > 6;
			if (off > most) {
				most = off;
				mx = x;
				my = y;
			}
		}
	if (many > is->w * is->h / 2000 || most > 48)
		die("the graphics card draws %d pixels in another way, most of "
		    "all at %d, %d: %08x, not %08x", many, mx, my,
		    is->px[(size_t)my * is->stride + mx],
		    should->px[(size_t)my * should->stride + mx]);
	if (getenv("BDE_CARD_CHECK") != NULL)
		fprintf(stderr, "card: %d %d at %d %d\n", many, most, mx, my);
}

/* For tests: the screen looks as if all of it was drawn again. */
static void
screen_check(void)
{
	struct surface *was = screen, *should = surface_new(was->w, was->h);
	const struct surface *is = output_picture();
	int i;

	if (should == NULL)
		die("no memory for a screen");
	if (screen != was) {
		surface_free(should);
		return;		/* the card stopped working just now */
	}
	/* The last picture of a window may be on the graphics card only. */
	for (i = 0; i < GHOSTS; i++)
		if (ghosts[i].pic != NULL && ghosts[i].pic->far) {
			surface_free(should);
			return;
		}
	for (i = 0; i < nwindows && was->far; i++) {
		struct window *w = stack[i];

		if (!window_lives(w) || !window_visible(w))
			continue;
		flat_only = true;
		surface_free(w->flat);
		w->flat = surface_new(w->pic->w, w->pic->h);
		if (w->flat == NULL)
			die("no memory for a window");
		window_draw(w, w->flat, w->flat->clip);
		flat_only = false;
	}
	if (was->far && old_wall != NULL && mixed_wall != NULL)
		blit_between(mixed_wall, old_wall, wallpaper, mixed_wall->clip,
		    wall_mixed);
	screen = should;
	compose(should->clip);
	screen = was;
	if (was->far)
		card_check(is, should);
	else
		picture_check("the screen", is, should);
	surface_free(should);
	for (i = 0; i < nwindows && was->far; i++) {
		surface_free(stack[i]->flat);
		stack[i]->flat = NULL;
	}
}

static bool
moving(void)
{
	int i;

	for (i = 0; i < nwindows; i++)
		if (stack[i]->motion.length > 0)
			return true;
	for (i = 0; i < GHOSTS; i++)
		if (ghosts[i].pic != NULL)
			return true;
	return old_wall != NULL || snap_motion.length > 0;
}

static void
step_motions(int64_t now)
{
	int i, t;

	for (i = 0; i < nwindows; i++) {
		struct window *w = stack[i];

		if (w->motion.length == 0)
			continue;
		damage_window(w);
		motion_step(&w->motion, now);
		if (!w->minimized || w->motion.length > 0)
			damage_window(w);
	}
	for (i = 0; i < GHOSTS; i++) {
		struct ghost *g = &ghosts[i];

		if (g->pic == NULL)
			continue;
		damage(grown(g->motion.at, SHADOW));
		if (motion_step(&g->motion, now))
			damage(grown(g->motion.at, SHADOW));
		else {
			surface_free(g->pic);
			g->pic = NULL;
		}
	}
	if (snap_motion.length > 0) {
		damage(snap_motion.at);
		motion_step(&snap_motion, now);
		damage(snap_motion.at);
	}
	if (old_wall != NULL) {
		if (wall_since == 0)
			wall_since = now - 8;
		t = (int)((now - wall_since) * 256 / (motion_time(450) + 1));
		wall_mixed = t;
		if (t >= 256 || mixed_wall == NULL) {
			surface_free(old_wall);
			surface_free(mixed_wall);
			old_wall = mixed_wall = NULL;
		} else if (!screen->far)
			blit_between(mixed_wall, old_wall, wallpaper,
			    mixed_wall->clip, t);
		output_redraw();
	}
}

/* ---- With the graphics card, or without ---- */

static void
screen_new(int w, int h)
{
	copy_free();
	surface_free(screen);
	screen = gpu_on() ? gpu_surface(w, h) : NULL;
	if (screen == NULL)
		screen = surface_new(w, h);
	if (screen == NULL)
		die("no memory for a screen of %dx%d", w, h);
	damaged.n = 0;
}

/* Take the card into use, or do without it from now on. Every picture is still
 * here, except for those that programs have drawn on the card themselves. */
static void
card_change(bool on)
{
	int i, w = screen != NULL ? screen->w : 0;
	int h = screen != NULL ? screen->h : 0;

	if (on == gpu_on() && (screen == NULL || screen->far == on))
		return;
	copy_free();
	for (i = 0; i < nwindows; i++) {
		surface_free(stack[i]->flat);
		stack[i]->flat = NULL;
	}
	for (i = 0; i < GHOSTS; i++)
		if (ghosts[i].pic != NULL && ghosts[i].pic->far) {
			surface_free(ghosts[i].pic);
			ghosts[i].pic = NULL;
		}
	if (on)
		(void)gpu_start(output.device);
	else
		gpu_stop();
	serve_card();
	if (output.card != NULL)
		output.card();
	if (screen == NULL)
		return;
	screen_new(w, h);
	if (space != NULL)
		space_far(space);
	windows_redraw();
	output_redraw();
}

const char *
card_name(void)
{
	return gpu_name();
}

/* Show what's damaged. False if the card has stopped working. */
static bool
screen_show(void)
{
	struct surface *s = screen;

	/* Other things may have been drawn that aren't seen yet. */
	if (damaged.n == 0)
		return !screen->far || gpu_finish(NULL, NULL, NULL, 0);
	if (screen->far && !output.far)
		s = screen_copy(damaged.r, damaged.n);
	if (s != NULL)
		output.present(s, damaged.r, damaged.n);
	return !screen->far || gpu_on();
}

static void
render(int64_t now)
{
	int i;

	if (screen->far && !gpu_on())
		card_change(false);
	space_here = output.check;
	step_motions(now);
	shell_step(now);
	space_step(now);
	for (i = 0; i < nwindows; i++)
		if (window_visible(stack[i]) || !stack[i]->minimized)
			if (stack[i]->dirty || stack[i]->frame_dirty)
				window_paint(stack[i]);
	shell_paint();
	gate_paint();
	if (screen->far)
		windows_flatten();
	for (i = 0; i < damaged.n; i++)
		compose(damaged.r[i]);
	if (!screen_show()) {
		card_change(false);
		return;
	}
	damaged.n = 0;
	if (output.check)
		screen_check();
	serve_shown();
}

static bool
render_needed(void)
{
	int i;

	if ((space != NULL && now_ms() >= space_at) || serve_waiting())
		return true;
	for (i = 0; i < nwindows; i++)
		if (!stack[i]->minimized && (stack[i]->dirty ||
		    stack[i]->frame_dirty))
			return true;
	return damaged.n > 0 || moving() || shell_needs_paint() ||
	    gate_needs_paint();
}

/* ---- The mouse ---- */

static enum hit
hit_test(struct window *w, int x, int y)
{
	struct rect at = w->at;
	int hit = HIT_NONE, i;
	bool sizes = !w->fixed && !w->maximized && !w->full;

	if (w->minimized || !rect_has(sizes ? grown(at, GRIP) : at, x, y))
		return HIT_NONE;
	x -= at.x;
	y -= at.y;
	if (head(w) == 0) {
		/* All of it is the app's, and the edge is around it. */
		if (rect_has((struct rect){ 0, 0, at.w, at.h }, x, y))
			return HIT_INSIDE;
		return (x < 14 ? HIT_LEFT : x >= at.w - 14 ? HIT_RIGHT : 0) |
		    (y < 14 ? HIT_TOP : y >= at.h - 14 ? HIT_BOTTOM : 0);
	}
	for (i = 0; i < (w->fixed ? 1 : 3); i++)
		if (rect_has(title_button(w, i), x, y))
			return HIT_CLOSE + i;
	if (sizes) {
		int c = 14;
		bool edge = x < BORDER || y < 3 || x >= at.w - BORDER || y >=
		    at.h - BORDER;

		if (x < BORDER || (edge && x < c))
			hit |= HIT_LEFT;
		else if (x >= at.w - BORDER || (edge && x >= at.w - c))
			hit |= HIT_RIGHT;
		if (y < 3 || (edge && y < c))
			hit |= HIT_TOP;
		else if (y >= at.h - BORDER || (edge && y >= at.h - c))
			hit |= HIT_BOTTOM;
		if (hit != HIT_NONE)
			return hit;
	}
	return y < TITLE ? HIT_TITLE : HIT_INSIDE;
}

static void
send_mouse(struct window *w, enum mouse_what what, int button, float wheel)
{
	struct mouse m = { .what = what, .button = button, .wheel = wheel,
	    .clicks = clicks, .held = held[0x110], .mods = mods };

	m.x = (int)mouse_x - window_area(w).x;
	m.y = (int)mouse_y - window_area(w).y;
	if (w->app->mouse != NULL)
		w->app->mouse(w, &m);
}

static void
set_pointer(enum hit hit, struct window *w)
{
	enum pointer p = POINTER_ARROW;

	if (hit > 0 && hit < HIT_TITLE) {
		bool across = hit & (HIT_LEFT | HIT_RIGHT);
		bool down = hit & (HIT_TOP | HIT_BOTTOM);

		p = across && down ? (hit == (HIT_LEFT | HIT_TOP) ||
		    hit == (HIT_RIGHT | HIT_BOTTOM) ? POINTER_FALLING :
		    POINTER_RISING) : across ? POINTER_WIDTH : POINTER_HEIGHT;
	} else if (hit == HIT_INSIDE)
		p = w->text ? POINTER_TEXT : (enum pointer)w->pointer;
	if (hit == HIT_INSIDE && (w->cursor != NULL || w->no_cursor)) {
		struct rect at = { w->hot_x, w->hot_y, 0, 0 };

		if (w->cursor != NULL && !w->no_cursor) {
			at.w = w->cursor->w;
			at.h = w->cursor->h;
		}
		if (own_pointer && own_pic == w->cursor && memcmp(&at, &own_at,
		    sizeof(at)) == 0)
			return;
		damage(pointer_rect());
		own_pointer = true;
		own_pic = w->no_cursor ? NULL : w->cursor;
		own_at = at;
		damage(pointer_rect());
	} else if (p != pointer || own_pointer) {
		damage(pointer_rect());
		own_pointer = false;
		own_pic = NULL;
		pointer = p;
		damage(pointer_rect());
	}
}

void
pointer_changed(void)
{
	/* It may be another picture in the same place. */
	damage(pointer_rect());
	own_at.w = -1;
	if (drag == NULL)
		set_pointer(hover_hit, hover_window);
	else
		set_pointer(HIT_NONE, NULL);
}

static void
gate_send(enum mouse_what what, int button)
{
	gate_mouse(&(struct mouse){ .what = what, .button = button,
	    .x = (int)mouse_x, .y = (int)mouse_y, .clicks = 1, .mods = mods });
}

/* Find out what is under the pointer. */
static void
look_under(void)
{
	int x = (int)mouse_x, y = (int)mouse_y, i;
	struct window *w = NULL;
	enum hit hit = HIT_NONE;

	if (drag != NULL)
		return;
	if (gate_shut())
		;	/* nobody gets it */
	else if (grab != NULL && !shell_open()) {
		w = grab;	/* it keeps the mouse */
		hit = HIT_INSIDE;
	} else if (!shell_point(x, y)) {
		for (i = nwindows - 1; i >= 0 && hit == HIT_NONE; i--)
			if (stack[i]->app->over_at != NULL &&
			    !stack[i]->minimized && !stack[i]->dying &&
			    stack[i]->app->over_at(stack[i], x -
			    window_area(stack[i]).x, y -
			    window_area(stack[i]).y)) {
				hit = HIT_INSIDE;
				w = stack[i];
			}
		for (i = nwindows - 1; i >= 0 && hit == HIT_NONE; i--)
			if ((hit = hit_test(stack[i], x, y)) != HIT_NONE)
				w = stack[i];
	}
	if (w != hover_window || hit != hover_hit) {
		if (hover_window != NULL) {
			if (hover_hit >= HIT_CLOSE)
				hover_window->frame_dirty = true;
			if (hover_hit == HIT_INSIDE && grab == NULL)
				send_mouse(hover_window, MOUSE_LEAVE, 0, 0);
		}
		if (w != NULL && hit >= HIT_CLOSE)
			w->frame_dirty = true;
		hover_window = w;
		hover_hit = hit;
	}
	if (grab == NULL)
		set_pointer(hit, w);
}

static void
snap_to(struct rect to)
{
	if (memcmp(&to, &snap, sizeof(to)) == 0)
		return;
	if (!rect_empty(snap))
		damage(rect_or(snap, snap_motion.at));
	if (!rect_empty(to))
		motion_begin(&snap_motion, rect_empty(snap) ? drag->at :
		    snap_motion.at, to, rect_empty(snap) ? 0 : 255, 255, 160);
	snap = to;
	damage(rect_or(snap, snap_motion.at));
}

static void
drag_to(int x, int y)
{
	struct rect r = drag_from, m = monitor_at(x, y), area =
	    work_area_on(m), to = { 0 };
	struct window *w = drag;

	if (drag_hit == HIT_TITLE) {
		int near = m.h / 6;
		/* Not where the next screen begins */
		bool left = x <= m.x && away_from(monitor_at(m.x - 1, y), m.x -
		    1, y) > 0, right = x >= m.x + m.w - 1 && away_from(
		    monitor_at(m.x + m.w, y), m.x + m.w, y) > 0;

		if (!drag_moved && abs(x - down_x) + abs(y - down_y) < 5)
			return;
		drag_moved = true;
		if (w->maximized) {
			/* Pull it out, keeping the pointer on its title. */
			drag_dx = drag_dx * w->restore.w / w->at.w;
			drag_dy = drag_dy > head(w) ? drag_dy * w->restore.h /
			    w->at.h : drag_dy;
			w->maximized = false;
			w->frame_dirty = true;
			window_place(w, w->restore);
		}
		r = w->at;
		r.x = x - drag_dx;
		r.y = y - drag_dy;
		if (r.y > area.y + area.h - TITLE)
			r.y = area.y + area.h - TITLE;
		if (r.y < area.y)
			r.y = area.y;
		window_place(w, r);
		if (!w->fixed) {
			if ((left || right) && y < near)
				to = quarter(area, right, false);
			else if ((left || right) && y > m.y + m.h - near)
				to = quarter(area, right, true);
			else if (left || right)
				to = half(area, right);
			else if (y <= m.y)
				to = area;
		}
		snap_to(to);
		return;
	}
	if (drag_hit & HIT_RIGHT)
		r.w += x - down_x;
	if (drag_hit & HIT_BOTTOM)
		r.h += y - down_y;
	if (drag_hit & HIT_LEFT) {
		r.w -= x - down_x;
		if (r.w < w->min_w + 2 * side(w))
			r.w = w->min_w + 2 * side(w);
		r.x = drag_from.x + drag_from.w - r.w;
	}
	if (drag_hit & HIT_TOP) {
		r.h -= y - down_y;
		if (r.h < w->min_h + head(w) + side(w))
			r.h = w->min_h + head(w) + side(w);
		r.y = drag_from.y + drag_from.h - r.h;
	}
	window_place(w, r);
}

void
input_at(float x, float y)
{
	int ox = (int)mouse_x, oy = (int)mouse_y;

	struct rect m = monitor_at((int)floorf(x), (int)floorf(y));

	/* Beyond the edge of a screen there may be another. */
	x = x < m.x ? m.x : x > m.x + m.w - 1 ? m.x + m.w - 1 : x;
	y = y < m.y ? m.y : y > m.y + m.h - 1 ? m.y + m.h - 1 : y;
	if ((int)x == ox && (int)y == oy) {
		mouse_x = x;
		mouse_y = y;
		return;
	}
	damage(pointer_rect());
	mouse_x = x;
	mouse_y = y;
	damage(pointer_rect());
	if (gate_shut()) {
		gate_send(MOUSE_MOVE, 0);
		return;
	}
	if (drag != NULL) {
		drag_to((int)x, (int)y);
		return;
	}
	look_under();
	if (shell_open())
		return;
	if (grab != NULL)
		send_mouse(grab, MOUSE_MOVE, 0, 0);
	else if (hover_window != NULL && hover_hit == HIT_INSIDE)
		send_mouse(hover_window, MOUSE_MOVE, 0, 0);
}

void
input_where(float *x, float *y)
{
	*x = mouse_x;
	*y = mouse_y;
}

void
input_move(float dx, float dy)
{
	/* Quick movements go further than slow ones. */
	float speed = sqrtf(dx * dx + dy * dy);
	float gain = speed < 4 ? 1 : speed > 24 ? 2 : 1 + (speed - 4) / 20;

	gain *= powf(1.32f, settings.mouse_speed - 5);
	input_at(mouse_x + dx * gain, mouse_y + dy * gain);
}

enum { DO_MAX, DO_MIN, DO_LEFT, DO_RIGHT, DO_ABOVE, DO_CLOSE };

static void
window_do(unsigned id, int cmd)
{
	struct window *w = window_find(id);

	if (w == NULL)
		return;
	switch (cmd) {
	case DO_MAX:
		if (w->minimized)
			window_show(w);
		else
			window_toggle_max(w);
		break;
	case DO_MIN:
		window_minimize(w);
		break;
	case DO_LEFT:
	case DO_RIGHT:
		window_show(w);
		window_half(w, cmd == DO_RIGHT);
		break;
	case DO_ABOVE:
		w->above = !w->above;
		to_top(w);
		damage_window(w);
		break;
	case DO_CLOSE:
		window_close(w);
		break;
	}
}

void
window_menu(struct window *w)
{
	struct item items[] = {
		{ .label = w->minimized || w->maximized ? "Restore" :
		    "Maximize", .cmd = DO_MAX, .off = w->fixed &&
		    !w->minimized },
		{ .label = "Minimize", .hint = "Super+M", .cmd = DO_MIN,
		    .off = w->minimized },
		{ .label = "Left Half", .hint = "Super+Left", .cmd = DO_LEFT,
		    .off = w->fixed },
		{ .label = "Right Half", .hint = "Super+Right",
		    .cmd = DO_RIGHT, .off = w->fixed },
		{ .label = "Keep Above Others", .cmd = DO_ABOVE,
		    .checked = w->above },
		{ 0 },
		{ .label = "Close", .hint = "Alt+F4", .cmd = DO_CLOSE },
	};

	popup_open(items, sizeof(items) / sizeof(*items), window_do, w->id);
}

static void
drag_begin(struct window *w, enum hit how)
{
	super_alone = false;
	drag = w;
	drag_hit = how;
	drag_from = w->at;
	drag_dx = (int)mouse_x - w->at.x;
	drag_dy = (int)mouse_y - w->at.y;
	down_x = (int)mouse_x;
	down_y = (int)mouse_y;
	drag_moved = false;
}

_Static_assert(EDGE_LEFT == (int)HIT_LEFT && EDGE_RIGHT == (int)HIT_RIGHT &&
    EDGE_TOP == (int)HIT_TOP && EDGE_BOTTOM == (int)HIT_BOTTOM, "the same");

void
window_drag(struct window *w, int edges)
{
	/* Only if it has the mouse, and it's the left button. */
	if (grab != w || !held[0x110] || drag != NULL || w->full ||
	    (edges != 0 && (w->fixed || w->maximized)))
		return;
	grab = NULL;
	drag_begin(w, edges == 0 ? HIT_TITLE : (enum hit)edges);
	set_pointer(drag_hit, w);
}

/* Menus that apps have open close then. */
static void
pressed_outside(struct window *except)
{
	int i;

	for (i = nwindows - 1; i >= 0; i--)
		if (stack[i] != except && stack[i]->app->elsewhere != NULL)
			stack[i]->app->elsewhere(stack[i]);
}

static void
press(int button)
{
	int x = (int)mouse_x, y = (int)mouse_y;
	int64_t now = now_ms();
	struct window *w;

	clicks = button == click_button && now - click_at < 400 &&
	    abs(x - click_x) < 5 && abs(y - click_y) < 5 ? clicks + 1 : 1;
	click_at = now;
	click_x = x;
	click_y = y;
	click_button = button;
	if (shell_press(button)) {
		pressed_outside(NULL);
		return;
	}
	look_under();
	w = hover_window;
	pressed_outside(hover_hit == HIT_INSIDE ? w : NULL);
	if (w == NULL) {
		if (button == 3)
			desktop_menu();
		return;
	}
	window_show(w);
	/* Windows can be moved by any part of them with Super held. */
	if (button == 1 && !w->full && ((mods & MOD_SUPER) || hover_hit <=
	    HIT_TITLE)) {
		if (hover_hit == HIT_TITLE && clicks == 2) {
			window_toggle_max(w);
			clicks = 0;
			look_under();
			return;
		}
		drag_begin(w, (mods & MOD_SUPER) ? HIT_TITLE : hover_hit);
	} else if (button == 3 && hover_hit <= HIT_TITLE)
		window_menu(w);
	else if (button == 2 && hover_hit == HIT_TITLE)
		window_minimize(w);
	else if (hover_hit == HIT_INSIDE) {
		if (grab != NULL && grab != w)
			return;
		grab = w;
		send_mouse(w, MOUSE_DOWN, button, 0);
	} else if (button == 1 && hover_hit >= HIT_CLOSE) {
		down_x = x;	/* done when it's let go */
		down_y = y;
	}
}

static void
release(int button)
{
	struct window *w = hover_window;
	enum hit was = w != NULL && button == 1 ? hit_test(w, down_x, down_y) :
	    HIT_NONE;

	if (drag != NULL) {
		if (button != 1)
			return;
		w = drag;
		drag = NULL;
		if (!rect_empty(snap)) {
			struct rect to = snap;

			damage(rect_or(snap, snap_motion.at));
			snap = (struct rect){ 0 };
			snap_motion.length = 0;
			window_snap(w, to);
		}
		look_under();
		return;
	}
	if (grab != NULL) {
		w = grab;
		/* It may open a menu, which then gets what comes next. */
		if (!held[0x110] && !held[0x111] && !held[0x112])
			grab = NULL;
		send_mouse(w, MOUSE_UP, button, 0);
		shell_release(button);
		look_under();
		return;
	}
	if (shell_release(button))
		return;
	if (w == NULL || hover_hit != was || hover_hit < HIT_CLOSE)
		return;
	down_x = down_y = -1;
	if (hover_hit == HIT_CLOSE)
		window_close(w);
	else if (hover_hit == HIT_MAX)
		window_toggle_max(w);
	else if (hover_hit == HIT_MIN)
		window_minimize(w);
	look_under();
}

void
input_button(int code, bool down)
{
	int button;

	if (settings.left_handed && (code == 0x110 || code == 0x111))
		code ^= 1;
	button = code == 0x110 ? 1 : code == 0x111 ? 3 : code == 0x112 ? 2 : 0;
	if (button == 0 || held[code] == down)
		return;
	held[code] = down;
	super_alone = false;
	if (gate_shut())
		gate_send(down ? MOUSE_DOWN : MOUSE_UP, button);
	else if (down)
		press(button);
	else
		release(button);
}

void
input_wheel(float steps)
{
	if (gate_shut()) {
		gate_wheel(settings.natural ? -steps : steps);
		return;
	}
	look_under();
	steps *= powf(1.32f, settings.scroll_speed - 5);
	if (settings.natural)
		steps = -steps;
	if (!shell_wheel(steps) && hover_window != NULL &&
	    hover_hit == HIT_INSIDE)
		send_mouse(hover_window, MOUSE_WHEEL, 0, steps);
}

/* ---- The keyboard ---- */

/* The desktop's own keys. */
static bool
shortcut(const struct key *k)
{
	struct window *w = focused;

	if ((mods & MOD_ALT) && k->plain == '\t') {
		switcher_step(mods & MOD_SHIFT);
		return true;
	}
	if ((mods & MOD_ALT) && k->ch == K_F1 + 3) {
		if (w != NULL)
			window_close(w);
		return true;
	}
	if (k->ch == K_PRINT) {
		screenshot();
		return true;
	}
	/* For when this runs in a window, and Super never gets here. */
	if ((mods & MOD_CTRL) && (mods & MOD_ALT) && k->plain == 't') {
		terminal_open(NULL, NULL);
		return true;
	}
	if ((mods & MOD_CTRL) && k->ch == 27) {
		menu_toggle();
		return true;
	}
	if (!(mods & MOD_SUPER))
		return false;
	shell_close();
	switch (k->plain) {
	case 't': case '\r':
		terminal_open(NULL, NULL);
		break;
	case 'e': case 'f':
		files_open(NULL);
		break;
	case 'i':
		settings_open(-1);
		break;
	case 'd':
		show_desktop();
		break;
	case 'l':
		desk_lock();
		break;
	case 'q': case 'w':
		if (w != NULL)
			window_close(w);
		break;
	case 'm':
		if (w != NULL)
			window_minimize(w);
		break;
	case K_UP:
		if (w != NULL)
			window_snap(w, area_of(w));
		break;
	case K_DOWN:
		if (w != NULL && w->full)
			window_full(w, false);
		else if (w != NULL && w->maximized)
			window_snap(w, (struct rect){ 0 });
		else if (w != NULL)
			window_minimize(w);
		break;
	case K_LEFT: case K_RIGHT:
		if (w != NULL)
			window_half(w, k->plain == K_RIGHT);
		break;
	}
	return true;
}

/* Only the window that got the key hears that it's up. When another gets the
 * focus, all keys count as up for the old one. */
static unsigned released_id;
static bool typed[256];

static void
key_released(int code)
{
	struct key k = key_from_code(code, mods, caps);

	if (!typed[code])
		return;
	typed[code] = false;
	if (focused == NULL || focused->id != released_id || focused->dying)
		return;
	if (focused->app->code != NULL)
		focused->app->code(focused, code, false);
	else
		focused->app->released(focused, &k);
}

/* The window that wants to know about every key, if that's the focused one */
static struct window *
wants_codes(void)
{
	return focused != NULL && !focused->dying && focused->app->code !=
	    NULL && !shell_open() ? focused : NULL;
}

static void
code_typed(int code)
{
	struct window *w = wants_codes();

	if (w == NULL)
		return;
	released_id = w->id;
	typed[code] = true;
	w->app->code(w, code, true);
}

unsigned
input_mods(bool *locked)
{
	*locked = caps;
	return mods;
}

/* The other keyboard layout */
void
keys_switch(void)
{
	keys_next();
	mods_changed();
	bar_changed();
	if (gate_shut())
		gate_resized();
	else
		toast("%s", keys_layout(keys_which())->name);
}

static void
type_key(int code, bool again)
{
	struct key k = key_from_code(code, mods, caps);
	uint32_t made[2];
	int n, i;

	/* These are the desktop's, whatever is in front. */
	if (code >= 113 && code <= 115) {
		if (code != 113 || !again)
			volume_key(code == 113 ? 0 : code == 114 ? -1 : 1);
		return;
	}
	if ((mods & MOD_SUPER) && k.plain == ' ' && keys_layout(1) != NULL) {
		if (!again)
			keys_switch();
		return;
	}
	if (gate_shut()) {
		n = k.ch != 0 ? key_compose(k.ch, made) : 0;
		for (i = 0; i < n; i++) {
			k.ch = made[i];
			if (k.ch != K_SUPER && gate_shut())
				gate_key(&k);
		}
		return;
	}
	if (k.ch == K_SUPER || (k.ch == 0 && wants_codes() == NULL) ||
	    (k.ch != 0 && (shortcut(&k) || shell_key(&k))))
		return;
	if (wants_codes() != NULL) {
		if (!again)
			code_typed(code);
		return;
	}
	k.again = again;
	n = key_compose(k.ch, made);
	if (n == 0 || focused == NULL || focused->dying || focused->app->key == NULL)
		return;
	if (focused->app->released != NULL) {
		released_id = focused->id;
		typed[code] = true;
	}
	for (i = 0; i < n && focused != NULL && !focused->dying; i++) {
		k.ch = made[i];
		focused->app->key(focused, &k);
	}
}

void
input_key(int code, bool down)
{
	unsigned mod = key_modifier(code);
	int i;

	if (code <= 0 || code >= 256 || held[code] == down)
		return;
	held[code] = down;
	if (mod != 0) {
		unsigned was = mods;

		mods = 0;
		for (i = 1; i < 256; i++)
			if (held[i])
				mods |= key_modifier(i);
		if (gate_shut())
			return;
		if (!(mods & MOD_ALT))
			switcher_done();
		if (mod == MOD_SUPER && !down && super_alone)
			menu_toggle();
		super_alone = mod == MOD_SUPER && down && was == 0;
		if (down)
			code_typed(code);
		else
			key_released(code);
		return;
	}
	if (!down) {
		if (repeat_code == code)
			repeat_code = 0;
		key_released(code);
		return;
	}
	super_alone = false;
	if (code == 58) {
		caps = !caps;
		if (gate_shut())
			gate_step();
		else
			code_typed(code);
		return;
	}
	repeat_code = code;
	repeat_at = now_ms() + settings.repeat_delay;
	type_key(code, false);
}

void
input_lost(void)
{
	int i;

	for (i = 0x110; i <= 0x112; i++)
		input_button(i, false);
	super_alone = false;
	for (i = 1; i < 256; i++)
		input_key(i, false);
}

/* ---- Everything else ---- */

void
clipboard_set(char *str)
{
	if (str == NULL)
		return;
	free(clipboard);
	clipboard = str;
	serve_clipboard();
}

const char *
clipboard_get(void)
{
	return clipboard != NULL ? clipboard : "";
}

void
screenshot(void)
{
	char folder[PATH_MAX], path[PATH_MAX], name[64];
	time_t now = time(NULL);
	const struct surface *s;
	struct tm tm;
	bool ok;

	pictures_folder(folder, sizeof(folder));
	if (localtime_r(&now, &tm) == NULL || strftime(name, sizeof(name),
	    "Screen %Y-%m-%d %H.%M.%S.png", &tm) == 0 ||
	    !free_name(path, sizeof(path), folder, name))
		return;
	no_pointer = true;
	compose((struct rect){ 0, 0, screen->w, screen->h });
	no_pointer = false;
	s = output_picture();
	ok = png_save(path, s);
	if (output.far)
		copy_free();
	output_redraw();
	if (ok)
		toast("Saved as %s", base_name(path));
	else
		toast("The picture can't be saved in %s", folder);
}

/* ---- Nobody is here ---- */

void
desk_login(void (*open)(const char *name))
{
	gate_begin(GATE_LOGIN, open);
}

static void
unlocked(const char *name)
{
	(void)name;
	input_lost();
	look_under();
}

void
desk_lock(void)
{
	/* The guest on the installer's USB stick has no password. */
	if (!session_here() || gate_shut() || install_here())
		return;
	/* Whoever comes back finds no key held and no menu open. */
	input_lost();
	shell_close();
	hover_window = NULL;
	hover_hit = HIT_NONE;
	set_pointer(HIT_NONE, NULL);
	gate_begin(GATE_LOCK, unlocked);
	output_redraw();
}

/* Put the windows where they fit after the screen or the bar changed. */
static void
windows_fit(void)
{
	int i;

	for (i = 0; i < nwindows; i++) {
		struct window *win = stack[i];
		struct rect r = win->at, area = area_of(win);

		if (win->full) {
			window_place(win, monitor_of(win));
			continue;
		}
		if (win->maximized) {
			bool right = r.x > area.x, low = r.y > area.y + 60;

			if (win->whole)
				window_place(win, area);
			else if (r.h < area.h * 3 / 4)
				window_place(win, quarter(area, right, low));
			else
				window_place(win, half(area, right));
			continue;
		}
		if (r.x > area.x + area.w - 60)
			r.x = area.x + area.w - 60;
		if (r.x + r.w < area.x + 60)
			r.x = area.x;
		if (r.y > area.y + area.h - TITLE)
			r.y = area.y + area.h - TITLE;
		if (r.y < area.y)
			r.y = area.y;
		window_place(win, r);
	}
}

void
output_resized(int w, int h)
{
	static struct rect before[MONITORS];
	static int nbefore;
	bool same = nbefore == nmonitors && memcmp(before, monitors,
	    sizeof(before)) == 0;

	if (screen != NULL && screen->w == w && screen->h == h && same)
		return;
	memcpy(before, monitors, sizeof(before));
	nbefore = nmonitors;
	screen_new(w, h);
	if (wallpaper == NULL) {
		wallpaper = output.before;
		output.before = NULL;
	}
	wall_fit(w, h);
	shell_resized();
	windows_fit();
	gate_resized();
	serve_resized();
	input_at(mouse_x, mouse_y);
	wall_change();
	output_redraw();
}

/* Something was changed in the settings. */
void
desk_settings(void)
{
	struct settings *a = &applied, *b = &settings;
	bool wall_colored = b->wallpaper == WALL_WAVES ||
	    b->wallpaper == WALL_SOFT;
	int i;

	theme_update();
	clients_look();
	/* Some programs' pictures can only be seen with it. */
	if (a->gpu != b->gpu && (b->gpu || !serve_needs_card()))
		card_change(b->gpu);
	if (a->wallpaper != b->wallpaper || a->fit != b->fit ||
	    a->live != b->live ||
	    a->wall_color != b->wall_color ||
	    (wall_colored && a->accent != b->accent) ||
	    (b->wallpaper == WALL_PICTURE &&
	    strcmp(a->picture, b->picture) != 0))
		wall_change();
	if (a->bar_top != b->bar_top || a->bar_size != b->bar_size) {
		shell_resized();
		windows_fit();
	}
	if (strcmp(a->screens, b->screens) != 0 && output.arrange != NULL)
		output.arrange();
	if (strcmp(a->keyboard, b->keyboard) != 0 || strcmp(a->keyboard2,
	    b->keyboard2) != 0) {
		keys_layouts(b->keyboard, b->keyboard2);
		serve_keymap();
	}
	if (a->term_size != b->term_size)
		for (i = 0; i < nwindows; i++)
			if (stack[i]->app->resized != NULL)
				stack[i]->app->resized(stack[i]);
	applied = settings;
	bar_wallpaper();
	windows_redraw();
	output_redraw();
	save_at = now_ms() + 400;
}

/* What to do once the other programs have closed their windows. They get a
 * moment for it. If one doesn't, it probably asks the user something, and
 * going on much later, when it's closed for another reason, would be wrong. */
static void (*leaving)(void);
static int64_t leave_by;

void
desk_leave(void (*then)(void))
{
	bool theirs;
	int i;

	for (i = nwindows - 1; i >= 0; i--)
		if (!stack[i]->dying && stack[i]->app->closing != NULL &&
		    stack[i]->app->icon != ICON_APP &&
		    !stack[i]->app->closing(stack[i])) {
			window_show(stack[i]);
			return;
		}
	theirs = clients_ask_all();
	if (!serve_ask_all() && !theirs) {
		then();
		return;
	}
	leaving = then;
	leave_by = now_ms() + 5000;
}

static void
leave_step(int64_t now)
{
	void (*then)(void) = leaving;
	int i;

	if (then == NULL)
		return;
	for (i = 0; i < nwindows; i++)
		if (stack[i]->app->icon == ICON_APP)
			break;
	if (i == nwindows) {
		leaving = NULL;
		then();
	} else if (now >= leave_by) {
		leaving = NULL;
		toast("%s is still open", stack[i]->title);
	}
}

void
desk_quit(void)
{
	desk_leave(desk_end);
}

void
desk_end(void)
{
	quitting = true;
}

static int
sooner(int wait, int64_t at, int64_t now)
{
	int64_t left = at - now;

	return left < 0 ? 0 : left < wait ? (int)left : wait;
}

void
desk_run(void)
{
	struct pollfd fds[MAXWINDOWS + MAXCLIENTS + SERVE_FDS + 66];
	struct window *of[MAXWINDOWS + MAXCLIENTS + SERVE_FDS + 66];
	struct rect middle;
	int i;

	applied = settings;
	for (i = 0; i < POINTER_COUNT; i++)
		pointers[i] = pointer_new(i);
	if (settings.gpu)
		card_change(true);
	shell_start();
	/* There are no apps on the login screen. */
	if (!gate_shut()) {
		clients_start();
		serve_start();
	}
	output_resized(output.w, output.h);
	middle = monitor_main();
	input_at((float)middle.x + (float)middle.w / 2.0f, (float)middle.y +
	    (float)middle.h / 2.0f);

	while (!quitting) {
		int nout, n, wait = 1000, t, wall_at = -1, their, theirs, served;
		int interval = output.interval > 0 ? output.interval : 16;
		int64_t now;

		for (i = nwindows - 1; i >= 0; i--)
			if (i < nwindows && stack[i]->dying)
				window_reap(stack[i]);
		if (moved_under) {
			moved_under = false;
			look_under();
		}
		now = now_ms();
		for (i = 0; i < nwindows; i++) {
			struct window *w = tasks[i];

			if (w->tick_at == 0 || w->tick_at > now || w->dying)
				continue;
			w->tick_at = 0;
			if (w->app->tick != NULL)
				w->app->tick(w);
		}
		leave_step(now);
		if (repeat_code != 0 && now >= repeat_at) {
			repeat_at = now + 1000 / settings.repeat_rate;
			type_key(repeat_code, true);
		}
		if (save_at != 0 && now >= save_at) {
			save_at = 0;
			settings_save();
		}
		wait = sooner(wait, now + shell_timeout(now), now);
		if (gate_shut())
			wait = sooner(wait, now + gate_step(), now);
		if (render_needed() && output.ready()) {
			if (now >= next_frame) {
				render(now);
				/* Keep to the beat when it's a bit late. */
				next_frame += interval;
				if (next_frame <= now)
					next_frame = now + interval;
				if (render_needed())
					wait = sooner(wait, next_frame,
					    now_ms());
			} else
				wait = sooner(wait, next_frame, now);
		}
		now = now_ms();
		if (space != NULL && output.ready())
			wait = sooner(wait, space_at > next_frame ? space_at :
			    next_frame, now);
		if (repeat_code != 0)
			wait = sooner(wait, repeat_at, now);
		if (save_at != 0)
			wait = sooner(wait, save_at, now);
		if (leaving != NULL)
			wait = sooner(wait, leave_by, now);
		t = output.timeout != NULL ? output.timeout() : -1;
		if (t >= 0 && t < wait)
			wait = t;
		for (i = 0; i < nwindows; i++) {
			if (stack[i]->dying)
				wait = 0;
			if (stack[i]->tick_at != 0)
				wait = sooner(wait, stack[i]->tick_at, now);
		}

		nout = n = output.fds(fds, 64);
		if (wall_fd >= 0) {
			wall_at = n;
			fds[n++] = (struct pollfd){ wall_fd, POLLIN, 0 };
		}
		for (i = 0; i < nwindows; i++) {
			int fd = tasks[i]->app->fd != NULL ?
			    tasks[i]->app->fd(tasks[i]) : -1;

			if (fd >= 0) {
				of[n] = tasks[i];
				fds[n++] = (struct pollfd){ fd, POLLIN, 0 };
			}
		}
		their = n;
		theirs = clients_fds(fds + n);
		n += theirs;
		served = serve_fds(fds + n);
		n += served;
		/* One that's gone takes its windows along. */
		for (i = 0; i < nwindows; i++)
			if (stack[i]->dying)
				wait = 0;
		if (poll(fds, n, wait) < 0) {
			if (errno != EINTR)
				die("poll: %s", strerror(errno));
			for (i = 0; i < n; i++)
				fds[i].revents = 0;
		}
		output.dispatch(fds, nout);
		clients_dispatch(fds + their, theirs);
		serve_dispatch(fds + their + theirs, served);
		for (i = nout; i < their; i++)
			if (fds[i].revents == 0)
				continue;
			else if (i == wall_at)
				wall_arrived();
			else if (!of[i]->dying)
				of[i]->app->readable(of[i]);
	}
	if (save_at != 0)
		settings_save();
	serve_stop();
	clients_stop();
	while (nwindows > 0)
		window_reap(stack[nwindows - 1]);
	/* What comes after this begins with what's on the screen now. That's only
	 * the background, as the next one who sees it may be someone else. */
	if (session_goes_on() && output.ready()) {
		output_redraw();
		render(now_ms());
	}
	copy_free();
	gpu_stop();
}
