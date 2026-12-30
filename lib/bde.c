/* SPDX-License-Identifier: 0BSD */
/* The app's side of the Bryair Display Protocol: see bde.h for how to use it,
 * and PROTOCOL.md for what goes over the socket. */
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/un.h>

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "bde-wire.h"
#include "bde.h"

enum { MOST_FDS = 64 };

struct bde_window {
	struct bde *b;
	struct bde_window *next;
	struct bde_image image;
	uint32_t id, serial;
	size_t size;		/* of the memory */
	int w, h;
	bool ready;		/* it's our turn */
	bool wanted;		/* there's something to draw */
	bool fresh;
	int x0, y0, x1, y1;	/* the part that's different */
	bool part;
	void *data;
};

struct bde {
	int fd;
	bool ended, opened;
	struct bde_window *windows, *drawing;
	uint32_t ids;
	uint8_t in[WIRE_MOST + 4];
	size_t at, end;
	int fds[MOST_FDS], nfds;
	struct bde_look look;
	bool looked;
	char *pasted, *picked;
	size_t npasted;
	bool whole;		/* pasted was given out */
	uint32_t *out;		/* a message being put together */
	size_t nout, room;	/* in 32-bit words */
};

int64_t
bde_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

/* ---- Sending ---- */

static uint32_t *
more(struct bde *b, size_t words)
{
	uint32_t *p = b->out;
	size_t room = b->room > 0 ? b->room : 64;

	while (room < b->nout + words)
		room *= 2;
	if (room != b->room) {
		p = realloc(b->out, room * 4);
		if (p == NULL) {
			b->ended = true;
			return NULL;
		}
		b->out = p;
		b->room = room;
	}
	p = b->out + b->nout;
	b->nout += words;
	return p;
}

static void
put(struct bde *b, uint32_t v)
{
	uint32_t *p = more(b, 1);

	if (p != NULL)
		*p = v;
}

static void
put_text(struct bde *b, const char *s, size_t n)
{
	size_t words = (n + 3) / 4;
	uint32_t *p;

	put(b, (uint32_t)n);
	if (words == 0 || (p = more(b, words)) == NULL)
		return;
	p[words - 1] = 0;
	memcpy(p, s, n);
}

/* Not longer than this, and not cut inside of a character. */
static size_t
fits(const char *s, size_t most)
{
	size_t n = strlen(s);

	if (n <= most)
		return n;
	for (n = most; n > 0 && ((unsigned char)s[n] & 0xc0) == 0x80; n--)
		;
	return n;
}

static void
begin(struct bde *b)
{
	b->nout = 0;
	more(b, 2);
}

static void
finish(struct bde *b, uint16_t what, uint32_t window)
{
	struct wire_head head = { (uint16_t)(b->nout * 4), what, window };
	size_t sent = 0;

	if (b->ended)
		return;
	memcpy(b->out, &head, sizeof(head));
	while (sent < b->nout * 4) {
		ssize_t n = send(b->fd, (char *)b->out + sent, b->nout * 4 -
		    sent, MSG_NOSIGNAL);

		if (n < 0 && errno == EINTR)
			continue;
		if (n <= 0) {
			b->ended = true;
			return;
		}
		sent += n;
	}
}

static void
simple(struct bde *b, uint16_t what, uint32_t window, uint32_t v)
{
	begin(b);
	put(b, v);
	finish(b, what, window);
}

/* ---- The connection ---- */

