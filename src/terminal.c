/* SPDX-License-Identifier: 0BSD */
/* The terminal. It understands what programs send to an xterm. */
#include <sys/ioctl.h>

#include <errno.h>
#include <fcntl.h>
#include <math.h>
#include <pwd.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

#include "keys.h"
#include "look.h"

enum { PAD = 6, HISTORY = 5000, MAXPARAMS = 32 };
enum { BOLD = 1, FAINT = 2, ITALIC = 4, UNDERLINE = 8, REVERSE = 16,
	HIDDEN = 32, STRIKE = 64 };

struct cell {
	uint32_t ch;		/* 0 is empty */
	uint32_t fg, bg;	/* 0 is the usual one, 1 to 16 the palette */
	uint8_t attr;
};

struct row {
	struct cell *cells;
	int n;
};

struct saved {
	int x, y;
	struct cell pen;
	bool graphics;
};

struct terminal {
	int fd;
	int cols, rows;
	struct cell *grid, *other;	/* the screen and the spare one */
	bool alt;			/* the spare one is shown */
	struct row history[HISTORY];
	int64_t pushed;			/* rows that ever left the screen */
	int back;			/* how far we've scrolled up */
	float seen;			/* the same, on its way there */
	float wheel;			/* what's left of a small movement */
	int x, y;
	bool wrap;			/* the next letter goes on a new row */
	int top, bottom;		/* the part that scrolls */
	struct cell pen;
	struct saved saved, saved_alt;
	uint32_t last;

	bool app_cursor, hide_cursor, no_wrap, insert, origin, paste;
	bool graphics;			/* letters stand for lines */
	int mouse;			/* 0, 1000, 1002 or 1003 */
	bool mouse_sgr;

	enum { GROUND, ESCAPE, CSI, OSC, STRING, CHARSET, SKIP } state;
	char charset;
	int params[MAXPARAMS];
	int nparams;
	char prefix, inter;
	char osc[256];
	size_t nosc;
	uint32_t utf;
	int utf_more;

	bool selecting, selected;
	int64_t sel_row, end_row;	/* counted from the first row ever */
	int sel_col, end_col;

	uint64_t *sums;			/* what each row looked like */
	int nsums;
};

/* The colors that the settings offer: paper, ink, the cursor and what's
 * selected, and the sixteen that programs ask for. */
static const struct scheme {
	uint32_t paper, ink, cursor, chosen, palette[16];
} schemes[5] = {
	{ 0xff10151f, 0xffd8dee6, 0xff63b9f7, 0xff2c5a94, {
	    0xff1c222b, 0xffe0564a, 0xff57b85f, 0xffd9a93a, 0xff4a94ea,
	    0xffb673d6, 0xff43b6c4, 0xffcfd6dd, 0xff66717e, 0xffff7d70,
	    0xff84dc8a, 0xfff5cf6b, 0xff7dbcff, 0xffd69bf2, 0xff7fdbe6,
	    0xffffffff } },
	{ 0xfffbfbf8, 0xff2a2f35, 0xff2f74d0, 0xffbcd6f5, {
	    0xff2a2f35, 0xffbf2f25, 0xff2f7d38, 0xff946800, 0xff1f5fbf,
	    0xff8a3fae, 0xff117782, 0xffb8bec4, 0xff6d757d, 0xffd8483c,
	    0xff3f9a4a, 0xffb07f0c, 0xff3f80e0, 0xffa65fc8, 0xff2f97a3,
	    0xffe4e7ea } },
	{ 0xff07120b, 0xff7ce38b, 0xffa8ffb4, 0xff1d5a2c, {
	    0xff122018, 0xffd86a4c, 0xff5fd873, 0xffc3c94a, 0xff4aa88a,
	    0xff9ab86a, 0xff5fd8b4, 0xffb4e8bc, 0xff4a7a55, 0xffff8c6a,
	    0xff9affa8, 0xffeaf07a, 0xff7ad8b8, 0xffc3e08a, 0xff9affd8,
	    0xffe6ffea } },
	{ 0xff2a2018, 0xfff0e0c4, 0xfff0a040, 0xff6a4a2a, {
	    0xff3a2d22, 0xffe06040, 0xffa0b050, 0xffe8a83c, 0xff7ca0b4,
	    0xffc4809a, 0xff84b098, 0xffe0cdb0, 0xff7d6a56, 0xffff8462,
	    0xffc4d474, 0xffffca66, 0xffa2c6da, 0xffe6a4bc, 0xffaad4bc,
	    0xfffff4e0 } },
	{ 0xff000000, 0xffffffff, 0xffffff00, 0xff0050c8, {
	    0xff000000, 0xffff4040, 0xff30ff30, 0xffffff30, 0xff70a8ff,
	    0xffff70ff, 0xff30ffff, 0xffe8e8e8, 0xff909090, 0xffff8080,
	    0xff80ff80, 0xffffff90, 0xffa0c8ff, 0xffffa0ff, 0xff90ffff,
	    0xffffffff } },
};

static const struct scheme *
scheme(void)
{
	return &schemes[settings.term_colors];
}

static uint32_t
color256(int n)
{
	int level[3];

	if (n < 16)
		return n + 1;
	if (n >= 232)
		return 0xff000000 | (uint32_t)(8 + (n - 232) * 10) * 0x010101;
	n -= 16;
	level[0] = n / 36;
	level[1] = n / 6 % 6;
	level[2] = n % 6;
	for (int i = 0; i < 3; i++)
		level[i] = level[i] > 0 ? 55 + 40 * level[i] : 0;
	return 0xff000000 | level[0] << 16 | level[1] << 8 | level[2];
}

static uint32_t
color_of(uint32_t c, uint32_t usual)
{
	return c == 0 ? usual : c <= 16 ? scheme()->palette[c - 1] : c;
}

static struct cell *
at(struct terminal *t, int x, int y)
{
	return &t->grid[y * t->cols + x];
}

static struct cell
blank(struct terminal *t)
{
	return (struct cell){ .bg = t->pen.bg };
}

static void
clear(struct terminal *t, int x0, int y0, int x1, int y1)
{
	/* From one place to just before another, in reading order. */
	int i, end = y1 * t->cols + x1;

	for (i = y0 * t->cols + x0; i < end && i < t->cols * t->rows; i++)
		t->grid[i] = blank(t);
}

