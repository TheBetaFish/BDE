/* SPDX-License-Identifier: 0BSD */
/* A Wayland program without any library, for the tests: a good one that says
 * what happens to it, some that break one rule each, and one that sends
 * nonsense. */
#define _GNU_SOURCE
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <fcntl.h>
#include <poll.h>
#include <stdarg.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>
#ifdef __linux__
#include <sys/ioctl.h>
#include <linux/dma-buf.h>
#include <linux/udmabuf.h>
#endif

/* Our numbers for things; those from NEXT on are given as needed. */
enum { DISPLAY = 1, REGISTRY, COMPOSITOR, SUBCOMPOSITOR, SHM, SEAT, DATA, BASE,
	DECOR, CARD, POINTER, KEYBOARD, DEVICE, POOL, NEXT };

static int fd;
static uint32_t next = NEXT, serial;
static uint32_t surface, xdg, top, popup_surface, popup_xdg, popup, source;
static uint32_t kid, kid_part, offer;
static int paste_fd = -1;
static int width = 300, height = 200, want_w, want_h, pool_fd;
static bool ended;		/* they closed it */
static bool refused;		/* and said why */
static bool known;		/* what they have */
static bool card, has_card;	/* pictures as they are on a graphics card */
static uint32_t card_params, card_of, card_w, card_h, card_last;
static int card_kinds, line_fd = -1;

/* The letters are the same as in src/serve.c: u, s, a file h. */
static void
send_it(uint32_t object, int what, const char *letters, ...)
{
	uint32_t m[256] = { object };
	char control[CMSG_SPACE(sizeof(int))] = "";
	struct iovec part = { m, 0 };
	struct msghdr h = { .msg_iov = &part, .msg_iovlen = 1 };
	int n = 2, file = -1;
	va_list ap;

	va_start(ap, letters);
	for (; *letters != '\0'; letters++)
		if (*letters == 's') {
			const char *s = va_arg(ap, const char *);
			size_t size = strlen(s) + 1;

			m[n++] = (uint32_t)size;
			memcpy(m + n, s, size);
			n += (int)(size + 3) / 4;
		} else if (*letters == 'h')
			file = va_arg(ap, int);
		else
			m[n++] = va_arg(ap, uint32_t);
	va_end(ap);
	m[1] = (uint32_t)n * 4 << 16 | (uint32_t)what;
	part.iov_len = (size_t)n * 4;
	if (file >= 0) {
		struct cmsghdr *c;

		h.msg_control = control;
		h.msg_controllen = sizeof(control);
		c = CMSG_FIRSTHDR(&h);
		c->cmsg_level = SOL_SOCKET;
		c->cmsg_type = SCM_RIGHTS;
		c->cmsg_len = CMSG_LEN(sizeof(int));
		memcpy(CMSG_DATA(c), &file, sizeof(int));
	}
	if (sendmsg(fd, &h, MSG_NOSIGNAL) < 0)
		ended = true;
}

static void
say(const char *format, ...)
{
	va_list ap;

	va_start(ap, format);
	vprintf(format, ap);
	va_end(ap);
	putchar('\n');
	fflush(stdout);
}

/* ---- Like from a graphics card ---- */

/* Memory as graphics cards share it: a file, or -1. With a line, it isn't
 * finished yet until that has moved on. */
