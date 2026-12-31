/* SPDX-License-Identifier: 0BSD */
/* The text editor. The text is one long piece of memory, and rows are where
 * it's broken to fit the window. */
#include <sys/stat.h>

#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include "look.h"

enum { HEAD = 34, FOOT = 20, PAD = 8, SIZE = 15, TAB = 8, MOST = 32 << 20 };

struct change {			/* what was put in place of what */
	int at, nold, nnew;
	char *old, *new;
	bool typed;		/* the next letter can be added to it */
};

struct editor {
	char path[PATH_MAX];
	char *text;
	int len, room;
	int *rows, nrows, rows_room;	/* where each one starts */
	int cursor, mark;		/* between them is what's selected */
	int want;			/* the column that up and down keep */
	struct change *changes;
	int nchanges, changes_room, done;	/* those that aren't undone */
	int saved;			/* done when it was saved, or -1 */
	struct scroll scroll;
	struct ui ui;
	bool selecting, finding, closing;
	struct field find;
	unsigned asking;
	int cols;
};

/* ---- The text ---- */

static int
next_at(struct editor *e, int at)
{
	if (at < e->len)
		at++;
	while (at < e->len && (e->text[at] & 0xc0) == 0x80)
		at++;
	return at;
}

static int
prev_at(struct editor *e, int at)
{
	if (at > 0)
		at--;
	while (at > 0 && (e->text[at] & 0xc0) == 0x80)
		at--;
	return at;
}

static bool
word_at(struct editor *e, int at)
{
	unsigned char c = at >= 0 && at < e->len ? (unsigned char)e->text[at] :
	    ' ';

	return c >= 0x80 || c == '_' || (c >= '0' && c <= '9') ||
	    ((c | 32) >= 'a' && (c | 32) <= 'z');
}

static void
row_add(struct editor *e, int at)
{
	if (e->nrows == e->rows_room) {
		int room = e->rows_room > 0 ? e->rows_room * 2 : 1024;
		int *more = realloc(e->rows, room * sizeof(*more));

		if (more == NULL)
			die("no memory for a text");
		e->rows = more;
		e->rows_room = room;
	}
	e->rows[e->nrows++] = at;
}

static int
wide(char c, int col)
{
	return c == '\t' ? TAB - col % TAB : 1;
}

/* Break the text into rows, between words when there are any. */
static void
wrap(struct editor *e)
{
	int at = 0, col = 0, space = -1, start = 0;

	e->nrows = 0;
	row_add(e, 0);
	while (at < e->len) {
		char c = e->text[at];

		if (c == '\n') {
			row_add(e, start = ++at);
			col = 0;
			space = -1;
			continue;
		}
		if (col + wide(c, col) > e->cols && at > start) {
			if (space > start)
				at = space;
			row_add(e, start = at);
			col = 0;
			space = -1;
			continue;
		}
		col += wide(c, col);
		at = next_at(e, at);
		if (c == ' ' || c == '\t')
			space = at;
	}
}

static int
row_of(struct editor *e, int at)
{
	int a = 0, b = e->nrows - 1;

	while (a < b) {
		int mid = (a + b + 1) / 2;

		if (e->rows[mid] <= at)
			a = mid;
		else
			b = mid - 1;
	}
	return a;
}

/* Where a row ends, without what breaks it. */
static int
row_end(struct editor *e, int row)
{
	int end = row + 1 < e->nrows ? e->rows[row + 1] : e->len;

	if (row + 1 < e->nrows && end > e->rows[row] &&
	    e->text[end - 1] == '\n')
		end--;
	return end;
}

static int
col_of(struct editor *e, int at)
{
	int i = e->rows[row_of(e, at)], col = 0;

	for (; i < at; i = next_at(e, i))
		col += wide(e->text[i], col);
	return col;
}

static int
at_col(struct editor *e, int row, int want)
{
	int at = e->rows[row], end = row_end(e, row), col = 0;

	while (at < end) {
		int w = wide(e->text[at], col);

		if (col + w / 2 >= want && !(w == 1 && col < want))
			break;
		col += w;
		at = next_at(e, at);
	}
	/* The end of a row that goes on is the start of the next one. */
	if (at == end && row + 1 < e->nrows && e->rows[row + 1] == at &&
	    at > e->rows[row])
		at = prev_at(e, at);
	return at;
}

