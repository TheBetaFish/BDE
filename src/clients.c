/* SPDX-License-Identifier: 0BSD */
/* Windows of other programs. They talk to us through a socket, and draw in
 * memory that we made and lent to them. PROTOCOL.md has the messages.
 *
 * Nothing that comes from there is trusted. It may be wrong, incomplete, too
 * much or never come, and none of it may stop the desktop. */
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>

#ifdef __FreeBSD__
#include <sys/ucred.h>
#endif

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "../lib/bde-wire.h"
#include "clients.h"
#include "shell.h"

enum { MOST_WINDOWS = 32, MOST_FDS = 64, QUEUE_MOST = 32 << 20,
	TEXT_MOST = 16 << 20, PATIENCE = 4000 };

struct client {
	int fd;
	char name[64];
	bool greeted, broken;
	uint8_t in[WIRE_MOST + 4];
	size_t nin;
	uint8_t *out;		/* what's still to be sent */
	size_t nout, room, sent;
	size_t last_move;	/* where the last message is, if it's a move
				 * of the mouse; or 0 */
	unsigned move_window;
	struct {
		size_t at;	/* goes along with this byte */
		int fd;
	} fds[MOST_FDS];
	int nfds;
	uint32_t pinged, ponged;
	char *copied;		/* the pieces so far */
	size_t ncopied;
	struct remote *windows;
	int nwindows;
};

/* A window's other half */
struct remote {
	struct client *client;	/* NULL once it's gone */
	struct remote *next;	/* the client's others */
	struct window *window;
	uint32_t id;		/* the app's number for it */
	uint32_t serial;
	uint32_t *px;		/* the memory they draw in */
	size_t size;
	int w, h, stride;	/* stride in pixels */
	struct surface *front;	/* the last thing that was finished */
	bool drawing;		/* it's their turn */
	bool blank;		/* they haven't drawn on it yet */
	bool stale;		/* the size has changed since */
	bool owed;		/* tell them once it's on the screen */
	unsigned picker;	/* the window where they pick a file */
	uint32_t asked;		/* the ping that went with "please close" */
	int64_t ask_at;
};

static struct client *clients[MAXCLIENTS];
static int listener = -1;
static char last_folder[PATH_MAX];	/* where a file was picked */
static char folder[64], path[80];
static const struct app client_app;

/* The numbers in the protocol are those that the desktop uses itself. */
_Static_assert(KEY_SPECIAL == 0x200000 && K_UP == 0x200001 && K_PRINT ==
    0x20000d && K_F12 == 0x200019, "the keys' numbers are part of it");
_Static_assert(MOD_SHIFT == 1 && MOD_CTRL == 2 && MOD_ALT == 4 && MOD_SUPER ==
    8, "and the modifiers'");
_Static_assert(MOUSE_DOWN == 0 && MOUSE_UP == 1 && MOUSE_MOVE == 2 &&
    MOUSE_WHEEL == 3 && MOUSE_LEAVE == 4, "and the mouse's");

/* ---- Sending ---- */

static bool
out_room(struct client *c, size_t more)
{
	size_t room = c->room;
	uint8_t *p;

	if (c->broken)
		return false;
	if (c->nout + more <= room)
		return true;
	if (c->nout + more > QUEUE_MOST) {
		c->broken = true;	/* it doesn't read */
		return false;
	}
	while (room < c->nout + more)
		room = room > 0 ? room * 2 : 4096;
	p = realloc(c->out, room);
	if (p == NULL) {
		c->broken = true;
		return false;
	}
	c->out = p;
	c->room = room;
	return true;
}

