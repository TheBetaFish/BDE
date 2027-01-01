/* SPDX-License-Identifier: 0BSD */
/* Programs that speak the Wayland protocol have windows here, too. */
#ifndef SERVE_H
#define SERVE_H

#include <poll.h>
#include <stdbool.h>

enum { SERVE_PEERS = 48, SERVE_PIPES = 48, SERVE_FDS = SERVE_PEERS +
	SERVE_PEERS + SERVE_PIPES + 1 };

void serve_start(void);
void serve_stop(void);
int serve_fds(struct pollfd *fds);		/* room for SERVE_FDS */
void serve_dispatch(const struct pollfd *fds, int n);
bool serve_waiting(void);	/* somebody wants to know about a picture */
void serve_shown(void);		/* a picture is on the screen */
void serve_clipboard(void);	/* another text was copied */
void serve_keymap(void);	/* keys type something else now */
void mods_changed(void);	/* or only the layout */
void serve_resized(void);	/* the screen has another size */
bool serve_ask_all(void);	/* to close; true if any has a window */

/* The graphics card can be used now, or not any more. */
void serve_card(void);
bool serve_needs_card(void);	/* a program's picture is only there */

#endif
