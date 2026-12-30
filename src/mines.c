/* SPDX-License-Identifier: 0BSD */
/* Mines: open every field that has none. The number on a field says how many
 * of its neighbors do. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "look.h"

enum { CELL = 28, HEAD = 46, PAD = 10, MAXW = 26, MAXH = 16 };

static const struct {
	const char *name;
	int w, h, mines;
} levels[3] = { { "Easy", 9, 9, 10 }, { "Medium", 16, 13, 34 },
	{ "Hard", 26, 16, 82 } };

struct mines {
	int level;
	struct {
		bool mine, open, flag;
		int near;
	} at[MAXH][MAXW];
	bool started, lost, won;
	int64_t since, took;
	int hx, hy;
	struct ui ui;
};

static void
new_game(struct window *w, int level)
{
	struct mines *g = w->data;

	memset(g->at, 0, sizeof(g->at));
	g->level = level;
	g->started = g->lost = g->won = false;
	g->took = 0;
	window_dirty(w);
}

/* The first field that's opened, and those around it, are always free. */
static void
lay(struct mines *g, int x0, int y0)
{
	int w = levels[g->level].w, h = levels[g->level].h;
	int left = levels[g->level].mines, x, y, i, k;

	while (left > 0) {
		x = rand() % w;
		y = rand() % h;
		if (g->at[y][x].mine || (abs(x - x0) < 2 && abs(y - y0) < 2))
			continue;
		g->at[y][x].mine = true;
		left--;
		for (i = -1; i <= 1; i++)
			for (k = -1; k <= 1; k++)
				if (y + i >= 0 && y + i < h && x + k >= 0 &&
				    x + k < w)
					g->at[y + i][x + k].near++;
	}
	g->started = true;
	g->since = now_ms();
}

static void
open_at(struct mines *g, int x, int y)
{
	int w = levels[g->level].w, h = levels[g->level].h, i, k;

	if (x < 0 || y < 0 || x >= w || y >= h || g->at[y][x].open ||
	    g->at[y][x].flag)
		return;
	g->at[y][x].open = true;
	if (g->at[y][x].mine) {
		g->lost = true;
		return;
	}
	if (g->at[y][x].near == 0)
		for (i = -1; i <= 1; i++)
			for (k = -1; k <= 1; k++)
				open_at(g, x + k, y + i);
}

static void
play(struct window *w, int x, int y)
{
	struct mines *g = w->data;
	int lw = levels[g->level].w, lh = levels[g->level].h, i, k, n = 0;

	if (!g->started)
		lay(g, x, y);
	if (g->at[y][x].open) {
		/* With all its flags set, open the others around it. */
		for (i = y - 1; i <= y + 1; i++)
			for (k = x - 1; k <= x + 1; k++)
				if (i >= 0 && k >= 0 && i < lh && k < lw)
					n += g->at[i][k].flag;
		if (n == g->at[y][x].near && n > 0)
			for (i = -1; i <= 1; i++)
				for (k = -1; k <= 1; k++)
					open_at(g, x + k, y + i);
	} else
		open_at(g, x, y);
	n = 0;
	for (i = 0; i < lh; i++)
		for (k = 0; k < lw; k++)
			n += !g->at[i][k].open;
	g->won = !g->lost && n == levels[g->level].mines;
	if (g->won || g->lost)
		g->took = now_ms() - g->since;
	if (g->won)
		toast("You found them all in %d seconds!", (int)(g->took /
		    1000));
	window_tick(w, 1000);
	window_dirty(w);
}

static struct rect
cell(struct window *w, int x, int y)
{
	struct mines *g = w->data;
	int x0 = (w->w - levels[g->level].w * CELL) / 2;
	int y0 = HEAD + (w->h - HEAD - levels[g->level].h * CELL) / 2;

	return (struct rect){ x0 + x * CELL, y0 + y * CELL, CELL, CELL };
}

static void
head_do(struct window *w, struct surface *s, const struct mouse *m)
{
	struct mines *g = w->data;
	int i, x = PAD, level = -1;

	g->ui.w = w;
	ui_begin(&g->ui, s, m, 0, 0, w->w);
	for (i = 0; i < 3; i++) {
		int bw = text_width(levels[i].name, 14, TEXT_BOLD) + 20;

		if (ui_button(&g->ui, (struct rect){ x, 9, bw, 28 },
		    levels[i].name, i == g->level))
			level = i;
		x += bw + 6;
	}
	ui_end(&g->ui);
	if (level < 0)
		return;
	new_game(w, level);
}

