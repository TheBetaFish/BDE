/* SPDX-License-Identifier: 0BSD */
/* Windows on the bryairBSD desktop, for apps in C and C++.
 *
 *	struct bde *b = bde_connect("Hello");
 *	struct bde_window *w = bde_open(b, "Hello", 320, 200, 0);
 *	struct bde_event e;
 *
 *	while (bde_next(b, &e, -1)) {
 *		if (e.type == BDE_DRAW) {
 *			bde_fill(e.image, 0, 0, 320, 200, 0xffffffff);
 *			bde_text(e.image, 20, 40, "Hello!", 20, 0, 0xff000000);
 *		} else if (e.type == BDE_CLOSE)
 *			bde_close(e.window);
 *	}
 *
 * Colors are 0xAARRGGBB. Positions are in pixels from the top left. Text is
 * UTF-8. Only one thread may use a connection. */
#ifndef BDE_H
#define BDE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

struct bde;			/* the connection */
struct bde_window;

/* Pixels, one after the other in rows. The next row begins stride pixels
 * further on. */
struct bde_image {
	uint32_t *px;
	int w, h, stride;
};

enum bde_type {
	BDE_NOTHING,		/* the time was over */
	BDE_DRAW,		/* draw the window, on image */
	BDE_CLOSE,		/* the user wants to close it: up to you */
	BDE_KEY, BDE_KEY_UP,
	BDE_MOUSE_DOWN, BDE_MOUSE_UP, BDE_MOUSE_MOVE, BDE_WHEEL,
	BDE_MOUSE_LEAVE,
	BDE_FOCUS, BDE_FOCUS_LOST,	/* no key is held any more, then */
	BDE_CHOSEN,		/* from a menu: command says what */
	BDE_PASTED,		/* text is what bde_paste asked for */
	BDE_LOOK,		/* the colors are others; it's drawn anyway */
	BDE_PICKED,		/* text is the file's path, or NULL for none */
};

struct bde_event {
	enum bde_type type;
	struct bde_window *window;	/* NULL if it's about none */
	struct bde_image *image;	/* for BDE_DRAW */
	bool fresh;		/* nothing has been drawn on it yet */
	uint32_t key;		/* the character that it types, or BDE_UP... */
	uint32_t plain;		/* the same without shift */
	bool repeats;		/* it's held down */
	unsigned mods;		/* BDE_SHIFT and so on */
	int x, y;		/* where the mouse is, in the window */
	int button;		/* 1 left, 2 middle, 3 right */
	int clicks;		/* 2 for a double click */
	bool held;		/* the left button is down */
	float wheel;		/* steps, up is positive */
	int command;
	const char *text;	/* until the next bde_next */
};

enum { BDE_SHIFT = 1, BDE_CTRL = 2, BDE_ALT = 4, BDE_SUPER = 8 };
/* Enter is '\r', Tab '\t', Escape 27 and Backspace 127. */
enum {
	BDE_UP = 0x200001, BDE_DOWN, BDE_LEFT, BDE_RIGHT, BDE_HOME, BDE_END,
	BDE_PAGE_UP, BDE_PAGE_DOWN, BDE_INSERT, BDE_DELETE,
	BDE_MENU_KEY = 0x20000c,
	BDE_F1 = 0x20000e,	/* BDE_F1 + 11 is F12 */
};

/* NULL if there's no desktop, and errno says why. The name is shown to the
 * user. When it's the name in an .app file, windows get that icon. */
struct bde *bde_connect(const char *name);
/* Closes the windows, too. */
void bde_disconnect(struct bde *b);

/* Wait for something to happen, for at most this many milliseconds; -1 is
 * forever. False once the last window is closed or the desktop has ended. */
bool bde_next(struct bde *b, struct bde_event *e, int ms);
/* To wait for other things as well: when it can be read, call bde_next with 0
 * until it gives BDE_NOTHING. Do that before you wait, too. */
int bde_fd(struct bde *b);
/* A clock in milliseconds, to measure how long things take. */
int64_t bde_ms(void);

/* The size is that of your part, without the frame, and may turn out smaller.
 * BDE_FIXED keeps the user from changing it. */
enum { BDE_FIXED = 1 };
struct bde_window *bde_open(struct bde *b, const char *title, int w, int h,
    unsigned flags);
void bde_close(struct bde_window *w);
struct bde *bde_of(struct bde_window *w);	/* its connection */
void bde_title(struct bde_window *w, const char *title);
void bde_least(struct bde_window *w, int width, int height);
int bde_width(struct bde_window *w);
int bde_height(struct bde_window *w);
/* Something of yours to go with a window. */
void bde_set(struct bde_window *w, void *data);
void *bde_get(struct bde_window *w);

/* You draw when BDE_DRAW comes, and it's shown at the next bde_next. It comes
 * by itself when the window opens and when its size changes. This asks for
 * another, for whenever the screen is ready: for an animation, call it each
 * time you draw. What was drawn before is still in the image, unless the
 * event says that it's fresh. */
void bde_redraw(struct bde_window *w);
/* While you draw: only this part is different. Saves work, but isn't needed. */
void bde_only(struct bde_window *w, int x, int y, int width, int height);

enum { BDE_ARROW, BDE_TEXT_POINTER };
void bde_pointer(struct bde_window *w, int pointer);

/* A menu at the mouse. A label of NULL is a line. */
struct bde_item {
	const char *label, *hint;	/* the hint is its key, or NULL */
	int command;
	bool off, checked;
};
void bde_menu(struct bde_window *w, const struct bde_item *items, int n);

