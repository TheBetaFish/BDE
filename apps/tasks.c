/* SPDX-License-Identifier: 0BSD */
/* A list of what there is to do. Saved at once, as text with one on each line:
 *	[ ] still to do
 *	[x] done */
#include <sys/stat.h>

#include <errno.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "bde.h"

enum { LONG = 400 };

static struct bde *b;
static struct bde_window *w;
static char path[PATH_MAX], said[128], what[LONG];
static struct bde_row *rows;
static char **texts;
static int n, selected = -1;
static bool own;		/* it's the usual list, not some file */

static void
add(const char *text, bool done)
{
	struct bde_row *more = realloc(rows, (n + 1) * sizeof(*rows));
	char **others = more != NULL ? realloc(texts, (n + 1) *
	    sizeof(*texts)) : NULL;

	if (more != NULL)
		rows = more;
	if (others != NULL)
		texts = others;
	if (more == NULL || others == NULL || (texts[n] = strdup(text)) ==
	    NULL)
		return;
	rows[n] = (struct bde_row){ texts[n], NULL, done ? 2 : 1 };
	n++;
}

static void
drop(int i)
{
	free(texts[i]);
	memmove(rows + i, rows + i + 1, (n - i - 1) * sizeof(*rows));
	memmove(texts + i, texts + i + 1, (n - i - 1) * sizeof(*texts));
	n--;
	if (selected >= n)
		selected = n - 1;
}

static void
named(void)
{
	const char *slash = strrchr(path, '/');
	char title[160];

	snprintf(title, sizeof(title), own ? "Tasks" : "%s \xe2\x80\x93 Tasks",
	    slash != NULL ? slash + 1 : path);
	bde_title(w, title);
}

static bool
save(void)
{
	char new[PATH_MAX + 8];
	bool ok = true;
	FILE *f;
	int i;

	/* What's there stays if this goes wrong. */
	snprintf(new, sizeof(new), "%s.new", path);
	f = fopen(new, "w");
	if (f != NULL) {
		for (i = 0; i < n; i++)
			fprintf(f, "[%c] %s\n", rows[i].box == 2 ? 'x' : ' ',
			    texts[i]);
		ok = !ferror(f);
		ok = fclose(f) == 0 && ok && rename(new, path) == 0;
	}
	if (f == NULL || !ok) {
		snprintf(said, sizeof(said), "It can't be saved: %s",
		    strerror(errno));
		remove(new);
		return false;
	}
	said[0] = '\0';
	return true;
}

static void
load(void)
{
	FILE *f = fopen(path, "r");
	char row[LONG + 8];

	while (n > 0)
		drop(n - 1);
	selected = -1;
	said[0] = '\0';
	if (f == NULL) {
		if (errno != ENOENT || !own)
			snprintf(said, sizeof(said), "It can't be opened: %s",
			    strerror(errno));
		return;
	}
	while (fgets(row, sizeof(row), f) != NULL) {
		bool box = row[0] == '[' && row[1] != '\0' && row[2] == ']' &&
		    row[3] == ' ';

		row[strcspn(row, "\r\n")] = '\0';
		if (row[0] != '\0')
			add(box ? row + 4 : row, box && row[1] != ' ');
	}
	fclose(f);
}

/* ~/.local/share/bde/tasks.tasks */
static void
usual(void)
{
	const char *data = getenv("XDG_DATA_HOME"), *home = getenv("HOME");
	char *p;

	if (data != NULL && data[0] == '/')
		snprintf(path, sizeof(path), "%s/bde/tasks.tasks", data);
	else
		snprintf(path, sizeof(path), "%s/.local/share/bde/tasks.tasks",
		    home != NULL ? home : "");
	for (p = path + 1; *p != '\0'; p++)
		if (*p == '/') {
			*p = '\0';
			mkdir(path, 0755);
			*p = '/';
		}
	own = true;
}

