/* SPDX-License-Identifier: 0BSD */
/* The driver for the graphics card: whether there is one, and getting it. What
 * that takes is up to /usr/libexec/bryair/graphics, which root runs. */
#ifndef DRIVER_H
#define DRIVER_H

#include <stdbool.h>
#include <stdint.h>

enum driver {
	DRIVER_NONE,		/* no card that one is known for */
	DRIVER_MISSING,
	DRIVER_RESTART,		/* it's there from the next start on */
	DRIVER_FAILED,		/* it's there, but the card isn't */
	DRIVER_WORKS
};

struct driver_state {
	enum driver state;
	bool getting;
	int got;		/* 1 if that worked, -1 if not, or else 0 */
	char name[96];		/* of the card */
};

/* Root's side. It's quick, as what takes long goes on by itself. */
void driver_serve(bool get, struct driver_state *s);
/* Someone logged in and is still there, so the screen shows something. Until this, a new driver is
 * only being tried. */
void driver_worked(void);

/* The desktop's side */
extern struct driver_state driver;
void driver_pretend(const char *path);	/* for tests: a file to read this from */
void driver_watch(void);		/* someone is looking at this */
bool driver_step(int64_t now);		/* true if something has changed */
void driver_get(void);

#endif
