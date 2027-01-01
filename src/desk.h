/* SPDX-License-Identifier: 0BSD */
#ifndef DESK_H
#define DESK_H

#include <limits.h>
#include <poll.h>
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

#include "gfx.h"
#include "settings.h"

/* Keys that don't type a character have a number past Unicode's end. */
enum {
	KEY_SPECIAL = 0x200000,
	K_UP, K_DOWN, K_LEFT, K_RIGHT, K_HOME, K_END, K_PAGEUP, K_PAGEDOWN,
	K_INSERT, K_DELETE, K_SUPER, K_MENU, K_PRINT,
	K_F1, K_F12 = K_F1 + 11,
};
enum { MOD_SHIFT = 1, MOD_CTRL = 2, MOD_ALT = 4, MOD_SUPER = 8,
	MOD_ALTGR = 16 };

struct key {
	uint32_t ch;		/* what it types, or one of the above */
	uint32_t plain;		/* the same without shift */
	unsigned mods;
	bool again;		/* it's held, and repeats */
};

enum mouse_what { MOUSE_DOWN, MOUSE_UP, MOUSE_MOVE, MOUSE_WHEEL, MOUSE_LEAVE };

struct mouse {
	enum mouse_what what;
	int x, y;		/* in the window's own area */
	int button;		/* 1 left, 2 middle, 3 right */
	float wheel;		/* steps, up is positive */
	int clicks;		/* 2 for a double click */
	bool held;		/* the left button is down */
	unsigned mods;
};

/* In the order of data/icons.png */
enum icon { ICON_NONE, ICON_TERMINAL, ICON_FOLDER, ICON_FILE, ICON_PICTURE,
	ICON_INFO, ICON_POWER, ICON_RESTART, ICON_QUIT, ICON_SETTINGS,
	ICON_EDITOR, ICON_CALCULATOR, ICON_MONITOR, ICON_PAINT, ICON_MINES,
	ICON_BRUSH, ICON_CUT, ICON_COPY, ICON_PASTE, ICON_TRASH, ICON_CAMERA,
	ICON_HOME, ICON_DOCUMENTS, ICON_DOWNLOADS, ICON_PICTURES,
	ICON_COMPUTER, ICON_SOUND, ICON_NETWORK, ICON_CLOCK, ICON_STICK,
	ICON_SCREENS, ICON_UPDATE, ICON_APP, ICON_COUNT };

struct window;

struct app {
	enum icon icon;
	void (*paint)(struct window *, struct surface *);
	void (*resized)(struct window *);
	void (*key)(struct window *, const struct key *);
	void (*mouse)(struct window *, const struct mouse *);
	/* A key that was pressed here is up again. */
	void (*released)(struct window *, const struct key *);
	void (*focus)(struct window *, bool on);
	/* For apps that know keys by their evdev number: all of them, with
	 * modifiers, instead of the two above; and they repeat them on their
	 * own. */
	void (*code)(struct window *, int code, bool down);
	/* What it shows outside of its window, such as menus: where that is,
	 * is it at a point, and to draw it. Measured from the app's area. */
	struct rect (*over)(struct window *);
	bool (*over_at)(struct window *, int x, int y);
	void (*over_draw)(struct window *, struct surface *, int x, int y);
	/* With a graphics card, draw it on the screen by itself instead of with
	 * paint: x, y is where its area goes. It's cut off outside of a
	 * rectangle that's rounded, if that's needed. */
	void (*live)(struct window *, struct surface *, int x, int y,
	    struct rect mask, float top_radius, float bottom_radius);
	/* A mouse button was pressed, but not in there. */
	void (*elsewhere)(struct window *);
	/* A file to watch, and what to do when it has something to read. */
	int (*fd)(struct window *);
	void (*readable)(struct window *);
	/* Called once window_tick's time has come. */
	void (*tick)(struct window *);
	/* Asked before closing; false keeps the window open. */
	bool (*closing)(struct window *);
	void (*closed)(struct window *);
};

/* A window or a menu on its way from one place or look to another. */
struct motion {
	struct rect from, to;
	int alpha_from, alpha_to;
	int64_t start;
	int length;			/* in ms; 0 is none */
	struct rect at;			/* where it is right now */
	int alpha;
};