struct bde *
bde_connect(const char *name)
{
	const char *path = getenv("BDE_SOCKET");
	struct sockaddr_un a = { .sun_family = AF_UNIX };
	struct bde *b;
	int err;

	if (path == NULL || strlen(path) >= sizeof(a.sun_path)) {
		errno = path == NULL ? ENOENT : ENAMETOOLONG;
		return NULL;
	}
	strcpy(a.sun_path, path);
	b = calloc(1, sizeof(*b));
	if (b == NULL)
		return NULL;
	b->fd = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
	if (b->fd < 0 || connect(b->fd, (struct sockaddr *)&a, sizeof(a)) <
	    0) {
		err = errno;
		if (b->fd >= 0)
			close(b->fd);
		free(b);
		errno = err;
		return NULL;
	}
	/* Something to go by until the desktop has told. */
	b->look = (struct bde_look){ 0, 0xff2f74d0, 0xffffffff, 0xfff1f4f7,
	    0xff202428, 0xff6a737c, 0xffb8c0c8, 0xffdde8f6, 0xffffffff,
	    0xfff8f9fa, 0xffe4e8eb, 0xfffafbfb, 0xffd0d5d9, 0xff8a939b, 2 };
	begin(b);
	put(b, WIRE_VERSION);
	put_text(b, name, fits(name, 60));
	finish(b, WIRE_HELLO, 0);
	return b;
}

int
bde_fd(struct bde *b)
{
	return b->fd;
}

const struct bde_look *
bde_look(struct bde *b)
{
	return &b->look;
}

static struct bde_window *
window_of(struct bde *b, uint32_t id)
{
	struct bde_window *w;

	for (w = b->windows; w != NULL && w->id != id; w = w->next)
		;
	return w;
}

static void
window_free(struct bde_window *w)
{
	struct bde_window **p = &w->b->windows;

	while (*p != w)
		p = &(*p)->next;
	*p = w->next;
	if (w->b->drawing == w)
		w->b->drawing = NULL;
	if (w->image.px != NULL)
		munmap(w->image.px, w->size);
	free(w);
}

void
bde_disconnect(struct bde *b)
{
	if (b == NULL)
		return;
	while (b->windows != NULL)
		bde_close(b->windows);
	while (b->nfds > 0)
		close(b->fds[--b->nfds]);
	close(b->fd);
	free(b->pasted);
	free(b->picked);
	free(b->out);
	free(b);
}

/* ---- Windows ---- */

struct bde_window *
bde_open(struct bde *b, const char *title, int w, int h, unsigned flags)
{
	struct bde_window *n = calloc(1, sizeof(*n));

	if (n == NULL)
		return NULL;
	n->b = b;
	n->id = ++b->ids;
	n->w = w < 1 ? 1 : w;
	n->h = h < 1 ? 1 : h;
	n->next = b->windows;
	b->windows = n;
	b->opened = true;
	begin(b);
	put(b, (uint32_t)n->w);
	put(b, (uint32_t)n->h);
	put(b, flags & BDE_FIXED ? WIRE_FIXED : 0);
	put_text(b, title, fits(title, 120));
	finish(b, WIRE_OPEN, n->id);
	return n;
}

void
bde_close(struct bde_window *w)
{
	begin(w->b);
	finish(w->b, WIRE_CLOSE, w->id);
	window_free(w);
}

void
bde_title(struct bde_window *w, const char *title)
{
	begin(w->b);
	put_text(w->b, title, fits(title, 120));
	finish(w->b, WIRE_TITLE, w->id);
}

void
bde_least(struct bde_window *w, int width, int height)
{
	begin(w->b);
	put(w->b, width < 1 ? 1 : (uint32_t)width);
	put(w->b, height < 1 ? 1 : (uint32_t)height);
	finish(w->b, WIRE_LEAST, w->id);
}

struct bde *
bde_of(struct bde_window *w)
{
	return w->b;
}

int
bde_width(struct bde_window *w)
{
	return w->w;
}

int
bde_height(struct bde_window *w)
{
	return w->h;
}

void
bde_set(struct bde_window *w, void *data)
{
	w->data = data;
}

void *
bde_get(struct bde_window *w)
{
	return w->data;
}

void
bde_redraw(struct bde_window *w)
{
	w->wanted = true;
}

void
bde_only(struct bde_window *w, int x, int y, int width, int height)
{
	if (width <= 0 || height <= 0)
		width = height = 0;
	if (!w->part) {
		w->x0 = x;
		w->y0 = y;
		w->x1 = x + width;
		w->y1 = y + height;
	} else {
		w->x0 = x < w->x0 ? x : w->x0;
		w->y0 = y < w->y0 ? y : w->y0;
		w->x1 = x + width > w->x1 ? x + width : w->x1;
		w->y1 = y + height > w->y1 ? y + height : w->y1;
	}
	w->part = true;
}

