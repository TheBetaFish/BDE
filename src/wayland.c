/* SPDX-License-Identifier: 0BSD */
/*
 * A window on another desktop, for trying this one out without leaving it.
 * It speaks the Wayland protocol over its socket, so it needs no library.
 */
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>

#include <errno.h>
#include <fcntl.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "desk.h"

/* The numbers of our objects, or 0. The protocol wants new ones to be given
 * out without gaps, and tells when an old one can be used again. */
enum { DISPLAY = 1 };
static uint32_t registry, compositor, shm, seat, wm_base, decorations;
static uint32_t surface, xdg_surface, toplevel, decoration, pointer, keyboard;
static uint32_t sync_id, frame_id;

struct buffer {
	uint32_t id;
	uint32_t *px;
	size_t size;
	bool busy;
	struct rect old;	/* what this one hasn't got yet */
};

static int sock = -1;
static uint8_t out[8192];
static size_t nout;
static uint8_t in[65536];
static size_t nin;
static int got_fds[16];
static int ngot;

static uint32_t next_id = 2, free_ids[64];
static int nfree;
static bool configured, synced, waiting;
static int width, height, new_width, new_height;
static struct buffer buffers[2];

static void
flush(int fd)
{
	struct iovec iov = { out, nout };
	union {
		struct cmsghdr head;
		char room[CMSG_SPACE(sizeof(int))];
	} control;
	struct msghdr msg = { .msg_iov = &iov, .msg_iovlen = 1 };
	size_t done = 0;

	if (nout == 0)
		return;
	if (fd >= 0) {
		memset(&control, 0, sizeof(control));
		msg.msg_control = &control;
		msg.msg_controllen = sizeof(control.room);
		control.head.cmsg_level = SOL_SOCKET;
		control.head.cmsg_type = SCM_RIGHTS;
		control.head.cmsg_len = CMSG_LEN(sizeof(int));
		memcpy(CMSG_DATA(&control.head), &fd, sizeof(int));
	}
	while (done < nout) {
		ssize_t n;

		iov.iov_base = out + done;
		iov.iov_len = nout - done;
		n = sendmsg(sock, &msg, MSG_NOSIGNAL);
		if (n < 0) {
			struct pollfd p = { sock, POLLOUT, 0 };

			if (errno == EAGAIN)
				poll(&p, 1, 1000);
			else if (errno != EINTR)
				die("the other desktop has gone away");
			continue;
		}
		done += n;
		msg.msg_control = NULL;
		msg.msg_controllen = 0;
	}
	nout = 0;
}

/* Send a request. In the format, u is a number and s a string. */
static void
request(uint32_t object, int opcode, const char *format, ...)
{
	uint32_t w[64], n = 2;
	va_list ap;

	va_start(ap, format);
	for (; *format != '\0'; format++) {
		if (*format == 'u')
			w[n++] = va_arg(ap, uint32_t);
		else {
			const char *s = va_arg(ap, const char *);
			uint32_t len = strlen(s) + 1;

			w[n++] = len;
			w[n + len / 4] = 0;
			memcpy(&w[n], s, len);
			if (len % 4 != 0)
				memset((char *)&w[n] + len, 0, 4 - len % 4);
			n += (len + 3) / 4;
		}
	}
	va_end(ap);
	w[0] = object;
	w[1] = n * 4 << 16 | opcode;
	if (nout + n * 4 > sizeof(out))
		flush(-1);
	memcpy(out + nout, w, n * 4);
	nout += n * 4;
}

static uint32_t
new_id(void)
{
	return nfree > 0 ? free_ids[--nfree] : next_id++;
}

/* Start to use one of the things that the other desktop offers. */
static uint32_t
offer_take(uint32_t name, const char *interface, uint32_t version)
{
	uint32_t id = new_id();

	request(registry, 0, "usuu", name, interface, version, id);
	return id;
}

static void
buffer_make(struct buffer *b)
{
	uint32_t pool = new_id();
	int fd = memfd_create("bryair-desktop", MFD_CLOEXEC);

	if (b->px != NULL) {
		munmap(b->px, b->size);
		request(b->id, 0, "");
	}
	b->size = (size_t)width * height * 4;
	if (fd < 0 || ftruncate(fd, b->size) < 0 || (b->px = mmap(NULL,
	    b->size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0)) == MAP_FAILED)
		die("no memory to share with the other desktop: %s",
		    strerror(errno));
	flush(-1);
	request(shm, 0, "uu", pool, (uint32_t)b->size);
	flush(fd);
	close(fd);
	b->id = new_id();
	request(pool, 0, "uuuuuu", b->id, 0, width, height, width * 4, 1);
	request(pool, 1, "");
	b->busy = false;
	b->old = (struct rect){ 0, 0, width, height };
}

static struct buffer *
buffer_free(void)
{
	return !buffers[0].busy ? &buffers[0] : !buffers[1].busy ? &buffers[1] :
	    NULL;
}