static void
push_history(struct terminal *t, const struct cell *cells, int cols)
{
	struct row *r = &t->history[t->pushed % HISTORY];

	while (cols > 0 && cells[cols - 1].ch == 0 && cells[cols - 1].bg == 0)
		cols--;
	free(r->cells);
	r->cells = cols > 0 ? malloc(cols * sizeof(*cells)) : NULL;
	r->n = r->cells != NULL ? cols : 0;
	if (r->n > 0)
		memcpy(r->cells, cells, cols * sizeof(*cells));
	t->pushed++;
	if (t->back > 0 && t->back < HISTORY && t->back < t->pushed)
		t->back++, t->seen++;	/* stay at what's being read */
}

static int
history_size(struct terminal *t)
{
	return t->alt ? 0 : t->pushed < HISTORY ? (int)t->pushed : HISTORY;
}

static void
scroll_up(struct terminal *t, int top, int n)
{
	int height = t->bottom - top + 1, i;

	if (n > height)
		n = height;
	if (n <= 0)
		return;
	if (top == 0 && !t->alt)
		for (i = 0; i < n; i++)
			push_history(t, at(t, 0, i), t->cols);
	memmove(at(t, 0, top), at(t, 0, top + n), sizeof(struct cell) *
	    t->cols * (height - n));
	clear(t, 0, t->bottom - n + 1, 0, t->bottom + 1);
}

static void
scroll_down(struct terminal *t, int top, int n)
{
	int height = t->bottom - top + 1;

	if (n > height)
		n = height;
	if (n <= 0)
		return;
	memmove(at(t, 0, top + n), at(t, 0, top), sizeof(struct cell) *
	    t->cols * (height - n));
	clear(t, 0, top, 0, top + n);
}

static void
line_feed(struct terminal *t)
{
	t->wrap = false;
	if (t->y == t->bottom)
		scroll_up(t, t->top, 1);
	else if (t->y < t->rows - 1)
		t->y++;
}

static void
go(struct terminal *t, int x, int y)
{
	t->x = x < 0 ? 0 : x >= t->cols ? t->cols - 1 : x;
	t->y = y < 0 ? 0 : y >= t->rows ? t->rows - 1 : y;
	t->wrap = false;
}

static void
put(struct terminal *t, uint32_t ch)
{
	static const uint16_t lines[] = { 0x25c6, 0x2592, 0x2409, 0x240c,
	    0x240d, 0x240a, 0x00b0, 0x00b1, 0x2424, 0x240b, 0x2518, 0x2510,
	    0x250c, 0x2514, 0x253c, 0x23ba, 0x23bb, 0x2500, 0x23bc, 0x23bd,
	    0x251c, 0x2524, 0x2534, 0x252c, 0x2502, 0x2264, 0x2265, 0x03c0,
	    0x2260, 0x00a3, 0x00b7 };
	struct cell *c;

	/* Accents that belong on the letter before are left out for now. */
	if ((ch >= 0x300 && ch < 0x370) || ch == 0x200b || ch == 0xfe0f)
		return;
	if (t->graphics && ch >= '`' && ch <= '~')
		ch = lines[ch - '`'];
	if (t->wrap && !t->no_wrap) {
		t->x = 0;
		line_feed(t);
	}
	c = at(t, t->x, t->y);
	if (t->insert)
		memmove(c + 1, c, (t->cols - t->x - 1) * sizeof(*c));
	*c = t->pen;
	c->ch = ch;
	t->last = ch;
	if (t->x == t->cols - 1)
		t->wrap = true;
	else
		t->x++;
}

static void
send_bytes(struct terminal *t, const char *s, size_t n)
{
	while (n > 0) {
		ssize_t done = write(t->fd, s, n);

		if (done < 0) {
			struct pollfd p = { t->fd, POLLOUT, 0 };

			if (errno == EINTR)
				continue;
			/* A program that doesn't read can't hold us up. */
			if (errno != EAGAIN || poll(&p, 1, 100) <= 0)
				return;
			continue;
		}
		s += done;
		n -= done;
	}
}

static void
sendf(struct terminal *t, const char *fmt, ...)
{
	char buf[128];
	va_list ap;
	int n;

	va_start(ap, fmt);
	n = vsnprintf(buf, sizeof(buf), fmt, ap);
	va_end(ap);
	if (n > 0 && n < (int)sizeof(buf))
		send_bytes(t, buf, n);
}

static void
cursor_save(struct terminal *t)
{
	t->saved = (struct saved){ t->x, t->y, t->pen, t->graphics };
}

static void
cursor_restore(struct terminal *t)
{
	go(t, t->saved.x, t->saved.y);
	t->pen = t->saved.pen;
	t->graphics = t->saved.graphics;
}

static void
swap_screens(struct terminal *t, bool alt)
{
	struct cell *g = t->grid;
	struct saved s = t->saved;

	if (t->alt == alt)
		return;
	t->grid = t->other;
	t->other = g;
	t->saved = t->saved_alt;
	t->saved_alt = s;
	t->alt = alt;
	t->back = t->seen = 0;
	t->selected = false;
}

static void
reset(struct terminal *t)
{
	swap_screens(t, false);
	memset(&t->pen, 0, sizeof(t->pen));
	t->app_cursor = t->hide_cursor = t->no_wrap = t->insert = false;
	t->origin = t->paste = t->graphics = t->mouse_sgr = false;
	t->mouse = 0;
	t->top = 0;
	t->bottom = t->rows - 1;
}

static void
set_mode(struct terminal *t, int mode, bool on)
{
	if (t->prefix != '?') {
		if (mode == 4)
			t->insert = on;
		return;
	}
	switch (mode) {
	case 1:
		t->app_cursor = on;
		break;
	case 6:
		t->origin = on;
		go(t, 0, on ? t->top : 0);
		break;
	case 7:
		t->no_wrap = !on;
		break;
	case 25:
		t->hide_cursor = !on;
		break;
	case 1000: case 1002: case 1003:
		t->mouse = on ? mode : 0;
		break;
	case 1006:
		t->mouse_sgr = on;
		break;
	case 47: case 1047: case 1049:
		if (on && mode == 1049)
			cursor_save(t);
		if (on && !t->alt) {
			int x = t->x, y = t->y;

			swap_screens(t, true);
			clear(t, 0, 0, 0, t->rows);
			go(t, x, y);
		} else if (!on)
			swap_screens(t, false);
		if (!on && mode == 1049)
			cursor_restore(t);
		break;
	case 2004:
		t->paste = on;
		break;
	}
}

