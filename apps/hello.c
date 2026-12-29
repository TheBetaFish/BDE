/* SPDX-License-Identifier: 0BSD */
/* The smallest app that does something: a button that counts. Build it with
 *	cc -I../lib -o hello hello.c ../lib/libbde.a -lm */
#include <stdio.h>

#include "bde.h"

enum { X = 100, Y = 90, W = 120, H = 32 };

int
main(void)
{
	struct bde *b = bde_connect("Hello");
	struct bde_event e;
	bool over = false;
	int count = 0;

	if (b == NULL) {
		perror("hello: there is no desktop");
		return 1;
	}
	bde_open(b, "Hello", 320, 160, BDE_FIXED);
	while (bde_next(b, &e, -1)) {
		const struct bde_look *look = bde_look(b);
		char text[64];

		switch (e.type) {
		case BDE_DRAW:
			snprintf(text, sizeof(text), "Clicked %d times",
			    count);
			bde_fill(e.image, 0, 0, 320, 160, look->paper);
			bde_text(e.image, (320 - bde_text_width(text, 20, 0)) /
			    2, 56, text, 20, 0, look->ink);
			bde_button(e.image, look, X, Y, W, H, "Click Me", over,
			    true);
			break;
		case BDE_MOUSE_MOVE:
			over = e.x >= X && e.x < X + W && e.y >= Y && e.y < Y +
			    H;
			bde_redraw(e.window);
			break;
		case BDE_MOUSE_DOWN:
			count += over;
			bde_redraw(e.window);
			break;
		case BDE_CLOSE:
			bde_close(e.window);
			break;
		default:
			break;
		}
	}
	bde_disconnect(b);
	return 0;
}