static void
put_in(struct editor *e, int at, int nold, const char *new, int nnew)
{
	int len = e->len - nold + nnew;

	if (len + 1 > e->room) {
		int room = len + len / 2 + 4096;
		char *more = realloc(e->text, room);

		if (more == NULL)
			die("no memory for a text");
		e->text = more;
		e->room = room;
	}
	memmove(e->text + at + nnew, e->text + at + nold, e->len - at - nold);
	if (nnew > 0)
		memcpy(e->text + at, new, nnew);
	e->len = len;
	e->text[len] = '\0';
}

static char *
piece(const char *s, int n)
{
	char *p = malloc(n + 1);

	if (p == NULL)
		die("no memory for a text");
	if (n > 0)
		memcpy(p, s, n);
	p[n] = '\0';
	return p;
}

static void
drop_changes(struct editor *e, int from)
{
	while (e->nchanges > from) {
		struct change *c = &e->changes[--e->nchanges];

		free(c->old);
		free(c->new);
	}
}

static void
title(struct window *w)
{
	struct editor *e = w->data;
	char buf[128];

	snprintf(buf, sizeof(buf), "%s%.100s", e->done != e->saved ?
	    "* " : "", e->path[0] != '\0' ? base_name(e->path) : "New Text");
	window_title(w, buf);
}

static void
cursor_show(struct window *w)
{
	struct editor *e = w->data;
	int h, y;

	text_cell(SIZE, NULL, &h, NULL);
	y = row_of(e, e->cursor) * h;
	scroll_show(w, &e->scroll, y - PAD, y + h + PAD);
}

static void
measure(struct window *w)
{
	struct editor *e = w->data;
	int cw, h;

	text_cell(SIZE, &cw, &h, NULL);
	e->cols = (w->w - 2 * PAD - 12) / cw;
	e->cols = e->cols < 8 ? 8 : e->cols;
	wrap(e);
	scroll_size(&e->scroll, e->nrows * h + 2 * PAD, w->h - HEAD - FOOT);
}

/* Every change goes through here, so that all of them can be undone. */
static void
change(struct window *w, int from, int to, const char *new, int nnew)
{
	struct editor *e = w->data;
	struct change *c = e->done > 0 ? &e->changes[e->done - 1] : NULL;
	bool typed = nnew == 1 && from == to && new[0] != '\n';

	if ((from == to && nnew == 0) || nnew > MOST - e->len)
		return;
	drop_changes(e, e->done);
	if (e->saved > e->done)
		e->saved = -1;
	if (typed && c != NULL && c->typed && c->at + c->nnew == from &&
	    e->saved != e->done && c->nnew < 40) {
		char *more = realloc(c->new, c->nnew + 2);

		if (more == NULL)
			die("no memory for a text");
		c->new = more;
		c->new[c->nnew++] = new[0];
	} else {
		if (e->nchanges == e->changes_room) {
			int room = e->changes_room + 256;
			struct change *more = realloc(e->changes, room *
			    sizeof(*more));

			if (more == NULL)
				die("no memory for a text");
			e->changes = more;
			e->changes_room = room;
		}
		e->changes[e->nchanges++] = (struct change){ from, to - from,
		    nnew, piece(e->text + from, to - from), piece(new, nnew),
		    typed };
		e->done = e->nchanges;
	}
	put_in(e, from, to - from, new, nnew);
	e->cursor = e->mark = from + nnew;
	measure(w);
	e->want = col_of(e, e->cursor);
	cursor_show(w);
	title(w);
	window_dirty(w);
}

static void
undo(struct window *w, bool again)
{
	struct editor *e = w->data;
	struct change *c;

	if (again ? e->done == e->nchanges : e->done == 0)
		return;
	c = &e->changes[again ? e->done++ : --e->done];
	c->typed = false;
	if (again)
		put_in(e, c->at, c->nold, c->new, c->nnew);
	else
		put_in(e, c->at, c->nnew, c->old, c->nold);
	e->cursor = e->mark = c->at + (again ? c->nnew : c->nold);
	measure(w);
	e->want = col_of(e, e->cursor);
	cursor_show(w);
	title(w);
	window_dirty(w);
}

static int
first(struct editor *e)
{
	return e->cursor < e->mark ? e->cursor : e->mark;
}

static int
last(struct editor *e)
{
	return e->cursor < e->mark ? e->mark : e->cursor;
}