static void
set_look(struct terminal *t)
{
	struct cell *p = &t->pen;
	int i;

	for (i = 0; i < t->nparams; i++) {
		int n = t->params[i];

		if (n == 0)
			memset(p, 0, sizeof(*p));
		else if (n == 1)
			p->attr |= BOLD;
		else if (n == 2)
			p->attr |= FAINT;
		else if (n == 3)
			p->attr |= ITALIC;
		else if (n == 4)
			p->attr |= UNDERLINE;
		else if (n == 7)
			p->attr |= REVERSE;
		else if (n == 8)
			p->attr |= HIDDEN;
		else if (n == 9)
			p->attr |= STRIKE;
		else if (n == 22)
			p->attr &= ~(BOLD | FAINT);
		else if (n == 23)
			p->attr &= ~ITALIC;
		else if (n == 24)
			p->attr &= ~UNDERLINE;
		else if (n == 27)
			p->attr &= ~REVERSE;
		else if (n == 28)
			p->attr &= ~HIDDEN;
		else if (n == 29)
			p->attr &= ~STRIKE;
		else if (n >= 30 && n <= 37)
			p->fg = n - 30 + 1;
		else if (n == 39)
			p->fg = 0;
		else if (n >= 40 && n <= 47)
			p->bg = n - 40 + 1;
		else if (n == 49)
			p->bg = 0;
		else if (n >= 90 && n <= 97)
			p->fg = n - 90 + 9;
		else if (n >= 100 && n <= 107)
			p->bg = n - 100 + 9;
		else if (n == 38 || n == 48) {
			uint32_t c = 0;

			if (i + 2 < t->nparams && t->params[i + 1] == 5) {
				c = color256(t->params[i + 2] & 255);
				i += 2;
			} else if (i + 4 < t->nparams &&
			    t->params[i + 1] == 2) {
				c = 0xff000000 |
				    (t->params[i + 2] & 255) << 16 |
				    (t->params[i + 3] & 255) << 8 |
				    (t->params[i + 4] & 255);
				i += 4;
			} else
				return;
			if (n == 38)
				p->fg = c;
			else
				p->bg = c;
		}
	}
}

static void
control(struct terminal *t, char ch)
{
	int n = t->params[0] > 0 ? t->params[0] : 1, i;
	int left = t->cols - t->x;
	struct cell *c = at(t, t->x, t->y);

	if (t->inter != 0) {
		if (t->inter == '!' && ch == 'p')
			reset(t);
		return;
	}
	if (t->prefix != 0 && strchr("hlnJK", ch) == NULL &&
	    !(t->prefix == '>' && ch == 'c'))
		return;
	switch (ch) {
	case '@':
		if (n > left)
			n = left;
		memmove(c + n, c, (left - n) * sizeof(*c));
		for (i = 0; i < n; i++)
			c[i] = blank(t);
		break;
	case 'A':
		go(t, t->x, t->y >= t->top && t->y - n < t->top ? t->top :
		    t->y - n);
		break;
	case 'B': case 'e':
		go(t, t->x, t->y <= t->bottom && t->y + n > t->bottom ?
		    t->bottom : t->y + n);
		break;
	case 'C': case 'a':
		go(t, t->x + n, t->y);
		break;
	case 'D':
		go(t, t->x - n, t->y);
		break;
	case 'E':
		go(t, 0, t->y + n);
		break;
	case 'F':
		go(t, 0, t->y - n);
		break;
	case 'G': case '`':
		go(t, n - 1, t->y);
		break;
	case 'H': case 'f':
		i = t->nparams > 1 && t->params[1] > 0 ? t->params[1] : 1;
		go(t, i - 1, n - 1 + (t->origin ? t->top : 0));
		break;
	case 'd':
		go(t, t->x, n - 1 + (t->origin ? t->top : 0));
		break;
	case 'I':
		go(t, (t->x / 8 + n) * 8, t->y);
		break;
	case 'Z':
		go(t, ((t->x + 7) / 8 - n) * 8, t->y);
		break;
	case 'J':
		if (t->params[0] == 0)
			clear(t, t->x, t->y, 0, t->rows);
		else if (t->params[0] == 1)
			clear(t, 0, 0, t->x + 1, t->y);
		else if (t->params[0] == 2)
			clear(t, 0, 0, 0, t->rows);
		else if (t->params[0] == 3) {
			for (i = 0; i < HISTORY; i++) {
				free(t->history[i].cells);
				t->history[i] = (struct row){ 0 };
			}
			t->pushed = 0;
			t->back = t->seen = 0;
			t->selected = false;
		}
		break;
	case 'K':
		clear(t, t->params[0] == 0 ? t->x : 0, t->y,
		    t->params[0] == 1 ? t->x + 1 : t->cols, t->y);
		break;
	case 'L': case 'M':
		if (t->y < t->top || t->y > t->bottom)
			break;
		if (ch == 'L')
			scroll_down(t, t->y, n);
		else {
			/* These rows don't go into the history. */
			bool alt = t->alt;

			t->alt = true;
			scroll_up(t, t->y, n);
			t->alt = alt;
		}
		break;
	case 'P':
		if (n > left)
			n = left;
		memmove(c, c + n, (left - n) * sizeof(*c));
		clear(t, t->cols - n, t->y, t->cols, t->y);
		break;
	case 'S':
		scroll_up(t, t->top, n);
		break;
	case 'T':
		scroll_down(t, t->top, n);
		break;
	case 'X':
		clear(t, t->x, t->y, n < left ? t->x + n : t->cols, t->y);
		break;
	case 'b':
		for (i = 0; i < n && i < t->cols * t->rows && t->last; i++)
			put(t, t->last);
		break;
	case 'c':
		if (t->params[0] == 0)
			sendf(t, t->prefix == '>' ? "\033[>0;1;0c" :
			    "\033[?1;2c");
		break;
	case 'h': case 'l':
		for (i = 0; i < t->nparams; i++)
			set_mode(t, t->params[i], ch == 'h');
		break;
	case 'm':
		set_look(t);
		break;
	case 'n':
		if (t->params[0] == 5)
			sendf(t, "\033[0n");
		else if (t->params[0] == 6)
			sendf(t, "\033[%d;%dR", t->y + 1, t->x + 1);
		break;
	case 'r':
		i = t->nparams > 1 && t->params[1] > 0 ? t->params[1] :
		    t->rows;
		if (i > t->rows)
			i = t->rows;
		if (n < i) {
			t->top = n - 1;
			t->bottom = i - 1;
			go(t, 0, t->origin ? t->top : 0);
		}
		break;
	case 's':
		cursor_save(t);
		break;
	case 'u':
		cursor_restore(t);
		break;
	}
}

