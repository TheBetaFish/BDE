/* SPDX-License-Identifier: 0BSD */
#ifndef PROGRAMS_H
#define PROGRAMS_H

#include "desk.h"

void programs_start(const char *self);	/* what main was started as */
void programs_load(void);		/* look which ones there are now */
int programs_installed(const struct program **found, int room);
/* The desktop's own, too. The file is NULL, or what it should open. */
void program_run(const struct program *p, const char *file);
/* Those that open files like this one. */
int programs_for(const char *file, const struct program **found, int room);
/* Is it kept in the bar? */
bool program_pinned(const struct program *p);
void program_pin(const struct program *p);	/* or not any more */
int programs_pinned(const struct program **found, int room);

#endif
