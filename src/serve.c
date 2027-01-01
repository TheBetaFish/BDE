/* SPDX-License-Identifier: 0BSD */
/* A Wayland server, written from the protocol's public description: the
 * connections, the objects that programs have, and everything about them that
 * can't be seen. What's seen is in surfaces.c.
 *
 * Nothing that comes from there is trusted. Every message is checked against
 * the table below before anything looks at it. */
#include <sys/mman.h>
#include <sys/socket.h>

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "clients.h"
#include "keymap.h"
#include "keys.h"
#include "serve.h"
#include "serve-in.h"

enum { MESSAGE_MOST = 65536, OBJECTS_MOST = 1 << 18,
	TEXT_MOST = 16 << 20, MIMES = 48 };
#define OURS 0xff000000u	/* numbers from here on are given by us */

struct peer *peers[SERVE_PEERS];
static int listener = -1;
static char path[96];
static uint32_t serial;

/* Something that was copied, and the kinds of data it can be had as */
struct source {
	int n;
	char *mime[MIMES];
};
static struct object *selection;	/* their source, or NULL: our text */
static unsigned selected;		/* counts what was copied */
static bool from_them;

/* Data on its way to or from a program, which may take its time */
static struct pipe {
	int fd;				/* 0 is none */
	bool in;
	char *data;
	size_t n, at, room;
	unsigned selected;
} pipes[SERVE_PIPES];

static const char *const text_kinds[] = { "text/plain;charset=utf-8",
	"UTF8_STRING", "text/plain", "TEXT", "STRING" };
enum { TEXT_KINDS = sizeof(text_kinds) / sizeof(*text_kinds) };

/* ---- What can be asked for ---- */

/* The arguments of every request. Small letters as in event(), and n is the
 * number for a new object. Capital letters are objects of one type. A question
 * mark is before what may be missing. */
#define MOST_REQUESTS 14
static const char *const requests[T_COUNT][MOST_REQUESTS + 1] = {
	[T_DISPLAY] = { "n", "n" },
	[T_REGISTRY] = { "usun" },
	[T_COMPOSITOR] = { "n", "n" },
	[T_REGION] = { "", "iiii", "iiii" },
	[T_SURFACE] = { "", "?Bii", "iiii", "n", "?R", "?R", "", "i", "i",
	    "iiii", "ii" },
	[T_SHM] = { "nhi" },
	[T_POOL] = { "niiiiu", "", "i" },
	[T_BUFFER] = { "" },
	[T_SEAT] = { "n", "n", "n", "" },
	[T_POINTER] = { "u?Sii", "" },
	[T_KEYBOARD] = { "" },
	[T_TOUCH] = { "" },
	[T_OUTPUT] = { "" },
	[T_SUBCOMPOSITOR] = { "", "nSS" },
	[T_SUBSURFACE] = { "", "ii", "S", "S", "", "" },
	[T_DATA_MANAGER] = { "n", "nQ" },
	[T_DATA_DEVICE] = { "?DS?Su", "?Du", "" },
	[T_DATA_SOURCE] = { "s", "", "u" },
	[T_DATA_OFFER] = { "u?s", "sh", "", "", "uu" },
	[T_WM_BASE] = { "", "n", "nS", "u" },
	[T_POSITIONER] = { "", "ii", "iiii", "u", "u", "u", "ii", "", "ii",
	    "u" },
	[T_XDG_SURFACE] = { "", "n", "n?XL", "iiii", "u" },
	[T_TOPLEVEL] = { "", "?T", "s", "s", "Quii", "Qu", "Quu", "ii", "ii",
	    "", "", "?O", "", "" },
	[T_POPUP] = { "", "Qu", "Lu" },
	[T_DECORATIONS] = { "", "nT" },
	[T_DECORATION] = { "", "u", "" },
	[T_SHAPES] = { "", "nP", "nu" },
	[T_SHAPE_DEVICE] = { "", "uu" },
	[T_KDE_DECORATIONS] = { "nS" },
	[T_KDE_DECORATION] = { "", "u" },
	[T_CARD_BUFFERS] = { "", "n", "n", "nS" },
	[T_CARD_PARAMS] = { "", "huuuuu", "iiuu", "niiuu" },
	[T_CARD_FEEDBACK] = { "" },
};

static enum type
letter_type(char c)
{
	return c == 'B' ? T_BUFFER : c == 'R' ? T_REGION : c == 'S' ?
	    T_SURFACE : c == 'Q' ? T_SEAT : c == 'D' ? T_DATA_SOURCE : c ==
	    'X' ? T_XDG_SURFACE : c == 'L' ? T_POSITIONER : c == 'T' ?
	    T_TOPLEVEL : c == 'O' ? T_OUTPUT : c == 'P' ? T_POINTER : T_NONE;
}

/* What every program is offered when it connects */
static const struct {
	const char *name;
	int version;
	enum type type;
} globals[] = {
	{ "wl_compositor", 5, T_COMPOSITOR },
	{ "wl_subcompositor", 1, T_SUBCOMPOSITOR }, { "wl_shm", 1, T_SHM },
	{ "wl_seat", 5, T_SEAT }, { "wl_output", 4, T_OUTPUT },
	{ "wl_data_device_manager", 3, T_DATA_MANAGER },
	{ "xdg_wm_base", 5, T_WM_BASE },
	{ "zxdg_decoration_manager_v1", 1, T_DECORATIONS },
	{ "wp_cursor_shape_manager_v1", 1, T_SHAPES },
	{ "org_kde_kwin_server_decoration_manager", 1, T_KDE_DECORATIONS },
	{ "zwp_linux_dmabuf_v1", 4, T_CARD_BUFFERS },
};
enum { GLOBALS = sizeof(globals) / sizeof(*globals) };

