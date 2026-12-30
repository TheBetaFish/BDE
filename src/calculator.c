/* SPDX-License-Identifier: 0BSD */
/* The calculator. It reads the whole line, so 2+3*4 is 14. */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>

#include "look.h"

enum { PAD = 10, SHOWN = 96, COLS = 5, ROWS = 5 };

struct calculator {
	struct field line;
	char before[1100];	/* what the last result came from */
	bool done;		/* a result is shown: a number starts anew */
	struct ui ui;
};

/* ---- Working it out ---- */

struct parser {
	const char *at;
	bool bad;
	int deep;
};

static double sum(struct parser *p);

static void
spaces(struct parser *p)
{
	while (*p->at == ' ')
		p->at++;
}

static bool
word(struct parser *p, const char *w)
{
	size_t n = strlen(w);

	spaces(p);
	if (strncasecmp(p->at, w, n) != 0)
		return false;
	p->at += n;
	return true;
}

static double power(struct parser *p);

static double
value(struct parser *p)
{
	static const struct {
		const char *name;
		double (*of)(double);
	} functions[] = { { "sqrt", sqrt }, { "sin", sin }, { "cos", cos },
	    { "tan", tan }, { "ln", log }, { "log", log10 }, { "abs", fabs } };
	char *end;
	double v = 0;
	size_t i;

	if (++p->deep > 200) {
		p->bad = true;
		return 0;
	}
	spaces(p);
	if (*p->at == '(') {
		p->at++;
		v = sum(p);
		if (!word(p, ")") && *p->at != '\0')
			p->bad = true;
	} else if ((*p->at >= '0' && *p->at <= '9') || *p->at == '.') {
		v = strtod(p->at, &end);
		if (end == p->at)
			p->bad = true;
		p->at = end;
	} else if (word(p, "pi"))
		v = 3.14159265358979323846;
	else {
		for (i = 0; i < sizeof(functions) / sizeof(*functions); i++)
			if (word(p, functions[i].name)) {
				v = functions[i].of(value(p));
				break;
			}
		if (i == sizeof(functions) / sizeof(*functions))
			p->bad = true;
	}
	while (!p->bad && word(p, "%"))
		v /= 100;
	p->deep--;
	return v;
}

static double
sign(struct parser *p)
{
	double v;

	if (++p->deep > 200) {
		p->bad = true;
		return 0;
	}
	v = word(p, "-") ? -sign(p) : word(p, "+") ? sign(p) : power(p);
	p->deep--;
	return v;
}

/* -2^2 is -4, and 2^3^2 is 2^9. */
static double
power(struct parser *p)
{
	double v = value(p);

	return !p->bad && word(p, "^") ? pow(v, sign(p)) : v;
}

static double
product(struct parser *p)
{
	double v = sign(p);

	while (!p->bad)
		if (word(p, "*") || word(p, "x") || word(p, "\xc3\x97"))
			v *= sign(p);
		else if (word(p, "/"))
			v /= sign(p);
		else
			break;
	return v;
}

static double
sum(struct parser *p)
{
	double v = product(p);

	while (!p->bad)
		if (word(p, "+"))
			v += product(p);
		else if (word(p, "-"))
			v -= product(p);
		else
			break;
	return v;
}

static bool
work_out(const char *s, double *v)
{
	struct parser p = { .at = s };

	*v = sum(&p);
	spaces(&p);
	return !p.bad && *p.at == '\0';
}

/* ---- The window ---- */

static const char *const buttons[ROWS][COLS] = {
	{ "C", "(", ")", "Del", "/" },
	{ "7", "8", "9", "sqrt", "*" },
	{ "4", "5", "6", "^", "-" },
	{ "1", "2", "3", "%", "+" },
	{ "0", ".", "pi", "Copy", "=" },
};

static void
equals(struct window *w)
{
	struct calculator *c = w->data;
	char result[64];
	double v;

	if (c->line.text[0] == '\0')
		return;
	if (!work_out(c->line.text, &v)) {
		snprintf(c->before, sizeof(c->before), "That can't be worked "
		    "out");
		return;
	}
	if (isnan(v) || isinf(v)) {
		snprintf(c->before, sizeof(c->before), "%s has no result",
		    c->line.text);
		return;
	}
	snprintf(c->before, sizeof(c->before), "%s =", c->line.text);
	/* What's lost far behind the point shouldn't be seen. */
	snprintf(result, sizeof(result), "%.12g", fabs(v) < 1e-14 ? 0 : v);
	field_set(&c->line, result);
	c->line.all = false;
	c->done = true;
}

