/* SPDX-License-Identifier: 0BSD */
/* What things look like, and the parts that windows are made of. */
#ifndef LOOK_H
#define LOOK_H

#include "desk.h"

enum pointer { POINTER_ARROW, POINTER_TEXT, POINTER_WIDTH, POINTER_HEIGHT,
	POINTER_FALLING, POINTER_RISING, POINTER_COUNT };
enum { POINTER_SIZE = 40, POINTER_HOT = 12 };

struct surface *pointer_new(enum pointer kind);
bool icons_start(const uint8_t *png, unsigned long size);
void icon_draw(struct surface *s, enum icon icon, int x, int y, int size);
/* A window's icon: its picture if it has one. */
void window_icon(struct surface *s, const struct window *w, int x, int y,
    int size);
void picture_icon(struct surface *s, const struct surface *pic,
    const char *name, int x, int y, int size);
/* Windows are plates of brushed steel. What's read is set into them, what's
 * pressed sticks out of them, and what changes by itself is behind glass. */
enum { UI_HOT = 1, UI_DOWN = 2, UI_CLICK = 4 };
enum button { BUTTON_PLAIN, BUTTON_MAIN, BUTTON_DARK };
void button_draw(struct surface *s, struct rect r, const char *label,
    int state, enum button kind);	/* state: UI_HOT, UI_DOWN */
void raised_draw(struct surface *s, struct rect r, float round, int state,
    enum button kind);
void plate_draw(struct surface *s, struct rect r);
/* The rim around a list or a text, after what's in it */
void well_draw(struct surface *s, struct rect r);
void pane_draw(struct surface *s, struct rect r);
/* A line cut into the steel */
void groove_draw(struct surface *s, int x, int y, int w);
/* Letters on steel */
/* Text in as many lines as it needs. Gives back how high that is. */
int text_lines(struct surface *s, int x, int y, int w, const char *str, int size,
    uint32_t color);
int steel_text(struct surface *s, int x, int y, const char *str, int size,
    int style, uint32_t color);
/* What's above the columns of a list */
void header_draw(struct surface *s, struct rect r);
/* What's selected, in the color the user picked. */
void accent_fill(struct surface *s, struct rect r, bool hover);
int corner(void);
int corner_low(void);
/* How round something small is, that could be this round */
float bend(float most);
float small_corner(struct rect r, float most);
/* A small thing to click: a ball of glass, or a tile when all is square */
void glass_draw(struct surface *s, float cx, float cy, float radius,
    uint32_t dark, uint32_t light);

/* A line of text that's being typed. */
struct field {
	char text[1024];
	int at;			/* where the cursor is, in bytes */
	bool all;		/* all of it is selected */
	bool hidden;		/* it's a password */
};
void field_set(struct field *f, const char *text);
bool field_key(struct field *f, const struct key *k);	/* true if changed */
void field_click(struct field *f, struct rect r, int x);
void field_draw(struct surface *s, struct rect r, const struct field *f,
    const char *hint, bool active);

/* Something longer than its window. */
struct scroll {
	float at, to;
	int all, view;
	bool dragging;
	int grip;
};
void scroll_size(struct scroll *c, int all, int view);
void scroll_by(struct window *w, struct scroll *c, float by);
void scroll_show(struct window *w, struct scroll *c, int from, int to);
void scroll_step(struct window *w, struct scroll *c);	/* from the tick */
struct rect scroll_thumb(const struct scroll *c, struct rect track);
void scroll_draw(struct surface *s, const struct scroll *c,
    struct rect track);
/* True if the bar took the event. */
bool scroll_mouse(struct window *w, struct scroll *c, struct rect track,
    const struct mouse *m);

/* Controls. The same function lays them out, draws them when s is set, and
 * handles the mouse when m is set. */
struct ui {
	struct window *w;
	struct surface *s;
	const struct mouse *m;
	int hot, active;	/* kept between calls */
	int next, was_hot, was_active;
	int x, y, width;
	int off;		/* how far the page is scrolled */
};
void ui_begin(struct ui *u, struct surface *s, const struct mouse *m, int x,
    int y, int width);
void ui_end(struct ui *u);
/* Something that can be clicked. */
int ui_touch(struct ui *u, struct rect r);
void ui_heading(struct ui *u, const char *title);
void ui_label(struct ui *u, const char *label, int h);
bool ui_switch(struct ui *u, const char *label, int *value);
bool ui_choice(struct ui *u, const char *label, const char *const *options,
    int n, int *value);
bool ui_slider(struct ui *u, const char *label, int least, int most,
    int step, const char *unit, int *value);
bool ui_button(struct ui *u, struct rect r, const char *label,
    int kind);			/* an enum button */

#endif
