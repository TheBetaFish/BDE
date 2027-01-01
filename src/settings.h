/* SPDX-License-Identifier: 0BSD */
/* What can be changed, and the colors that follow from it. */
#ifndef SETTINGS_H
#define SETTINGS_H

#include <limits.h>
#include <stdbool.h>
#include <stdint.h>

enum { WALL_PLANET, WALL_SUNRISE, WALL_AURORA, WALL_HILLS, WALL_WAVES,
	WALL_STEEL, WALL_SOFT, WALL_COLOR, WALL_PICTURE, WALL_COUNT };
enum { FIT_FILL, FIT_WHOLE, FIT_CENTER, FIT_TILE };
enum { BAR_STEEL, BAR_GLASS, BAR_PLAIN };
enum { SHAPE_SQUARE, SHAPE_ROUND, SHAPE_ROUNDER };
enum { ACCENTS = 8, WALL_COLORS = 12 };

struct settings {
	int wallpaper, fit, wall_color, live;
	int accent, dark, motion, shape, shadows, buttons_left;
	int bar_top, bar_size, bar_look, bar_center, bar_names, pins;
	int clock_24, clock_seconds, clock_date;
	int mouse_speed, scroll_speed, natural, left_handed;
	char screens[1024];		/* how they are set up: see kms.h */
	int disks_open;			/* USB sticks, by themselves */
	int repeat_delay, repeat_rate;
	int term_size, term_colors, term_cursor;
	int gpu;			/* let the graphics card draw */
	int files_grid, files_hidden, files_sort, files_reverse;
	char picture[PATH_MAX];
	char keyboard[16], keyboard2[16];	/* ids of layouts, or "" */
	char apps[512];		/* kept in the bar, with ; after each */
};
extern struct settings settings;

struct theme {
	bool dark;
	uint32_t mark;			/* signs in that color, on steel */
	uint32_t accent, accent_top, accent_bottom, accent_edge;
	uint32_t paper, paper_other, ink, soft, line, hover, field;
	uint32_t steel;			/* what windows are made of */
	uint32_t rim, lip, groove;	/* of what's set into it */
	uint32_t trough;		/* what something slides in */
	uint32_t pane_top, pane_bottom, pane_ink, pane_soft;
	uint32_t button_top, button_bottom, button_over, button_edge;
	uint32_t title_top, title_ink, dim_top, dim_ink, shine;
	uint32_t frame, frame_dim;
	uint32_t bar_top, bar_bottom;
};
extern struct theme theme;

extern const uint32_t accents[ACCENTS];
extern const char *const accent_names[ACCENTS];
extern const uint32_t wall_colors[WALL_COLORS];

void settings_load(void);
void settings_save(void);
void settings_reset(void);
void theme_update(void);

#endif