static void
press(struct window *w, const char *b)
{
	struct calculator *c = w->data;
	struct key k = { 0 };

	window_dirty(w);
	if (strcmp(b, "=") == 0) {
		equals(w);
		return;
	}
	if (strcmp(b, "Copy") == 0) {
		clipboard_set(strdup(c->line.text));
		toast("Copied %s", c->line.text);
		return;
	}
	if (strcmp(b, "C") == 0) {
		field_set(&c->line, "");
		c->before[0] = '\0';
		c->done = false;
		return;
	}
	if (strcmp(b, "Del") == 0) {
		k.ch = k.plain = 127;
		field_key(&c->line, &k);
		c->done = false;
		return;
	}
	/* After a result, a number begins something new, and + goes on. */
	if (c->done && strchr("+-*/^%", b[0]) == NULL)
		field_set(&c->line, "");
	c->done = false;
	for (; *b != '\0'; b++) {
		k.ch = k.plain = (unsigned char)*b;
		field_key(&c->line, &k);
	}
}

static void
calculator_do(struct window *w, struct surface *s, const struct mouse *m)
{
	struct calculator *c = w->data;
	int bw = (w->w - 2 * PAD - (COLS - 1) * 6) / COLS, i, k;
	int bh = (w->h - SHOWN - PAD - (ROWS - 1) * 6) / ROWS;
	const char *hit = NULL;

	c->ui.w = w;
	ui_begin(&c->ui, s, m, 0, 0, w->w);
	for (i = 0; i < ROWS; i++)
		for (k = 0; k < COLS; k++) {
			struct rect r = { PAD + k * (bw + 6), SHOWN + i *
			    (bh + 6), bw, bh };

			if (ui_button(&c->ui, r, buttons[i][k], i == ROWS -
			    1 && k == COLS - 1))
				hit = buttons[i][k];
		}
	ui_end(&c->ui);
	if (hit != NULL)
		press(w, hit);
}

static void
calculator_paint(struct window *w, struct surface *s)
{
	struct calculator *c = w->data;
	struct rect r = { PAD, PAD, w->w - 2 * PAD, SHOWN - 2 * PAD };
	int size = 28, tw = text_width(c->line.text, size, 0);
	struct rect all;

	gradient(s, (struct rect){ 0, 0, s->w, s->h }, theme.panel_top,
	    theme.panel_bottom);
	round_fill(s, r, bend(6), bend(6), theme.field, theme.field);
	round_line(s, r, bend(6), bend(6), 1, theme.line);
	while (tw > r.w - 24 && size > 13)
		tw = text_width(c->line.text, --size, 0);
	all = surface_clip(s, r);
	text(s, r.x + r.w - 12 - text_width(c->before, 13, 0), r.y + 22,
	    c->before, 13, 0, theme.soft);
	text(s, r.x + r.w - 12 - tw, r.y + 60, c->line.text, size, 0,
	    theme.ink);
	if (c->line.text[0] == '\0')
		text(s, r.x + r.w - 12 - text_width("0", 28, 0), r.y + 60, "0",
		    28, 0, theme.soft);
	s->clip = all;
	calculator_do(w, s, NULL);
}

static void
calculator_key(struct window *w, const struct key *k)
{
	struct calculator *c = w->data;
	char one[2] = { 0 };

	if (k->ch == '\r' || k->ch == '=')
		press(w, "=");
	else if (k->ch == 27)
		press(w, "C");
	else if (k->ch == 127)
		press(w, "Del");
	else if ((k->mods & MOD_CTRL) && k->plain == 'c')
		press(w, "Copy");
	else if ((k->mods & MOD_CTRL) || k->ch >= KEY_SPECIAL) {
		c->line.all = false;
		field_key(&c->line, k);
		c->done = false;
		window_dirty(w);
	} else if (k->ch > ' ' && k->ch < 127) {
		one[0] = k->ch == ',' ? '.' : (char)k->ch;
		press(w, one);
	}
}

static void
calculator_mouse(struct window *w, const struct mouse *m)
{
	calculator_do(w, NULL, m);
}

static void
calculator_closed(struct window *w)
{
	free(w->data);
}

static const struct app calculator_app = {
	.icon = ICON_CALCULATOR, .paint = calculator_paint,
	.key = calculator_key, .mouse = calculator_mouse,
	.closed = calculator_closed,
};

void
calculator_open(void)
{
	struct calculator *c = calloc(1, sizeof(*c));
	struct window *w;

	if (c == NULL)
		return;
	w = window_new(&calculator_app, c, "Calculator", 330, 340);
	if (w == NULL) {
		free(c);
		return;
	}
	w->min_w = 280;
	w->min_h = 280;
}
