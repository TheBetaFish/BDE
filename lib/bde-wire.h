/* SPDX-License-Identifier: 0BSD */
/* The Bryair Display Protocol, as numbers. PROTOCOL.md tells what they mean.
 * Both the desktop and the library that apps use are built with this. */
#ifndef BDE_WIRE_H
#define BDE_WIRE_H

#include <stdint.h>

enum { WIRE_VERSION = 2, WIRE_MOST = 65532, WIRE_PIECE = 32768 };

/* Every message begins with this. Its size counts these 8 bytes too, and is a
 * multiple of 4. */
struct wire_head {
	uint16_t size, what;
	uint32_t window;
};

/* From the app */
enum {
	WIRE_HELLO = 1,		/* version, name */
	WIRE_PONG,		/* number */
	WIRE_OPEN,		/* width, height, flags, title */
	WIRE_CLOSE,
	WIRE_TITLE,		/* title */
	WIRE_LEAST,		/* width, height */
	WIRE_DRAWN,		/* serial, x, y, width, height */
	WIRE_POINTER,		/* kind */
	WIRE_MENU,		/* count, and for each: number, flags, label,
				 * hint */
	WIRE_NOTICE,		/* text */
	WIRE_COPY,		/* more, text */
	WIRE_PASTE,
	WIRE_PICK,		/* save, name, endings */
};

/* From the desktop */
enum {
	WIRE_WELCOME = 101,	/* version, screen's width, height */
	WIRE_LOOK,		/* count, colors */
	WIRE_PING,		/* number */
	WIRE_PICTURE,		/* serial, width, height, stride in bytes; and
				 * a file descriptor */
	WIRE_READY,		/* serial */
	WIRE_CLOSING,
	WIRE_GONE,
	WIRE_FOCUS,		/* has it */
	WIRE_KEY,		/* state, character, without shift, modifiers */
	WIRE_MOUSE,		/* what, x, y, button, wheel, clicks,
				 * modifiers, held */
	WIRE_CHOSEN,		/* number */
	WIRE_PASTED,		/* more, text */
	WIRE_ERROR,		/* text */
	WIRE_PICKED,		/* path */
};

enum { WIRE_FIXED = 1 };				/* OPEN's flags */
enum { WIRE_OFF = 1, WIRE_CHECKED = 2, WIRE_LINE = 4 };	/* MENU's flags */

#endif
