/* SPDX-License-Identifier: 0BSD */
/* Programs of their own that have windows here, through the protocol that
 * PROTOCOL.md describes. */
#ifndef CLIENTS_H
#define CLIENTS_H

#include <poll.h>
#include <stdbool.h>

enum { MAXCLIENTS = 32 };

void clients_start(void);
void clients_stop(void);
const char *clients_folder(void);	/* for sockets; "" if there is none */
int clients_fds(struct pollfd *fds);		/* room for MAXCLIENTS + 1 */
void clients_dispatch(const struct pollfd *fds, int n);
void clients_look(void);			/* the colors have changed */
bool clients_ask_all(void);	/* to close; true if any has a window */

#endif