static void
send_message(struct client *c, uint16_t what, uint32_t window,
    const uint32_t *v, int n, const char *str, size_t length)
{
	size_t size = sizeof(struct wire_head) + 4 * n;
	struct wire_head head = { .what = what, .window = window };
	uint32_t len = (uint32_t)length;

	if (str != NULL)
		size += 4 + (length + 3) / 4 * 4;
	if (c == NULL || !out_room(c, size))
		return;
	/* Only the last of many moves matters. */
	if (what == WIRE_MOUSE && v[0] == MOUSE_MOVE) {
		if (c->last_move > c->sent && c->move_window == window)
			c->nout = c->last_move;
		c->last_move = c->nout;
		c->move_window = window;
	} else
		c->last_move = 0;
	head.size = (uint16_t)size;
	memset(c->out + c->nout, 0, size);
	memcpy(c->out + c->nout, &head, sizeof(head));
	if (n > 0)
		memcpy(c->out + c->nout + sizeof(head), v, 4 * n);
	if (str != NULL) {
		memcpy(c->out + c->nout + sizeof(head) + 4 * n, &len, 4);
		memcpy(c->out + c->nout + sizeof(head) + 4 * n + 4, str,
		    length);
	}
	c->nout += size;
}

#define SEND(c, what, window, ...) \
	send_message(c, what, window, (const uint32_t[]){ __VA_ARGS__ }, \
	    (int)(sizeof((const uint32_t[]){ __VA_ARGS__ }) / 4), NULL, 0)

static void
send_flush(struct client *c)
{
	while (!c->broken && c->sent < c->nout) {
		union {
			struct cmsghdr head;
			char room[CMSG_SPACE(sizeof(int))];
		} control = { 0 };
		size_t end = c->nout;
		struct iovec part;
		struct msghdr m = { .msg_iov = &part, .msg_iovlen = 1 };
		ssize_t n;
		bool with = c->nfds > 0 && c->fds[0].at == c->sent;

		/* Stop before the next message that something goes with. */
		if (c->nfds > (with ? 1 : 0))
			end = c->fds[with ? 1 : 0].at;
		part.iov_base = c->out + c->sent;
		part.iov_len = end - c->sent;
		if (with) {
			struct cmsghdr *h = &control.head;

			m.msg_control = control.room;
			m.msg_controllen = CMSG_SPACE(sizeof(int));
			h->cmsg_level = SOL_SOCKET;
			h->cmsg_type = SCM_RIGHTS;
			h->cmsg_len = CMSG_LEN(sizeof(int));
			memcpy(CMSG_DATA(h), &c->fds[0].fd, sizeof(int));
		}
		n = sendmsg(c->fd, &m, MSG_DONTWAIT | MSG_NOSIGNAL);
		if (n < 0) {
			if (errno == EINTR)
				continue;
			if (errno != EAGAIN && errno != EWOULDBLOCK &&
			    errno != ENOBUFS)
				c->broken = true;
			return;
		}
		if (with) {
			close(c->fds[0].fd);
			memmove(c->fds, c->fds + 1, --c->nfds *
			    sizeof(*c->fds));
		}
		c->sent += n;
	}
	if (c->sent == c->nout)
		c->sent = c->nout = c->last_move = 0;
}

/* It did something that no app should: tell it, and end it. */
static void
refuse(struct client *c, const char *why)
{
	if (c->broken)
		return;
	fprintf(stderr, "bryair-desktop: %s: %s\n", c->name[0] != '\0' ?
	    c->name : "an app", why);
	send_message(c, WIRE_ERROR, 0, NULL, 0, why, strlen(why));
	send_flush(c);
	c->broken = true;
}

static void
send_look(struct client *c)
{
	const uint32_t v[] = { 15, theme.dark, theme.accent, theme.paper,
	    theme.paper_other, theme.ink, theme.soft, theme.line, theme.hover,
	    theme.field, theme.panel_top, theme.panel_bottom,
	    theme.button_top, theme.button_bottom, theme.button_edge,
	    settings.shape == SHAPE_SQUARE ? 2 : settings.shape == SHAPE_ROUND ?
	    7 : 14 };

	send_message(c, WIRE_LOOK, 0, v, sizeof(v) / sizeof(*v), NULL, 0);
}

/* ---- Their windows ---- */