void
bde_pointer(struct bde_window *w, int pointer)
{
	simple(w->b, WIRE_POINTER, w->id, (uint32_t)pointer);
}

void
bde_menu(struct bde_window *w, const struct bde_item *items, int n)
{
	struct bde *b = w->b;
	int i;

	begin(b);
	put(b, (uint32_t)n);
	for (i = 0; i < n; i++) {
		const char *label = items[i].label != NULL ? items[i].label :
		    "", *hint = items[i].hint != NULL ? items[i].hint : "";

		put(b, (uint32_t)items[i].command);
		put(b, (items[i].off ? WIRE_OFF : 0) | (items[i].checked ?
		    WIRE_CHECKED : 0) | (items[i].label == NULL ? WIRE_LINE :
		    0));
		put_text(b, label, fits(label, 60));
		put_text(b, hint, fits(hint, 20));
	}
	finish(b, WIRE_MENU, w->id);
}

void
bde_notice(struct bde *b, const char *text)
{
	begin(b);
	put_text(b, text, fits(text, 400));
	finish(b, WIRE_NOTICE, 0);
}

void
bde_copy(struct bde_window *w, const char *text)
{
	size_t left = strlen(text), n;

	do {
		n = left > WIRE_PIECE ? WIRE_PIECE : left;
		left -= n;
		begin(w->b);
		put(w->b, left > 0);
		put_text(w->b, text, n);
		finish(w->b, WIRE_COPY, w->id);
		text += n;
	} while (left > 0);
}

void
bde_paste(struct bde_window *w)
{
	begin(w->b);
	finish(w->b, WIRE_PASTE, w->id);
}

static void
pick(struct bde_window *w, bool save, const char *name, const char *endings)
{
	begin(w->b);
	put(w->b, save);
	put_text(w->b, name, strlen(name) < PATH_MAX ? strlen(name) : 0);
	put_text(w->b, endings, fits(endings, 120));
	finish(w->b, WIRE_PICK, w->id);
}

void
bde_pick_open(struct bde_window *w, const char *endings)
{
	pick(w, false, "", endings);
}

void
bde_pick_save(struct bde_window *w, const char *name, const char *endings)
{
	pick(w, true, name, endings);
}

/* ---- What comes from the desktop ---- */

static bool
read_more(struct bde *b)
{
	union {
		struct cmsghdr head;
		char room[CMSG_SPACE(16 * sizeof(int))];
	} control;
	struct iovec part;
	struct msghdr m = { .msg_iov = &part, .msg_iovlen = 1,
	    .msg_control = control.room, .msg_controllen =
	    sizeof(control.room) };
	struct cmsghdr *h;
	ssize_t n;

	memmove(b->in, b->in + b->at, b->end - b->at);
	b->end -= b->at;
	b->at = 0;
	part.iov_base = b->in + b->end;
	part.iov_len = sizeof(b->in) - b->end;
	n = recvmsg(b->fd, &m, MSG_DONTWAIT | MSG_CMSG_CLOEXEC);
	if (n < 0)
		return errno == EAGAIN || errno == EWOULDBLOCK || errno ==
		    EINTR;
	for (h = CMSG_FIRSTHDR(&m); h != NULL; h = CMSG_NXTHDR(&m, h)) {
		size_t i, count;

		if (h->cmsg_level != SOL_SOCKET || h->cmsg_type != SCM_RIGHTS)
			continue;
		count = (h->cmsg_len - CMSG_LEN(0)) / sizeof(int);
		for (i = 0; i < count; i++) {
			int fd;

			memcpy(&fd, CMSG_DATA(h) + i * sizeof(int),
			    sizeof(int));
			if (b->nfds < MOST_FDS)
				b->fds[b->nfds++] = fd;
			else
				close(fd);
		}
	}
	b->end += n;
	return n > 0;
}