static void
insert(struct window *w, const char *s, int n)
{
	struct editor *e = w->data;

	change(w, first(e), last(e), s, n);
}

/* ---- Files ---- */

static bool
write_all(int fd, const char *s, int n)
{
	while (n > 0) {
		ssize_t k = write(fd, s, n);

		if (k < 0 && errno == EINTR)
			continue;
		if (k <= 0)
			return false;
		s += k;
		n -= (int)k;
	}
	return true;
}

/* Into a new file that then takes the old one's place, so that nothing is
 * lost when the disk is full. */
static bool
write_file(struct editor *e)
{
	char real[PATH_MAX], new[PATH_MAX];
	const char *path = realpath(e->path, real) != NULL ? real : e->path;
	mode_t mask = umask(022), mode = 0666 & ~mask;
	struct stat st;
	bool there;
	int fd;

	umask(mask);
	there = stat(path, &st) == 0;
	if (there && !S_ISREG(st.st_mode)) {
		errno = EINVAL;
		return false;
	}
	if (!there || (st.st_nlink == 1 && access(path, W_OK) == 0)) {
		int n = (int)(base_name(path) - path);

		if (snprintf(new, sizeof(new), "%.*s.%.200sXXXXXX", n, path,
		    path + n) < (int)sizeof(new) && (fd = mkstemp(new)) >= 0) {
			bool ok = write_all(fd, e->text, e->len) &&
			    fsync(fd) == 0;

			/* Its owner first: that can take rights away. */
			if (there && fchown(fd, st.st_uid, st.st_gid) < 0 &&
			    (st.st_uid != geteuid()))
				ok = false;
			if (fchmod(fd, there ? st.st_mode & 07777 : mode) < 0)
				ok = false;
			ok = close(fd) == 0 && ok;
			if (ok && rename(new, path) == 0)
				return true;
			unlink(new);
		}
	}
	fd = open(path, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0666);
	if (fd < 0)
		return false;
	there = write_all(fd, e->text, e->len);
	return close(fd) == 0 && there;
}

static void save_as(struct window *w);

static void
save(struct window *w)
{
	struct editor *e = w->data;
	char folder[PATH_MAX];

	if (e->path[0] == '\0') {
		save_as(w);
		return;
	}
	if (!write_file(e)) {
		toast("%s can't be saved: %s", base_name(e->path),
		    strerror(errno));
		e->closing = false;
		return;
	}
	e->saved = e->done;
	title(w);
	toast("Saved %s", short_path(e->path));
	snprintf(folder, sizeof(folder), "%.*s", (int)(base_name(e->path) -
	    e->path) - 1, e->path);
	files_changed(folder[0] != '\0' ? folder : "/");
	if (e->closing)
		window_kill(w);
}

static void
save_named(unsigned id, const char *path)
{
	struct window *w = window_find(id);
	struct editor *e;

	if (w == NULL)
		return;
	e = w->data;
	if (path == NULL) {
		e->closing = false;
		return;
	}
	snprintf(e->path, sizeof(e->path), "%s", path);
	window_show(w);
	save(w);
}

static void
save_as(struct window *w)
{
	struct editor *e = w->data;

	char folder[PATH_MAX];

	snprintf(folder, sizeof(folder), "%.*s", e->path[0] != '\0' ?
	    (int)(base_name(e->path) - e->path) : PATH_MAX - 1,
	    e->path[0] != '\0' ? e->path : home_folder());
	files_pick(folder, "Save As", &(struct pick){ .save = true, .endings =
	    "", .name = e->path[0] != '\0' ? base_name(e->path) :
	    "Notes.txt", .done = save_named, .id = w->id });
}

/* ---- Moving, finding ---- */

static void
move(struct window *w, int to, bool select)
{
	struct editor *e = w->data;

	e->cursor = to < 0 ? 0 : to > e->len ? e->len : to;
	if (!select)
		e->mark = e->cursor;
	if (e->done > 0)
		e->changes[e->done - 1].typed = false;
	cursor_show(w);
	window_dirty(w);
}

static void
move_row(struct window *w, int by, bool select)
{
	struct editor *e = w->data;
	int row = row_of(e, e->cursor) + by;

	if (row < 0 || row >= e->nrows)
		move(w, row < 0 ? 0 : e->len, select);
	else
		move(w, at_col(e, row, e->want), select);
}

