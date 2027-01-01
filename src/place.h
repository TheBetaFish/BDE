/* SPDX-License-Identifier: 0BSD */
/*
 * Where the computer is: its time zone, and the keyboard that its login screen
 * and its text console have. Both are for everyone who uses it, so root changes
 * them (see session.h). Each user also has a keyboard of their own in the settings.
 */
#ifndef PLACE_H
#define PLACE_H

#include <stdbool.h>

enum { ZONE_NAME = 48, KEYBOARD_NAME = 16 };

struct zone {
	char id[ZONE_NAME];		/* America/New_York */
	char name[ZONE_NAME];		/* New York */
	char more[112];			/* United States, Eastern */
};

enum place_what { PLACE_LOOK, PLACE_ZONE, PLACE_KEYBOARD, PLACE_CLOCK,
	PLACE_SCREEN };

struct place_ask {
	enum place_what what;
	char value[ZONE_NAME];
};

struct place_state {
	char zone[ZONE_NAME];		/* "" is UTC */
	char keyboard[KEYBOARD_NAME];	/* a layout's id */
	char screen[16];		/* 1920x1080 at the next start, or "" */
	bool local;		/* the computer's own clock isn't in UTC */
	bool manages;		/* this user may change it */
};

/* Root's side */
void place_serve(const struct place_ask *a, bool may, struct place_state *s);

/* The desktop's side */
extern struct place_state place;
void place_pretend(const char *folder);		/* for tests */
/* Reads it, and takes the keyboard for the user if there's no other choice yet */
void place_start(void);
bool place_known(void);		/* false in a window on another desktop */
bool place_set(enum place_what what, const char *value);

int zones_count(void);
const struct zone *zone_at(int i);
int zone_find(const char *id);			/* or -1 */

#endif