static struct window *
window_of(struct client *c, uint32_t id)
{
	struct remote *r;

	for (r = c->windows; r != NULL; r = r->next)
		if (r->id == id && !r->window->dying)
			return r->window;
	return NULL;
}

static void
memory_drop(struct remote *r)
{
	if (r->px != NULL)
		munmap(r->px, r->size);
	r->px = NULL;
}

/* Lend them memory of the window's size. It's sealed, so its size can't be
 * changed: reading what isn't there any more would end the desktop. */
static void
memory_lend(struct window *w)
{
	struct remote *r = w->data;
	struct client *c = r->client;
	size_t size = (size_t)w->w * w->h * 4;
	void *px;
	int fd;

	if (c == NULL || c->broken || w->w <= 0 || w->h <= 0)
		return;
	r->stale = false;
	if (c->nfds == MOST_FDS) {
		c->broken = true;	/* it hasn't read for long */
		return;
	}
	fd = memfd_create("bde-window", MFD_CLOEXEC | MFD_ALLOW_SEALING);
	if (fd < 0 || ftruncate(fd, (off_t)size) < 0 || fcntl(fd, F_ADD_SEALS,
	    F_SEAL_SHRINK | F_SEAL_GROW | F_SEAL_SEAL) < 0 || (px = mmap(NULL,
	    size, PROT_READ, MAP_SHARED, fd, 0)) == MAP_FAILED) {
		if (fd >= 0)
			close(fd);
		refuse(c, "there is no memory for a window");
		return;
	}
	memory_drop(r);
	r->px = px;
	r->size = size;
	r->w = r->stride = w->w;
	r->h = w->h;
	r->drawing = r->blank = true;
	r->owed = false;
	r->serial++;
	/* The message has to be in the queue before what goes with it. */
	if (!out_room(c, sizeof(struct wire_head) + 16)) {
		close(fd);
		return;
	}
	c->last_move = 0;
	c->fds[c->nfds].at = c->nout;
	c->fds[c->nfds++].fd = fd;
	SEND(c, WIRE_PICTURE, r->id, r->serial, (uint32_t)r->w,
	    (uint32_t)r->h, (uint32_t)r->stride * 4);
}

static void
client_paint(struct window *w, struct surface *s)
{
	struct remote *r = w->data;
	struct rect all = { 0, 0, s->w, s->h };

	/* While it's being resized they may be a little behind. */
	if (r->front == NULL || r->front->w < s->w || r->front->h < s->h)
		fill(s, all, theme.paper);
	if (r->front != NULL)
		blit_opaque(s, r->front, (struct rect){ 0, 0, r->front->w,
		    r->front->h }, 0, 0);
	if (r->owed) {
		r->owed = false;
		SEND(r->client, WIRE_READY, r->id, r->serial);
	}
}

static void
client_resized(struct window *w)
{
	struct remote *r = w->data;

	/* One at a time: the next when they have drawn this one. What they
	 * are drawing on an older one is of no use then, and is ignored. */
	if (r->blank)
		r->stale = true;
	else
		memory_lend(w);
}

static void
client_drawn(struct window *w, uint32_t serial, struct rect d)
{
	struct remote *r = w->data;
	struct surface from = { .w = r->w, .h = r->h, .stride = r->stride,
	    .px = r->px, .clip = { 0, 0, r->w, r->h } };
	int x, y;

	if (serial != r->serial || r->px == NULL || !r->drawing)
		return;
	r->drawing = r->blank = false;
	if (r->front == NULL || r->front->w != r->w || r->front->h != r->h) {
		surface_free(r->front);
		r->front = surface_new(r->w, r->h);
		if (r->front == NULL) {
			refuse(r->client, "there is no memory for a window");
			return;
		}
		d = from.clip;
	}
	/* Copied, so that what they draw next isn't seen before its time.
	 * Windows have nothing see-through in them. */
	d = rect_and(d, from.clip);
	for (y = d.y; y < d.y + d.h; y++) {
		uint32_t *to = r->front->px + (size_t)y * r->front->stride;
		const uint32_t *in = from.px + (size_t)y * from.stride;

		for (x = d.x; x < d.x + d.w; x++)
			to[x] = in[x] | 0xff000000;
	}
	/* Around a picture of another size, there's something to fill. */
	if (r->w == w->w && r->h == w->h)
		window_dirty_part(w, d);
	else
		window_dirty(w);
	if (r->stale)
		memory_lend(w);
	else {
		r->drawing = true;
		r->owed = true;
	}
}