/* 0 if it isn't offered now. The last version tells which graphics card it is,
 * so that has to be known. */
static int
global_version(int i)
{
	const struct kind *kinds;

	if (globals[i].type == T_CARD_BUFFERS)
		return gpu_kinds(&kinds) == 0 ? 0 : gpu_device() == 0 ? 3 : 4;
	return globals[i].version;
}

uint32_t
serial_next(void)
{
	return ++serial;
}

uint32_t
serial_now(void)
{
	return serial;
}

/* ---- Sending ---- */

static void
event_list(struct object *o, int what, const char *letters, va_list ap)
{
	struct link *l;
	uint32_t head[2], v;
	size_t start, n;
	const char *c, *s;
	int fd = -1;

	if (o == NULL)
		return;
	l = &o->peer->link;
	start = l->nout;
	head[0] = o->id;
	head[1] = 0;
	/* All of it has to fit, so that no message is ever cut in two. */
	if (!link_room(l, MESSAGE_MOST)) {
		/* A file has to be closed all the same. */
		for (c = letters; *c != '\0'; c++) {
			if (*c == 'h')
				close(va_arg(ap, int));
			else if (*c == 'f')
				(void)va_arg(ap, double);
			else if (*c == 's' || *c == 'o')
				(void)va_arg(ap, void *);
			else if (*c == 'a') {
				(void)va_arg(ap, int);
				(void)va_arg(ap, void *);
			} else
				(void)va_arg(ap, uint32_t);
		}
		return;
	}
	n = start + 8;
	for (c = letters; *c != '\0'; c++) {
		if (*c == 's') {
			s = va_arg(ap, const char *);
			v = (uint32_t)strlen(s) + 1;
			if (v > 4096)
				v = 1;	/* never happens with ours */
			memcpy(l->out + n, &v, 4);
			memset(l->out + n + 4, 0, (v + 3) / 4 * 4);
			memcpy(l->out + n + 4, s, v - 1);
			n += 4 + (v + 3) / 4 * 4;
			continue;
		}
		if (*c == 'a') {
			int count = va_arg(ap, int);
			const uint32_t *from = va_arg(ap, const uint32_t *);

			v = (uint32_t)count * 4;
			memcpy(l->out + n, &v, 4);
			if (count > 0)
				memcpy(l->out + n + 4, from, v);
			n += 4 + v;
			continue;
		}
		if (*c == 'h') {
			fd = va_arg(ap, int);
			continue;
		}
		if (*c == 'f')
			v = (uint32_t)(int32_t)(va_arg(ap, double) * 256);
		else if (*c == 'o') {
			const struct object *other = va_arg(ap,
			    const struct object *);

			v = other != NULL ? other->id : 0;
		} else
			v = va_arg(ap, uint32_t);
		memcpy(l->out + n, &v, 4);
		n += 4;
	}
	head[1] = (uint32_t)(n - start) << 16 | (uint32_t)what;
	memcpy(l->out + start, head, 8);
	if (fd >= 0 && !link_file(l, fd)) {
		close(fd);
		return;
	}
	l->nout = n;
}

void
event(struct object *o, int what, const char *letters, ...)
{
	va_list ap;

	va_start(ap, letters);
	event_list(o, what, letters, ap);
	va_end(ap);
}

void
event_all(struct peer *p, enum type type, int since, int what,
    const char *letters, ...)
{
	uint32_t i;
	va_list ap;

	for (i = 1; p != NULL && i < p->nobjects; i++) {
		struct object *o = p->objects[i];

		if (o == NULL || o->type != type || o->version < since)
			continue;
		va_start(ap, letters);
		event_list(o, what, letters, ap);
		va_end(ap);
	}
}

void
fail(struct object *o, uint32_t code, const char *why)
{
	struct peer *p = o->peer;

	if (p->link.broken)
		return;
	fprintf(stderr, "bryair-desktop: %s: %s\n", p->name[0] != '\0' ?
	    p->name : "a Wayland app", why);
	event(p->objects[1], 0, "ous", o, code, why);
	link_flush(&p->link);
	p->failed = p->link.broken = true;
}

/* ---- Objects ---- */

struct object *
object_new(struct object *by, uint32_t id, enum type type, void *data)
{
	struct peer *p = by->peer;
	struct object *o;

	/* Numbers are given out without gaps. */
	if (id == 0 || id > p->nobjects || id >= OBJECTS_MOST || (id <
	    p->nobjects && p->objects[id] != NULL)) {
		fail(p->objects[1], 0, "the number of a new object isn't free");
		return NULL;
	}
	if (id == p->nobjects) {
		if (id % 64 == 0) {
			struct object **more = realloc(p->objects, (id + 64) *
			    sizeof(*more));

			if (more == NULL) {
				fail(p->objects[1], 2, "no memory");
				return NULL;
			}
			p->objects = more;
		}
		p->objects[p->nobjects++] = NULL;
	}
	o = calloc(1, sizeof(*o));
	if (o == NULL) {
		fail(p->objects[1], 2, "no memory");
		return NULL;
	}
	*o = (struct object){ .id = id, .type = type, .version = by->version,
	    .peer = p, .data = data };
	p->objects[id] = o;
	return o;
}

void
object_free(struct object *o)
{
	struct peer *p = o->peer;

	if (o->id >= OURS)
		p->offers[o->id - OURS] = NULL;
	else {
		p->objects[o->id] = NULL;
		event(p->objects[1], 1, "u", o->id);
	}
	free(o);
}

