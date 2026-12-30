/* SPDX-License-Identifier: 0BSD */
#include <sys/socket.h>
#include <sys/un.h>

#ifdef __FreeBSD__
#include <sys/ucred.h>
#endif

#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "link.h"

bool
link_room(struct link *l, size_t more)
{
	size_t room = l->room;
	uint8_t *p;

	if (l->broken)
		return false;
	if (l->nout + more <= room)
		return true;
	if (l->nout + more > LINK_MOST) {
		l->broken = true;	/* it doesn't read */
		return false;
	}
	while (room < l->nout + more)
		room = room > 0 ? room * 2 : 4096;
	p = realloc(l->out, room);
	if (p == NULL) {
		l->broken = true;
		return false;
	}
	l->out = p;
	l->room = room;
	return true;
}

bool
link_file(struct link *l, int fd)
{
	if (l->broken || l->nfds == LINK_FDS) {
		l->broken = true;	/* it hasn't read for long */
		return false;
	}
	l->fds[l->nfds].at = l->nout;
	l->fds[l->nfds++].fd = fd;
	return true;
}

void
link_flush(struct link *l)
{
	while (!l->broken && l->sent < l->nout) {
		union {
			struct cmsghdr head;
			char room[CMSG_SPACE(sizeof(int))];
		} control = { 0 };
		size_t end = l->nout;
		struct iovec part;
		struct msghdr m = { .msg_iov = &part, .msg_iovlen = 1 };
		ssize_t n;
		bool with = l->nfds > 0 && l->fds[0].at == l->sent;

		/* Stop before the next message that something goes with. */
		if (l->nfds > (with ? 1 : 0))
			end = l->fds[with ? 1 : 0].at;
		part.iov_base = l->out + l->sent;
		part.iov_len = end - l->sent;
		if (with) {
			struct cmsghdr *h = &control.head;

			m.msg_control = control.room;
			m.msg_controllen = CMSG_SPACE(sizeof(int));
			h->cmsg_level = SOL_SOCKET;
			h->cmsg_type = SCM_RIGHTS;
			h->cmsg_len = CMSG_LEN(sizeof(int));
			memcpy(CMSG_DATA(h), &l->fds[0].fd, sizeof(int));
		}
		n = sendmsg(l->fd, &m, MSG_DONTWAIT | MSG_NOSIGNAL);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			if (errno != EAGAIN && errno != EWOULDBLOCK &&
			    errno != ENOBUFS)
				l->broken = true;
			return;
		}
		if (with) {
			close(l->fds[0].fd);
			memmove(l->fds, l->fds + 1, --l->nfds *
			    sizeof(*l->fds));
		}
		l->sent += n;
	}
	if (l->sent == l->nout)
		l->sent = l->nout = 0;
}

void
link_close(struct link *l)
{
	int i;

	for (i = 0; i < l->nfds; i++)
		close(l->fds[i].fd);
	close(l->fd);
	free(l->out);
}

pid_t
link_peer(const struct link *l)
{
#ifdef __FreeBSD__
	struct xucred who;
	socklen_t n = sizeof(who);

	if (getsockopt(l->fd, SOL_LOCAL, LOCAL_PEERCRED, &who, &n) == 0 &&
	    who.cr_version == XUCRED_VERSION)
		return who.cr_pid;
#else
	struct ucred who;
	socklen_t n = sizeof(who);

	if (getsockopt(l->fd, SOL_SOCKET, SO_PEERCRED, &who, &n) == 0)
		return who.pid;
#endif
	return 0;
}

int
link_listen(const char *path)
{
	struct sockaddr_un a = { .sun_family = AF_UNIX };
	int fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK,
	    0), e;

	if (strlen(path) >= sizeof(a.sun_path))
		errno = ENAMETOOLONG;
	else if (fd >= 0) {
		snprintf(a.sun_path, sizeof(a.sun_path), "%s", path);
		if (bind(fd, (struct sockaddr *)&a, sizeof(a)) == 0 &&
		    listen(fd, 16) == 0)
			return fd;
	}
	e = errno;
	if (fd >= 0)
		close(fd);
	errno = e;
	return -1;
}