static int
card_memory(int w, int h, uint32_t color, bool unfinished)
{
	int file = -1;
#ifdef __linux__
	/* Drivers want some more rows than there are. */
	size_t size = ((size_t)w * ((h + 63) / 64 * 64) * 4 + 4095) / 4096 *
	    4096;
	int memory = memfd_create("card", MFD_CLOEXEC | MFD_ALLOW_SEALING);
	int device = open("/dev/udmabuf", O_RDWR | O_CLOEXEC);
	struct udmabuf_create create = { .memfd = (uint32_t)memory,
	    .size = size };
	uint32_t *px;
	int i;

	if (memory < 0 || device < 0 || ftruncate(memory, (off_t)size) != 0 ||
	    fcntl(memory, F_ADD_SEALS, F_SEAL_SHRINK) != 0)
		return -1;
	px = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, memory, 0);
	if (px == MAP_FAILED)
		return -1;
	for (i = 0; i < w * h; i++)
		px[i] = color;
	munmap(px, size);
	file = ioctl(device, UDMABUF_CREATE, &create);
	close(device);
	close(memory);
	if (unfinished) {
		struct {
			uint32_t value;
			char name[32];
			int32_t fence;
		} point = { 1, "way", -1 };
		struct {
			uint32_t flags;
			int32_t fd;
		} fence = { DMA_BUF_SYNC_WRITE, -1 };

		line_fd = open("/sys/kernel/debug/sync/sw_sync", O_RDWR);
		if (line_fd < 0 || ioctl(line_fd, _IOC(_IOC_READ | _IOC_WRITE,
		    'W', 0, sizeof(point)), &point) != 0)
			say("no line");
		fence.fd = point.fence;
		if (ioctl(file, _IOC(_IOC_WRITE, 'b', 3, sizeof(fence)),
		    &fence) != 0)
			say("no fence");
		close(point.fence);
	}
#else
	(void)w, (void)h, (void)color, (void)unfinished;
#endif
	return file;
}

static void
card_finish(void)
{
#ifdef __linux__
	uint32_t steps = 1;

	if (ioctl(line_fd, _IOC(_IOC_WRITE, 'W', 1, sizeof(steps)), &steps) !=
	    0)
		say("no steps");
#endif
}

enum { XRGB = 0x34325258 };		/* the name of 32 bits per pixel */

static void
card_show(uint32_t buffer)
{
	send_it(card_of, 1, "uuu", buffer, 0, 0);
	send_it(card_of, 2, "uuuu", 0, 0, card_w, card_h);
	send_it(card_of, 6, "");
}

/* Every other one is asked for politely. */
static void
card_picture(uint32_t of, int w, int h, uint32_t color, bool unfinished)
{
	static int count;
	uint32_t params = next++, buffer;
	int file = card_memory(w, h, color, unfinished);

	if (file < 0) {
		say("no card memory");
		exit(0);
	}
	send_it(CARD, 1, "u", params);
	send_it(params, 1, "huuuuu", file, 0, 0, w * 4, 0, 0);
	close(file);
	card_of = of;
	card_w = (uint32_t)w;
	card_h = (uint32_t)h;
	if (count++ % 2 == 0 && card_params == 0 && !unfinished) {
		card_params = params;
		send_it(params, 2, "uuuu", w, h, XRGB, 0);
		return;
	}
	buffer = next++;
	send_it(params, 3, "uuuuu", buffer, w, h, XRGB, 0);
	send_it(params, 0, "");
	card_show(buffer);
	send_it(buffer, 0, "");
}

/* ---- Pictures and keys ---- */

/* One color; the memory is always big enough. */
static void
picture(uint32_t of, int w, int h, uint32_t color)
{
	uint32_t *px = malloc((size_t)w * h * 4), buffer = next++;
	int i;

	if (card) {
		free(px);
		next--;
		card_picture(of, w, h, color, false);
		return;
	}
	for (i = 0; i < w * h; i++)
		px[i] = color;
	if (pwrite(pool_fd, px, (size_t)w * h * 4, 0) < 0)
		exit(1);
	free(px);
	send_it(POOL, 0, "uuuuuu", buffer, 0, w, h, w * 4, 1);
	send_it(of, 1, "uuu", buffer, 0, 0);
	send_it(of, 2, "uuuu", 0, 0, w, h);
	send_it(of, 6, "");
	send_it(buffer, 0, "");
}

/* Copies are made before a picture is taken, so one memory is enough, but only
 * after they had time to read it. */
static void
settle(void)
{
	usleep(30000);
}