static struct object *
object_find(struct peer *p, uint32_t id)
{
	if (id >= OURS)
		return id - OURS < OFFERS ? p->offers[id - OURS] : NULL;
	return id < p->nobjects ? p->objects[id] : NULL;
}

struct area *
area_copy(const struct area *a)
{
	size_t size = sizeof(*a) + (size_t)a->n * sizeof(a->op[0]);
	struct area *copy = malloc(size);

	if (copy != NULL)
		memcpy(copy, a, size);
	return copy;
}

/* ---- Memory that they draw in ---- */

static void
pool_release(struct pool *m)
{
	if (--m->refs > 0)
		return;
	close(m->fd);
	free(m);
}

void
buffer_release(struct buffer *b)
{
	int i;

	/* The object is one of those who need it. */
	if (--b->refs == 1 && b->o != NULL)
		event(b->o, 0, "");
	if (b->refs > 0)
		return;
	if (b->pool != NULL)
		pool_release(b->pool);
	else
		for (i = 0; i < b->share.n; i++)
			close(b->share.fd[i]);
	gpu_forget(b->card);
	free(b);
}

static void
buffer_gone(struct buffer *b)
{
	b->o = NULL;
	buffer_release(b);
}

static void
pool_make(struct object *shm, uint32_t id, int fd, int size)
{
	struct pool *m = calloc(1, sizeof(*m));

	if (m == NULL || size <= 0) {
		free(m);
		close(fd);
		fail(shm, 2, "a pool has no memory");
		return;
	}
	*m = (struct pool){ .fd = fd, .refs = 1, .size = size };
	if (object_new(shm, id, T_POOL, m) == NULL)
		pool_release(m);
}

static void
pool_request(struct object *o, int what, const union arg *a)
{
	struct pool *m = o->data;
	struct buffer *b;

	if (what == 1) {
		pool_release(m);
		object_free(o);
	} else if (what == 2) {
		if (a[0].i < m->size)
			fail(o, 2, "a pool can't get smaller");
		else
			m->size = a[0].i;
	} else {
		int offset = a[1].i, w = a[2].i, h = a[3].i, stride = a[4].i;

		if (a[5].u > 1) {
			fail(o, 0, "this format isn't offered");
			return;
		}
		if (w <= 0 || h <= 0 || w > 16384 || h > 16384 || offset < 0 ||
		    stride < w * 4 || offset + (int64_t)stride * h > m->size) {
			fail(o, 1, "a buffer isn't inside of its pool");
			return;
		}
		b = calloc(1, sizeof(*b));
		if (b == NULL) {
			fail(o, 2, "no memory");
			return;
		}
		*b = (struct buffer){ .pool = m, .refs = 1, .offset = offset,
		    .w = w, .h = h, .stride = stride, .see_through = a[5].u ==
		    0 };
		m->refs++;
		b->o = object_new(o, a[0].u, T_BUFFER, b);
		if (b->o == NULL)
			buffer_release(b);
	}
}

/* ---- Pictures that stay on the graphics card ---- */

struct params {
	struct share share;
	bool used;
};

static int table = -1;			/* a file with all kinds */

void
serve_card(void)
{
	if (table >= 0)
		close(table);
	table = -1;
	surfs_card();
}

static void
params_free(struct params *p)
{
	int i;

	for (i = 0; i < SHARE_PLANES; i++)
		if (p->share.fd[i] >= 0)
			close(p->share.fd[i]);
	free(p);
}

/* What the card can show, and which card it is */
static void
feedback_send(struct object *o)
{
	const struct kind *kinds;
	uint64_t device = gpu_device();
	uint16_t which[2048];
	uint32_t number[2];
	int n = gpu_kinds(&kinds), i, fd;
	size_t size = (size_t)n * sizeof(*kinds);

	if (table < 0) {
		table = memfd_create("bde-kinds", MFD_CLOEXEC |
		    MFD_ALLOW_SEALING);
		if (table < 0 || write(table, kinds, size) != (ssize_t)size) {
			fail(o, 0, "no memory for the kinds of pictures");
			return;
		}
		(void)fcntl(table, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW |
		    F_SEAL_WRITE | F_SEAL_SEAL);
	}
	fd = dup(table);
	if (fd < 0 || n > 2046) {
		fail(o, 0, "too many files are open");
		return;
	}
	for (i = 0; i < n; i++)
		which[i] = (uint16_t)i;
	which[n] = (uint16_t)(n > 0 ? n - 1 : 0);	/* for an odd number */
	memcpy(number, &device, sizeof(number));
	event(o, 1, "hu", fd, (uint32_t)size);
	event(o, 2, "a", 2, number);
	event(o, 4, "a", 2, number);
	event(o, 6, "u", 0);
	event(o, 5, "a", (n + 1) / 2, (const uint32_t *)(const void *)which);
	event(o, 3, "");
	event(o, 0, "");
}