static bool
same(const char *a, const char *b, int n)
{
	return strncasecmp(a, b, n) == 0;
}

static void
find(struct window *w, bool back)
{
	struct editor *e = w->data;
	const char *what = e->find.text;
	int n = (int)strlen(what), i, at = back ? first(e) : last(e);

	if (n == 0 || n > e->len)
		return;
	/* All the way round, once. */
	for (i = 0; i <= e->len; i++) {
		int k = back ? at - 1 - i : at + i;

		k = ((k % (e->len + 1)) + e->len + 1) % (e->len + 1);
		if (k + n <= e->len && same(e->text + k, what, n)) {
			move(w, k + n, false);
			e->mark = k;
			return;
		}
	}
	toast("\"%.60s\" isn't in this text", what);
}

static void
copy(struct editor *e)
{
	if (first(e) != last(e))
		clipboard_set(piece(e->text + first(e), last(e) - first(e)));
}

enum { E_CUT, E_COPY, E_PASTE, E_ALL, E_UNDO, E_REDO, E_SAVE, E_SAVE_AS,
	E_FIND, E_OPEN };

static void
open_picked(unsigned id, const char *path)
{
	(void)id;
	if (path != NULL)
		editor_open(path);
}

static void
editor_do(unsigned id, int cmd)
{
	char folder[PATH_MAX];
	struct window *w = window_find(id);
	struct editor *e;

	if (w == NULL)
		return;
	e = w->data;
	switch (cmd) {
	case E_CUT:
	case E_COPY:
		copy(e);
		if (cmd == E_CUT)
			insert(w, "", 0);
		break;
	case E_PASTE:
		insert(w, clipboard_get(), (int)strlen(clipboard_get()));
		break;
	case E_ALL:
		e->mark = 0;
		e->cursor = e->len;
		window_dirty(w);
		break;
	case E_UNDO:
	case E_REDO:
		undo(w, cmd == E_REDO);
		break;
	case E_SAVE:
		save(w);
		break;
	case E_SAVE_AS:
		save_as(w);
		break;
	case E_OPEN:
		snprintf(folder, sizeof(folder), "%.*s", e->path[0] != '\0' ?
		    (int)(base_name(e->path) - e->path) : PATH_MAX - 1,
		    e->path[0] != '\0' ? e->path : home_folder());
		files_pick(folder, "Open a Text", &(struct pick){ .endings =
		    "", .done = open_picked });
		break;
	case E_FIND:
		e->finding = !e->finding;
		e->find.all = e->find.text[0] != '\0';
		window_dirty(w);
		break;
	}
}

static void
menu(struct window *w)
{
	struct editor *e = w->data;
	bool none = e->cursor == e->mark;
	struct item items[] = {
		{ .icon = ICON_CUT, .label = "Cut", .hint = "Ctrl+X",
		    .cmd = E_CUT, .off = none },
		{ .icon = ICON_COPY, .label = "Copy", .hint = "Ctrl+C",
		    .cmd = E_COPY, .off = none },
		{ .icon = ICON_PASTE, .label = "Paste", .hint = "Ctrl+V",
		    .cmd = E_PASTE, .off = *clipboard_get() == '\0' },
		{ .label = "Select All", .hint = "Ctrl+A", .cmd = E_ALL },
		{ 0 },
		{ .label = "Undo", .hint = "Ctrl+Z", .cmd = E_UNDO,
		    .off = e->done == 0 },
		{ .label = "Redo", .hint = "Ctrl+Y", .cmd = E_REDO,
		    .off = e->done ==
		    e->nchanges },
		{ 0 },
		{ .label = "Find", .hint = "Ctrl+F", .cmd = E_FIND },
		{ .label = "Save As\xe2\x80\xa6", .hint = "Ctrl+Shift+S",
		    .cmd = E_SAVE_AS },
	};

	popup_open(items, sizeof(items) / sizeof(*items), editor_do, w->id);
}

/* ---- The window ---- */

static struct rect
text_rect(struct window *w)
{
	return (struct rect){ 1, HEAD + 1, w->w - 2, w->h - HEAD - FOOT - 2 };
}

static struct rect
editor_track(struct window *w)
{
	return (struct rect){ w->w - 11, HEAD + 2, 10, w->h - HEAD - FOOT -
	    4 };
}