struct window {
	const struct app *app;
	void *data;
	unsigned id;			/* never used for another window */
	char title[128];
	const struct surface *pic_icon;	/* instead of the app's, or NULL */
	struct rect at;			/* with the frame */
	struct rect restore;		/* where it was before maximizing */
	int w, h;			/* the app's own area */
	int min_w, min_h;
	bool fixed;			/* can't be resized */
	bool text;			/* the pointer is for selecting text */
	bool above;			/* stays over the others */
	bool bare;			/* the app draws its frame itself */
	bool full;			/* covers the bar, too */
	struct rect before;		/* where it was before that */
	int pointer;			/* an enum pointer, if not text */
	struct surface *cursor;		/* a pointer of its own, or NULL */
	int hot_x, hot_y;		/* what it points with */
	bool no_cursor;
	bool minimized, maximized, dying, dirty, frame_dirty;
	struct rect part;		/* if it's dirty: what of it */
	int64_t tick_at;		/* 0 is never */
	struct surface *pic;		/* what it looks like, frame included */
	struct surface *flat;		/* the same with what's live, or NULL */
	struct motion motion;
	unsigned used;			/* the last one used has the most */
	bool whole;			/* maximized to all of the screen */
	bool put_away;			/* minimized to show the desktop */
};

struct window *window_new(const struct app *app, void *data, const char *title,
    int w, int h);
struct window *window_find(unsigned id);
/* Any window of an app after this one, or the first. */
struct window *window_next(const struct app *app, struct window *after);
void window_close(struct window *w);	/* asks the app first */
void window_kill(struct window *w);
void window_dirty(struct window *w);	/* paint it again */
/* Only this part of it. It's painted as usual, but the rest is clipped. */
void window_dirty_part(struct window *w, struct rect r);
void window_title(struct window *w, const char *title);
bool window_focused(struct window *w);
void window_show(struct window *w);	/* bring it to the front */
void window_center(struct window *w);	/* over the one used before it */
void window_fit(struct window *w, int width, int height);	/* a new size */
void window_tick(struct window *w, int ms);
/* The app has another size than it was told, and its window follows. */
void window_sized(struct window *w, int width, int height);
void window_full(struct window *w, bool on);
/* Its frame comes or goes. What's in it keeps its size. */
void window_bare(struct window *w, bool on);
/* Move or resize it with the mouse button that's down now. */
enum { EDGE_LEFT = 1, EDGE_RIGHT = 2, EDGE_TOP = 4, EDGE_BOTTOM = 8 };
void window_drag(struct window *w, int edges);
void window_over(struct window *w);	/* what's over it has changed */
void pointer_changed(void);		/* some window's cursor */
struct window *window_full_now(void);	/* the one that hides the bar */
void window_minimize(struct window *w);
void window_toggle_max(struct window *w);
void window_menu(struct window *w);
struct rect window_area(struct window *w);	/* the app's, on the screen */
struct rect work_area(void);		/* of the main screen */
struct rect work_area_on(struct rect monitor);

/* There can be several screens next to each other. All of them show parts of one
 * big picture. */
struct rect monitor_main(void);
struct rect monitor_at(int x, int y);	/* or the nearest one */
void windows_redraw(void);		/* all of them, frames too */
/* Its app draws on the screen by itself now. */
bool window_lives(const struct window *w);
/* Its app is about to go, but the window still has to look like this. */
void window_keep(struct window *w);

/* Menus that open at the pointer. */
struct item {
	enum icon icon;
	const char *label;		/* NULL is a line */
	const char *hint;		/* its keys, or NULL */
	int cmd;
	bool off, checked;
	int bars;			/* a Wi-Fi network: 1 to 4 */
	bool locked;
};
/* Calls chosen with what was chosen, and with the id that's given here. */
void popup_open(const struct item *items, int n,
    void (*chosen)(unsigned id, int cmd), unsigned id);

/* A line of text that shows for a while. */
void toast(const char *fmt, ...);

/* The clipboard: text that was copied. */
void clipboard_set(char *text);
const char *clipboard_get(void);

/* The apps that come with the desktop. */
struct program {
	const char *name;
	enum icon icon;
	void (*open)(void);
	const char *words;		/* what else to find it by */
};
extern const struct program programs[];
extern const int nprograms;
/* The picture of an installed app, or NULL. */
const struct surface *program_icon(const char *name);
const struct surface *program_icon_for(const char *kind);

/* A terminal at a folder, or NULL for home; and a program, or NULL. */
void terminal_open(const char *folder, char *const argv[]);
void files_open(const char *path);
void files_disks(void);			/* there are others now */
void files_leave(const char *path);	/* it's going away */
/* Let a file be picked, to open or to save. */
struct pick {
	bool save;
	const char *endings;	/* like "txt md"; "" is any, NULL pictures */
	const char *name;	/* what to call it, when saving */
	/* Called once, with NULL if the user doesn't want to. */
	void (*done)(unsigned id, const char *path);
	unsigned id;
};
unsigned files_pick(const char *folder, const char *title,
    const struct pick *pick);		/* its window, or 0 */