/* What's in the parameters becomes a buffer. */
static void
params_done(struct object *o, uint32_t id, int w, int h, uint32_t format,
    uint32_t flags)
{
	struct params *p = o->data;
	struct object *made;
	struct buffer *b;
	int i, slot;

	if (p->used || p->share.n == 0) {
		fail(o, p->used ? 0 : 3, "a picture on the graphics card "
		    "isn't complete");
		return;
	}
	for (i = 0; i < p->share.n; i++)
		if (p->share.fd[i] < 0) {
			fail(o, 3, "a part of a picture is missing");
			return;
		}
	if (w <= 0 || h <= 0) {
		fail(o, 5, "a picture has no size");
		return;
	}
	b = calloc(1, sizeof(*b));
	if (b == NULL) {
		fail(o->peer->objects[1], 2, "no memory");
		return;
	}
	p->share.w = w;
	p->share.h = h;
	p->share.format = format;
	*b = (struct buffer){ .refs = 1, .w = w, .h = h, .share = p->share };
	p->used = true;
	for (i = 0; i < SHARE_PLANES; i++)
		p->share.fd[i] = -1;	/* they're the buffer's now */
	b->card = flags == 0 ? gpu_import(&b->share) : NULL;
	/* If the card is gone it's no fault of theirs. */
	if (b->card == NULL && (gpu_on() || w > 16384 || h > 16384)) {
		buffer_release(b);
		if (id == 0)
			event(o, 1, "");
		else
			fail(o, 7, "a picture on the graphics card can't be "
			    "used");
		return;
	}
	if (id != 0) {
		b->o = object_new(o, id, T_BUFFER, b);
		if (b->o == NULL)
			buffer_release(b);
		return;
	}
	for (slot = 0; slot < OFFERS && o->peer->offers[slot] != NULL; slot++)
		;
	made = slot < OFFERS ? calloc(1, sizeof(*made)) : NULL;
	if (made == NULL) {
		buffer_release(b);
		event(o, 1, "");
		return;
	}
	*made = (struct object){ .id = OURS + (uint32_t)slot,
	    .type = T_BUFFER, .version = 1, .peer = o->peer, .data = b };
	b->o = o->peer->offers[slot] = made;
	event(o, 0, "o", made);
}

static void
card_request(struct object *o, int what, const union arg *a)
{
	struct params *p;
	struct object *made;
	uint32_t i;

	if (what == 0) {
		if (o->type == T_CARD_PARAMS)
			params_free(o->data);
		object_free(o);
		return;
	}
	if (o->type == T_CARD_BUFFERS && what == 1) {
		p = calloc(1, sizeof(*p));
		if (p == NULL) {
			fail(o->peer->objects[1], 2, "no memory");
			return;
		}
		for (i = 0; i < SHARE_PLANES; i++)
			p->share.fd[i] = -1;
		if (object_new(o, a[0].u, T_CARD_PARAMS, p) == NULL)
			free(p);
		return;
	}
	if (o->type == T_CARD_BUFFERS) {
		made = object_new(o, a[0].u, T_CARD_FEEDBACK, NULL);
		if (made != NULL)
			feedback_send(made);
		return;
	}
	p = o->data;
	if (what != 1) {
		params_done(o, what == 2 ? 0 : a[0].u, a[what - 2].i,
		    a[what - 1].i, a[what].u, a[what + 1].u);
		return;
	}
	i = a[1].u;
	if (p->used || i >= SHARE_PLANES || p->share.fd[i] >= 0) {
		close(a[0].i);
		fail(o, p->used ? 0 : i >= SHARE_PLANES ? 1 : 2, "a part of a "
		    "picture isn't right");
		return;
	}
	p->share.fd[i] = a[0].i;
	p->share.offset[i] = a[2].u;
	p->share.stride[i] = a[3].u;
	p->share.order = (uint64_t)a[4].u << 32 | a[5].u;
	if ((int)i >= p->share.n)
		p->share.n = (int)i + 1;
}

/* ---- Copying and pasting ---- */

static struct pipe *
pipe_new(int fd, bool in)
{
	int i;

	for (i = 0; i < SERVE_PIPES; i++)
		if (pipes[i].fd == 0) {
			pipes[i] = (struct pipe){ .fd = fd, .in = in };
			return &pipes[i];
		}
	close(fd);
	return NULL;
}

static void
pipe_end(struct pipe *p)
{
	close(p->fd);
	free(p->data);
	*p = (struct pipe){ 0 };
}

static void
pipe_step(struct pipe *p)
{
	ssize_t n;

	if (!p->in) {
		n = write(p->fd, p->data + p->at, p->n - p->at);
		if (n > 0)
			p->at += (size_t)n;
		if ((n < 0 && errno != EAGAIN && errno != EINTR) || p->at ==
		    p->n)
			pipe_end(p);
		return;
	}
	if (p->n + 4096 > p->room) {
		size_t room = p->room > 0 ? p->room * 2 : 16384;
		char *more = room <= TEXT_MOST ? realloc(p->data, room) : NULL;

		if (more == NULL) {
			pipe_end(p);
			return;
		}
		p->data = more;
		p->room = room;
	}
	n = read(p->fd, p->data + p->n, p->room - p->n - 1);
	if (n > 0) {
		p->n += (size_t)n;
		return;
	}
	if (n < 0 && (errno == EAGAIN || errno == EINTR))
		return;
	/* All of it is here. It may be too late, though. */
	if (n == 0 && p->n > 0 && p->selected == selected) {
		p->data[p->n] = '\0';
		from_them = true;
		clipboard_set(p->data);
		from_them = false;
		p->data = NULL;
	}
	pipe_end(p);
}

void
selection_send(struct peer *p)
{
	struct object *offer = NULL;
	uint32_t i;
	int k, n = 0, slot;

	if (p == NULL || p->link.broken)
		return;
	for (i = 1; i < p->nobjects; i++) {
		struct object *o = p->objects[i];

		if (o == NULL || o->type != T_DATA_DEVICE)
			continue;
		for (slot = 0; slot < OFFERS && p->offers[slot] != NULL; slot++)
			;
		if (slot == OFFERS || (selection == NULL &&
		    clipboard_get()[0] == '\0')) {
			event(o, 5, "u", 0);
			continue;
		}
		offer = calloc(1, sizeof(*offer));
		if (offer == NULL)
			return;
		*offer = (struct object){ .id = OURS + (uint32_t)slot,
		    .type = T_DATA_OFFER, .version = o->version, .peer = p };
		offer->data = (void *)(uintptr_t)selected;
		p->offers[slot] = offer;
		event(o, 0, "o", offer);
		if (selection != NULL) {
			struct source *s = selection->data;

			n = s->n;
			for (k = 0; k < n; k++)
				event(offer, 0, "s", s->mime[k]);
		} else
			for (k = 0; k < TEXT_KINDS; k++)
				event(offer, 0, "s", text_kinds[k]);
		event(o, 5, "o", offer);
	}
}

