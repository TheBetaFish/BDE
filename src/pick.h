/* SPDX-License-Identifier: 0BSD */
/* One thing out of a long list, with a line to search it */
#ifndef PICK_H
#define PICK_H

#include "look.h"

enum { PICK_ROW = 28 };

struct picker {
	/* What's in the list. "more" is something else to say about it, or "". */
	const char *(*row)(int i, const char **more);
	int n;
	const char *hint;		/* in the empty line */
	int chosen;			/* -1 is none */
	int *found, nfound;		/* what has the searched words in it */
	struct field find;
	struct scroll scroll;
	int hover;
	bool started;
};

void picker_begin(struct picker *p, const char *(*row)(int, const char **),
    int n, int chosen, const char *hint);
void picker_end(struct picker *p);
void picker_draw(struct picker *p, struct surface *s, struct rect r);
/* True if something was chosen by clicking it. w may be NULL. */
bool picker_mouse(struct picker *p, struct window *w, struct rect r,
    const struct mouse *m);
bool picker_key(struct picker *p, struct rect r, const struct key *k);

/* The same in a window. done() gets what was chosen. */
void pick_open(const char *title, const char *(*row)(int, const char **),
    int n, int chosen, const char *hint, void (*done)(int chosen));

/* Lists that both the settings and the login screen have */
const char *keyboard_row(int i, const char **more);
const char *zone_row(int i, const char **more);

#endif