static void
client_key(struct window *w, const struct key *k)
{
	struct remote *r = w->data;

	SEND(r->client, WIRE_KEY, r->id, k->again ? 2 : 1, k->ch, k->plain,
	    k->mods);
}

static void
client_released(struct window *w, const struct key *k)
{
	struct remote *r = w->data;

	SEND(r->client, WIRE_KEY, r->id, 0, k->ch, k->plain, k->mods);
}

static void
client_mouse(struct window *w, const struct mouse *m)
{
	struct remote *r = w->data;

	SEND(r->client, WIRE_MOUSE, r->id, m->what, (uint32_t)m->x,
	    (uint32_t)m->y, (uint32_t)m->button, (uint32_t)(int)(m->wheel *
	    256), (uint32_t)m->clicks, m->mods, m->held);
}

static void
client_focus(struct window *w, bool on)
{
	struct remote *r = w->data;

	SEND(r->client, WIRE_FOCUS, r->id, on);
}

/* ---- Closing ---- */

static void
client_drop(struct client *c)
{
	struct remote *r;
	int i, n = 0;

	/* Also those that are about to go: they mustn't look for it later. */
	for (r = c->windows; r != NULL; r = r->next) {
		n += !r->window->dying;
		r->client = NULL;
		window_kill(r->window);
	}
	if (n > 0)
		toast("%s has stopped", c->name);
	for (i = 0; i < c->nfds; i++)
		close(c->fds[i].fd);
	close(c->fd);
	free(c->out);
	free(c->copied);
	for (i = 0; i < MAXCLIENTS; i++)
		if (clients[i] == c)
			clients[i] = NULL;
	free(c);
}

/* The program at the other end; 0 if that's not known */
static pid_t
peer(int fd)
{
#ifdef __FreeBSD__
	struct xucred who;
	socklen_t n = sizeof(who);

	if (getsockopt(fd, SOL_LOCAL, LOCAL_PEERCRED, &who, &n) == 0 &&
	    who.cr_version == XUCRED_VERSION)
		return who.cr_pid;
#else
	struct ucred who;
	socklen_t n = sizeof(who);

	if (getsockopt(fd, SOL_SOCKET, SO_PEERCRED, &who, &n) == 0)
		return who.pid;
#endif
	return 0;
}

static void
close_anyway(unsigned id, const char *arg)
{
	struct window *w = window_find(id);
	struct remote *r;
	pid_t pid;

	(void)arg;
	if (w == NULL || w->app != &client_app)
		return;
	r = w->data;
	if (r->client == NULL)
		return;
	/* Without its windows nobody could end it any more. */
	pid = peer(r->client->fd);
	if (pid > 1 && pid != getpid())
		kill(pid, SIGTERM);
	r->client->broken = true;
}

/* They may have something to save, so it's up to them. */
static bool
client_closing(struct window *w)
{
	struct remote *r = w->data;

	if (r->client == NULL)
		return true;
	SEND(r->client, WIRE_CLOSING, r->id, 0);
	if (r->asked == 0) {
		r->asked = ++r->client->pinged;
		r->ask_at = now_ms() + PATIENCE;
		SEND(r->client, WIRE_PING, 0, r->asked);
		window_tick(w, PATIENCE);
	}
	return false;
}