/* Somebody pastes. */
static void
offer_receive(struct object *o, const char *mime, int fd)
{
	struct pipe *p;
	int flags, i;

	if ((unsigned)(uintptr_t)o->data != selected) {
		close(fd);	/* there's something newer */
		return;
	}
	if (selection != NULL) {
		event(selection, 1, "sh", mime, fd);
		return;
	}
	for (i = 0; i < TEXT_KINDS && strcmp(mime, text_kinds[i]) != 0; i++)
		;
	flags = i < TEXT_KINDS ? fcntl(fd, F_GETFL) : -1;
	if (flags < 0 || fcntl(fd, F_SETFL, flags | O_NONBLOCK) < 0) {
		close(fd);
		return;
	}
	p = pipe_new(fd, false);
	if (p == NULL)
		return;
	p->data = strdup(clipboard_get());
	p->n = p->data != NULL ? strlen(p->data) : 0;
	pipe_step(p);
}

void
serve_clipboard(void)
{
	if (from_them)
		return;
	selected++;
	if (selection != NULL)
		event(selection, 2, "");
	selection = NULL;
	selection_send(keys_peer());
}

static void
selection_set(struct object *source)
{
	struct source *s;
	struct pipe *p;
	int fds[2], i, k;

	if (source == selection || source == NULL)
		return;
	if (selection != NULL)
		event(selection, 2, "");
	selection = source;
	selected++;
	selection_send(source->peer);
	/* If it's text, our own apps want it, too, and it's still there when
	 * the program isn't any more. */
	s = source->data;
	for (k = 0; k < TEXT_KINDS; k++)
		for (i = 0; i < s->n; i++)
			if (strcmp(s->mime[i], text_kinds[k]) == 0) {
				if (pipe2(fds, O_CLOEXEC | O_NONBLOCK) < 0)
					return;
				/* They may expect that it waits for us. */
				fcntl(fds[1], F_SETFL, 0);
				event(source, 1, "sh", text_kinds[k], fds[1]);
				p = pipe_new(fds[0], true);
				if (p != NULL)
					p->selected = selected;
				return;
			}
}

static void
source_free(struct object *o)
{
	struct source *s = o->data;
	int i;

	if (selection == o) {
		/* What was text is ours now, or on its way. */
		selection = NULL;
	}
	for (i = 0; i < s->n; i++)
		free(s->mime[i]);
	free(s);
}

/* ---- The screen, and what else there's one of ---- */

static void
output_tell(struct object *o)
{
	struct rect m = monitor_main();

	/* Programs only hear about the main one. */
	event(o, 0, "iiiiissi", m.x, m.y, m.w * 265 / 1000, m.h * 265 / 1000,
	    0, "bryairBSD", output.name, 0);
	event(o, 1, "uiii", 3, m.w, m.h, 60000);
	if (o->version >= 4) {
		event(o, 4, "s", "BDE-1");
		event(o, 5, "s", "The screen");
	}
	if (o->version >= 2) {
		event(o, 3, "i", 1);
		event(o, 2, "");
	}
}

void
serve_resized(void)
{
	uint32_t k;
	int i;

	for (i = 0; i < SERVE_PEERS; i++)
		for (k = 1; peers[i] != NULL && k < peers[i]->nobjects; k++)
			if (peers[i]->objects[k] != NULL &&
			    peers[i]->objects[k]->type == T_OUTPUT)
				output_tell(peers[i]->objects[k]);
}

static void
keymap_send(struct object *keyboard)
{
	static char map[KEYMAP_ROOM];
	static const struct layout *made[2];
	static size_t size;
	int fd = memfd_create("bde-keymap", MFD_CLOEXEC | MFD_ALLOW_SEALING);

	if (size == 0 || made[0] != keys_layout(0) || made[1] !=
	    keys_layout(1)) {
		size = keymap_make(map, sizeof(map));
		made[0] = keys_layout(0);
		made[1] = keys_layout(1);
	}
	if (fd < 0 || write(fd, map, size) != (ssize_t)size) {
		if (fd >= 0)
			close(fd);
		fail(keyboard, 2, "no memory for the keys");
		return;
	}
	(void)fcntl(fd, F_ADD_SEALS, F_SEAL_SHRINK | F_SEAL_GROW |
	    F_SEAL_WRITE | F_SEAL_SEAL);
	event(keyboard, 0, "uhu", 1, fd, (uint32_t)size);
	if (keyboard->version >= 4)
		event(keyboard, 5, "ii", settings.repeat_rate,
		    settings.repeat_delay);
}

/* Other keyboard layouts */
void
serve_keymap(void)
{
	uint32_t k;
	int i;

	for (i = 0; i < SERVE_PEERS; i++)
		for (k = 1; peers[i] != NULL && k < peers[i]->nobjects; k++)
			if (peers[i]->objects[k] != NULL &&
			    peers[i]->objects[k]->type == T_KEYBOARD)
				keymap_send(peers[i]->objects[k]);
	mods_changed();
}