static void
picture(struct bde *b, struct bde_window *w, const uint32_t *v)
{
	size_t size = (size_t)v[3] * v[2];
	void *px;
	int fd;

	if (b->nfds == 0) {
		b->ended = true;
		return;
	}
	fd = b->fds[0];
	memmove(b->fds, b->fds + 1, --b->nfds * sizeof(int));
	if (w == NULL) {		/* closed in the meantime */
		close(fd);
		return;
	}
	px = mmap(NULL, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0);
	close(fd);
	if (px == MAP_FAILED) {
		b->ended = true;
		return;
	}
	if (w->image.px != NULL)
		munmap(w->image.px, w->size);
	w->size = size;
	w->serial = v[0];
	w->image.px = px;
	w->image.w = w->w = (int)v[1];
	w->image.h = w->h = (int)v[2];
	w->image.stride = (int)v[3] / 4;
	w->ready = w->wanted = w->fresh = true;
	w->part = false;
}

/* True if the app should know of it. */
static bool
handle(struct bde *b, const struct wire_head *head, const uint32_t *v, int n,
    struct bde_event *e)
{
	struct bde_window *w = window_of(b, head->window);
	uint32_t colors[sizeof(struct bde_look) / 4];
	size_t i, length;
	char *p;

	/* What has fewer values than it should isn't for us. */
#define NEEDS(count) do { if (n < (count)) return false; } while (0)
	e->window = w;
	switch (head->what) {
	case WIRE_LOOK:
		NEEDS(1);
		memcpy(colors, &b->look, sizeof(colors));
		for (i = 0; i < sizeof(colors) / 4 && i < v[0] && (int)i + 1 <
		    n; i++)
			colors[i] = v[i + 1];
		memcpy(&b->look, colors, sizeof(colors));
		for (w = b->windows; w != NULL; w = w->next)
			w->wanted = true;
		e->type = BDE_LOOK;
		e->window = NULL;
		/* The first one isn't news. */
		if (!b->looked) {
			b->looked = true;
			return false;
		}
		return true;
	case WIRE_PING:
		NEEDS(1);
		simple(b, WIRE_PONG, 0, v[0]);
		return false;
	case WIRE_PICTURE:
		NEEDS(4);
		picture(b, w, v);
		return false;
	case WIRE_ERROR:
		b->ended = true;
		return false;
	}
	if (w == NULL)
		return false;
	switch (head->what) {
	case WIRE_READY:
		NEEDS(1);
		if (v[0] == w->serial)
			w->ready = true;
		return false;
	case WIRE_CLOSING:
	case WIRE_GONE:		/* it couldn't be opened */
		e->type = BDE_CLOSE;
		return true;
	case WIRE_FOCUS:
		NEEDS(1);
		e->type = v[0] ? BDE_FOCUS : BDE_FOCUS_LOST;
		return true;
	case WIRE_KEY:
		NEEDS(4);
		e->type = v[0] ? BDE_KEY : BDE_KEY_UP;
		e->repeats = v[0] == 2;
		e->key = v[1];
		e->plain = v[2];
		e->mods = v[3];
		return true;
	case WIRE_MOUSE:
		NEEDS(8);
		if (v[0] > 4)
			return false;
		e->type = BDE_MOUSE_DOWN + v[0];
		e->x = (int)v[1];
		e->y = (int)v[2];
		e->button = (int)v[3];
		e->wheel = (int)v[4] / 256.0f;
		e->clicks = (int)v[5];
		e->mods = v[6];
		e->held = v[7] != 0;
		return true;
	case WIRE_CHOSEN:
		NEEDS(1);
		e->type = BDE_CHOSEN;
		e->command = (int)v[0];
		return true;
	case WIRE_PICKED:
		NEEDS(1);
		length = v[0];
		if (length > (size_t)(n - 1) * 4)
			return false;
		p = realloc(b->picked, length + 1);
		if (p == NULL)
			return false;
		b->picked = p;
		memcpy(p, v + 1, length);
		p[length] = '\0';
		e->type = BDE_PICKED;
		e->text = length > 0 ? p : NULL;
		return true;
	case WIRE_PASTED:
		NEEDS(2);
		length = v[1];
		if (length > (size_t)(n - 2) * 4)
			return false;
		if (b->whole) {
			b->whole = false;
			b->npasted = 0;
		}
		p = realloc(b->pasted, b->npasted + length + 1);
		if (p == NULL)
			return false;
		b->pasted = p;
		memcpy(p + b->npasted, v + 2, length);
		b->npasted += length;
		p[b->npasted] = '\0';
		if (v[0])
			return false;
		b->whole = true;
		e->type = BDE_PASTED;
		e->text = p;
		return true;
	}
	return false;		/* from a later version */
#undef NEEDS
}