static void
client_tick(struct window *w)
{
	struct remote *r = w->data;
	char question[160];
	int64_t left = r->ask_at - now_ms();

	if (r->asked == 0 || r->client == NULL)
		return;
	if (left > 0 && r->client->ponged < r->asked) {
		window_tick(w, (int)left);
		return;
	}
	if (r->client->ponged < r->asked) {
		snprintf(question, sizeof(question), "%s isn't answering. "
		    "Close it anyway?", r->client->name);
		ask_for(question, "Close It", close_anyway, w->id, "");
	}
	r->asked = 0;
}

static void
client_closed(struct window *w)
{
	struct remote *r = w->data, **p;

	if (r->client != NULL) {
		for (p = &r->client->windows; *p != r; p = &(*p)->next)
			;
		*p = r->next;
		r->client->nwindows--;
	}
	memory_drop(r);
	surface_free(r->front);
	free(r);
}

static const struct app client_app = {
	.icon = ICON_APP, .paint = client_paint, .resized = client_resized,
	.key = client_key, .released = client_released, .mouse = client_mouse,
	.focus = client_focus, .tick = client_tick, .closing = client_closing,
	.closed = client_closed,
};

bool
clients_ask_all(void)
{
	struct window *w = NULL;
	bool any = false;

	while ((w = window_next(&client_app, w)) != NULL) {
		any = true;
		window_close(w);
	}
	return any;
}

/* ---- What they say ---- */

struct reader {
	const uint8_t *at, *end;
	bool bad;
};

static uint32_t
number(struct reader *r)
{
	uint32_t v = 0;

	if (r->end - r->at < 4)
		r->bad = true;
	else {
		memcpy(&v, r->at, 4);
		r->at += 4;
	}
	return v;
}

/* Text isn't followed by a zero, so it's copied; what doesn't fit is cut. */
static void
string(struct reader *r, char *buf, size_t room)
{
	uint32_t n = number(r);
	size_t all = ((size_t)n + 3) / 4 * 4, i;

	buf[0] = '\0';
	if (r->bad || all > (size_t)(r->end - r->at)) {
		r->bad = true;
		return;
	}
	if (room > (size_t)n + 1)
		room = (size_t)n + 1;
	memcpy(buf, r->at, room - 1);
	buf[room - 1] = '\0';
	for (i = 0; buf[i] != '\0'; i++)
		if ((unsigned char)buf[i] < ' ' || buf[i] == 127)
			buf[i] = ' ';
	r->at += all;
}

static void
menu_chosen(unsigned id, int cmd)
{
	struct window *w = window_find(id);
	struct remote *r;

	if (w == NULL || w->app != &client_app)
		return;
	r = w->data;
	SEND(r->client, WIRE_CHOSEN, r->id, (uint32_t)cmd);
}

static void
menu_show(struct window *w, struct reader *r)
{
	enum { MOST = 24 };
	char labels[MOST][64], hints[MOST][24];
	struct item items[MOST] = { 0 };
	uint32_t n = number(r), i, flags;

	if (n == 0 || n > MOST) {
		r->bad = true;
		return;
	}
	for (i = 0; i < n && !r->bad; i++) {
		items[i].cmd = (int)number(r);
		flags = number(r);
		string(r, labels[i], sizeof(labels[i]));
		string(r, hints[i], sizeof(hints[i]));
		items[i].label = flags & WIRE_LINE ? NULL : labels[i];
		items[i].hint = hints[i][0] != '\0' ? hints[i] : NULL;
		items[i].off = flags & WIRE_OFF;
		items[i].checked = flags & WIRE_CHECKED;
	}
	/* Nobody else's click gets caught by it. */
	if (!r->bad && window_focused(w))
		popup_open(items, (int)n, menu_chosen, w->id);
}