static void
registry_bind(struct object *o, const union arg *a)
{
	uint32_t i = a[0].u - 1;
	const struct kind *kinds;
	struct object *made;
	int k, n;

	if (i >= GLOBALS || strcmp(a[1].s, globals[i].name) != 0 || a[2].u ==
	    0 || a[2].u > (uint32_t)globals[i].version) {
		fail(o, 0, "this isn't offered");
		return;
	}
	made = object_new(o, a[3].u, globals[i].type, NULL);
	if (made == NULL)
		return;
	made->version = (int)a[2].u;
	switch (made->type) {
	case T_SHM:
		for (k = 0; k < 2; k++)
			event(made, 0, "u", k);
		break;
	case T_SEAT:
		event(made, 0, "u", 3);
		if (made->version >= 2)
			event(made, 1, "s", "seat0");
		break;
	case T_OUTPUT:
		output_tell(made);
		break;
	case T_KDE_DECORATIONS:
		event(made, 0, "u", 2);
		break;
	case T_CARD_BUFFERS:
		n = made->version < 4 ? gpu_kinds(&kinds) : 0;
		for (k = 0; k < n; k++)
			if (made->version == 3)
				event(made, 1, "uuu", kinds[k].format,
				    (uint32_t)(kinds[k].order >> 32),
				    (uint32_t)kinds[k].order);
			else if (kinds[k].order == 0)
				event(made, 0, "u", kinds[k].format);
		break;
	default:
		break;
	}
}

/* ---- What they say ---- */

static void
region_request(struct object *o, int what, const union arg *a)
{
	struct area *was = o->data, *is;

	if (what == 0) {
		free(was);
		object_free(o);
		return;
	}
	if (was->n >= 1024 || (is = realloc(was, sizeof(*is) + (size_t)(was->n
	    + 1) * sizeof(is->op[0]))) == NULL) {
		fail(o, 2, "an area has too many parts");
		return;
	}
	is->op[is->n].r = (struct rect){ a[0].i, a[1].i, a[2].i, a[3].i };
	is->op[is->n++].add = what == 1;
	o->data = is;
}

static void
source_request(struct object *o, int what, const union arg *a)
{
	struct source *s = o->data;

	if (what == 0 && s->n < MIMES && strlen(a[0].s) < 256) {
		s->mime[s->n] = strdup(a[0].s);
		s->n += s->mime[s->n] != NULL;
	} else if (what == 1) {
		source_free(o);
		object_free(o);
	}
}

/* The things that need so little that they have no function of their own */
static void
small_request(struct object *o, int what, const union arg *a, int fd)
{
	struct object *made;
	void *data;
	uint32_t i;

	switch (o->type) {
	case T_DISPLAY:
		made = object_new(o, a[0].u, what == 0 ? T_CALLBACK :
		    T_REGISTRY, NULL);
		if (made == NULL)
			return;
		if (what == 0) {
			event(made, 0, "u", serial_now());
			object_free(made);
			return;
		}
		for (i = 0; i < GLOBALS; i++)
			if (global_version((int)i) > 0)
				event(made, 0, "usu", i + 1, globals[i].name,
				    global_version((int)i));
		return;
	case T_COMPOSITOR:
		if (what == 0) {
			made = object_new(o, a[0].u, T_SURFACE, NULL);
			if (made != NULL && surf_new(made) == NULL)
				fail(o->peer->objects[1], 2, "no memory");
			return;
		}
		data = calloc(1, sizeof(struct area));
		if (data == NULL || object_new(o, a[0].u, T_REGION, data) ==
		    NULL)
			free(data);
		return;
	case T_SHM:
		pool_make(o, a[0].u, fd, a[2].i);
		return;
	case T_SEAT:
		if (what == 3) {
			object_free(o);
			return;
		}
		made = object_new(o, a[0].u, what == 0 ? T_POINTER : what ==
		    1 ? T_KEYBOARD : T_TOUCH, NULL);
		if (made != NULL && what == 1)
			keymap_send(made);
		return;
	case T_DATA_MANAGER:
		if (what == 1) {
			made = object_new(o, a[0].u, T_DATA_DEVICE, NULL);
			if (made != NULL && keys_peer() == o->peer)
				selection_send(o->peer);
			return;
		}
		data = calloc(1, sizeof(struct source));
		if (data == NULL || object_new(o, a[0].u, T_DATA_SOURCE,
		    data) == NULL)
			free(data);
		return;
	case T_DATA_DEVICE:
		if (what == 2)
			object_free(o);
		else if (what == 1 && keys_peer() == o->peer)
			selection_set(a[0].o);
		else if (a[0].o != NULL && a[0].o != selection)
			/* Dragging things from app to app isn't there yet. */
			event(a[0].o, 2, "");
		return;
	case T_DATA_OFFER:
		if (what == 1)
			offer_receive(o, a[0].s, fd);
		else if (what == 2)
			object_free(o);
		return;
	case T_BUFFER:
		buffer_gone(o->data);
		object_free(o);
		return;
	case T_KEYBOARD: case T_TOUCH: case T_OUTPUT:
		object_free(o);
		return;
	default:
		return;
	}
}