static struct rect
find_rect(struct window *w)
{
	return (struct rect){ w->w - 221, 2, 220, 26 };
}

static void
head_do(struct window *w, struct surface *s, const struct mouse *m)
{
	static const struct {
		const char *name;
		int cmd, w;
	} buttons[] = { { "Open", E_OPEN, 58 }, { "Save", E_SAVE, 58 }, { "Save As", E_SAVE_AS, 74 },
	    { "Undo", E_UNDO, 58 }, { "Redo", E_REDO, 58 },
	    { "Find", E_FIND, 54 } };
	struct editor *e = w->data;
	int x = 1, i, cmd = -1;

	e->ui.w = w;
	ui_begin(&e->ui, s, m, 0, 0, w->w);
	for (i = 0; i < 6; i++) {
		if (ui_button(&e->ui, (struct rect){ x, 2, buttons[i].w, 26 },
		    buttons[i].name, i == 1 && e->done != e->saved ?
		    BUTTON_MAIN : BUTTON_PLAIN))
			cmd = buttons[i].cmd;
		x += buttons[i].w + 4;
	}
	ui_end(&e->ui);
	if (cmd >= 0)
		editor_do(w->id, cmd);
}

static void
editor_paint(struct window *w, struct surface *s)
{
	struct editor *e = w->data;
	struct rect all = { 0, 0, s->w, s->h }, view = text_rect(w);
	int cw, h, ascent, row, a = first(e), b = last(e);
	int cursor_row = row_of(e, e->cursor), off = (int)e->scroll.at;
	bool active = window_focused(w) && !e->finding;
	char buf[96];

	text_cell(SIZE, &cw, &h, &ascent);
	fill(s, all, theme.field);
	all = surface_clip(s, view);
	for (row = off > PAD ? (off - PAD) / h : 0; row < e->nrows; row++) {
		int y = HEAD + PAD + row * h - off, col = 0, at = e->rows[row];
		int end = row_end(e, row);

		if (y >= view.y + view.h)
			break;
		if (row == cursor_row && a == b)
			fill(s, (struct rect){ 0, y, s->w, h },
			    theme.paper_other);
		for (; at <= end; at = at < end ? next_at(e, at) : end + 1) {
			char c = at < end ? e->text[at] : '\n';
			int wd = at < end ? wide(c, col) : 1, x = PAD + col *
			    cw;
			bool on = at >= a && at < b && at < e->len;

			if (on)
				fill(s, (struct rect){ x, y, wd * cw, h },
				    active ? mix(theme.field, theme.accent,
				    38, 100) : theme.line);
			if (at == e->cursor && row == cursor_row && active)
				fill(s, (struct rect){ x - 1, y, 2, h },
				    theme.accent);
			if (at < end && (unsigned char)c > ' ') {
				const char *p = e->text + at;

				text_glyph(s, x, y + ascent, utf8_next(&p),
				    SIZE, TEXT_MONO, theme.ink);
			}
			col += wd;
		}
	}
	s->clip = all;
	scroll_draw(s, &e->scroll, editor_track(w));

	plate_draw(s, (struct rect){ 0, 0, s->w, HEAD });
	plate_draw(s, (struct rect){ 0, s->h - FOOT, s->w, FOOT });
	well_draw(s, (struct rect){ 0, HEAD, s->w, s->h - HEAD - FOOT });
	head_do(w, s, NULL);
	if (e->finding)
		field_draw(s, find_rect(w), &e->find, "Find", true);
	{
		int lines = 1, i;

		for (i = 0; i < e->cursor; i++)
			lines += e->text[i] == '\n';
		snprintf(buf, sizeof(buf), "Line %d", lines);
		steel_text(s, 4, s->h - 4, buf, 13, 0, theme.soft);
	}
	if (a != b)
		snprintf(buf, sizeof(buf), "%d selected", b - a);
	else
		snprintf(buf, sizeof(buf), "%d letters", e->len);
	steel_text(s, 90, s->h - 4, buf, 13, 0, theme.soft);
	text_fit(s, 210, s->h - 4, s->w - 220, short_path(e->path), 13, 0,
	    theme.soft);
}

static void
editor_resized(struct window *w)
{
	measure(w);
}