static void
menu(void)
{
	uint32_t place = next++;

	popup_surface = next++;
	popup_xdg = next++;
	popup = next++;
	send_it(BASE, 1, "u", place);
	send_it(place, 1, "uu", 120, 80);
	send_it(place, 2, "uuuu", 280, 180, 10, 10);
	send_it(place, 3, "u", 8);
	send_it(place, 4, "u", 8);
	send_it(COMPOSITOR, 0, "u", popup_surface);
	send_it(BASE, 2, "uu", popup_xdg, popup_surface);
	send_it(popup_xdg, 2, "uuu", popup, xdg, place);
	send_it(popup, 1, "uu", SEAT, serial);
	send_it(popup_surface, 6, "");
	send_it(place, 0, "");
}

static void
key(uint32_t code)
{
	int ends[2];

	say("key %u", code);
	switch (code) {
	case 50:		/* m */
		menu();
		break;
	case 33:		/* f */
		send_it(top, 11, "u", 0);
		break;
	case 34:		/* g */
		send_it(top, 12, "");
		break;
	case 22:		/* u */
		card_picture(surface, width, height, 0xffffff00, true);
		break;
	case 24:		/* o */
		card_finish();
		break;
	case 25:		/* p */
		/* A part that is over the window and also beside it */
		kid = next++;
		kid_part = next++;
		send_it(COMPOSITOR, 0, "u", kid);
		send_it(SUBCOMPOSITOR, 1, "uuu", kid_part, kid, surface);
		send_it(kid_part, 1, "uu", 20, 20);
		send_it(kid_part, 5, "");
		picture(kid, 50, 50, 0xff0000ff);
		send_it(surface, 6, "");
		break;
	case 46:		/* c */
		source = next++;
		send_it(DATA, 0, "u", source);
		send_it(source, 0, "s", "text/plain;charset=utf-8");
		send_it(DEVICE, 1, "uu", source, serial);
		break;
	case 47:		/* v */
		if (pipe(ends) != 0)
			exit(1);
		send_it(offer, 1, "sh", "text/plain;charset=utf-8", ends[1]);
		close(ends[1]);
		paste_fd = ends[0];	/* it may come from ourselves */
		break;
	}
}

static void
pasted(void)
{
	static char text[4096];
	static size_t n;
	ssize_t got = read(paste_fd, text + n, sizeof(text) - 1 - n);

	if (got > 0) {
		n += (size_t)got;
		return;
	}
	text[n] = '\0';
	n = 0;
	say("pasted %s", text);
	close(paste_fd);
	paste_fd = -1;
}