static void
handle(struct object *o, int what, const union arg *a, int fd)
{
	switch (o->type) {
	case T_REGISTRY:
		registry_bind(o, a);
		break;
	case T_REGION:
		region_request(o, what, a);
		break;
	case T_POOL:
		pool_request(o, what, a);
		break;
	case T_DATA_SOURCE:
		source_request(o, what, a);
		break;
	case T_SURFACE:
		surf_request(o, what, a);
		break;
	case T_SUBCOMPOSITOR: case T_SUBSURFACE:
		sub_request(o, what, a);
		break;
	case T_WM_BASE: case T_POSITIONER: case T_XDG_SURFACE: case T_TOPLEVEL:
	case T_POPUP: case T_DECORATIONS: case T_DECORATION:
		shell_request(o, what, a);
		break;
	case T_POINTER:
		pointer_request(o, what, a);
		break;
	case T_SHAPES: case T_SHAPE_DEVICE:
		shape_request(o, what, a);
		break;
	case T_KDE_DECORATIONS: case T_KDE_DECORATION:
		kde_request(o, what, a);
		break;
	case T_CARD_BUFFERS: case T_CARD_PARAMS: case T_CARD_FEEDBACK:
		card_request(o, what, a);
		break;
	default:
		small_request(o, what, a, fd);
	}
}

/* One message. It ends with n words after its head. */
static void
message(struct peer *p, uint32_t id, int what, const uint32_t *w, uint32_t n)
{
	struct object *o = object_find(p, id);
	union arg a[8] = { 0 };
	const char *c;
	uint32_t at = 0;
	int i = 0, fd = -1;
	bool may_miss = false, bad = false;

	if (o == NULL) {
		/* It may be about one that we just took away. */
		if (id < OURS)
			fail(p->objects[1], 0, "there is no such object");
		return;
	}
	if (what >= MOST_REQUESTS || requests[o->type][what] == NULL) {
		fail(p->objects[1], 1, "this object can't do that");
		return;
	}
	for (c = requests[o->type][what]; *c != '\0' && !bad; c++) {
		if (*c == '?') {
			may_miss = true;
			continue;
		}
		if (*c == 'h') {
			if (p->nfds == 0) {
				bad = true;
				break;
			}
			fd = p->fds[0];
			memmove(p->fds, p->fds + 1, (size_t)--p->nfds *
			    sizeof(int));
			a[i++].i = fd;
			continue;
		}
		if (at >= n) {
			bad = true;
			break;
		}
		a[i].u = w[at++];
		if (*c == 's') {
			uint32_t size = a[i].u, words = size / 4 + (size % 4 !=
			    0);
			const char *s = (const char *)(w + at);

			if (size == 0) {
				bad = !may_miss;
				a[i].s = NULL;
			} else if (words > n - at || s[size - 1] != '\0')
				bad = true;
			else {
				a[i].s = s;
				at += words;
			}
		} else if (*c >= 'A' && *c <= 'Z') {
			struct object *other = object_find(p, a[i].u);

			if (a[i].u == 0)
				bad = !may_miss;
			else if (other == NULL || other->type !=
			    letter_type(*c))
				bad = true;
			a[i].o = a[i].u == 0 ? NULL : other;
		}
		may_miss = false;
		i++;
	}
	if (bad) {
		if (fd >= 0)
			close(fd);
		fail(p->objects[1], 1, "a message isn't right");
		return;
	}
	handle(o, what, a, fd);
}

/* Do what they have said, as far as it has come. */
static void
messages(struct peer *p)
{
	size_t at = 0;

	while (!p->link.broken && p->nin - at >= 8) {
		uint32_t head[2], size;
		struct object *o;

		memcpy(head, p->in + at, 8);
		size = head[1] >> 16;
		if (size < 8 || size % 4 != 0) {
			fail(p->objects[1], 1, "a message has an impossible "
			    "size");
			return;
		}
		if (p->nin - at < size)
			break;
		/* A picture is shown when it's finished. All that they say
		 * after it waits as well, so that it stays in order. */
		o = object_find(p, head[0]);
		if (o != NULL && o->type == T_SURFACE && (head[1] & 0xffff) ==
		    6 && (p->fence = surf_fence(o->data)) >= 0)
			break;
		message(p, head[0], (int)(head[1] & 0xffff), (const uint32_t *)
		    (const void *)(p->in + at + 8), size / 4 - 2);
		at += size;
	}
	memmove(p->in, p->in + at, p->nin - at);
	p->nin -= at;
}

static void
receive(struct peer *p)
{
	struct iovec part = { p->in + p->nin, MESSAGE_MOST * 2 - p->nin };
	union {
		struct cmsghdr head;
		char room[CMSG_SPACE(sizeof(int) * 28)];
	} control;
	struct msghdr m = { .msg_iov = &part, .msg_iovlen = 1,
	    .msg_control = &control, .msg_controllen = sizeof(control) };
	struct cmsghdr *c;
	ssize_t n = recvmsg(p->link.fd, &m, MSG_DONTWAIT | MSG_CMSG_CLOEXEC);

	if (n < 0 && (errno == EAGAIN || errno == EINTR))
		return;
	if (n <= 0) {
		p->link.broken = true;
		return;
	}
	for (c = CMSG_FIRSTHDR(&m); c != NULL; c = CMSG_NXTHDR(&m, c)) {
		size_t k, count = (c->cmsg_len - CMSG_LEN(0)) / sizeof(int);

		if (c->cmsg_level != SOL_SOCKET || c->cmsg_type != SCM_RIGHTS)
			continue;
		for (k = 0; k < count; k++) {
			int fd;

			memcpy(&fd, CMSG_DATA(c) + k * sizeof(int),
			    sizeof(int));
			if (p->nfds < 256)
				p->fds[p->nfds++] = fd;
			else {
				close(fd);
				p->link.broken = true;
			}
		}
	}
	p->nin += (size_t)n;
	messages(p);
}

/* ---- Connections ---- */

