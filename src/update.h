/* SPDX-License-Identifier: 0BSD */
/* A newer version of the system: if there is one, and getting it. All of that is
 * done by bryairBSD's update(8), which root runs. */
#ifndef UPDATE_H
#define UPDATE_H

#include <stdbool.h>
#include <stdint.h>

enum update {
	UPDATE_NONE,		/* there's no such thing here */
	UPDATE_IDLE,		/* nobody has looked since the start */
	UPDATE_LOOKING, UPDATE_NEWEST, UPDATE_FOUND, UPDATE_GETTING,
	UPDATE_READY,		/* the next start does it */
	UPDATE_BACK,		/* the next start goes back */
	UPDATE_FAILED
};

struct update_state {
	enum update state;
	char why[160];		/* it failed */
	int64_t size, done;	/* in bytes */
	int64_t here, there;	/* when these versions were built */
	bool automatic, before;	/* "before": it's possible to go back */
	bool undone;		/* the last one didn't work */
};

/* Root's side: one of update(8)'s words. false if that isn't possible now. */
bool update_serve(const char *word);
void update_worked(void);	/* someone could log in after an update */

/* The desktop's side */
extern struct update_state update;
void update_pretend(const char *folder);	/* for tests */
bool update_step(int64_t now);	/* true if something has changed */
bool update_wait(void);		/* something is expected to change soon */
bool update_do(const char *word);	/* "check", "get", "undo", "yes", "no" */

#endif