/* Does a name end in one of these? */
bool has_ending(const char *name, const char *endings);
void files_changed(const char *folder);
void picture_open(const char *path);
void editor_open(const char *path);
void paint_open(const char *path);
void about_open(void);
void settings_open(int page);
bool settings_shows(int page);
void settings_dirty(int page);	/* something on this page is different */
void calculator_open(void);
void monitor_open(void);
void mines_open(void);
enum { PAGE_BACKGROUND, PAGE_LOOK, PAGE_WINDOWS, PAGE_BAR, PAGE_SOUND,
	PAGE_NETWORK, PAGE_INPUT, PAGE_SCREENS, PAGE_TIME, PAGE_TERMINAL, PAGE_UPDATES,
	PAGE_ACCOUNTS };

/* Dialogs. The id is passed on, so that nothing refers to a closed window. */
void ask_open(const char *question, const char *button, void (*yes)(void));
void ask_for(const char *question, const char *button,
    void (*yes)(unsigned id, const char *text), unsigned id,
    const char *text);
void prompt_open(const char *question, const char *initial,
    const char *button, void (*done)(unsigned id, const char *text),
    unsigned id);

/* Save, or not? What's passed on is "save" or "". Returns its window. */
unsigned ask_save(const char *name, void (*done)(unsigned id,
    const char *answer), unsigned id);

/* Files' folders. */
const char *home_folder(void);
const char *base_name(const char *path);
const char *short_path(const char *path);	/* with ~ for home */
void pictures_folder(char *path, size_t size);	/* made if it's missing */
bool is_picture(const char *path);
/* A name in the folder that nothing has yet. */
bool free_name(char *path, size_t size, const char *folder, const char *name);

/* The screen, the mouse and the keyboard. */
struct output {
	const char *name;
	int w, h;
	bool real;		/* not a window on another desktop */
	bool (*ready)(void);	/* for another picture */
	void (*present)(struct surface *, const struct rect *, int);
	int (*fds)(struct pollfd *, int);
	void (*dispatch)(struct pollfd *, int);
	int (*timeout)(void);	/* call dispatch after this many ms; or -1 */
	void (*close)(void);
	/* The screen may be on the graphics card. If this is set, it's shown
	 * from there, and else it's copied from there first. */
	bool far;
	uint64_t device;	/* the card that's best for that, or 0 */
	void (*card)(void);	/* a card can be used now, or not any more */
	void (*arrange)(void);	/* set the screens up as the settings say */
	bool (*look)(void);	/* was a screen plugged in, or out? */
	int interval;		/* the least time between pictures, in ms */
	bool check;		/* that nothing was left out, for tests */
	struct surface *before;	/* what the screen showed, to begin with, or
				 * NULL if that has nothing to do with this */
};

/* The screens that are in use, with the main one first. Without any, there's one
 * with all of the picture. */
enum { MONITORS = 8 };
extern struct rect monitors[MONITORS];
extern int nmonitors;

extern struct output output;
bool output_console(void);
bool output_wayland(int w, int h);
bool output_test(const char *script, int w, int h);

/* What an output reports. Buttons and keys have their evdev numbers. */
void input_move(float dx, float dy);
void input_at(float x, float y);
void input_where(float *x, float *y);
void input_button(int code, bool down);
void input_wheel(float steps);
void input_key(int code, bool down);
unsigned input_mods(bool *caps);
void keys_switch(void);		/* to the other keyboard layout */
void input_lost(void);		/* no keys and buttons are held any more */
void output_resized(int w, int h);	/* or the monitors have changed */
void output_redraw(void);
const char *card_name(void);	/* the graphics card that draws, or NULL */
const struct surface *output_picture(void);
void screenshot(void);
void desk_settings(void);	/* they have changed */
/* Close everything, and then do this; or don't, if something's unsaved. */
void desk_leave(void (*then)(void));
void desk_quit(void);
void desk_end(void);		/* without asking about unsaved work */

/* Nothing can be done until someone logs in, or the user is back. */
void desk_login(void (*open)(const char *name));
void desk_lock(void);

void desk_run(void);
void run(char *const argv[]);

extern struct surface *logo;
int64_t now_ms(void);
void die(const char *fmt, ...);

#endif