static bool
from_queue(struct bde *b, struct bde_event *e)
{
	while (!b->ended && b->end - b->at >= sizeof(struct wire_head)) {
		uint32_t v[WIRE_MOST / 4];
		struct wire_head head;

		memcpy(&head, b->in + b->at, sizeof(head));
		if (head.size < sizeof(head) || head.size % 4 != 0) {
			b->ended = true;
			return false;
		}
		if (b->end - b->at < head.size)
			return false;
		memcpy(v, b->in + b->at + sizeof(head), head.size -
		    sizeof(head));
		b->at += head.size;
		if (handle(b, &head, v, (int)(head.size - sizeof(head)) / 4,
		    e))
			return true;
	}
	return false;
}

/* What the app has drawn goes to the desktop. */
static void
drawn(struct bde *b)
{
	struct bde_window *w = b->drawing;

	b->drawing = NULL;
	if (w == NULL)
		return;
	if (!w->part) {
		w->x0 = w->y0 = 0;
		w->x1 = w->w;
		w->y1 = w->h;
	}
	w->x0 = w->x0 < 0 ? 0 : w->x0 > w->w ? w->w : w->x0;
	w->y0 = w->y0 < 0 ? 0 : w->y0 > w->h ? w->h : w->y0;
	w->x1 = w->x1 < w->x0 ? w->x0 : w->x1 > w->w ? w->w : w->x1;
	w->y1 = w->y1 < w->y0 ? w->y0 : w->y1 > w->h ? w->h : w->y1;
	w->part = false;
	begin(b);
	put(b, w->serial);
	put(b, (uint32_t)w->x0);
	put(b, (uint32_t)w->y0);
	put(b, (uint32_t)(w->x1 - w->x0));
	put(b, (uint32_t)(w->y1 - w->y0));
	finish(b, WIRE_DRAWN, w->id);
}

bool
bde_next(struct bde *b, struct bde_event *e, int ms)
{
	int64_t until = bde_ms() + ms;

	drawn(b);
	for (;;) {
		struct pollfd p = { b->fd, POLLIN, 0 };
		struct bde_window *w;
		int wait = -1;

		*e = (struct bde_event){ .type = BDE_NOTHING };
		if (from_queue(b, e))
			return true;
		*e = (struct bde_event){ .type = BDE_NOTHING };
		if (b->ended || (b->opened && b->windows == NULL))
			return false;
		/* What's to be drawn waits until all that has come is known. */
		for (w = b->windows; w != NULL && !(w->ready && w->wanted);
		    w = w->next)
			;
		if (w != NULL && poll(&p, 1, 0) <= 0) {
			w->ready = w->wanted = false;
			b->drawing = w;
			e->type = BDE_DRAW;
			e->window = w;
			e->image = &w->image;
			e->fresh = w->fresh;
			w->fresh = false;
			return true;
		}
		if (ms >= 0) {
			int64_t left = until - bde_ms();

			wait = left < 0 ? 0 : left > INT_MAX ? INT_MAX :
			    (int)left;
		}
		p.revents = 0;
		switch (poll(&p, 1, wait)) {
		case 0:
			return true;
		case -1:
			if (errno == EINTR)
				return true;	/* the app may want to know */
			b->ended = true;
			break;
		default:
			if (!read_more(b))
				b->ended = true;
		}
	}
}
