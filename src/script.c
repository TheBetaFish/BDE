/* SPDX-License-Identifier: 0BSD */
/*
 * No screen at all: a script moves the mouse, types and takes pictures, for
 * tests. A line of it is one of
 *   move X Y | down [N] | up [N] | click X Y [N] | double X Y | drag X Y X2 Y2
 *   to X Y (in steps) | wheel N | type TEXT | key [super+][ctrl+][alt+][shift+]NAME
 *   press CODE  (a key by its evdev number)
 *   lose        (the graphics card stops working)
 *   check on    (see that no change to the screen is ever missed)
 *   settle      (wait until the installer isn't looking for something or at work)
 *   hold MODIFIER | let MODIFIER | wait MS | size W H | shot FILE.ppm
 */
#include <errno.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "gpu.h"
#include "install.h"
#include "keys.h"
#include "kms.h"
#include "screens.h"

static FILE *script;
static int64_t next;
static int nline;
static int64_t settling;	/* until then, or 0 */

static bool
ready(void)
{
	return true;
}

static void
present(struct surface *s, const struct rect *r, int n)
{
	(void)s;
	(void)r;
	(void)n;
}

static int
no_fds(struct pollfd *fds, int room)
{
	(void)fds;
	(void)room;
	return 0;
}

static void
nothing(void)
{
}

static int
card_fds(struct pollfd *fds, int room)
{
	if (room < 1)
		return 0;
	fds[0] = (struct pollfd){ kms_fd(), POLLIN, 0 };
	return 1;
}

static void
card_close(void)
{
	kms_stop(false);
}

static void
screens_arranged(void)
{
	int w, h;

	screens_choose(&w, &h);
	output_resized(w, h);
}

/* Several screens that are made up: "1280x800/1024x768,800x600" are two, and the
 * first of them can have two sizes. */
static void
screens_pretend(const char *all)
{
	struct screen_mode m = { .hz = 60 };
	struct screen_info *s = &screens[0];
	int used;

	for (nscreens = 1; sscanf(all, "%dx%d%n", &m.w, &m.h, &used) == 2;
	    all++) {
		s->modes[s->nmodes++] = m;
		snprintf(s->key, sizeof(s->key), "HDMI %d, Test", nscreens);
		snprintf(s->name, sizeof(s->name), "Test %d", nscreens);
		all += used;
		if (*all == ',' && nscreens < MONITORS)
			s = &screens[nscreens++];
		if (*all == '\0')
			break;
	}
	output.arrange = screens_arranged;
	screens_choose(&output.w, &output.h);
}

static void
shot(const char *path)
{
	const struct surface *s = output_picture();
	FILE *f = fopen(path, "wb");
	int x, y;

	if (f == NULL)
		die("%s: %s", path, strerror(errno));
	fprintf(f, "P6\n%d %d\n255\n", s->w, s->h);
	for (y = 0; y < s->h; y++)
		for (x = 0; x < s->w; x++) {
			uint32_t p = s->px[(size_t)y * s->stride + x];
			uint8_t rgb[3] = { p >> 16, p >> 8, p };

			fwrite(rgb, 1, 3, f);
		}
	if (fclose(f) != 0)
		die("%s: %s", path, strerror(errno));
}

static int
code_of(const char *name)
{
	static const struct {
		const char *name;
		int code;
	} names[] = { { "super", 125 }, { "ctrl", 29 }, { "alt", 56 },
	    { "altgr", 100 }, { "shift", 42 }, { "enter", 28 }, { "tab", 15 }, { "esc", 1 },
	    { "space", 57 }, { "backspace", 14 }, { "up", 103 },
	    { "down", 108 }, { "left", 105 }, { "right", 106 },
	    { "home", 102 }, { "end", 107 }, { "pageup", 104 },
	    { "pagedown", 109 }, { "delete", 111 },
	    { "insert", 110 }, { "f1", 59 }, { "f2", 60 },
	    { "f4", 62 }, { "print", 99 }, { "mute", 113 },
	    { "quieter", 114 }, { "louder", 115 } };
	unsigned mods;
	int code;
	size_t i;

	for (i = 0; i < sizeof(names) / sizeof(*names); i++)
		if (strcmp(names[i].name, name) == 0)
			return names[i].code;
	if (name[0] != '\0' && name[1] == '\0') {
		code = key_to_code((unsigned char)name[0], &mods);
		/* Shortcuts have the letters of the other keyboard, if this
		 * one has none of them. */
		for (i = 1; i < KEY_CODES && code == 0 && keys_layout(1) !=
		    NULL; i++)
			if (keys_table(1)[i][0] == (unsigned char)name[0])
				code = (int)i;
		if (code != 0)
			return code;
	}
	die("script line %d: no key is called \"%s\"", nline, name);
	return 0;
}

static void
press_key(char *names)
{
	char *plus = strchr(names, '+');
	int code;

	if (plus != NULL && plus != names) {
		*plus = '\0';
		code = code_of(names);
		input_key(code, true);
		press_key(plus + 1);
	} else {
		code = code_of(names);
		input_key(code, true);
	}
	input_key(code, false);
}