static void
escape(struct terminal *t, char ch)
{
	t->state = GROUND;
	switch (ch) {
	case '[':
		t->state = CSI;
		memset(t->params, 0, sizeof(t->params));
		t->nparams = 1;
		t->prefix = t->inter = 0;
		break;
	case ']':
		t->state = OSC;
		t->nosc = 0;
		break;
	case 'P': case 'X': case '^': case '_':
		t->state = STRING;
		break;
	case '(': case ')': case '*': case '+':
		t->state = CHARSET;
		t->charset = ch;
		break;
	case '#': case '%': case ' ':
		t->state = SKIP;
		break;
	case '7':
		cursor_save(t);
		break;
	case '8':
		cursor_restore(t);
		break;
	case 'D':
		line_feed(t);
		break;
	case 'E':
		t->x = 0;
		line_feed(t);
		break;
	case 'M':
		if (t->y == t->top)
			scroll_down(t, t->top, 1);
		else
			go(t, t->x, t->y - 1);
		break;
	case 'c':
		reset(t);
		clear(t, 0, 0, 0, t->rows);
		go(t, 0, 0);
		break;
	}
}

static void
osc_done(struct window *w, struct terminal *t)
{
	t->osc[t->nosc] = '\0';
	if ((t->osc[0] == '0' || t->osc[0] == '2') && t->osc[1] == ';' &&
	    t->osc[2] != '\0')
		window_title(w, t->osc + 2);
}

static void
take(struct window *w, struct terminal *t, unsigned char b)
{
	/* The end of a string: BEL, or ESC and a backslash. */
	if (t->state == OSC || t->state == STRING) {
		if (b == 7 || b == 27) {
			if (t->state == OSC)
				osc_done(w, t);
			t->state = b == 27 ? ESCAPE : GROUND;
		} else if (t->state == OSC && b >= 32 &&
		    t->nosc < sizeof(t->osc) - 1)
			t->osc[t->nosc++] = b;
		return;
	}
	if (b < 32 || b == 127) {
		t->utf_more = 0;
		switch (b) {
		case 8:
			go(t, t->x - 1, t->y);
			break;
		case 9:
			go(t, (t->x / 8 + 1) * 8, t->y);
			break;
		case 10: case 11: case 12:
			line_feed(t);
			break;
		case 13:
			go(t, 0, t->y);
			break;
		case 24: case 26:
			t->state = GROUND;
			break;
		case 27:
			t->state = ESCAPE;
			break;
		}
		return;
	}
	switch (t->state) {
	case ESCAPE:
		escape(t, b);
		return;
	case CHARSET:
		if (t->charset == '(')
			t->graphics = b == '0';
		t->state = GROUND;
		return;
	case SKIP:
		t->state = GROUND;
		return;
	case CSI:
		if (b >= '0' && b <= '9') {
			int *p = &t->params[t->nparams - 1];

			if (*p < 10000)
				*p = *p * 10 + b - '0';
		} else if (b == ';' || b == ':') {
			if (t->nparams < MAXPARAMS)
				t->nparams++;
		} else if (b >= '<' && b <= '?')
			t->prefix = b;
		else if (b < '0')
			t->inter = b;
		else {
			t->state = GROUND;
			control(t, b);
		}
		return;
	default:
		break;
	}
	if (b < 0x80) {
		t->utf_more = 0;
		put(t, b);
	} else if (b >= 0xc0) {
		t->utf_more = b >= 0xf0 ? 3 : b >= 0xe0 ? 2 : 1;
		t->utf = b & (0x3f >> t->utf_more);
	} else if (t->utf_more > 0) {
		t->utf = t->utf << 6 | (b & 0x3f);
		if (--t->utf_more == 0)
			put(t, t->utf);
	}
}

static int
term_fd(struct window *w)
{
	struct terminal *t = w->data;

	return t->fd;
}

static bool rows_changed(struct window *, struct terminal *, int *, int *);

static void
term_readable(struct window *w)
{
	struct terminal *t = w->data;
	unsigned char buf[16384];
	int64_t until = now_ms() + 8;
	ssize_t n, i;
	int a, b;

	/* As much as there is, but let the screen keep up. */
	do {
		n = read(t->fd, buf, sizeof(buf));
		if (n < 0 && (errno == EAGAIN || errno == EINTR))
			break;
		if (n <= 0) {
			window_close(w);
			return;
		}
		for (i = 0; i < n; i++)
			take(w, t, buf[i]);
	} while (now_ms() < until);
	/* Often it's only a row or two that's different. */
	if (t->back > 0 || t->seen > 0)
		window_dirty(w);
	else if (rows_changed(w, t, &a, &b)) {
		int h;

		text_cell(settings.term_size, NULL, &h, NULL);
		window_dirty_part(w, (struct rect){ 0, PAD + (a - 1) * h,
		    w->w, (b - a + 3) * h });
	}
}

/* ---- Showing it ---- */

/* The cells of a row, counted from the first one ever. */
static const struct cell *
row_at(struct terminal *t, int64_t row, int *n)
{
	int64_t first = t->alt ? 0 : t->pushed;

	*n = 0;
	if (row >= first && row < first + t->rows) {
		*n = t->cols;
		return at(t, 0, (int)(row - first));
	}
	if (t->alt || row < 0 || row >= t->pushed || row < t->pushed - HISTORY)
		return NULL;
	*n = t->history[row % HISTORY].n;
	return t->history[row % HISTORY].cells;
}

static int64_t
first_shown(struct terminal *t)
{
	return (t->alt ? 0 : t->pushed) - t->back;
}

static bool
is_selected(struct terminal *t, int64_t row, int col)
{
	int64_t a = t->sel_row, b = t->end_row;
	int ac = t->sel_col, bc = t->end_col;

	if (!t->selected)
		return false;
	if (a > b || (a == b && ac > bc)) {
		a = t->end_row;
		b = t->sel_row;
		ac = t->end_col;
		bc = t->sel_col;
	}
	return (row > a || (row == a && col >= ac)) &&
	    (row < b || (row == b && col < bc));
}