static void
editor_key(struct window *w, const struct key *k)
{
	struct editor *e = w->data;
	bool ctrl = k->mods & MOD_CTRL, shift = k->mods & MOD_SHIFT;
	int h, at = e->cursor, page;

	text_cell(SIZE, NULL, &h, NULL);
	page = text_rect(w).h / h - 1;
	if (ctrl && k->plain == 's') {
		editor_do(w->id, shift ? E_SAVE_AS : E_SAVE);
		return;
	}
	if (ctrl && k->plain == 'o') {
		editor_do(w->id, E_OPEN);
		return;
	}
	if ((ctrl && k->plain == 'f') || (k->ch == 27 && e->finding)) {
		editor_do(w->id, E_FIND);
		return;
	}
	if (k->ch == K_F1 + 2 || (e->finding && k->ch == '\r')) {
		find(w, shift);
		return;
	}
	if (e->finding) {
		field_key(&e->find, k);
		window_dirty(w);
		return;
	}
	if (ctrl) {
		static const char keys[] = "xcvazy";
		static const int cmds[] = { E_CUT, E_COPY, E_PASTE, E_ALL,
		    E_UNDO, E_REDO };
		const char *p = k->plain > 0 && k->plain < 128 ? strchr(keys,
		    (int)k->plain) : NULL;

		if (p != NULL) {
			editor_do(w->id, k->plain == 'z' && shift ? E_REDO :
			    cmds[p - keys]);
			return;
		}
	}
	switch (k->ch) {
	case K_LEFT:
		if (at != e->mark && !shift && !ctrl)
			at = first(e);
		else if (ctrl) {
			while (at > 0 && !word_at(e, at - 1))
				at--;
			while (at > 0 && word_at(e, at - 1))
				at--;
		} else
			at = prev_at(e, at);
		move(w, at, shift);
		break;
	case K_RIGHT:
		if (at != e->mark && !shift && !ctrl)
			at = last(e);
		else if (ctrl) {
			while (at < e->len && word_at(e, at))
				at++;
			while (at < e->len && !word_at(e, at))
				at++;
		} else
			at = next_at(e, at);
		move(w, at, shift);
		break;
	case K_UP:
		move_row(w, -1, shift);
		return;
	case K_DOWN:
		move_row(w, 1, shift);
		return;
	case K_PAGEUP:
		move_row(w, -page, shift);
		return;
	case K_PAGEDOWN:
		move_row(w, page, shift);
		return;
	case K_HOME:
		move(w, ctrl ? 0 : e->rows[row_of(e, at)], shift);
		break;
	case K_END:
		at = row_end(e, row_of(e, at));
		if (at < e->len && e->text[at] != '\n')
			at = prev_at(e, at);
		move(w, ctrl ? e->len : at, shift);
		break;
	case 127:
		if (e->cursor == e->mark)
			e->mark = prev_at(e, at);
		insert(w, "", 0);
		break;
	case K_DELETE:
		if (e->cursor == e->mark)
			e->mark = next_at(e, at);
		insert(w, "", 0);
		break;
	case '\r': {
		/* The next line starts where this one does. */
		char line[128] = "\n";
		int from = first(e), n = 1;

		while (from > 0 && e->text[from - 1] != '\n')
			from--;
		while (n < 120 && from < first(e) && (e->text[from] == ' ' ||
		    e->text[from] == '\t'))
			line[n++] = e->text[from++];
		insert(w, line, n);
		break;
	}
	default:
		if ((k->ch >= ' ' && k->ch < 127 && !ctrl && !(k->mods &
		    MOD_ALT)) || k->ch == '\t') {
			char c = (char)k->ch;

			insert(w, &c, 1);
		}
		return;
	}
	e->want = col_of(e, e->cursor);
}

static int
place(struct window *w, const struct mouse *m)
{
	struct editor *e = w->data;
	int cw, h, row, col;

	text_cell(SIZE, &cw, &h, NULL);
	row = m->y - HEAD - PAD + (int)e->scroll.at;
	row = row < 0 ? 0 : row / h;
	col = (m->x - PAD + cw / 2) / cw;
	return at_col(e, row >= e->nrows ? e->nrows - 1 : row, col < 0 ? 0 :
	    col);
}

