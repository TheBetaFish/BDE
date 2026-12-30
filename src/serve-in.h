/* SPDX-License-Identifier: 0BSD */
/* What the two halves of the Wayland server know of each other: serve.c has the
 * connections, what's sent, and everything that isn't seen; surfaces.c has
 * what's seen, and where the mouse and the keys go. */
#ifndef SERVE_IN_H
#define SERVE_IN_H

#include "gpu.h"
#include "link.h"
#include "shell.h"

/* What programs can have here. Each has a number that they chose. */
enum type { T_NONE, T_DISPLAY, T_REGISTRY, T_CALLBACK, T_COMPOSITOR, T_REGION,
	T_SURFACE, T_SHM, T_POOL, T_BUFFER, T_SEAT, T_POINTER, T_KEYBOARD,
	T_TOUCH, T_OUTPUT, T_SUBCOMPOSITOR, T_SUBSURFACE, T_DATA_MANAGER,
	T_DATA_DEVICE, T_DATA_SOURCE, T_DATA_OFFER, T_WM_BASE, T_POSITIONER,
	T_XDG_SURFACE, T_TOPLEVEL, T_POPUP, T_DECORATIONS, T_DECORATION,
	T_SHAPES, T_SHAPE_DEVICE, T_KDE_DECORATIONS, T_KDE_DECORATION,
	T_CARD_BUFFERS, T_CARD_PARAMS, T_CARD_FEEDBACK, T_COUNT };

struct object {
	uint32_t id;
	enum type type;
	int version;
	struct peer *peer;
	void *data;		/* what it is, by its type */
	struct object *next;	/* for callbacks */
};

union arg {
	int32_t i;
	uint32_t u;
	float f;
	const char *s;
	struct object *o;
};

/* A program at the other end of a socket */
enum { OFFERS = 128 };
struct peer {
	struct link link;
	char name[64];
	bool failed;
	uint8_t *in;
	size_t nin;
	int fds[256];		/* that came, and weren't used yet */
	int nfds;
	struct object **objects;	/* by their number */
	uint32_t nobjects;
	struct object *offers[OFFERS];	/* those that we numbered */
	struct surf *surfs;
	uint32_t pinged, ponged;
	int fence;		/* read on when this file can be read; or -1 */
};

/* Memory of theirs. It's read with pread and never mapped: they could make it
 * shorter at any time, and reading what isn't there would end the desktop. */
struct pool {
	int fd, refs;
	int64_t size;
};
struct buffer {
	struct object *o;	/* NULL once they don't need it */
	struct pool *pool;	/* or NULL: it's on the graphics card */
	struct share share;
	struct card *card;	/* that, for us; NULL if there's none now */
	int refs, offset, w, h, stride;
	bool see_through;
};

/* An area is made by adding and taking away rectangles, in this order. */
struct area {
	int n;
	struct {
		struct rect r;
		bool add;
	} op[];
};

/* What it wants a popup to be next to */
struct placer {
	int w, h;
	struct rect anchor;
	uint32_t at, gravity, adjust;
	int dx, dy;
};

/* From serve.c */
extern struct peer *peers[SERVE_PEERS];
uint32_t serial_next(void);
uint32_t serial_now(void);
/* The letters: u and i are numbers, f is a float, s a string, o an object or
 * NULL, a is an array (how many, and where), h is a file, which is closed. */
void event(struct object *o, int what, const char *letters, ...);
void event_all(struct peer *p, enum type type, int since, int what,
    const char *letters, ...);
/* They did something that isn't allowed. It's the end for them. */
void fail(struct object *o, uint32_t code, const char *why);
struct object *object_new(struct object *by, uint32_t id, enum type type,
    void *data);
void object_free(struct object *o);	/* and tell that its number is free */
void buffer_release(struct buffer *b);	/* it was used, and is theirs again */
void selection_send(struct peer *p);	/* they have the keys now */
struct area *area_copy(const struct area *a);

/* From surfaces.c */
/* What the card still has to finish before a commit makes sense, or -1 */
int surf_fence(const struct surf *s);
void surfs_card(void);		/* all of them, without the card or with it */
struct surf *surf_new(struct object *o);
void surf_free(struct surf *s);
void surf_request(struct object *o, int what, const union arg *a);
void sub_request(struct object *o, int what, const union arg *a);
void shell_request(struct object *o, int what, const union arg *a);
void pointer_request(struct object *o, int what, const union arg *a);
void shape_request(struct object *o, int what, const union arg *a);
void kde_request(struct object *o, int what, const union arg *a);
/* Everything of theirs that can be seen goes. */
void surfaces_drop(struct peer *p);
struct peer *keys_peer(void);		/* who gets the keys, or NULL */
void surfaces_pong(struct peer *p);

#endif