static void
click(int n)
{
	int code = n == 3 ? 0x111 : n == 2 ? 0x112 : 0x110;

	input_button(code, true);
	input_button(code, false);
}

static void
step(char *line)
{
	int a = 0, b = 0, c = 0, d = 0, i, n;
	char cmd[16], *rest;

	line[strcspn(line, "\n")] = '\0';
	if (sscanf(line, "%15s", cmd) != 1 || cmd[0] == '#')
		return;
	rest = line + strcspn(line, " ");
	if (*rest == ' ')
		rest++;
	n = sscanf(rest, "%d %d %d %d", &a, &b, &c, &d);
	if (strcmp(cmd, "move") == 0 && n == 2)
		input_at(a, b);
	else if (strcmp(cmd, "to") == 0 && n == 2) {
		float x, y;

		input_where(&x, &y);
		for (i = 1; i <= 20; i++)
			input_at(x + (a - x) * i / 20, y + (b - y) * i / 20);
	} else if (strcmp(cmd, "down") == 0)
		input_button(a == 3 ? 0x111 : 0x110, true);
	else if (strcmp(cmd, "up") == 0)
		input_button(a == 3 ? 0x111 : 0x110, false);
	else if (strcmp(cmd, "click") == 0 && n >= 2) {
		input_at(a, b);
		click(c);
	} else if (strcmp(cmd, "double") == 0 && n == 2) {
		input_at(a, b);
		click(1);
		click(1);
	} else if (strcmp(cmd, "drag") == 0 && n == 4) {
		input_at(a, b);
		input_button(0x110, true);
		for (i = 1; i <= 10; i++)
			input_at(a + (c - a) * i / 10, b + (d - b) * i / 10);
		input_button(0x110, false);
	} else if (strcmp(cmd, "wheel") == 0 && n == 1)
		input_wheel(a);
	else if (strcmp(cmd, "type") == 0) {
		const char *p = rest;

		while (*p != '\0') {
			unsigned mods;
			int code = key_to_code(utf8_next(&p), &mods);

			if (mods & MOD_SHIFT)
				input_key(42, true);
			if (mods & MOD_ALTGR)
				input_key(100, true);
			input_key(code, true);
			input_key(code, false);
			if (mods & MOD_ALTGR)
				input_key(100, false);
			if (mods & MOD_SHIFT)
				input_key(42, false);
		}
	} else if (strcmp(cmd, "press") == 0 && n == 1) {
		input_key(a, true);
		input_key(a, false);
	} else if (strcmp(cmd, "key") == 0)
		press_key(rest);
	else if (strcmp(cmd, "hold") == 0)
		input_key(code_of(rest), true);
	else if (strcmp(cmd, "let") == 0)
		input_key(code_of(rest), false);
	else if (strcmp(cmd, "lose") == 0)
		gpu_lose();
	else if (strcmp(cmd, "check") == 0)
		output.check = strcmp(rest, "on") == 0;
	else if (strcmp(cmd, "wait") == 0 && n == 1)
		next = now_ms() + a;
	else if (strcmp(cmd, "settle") == 0) {
		next = now_ms() + 50;
		settling = next + 20000;
	} else if (strcmp(cmd, "size") == 0 && n == 2) {
		output.w = a;
		output.h = b;
		output_resized(a, b);
	} else if (strcmp(cmd, "shot") == 0)
		shot(rest);
	else
		die("script line %d: don't know \"%s\"", nline, line);
}

static int
timeout(void)
{
	int64_t left = next - now_ms();

	return left < 0 ? 0 : (int)left;
}

static void
dispatch(struct pollfd *fds, int n)
{
	char line[512];

	if (n > 0 && (fds[0].revents != 0 || kms_timeout() == 0))
		kms_events();
	while (now_ms() >= next) {
		if (now_ms() < settling && install_waits()) {
			next = now_ms() + 10;
			return;
		}
		settling = 0;
		nline++;
		if (fgets(line, sizeof(line), script) == NULL) {
			desk_end();
			return;
		}
		step(line);
	}
}

bool
output_test(const char *path, int w, int h)
{
	script = strcmp(path, "-") == 0 ? stdin : fopen(path, "r");
	if (script == NULL)
		die("%s: %s", path, strerror(errno));
	next = now_ms() + 200;
	output = (struct output){ .name = "script", .w = w, .h = h,
	    .ready = ready, .present = present, .fds = no_fds,
	    .dispatch = dispatch, .timeout = timeout, .close = nothing };
	if (getenv("BDE_MONITORS") != NULL)
		screens_pretend(getenv("BDE_MONITORS"));
	/* On a graphics card's screen after all, to test that */
	if (getenv("BDE_SCREEN") != NULL && strcmp(getenv("BDE_SCREEN"),
	    "card") == 0) {
		int fd = kms_find();

		if (fd < 0 || !kms_start(fd, &output.w, &output.h))
			die("there's no graphics card to test with");
		output.ready = kms_ready;
		output.present = kms_present;
		output.fds = card_fds;
		output.card = kms_buffers;
		output.arrange = kms_arrange;
		output.look = kms_look;
		output.close = card_close;
	}
	return true;
}