/* Lines and blocks have to touch, so they're drawn to fill the cell. */
static bool
draw_block(struct surface *s, struct rect r, uint32_t ch, uint32_t c)
{
	/* Which way the lines go: 1 left, 2 right, 4 up, 8 down. */
	static const struct {
		uint16_t ch;
		uint8_t ways;
	} lines[] = {
		{ 0x2500, 3 }, { 0x2501, 3 }, { 0x2502, 12 }, { 0x2503, 12 },
		{ 0x250c, 10 }, { 0x2510, 9 }, { 0x2514, 6 }, { 0x2518, 5 },
		{ 0x251c, 14 }, { 0x2524, 13 }, { 0x252c, 11 }, { 0x2534, 7 },
		{ 0x253c, 15 }, { 0x256d, 10 }, { 0x256e, 9 }, { 0x256f, 5 },
		{ 0x2570, 6 }, { 0x2550, 3 }, { 0x2551, 12 }, { 0x2554, 10 },
		{ 0x2557, 9 }, { 0x255a, 6 }, { 0x255d, 5 }, { 0x2560, 14 },
		{ 0x2563, 13 }, { 0x2566, 11 }, { 0x2569, 7 }, { 0x256c, 15 },
	};
	int mx = r.x + r.w / 2, my = r.y + r.h / 2;
	size_t i;

	if (ch >= 0x2581 && ch <= 0x2588) {
		int h = (r.h * (int)(ch - 0x2580) + 4) / 8;

		fill(s, (struct rect){ r.x, r.y + r.h - h, r.w, h }, c);
		return true;
	}
	if (ch >= 0x2589 && ch <= 0x258f) {
		fill(s, (struct rect){ r.x, r.y, (r.w * (int)(0x2590 - ch) +
		    4) / 8, r.h }, c);
		return true;
	}
	if (ch == 0x2580) {
		fill(s, (struct rect){ r.x, r.y, r.w, r.h / 2 }, c);
		return true;
	}
	if (ch == 0x2590) {
		fill(s, (struct rect){ mx, r.y, r.x + r.w - mx, r.h }, c);
		return true;
	}
	if (ch >= 0x2591 && ch <= 0x2593) {
		fill(s, r, (c & 0xffffff) | (ch - 0x2590) * 64 << 24);
		return true;
	}
	for (i = 0; i < sizeof(lines) / sizeof(*lines); i++) {
		if (lines[i].ch != ch)
			continue;
		if (lines[i].ways & 1)
			fill(s, (struct rect){ r.x, my, mx - r.x + 1, 1 }, c);
		if (lines[i].ways & 2)
			fill(s, (struct rect){ mx, my, r.x + r.w - mx, 1 }, c);
		if (lines[i].ways & 4)
			fill(s, (struct rect){ mx, r.y, 1, my - r.y + 1 }, c);
		if (lines[i].ways & 8)
			fill(s, (struct rect){ mx, my, 1, r.y + r.h - my }, c);
		return true;
	}
	return false;
}

static void
cell_draw(struct surface *s, struct rect r, int ascent, struct cell c,
    bool chosen, int cursor)
{
	const struct scheme *look = scheme();
	uint32_t fg = color_of(c.fg, look->ink), bg = color_of(c.bg,
	    look->paper);

	if (c.attr & REVERSE) {
		uint32_t swap = fg;

		fg = bg;
		bg = swap;
	}
	if (c.attr & FAINT)
		fg = mix(fg, bg, 2, 5);
	if (chosen)
		bg = look->chosen, fg = look->ink;
	if (cursor == 1) {		/* a block */
		bg = look->cursor;
		fg = look->paper;
	}
	if (bg != look->paper)
		fill(s, r, bg);
	if (c.attr & UNDERLINE)
		fill(s, (struct rect){ r.x, r.y + ascent + 2, r.w, 1 }, fg);
	if (c.attr & STRIKE)
		fill(s, (struct rect){ r.x, r.y + ascent * 2 / 3, r.w, 1 },
		    fg);
	if (c.ch > ' ' && !(c.attr & HIDDEN) && !draw_block(s, r, c.ch, fg))
		text_glyph(s, r.x, r.y + ascent, c.ch, settings.term_size,
		    TEXT_MONO | (c.attr & BOLD ? TEXT_BOLD : 0), fg);
	if (cursor == 2)
		fill(s, (struct rect){ r.x, r.y, 2, r.h }, look->cursor);
	else if (cursor == 3)
		fill(s, (struct rect){ r.x, r.y + r.h - 3, r.w, 3 },
		    look->cursor);
	else if (cursor == 4)		/* the keys go somewhere else */
		round_line(s, r, 0, 0, 1, look->cursor);
}

/* Which rows, from a to b, look different from the last time this was called.
 * Only for when it's not scrolled back. */
static bool
rows_changed(struct window *w, struct terminal *t, int *a, int *b)
{
	int64_t base = t->alt ? 0 : t->pushed;
	int x, y, n, first = -1, last = -1;

	if (t->nsums != t->rows) {
		free(t->sums);
		t->sums = calloc(t->rows, sizeof(*t->sums));
		if (t->sums == NULL)
			die("no memory for a terminal");
		t->nsums = t->rows;
	}
	for (y = 0; y < t->rows; y++) {
		const struct cell *c = row_at(t, base + y, &n);
		uint64_t h = 1;

		for (x = 0; x < n; x++) {
			h = (h ^ ((uint64_t)c[x].fg << 32 | c[x].ch)) *
			    0x9e3779b97f4a7c15;
			h ^= h >> 29;
			h = (h ^ ((uint64_t)c[x].bg << 32 | c[x].attr << 1 |
			    is_selected(t, base + y, x))) * 0x9e3779b97f4a7c15;
			h ^= h >> 29;
		}
		if (y == t->y && !t->hide_cursor)
			h += 1 + t->x * 2 + window_focused(w);
		if (h == t->sums[y])
			continue;
		t->sums[y] = h;
		first = first < 0 ? y : first;
		last = y;
	}
	if (a != NULL && first >= 0) {
		*a = first;
		*b = last;
	}
	return first >= 0;
}

static void
term_paint(struct window *w, struct surface *s)
{
	struct terminal *t = w->data;
	int cw, chh, ascent, x, y, n, size = history_size(t);
	int up = (int)ceilf(t->seen), rows = t->rows, shift;
	struct rect all = { 0, 0, s->w, s->h }, clip = s->clip;
	int64_t base = t->alt ? 0 : t->pushed, row = base - up;

	text_cell(settings.term_size, &cw, &chh, &ascent);
	if (clip.h == s->h)
		rows_changed(w, t, NULL, NULL);
	fill(s, all, scheme()->paper);
	/* While it glides, there's a part of a row at the top and bottom. */
	shift = (int)((up - t->seen) * chh);
	if (shift > 0) {
		surface_clip(s, (struct rect){ 0, PAD, s->w, rows * chh });
		rows++;
	}
	for (y = 0; y < rows; y++, row++) {
		const struct cell *cells = row_at(t, row, &n);
		int top = PAD + y * chh - shift;

		/* Letters may stick out a little. */
		if (top - chh >= clip.y + clip.h || top + 2 * chh <= clip.y)
			continue;
		for (x = 0; x < t->cols; x++) {
			struct cell c = cells != NULL && x < n ? cells[x] :
			    (struct cell){ 0 };
			struct rect r = { PAD + x * cw, PAD + y * chh - shift,
			    cw, chh };
			int cursor = 0;

			if (!t->hide_cursor && x == t->x && row == base + t->y)
				cursor = window_focused(w) ?
				    settings.term_cursor + 1 : 4;
			cell_draw(s, r, ascent, c, is_selected(t, row, x),
			    cursor);
		}
	}
	s->clip = clip;
	if (t->back > 0) {
		int h = s->h * t->rows / (size + t->rows), top;

		h = h < 24 ? 24 : h;
		top = (int)((s->h - h) * (size - t->seen) / (size > 0 ? size :
		    1));
		round_fill(s, (struct rect){ s->w - 8, top + 1, 5, h - 2 },
		    bend(2.5f), bend(2.5f), 0x80000000 | (scheme()->ink &
		    0xffffff), 0x80000000 | (scheme()->ink & 0xffffff));
	}
	sunken(s, all, bend(3), theme.rim, 0, 0x60);
}