static void
event(uint32_t object, int what, const uint32_t *a, int file)
{
	if (object == DISPLAY && what == 0) {
		refused = true;
		say("refused %u: %s", a[1], (const char *)(a + 3));
	} else if (object == REGISTRY && what == 0) {
		static const struct {
			const char *name;
			uint32_t id, version;
		} want[] = { { "wl_compositor", COMPOSITOR, 4 },
		    { "wl_subcompositor", SUBCOMPOSITOR, 1 },
		    { "wl_shm", SHM, 1 }, { "wl_seat", SEAT, 5 },
		    { "wl_data_device_manager", DATA, 3 },
		    { "xdg_wm_base", BASE, 3 },
		    { "zxdg_decoration_manager_v1", DECOR, 1 },
		    { "zwp_linux_dmabuf_v1", CARD, 3 } };
		size_t i;

		for (i = 0; i < sizeof(want) / sizeof(*want); i++)
			if (strcmp((const char *)(a + 2), want[i].name) == 0) {
				has_card |= want[i].id == CARD;
				known |= want[i].id == DECOR;
				send_it(REGISTRY, 0, "usuu", a[0], want[i].name,
				    want[i].version, want[i].id);
			}
	} else if (object == CARD && what == 1)
		card_kinds += a[0] == XRGB;
	else if (card_params != 0 && object == card_params) {
		say("card %s", what == 0 ? "created" : "failed");
		send_it(card_params, 0, "");
		card_params = 0;
		if (what == 0) {
			card_last = a[0];
			card_show(card_last);
		}
	} else if (card_last != 0 && object == card_last) {
		say("card released");
		send_it(card_last, 0, "");
		card_last = 0;
	} else if (object == BASE)
		send_it(BASE, 3, "u", a[0]);
	else if (object == KEYBOARD && what == 0) {
		char start[16] = "";

		if (pread(file, start, 10, 0) == 10)
			say("keymap %s", start);
	} else if (object == KEYBOARD && (what == 1 || what == 2)) {
		serial = a[0];
		say("%s %s", what == 1 ? "enter" : "leave", a[1] == surface ?
		    "window" : "menu");
	} else if (object == KEYBOARD && what == 3) {
		serial = a[0];
		if (a[3] == 1)
			key(a[2]);
	} else if (object == KEYBOARD && what == 4 && a[1] != 0)
		say("held %u", a[1]);
	else if (object == DEVICE && what == 0)
		offer = a[0];
	else if (object == POINTER && what == 0)
		say("pointer %s %d %d", a[1] == surface ? "window" : a[1] ==
		    kid ? "part" : "menu", (int)a[2] / 256, (int)a[3] / 256);
	else if (object == POINTER && what == 3) {
		serial = a[0];
		say("button %x %u", a[2], a[3]);
	} else if (object == POINTER && what == 4)
		say("wheel %d", (int)a[2] / 256);
	else if (object == top && what == 0) {
		want_w = (int)a[0];
		want_h = (int)a[1];
	} else if (object == top && what == 1) {
		say("asked to close");
		exit(0);
	} else if (object == xdg) {
		send_it(xdg, 4, "u", a[0]);
		if (want_w > 0 && (want_w != width || want_h != height)) {
			width = want_w;
			height = want_h;
			say("size %dx%d", width, height);
		}
		if (width <= 1920 && height <= 1200) {
			settle();
			picture(surface, width, height, 0xff00ff00);
			settle();
		}
	} else if (object == popup && what == 0)
		say("menu at %d %d", (int)a[0], (int)a[1]);
	else if (object == popup && what == 1) {
		say("menu closed");
		send_it(popup, 0, "");
		send_it(popup_xdg, 0, "");
		send_it(popup_surface, 0, "");
		popup = popup_xdg = popup_surface = 0;
	} else if (object == popup_xdg) {
		send_it(popup_xdg, 4, "u", a[0]);
		settle();
		picture(popup_surface, 120, 80, 0xffff0000);
		settle();
	} else if (object == source && what == 1) {
		static const char text[] = "from wayland";

		if (write(file, text, sizeof(text) - 1) > 0)
			say("copied");
	} else if (object == source && what == 2)
		say("copy is over");
}

/* Get what there is, for so long at least. */
static void
listen_for(int ms)
{
	static uint8_t in[1 << 16];
	static size_t n;
	static int files[64], nfiles;
	struct timespec t;
	int64_t until, now;

	clock_gettime(CLOCK_MONOTONIC, &t);
	until = t.tv_sec * 1000 + t.tv_nsec / 1000000 + ms;
	while (!ended) {
		char control[CMSG_SPACE(sizeof(int) * 28)];
		struct iovec part = { in + n, sizeof(in) - n };
		struct msghdr h = { .msg_iov = &part, .msg_iovlen = 1,
		    .msg_control = control, .msg_controllen =
		    sizeof(control) };
		struct pollfd p[2] = { { fd, POLLIN, 0 }, { paste_fd, POLLIN,
		    0 } };
		struct cmsghdr *c;
		size_t at = 0;
		ssize_t got;

		clock_gettime(CLOCK_MONOTONIC, &t);
		now = t.tv_sec * 1000 + t.tv_nsec / 1000000;
		if (ms >= 0 && now >= until)
			return;
		if (poll(p, 2, ms < 0 ? -1 : (int)(until - now)) <= 0)
			continue;
		if (p[1].revents != 0)
			pasted();
		if (p[0].revents == 0)
			continue;
		got = recvmsg(fd, &h, 0);
		if (got <= 0) {
			ended = true;
			return;
		}
		for (c = CMSG_FIRSTHDR(&h); c != NULL; c = CMSG_NXTHDR(&h, c)) {
			int k = (int)((c->cmsg_len - CMSG_LEN(0)) /
			    sizeof(int));

			memcpy(files + nfiles, CMSG_DATA(c), (size_t)k *
			    sizeof(int));
			nfiles += k;
		}
		n += (size_t)got;
		while (n - at >= 8) {
			uint32_t m[2], body[1024];
			bool has;

			memcpy(m, in + at, 8);
			if (n - at < m[1] >> 16)
				break;
			memcpy(body, in + at + 8, (m[1] >> 16) - 8);
			at += m[1] >> 16;
			has = (m[0] == KEYBOARD && (m[1] & 0xffff) == 0) ||
			    (source != 0 && m[0] == source && (m[1] & 0xffff) ==
			    1);
			event(m[0], m[1] & 0xffff, body, has ? files[0] : -1);
			if (has) {
				close(files[0]);
				memmove(files, files + 1, (size_t)--nfiles *
				    sizeof(int));
			}
		}
		memmove(in, in + at, n - at);
		n -= at;
	}
}

