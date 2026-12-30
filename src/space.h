/* SPDX-License-Identifier: 0BSD */
#ifndef SPACE_H
#define SPACE_H

#include "gfx.h"

/* The planet, for a screen of this size. Making it takes a moment, and touches
 * nothing else, so that it can be done in a thread. */
struct space;
extern bool space_here;		/* for tests: draw it here as well */
struct space *space_new(int w, int h, bool sunrise);
void space_free(struct space *s);
/* From now on the graphics card draws it, or the processor if there's none. */
void space_far(struct space *s);
/* Draw how it looks after so many milliseconds. The first time that's all of
 * it, and then only what moves and isn't hidden. "to" has to be the same each
 * time. What was drawn is added to changed. Returns in how many milliseconds
 * the next one should come. */
int space_draw(struct space *s, struct surface *to, int64_t ms,
    bool (*hidden)(struct rect), struct region *changed);

#endif
