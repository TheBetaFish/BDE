/* SPDX-License-Identifier: 0BSD */
#ifndef WALL_H
#define WALL_H

#include "desk.h"
#include "space.h"

extern const char *const wall_names[WALL_COUNT];

/* Draw one of the backgrounds. This doesn't touch anything else, so that it
 * can be done in a thread. NULL if it's a picture that can't be read. */
struct surface *wall_draw(const struct settings *with, int w, int h);

/* Do it on the side. The file can be read once the result is there. */
int wall_start(int w, int h);
bool wall_busy(void);
/* With what moves it, or NULL if it stands still */
struct surface *wall_take(bool *failed, struct space **space);
/* Is it one that moves? */
bool wall_moves(const struct settings *with);

#endif