static void
mines_paint(struct window *w, struct surface *s)
{
	static const uint32_t light[9] = { 0, 0xff1f5fd0, 0xff2f8a3a,
	    0xffd03a30, 0xff5a2fa0, 0xff9a4a1a, 0xff14808a, 0xff202020,
	    0xff707070 };
	static const uint32_t dark[9] = { 0, 0xff7db4ff, 0xff7edc8a,
	    0xffff8a7a, 0xffc8a0ff, 0xfff0b070, 0xff70dce6, 0xfff0f0f0,
	    0xffa0a0a0 };
	struct mines *g = w->data;
	int left = levels[g->level].mines, x, y, secs;
	char buf[48];

	gradient(s, (struct rect){ 0, 0, s->w, s->h }, theme.panel_top,
	    theme.panel_bottom);
	for (y = 0; y < levels[g->level].h; y++)
		for (x = 0; x < levels[g->level].w; x++) {
			struct rect r = cell(w, x, y);
			bool open = g->at[y][x].open, end = g->lost || g->won;
			struct rect in = { r.x + 1, r.y + 1, CELL - 2, CELL -
			    2 };
			float cx = r.x + CELL / 2.0f, cy = r.y + CELL / 2.0f;

			left -= g->at[y][x].flag;
			if (open)
				round_fill(s, in, bend(3), bend(3),
				    g->at[y][x].mine ? 0xffe06050 :
				    theme.field, g->at[y][x].mine ?
				    0xffb83428 : theme.field);
			else {
				bool hot = x == g->hx && y == g->hy && !end;

				round_fill(s, in, bend(4), bend(4), hot ? mix(
				    theme.button_top, theme.accent, 25, 100) :
				    theme.button_top, hot ? mix(
				    theme.button_bottom, theme.accent, 25,
				    100) : theme.button_bottom);
				round_line(s, in, bend(4), bend(4), 1,
				    theme.button_edge);
			}
			if (g->at[y][x].flag && !(end && !g->at[y][x].mine)) {
				struct point2 flag[] = { { cx - 3, cy - 8 },
				    { cx + 7, cy - 4 }, { cx - 3, cy } };

				line(s, cx - 3, cy - 8, cx - 3, cy + 8, 2,
				    theme.ink);
				polygon(s, flag, 3, 0xffe0473c);
			} else if (end && g->at[y][x].mine)
				icon_draw(s, ICON_MINES, r.x + 5, r.y + 5,
				    18);
			else if (g->at[y][x].flag) {	/* a wrong one */
				line(s, cx - 5, cy - 5, cx + 5, cy + 5, 2.4f,
				    0xffe0473c);
				line(s, cx - 5, cy + 5, cx + 5, cy - 5, 2.4f,
				    0xffe0473c);
			} else if (open && g->at[y][x].near > 0) {
				snprintf(buf, sizeof(buf), "%d",
				    g->at[y][x].near);
				text(s, (int)cx - text_width(buf, 17,
				    TEXT_BOLD) / 2, r.y + 20, buf, 17,
				    TEXT_BOLD, (theme.dark ? dark : light)[
				    g->at[y][x].near]);
			}
		}
	head_do(w, s, NULL);
	secs = g->started ? (int)((g->lost || g->won ? g->took : now_ms() -
	    g->since) / 1000) : 0;
	snprintf(buf, sizeof(buf), "%d left   %d:%02d", left, secs / 60, secs %
	    60);
	text(s, s->w - PAD - text_width(buf, 14, TEXT_BOLD), 28, buf, 14,
	    TEXT_BOLD, theme.ink);
}

static void
mines_mouse(struct window *w, const struct mouse *m)
{
	struct mines *g = w->data;
	struct rect first = cell(w, 0, 0);
	int x = -1, y = -1;

	head_do(w, NULL, m);
	if (m->what != MOUSE_LEAVE && m->x >= first.x && m->y >= first.y) {
		x = (m->x - first.x) / CELL;
		y = (m->y - first.y) / CELL;
		if (x >= levels[g->level].w || y >= levels[g->level].h)
			x = y = -1;
	}
	if (x != g->hx || y != g->hy) {
		g->hx = x;
		g->hy = y;
		window_dirty(w);
	}
	if (m->what != MOUSE_DOWN || x < 0 || g->lost || g->won)
		return;
	if (m->button == 1)
		play(w, x, y);
	else if (m->button == 3 && !g->at[y][x].open) {
		g->at[y][x].flag = !g->at[y][x].flag;
		window_dirty(w);
	}
}

static void
mines_key(struct window *w, const struct key *k)
{
	struct mines *g = w->data;

	if (k->plain == 'n' || k->ch == K_F1 + 1 || k->ch == '\r')
		new_game(w, g->level);
	else if (k->ch >= '1' && k->ch <= '3')
		new_game(w, (int)k->ch - '1');
}

static void
mines_tick(struct window *w)
{
	struct mines *g = w->data;

	if (!g->started || g->lost || g->won)
		return;
	window_dirty(w);
	window_tick(w, 1000);
}

static void
mines_closed(struct window *w)
{
	free(w->data);
}

static const struct app mines_app = {
	.icon = ICON_MINES, .paint = mines_paint, .key = mines_key,
	.mouse = mines_mouse, .tick = mines_tick, .closed = mines_closed,
};

void
mines_open(void)
{
	struct mines *g = calloc(1, sizeof(*g));
	struct window *w;

	if (g == NULL)
		return;
	srand((unsigned)time(NULL) ^ (unsigned)now_ms());
	/* As big as the hardest one needs, so it never has to grow. */
	w = window_new(&mines_app, g, "Mines", MAXW * CELL + 2 * PAD, HEAD +
	    MAXH * CELL + PAD);
	if (w == NULL) {
		free(g);
		return;
	}
	w->fixed = true;
	g->hx = g->hy = -1;
	new_game(w, 1);
}
