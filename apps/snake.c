/* SPDX-License-Identifier: 0BSD */
/* Snake: eat, grow, and don't bite yourself. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "bde.h"

enum { CELL = 24, COLS = 24, ROWS = 16, HEAD = 36, PAD = 1, MOST = COLS *
	ROWS, WIDTH = COLS * CELL + 2 * PAD, HEIGHT = ROWS * CELL + HEAD +
	PAD };

struct at {
	int x, y;
};

static struct at body[MOST], food, way, turns[2];
static int length, nturns, score, best;
static bool over, paused, started;
static int64_t moved;

static bool
on_body(int x, int y, int upto)
{
	int i;

	for (i = 0; i < upto; i++)
		if (body[i].x == x && body[i].y == y)
			return true;
	return false;
}

static void
new_food(void)
{
	if (length == MOST)
		return;
	do {
		food = (struct at){ rand() % COLS, rand() % ROWS };
	} while (on_body(food.x, food.y, length));
}

static void
new_game(void)
{
	int i;

	length = 4;
	for (i = 0; i < length; i++)
		body[i] = (struct at){ COLS / 2 - i, ROWS / 2 };
	way = (struct at){ 1, 0 };
	nturns = score = 0;
	over = paused = started = false;
	new_food();
}

/* Faster with each bite */
static int
pace(void)
{
	int ms = 150 - score * 3;

	return ms < 60 ? 60 : ms;
}

static void
step(void)
{
	struct at to;

	moved = bde_ms();
	if (nturns > 0) {
		way = turns[0];
		turns[0] = turns[1];
		nturns--;
	}
	to = (struct at){ (body[0].x + way.x + COLS) % COLS, (body[0].y +
	    way.y + ROWS) % ROWS };
	/* The end of the tail moves on, so there it's free. */
	if (on_body(to.x, to.y, length - 1)) {
		over = true;
		best = score > best ? score : best;
		return;
	}
	if (to.x == food.x && to.y == food.y && length < MOST) {
		length++;
		score++;
		memmove(body + 1, body, (length - 1) * sizeof(*body));
		body[0] = to;
		new_food();
		return;
	}
	memmove(body + 1, body, (length - 1) * sizeof(*body));
	body[0] = to;
}

static void
turn(int x, int y)
{
	struct at last = nturns > 0 ? turns[nturns - 1] : way;

	started = true;
	paused = false;
	/* Two may wait, so quick corners work. Turning back doesn't. */
	if (nturns < 2 && (x != 0) != (last.x != 0))
		turns[nturns++] = (struct at){ x, y };
}

static void
draw(struct bde_image *s, const struct bde_look *look)
{
	const char *say = over ? "Game over. Press Space for another." :
	    paused ? "Paused. Press Space to go on." : !started ?
	    "Use the arrow keys." : NULL;
	int i, x, y;
	char str[64];

	bde_plate(s, look, 0, 0, s->w, s->h);
	snprintf(str, sizeof(str), "%d", score);
	bde_glass(s, look, 1, 2, 70, 28);
	bde_text(s, 1 + (70 - bde_text_width(str, 18, BDE_BOLD)) / 2, 22, str,
	    18, BDE_BOLD, bde_glass_ink(look));
	snprintf(str, sizeof(str), "Best %d", best);
	bde_text(s, s->w - 4 - bde_text_width(str, 14, 0), 21, str, 14, 0,
	    look->soft);
	/* It's played behind glass, too. */
	bde_shade(s, 0, HEAD - 1, s->w, s->h - HEAD + 1, 0xff0b1428,
	    0xff12264e);
	for (y = 0; y < ROWS; y++)
		for (x = y % 2; x < COLS; x += 2)
			bde_fill(s, PAD + x * CELL, HEAD + y * CELL, CELL,
			    CELL, 0x0cffffff);
	bde_well(s, look, 0, HEAD - 1, s->w, s->h - HEAD + 1);
	bde_round(s, PAD + food.x * CELL + 4, HEAD + food.y * CELL + 5, CELL -
	    8, CELL - 8, (CELL - 8) / 2.0f, 0xfff0685a, 0xffc8342a);
	bde_line(s, PAD + food.x * CELL + CELL / 2.0f, HEAD + food.y * CELL +
	    6, PAD + food.x * CELL + CELL / 2.0f + 3, HEAD + food.y * CELL + 2,
	    2, 0xff4a8a30);
	for (i = length - 1; i >= 0; i--) {
		uint32_t c = over ? look->soft : i == 0 ? 0xff2f9a48 : i % 2 ?
		    0xff4fbf68 : 0xff62d07a;

		bde_round(s, PAD + body[i].x * CELL + 1, HEAD + body[i].y *
		    CELL + 1, CELL - 2, CELL - 2, look->round < 6 ? 2 : i ==
		    0 ? 9 : 6, c, c);
		bde_fill(s, PAD + body[i].x * CELL + 3, HEAD + body[i].y *
		    CELL + 2, CELL - 6, 1, 0x60ffffff);
		bde_fill(s, PAD + body[i].x * CELL + 3, HEAD + body[i].y *
		    CELL + CELL - 3, CELL - 6, 1, 0x40000000);
	}
	for (i = -1; i < 2; i += 2) {
		float cx = PAD + body[0].x * CELL + CELL / 2.0f + way.x * 4 +
		    way.y * i * 4;
		float cy = HEAD + body[0].y * CELL + CELL / 2.0f + way.y * 4 +
		    way.x * i * 4;

		bde_line(s, cx, cy, cx + 0.1f, cy, 5, 0xffffffff);
		bde_line(s, cx + way.x, cy + way.y, cx + way.x + 0.1f, cy +
		    way.y, 2.4f, 0xff000000);
	}
	if (say != NULL) {
		int w = bde_text_width(say, 16, BDE_BOLD) + 40;

		bde_glass(s, look, (s->w - w) / 2, HEAD + 60, w, 44);
		bde_text(s, (s->w - w) / 2 + 20, HEAD + 88, say, 16, BDE_BOLD,
		    0xffffffff);
	}
}

int
main(void)
{
	struct bde *b = bde_connect("Snake");
	struct bde_window *w;
	struct bde_event e;
	int wait = -1;

	if (b == NULL) {
		perror("bde-snake: there is no desktop");
		return 1;
	}
	w = bde_open(b, "Snake", WIDTH, HEIGHT, BDE_FIXED);
	if (w == NULL)
		return 1;
	srand((unsigned)time(NULL));
	new_game();
	while (bde_next(b, &e, wait)) {
		if (e.type == BDE_DRAW)
			draw(e.image, bde_look(b));
		else if (e.type == BDE_CLOSE) {
			bde_close(w);
			continue;
		} else if (e.type == BDE_FOCUS_LOST) {
			paused = started && !over;
			bde_redraw(w);
		} else if (e.type == BDE_KEY && !e.repeats) {
			if (e.key == BDE_UP || e.plain == 'w')
				turn(0, -1);
			else if (e.key == BDE_DOWN || e.plain == 's')
				turn(0, 1);
			else if (e.key == BDE_LEFT || e.plain == 'a')
				turn(-1, 0);
			else if (e.key == BDE_RIGHT || e.plain == 'd')
				turn(1, 0);
			else if (e.key == ' ') {
				if (over)
					new_game();
				else
					paused = started && !paused;
			}
			bde_redraw(w);
		}
		wait = -1;
		if (started && !paused && !over) {
			int64_t left = moved + pace() - bde_ms();

			if (left <= 0) {
				step();
				bde_redraw(w);
				left = pace();
			}
			wait = (int)left;
		}
	}
	bde_disconnect(b);
	return 0;
}
