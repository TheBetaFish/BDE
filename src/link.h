/* SPDX-License-Identifier: 0BSD */
/* A socket to another program: what's to be sent waits here until it reads. */
#ifndef LINK_H
#define LINK_H

#include <sys/types.h>

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { LINK_FDS = 64, LINK_MOST = 32 << 20 };

struct link {
	int fd;
	bool broken;		/* nothing more can be sent, so drop it */
	uint8_t *out;		/* what's still to be sent */
	size_t nout, room, sent;
	struct {
		size_t at;	/* goes along with this byte */
		int fd;
	} fds[LINK_FDS];
	int nfds;
};

/* Is there room for so much more? If not, it doesn't read, and is broken. */
bool link_room(struct link *l, size_t more);
/* This file goes with the next byte that's added. Closes it afterwards. */
bool link_file(struct link *l, int fd);
void link_flush(struct link *l);
void link_close(struct link *l);
/* The program at the other end; 0 if that's not known */
pid_t link_peer(const struct link *l);
/* A socket that programs connect to; -1 and errno if that fails. */
int link_listen(const char *path);

#endif