static void
term_tick(struct window *w)
{
	struct terminal *t = w->data;

	if (t->seen == t->back)
		return;
	t->seen += (t->back - t->seen) * 0.38f;
	if (fabsf(t->back - t->seen) < 0.06f || settings.motion == 0)
		t->seen = t->back;
	else
		window_tick(w, 15);
	window_dirty(w);
}

static void
term_resized(struct window *w)
{
	struct terminal *t = w->data;
	int cw, chh, cols, rows, x, y, k, over;
	struct winsize ws = { 0 };

	text_cell(settings.term_size, &cw, &chh, NULL);
	cols = (w->w - 2 * PAD) / cw;
	rows = (w->h - 2 * PAD) / chh;
	if (cols < 2)
		cols = 2;
	if (rows < 1)
		rows = 1;
	if (cols == t->cols && rows == t->rows)
		return;
	/* Rows that no longer fit go into the history, from the top. */
	over = t->y - rows + 1;
	if (over < 0)
		over = 0;
	for (y = 0; y < over && !t->alt; y++)
		push_history(t, at(t, 0, y), t->cols);
	for (k = 0; k < 2; k++) {
		struct cell *from = k ? t->other : t->grid;
		struct cell *to = calloc((size_t)cols * rows, sizeof(*to));
		int skip = k ? 0 : over;

		if (to == NULL)
			die("no memory for a terminal");
		for (y = 0; y < rows && y + skip < t->rows && from; y++)
			for (x = 0; x < cols && x < t->cols; x++)
				to[y * cols + x] = from[(y + skip) * t->cols +
				    x];
		free(from);
		*(k ? &t->other : &t->grid) = to;
	}
	t->cols = cols;
	t->rows = rows;
	t->top = 0;
	t->bottom = rows - 1;
	t->back = t->seen = 0;
	t->selected = false;
	go(t, t->x, t->y - over);
	ws.ws_col = cols;
	ws.ws_row = rows;
	ws.ws_xpixel = cols * cw;
	ws.ws_ypixel = rows * chh;
	ioctl(t->fd, TIOCSWINSZ, &ws);
	window_dirty(w);
}

/* ---- Typing and selecting ---- */

enum { T_COPY, T_PASTE, T_NEW, T_BIGGER, T_SMALLER, T_SETTINGS };
static void term_do(unsigned id, int cmd);

static void
copy(struct terminal *t)
{
	int64_t a = t->sel_row < t->end_row ? t->sel_row : t->end_row;
	int64_t b = t->sel_row < t->end_row ? t->end_row : t->sel_row, row;
	size_t room = (size_t)(b - a + 1) * (t->cols * 4 + 1) + 1, len = 0;
	char *out;
	int x, n;

	if (!t->selected || (out = malloc(room)) == NULL)
		return;
	for (row = a; row <= b; row++) {
		const struct cell *c = row_at(t, row, &n);
		size_t end = len;

		for (x = 0; x < n && x < t->cols; x++) {
			uint32_t ch = c[x].ch != 0 ? c[x].ch : ' ';

			if (!is_selected(t, row, x))
				continue;
			if (ch < 0x80)
				out[len++] = ch;
			else {
				int more = ch >= 0x10000 ? 3 : ch >= 0x800 ? 2 :
				    1;

				out[len++] = (0xff00 >> (more + 1) & 0xff) |
				    ch >> (6 * more);
				while (more-- > 0)
					out[len++] = 0x80 |
					    (ch >> (6 * more) & 0x3f);
			}
			if (c[x].ch > ' ')
				end = len;
		}
		len = end;		/* no spaces at the end of a row */
		if (row < b)
			out[len++] = '\n';
	}
	out[len] = '\0';
	clipboard_set(out);
}

static void
paste(struct terminal *t)
{
	const char *s = clipboard_get();
	char *clean = strdup(s);
	size_t i, n = 0;

	if (clean == NULL || *s == '\0') {
		free(clean);
		return;
	}
	/* Copied text must not be able to end the paste or give commands. */
	for (i = 0; s[i] != '\0'; i++)
		if (s[i] == '\n')
			clean[n++] = '\r';
		else if ((unsigned char)s[i] >= 32 || s[i] == '\t')
			clean[n++] = s[i];
	if (t->paste)
		sendf(t, "\033[200~");
	send_bytes(t, clean, n);
	if (t->paste)
		sendf(t, "\033[201~");
	free(clean);
}

static void
scroll_view(struct window *w, struct terminal *t, int rows)
{
	int size = history_size(t);

	t->back += rows;
	t->back = t->back < 0 ? 0 : t->back > size ? size : t->back;
	window_tick(w, 0);
}