static void
file_picked(unsigned id, const char *file)
{
	struct window *w = window_find(id);
	struct remote *r;
	char *slash;

	if (w == NULL || w->app != &client_app)
		return;
	r = w->data;
	r->picker = 0;
	if (file == NULL)
		file = "";
	else {
		snprintf(last_folder, sizeof(last_folder), "%s", file);
		slash = strrchr(last_folder, '/');
		slash[slash == last_folder] = '\0';
		window_show(w);
	}
	send_message(r->client, WIRE_PICKED, r->id, NULL, 0, file,
	    strlen(file));
}

static void
pick_file(struct window *w, struct reader *r)
{
	struct remote *m = w->data;
	char name[PATH_MAX], endings[128], folder[PATH_MAX], title[160];
	bool save = number(r);
	struct window *open;
	char *slash;

	string(r, name, sizeof(name));
	string(r, endings, sizeof(endings));
	if (r->bad)
		return;
	/* One at a time, and nobody is interrupted by it. */
	open = m->picker != 0 ? window_find(m->picker) : NULL;
	if (open != NULL || !window_focused(w)) {
		if (open != NULL && window_focused(w))
			window_show(open);
		send_message(m->client, WIRE_PICKED, m->id, NULL, 0, "", 0);
		return;
	}
	snprintf(folder, sizeof(folder), "%s", last_folder[0] != '\0' ?
	    last_folder : home_folder());
	slash = strrchr(name, '/');
	if (name[0] == '/') {
		memcpy(folder, name, slash - name);
		folder[slash - name] = '\0';
		if (slash == name)
			snprintf(folder, sizeof(folder), "/");
	}
	snprintf(title, sizeof(title), save ? "%s: Save As" : "%s: Open",
	    m->client->name);
	m->picker = files_pick(folder, title, &(struct pick){ .save = save,
	    .endings = endings, .name = slash != NULL ? slash + 1 : name,
	    .done = file_picked, .id = w->id });
	if (m->picker == 0)
		file_picked(w->id, NULL);
}

static void
copy_piece(struct client *c, struct reader *r)
{
	uint32_t more = number(r), n = number(r);
	char *p;

	if (r->bad || n > (size_t)(r->end - r->at)) {
		r->bad = true;
		return;
	}
	if (c->ncopied + n > TEXT_MOST || (p = realloc(c->copied, c->ncopied +
	    n + 1)) == NULL) {
		refuse(c, "it copied too much text");
		return;
	}
	c->copied = p;
	memcpy(c->copied + c->ncopied, r->at, n);
	c->ncopied += n;
	c->copied[c->ncopied] = '\0';
	r->at = r->end;
	if (more)
		return;
	clipboard_set(c->copied);
	c->copied = NULL;
	c->ncopied = 0;
}

static void
paste(struct client *c, uint32_t window)
{
	const char *s = clipboard_get();
	size_t left = strlen(s), n;

	do {
		uint32_t more;

		n = left > WIRE_PIECE ? WIRE_PIECE : left;
		left -= n;
		more = left > 0;
		send_message(c, WIRE_PASTED, window, &more, 1, s, n);
		s += n;
	} while (left > 0);
}

static void
client_open(struct client *c, uint32_t id, struct reader *r)
{
	uint32_t width = number(r), height = number(r), flags = number(r);
	struct remote *m;
	struct window *w;
	char title[128];

	string(r, title, sizeof(title));
	if (r->bad || width == 0 || height == 0 || width > 16384 || height >
	    16384) {
		r->bad = true;
		return;
	}
	if (window_of(c, id) != NULL) {
		refuse(c, "it opened a window that is open already");
		return;
	}
	m = c->nwindows < MOST_WINDOWS ? calloc(1, sizeof(*m)) : NULL;
	w = m != NULL ? window_new(&client_app, m, title, (int)width,
	    (int)height) : NULL;
	if (w == NULL) {
		free(m);
		SEND(c, WIRE_GONE, id, 0);
		return;
	}
	c->nwindows++;
	m->next = c->windows;
	c->windows = m;
	m->client = c;
	m->window = w;
	m->id = id;
	w->fixed = flags & WIRE_FIXED;
	w->pic_icon = program_icon(c->name);
	memory_lend(w);
	client_focus(w, window_focused(w));
}