static bool
wl_ready(void)
{
	return !waiting && buffer_free() != NULL;
}

static void
wl_present(struct surface *s, const struct rect *r, int n)
{
	struct buffer *b = buffer_free();
	struct rect all = { 0, 0, 0, 0 };
	int i, y;

	for (i = 0; i < n; i++) {
		all = rect_or(all, r[i]);
		request(surface, 9, "uuuu", r[i].x, r[i].y, r[i].w, r[i].h);
	}
	for (i = 0; i < 2; i++)
		buffers[i].old = rect_or(buffers[i].old, all);
	for (y = b->old.y; y < b->old.y + b->old.h; y++)
		memcpy(b->px + (size_t)y * width + b->old.x, s->px +
		    (size_t)y * s->stride + b->old.x, b->old.w * 4);
	b->old = (struct rect){ 0, 0, 0, 0 };
	frame_id = new_id();
	request(surface, 3, "u", frame_id);
	request(surface, 1, "uuu", b->id, 0, 0);
	request(surface, 6, "");
	b->busy = true;
	waiting = true;
	flush(-1);
}

static void
resize(void)
{
	int i;

	if (new_width < 640)
		new_width = 640;
	if (new_height < 400)
		new_height = 400;
	if (new_width == width && new_height == height)
		return;
	width = output.w = new_width;
	height = output.h = new_height;
	for (i = 0; i < 2; i++)
		buffer_make(&buffers[i]);
}

static const char *
get_string(const uint32_t *w, uint32_t words)
{
	const char *s = (const char *)(w + 1);

	/* It must end inside the message. */
	if (words < 1 || w[0] == 0 || (w[0] + 3) / 4 > words - 1 ||
	    s[w[0] - 1] != '\0')
		return "";
	return s;
}

static void
event(uint32_t object, int opcode, const uint32_t *w, uint32_t words)
{
	uint32_t i;

	/* Fixed point numbers have eight bits after the point. */
#define FIXED(v) ((int32_t)(v) / 256.0f)
	if (object == DISPLAY && opcode == 0 && words >= 3)
		die("the other desktop refused something: %s",
		    get_string(w + 2, words - 2));
	else if (object == DISPLAY && opcode == 1 && words >= 1) {
		if (nfree < 64)
			free_ids[nfree++] = w[0];
	} else if (object == registry && opcode == 0 && words >= 3) {
		const char *name = get_string(w + 1, words - 1);
		uint32_t version = w[words - 1];

		if (strcmp(name, "wl_compositor") == 0 && version >= 4)
			compositor = offer_take(w[0], name, 4);
		else if (strcmp(name, "wl_shm") == 0)
			shm = offer_take(w[0], name, 1);
		else if (strcmp(name, "wl_seat") == 0 && seat == 0)
			seat = offer_take(w[0], name, 1);
		else if (strcmp(name, "xdg_wm_base") == 0)
			wm_base = offer_take(w[0], name, 1);
		else if (strcmp(name, "zxdg_decoration_manager_v1") == 0)
			decorations = offer_take(w[0], name, 1);
	} else if (object == sync_id) {
		synced = true;
		sync_id = 0;
	}
	else if (object == wm_base && opcode == 0 && words >= 1)
		request(wm_base, 3, "u", w[0]);
	else if (object == seat && opcode == 0 && words >= 1) {
		if ((w[0] & 1) && pointer == 0) {
			pointer = new_id();
			request(seat, 0, "u", pointer);
		}
		if ((w[0] & 2) && keyboard == 0) {
			keyboard = new_id();
			request(seat, 1, "u", keyboard);
		}
	} else if (object == toplevel && opcode == 0 && words >= 2) {
		if (w[0] > 0 && w[1] > 0 && w[0] < 16384 && w[1] < 16384) {
			new_width = w[0];
			new_height = w[1];
		}
	} else if (object == toplevel && opcode == 1)
		desk_quit();
	else if (object == xdg_surface && opcode == 0 && words >= 1) {
		request(xdg_surface, 4, "u", w[0]);
		resize();
		if (configured)
			output_resized(width, height);
		configured = true;
	} else if (object == pointer) {
		if (opcode == 0 && words >= 4) {
			/* We draw our own pointer, so hide theirs. */
			request(pointer, 0, "uuuu", w[0], 0, 0, 0);
			input_at(FIXED(w[2]), FIXED(w[3]));
		} else if (opcode == 2 && words >= 3)
			input_at(FIXED(w[1]), FIXED(w[2]));
		else if (opcode == 3 && words >= 4)
			input_button(w[2], w[3] != 0);
		else if (opcode == 4 && words >= 3 && w[1] == 0)
			input_wheel(-FIXED(w[2]) / 10);	/* parts of steps, too */
	} else if (object == keyboard) {
		if (opcode == 0 && ngot > 0) {
			/* Their keyboard layout, which we don't use yet. */
			close(got_fds[0]);
			memmove(got_fds, got_fds + 1, --ngot * sizeof(int));
		} else if (opcode == 2)
			input_lost();
		else if (opcode == 3 && words >= 4)
			input_key(w[2], w[3] != 0);
	} else {
		if (object == frame_id && waiting) {
			waiting = false;
			frame_id = 0;
		}
		for (i = 0; i < 2; i++)
			if (buffers[i].id == object)
				buffers[i].busy = false;
	}
#undef FIXED
}