static void
term_key(struct window *w, const struct key *k)
{
	static const struct {
		uint32_t key;
		int number;	/* ESC [ number ~ */
		char letter;	/* or ESC [ letter */
	} keys[] = {
		{ K_UP, 0, 'A' }, { K_DOWN, 0, 'B' }, { K_RIGHT, 0, 'C' },
		{ K_LEFT, 0, 'D' }, { K_HOME, 0, 'H' }, { K_END, 0, 'F' },
		{ K_INSERT, 2, 0 }, { K_DELETE, 3, 0 }, { K_PAGEUP, 5, 0 },
		{ K_PAGEDOWN, 6, 0 }, { K_F1, 0, 'P' }, { K_F1 + 1, 0, 'Q' },
		{ K_F1 + 2, 0, 'R' }, { K_F1 + 3, 0, 'S' },
		{ K_F1 + 4, 15, 0 }, { K_F1 + 5, 17, 0 }, { K_F1 + 6, 18, 0 },
		{ K_F1 + 7, 19, 0 }, { K_F1 + 8, 20, 0 }, { K_F1 + 9, 21, 0 },
		{ K_F1 + 10, 23, 0 }, { K_F12, 24, 0 },
	};
	struct terminal *t = w->data;
	bool ctrl = k->mods & MOD_CTRL, shift = k->mods & MOD_SHIFT;
	bool alt = k->mods & MOD_ALT;
	int mod = 1 + (shift ? 1 : 0) + (alt ? 2 : 0) + (ctrl ? 4 : 0);
	char c = (char)k->ch, typed[4];
	struct key bare = *k;
	size_t i;

	if (ctrl && shift && k->plain == 'c') {
		copy(t);
		return;
	}
	if ((ctrl && shift && k->plain == 'v') ||
	    (shift && k->ch == K_INSERT)) {
		paste(t);
		return;
	}
	if (ctrl && (k->ch == '+' || k->ch == '=' || k->ch == '-')) {
		term_do(w->id, k->ch == '-' ? T_SMALLER : T_BIGGER);
		return;
	}
	if (shift && k->ch == K_PAGEUP) {
		scroll_view(w, t, t->rows - 1);
		return;
	}
	if (shift && k->ch == K_PAGEDOWN) {
		scroll_view(w, t, 1 - t->rows);
		return;
	}
	if (t->back > 0 || t->selected)
		window_dirty(w);
	t->back = t->seen = 0;
	t->selected = false;
	if (k->ch >= KEY_SPECIAL) {
		for (i = 0; i < sizeof(keys) / sizeof(*keys); i++) {
			if (keys[i].key != k->ch)
				continue;
			if (keys[i].letter != 0 && mod > 1)
				sendf(t, "\033[1;%d%c", mod, keys[i].letter);
			else if (keys[i].letter != 0)
				sendf(t, "\033%c%c", keys[i].letter >= 'P' ||
				    t->app_cursor ? 'O' : '[', keys[i].letter);
			else if (mod > 1)
				sendf(t, "\033[%d;%d~", keys[i].number, mod);
			else
				sendf(t, "\033[%d~", keys[i].number);
		}
		return;
	}
	if (k->ch == '\t' && shift) {
		sendf(t, "\033[Z");
		return;
	}
	if (ctrl) {
		if (k->plain >= 'a' && k->plain <= 'z')
			c = k->plain & 31;
		else if (k->plain == ' ' || k->ch == '@' || k->plain == '2')
			c = 0;
		else if (k->plain >= '[' && k->plain <= ']')
			c = k->plain & 31;
		else if (k->ch >= '[' && k->ch <= ']')
			c = k->ch & 31;
		else if (k->plain == '/' || k->plain == '-')
			c = 31;
		else if (k->ch == 127)
			c = 8;
	}
	if (alt)
		send_bytes(t, "\033", 1);
	bare.mods = 0;
	if (!ctrl && key_text(&bare, typed) > 1)
		send_bytes(t, typed, (size_t)key_text(&bare, typed));
	else
		send_bytes(t, &c, 1);
}

static void
place(struct terminal *t, const struct mouse *m, int64_t *row, int *col)
{
	int cw, chh, y;

	text_cell(settings.term_size, &cw, &chh, NULL);
	*col = (m->x - PAD + cw / 2) / cw;
	*col = m->x < PAD || *col < 0 ? 0 : *col > t->cols ? t->cols : *col;
	y = m->y < PAD ? 0 : (m->y - PAD) / chh;
	*row = first_shown(t) + (y >= t->rows ? t->rows - 1 : y);
}

static bool
word_char(uint32_t ch)
{
	return ch > ' ' && (ch >= 0x80 || strchr("()[]{}<>\"'`|;,", ch) ==
	    NULL);
}

static void
term_do(unsigned id, int cmd)
{
	struct window *w = window_find(id);

	if (w == NULL)
		return;
	if (cmd == T_COPY)
		copy(w->data);
	else if (cmd == T_PASTE)
		paste(w->data);
	else if (cmd == T_NEW)
		terminal_open(NULL, NULL);
	else if (cmd == T_SETTINGS)
		settings_open(PAGE_TERMINAL);
	else {
		int size = settings.term_size + (cmd == T_BIGGER ? 1 : -1);

		settings.term_size = size < 10 ? 10 : size > 28 ? 28 : size;
		desk_settings();
	}
}

static void
term_menu(struct window *w)
{
	struct terminal *t = w->data;
	struct item items[] = {
		{ .icon = ICON_COPY, .label = "Copy", .hint = "Ctrl+Shift+C",
		    .cmd = T_COPY, .off = !t->selected },
		{ .icon = ICON_PASTE, .label = "Paste", .hint = "Ctrl+Shift+V",
		    .cmd = T_PASTE, .off = *clipboard_get() == '\0' },
		{ 0 },
		{ .label = "Bigger Letters", .hint = "Ctrl++",
		    .cmd = T_BIGGER },
		{ .label = "Smaller Letters", .hint = "Ctrl+-",
		    .cmd = T_SMALLER },
		{ 0 },
		{ .icon = ICON_TERMINAL, .label = "New Terminal",
		    .hint = "Super+T", .cmd = T_NEW },
		{ .icon = ICON_SETTINGS, .label = "Terminal Settings",
		    .cmd = T_SETTINGS },
	};

	popup_open(items, sizeof(items) / sizeof(*items), term_do, w->id);
}