/* A line of text that shows for a moment. */
void bde_notice(struct bde *b, const char *text);

/* The clipboard. Both only work for the window that's in use. */
void bde_copy(struct bde_window *w, const char *text);
void bde_paste(struct bde_window *w);	/* BDE_PASTED has the answer */

/* Let the user pick a file; BDE_PICKED has the answer. The endings are like
 * "txt md", or "" for any file. The name is what's suggested, with a path or
 * without. If there is such a file, the user is asked before BDE_PICKED. */
void bde_pick_open(struct bde_window *w, const char *endings);
void bde_pick_save(struct bde_window *w, const char *name,
    const char *endings);

/* The colors and shapes that the user picked. */
struct bde_look {
	uint32_t dark;		/* 1 if it's dark on the whole */
	uint32_t accent;	/* what's selected */
	uint32_t paper, paper_other;	/* behind text; and every other row */
	uint32_t ink, soft;	/* text, and text that matters less */
	uint32_t line, hover, field;
	uint32_t panel_top, panel_bottom;	/* behind buttons */
	uint32_t button_top, button_bottom, button_edge;
	uint32_t round;		/* the radius of a button, at most */
};
const struct bde_look *bde_look(struct bde *b);

/* Drawing. Use it, or anything else that can write pixels. */
enum { BDE_BOLD = 1, BDE_MONO = 2 };
void bde_fill(struct bde_image *s, int x, int y, int w, int h, uint32_t color);
void bde_shade(struct bde_image *s, int x, int y, int w, int h, uint32_t top,
    uint32_t bottom);
void bde_round(struct bde_image *s, int x, int y, int w, int h, float radius,
    uint32_t top, uint32_t bottom);
void bde_outline(struct bde_image *s, int x, int y, int w, int h, float radius,
    float width, uint32_t color);
void bde_line(struct bde_image *s, float x0, float y0, float x1, float y1,
    float width, uint32_t color);
/* The y is the line that letters stand on. Returns where the text ends. */
int bde_text(struct bde_image *s, int x, int y, const char *text, int size,
    int style, uint32_t color);
int bde_text_width(const char *text, int size, int style);
/* What the desktop's own windows are made of: a plate of steel; the rim of
 * something that's set into it, drawn after what's inside; and dark glass, for
 * numbers and the like that change by themselves, with its color of text. */
void bde_plate(struct bde_image *s, const struct bde_look *look, int x, int y,
    int w, int h);
void bde_well(struct bde_image *s, const struct bde_look *look, int x, int y,
    int w, int h);
void bde_glass(struct bde_image *s, const struct bde_look *look, int x, int y,
    int w, int h);
uint32_t bde_glass_ink(const struct bde_look *look);
void bde_button(struct bde_image *s, const struct bde_look *look, int x, int y,
    int w, int h, const char *label, bool hover, bool main);

/* ---- Buttons, fields and lists ----
 *
 *	struct bde_ui *u = bde_ui_new(w);
 *
 *	while (bde_next(b, &e, -1)) {
 *		if (bde_ui_begin(u, &e)) {
 *			bde_ui_field(u, 10, 10, 200, name, sizeof(name), "Name");
 *			if (bde_ui_button(u, 220, 10, 80, "Say Hello"))
 *				bde_notice(b, name);
 *			bde_ui_end(u);
 *		}
 *		...
 *
 * The same calls draw a thing and tell what was done with it. They're made for
 * each event that matters, in the same order. Between begin and end, draw only
 * on bde_ui_image: it's NULL, which draws nothing, when an event is handled.
 * What a call changes, or shows a value of, is told apart by its address, so
 * that has to stay the same. The background is drawn by bde_ui_begin. */
struct bde_ui;
struct bde_ui *bde_ui_new(struct bde_window *w);
void bde_ui_free(struct bde_ui *u);
bool bde_ui_begin(struct bde_ui *u, const struct bde_event *e);
void bde_ui_end(struct bde_ui *u);
struct bde_image *bde_ui_image(struct bde_ui *u);

/* Fields and lists can say several of these at once. */
enum { BDE_UI_CHANGED = 1, BDE_UI_ENTER = 2, BDE_UI_MARKED = 4 };
enum { BDE_UI_HIGH = 28, BDE_UI_ROW = 24 };	/* of a button, and a row */

void bde_ui_label(struct bde_ui *u, int x, int y, int w, const char *text,
    int size, int style, uint32_t color);	/* cut off at the end if long */
bool bde_ui_button(struct bde_ui *u, int x, int y, int w, const char *label);
bool bde_ui_main(struct bde_ui *u, int x, int y, int w, const char *label);
bool bde_ui_check(struct bde_ui *u, int x, int y, const char *label,
    bool *on);
bool bde_ui_slider(struct bde_ui *u, int x, int y, int w, float *at);	/* 0-1 */
/* Changed; or Enter was pressed. The hint shows while it's empty. */
int bde_ui_field(struct bde_ui *u, int x, int y, int w, char *text,
    size_t room, const char *hint);
/* Changed means another one is selected; Enter also stands for a double click;
 * and marked for a click on the box of the one that's selected. */
struct bde_row {
	const char *text, *more;	/* more is at the right, or NULL */
	int box;			/* 0 none, 1 empty, 2 checked */
};
int bde_ui_list(struct bde_ui *u, int x, int y, int w, int h,
    const struct bde_row *rows, int n, int *selected);

#ifdef __cplusplus
}
#endif
#endif