static void
receive(void)
{
	struct iovec iov = { in + nin, sizeof(in) - nin };
	union {
		struct cmsghdr head;
		char room[CMSG_SPACE(sizeof(int) * 8)];
	} control;
	struct msghdr msg = { .msg_iov = &iov, .msg_iovlen = 1,
	    .msg_control = &control, .msg_controllen = sizeof(control) };
	struct cmsghdr *c;
	size_t at = 0;
	ssize_t n;

	n = recvmsg(sock, &msg, MSG_CMSG_CLOEXEC);
	if (n < 0 && (errno == EAGAIN || errno == EINTR))
		return;
	if (n <= 0)
		die("the other desktop has gone away");
	for (c = CMSG_FIRSTHDR(&msg); c != NULL; c = CMSG_NXTHDR(&msg, c)) {
		int fd, i, count;

		if (c->cmsg_level != SOL_SOCKET || c->cmsg_type != SCM_RIGHTS)
			continue;
		count = (c->cmsg_len - CMSG_LEN(0)) / sizeof(int);
		for (i = 0; i < count; i++) {
			memcpy(&fd, CMSG_DATA(c) + i * sizeof(int),
			    sizeof(int));
			if (ngot < 16)
				got_fds[ngot++] = fd;
			else
				close(fd);
		}
	}
	nin += n;
	while (nin - at >= 8) {
		uint32_t head[2], w[16384];
		uint32_t size;

		memcpy(head, in + at, 8);
		size = head[1] >> 16;
		if (size < 8 || size % 4 != 0)
			die("the other desktop sent nonsense");
		if (nin - at < size)
			break;
		memcpy(w, in + at + 8, size - 8);
		at += size;
		event(head[0], head[1] & 0xffff, w, size / 4 - 2);
	}
	memmove(in, in + at, nin - at);
	nin -= at;
}

static int
wl_fds(struct pollfd *fds, int room)
{
	(void)room;
	flush(-1);
	fds[0] = (struct pollfd){ sock, POLLIN, 0 };
	return 1;
}

static void
wl_dispatch(struct pollfd *fds, int n)
{
	(void)n;
	if (fds[0].revents != 0)
		receive();
}

static void
wl_close(void)
{
	close(sock);
}

bool
output_wayland(int w, int h)
{
	const char *name = getenv("WAYLAND_DISPLAY");
	const char *dir = getenv("XDG_RUNTIME_DIR");
	struct sockaddr_un addr = { .sun_family = AF_UNIX };
	int len;

	if (name == NULL || *name == '\0' || (*name != '/' && dir == NULL))
		return false;
	len = *name == '/' ?
	    snprintf(addr.sun_path, sizeof(addr.sun_path), "%s", name) :
	    snprintf(addr.sun_path, sizeof(addr.sun_path), "%s/%s", dir, name);
	if (len >= (int)sizeof(addr.sun_path))
		return false;
	sock = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (sock < 0 || connect(sock, (struct sockaddr *)&addr,
	    sizeof(addr)) < 0)
		die("can't connect to the Wayland desktop: %s",
		    strerror(errno));

	registry = new_id();
	request(DISPLAY, 1, "u", registry);
	sync_id = new_id();
	request(DISPLAY, 0, "u", sync_id);
	flush(-1);
	while (!synced)
		receive();
	if (compositor == 0 || shm == 0 || wm_base == 0)
		die("the Wayland desktop lacks something that's needed");
	surface = new_id();
	request(compositor, 0, "u", surface);
	xdg_surface = new_id();
	request(wm_base, 2, "uu", xdg_surface, surface);
	toplevel = new_id();
	request(xdg_surface, 1, "u", toplevel);
	request(toplevel, 2, "s", "bryairBSD desktop");
	request(toplevel, 3, "s", "org.bryairbsd.desktop");
	request(toplevel, 8, "uu", 640, 400);
	if (decorations != 0) {
		/* Ask for their title bar around ours. */
		decoration = new_id();
		request(decorations, 1, "uu", decoration, toplevel);
		request(decoration, 1, "u", 2);
	}
	request(surface, 6, "");
	new_width = w;
	new_height = h;
	flush(-1);
	while (!configured)
		receive();
	fcntl(sock, F_SETFL, O_NONBLOCK);
	output = (struct output){ .name = "wayland", .interval = 4,
	    .w = width, .h = height,
	    .ready = wl_ready, .present = wl_present, .fds = wl_fds,
	    .dispatch = wl_dispatch, .close = wl_close };
	return true;
}