static void
term_mouse(struct window *w, const struct mouse *m)
{
	struct terminal *t = w->data;
	int cw, chh, col, n, turn = 0;
	int64_t row;

	if (m->what == MOUSE_WHEEL) {
		/* Whole rows only; what's left counts the next time. */
		t->wheel += m->wheel * (t->mouse != 0 ? 1 : 3);
		turn = (int)t->wheel;
		t->wheel -= turn;
		if (turn == 0)
			return;
	}
	/* Programs that want the mouse get it, unless shift is held. */
	if (t->mouse != 0 && !(m->mods & MOD_SHIFT) &&
	    m->what != MOUSE_LEAVE) {
		int b = m->what == MOUSE_WHEEL ? (m->wheel > 0 ? 64 : 65) :
		    m->what == MOUSE_MOVE ? (m->held ? 32 : 35) :
		    m->button - 1, x, y;

		if (m->what == MOUSE_MOVE && (t->mouse == 1000 ||
		    (t->mouse == 1002 && !m->held)))
			return;
		text_cell(settings.term_size, &cw, &chh, NULL);
		x = (m->x - PAD) / cw + 1;
		y = (m->y - PAD) / chh + 1;
		x = x < 1 ? 1 : x > t->cols ? t->cols : x;
		y = y < 1 ? 1 : y > t->rows ? t->rows : y;
		if (t->mouse_sgr)
			sendf(t, "\033[<%d;%d;%d%c", b, x, y,
			    m->what == MOUSE_UP ? 'm' : 'M');
		else if (x < 224 && y < 224) {
			char buf[6] = { 27, '[', 'M', (char)(32 +
			    (m->what == MOUSE_UP ? 3 : b)), (char)(32 + x),
			    (char)(32 + y) };

			send_bytes(t, buf, 6);
		}
		return;
	}
	if (m->what == MOUSE_WHEEL) {
		if (t->alt) {
			for (n = abs(turn); n > 0; n--)
				sendf(t, "\033%c%c", t->app_cursor ? 'O' : '[',
				    m->wheel > 0 ? 'A' : 'B');
		} else
			scroll_view(w, t, turn);
		return;
	}
	place(t, m, &row, &col);
	if (m->what == MOUSE_DOWN && m->button == 2)
		paste(t);
	else if (m->what == MOUSE_DOWN && m->button == 3)
		term_menu(w);
	else if (m->what == MOUSE_DOWN && m->button == 1) {
		t->selected = t->selecting = false;
		t->sel_row = t->end_row = row;
		if (m->clicks == 2) {
			const struct cell *c = row_at(t, row, &n);
			int a, b;

			text_cell(settings.term_size, &cw, NULL, NULL);
			a = b = m->x < PAD ? 0 : (m->x - PAD) / cw;
			while (a > 0 && a <= n && word_char(c[a - 1].ch))
				a--;
			while (b < n && word_char(c[b].ch))
				b++;
			t->sel_col = a;
			t->end_col = b;
			t->selected = b > a;
		} else if (m->clicks >= 3) {
			t->sel_col = 0;
			t->end_col = t->cols;
			t->selected = true;
		} else {
			t->sel_col = t->end_col = col;
			t->selecting = true;
		}
		window_dirty(w);
	} else if (m->what == MOUSE_MOVE && t->selecting && m->held) {
		if (m->y < 0)
			scroll_view(w, t, 1);
		else if (m->y > w->h)
			scroll_view(w, t, -1);
		t->end_row = row;
		t->end_col = col;
		t->selected = t->sel_row != row || t->sel_col != col;
		window_dirty(w);
	} else if (m->what == MOUSE_UP)
		t->selecting = false;
}

static void
term_closed(struct window *w)
{
	struct terminal *t = w->data;
	int i;

	close(t->fd);
	for (i = 0; i < HISTORY; i++)
		free(t->history[i].cells);
	free(t->grid);
	free(t->other);
	free(t->sums);
	free(t);
}

static const struct app terminal_app = {
	.icon = ICON_TERMINAL, .paint = term_paint, .resized = term_resized,
	.key = term_key, .mouse = term_mouse, .fd = term_fd,
	.readable = term_readable, .tick = term_tick, .closed = term_closed,
};

/* The program's side: the shell in a terminal of its own. */
static void
child(const char *tty, const char *folder, char *const argv[])
{
	struct passwd *pw = getpwuid(getuid());
	const char *shell = getenv("SHELL"), *slash;
	char name[64];
	int fd;

	setsid();
	fd = open(tty, O_RDWR);
	if (fd < 0)
		_exit(126);
	ioctl(fd, TIOCSCTTY, 0);
	dup2(fd, 0);
	dup2(fd, 1);
	dup2(fd, 2);
	if (fd > 2)
		close(fd);
	signal(SIGCHLD, SIG_DFL);
	signal(SIGPIPE, SIG_DFL);
	setenv("TERM", "xterm-256color", 1);
	setenv("COLORTERM", "truecolor", 1);
	unsetenv("COLUMNS");
	unsetenv("LINES");
	/* Home is as good when the folder can't be used. */
	if (folder != NULL && chdir(folder) < 0)
		folder = NULL;
	if (argv != NULL) {
		execvp(argv[0], argv);
		fprintf(stderr, "%s: %s\r\n", argv[0], strerror(errno));
		sleep(3);
		_exit(127);
	}
	if (shell == NULL || *shell == '\0')
		shell = pw != NULL && *pw->pw_shell != '\0' ? pw->pw_shell :
		    "/bin/sh";
	if (folder == NULL && chdir(home_folder()) < 0 && chdir("/") < 0)
		_exit(126);
	slash = strrchr(shell, '/');
	snprintf(name, sizeof(name), "-%s", slash != NULL ? slash + 1 : shell);
	execl(shell, name, (char *)NULL);
	execl("/bin/sh", "-sh", (char *)NULL);
	_exit(127);
}

void
terminal_open(const char *folder, char *const argv[])
{
	struct terminal *t = calloc(1, sizeof(*t));
	struct winsize ws = { 0 };
	struct window *w;
	char tty[128], title[128] = "Terminal";
	const char *name;
	int cw, chh, side;
	pid_t pid;

	if (t == NULL)
		return;
	t->fd = posix_openpt(O_RDWR | O_NOCTTY | O_CLOEXEC);
	if (t->fd < 0 || grantpt(t->fd) < 0 || unlockpt(t->fd) < 0 ||
	    (name = ptsname(t->fd)) == NULL) {
		fprintf(stderr, "bryair-desktop: no terminal: %s\n",
		    strerror(errno));
		if (t->fd >= 0)
			close(t->fd);
		free(t);
		return;
	}
	snprintf(tty, sizeof(tty), "%s", name);
	text_cell(settings.term_size, &cw, &chh, NULL);
	if (argv != NULL) {
		/* Called after the file that's being edited, if there's one. */
		const char *what = argv[1] != NULL ? argv[1] : argv[0];
		const char *slash = strrchr(what, '/');

		snprintf(title, sizeof(title), "%s", slash != NULL ? slash + 1 :
		    what);
	}
	w = window_new(&terminal_app, t, title,
	    80 * cw + 2 * PAD, 25 * chh + 2 * PAD);
	if (w == NULL) {
		close(t->fd);
		free(t);
		return;
	}
	w->text = true;
	w->min_w = 20 * cw + 2 * PAD;
	w->min_h = 3 * chh + 2 * PAD;
	term_resized(w);
	ws.ws_col = t->cols;
	ws.ws_row = t->rows;
	/* The size has to be there before the program looks. And the program's
	 * side has to stay open until it has it, as it seems to have ended
	 * when nobody does. */
	side = open(tty, O_RDWR | O_NOCTTY | O_CLOEXEC);
	if (side >= 0)
		ioctl(side, TIOCSWINSZ, &ws);
	pid = fork();
	if (pid == 0)
		child(tty, folder, argv);
	if (side >= 0)
		close(side);
	if (pid < 0)
		window_close(w);
	fcntl(t->fd, F_SETFL, O_NONBLOCK);
}
