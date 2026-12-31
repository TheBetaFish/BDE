/* SPDX-License-Identifier: 0BSD */
/*
 * Putting bryairBSD on this computer, from the USB stick. It takes the place of the
 * login screen there. The work itself is done by another program, bryair-install,
 * which says on its output how far it is.
 */
#ifndef INSTALL_H
#define INSTALL_H

#include "desk.h"

enum { INSTALL_STAY, INSTALL_TRY };

/* Is this the USB stick? */
bool install_here(void);
void install_pretend(const char *program);	/* for tests */
void install_begin(void);
const char *install_title(void);
/* Draw it, or handle the mouse. *end is how far down it goes. */
int install_do(struct surface *s, const struct mouse *m, int x, int y, int w,
    int *end);
int install_key(const struct key *k);
int install_width(void);	/* what it needs */
/* Has it gone on? Then it has to be drawn again. */
bool install_step(void);
/* It's at work, and shouldn't be disturbed. */
bool install_busy(void);
/* It wants to be asked often. */
bool install_waits(void);

#endif