static void
peer_drop(struct peer *p)
{
	uint32_t i;
	int k;

	p->link.broken = true;
	surfaces_drop(p);
	for (i = 1; i < p->nobjects; i++) {
		struct object *o = p->objects[i];

		if (o == NULL)
			continue;
		switch (o->type) {
		case T_REGION: case T_POSITIONER:
			free(o->data);
			break;
		case T_POOL:
			pool_release(o->data);
			break;
		case T_BUFFER:
			buffer_gone(o->data);
			break;
		case T_DATA_SOURCE:
			source_free(o);
			break;
		case T_CARD_PARAMS:
			params_free(o->data);
			break;
		default:
			break;
		}
		free(o);
	}
	for (k = 0; k < OFFERS; k++) {
		if (p->offers[k] != NULL && p->offers[k]->type == T_BUFFER)
			buffer_gone(p->offers[k]->data);
		free(p->offers[k]);
	}
	for (k = 0; k < p->nfds; k++)
		close(p->fds[k]);
	if (p->failed)
		toast("%s has stopped", p->name[0] != '\0' ? p->name :
		    "An app");
	link_close(&p->link);
	free(p->objects);
	free(p->in);
	for (k = 0; k < SERVE_PEERS; k++)
		if (peers[k] == p)
			peers[k] = NULL;
	free(p);
}

static void
connect_new(void)
{
	int fd = accept4(listener, NULL, NULL, SOCK_CLOEXEC | SOCK_NONBLOCK);
	struct peer *p;
	int i;

	if (fd < 0)
		return;
	for (i = 0; i < SERVE_PEERS && peers[i] != NULL; i++)
		;
	p = i < SERVE_PEERS ? calloc(1, sizeof(*p)) : NULL;
	if (p == NULL) {
		close(fd);
		return;
	}
	p->link.fd = fd;
	p->fence = -1;
	p->in = malloc(MESSAGE_MOST * 2);
	p->objects = calloc(64, sizeof(*p->objects));
	if (p->objects != NULL)
		p->objects[1] = calloc(1, sizeof(struct object));
	if (p->in == NULL || p->objects == NULL || p->objects[1] == NULL) {
		free(p->objects);
		free(p->in);
		free(p);
		close(fd);
		return;
	}
	*p->objects[1] = (struct object){ .id = 1, .type = T_DISPLAY,
	    .version = 1, .peer = p };
	p->nobjects = 2;
	peers[i] = p;
}

void
serve_start(void)
{
	if (clients_folder()[0] == '\0')
		return;
	snprintf(path, sizeof(path), "%s/wayland", clients_folder());
	listener = link_listen(path);
	if (listener < 0) {
		fprintf(stderr, "bryair-desktop: Wayland apps can't connect: "
		    "%s\n", strerror(errno));
		path[0] = '\0';
		return;
	}
	/* So that what's started here comes here. Without the third and the
	 * fourth, some look for X11 first. */
	setenv("WAYLAND_DISPLAY", path, 1);
	setenv("XDG_SESSION_TYPE", "wayland", 1);
	setenv("ELECTRON_OZONE_PLATFORM_HINT", "auto", 0);
	setenv("QT_QPA_PLATFORM", "wayland;xcb", 0);
}

void
serve_stop(void)
{
	int i;

	for (i = 0; i < SERVE_PEERS; i++)
		if (peers[i] != NULL)
			peer_drop(peers[i]);
	for (i = 0; i < SERVE_PIPES; i++)
		if (pipes[i].fd != 0)
			pipe_end(&pipes[i]);
	if (listener >= 0)
		close(listener);
	listener = -1;
	if (table >= 0)
		close(table);
	table = -1;
	if (path[0] != '\0')
		unlink(path);
	path[0] = '\0';
}

int
serve_fds(struct pollfd *fds)
{
	int i, n = 0;

	for (i = 0; i < SERVE_PEERS; i++) {
		struct peer *p = peers[i];

		if (p == NULL)
			continue;
		link_flush(&p->link);
		if (p->link.broken) {
			peer_drop(p);
			continue;
		}
		fds[n++] = (struct pollfd){ p->link.fd, (short)((p->fence < 0 ?
		    POLLIN : 0) | (p->link.nout > 0 ? POLLOUT : 0)), 0 };
		if (p->fence >= 0)
			fds[n++] = (struct pollfd){ p->fence, POLLIN, 0 };
	}
	for (i = 0; i < SERVE_PIPES; i++)
		if (pipes[i].fd != 0)
			fds[n++] = (struct pollfd){ pipes[i].fd, pipes[i].in ?
			    POLLIN : POLLOUT, 0 };
	if (listener >= 0)
		fds[n++] = (struct pollfd){ listener, POLLIN, 0 };
	return n;
}

void
serve_dispatch(const struct pollfd *fds, int n)
{
	int i, k;

	for (i = 0; i < n; i++) {
		if (fds[i].revents == 0)
			continue;
		if (fds[i].fd == listener) {
			connect_new();
			continue;
		}
		for (k = 0; k < SERVE_PEERS; k++)
			if (peers[k] != NULL && (peers[k]->link.fd ==
			    fds[i].fd || peers[k]->fence == fds[i].fd))
				break;
		if (k < SERVE_PEERS && peers[k]->fence == fds[i].fd) {
			peers[k]->fence = -1;
			messages(peers[k]);
			continue;
		}
		if (k < SERVE_PEERS) {
			if (peers[k]->fence >= 0 && (fds[i].revents &
			    ~POLLOUT))
				peers[k]->link.broken = true;
			else if (fds[i].revents & ~POLLOUT)
				receive(peers[k]);
			continue;
		}
		for (k = 0; k < SERVE_PIPES; k++)
			if (pipes[k].fd == fds[i].fd) {
				pipe_step(&pipes[k]);
				break;
			}
	}
}
