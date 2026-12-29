/* SPDX-License-Identifier: 0BSD */
#ifndef PROGRAMS_H
#define PROGRAMS_H

#include "desk.h"

void programs_start(const char *self);	/* what main was started as */
void programs_load(void);		/* look which ones there are now */
int programs_installed(const struct program **found, int room);
void program_run(const struct program *p);	/* the desktop's own, too */

#endif