static void
editor_mouse(struct window *w, const struct mouse *m)
{
	struct editor *e = w->data;
	int at;

	w->text = m->y >= HEAD && m->y < w->h - FOOT && m->x < w->w - 14;
	if (m->what == MOUSE_WHEEL) {
		scroll_by(w, &e->scroll, -m->wheel * 60);
		return;
	}
	if (scroll_mouse(w, &e->scroll, editor_track(w), m))
		return;
	if (e->finding && m->what == MOUSE_DOWN && rect_has(find_rect(w),
	    m->x, m->y)) {
		field_click(&e->find, find_rect(w), m->x);
		window_dirty(w);
		return;
	}
	if (!e->selecting)
		head_do(w, NULL, m);
	if (m->what == MOUSE_UP)
		e->selecting = false;
	if (m->what == MOUSE_MOVE && e->selecting && m->held) {
		move(w, place(w, m), true);
		return;
	}
	if (m->what != MOUSE_DOWN || !w->text)
		return;
	at = place(w, m);
	if (m->button == 3) {
		if (at < first(e) || at > last(e))
			move(w, at, false);
		menu(w);
	} else if (m->button == 1 && m->clicks == 2) {
		int a = at, b = at;

		while (word_at(e, a - 1))
			a--;
		while (word_at(e, b))
			b++;
		move(w, b, false);
		e->mark = a;
	} else if (m->button == 1 && m->clicks > 2) {
		int row = row_of(e, at);

		move(w, row + 1 < e->nrows ? e->rows[row + 1] : e->len,
		    false);
		e->mark = e->rows[row];
	} else if (m->button == 1) {
		e->finding = false;
		move(w, at, m->mods & MOD_SHIFT);
		e->selecting = true;
	}
	e->want = col_of(e, e->cursor);
}

static void
close_answer(unsigned id, const char *answer)
{
	struct window *w = window_find(id);

	if (w == NULL)
		return;
	if (answer[0] == '\0')
		window_kill(w);
	else {
		((struct editor *)w->data)->closing = true;
		save(w);
	}
}

static bool
editor_closing(struct window *w)
{
	struct editor *e = w->data;
	struct window *ask = window_find(e->asking);

	if (e->done == e->saved)
		return true;
	e->closing = false;
	if (ask != NULL)
		window_show(ask);
	else
		e->asking = ask_save(e->path[0] != '\0' ? base_name(e->path) :
		    "this text", close_answer, w->id);
	return false;
}

static void
editor_tick(struct window *w)
{
	scroll_step(w, &((struct editor *)w->data)->scroll);
}

static void
editor_closed(struct window *w)
{
	struct editor *e = w->data;

	drop_changes(e, 0);
	free(e->changes);
	free(e->rows);
	free(e->text);
	free(e);
}

static const struct app editor_app = {
	.icon = ICON_EDITOR, .paint = editor_paint, .resized = editor_resized,
	.key = editor_key, .mouse = editor_mouse, .tick = editor_tick,
	.closing = editor_closing, .closed = editor_closed,
};

void
editor_open(const char *path)
{
	struct editor *e;
	struct window *w = NULL;
	struct stat st;
	int fd = -1;

	/* A file that's open already is shown again. */
	while (path != NULL && (w = window_next(&editor_app, w)) != NULL)
		if (strcmp(((struct editor *)w->data)->path, path) == 0) {
			window_show(w);
			return;
		}
	if (path != NULL) {
		fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
		if (fd < 0 || fstat(fd, &st) < 0 || !S_ISREG(st.st_mode) ||
		    st.st_size > MOST) {
			toast(fd >= 0 ? "%s isn't something to edit" :
			    "%s can't be opened", base_name(path));
			if (fd >= 0)
				close(fd);
			return;
		}
	}
	e = calloc(1, sizeof(*e));
	if (e == NULL)
		die("no memory for a text");
	put_in(e, 0, 0, NULL, 0);
	if (fd >= 0) {
		char buf[16384];
		ssize_t n;

		while ((n = read(fd, buf, sizeof(buf))) > 0 && e->len < MOST)
			put_in(e, e->len, 0, buf, (int)n);
		close(fd);
		if (n < 0) {
			toast("%s can't be read", base_name(path));
			free(e->text);
			free(e);
			return;
		}
		snprintf(e->path, sizeof(e->path), "%s", path);
	}
	w = window_new(&editor_app, e, "Text", 620, 420);
	if (w == NULL) {
		free(e->text);
		free(e);
		return;
	}
	w->min_w = 430;
	w->min_h = 180;
	measure(w);
	title(w);
}