static void
handle(struct client *c, const struct wire_head *head, struct reader *r)
{
	struct window *w = NULL;
	char str[512];
	uint32_t a, b;
	struct rect d;

	if (!c->greeted) {
		if (head->what != WIRE_HELLO || number(r) == 0) {
			refuse(c, "it has to say HELLO first");
			return;
		}
		string(r, c->name, sizeof(c->name));
		if (c->name[0] == '\0')
			snprintf(c->name, sizeof(c->name), "An app");
		c->greeted = true;
		SEND(c, WIRE_WELCOME, 0, WIRE_VERSION, (uint32_t)output.w,
		    (uint32_t)output.h);
		send_look(c);
		return;
	}
	switch (head->what) {
	case WIRE_PONG:
		a = number(r);
		if (a <= c->pinged)
			c->ponged = a;
		return;
	case WIRE_OPEN:
		client_open(c, head->window, r);
		return;
	case WIRE_NOTICE:
		string(r, str, sizeof(str));
		if (!r->bad)
			toast("%s: %s", c->name, str);
		return;
	}
	/* The others are about a window. It may have been closed while the
	 * message was on its way. */
	w = window_of(c, head->window);
	if (w == NULL)
		return;
	switch (head->what) {
	case WIRE_CLOSE:
		window_kill(w);
		break;
	case WIRE_TITLE:
		string(r, str, sizeof(w->title));
		if (!r->bad)
			window_title(w, str);
		break;
	case WIRE_LEAST:
		a = number(r);
		b = number(r);
		if (!r->bad) {
			w->min_w = a < 80 ? 80 : a > 4096 ? 4096 : (int)a;
			w->min_h = b < 20 ? 20 : b > 4096 ? 4096 : (int)b;
		}
		break;
	case WIRE_DRAWN:
		a = number(r);
		d.x = (int)number(r);
		d.y = (int)number(r);
		d.w = (int)number(r);
		d.h = (int)number(r);
		if (d.x < 0 || d.y < 0 || d.w < 0 || d.h < 0 || d.x > 16384 ||
		    d.y > 16384 || d.w > 16384 || d.h > 16384)
			r->bad = true;
		if (!r->bad)
			client_drawn(w, a, d);
		break;
	case WIRE_POINTER:
		w->text = number(r) == 1;
		break;
	case WIRE_MENU:
		menu_show(w, r);
		break;
	case WIRE_PICK:
		pick_file(w, r);
		break;
	case WIRE_COPY:
		/* The clipboard belongs to whoever is being used. */
		if (window_focused(w) || c->copied != NULL)
			copy_piece(c, r);
		break;
	case WIRE_PASTE:
		if (window_focused(w))
			paste(c, head->window);
		else
			send_message(c, WIRE_PASTED, head->window,
			    (const uint32_t[]){ 0 }, 1, "", 0);
		break;
	}
	/* Others are from a later version, and don't matter. */
}

static void
receive(struct client *c)
{
	size_t at = 0;
	ssize_t n = recv(c->fd, c->in + c->nin, sizeof(c->in) - c->nin,
	    MSG_DONTWAIT);

	if (n < 0 && (errno == EAGAIN || errno == EWOULDBLOCK || errno ==
	    EINTR))
		return;
	if (n <= 0) {
		c->broken = true;
		return;
	}
	c->nin += n;
	while (!c->broken && c->nin - at >= sizeof(struct wire_head)) {
		struct wire_head head;
		struct reader r;

		memcpy(&head, c->in + at, sizeof(head));
		if (head.size < sizeof(head) || head.size % 4 != 0 ||
		    head.size > WIRE_MOST) {
			refuse(c, "a message has an impossible size");
			return;
		}
		if (c->nin - at < head.size)
			break;
		r = (struct reader){ c->in + at + sizeof(head), c->in + at +
		    head.size, false };
		handle(c, &head, &r);
		if (r.bad) {
			snprintf((char *)c->in, 64, "message %u isn't right",
			    head.what);
			refuse(c, (char *)c->in);
			return;
		}
		at += head.size;
	}
	memmove(c->in, c->in + at, c->nin - at);
	c->nin -= at;
}

