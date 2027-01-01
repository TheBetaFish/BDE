/* SPDX-License-Identifier: 0BSD */
/*
 * The screens that are plugged in, and how they're set up: which are in use, with
 * how many pixels, and in which order they stand from left to right. An output
 * that can change that says what there is, and this finds out what to do with it
 * from the settings. Those remember each screen by its plug and its name.
 */
#ifndef SCREENS_H
#define SCREENS_H

#include <stdbool.h>

#include "desk.h"

enum { SCREEN_MODES = 96 };

struct screen_mode {
	int w, h, hz;
};

struct screen_info {
	char key[64];			/* HDMI 1, DELL U2720Q */
	char name[64];			/* what it's called for people */
	struct screen_mode modes[SCREEN_MODES];
	int nmodes, usual;
	int mode;			/* that's in use */
	bool on, main;
	struct rect at;
	int which;			/* for the output's own use */
};

extern struct screen_info screens[MONITORS];	/* from left to right */
extern int nscreens;

/* Sets them up as the settings say, or as usual. Gives the size of the whole
 * picture, and sets the monitors. */
void screens_choose(int *w, int *h);
/* Only where they are, after something about them has changed */
void screens_place(int *w, int *h);
/* Writes what's in "screens" into the settings, which then can be applied */
void screens_keep(void);
void screens_apply(void);

/* The same, but it's undone if nobody says soon that the picture is good. */
void screens_try(void);
int screens_trying(void);		/* seconds that are left, or 0 */
void screens_good(bool yes);
bool screens_step(int64_t now);		/* true if the seconds have changed */

/* Without a driver for the graphics card, the loader decides how many pixels
 * there are. These are the sizes that it found. */
int boot_sizes(struct screen_mode *m, int room);

#endif