static void
start(void)
{
	struct sockaddr_un a = { .sun_family = AF_UNIX };
	const char *path = getenv("WAYLAND_DISPLAY");
	int i;

	fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	snprintf(a.sun_path, sizeof(a.sun_path), "%s", path != NULL ? path :
	    "");
	if (connect(fd, (struct sockaddr *)&a, sizeof(a)) != 0) {
		perror(a.sun_path);
		exit(1);
	}
	send_it(DISPLAY, 1, "u", REGISTRY);
	known = false;
	for (i = 0; i < 100 && !known && !ended; i++)
		listen_for(100);
	for (i = 0; i < 100 && has_card && card_kinds == 0 && !ended; i++)
		listen_for(100);
	if (!has_card)			/* there may be no gap */
		send_it(COMPOSITOR, 0, "u", CARD);
	send_it(SEAT, 0, "u", POINTER);
	send_it(SEAT, 1, "u", KEYBOARD);
	send_it(DATA, 1, "uu", DEVICE, SEAT);
	pool_fd = memfd_create("pool", MFD_CLOEXEC);
	if (pool_fd < 0 || ftruncate(pool_fd, 1920 * 1200 * 4) != 0)
		exit(1);
	send_it(SHM, 0, "uhu", POOL, pool_fd, 1920 * 1200 * 4);
}

static void
window(const char *title)
{
	uint32_t frame;

	surface = next++;
	xdg = next++;
	top = next++;
	frame = next++;
	send_it(COMPOSITOR, 0, "u", surface);
	send_it(BASE, 2, "uu", xdg, surface);
	send_it(xdg, 1, "u", top);
	send_it(top, 2, "s", title);
	send_it(DECOR, 1, "uu", frame, top);
	send_it(surface, 6, "");
}