static void
view(struct bde_ui *u)
{
	const struct bde_look *look = bde_look(b);
	int wide = bde_width(w), high = bde_height(w), left = 0, done = 0, i;
	int did, foot = high - 42;
	char count[64];

	did = bde_ui_field(u, 12, 12, wide - 104, what, sizeof(what),
	    "What is there to do?");
	if ((bde_ui_main(u, wide - 82, 12, 70, "Add") || (did &
	    BDE_UI_ENTER)) && what[strspn(what, " ")] != '\0') {
		add(what, false);
		what[0] = '\0';
		save();
	}
	did = bde_ui_list(u, 12, 54, wide - 24, foot - 66, rows, n,
	    &selected);
	if ((did & (BDE_UI_MARKED | BDE_UI_ENTER)) && selected >= 0) {
		rows[selected].box = 3 - rows[selected].box;
		save();
	}
	if (bde_ui_button(u, 12, foot, 70, "Delete") && selected >= 0) {
		drop(selected);
		save();
	}
	for (i = 0; i < n; i++)
		*(rows[i].box == 2 ? &done : &left) += 1;
	if (bde_ui_button(u, 90, foot, 104, "Clear Done") && done > 0) {
		for (i = n - 1; i >= 0; i--)
			if (rows[i].box == 2)
				drop(i);
		save();
	}
	snprintf(count, sizeof(count), left == 0 && done > 0 ? "All done!" :
	    "%d to do", left);
	bde_ui_label(u, 206, foot + 20, wide - 218, said[0] != '\0' ? said :
	    count, 14, 0, said[0] != '\0' ? 0xffd04030 : look->soft);
}

enum { OPEN, SAVE, USUAL };

int
main(int argc, char **argv)
{
	static const struct bde_item items[] = {
		{ "Open\xe2\x80\xa6", "Ctrl+O", OPEN, false, false },
		{ "Save As\xe2\x80\xa6", "Ctrl+S", SAVE, false, false },
		{ "My Tasks", NULL, USUAL, false, false },
	};
	bool saving = false;
	struct bde_event e;
	struct bde_ui *u;

	b = bde_connect("Tasks");
	if (b == NULL) {
		perror("bde-tasks: there is no desktop");
		return 1;
	}
	w = bde_open(b, "Tasks", 400, 440, 0);
	u = w != NULL ? bde_ui_new(w) : NULL;
	if (u == NULL)
		return 1;
	bde_least(w, 340, 240);
	if (argc > 1)
		snprintf(path, sizeof(path), "%s", argv[1]);
	else
		usual();
	named();
	load();
	while (bde_next(b, &e, -1)) {
		int cmd = -1;

		if (e.type == BDE_KEY && (e.mods & BDE_CTRL) && (e.plain ==
		    'o' || e.plain == 's'))
			cmd = e.plain == 'o' ? OPEN : SAVE;
		else if (e.type == BDE_CHOSEN)
			cmd = e.command;
		else if (bde_ui_begin(u, &e)) {
			view(u);
			bde_ui_end(u);
		}
		if (e.type == BDE_MOUSE_DOWN && e.button == 3)
			bde_menu(w, items, 3);
		else if (e.type == BDE_PICKED && e.text != NULL) {
			snprintf(path, sizeof(path), "%s", e.text);
			own = false;
			if (saving)
				save();
			else
				load();
			named();
			bde_redraw(w);
		} else if (e.type == BDE_CLOSE)
			bde_close(w);
		if (cmd == OPEN) {
			saving = false;
			bde_pick_open(w, "tasks txt");
		} else if (cmd == SAVE) {
			saving = true;
			bde_pick_save(w, own ? "Tasks" : path, "tasks");
		} else if (cmd == USUAL) {
			usual();
			load();
			named();
			bde_redraw(w);
		}
	}
	bde_ui_free(u);
	bde_disconnect(b);
	return 0;
}
