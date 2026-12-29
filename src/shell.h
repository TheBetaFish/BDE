/* SPDX-License-Identifier: 0BSD */
/* What the window manager (desk.c) and everything around the windows, such as
 * the bar and the menus (shell.c), know of each other. */
#ifndef SHELL_H
#define SHELL_H

#include "look.h"

enum { TITLE = 30, BORDER = 1, SHADOW = 48, MAXWINDOWS = 64 };

/* From desk.c */
extern struct surface *screen;
extern struct surface *wallpaper;
extern struct window *tasks[MAXWINDOWS];	/* in the bar's order */
extern int nwindows;
void damage(struct rect r);
void damage_changes(struct surface *pic, struct rect part, int x, int y);
struct rect grown(struct rect r, int by);
void window_minimize(struct window *w);
void window_toggle_max(struct window *w);
void window_half(struct window *w, bool right);
void show_desktop(void);
int last_used(struct window **list);		/* the last one first */
/* How long something takes, for the user's idea of fast. */
int motion_time(int usual);
void motion_begin(struct motion *m, struct rect from, struct rect to,
    int alpha_from, int alpha_to, int ms);
bool motion_step(struct motion *m, int64_t now);	/* false at the end */
void window_menu(struct window *w);
void box_shadow(struct surface *s, struct rect r, int size, int alpha);

/* From shell.c */
void shell_start(void);
void shell_resized(void);
struct rect bar_rect(void);
struct rect work_area(void);
struct rect task_place(struct window *w);
void bar_changed(void);
void bar_wallpaper(void);		/* there's another one behind it */
bool shell_needs_paint(void);
void shell_paint(void);
void shell_draw(struct surface *s);
bool shell_step(int64_t now);		/* true while something moves */
int shell_timeout(int64_t now);
bool shell_point(int x, int y);		/* true if the pointer is over it */
bool shell_press(int button);
bool shell_release(int button);
bool shell_wheel(float steps);
bool shell_key(const struct key *k);
bool shell_open(void);			/* a menu gets the keys */
void shell_close(void);
void shell_forget(void);		/* a window is gone */
void menu_toggle(void);
void switcher_step(bool back);
void switcher_done(void);
void desktop_menu(void);

#endif