/* Each of these breaks one rule, and has to be refused. */
static void
bad(const char *how)
{
	uint32_t a, b, c, d;

	/* Numbers have to be given without gaps. */
	if (strcmp(how, "string") == 0 || strcmp(how, "no-place") == 0)
		window("x");
	a = next++;
	b = next;
	c = next + 1;
	d = next + 2;
	send_it(COMPOSITOR, 0, "u", a);
	if (strcmp(how, "object") == 0)
		send_it(4000, 1, "u", 5);
	else if (strcmp(how, "kind") == 0)
		send_it(BASE, 2, "uu", b, SHM);
	else if (strcmp(how, "request") == 0)
		send_it(a, 99, "");
	else if (strcmp(how, "number") == 0)
		send_it(COMPOSITOR, 0, "u", a);
	else if (strcmp(how, "far-number") == 0)
		send_it(COMPOSITOR, 0, "u", 0x7fffffff);
	else if (strcmp(how, "short") == 0)
		send_it(a, 2, "u", 1);
	else if (strcmp(how, "size") == 0) {
		uint32_t m[2] = { a, 3 << 16 };

		if (write(fd, m, 8) != 8)
			ended = true;
	} else if (strcmp(how, "string") == 0) {
		send_it(top, 2, "uu", 0x7ffffff0, 0x41414141);
	} else if (strcmp(how, "no-file") == 0)
		send_it(SHM, 0, "uu", b, 4096);
	else if (strcmp(how, "wide") == 0)
		send_it(POOL, 0, "uuuuuu", b, 0, 0x40000000, 0x40000000, 4, 1);
	else if (strcmp(how, "outside") == 0)
		send_it(POOL, 0, "uuuuuu", b, 1920 * 1200 * 4 - 100, 10, 10, 40,
		    1);
	else if (strcmp(how, "negative") == 0)
		send_it(POOL, 0, "uuuuuu", b, -4000, 10, 10, 40, 1);
	else if (strcmp(how, "cut") == 0) {
		/* It's smaller now than they were told. */
		send_it(POOL, 0, "uuuuuu", b, 0, 1000, 1000, 4000, 1);
		if (ftruncate(pool_fd, 10000) != 0)
			exit(1);
		send_it(a, 1, "uuu", b, 0, 0);
		send_it(a, 6, "");
	} else if (strcmp(how, "loop") == 0) {
		send_it(COMPOSITOR, 0, "u", b);
		send_it(SUBCOMPOSITOR, 1, "uuu", c, a, b);
		send_it(SUBCOMPOSITOR, 1, "uuu", d, b, a);
	} else if (strcmp(how, "early") == 0) {
		send_it(BASE, 2, "uu", b, a);
		send_it(b, 1, "u", c);
		next += 2;
		picture(a, 10, 10, 0);
	} else if (strcmp(how, "two") == 0) {
		send_it(BASE, 2, "uu", b, a);
		send_it(b, 1, "u", c);
		send_it(b, 1, "u", d);
	} else if (strcmp(how, "no-place") == 0) {
		send_it(BASE, 1, "u", b);
		send_it(BASE, 2, "uu", c, a);
		send_it(c, 2, "uuu", d, xdg, b);
	} else if (strncmp(how, "card-", 5) == 0) {
		int w = 40, h = 40, file = card_memory(w, h, 0, false);
		uint32_t kind = XRGB, part = 0, stride = 160;

		how += 5;
		send_it(CARD, 1, "u", b);
		if (strcmp(how, "plane") == 0)
			part = 9;
		else if (strcmp(how, "kind") == 0)
			kind = 5;
		else if (strcmp(how, "big") == 0)
			h = 4000;
		else if (strcmp(how, "narrow") == 0)
			stride = 100;
		else if (strcmp(how, "size") == 0)
			w = -40;
		if (strcmp(how, "gap") == 0)
			part = 1;
		if (strcmp(how, "none") != 0)
			send_it(b, 1, "huuuuu", file, part, 0, stride, 0, 0);
		if (strcmp(how, "twice") == 0)
			send_it(b, 1, "huuuuu", file, part, 0, stride, 0, 0);
		send_it(b, 3, "uuuuu", c, w, h, kind, 0);
		if (strcmp(how, "again") == 0)
			send_it(b, 3, "uuuuu", d, w, h, kind, 0);
		how -= 5;
	} else {
		fprintf(stderr, "what is \"%s\"?\n", how);
		exit(1);
	}
	listen_for(1000);
	say("%s: %s", how, refused && ended ? "refused" : "FINE?");
}

/* Mostly right requests with things that exist, in an order that makes no
 * sense: this gets further than pure noise. */
