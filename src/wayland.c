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
#include "gpu.h"

/* The numbers of our objects, or 0. The protocol wants new ones to be given
 * out without gaps, and tells when an old one can be used again. */
enum { DISPLAY = 1 };
static uint32_t registry, compositor, shm, seat, wm_base, decorations;
static uint32_t surface, xdg_surface, toplevel, decoration, pointer, keyboard;
static uint32_t sync_id, frame_id;

/* A picture on the graphics card can be given to the other desktop as it is, if
 * both of us know a way to put its pixels in order. */
static uint32_t card_buffers, feedback;
static int card_version;
static struct kind kinds[2048], *table;
static int nkinds, ntable;
static bool refused;
static uint32_t old_params[16];		/* nobody waits for these any more */

struct buffer {
	uint32_t id;
	uint32_t *px;
	size_t size;
	struct gpu_out *out;		/* instead of px */
	uint32_t params;		/* it's asked whether out will do */
	bool busy;
	struct region old;	/* what this one hasn't got yet */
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
buffer_end(struct buffer *b)
{
	int i;

	if (b->px != NULL)
		munmap(b->px, b->size);
	b->px = NULL;
	gpu_out_free(b->out);
	b->out = NULL;
	if (b->id != 0)
		request(b->id, 0, "");
	b->id = 0;
	for (i = 0; i < 16 && b->params != 0; i++)
		if (old_params[i] == 0) {
			old_params[i] = b->params;
			b->params = 0;
		}
	b->params = 0;
}

/* On the graphics card. They say later whether they can use it. */
static bool
buffer_share(struct buffer *b)
{
	struct share s;
	int i;

	if (refused || card_buffers == 0 || nkinds == 0 || !gpu_on())
		return false;
	b->out = gpu_out_share(width, height, kinds, nkinds, &s);
	if (b->out == NULL)
		return false;
	b->params = new_id();
	request(card_buffers, 1, "u", b->params);
	for (i = 0; i < s.n; i++) {
		flush(-1);
		request(b->params, 1, "uuuuu", i, s.offset[i], s.stride[i],
		    (uint32_t)(s.order >> 32), (uint32_t)s.order);
		flush(s.fd[i]);
		close(s.fd[i]);
	}
	request(b->params, 2, "uuuu", width, height, s.format, 0);
	b->busy = true;
	b->old = (struct region){ .r = { { 0, 0, width, height } }, .n = 1 };
	return true;
}

static void
buffer_make(struct buffer *b)
{
	uint32_t pool = new_id();
	int fd = memfd_create("bryair-desktop", MFD_CLOEXEC);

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
	b->old = (struct region){ .r = { { 0, 0, width, height } }, .n = 1 };
}

static void
buffers_make(void)
{
	int i;

	for (i = 0; i < 2; i++)
		buffer_end(&buffers[i]);
	output.far = buffer_share(&buffers[0]) && buffer_share(&buffers[1]);
	for (i = 0; i < 2 && !output.far; i++) {
		buffer_end(&buffers[i]);
		buffer_make(&buffers[i]);
	}
}

/* Will the picture on the card do? */
static void
buffer_answer(struct buffer *b, bool yes, uint32_t id)
{
	request(b->params, 0, "");
	b->params = 0;
	if (yes) {
		b->id = id;
		b->busy = false;
		return;
	}
	fprintf(stderr, "bryair-desktop: the other desktop can't use pictures "
	    "from this graphics card, so they're copied\n");
	refused = true;
	buffers_make();
	output_redraw();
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
	int i, y;

	for (i = 0; i < n; i++) {
		region_add(&buffers[0].old, r[i]);
		region_add(&buffers[1].old, r[i]);
		request(surface, 9, "uuuu", r[i].x, r[i].y, r[i].w, r[i].h);
	}
	if (b->out != NULL) {
		if (!gpu_finish(s, b->out, b->old.r, b->old.n))
			return;		/* it's drawn again without the card */
		b->old.n = 0;
	}
	for (r = b->old.r; b->old.n > 0; b->old.n--, r++)
		for (y = r->y; y < r->y + r->h; y++)
			memcpy(b->px + (size_t)y * width + r->x, s->px +
			    (size_t)y * s->stride + r->x, r->w * 4);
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
	if (new_width < 640)
		new_width = 640;
	if (new_height < 400)
		new_height = 400;
	if (new_width == width && new_height == height)
		return;
	width = output.w = new_width;
	height = output.h = new_height;
	buffers_make();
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

static int
take_fd(void)
{
	int fd = ngot > 0 ? got_fds[0] : -1;

	if (fd >= 0)
		memmove(got_fds, got_fds + 1, --ngot * sizeof(int));
	return fd;
}

static void
kind_add(struct kind k)
{
	if (nkinds < (int)(sizeof(kinds) / sizeof(*kinds)) && !configured)
		kinds[nkinds++] = k;
}

/* Which card they use, and what they can show from it */
static void
feedback_event(int opcode, const uint32_t *w, uint32_t words)
{
	uint32_t n = words > 0 ? w[0] : 0, i;
	const uint16_t *which = (const uint16_t *)(const void *)(w + 1);
	int fd;

	if (opcode == 1) {
		fd = take_fd();
		free(table);
		ntable = (int)(n / sizeof(*table));
		table = n <= 1 << 20 ? malloc(n + 1) : NULL;
		if (table == NULL || fd < 0 || pread(fd, table, n, 0) !=
		    (ssize_t)n)
			ntable = 0;
		if (fd >= 0)
			close(fd);
		return;
	}
	if (words < 1 || n > (words - 1) * 4)
		return;
	if (opcode == 2 && n == sizeof(output.device))
		memcpy(&output.device, w + 1, n);
	else if (opcode == 5)
		for (i = 0; i < n / 2; i++)
			if (which[i] < ntable)
				kind_add(table[which[i]]);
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
		else if (strcmp(name, "zwp_linux_dmabuf_v1") == 0 && version >=
		    3) {
			card_version = version > 4 ? 4 : (int)version;
			card_buffers = offer_take(w[0], name, card_version);
		}
	} else if (card_buffers != 0 && object == card_buffers) {
		if (opcode == 1 && words >= 3)
			kind_add((struct kind){ w[0], 0, (uint64_t)w[1] << 32 |
			    w[2] });
	} else if (feedback != 0 && object == feedback)
		feedback_event(opcode, w, words);
	else if (object == sync_id) {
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
		if (opcode == 0 && ngot > 0)
			/* Their keyboard layout, which we don't use yet. */
			close(take_fd());
		else if (opcode == 2)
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
			else if (buffers[i].params == object) {
				buffer_answer(&buffers[i], opcode == 0, words >
				    0 ? w[0] : 0);
				return;
			}
		for (i = 0; i < 16; i++)
			if (old_params[i] == object) {
				if (opcode == 0 && words > 0)
					request(w[0], 0, "");
				request(object, 0, "");
				old_params[i] = 0;
			}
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

/* Wait until they've answered everything. */
static void
wl_sync(void)
{
	synced = false;
	sync_id = new_id();
	request(DISPLAY, 0, "u", sync_id);
	flush(-1);
	while (!synced)
		receive();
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
	wl_sync();
	if (compositor == 0 || shm == 0 || wm_base == 0)
		die("the Wayland desktop lacks something that's needed");
	if (card_version == 4) {
		feedback = new_id();
		request(card_buffers, 2, "u", feedback);
	}
	if (card_buffers != 0)
		wl_sync();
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
	    .w = width, .h = height, .far = output.far,
	    .device = output.device, .card = buffers_make,
	    .ready = wl_ready, .present = wl_present, .fds = wl_fds,
	    .dispatch = wl_dispatch, .close = wl_close };
	return true;
}