/* ---- The socket ---- */

void
clients_start(void)
{
	const char *in = getenv("XDG_RUNTIME_DIR");
	struct sockaddr_un a = { .sun_family = AF_UNIX };

	/* A new folder that only this user can look into, so nobody else can
	 * connect, nor put a socket of theirs in its place. */
	if (in == NULL || in[0] != '/' || strlen(in) > 40)
		in = "/tmp";
	snprintf(folder, sizeof(folder), "%s/bde-XXXXXX", in);
	if (mkdtemp(folder) == NULL) {
		snprintf(folder, sizeof(folder), "/tmp/bde-XXXXXX");
		if (mkdtemp(folder) == NULL)
			folder[0] = '\0';
	}
	unsetenv("BDE_SOCKET");
	if (folder[0] == '\0') {
		fprintf(stderr, "bryair-desktop: apps can't connect: %s\n",
		    strerror(errno));
		return;
	}
	snprintf(path, sizeof(path), "%s/socket", folder);
	snprintf(a.sun_path, sizeof(a.sun_path), "%s", path);
	listener = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC | SOCK_NONBLOCK,
	    0);
	if (listener < 0 || bind(listener, (struct sockaddr *)&a, sizeof(a)) <
	    0 || listen(listener, 16) < 0) {
		fprintf(stderr, "bryair-desktop: apps can't connect: %s\n",
		    strerror(errno));
		clients_stop();
		return;
	}
	setenv("BDE_SOCKET", path, 1);
}

void
clients_stop(void)
{
	int i;

	for (i = 0; i < MAXCLIENTS; i++)
		if (clients[i] != NULL)
			client_drop(clients[i]);
	if (listener >= 0)
		close(listener);
	listener = -1;
	if (folder[0] != '\0') {
		unlink(path);
		rmdir(folder);
		folder[0] = '\0';
	}
}

static void
connect_new(void)
{
	int fd = accept4(listener, NULL, NULL, SOCK_CLOEXEC | SOCK_NONBLOCK);
	int i;

	if (fd < 0)
		return;
	for (i = 0; i < MAXCLIENTS && clients[i] != NULL; i++)
		;
	if (i == MAXCLIENTS || (clients[i] = calloc(1, sizeof(**clients))) ==
	    NULL) {
		close(fd);
		return;
	}
	clients[i]->fd = fd;
}

int
clients_fds(struct pollfd *fds)
{
	int i, n = 0;

	for (i = 0; i < MAXCLIENTS; i++) {
		struct client *c = clients[i];

		if (c == NULL)
			continue;
		send_flush(c);
		if (c->broken) {
			client_drop(c);
			continue;
		}
		fds[n++] = (struct pollfd){ c->fd, POLLIN | (c->nout > 0 ?
		    POLLOUT : 0), 0 };
	}
	if (listener >= 0)
		fds[n++] = (struct pollfd){ listener, POLLIN, 0 };
	return n;
}

void
clients_dispatch(const struct pollfd *fds, int n)
{
	int i, k;

	for (i = 0; i < n; i++) {
		if (fds[i].revents == 0)
			continue;
		if (fds[i].fd == listener) {
			connect_new();
			continue;
		}
		for (k = 0; k < MAXCLIENTS; k++)
			if (clients[k] != NULL && clients[k]->fd ==
			    fds[i].fd) {
				if (fds[i].revents & ~POLLOUT)
					receive(clients[k]);
				break;
			}
	}
}

void
clients_look(void)
{
	int i;

	for (i = 0; i < MAXCLIENTS; i++)
		if (clients[i] != NULL && clients[i]->greeted)
			send_look(clients[i]);
}