static void
nonsense(unsigned seed, int count)
{
	uint32_t made[64] = { COMPOSITOR, SUBCOMPOSITOR, SHM, SEAT, DATA, BASE,
	    DECOR, POINTER, KEYBOARD, DEVICE, POOL, CARD };
	int n = 12, i, k;

	srandom(seed);
	window("Nonsense");
	listen_for(60);
	for (i = 0; i < count && !ended; i++) {
		uint32_t v[7], on = made[random() % n];
		static const int32_t numbers[] = { 0, 1, 2, 3, 4, 10, 40, 100,
		    -1, -100, 0x7fffffff, INT32_MIN, 65536, 0xffffff };
		char letters[8] = "";
		int what = (int)(random() % 12);

		for (k = 0; k < 7; k++)
			v[k] = random() % 2 ? made[random() % n] :
			    (uint32_t)numbers[random() % 14];
		/* Things to work with */
		if (random() % 3 == 0) {
			uint32_t s, x, t, p;
			int memory = has_card && random() % 4 == 0 ?
			    card_memory(40, 40, 0, false) : -1;

			if (memory >= 0) {
				t = next++;
				send_it(CARD, 1, "u", t);
				send_it(t, 1, "huuuuu", memory, random() % 5 ==
				    0, random() % 5 == 0 ? 4096 : 0, 160, 0, 0);
				close(memory);
				made[n < 60 ? n++ : 12 + random() % 48] = t;
				if (random() % 2) {
					p = next++;
					send_it(t, 3, "uuuuu", p, 40, 40, XRGB,
					    0);
					made[n < 60 ? n++ : 12 + random() %
					    48] = p;
				}
			}

			s = next++;
			x = next++;
			send_it(COMPOSITOR, 0, "u", s);
			made[n < 60 ? n++ : 12 + random() % 48] = s;
			if (random() % 2) {
				send_it(BASE, 2, "uu", x, s);
				made[n < 60 ? n++ : 12 + random() % 48] = x;
				if (random() % 2) {
					t = next++;
					send_it(x, 1, "u", t);
				} else {
					p = next++;
					t = next++;
					send_it(BASE, 1, "u", p);
					send_it(p, 1, "uu", 50, 50);
					send_it(p, 2, "uuuu", 5, 5, 9, 9);
					send_it(x, 2, "uuu", t, xdg, p);
					made[n < 60 ? n++ : 12 + random() %
					    48] = p;
				}
				made[n < 60 ? n++ : 12 + random() % 48] = t;
				send_it(s, 6, "");
				listen_for(5);
			} else {
				send_it(SUBCOMPOSITOR, 1, "uuu", x, s,
				    surface);
				picture(s, 20 + (int)(random() % 90), 30,
				    0x80ff00ff);
			}
			send_it(surface, 6, "");
			continue;
		}
		/* These often make things, mostly with a wrong number, and then
		 * it's over. */
		if (on < NEXT && random() % 12 != 0)
			continue;
		if (on == surface || on < NEXT)
			what %= 3;
		for (k = 0; k < (int)(random() % 7); k++)
			letters[k] = 'u';
		send_it(on, what, letters, v[0], v[1], v[2], v[3], v[4], v[5]);
		if (i % 16 == 0)
			listen_for(1);
	}
}

int
main(int argc, char **argv)
{
	const char *how = argc > 1 ? argv[1] : "good";
	int i;

	if (strcmp(how, "bad") == 0) {
		start();
		bad(argv[2]);
	} else if (strcmp(how, "nonsense") == 0) {
		/* It ends at the first mistake, so many times. */
		for (i = 0; i < atoi(argv[3]); i++) {
			start();
			nonsense((unsigned)(atoi(argv[2]) + i), 400);
			close(fd);
			close(pool_fd);
			next = NEXT;
			ended = refused = false;
			popup = popup_xdg = source = kid = 0;
		}
	} else if (strcmp(how, "deaf") == 0) {
		/* It never reads what it's told, and asks for a lot. */
		start();
		for (i = 0; i < 400000 && !ended; i++)
			send_it(DISPLAY, 0, "u", next++);
		say("deaf: %s", ended ? "refused" : "FINE?");
	} else {
		start();
		card = strcmp(how, "card") == 0;
		if (card && (!has_card || card_kinds == 0)) {
			say("no card");
			return 1;
		}
		window("Way");
		if (strcmp(how, "hang") == 0) {
			listen_for(300);
			for (;;)
				pause();
		}
		if (strcmp(how, "crash") == 0) {
			listen_for(300);
			abort();
		}
		listen_for(-1);
	}
	return 0;
}
