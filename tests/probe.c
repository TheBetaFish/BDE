/* SPDX-License-Identifier: 0BSD */
/* An app that writes down what happens to it, or that misbehaves. */
#include <sys/socket.h>
#include <sys/un.h>

#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "bde.h"

enum { LONG = 200000 };

/* Bytes that mean nothing, after a proper beginning */
static int
garbage(int seed)
{
	struct sockaddr_un a = { .sun_family = AF_UNIX };
	unsigned char buf[4096];
	int round, i, fd;

	srand(seed);
	snprintf(a.sun_path, sizeof(a.sun_path), "%s", getenv("BDE_SOCKET"));
	for (round = 0; round < 300; round++) {
		static const uint32_t hello[] = { 1 << 16 | 20, 0, 1, 2,
		    'h' | 'i' << 8 };
		size_t n = 0;

		fd = socket(AF_UNIX, SOCK_STREAM, 0);
		if (fd < 0 || connect(fd, (struct sockaddr *)&a, sizeof(a)) <
		    0)
			return 1;
		if (round % 4 != 0)
			send(fd, hello, sizeof(hello), MSG_NOSIGNAL);
		while (n + 64 < sizeof(buf)) {
			uint32_t m[16];
			int words = 2 + rand() % 14;

			m[0] = (uint32_t)(words * 4 | (1 + rand() % 14) << 16);
			m[1] = rand() % 3;
			for (i = 2; i < 16; i++)
				m[i] = rand() % 3 ? (uint32_t)rand() % 500 :
				    (uint32_t)rand() << (rand() % 3);
			if (rand() % 40 == 0)
				m[0] = (uint32_t)rand();
			memcpy(buf + n, m, words * 4);
			n += words * 4;
		}
		send(fd, buf, n, MSG_NOSIGNAL);
		if (round % 3 == 0)
			usleep(3000);
		close(fd);
	}
	return 0;
}

int
main(int argc, char **argv)
{
	static const struct bde_item items[] = {
		{ "One", NULL, 11, false, false }, { NULL, NULL, 0, false,
		false }, { "Two", "Ctrl+2", 22, false, true } };
	const char *how = argc > 1 ? argv[1] : "";
	struct bde *b;
	struct bde_window *w;
	struct bde_event e;
	int draws = 0;

	setvbuf(stdout, NULL, _IOLBF, 0);
	if (strcmp(how, "garbage") == 0)
		return garbage(argc > 2 ? atoi(argv[2]) : 1);
	b = bde_connect("Probe");
	if (b == NULL) {
		perror("probe");
		return 1;
	}
	w = bde_open(b, "Probe", 300, 200, 0);
	if (strncmp(how, "/", 1) == 0)
		printf("opened %s\n", how);
	while (bde_next(b, &e, -1)) {
		switch (e.type) {
		case BDE_DRAW:
			bde_fill(e.image, 0, 0, e.image->w, e.image->h,
			    draws == 0 ? 0x00ff0000 : 0xff00ff00);
			if (e.fresh)
				printf("size %dx%d\n", e.image->w,
				    e.image->h);
			if (++draws == 1)
				bde_redraw(w);
			if (strcmp(how, "hang") == 0 && draws == 3)
				sleep(1000);
			if (strcmp(how, "hang") == 0)
				bde_redraw(w);
			if (strcmp(how, "crash") == 0 && draws == 3)
				abort();
			if (strcmp(how, "crash") == 0)
				bde_redraw(w);
			break;
		case BDE_KEY:
			printf("key %x %x %u%s\n", e.key, e.plain, e.mods,
			    e.repeats ? " again" : "");
			if (e.key == 'c')
				bde_copy(w, "from \xc3\xbc the app");
			if (e.key == 'v')
				bde_paste(w);
			if (e.key == 'o')
				bde_pick_open(w, "txt md");
			if (e.key == 's')
				bde_pick_save(w, "/tmp/x/new", "txt");
			if (e.key == 'm')
				bde_menu(w, items, 3);
			if (e.key == 'l') {	/* a long one */
				char *s = malloc(LONG + 1);

				memset(s, 'x', LONG);
				s[LONG] = '\0';
				bde_copy(w, s);
				free(s);
			}
			break;
		case BDE_KEY_UP:
			printf("up %x\n", e.key);
			break;
		case BDE_MOUSE_DOWN:
			printf("mouse %d,%d %d\n", e.x, e.y, e.button);
			break;
		case BDE_WHEEL:
			printf("wheel %g\n", e.wheel);
			break;
		case BDE_FOCUS:
		case BDE_FOCUS_LOST:
			printf("focus %d\n", e.type == BDE_FOCUS);
			break;
		case BDE_CHOSEN:
			printf("chosen %d\n", e.command);
			break;
		case BDE_PICKED:
			printf("picked %s\n", e.text != NULL ? e.text :
			    "nothing");
			break;
		case BDE_PASTED:
			if (strlen(e.text) > 100)
				printf("pasted %zu\n", strlen(e.text));
			else
				printf("pasted %s\n", e.text);
			break;
		case BDE_LOOK:
			printf("look dark %u\n", bde_look(b)->dark);
			break;
		case BDE_CLOSE:
			printf("asked to close\n");
			bde_close(w);
			break;
		default:
			break;
		}
	}
	printf("end\n");
	bde_disconnect(b);
	return 0;
}
