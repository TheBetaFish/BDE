/* SPDX-License-Identifier: 0BSD */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "color.h"
#include "gate.h"
#include "install.h"
#include "look.h"
#include "session.h"

/* It's only on the stick. */
#define PROGRAM "/usr/sbin/bryair-install"

#define MB 1048576LL
#define GB 1000000000LL

enum { DISKS = 32, SHOWN = 4, ROW = 48, SLICES = 160, LINE = 28,
	NARROW = 344, WIDE = 604 };

enum page { PAGE_ASK, PAGE_DISKS, PAGE_HOW, PAGE_PARTS, PAGE_NEW, PAGE_SURE,
	PAGE_WORK, PAGE_DONE, PAGE_FAILED };

/* What to do with the disk */
enum how { HOW_WHOLE, HOW_FREE, HOW_PLAN, HOWS };

/* Buttons, and what Tab goes through. Back and Next are the first ones. */
enum button_id { LEFT, RIGHT, ACT_NEW, ACT_DELETE, ACT_USE, ACT_CLEAR, ACT_AGAIN,
	BUTTONS };

static struct disk {
	char name[32], label[80], has[80];
	long long size, free;
} disks[DISKS];

/* A piece of the disk: a partition, one that is to be made, or free space. They
 * are in order, and changes are made only here until the last question. */
enum kind { FREE, SYSTEM, FILES, SWAP, EFI, BOOT, UFS, WINDOWS, LINUX, MAC, OTHER,
	KINDS };

static const struct {
	const char *word;	/* what the program calls it */
	uint32_t color;
} kinds[KINDS] = {
	[FREE] = { "free", 0xff8b949d }, [SYSTEM] = { "root", 0xff2f6fc4 },
	[FILES] = { "home", 0xff39a35c }, [SWAP] = { "swap", 0xffd9822b },
	[EFI] = { "efi", 0xff8a5cc7 }, [BOOT] = { "boot", 0xff6b4fa0 },
	[UFS] = { "ufs", 0xff1f9aa8 }, [WINDOWS] = { "windows", 0xff4aa0e6 },
	[LINUX] = { "linux", 0xffd6a816 }, [MAC] = { "mac", 0xff9aa3ad },
	[OTHER] = { "other", 0xffa8765a },
};

struct slice {
	enum kind kind;
	int index;		/* on the disk, or 0 for a new one */
	bool use;		/* it stays, and bryairBSD uses it as well */
	long long start, size;
	char what[40], label[40];
};

static struct {
	struct slice was[SLICES], now[SLICES];
	int nwas, nnow;
	bool gpt, uefi;		/* gpt: the table can be changed */
	bool cleared;		/* all of it goes */
	long long swap;		/* a good size */
} table;

static enum page page;
static enum how how;
static int ndisks, chosen, first;
static int part, first_part;	/* the chosen piece, and the first one shown */
static bool looking;		/* the list isn't complete yet */
static int focus;		/* the button that Enter presses */
static bool can[BUTTONS];
/* The partition that is being made */
static int new_kind;		/* 0: the system, 1: files, 2: swap */
static int new_part;		/* the slider, in thousandths */
static struct field new_size;
static struct ui ui;
static const char *pretended;

/* What the program says */
static int from = -1;
static char said[512];
static size_t nline;
static int percent;
static char step[160], wrong[200];

bool
install_here(void)
{
	static int here = -1;

	if (here < 0)
		here = access(PROGRAM, X_OK) == 0;
	return pretended != NULL || here;
}

void
install_pretend(const char *program)
{
	pretended = program;
}

bool
install_busy(void)
{
	return page == PAGE_WORK;
}

bool
install_waits(void)
{
	return from >= 0;
}

static bool
start(char *const args[])
{
	const char *program = pretended != NULL ? pretended : PROGRAM;
	int out[2], none;
	pid_t pid;

	if (from >= 0)
		close(from);
	from = -1;
	nline = 0;
	wrong[0] = '\0';
	if (pipe2(out, O_CLOEXEC) < 0)
		return false;
	pid = fork();
	if (pid == 0) {
		/* Whatever happens to the screen, a disk is finished. */
		setsid();
		signal(SIGCHLD, SIG_DFL);
		none = open("/dev/null", O_RDWR);
		dup2(none, 0);
		dup2(out[1], 1);
		dup2(none, 2);
		execv(program, args);
		_exit(127);
	}
	close(out[1]);
	if (pid < 0) {
		close(out[0]);
		return false;
	}
	from = out[0];
	fcntl(from, F_SETFL, O_NONBLOCK);
	return true;
}

static void
show(enum page which)
{
	page = which;
	/* Enter alone never erases anything. */
	focus = page == PAGE_SURE ? LEFT : RIGHT;
}

static void
look(void)
{
	ndisks = chosen = first = 0;
	how = HOW_WHOLE;
	show(PAGE_DISKS);
	looking = start((char *[]){ "bryair-install", "list", NULL });
}

/* ---- The partitions ---- */

static void
look_inside(void)
{
	memset(&table, 0, sizeof(table));
	part = first_part = 0;
	show(PAGE_PARTS);
	looking = start((char *[]){ "bryair-install", "parts",
	    disks[chosen].name, NULL });
}

static void
slice_remove(int i)
{
	table.nnow--;
	memmove(&table.now[i], &table.now[i + 1], (table.nnow - i) *
	    sizeof(*table.now));
}

static struct slice *
slice_insert(int i)
{
	if (table.nnow == SLICES)
		return NULL;
	memmove(&table.now[i + 1], &table.now[i], (table.nnow - i) *
	    sizeof(*table.now));
	table.nnow++;
	memset(&table.now[i], 0, sizeof(*table.now));
	return &table.now[i];
}

/* This piece becomes free space, together with what's free next to it. */
static void
slice_free(int i)
{
	struct slice *p = &table.now[i];

	*p = (struct slice){ .kind = FREE, .start = p->start, .size = p->size };
	if (i + 1 < table.nnow && p[1].kind == FREE) {
		p->size = p[1].start + p[1].size - p->start;
		slice_remove(i + 1);
	}
	if (i > 0 && p[-1].kind == FREE) {
		p[-1].size = p->start + p->size - p[-1].start;
		slice_remove(i);
		i--;
	}
	part = i;
}

static struct slice *
slice_find(enum kind kind)
{
	int i;

	for (i = 0; i < table.nnow; i++)
		if (table.now[i].kind == kind)
			return &table.now[i];
	return NULL;
}

/* The part that has the users' files: a new one, or one that stays */
static struct slice *
files_find(void)
{
	int i;

	for (i = 0; i < table.nnow; i++)
		if (table.now[i].kind == FILES || (table.now[i].kind == UFS &&
		    table.now[i].use))
			return &table.now[i];
	return NULL;
}

static bool
starts_missing(enum kind kind)
{
	if (slice_find(kind) != NULL)
		return false;
	/* An empty disk gets both, so that it starts in every computer. */
	return table.cleared || (kind == EFI) == table.uefi;
}

/* What can be used of some free space, in whole megabytes, with what the computer
 * needs to start in front of it */
static long long
room_in(const struct slice *p, enum kind kind, long long *start)
{
	long long from = (p->start + MB - 1) / MB * MB;
	long long to = (p->start + p->size) / MB * MB;

	from = from < MB ? MB : from;
	if (kind == SYSTEM)
		from += (starts_missing(BOOT) ? MB : 0) + (starts_missing(EFI) ?
		    260 * MB : 0);
	if (start != NULL)
		*start = from;
	return to > from ? to - from : 0;
}

static void
make(enum kind kind, long long size)
{
	static const char *const names[] = { [SYSTEM] = "bryairBSD",
	    [FILES] = "Files", [SWAP] = "Swap", [EFI] = "EFI, for starting",
	    [BOOT] = "Boot code" };
	enum kind all[3];
	struct slice space = table.now[part], *p;
	long long start, sizes[3];
	int n = 0, i;

	if (table.nnow + 5 > SLICES)
		return;
	(void)room_in(&space, kind, &start);
	if (kind == SYSTEM && starts_missing(BOOT)) {
		all[n] = BOOT;
		sizes[n++] = MB;
	}
	if (kind == SYSTEM && starts_missing(EFI)) {
		all[n] = EFI;
		sizes[n++] = 260 * MB;
	}
	all[n] = kind;
	sizes[n++] = size;
	for (i = 0; i < n - 1; i++)
		start -= sizes[i];
	slice_remove(part);
	/* Less than a megabyte before it isn't worth showing. */
	for (i = 0; i < n; i++) {
		p = slice_insert(part + i);
		p->kind = all[i];
		p->start = start;
		p->size = sizes[i];
		snprintf(p->what, sizeof(p->what), "%s", names[all[i]]);
		start += sizes[i];
	}
	part += n - 1;
	if (space.start + space.size - start >= MB) {
		p = slice_insert(part + 1);
		p->kind = FREE;
		p->start = start;
		p->size = space.start + space.size - start;
	}
}

static void
delete(void)
{
	struct slice *p = &table.now[part];
	bool system = p->kind == SYSTEM;
	int i;

	slice_free(part);
	/* What was made along with the system goes with it. */
	for (i = 0; system && i < table.nnow; i++)
		if (table.now[i].index == 0 && (table.now[i].kind == EFI ||
		    table.now[i].kind == BOOT)) {
			slice_free(i);
			i = -1;
		}
}

/* All of the disk becomes free. */
static void
clear(void)
{
	table.cleared = table.gpt = true;
	table.nnow = 1;
	table.now[0] = (struct slice){ .kind = FREE, .start = MB,
	    .size = (disks[chosen].size / MB - 2) * MB };
	part = first_part = 0;
}

static void
again(void)
{
	memcpy(table.now, table.was, sizeof(table.now));
	table.nnow = table.nwas;
	table.cleared = false;
	part = first_part = 0;
}

static void
take_part(void)
{
	char *word[7] = { said }, *p = said;
	struct slice *to;
	int n, i;

	for (n = 1; n < 7 && *(p += strcspn(p, "\t")) != '\0'; n++) {
		*p++ = '\0';
		word[n] = p;
	}
	if (strcmp(word[0], "disk") == 0 && n >= 4) {
		table.gpt = strcmp(word[1], "gpt") == 0;
		table.uefi = strcmp(word[2], "uefi") == 0;
		table.swap = atoll(word[3]);
		if (strcmp(word[1], "none") == 0)
			clear();
		return;
	}
	if (n < 4 || table.nwas == SLICES)
		return;
	to = &table.was[table.nwas++];
	*to = (struct slice){ .index = atoi(word[1]), .start = atoll(word[2]),
	    .size = atoll(word[3]), .kind = OTHER };
	if (strcmp(word[0], "free") == 0)
		to->kind = FREE;
	for (i = SWAP; i < KINDS && n == 7; i++)
		if (strcmp(word[4], kinds[i].word) == 0)
			to->kind = i;
	if (n == 7) {
		snprintf(to->what, sizeof(to->what), "%s", word[5]);
		snprintf(to->label, sizeof(to->label), "%s", word[6]);
	}
	/* Only what a partition fits in */
	if (to->kind == FREE && to->size < 2 * MB)
		table.nwas--;
	again();
}

/* Is it one that isn't as it was? */
static bool
changed(void)
{
	int i;

	if (table.cleared || table.nnow != table.nwas)
		return table.nwas > 0;
	for (i = 0; i < table.nnow; i++)
		if (table.now[i].use || table.now[i].start != table.was[i].start)
			return true;
	return false;
}

/* Is this partition gone in the new table? */
static bool
goes(const struct slice *p)
{
	int i;

	if (p->kind == FREE)
		return false;
	for (i = 0; i < table.nnow; i++)
		if (table.now[i].index == p->index)
			return false;
	return true;
}

static void
work(void)
{
	static char text[2 * SLICES][64];
	char *args[2 * SLICES + 4] = { "bryair-install", disks[chosen].name,
	    how == HOW_FREE ? "free" : how == HOW_PLAN ? "plan" : "whole" };
	int n = 3, i;

	for (i = 0; how == HOW_PLAN && i < table.nwas; i++)
		if (!table.cleared && goes(&table.was[i])) {
			snprintf(text[n], sizeof(text[n]), "del:%d",
			    table.was[i].index);
			args[n] = text[n];
			n++;
		}
	if (how == HOW_PLAN && table.cleared)
		args[n++] = "clear";
	for (i = 0; how == HOW_PLAN && i < table.nnow; i++) {
		const struct slice *p = &table.now[i];

		if (p->kind == FREE || (p->index != 0 && !p->use))
			continue;
		if (p->index != 0)
			snprintf(text[n], sizeof(text[n]), "use:%s:%d",
			    p->kind == SWAP ? "swap" : "home", p->index);
		else
			snprintf(text[n], sizeof(text[n]), "new:%s:%lld:%lld",
			    kinds[p->kind].word, p->start, p->size);
		args[n] = text[n];
		n++;
	}
	args[n] = NULL;
	percent = 0;
	snprintf(step, sizeof(step), "Starting");
	show(PAGE_WORK);
	if (!start(args)) {
		snprintf(wrong, sizeof(wrong), "The installer can't be "
		    "started.");
		show(PAGE_FAILED);
	}
}

void
install_begin(void)
{
	if (page != PAGE_WORK)
		show(PAGE_ASK);
}

static void
take_disk(void)
{
	struct disk *d = &disks[ndisks];
	char *part[5], *p = said;
	int i;

	for (i = 0; i < 5; i++) {
		part[i] = p;
		p += strcspn(p, "\t");
		if (*p != '\0')
			*p++ = '\0';
		else if (i < 4)
			return;
	}
	if (ndisks == DISKS)
		return;
	snprintf(d->name, sizeof(d->name), "%s", part[0]);
	d->size = atoll(part[1]);
	d->free = atoll(part[2]);
	snprintf(d->label, sizeof(d->label), "%s", part[3]);
	snprintf(d->has, sizeof(d->has), "%s", part[4]);
	ndisks++;
}

static void
take_line(void)
{
	int n = 0;

	if (said[0] == '!')
		snprintf(wrong, sizeof(wrong), "%s", said + 1 + strspn(said +
		    1, " "));
	else if (page == PAGE_DISKS)
		take_disk();
	else if (page == PAGE_PARTS)
		take_part();
	else if (sscanf(said, "%d %n", &percent, &n) == 1 && n > 0)
		snprintf(step, sizeof(step), "%s", said + n);
}

static void parts_ready(void);

bool
install_step(void)
{
	char c[256];
	bool changed = false;
	ssize_t n, i;

	while (from >= 0) {
		n = read(from, c, sizeof(c));
		if (n < 0 && errno == EINTR)
			continue;
		if (n < 0 && errno == EAGAIN)
			break;
		changed = true;
		for (i = 0; i < n; i++)
			if (c[i] == '\n') {
				said[nline] = '\0';
				take_line();
				nline = 0;
			} else if (nline < sizeof(said) - 1)
				said[nline++] = c[i];
		if (n > 0)
			continue;
		close(from);
		from = -1;
		looking = false;
		if (page == PAGE_PARTS)
			parts_ready();
		if (page == PAGE_WORK) {
			if (wrong[0] == '\0' && percent < 100)
				snprintf(wrong, sizeof(wrong), "The installer "
				    "stopped before it was done.");
			show(wrong[0] == '\0' ? PAGE_DONE : PAGE_FAILED);
		}
	}
	return changed;
}

const char *
install_title(void)
{
	switch (page) {
	case PAGE_DISKS:
		return "Where should it go?";
	case PAGE_HOW:
		return "How should it use the disk?";
	case PAGE_PARTS:
		return "Partitions";
	case PAGE_NEW:
		return "New partition";
	case PAGE_SURE:
		return how == HOW_WHOLE ? "Erase this disk?" : how == HOW_PLAN ?
		    "Change this disk?" : "Install it there?";
	case PAGE_WORK:
		return "Installing bryairBSD";
	case PAGE_DONE:
		return "bryairBSD is installed";
	case PAGE_FAILED:
		return "That didn't work";
	default:
		return "Welcome to bryairBSD";
	}
}

static const char *
size_text(long long size, char *room, size_t n)
{
	if (size >= 1000 * GB)
		snprintf(room, n, "%.1f TB", (double)size / 1e12);
	else if (size >= GB) {
		size = (size + GB / 20) / (GB / 10);
		snprintf(room, n, "%.*f GB", size % 10 != 0, (double)size / 10);
	}
	else
		snprintf(room, n, "%lld MB", (size + 500000) / 1000000);
	return room;
}

static void
choose(int which)
{
	chosen = which;
	first = chosen < first ? chosen : chosen >= first + SHOWN ? chosen -
	    SHOWN + 1 : first;
}

static const enum kind new_kinds[] = { SYSTEM, FILES, SWAP };

/* The smallest it can be */
static long long
least(enum kind kind)
{
	return kind == SYSTEM ? 8 * GB : kind == FILES ? GB : 256 * MB;
}

static long long
new_bytes(void)
{
	long long most = room_in(&table.now[part], new_kinds[new_kind], NULL);
	long long size = (long long)(strtod(new_size.text, NULL) * GB);

	/* All of it is all of it, though the number has fewer digits. */
	if (new_part == 1000 || size > most)
		return most;
	return (size + MB / 2) / MB * MB;
}

/* The slider and the number show the same. */
static void
new_set(long long size)
{
	long long most = room_in(&table.now[part], new_kinds[new_kind], NULL);
	char str[32];

	size = size > most ? most : size;
	new_part = most > 0 ? (int)(size * 1000 / most) : 1000;
	snprintf(str, sizeof(str), "%.1f", (double)(size / (GB / 10)) / 10);
	field_set(&new_size, str);
}

/* What would most want */
static void
new_guess(void)
{
	long long most = room_in(&table.now[part], new_kinds[new_kind], NULL);

	new_set(new_kinds[new_kind] == SWAP ? table.swap : most);
}

static bool
kind_fits(enum kind kind)
{
	return room_in(&table.now[part], kind, NULL) >= least(kind) &&
	    (kind != SYSTEM || slice_find(SYSTEM) == NULL) &&
	    (kind != FILES || files_find() == NULL);
}

static bool
new_too_big(void)
{
	return strtod(new_size.text, NULL) * GB > (double)room_in(
	    &table.now[part], new_kinds[new_kind], NULL) + GB / 10;
}

static bool
new_good(void)
{
	return kind_fits(new_kinds[new_kind]) && new_bytes() >=
	    least(new_kinds[new_kind]) && !new_too_big();
}

/* How many partitions are shown at once */
static int
lines(void)
{
	return output.h < 700 ? 4 : 7;
}

/* Is there all that it needs? */
static bool
parts_good(void)
{
	return slice_find(SYSTEM) != NULL && !starts_missing(EFI) &&
	    !starts_missing(BOOT);
}

/* What the buttons of the partitions can do now */
static void
parts_can(void)
{
	const struct slice *p = part < table.nnow ? &table.now[part] : NULL;
	bool some = table.gpt && !looking && p != NULL;
	int i;

	for (i = ACT_NEW; i < BUTTONS; i++)
		can[i] = false;
	if (page != PAGE_PARTS)
		return;
	can[ACT_NEW] = some && p->kind == FREE && (kind_fits(SYSTEM) ||
	    kind_fits(FILES) || kind_fits(SWAP));
	/* What the system needs to start goes with that. */
	can[ACT_DELETE] = some && p->kind != FREE && (p->index != 0 || (p->kind !=
	    EFI && p->kind != BOOT));
	can[ACT_USE] = some && p->index != 0 && (p->kind == SWAP || (p->kind ==
	    UFS && (p->use || files_find() == NULL)));
	can[ACT_CLEAR] = !looking && (table.nnow > 1 || (table.nnow == 1 &&
	    !table.cleared));
	can[ACT_AGAIN] = changed();
}

/* Enter does what's most likely next. */
static void
aim(void)
{
	parts_can();
	focus = parts_good() ? RIGHT : can[ACT_NEW] ? ACT_NEW : LEFT;
}

/* It's all there: begin with the biggest free part. */
static void
parts_ready(void)
{
	int i;

	for (i = 0; i < table.nnow; i++)
		if (table.now[i].kind == FREE && (table.now[part].kind != FREE ||
		    table.now[i].size > table.now[part].size))
			part = i;
	if (part >= lines())
		first_part = part - lines() + 1;
	aim();
}

/* A button was pressed */
static int
go(int button)
{
	switch (page) {
	case PAGE_ASK:
		if (button == LEFT)
			return INSTALL_TRY;
		look();
		break;
	case PAGE_DISKS:
		if (button == LEFT)
			show(PAGE_ASK);
		else if (ndisks > 0 && !looking) {
			how = disks[chosen].free > 0 ? HOW_FREE : HOW_WHOLE;
			show(PAGE_HOW);
		} else if (!looking)
			look();
		break;
	case PAGE_HOW:
		if (button == LEFT)
			show(PAGE_DISKS);
		else if (how == HOW_PLAN)
			look_inside();
		else
			show(PAGE_SURE);
		break;
	case PAGE_PARTS:
		if (button == LEFT)
			show(PAGE_HOW);
		else if (button == RIGHT && parts_good())
			show(PAGE_SURE);
		else if (button == ACT_NEW) {
			for (new_kind = 0; new_kind < 2 &&
			    !kind_fits(new_kinds[new_kind]); new_kind++)
				;
			new_guess();
			show(PAGE_NEW);
		} else if (button == ACT_DELETE)
			delete();
		else if (button == ACT_USE)
			table.now[part].use = !table.now[part].use;
		else if (button == ACT_CLEAR)
			clear();
		else if (button == ACT_AGAIN) {
			again();
			if (table.nwas == 0)
				clear();
		}
		if (page == PAGE_PARTS && button != LEFT)
			aim();
		break;
	case PAGE_NEW:
		if (button == RIGHT && !new_good())
			break;
		if (button == RIGHT)
			make(new_kinds[new_kind], new_bytes());
		show(PAGE_PARTS);
		aim();
		break;
	case PAGE_SURE:
		if (button == LEFT)
			show(how == HOW_PLAN ? PAGE_PARTS : PAGE_HOW);
		else
			work();
		break;
	case PAGE_DONE:
		session_power(true);
		break;
	case PAGE_FAILED:
		look();
		break;
	default:
		break;
	}
	return INSTALL_STAY;
}

static void
disks_do(const struct mouse *m, int x, int w)
{
	struct surface *s = ui.s;
	char size[32], str[200];
	int i;

	for (i = first; i < ndisks && i < first + SHOWN; i++) {
		struct rect r = { x, ui.y, w, ROW - 4 };
		const struct disk *d = &disks[i];
		uint32_t ink = i == chosen ? 0xffffffff : theme.ink;

		if (s != NULL) {
			if (i == chosen)
				accent_fill(s, r, false);
			icon_draw(s, ICON_COMPUTER, r.x + 8, r.y + 8, 28);
			text_fit(s, r.x + 46, r.y + 19, w - 54, d->label, 16,
			    TEXT_BOLD, ink);
			snprintf(str, sizeof(str), "%s, %s", size_text(d->size,
			    size, sizeof(size)), d->has[0] != '\0' ? d->has :
			    "looks empty");
			text_fit(s, r.x + 46, r.y + 36, w - 54, str, 13, 0,
			    ink);
		}
		if (m != NULL && m->what == MOUSE_DOWN && rect_has(r, m->x,
		    m->y))
			choose(i);
		ui.y += ROW;
	}
	if (ndisks > SHOWN) {
		snprintf(str, sizeof(str), "%d of %d. Up and down show the "
		    "others.", chosen + 1, ndisks);
		ui.y += text_lines(s, x, ui.y, w, str, 13, theme.soft) + 4;
	}
}

static void
hows_do(const struct mouse *m, int x, int w)
{
	static const enum icon icons[] = { ICON_TRASH, ICON_COMPUTER,
	    ICON_SETTINGS };
	const struct disk *d = &disks[chosen];
	char size[32], str[120];
	int i;

	for (i = 0; i < HOWS; i++) {
		struct rect r = { x, ui.y, w, ROW - 4 };
		bool on = i == (int)how;
		uint32_t ink = on ? 0xffffffff : theme.ink;
		const char *title = i == HOW_PLAN ? "Choose the partitions" :
		    i == HOW_FREE ? "Use the free space" : "Use all of it";

		if (i == HOW_FREE && d->free == 0)
			continue;
		if (i == HOW_PLAN)
			snprintf(str, sizeof(str), "Make, delete and keep what "
			    "you want");
		else if (i == HOW_FREE)
			snprintf(str, sizeof(str), "%s, and what's on it stays",
			    size_text(d->free, size, sizeof(size)));
		else if (d->has[0] != '\0')
			snprintf(str, sizeof(str), "%s will be gone",
			    strcmp(d->has, "something") == 0 ? "What's on it" :
			    d->has);
		else
			snprintf(str, sizeof(str), "It looks empty");
		if (ui.s != NULL) {
			if (on)
				accent_fill(ui.s, r, false);
			icon_draw(ui.s, icons[i], r.x + 8, r.y + 8, 28);
			text_fit(ui.s, r.x + 46, r.y + 19, w - 54, title, 16,
			    TEXT_BOLD, ink);
			text_fit(ui.s, r.x + 46, r.y + 36, w - 54, str, 13, 0,
			    ink);
		}
		if (m != NULL && m->what == MOUSE_DOWN && rect_has(r, m->x,
		    m->y))
			how = i;
		ui.y += ROW;
	}
}

static void
say(int x, int w, const char *str)
{
	ui.y += text_lines(ui.s, x, ui.y, w, str, 14, theme.ink) + 8;
}

static void
part_choose(int which)
{
	part = which;
	first_part = part < first_part ? part : part >= first_part + lines() ?
	    part - lines() + 1 : first_part;
}

/* The disk from its beginning to its end. What's small is still wide enough to be
 * seen and clicked. */
static void
bar_do(const struct mouse *m, int x, int w)
{
	struct rect all = { x, ui.y, w, 36 };
	enum { SMALL = 7 };
	double total = 0, scale;
	int i, at = x, small = 0;

	for (i = 0; i < table.nnow; i++)
		total += (double)table.now[i].size;
	for (i = 0; i < table.nnow; i++)
		if ((double)table.now[i].size / total * w < SMALL) {
			small++;
			total -= (double)table.now[i].size;
		}
	scale = total > 0 ? (w - small * SMALL) / total : 0;
	for (i = 0; i < table.nnow; i++) {
		const struct slice *p = &table.now[i];
		int wide = (int)((double)p->size * scale);
		struct rect r;

		wide = wide < SMALL ? SMALL : wide;
		if (i == table.nnow - 1)
			wide = x + w - at;
		r = (struct rect){ at, all.y, wide, all.h };
		at += wide;
		if (r.x + r.w > x + w || r.w <= 0)
			break;
		if (m != NULL && m->what == MOUSE_DOWN && rect_has(r, m->x,
		    m->y)) {
			part_choose(i);
			aim();
		}
		if (ui.s == NULL)
			continue;
		if (p->kind == FREE)
			round_fill(ui.s, r, 0, 0, 0x50000000, 0x28000000);
		else {
			round_fill(ui.s, r, 0, 0, mix(kinds[p->kind].color,
			    0xffffffff, 25, 100), kinds[p->kind].color);
			round_fill(ui.s, (struct rect){ r.x, r.y, r.w, r.h / 2 },
			    0, 0, 0x50ffffff, 0x18ffffff);
		}
		fill(ui.s, (struct rect){ r.x + r.w - 1, r.y, 1, r.h },
		    0x60000000);
		if (r.w > 40)
			text_fit(ui.s, r.x + 7, r.y + 23, r.w - 12, p->kind ==
			    FREE ? "Free" : p->what, 13, TEXT_BOLD,
			    p->kind == FREE ? theme.ink : 0xffffffff);
		if (i == part) {
			round_line(ui.s, (struct rect){ r.x, r.y, r.w, r.h }, 0,
			    0, 2, 0xffffffff);
			round_line(ui.s, (struct rect){ r.x - 1, r.y - 1, r.w +
			    2, r.h + 2 }, 0, 0, 1, 0xff000000);
		}
	}
	if (ui.s != NULL)
		round_line(ui.s, all, 0, 0, 1, theme.rim);
	ui.y += all.h + 10;
}

static bool
part_button(int id, int x, int w, const char *label)
{
	struct rect r = { x, ui.y, w, 28 };
	bool pressed;

	if (can[id])
		pressed = ui_button(&ui, r, label, focus == id ? BUTTON_MAIN :
		    BUTTON_PLAIN);
	else {
		pressed = false;
		if (ui.s != NULL) {
			round_line(ui.s, r, 0, 0, 1, theme.groove);
			steel_text(ui.s, r.x + (r.w - text_width(label, 14, 0)) /
			    2, r.y + 19, label, 14, 0, mix(theme.soft,
			    theme.steel, 55, 100));
		}
		/* So that the others have the same numbers */
		ui_touch(&ui, (struct rect){ 0, 0, 0, 0 });
	}
	return pressed;
}

static int
parts_do(const struct mouse *m, int x, int w)
{
	const struct slice *p = part < table.nnow ? &table.now[part] : NULL;
	char str[120], size[32];
	int i, pressed = -1, high, fifth = (w - 4 * 8) / 5;

	if (looking || table.nnow == 0) {
		say(x, w, looking ? "Looking at the disk..." : wrong[0] != '\0' ?
		    wrong : "The disk can't be read.");
		return -1;
	}
	snprintf(str, sizeof(str), "%s, %s. Nothing is changed before the last "
	    "question.", disks[chosen].label, size_text(disks[chosen].size, size,
	    sizeof(size)));
	ui.y += text_lines(ui.s, x, ui.y, w, str, 13, theme.soft) + 6;
	bar_do(m, x, w);
	for (i = first_part; i < first_part + lines(); i++) {
		struct rect r = { x, ui.y, w, LINE - 2 };
		const struct slice *l = &table.now[i];
		uint32_t ink = i == part ? 0xffffffff : theme.ink;
		uint32_t soft = i == part ? 0xffffffff : theme.soft;
		const char *state;

		ui.y += LINE;
		if (i >= table.nnow)
			continue;
		if (m != NULL && m->what == MOUSE_DOWN && rect_has(r, m->x,
		    m->y)) {
			part = i;
			aim();
		}
		if (ui.s == NULL)
			continue;
		if (i == part)
			accent_fill(ui.s, r, false);
		round_fill(ui.s, (struct rect){ r.x + 8, r.y + 7, 12, 12 }, 0, 0,
		    mix(kinds[l->kind].color, 0xffffffff, 25, 100),
		    kinds[l->kind].color);
		round_line(ui.s, (struct rect){ r.x + 8, r.y + 7, 12, 12 }, 0, 0,
		    1, 0x70000000);
		text_fit(ui.s, r.x + 30, r.y + 18, 170, l->kind == FREE ?
		    "Free space" : l->what, 14, TEXT_BOLD, ink);
		text_fit(ui.s, r.x + 210, r.y + 18, 150, l->label, 13, 0, soft);
		size_text(l->size, size, sizeof(size));
		text(ui.s, r.x + 440 - text_width(size, 14, 0), r.y + 18, size,
		    14, 0, ink);
		state = l->kind == FREE ? "" : l->index == 0 ? "New" : l->use ?
		    l->kind == SWAP ? "Stays, in use" : "Stays, for files" :
		    "Stays";
		text_fit(ui.s, r.x + 462, r.y + 18, w - 468, state, 13, l->index
		    == 0 && l->kind != FREE ? TEXT_BOLD : 0, soft);
	}
	if (table.nnow > lines()) {
		snprintf(str, sizeof(str), "%d of %d. Up and down show the "
		    "others.", part + 1, table.nnow);
		ui.y += text_lines(ui.s, x, ui.y, w, str, 13, theme.soft) + 4;
	}
	ui.y += 6;
	parts_can();
	if (part_button(ACT_NEW, x, fifth, "New..."))
		pressed = ACT_NEW;
	if (part_button(ACT_DELETE, x + (fifth + 8), fifth, p != NULL &&
	    p->index == 0 && p->kind != FREE ? "Remove" : "Delete"))
		pressed = ACT_DELETE;
	if (part_button(ACT_USE, x + 2 * (fifth + 8), fifth, p != NULL &&
	    p->use ? "Don't Use" : p != NULL && p->kind == UFS ? "Use for Files" :
	    "Use"))
		pressed = ACT_USE;
	if (part_button(ACT_CLEAR, x + 3 * (fifth + 8), fifth, "Delete All"))
		pressed = ACT_CLEAR;
	if (part_button(ACT_AGAIN, x + 4 * (fifth + 8), fifth, "Start Over"))
		pressed = ACT_AGAIN;
	ui.y += 28 + 12;
	high = ui.y + 2 * 20 + 8;	/* room for two lines, always */
	if (!table.gpt)
		say(x, w, "This disk has an old kind of partition table, which "
		    "can't be changed. It can only be used after deleting all "
		    "that's on it.");
	else if (slice_find(SYSTEM) == NULL)
		say(x, w, p != NULL && p->kind == FREE && p->size >= 9 * GB ?
		    "Press New to make a partition for bryairBSD here." :
		    "bryairBSD needs a partition with 8 GB or more. Choose some "
		    "free space, or delete what you don't need.");
	else if (!parts_good())
		say(x, w, "The computer needs a partition to start from. Remove "
		    "bryairBSD's and make it again, and it gets one.");
	else if (p != NULL && p->use && p->kind == UFS)
		say(x, w, "Everyone's files will be in it, and what's in it "
		    "stays.");
	else
		say(x, w, "Next shows what will happen, before it does.");
	ui.y = ui.y < high ? high : ui.y;
	return pressed;
}

static void
new_do(const struct mouse *m, int x, int w)
{
	static const char *const uses[] = { "System", "Files", "Swap" };
	static const char *const about[] = {
	    "bryairBSD itself, and everything that has no partition of its own.",
	    "The users' files. They stay when the system is installed again.",
	    "For when the memory is full. As much as there is memory is good.",
	};
	long long most;
	char str[120], size[32];
	int was = new_kind, slid = new_part;
	struct rect r;

	ui_choice(&ui, "It's for", uses, 3, &new_kind);
	if (new_kind != was)
		new_guess();
	ui.y += 4;
	say(x, w, about[new_kind]);
	most = room_in(&table.now[part], new_kinds[new_kind], NULL);
	r = (struct rect){ x + w - 170, ui.y, 130, 30 };
	if (ui.s != NULL) {
		steel_text(ui.s, x, r.y + 20, "Size", 14, 0, theme.ink);
		steel_text(ui.s, x + w - 28, r.y + 20, "GB", 14, 0, theme.ink);
		field_draw(ui.s, r, &new_size, NULL, true);
	}
	if (m != NULL && m->what == MOUSE_DOWN && rect_has(r, m->x, m->y))
		field_click(&new_size, r, m->x);
	ui.y += 38;
	if (ui_slider(&ui, "", 0, 1000, 1, NULL, &new_part) && new_part != slid) {
		long long bytes = most / 1000 * new_part;

		if (bytes < least(new_kinds[new_kind]))
			bytes = least(new_kinds[new_kind]);
		slid = new_part;
		new_set(slid == 1000 ? most : bytes / (GB / 10) * (GB / 10));
	}
	if (new_kinds[new_kind] == SYSTEM && slice_find(SYSTEM) != NULL)
		snprintf(str, sizeof(str), "There is one for the system "
		    "already.");
	else if (new_kinds[new_kind] == FILES && files_find() != NULL)
		snprintf(str, sizeof(str), "There is one for files already.");
	else if (most < least(new_kinds[new_kind]))
		snprintf(str, sizeof(str), "There isn't enough space here.");
	else if (!new_good() && !new_too_big())
		snprintf(str, sizeof(str), "It has to be at least %s.",
		    size_text(least(new_kinds[new_kind]), size, sizeof(size)));
	else
		snprintf(str, sizeof(str), new_too_big() ? "Only %s are free "
		    "here." : "%s are free here.", size_text(most / (GB / 10) *
		    (GB / 10), size, sizeof(size)));
	ui.y += 4;
	say(x, w, str);
}

/* What a list is about: what goes, or what's new */
static bool
is_listed(const struct slice *p, bool new)
{
	if (new)
		return p->index == 0 && (p->kind == SYSTEM || p->kind == FILES ||
		    p->kind == SWAP);
	return p->kind != FREE && (table.cleared || goes(p));
}

/* "This (1 GB), that (2 GB) and those (3 GB)". Returns how many there are. */
static int
listed(char *to, size_t room, bool new)
{
	const struct slice *all = new ? table.now : table.was;
	int count = new ? table.nnow : table.nwas, n = 0, i, k = 0;
	char size[32];
	size_t at;

	to[0] = '\0';
	for (i = 0; i < count; i++)
		n += is_listed(&all[i], new);
	for (i = 0; i < count; i++)
		if (is_listed(&all[i], new)) {
			at = strlen(to);
			snprintf(to + at, room - at, "%s%s (%s)", k == 0 ? "" :
			    k == n - 1 ? " and " : ", ", all[i].what,
			    size_text(all[i].size, size, sizeof(size)));
			k++;
		}
	return n;
}

/* All that's going to happen, in words. Returns if something will be gone. */
static bool
plan_say(int x, int w)
{
	char names[1200], str[1400], size[32];
	const struct slice *files = files_find();
	bool gone = listed(names, sizeof(names), false) > 0, others = false;
	int i;

	if (!gone && table.cleared && disks[chosen].has[0] != '\0') {
		snprintf(names, sizeof(names), "What's on the disk");
		gone = true;
	}
	if (gone) {
		snprintf(str, sizeof(str), "%s will be gone, and can't be "
		    "brought back.", names);
		say(x, w, str);
	}
	listed(names, sizeof(names), true);
	snprintf(str, sizeof(str), "New on %s: %s.", disks[chosen].label, names);
	say(x, w, str);
	if (files != NULL && files->use) {
		snprintf(str, sizeof(str), "%s (%s) stays, and is for "
		    "everyone's files.", files->what, size_text(files->size,
		    size, sizeof(size)));
		say(x, w, str);
	}
	for (i = 0; i < table.nnow; i++)
		others |= table.now[i].kind >= WINDOWS && table.now[i].index != 0;
	for (i = 0; others && i < table.nwas; i++)
		if (table.was[i].kind == EFI && goes(&table.was[i])) {
			say(x, w, "The other systems on this disk can't start "
			    "without the EFI partition that goes.");
			break;
		}
	if (others && !table.uefi)
		say(x, w, "bryairBSD's loader takes the place of the one at the "
		    "disk's beginning, so the other systems on it don't start "
		    "from there any more.");
	if (!table.cleared)
		say(x, w, "Have a copy of what matters to you before you change "
		    "a disk.");
	return gone;
}

int
install_do(struct surface *s, const struct mouse *m, int x, int y, int w,
    int *end)
{
	const char *left = NULL, *right = NULL;
	const struct disk *d = &disks[chosen];
	char str[400], size[32];
	int half = (w - 10) / 2, pressed = -1;
	bool erases;

	ui_begin(&ui, s, m, x, y, w);
	switch (page) {
	case PAGE_ASK:
		say(x, w, "Install it on this computer, or try it first. "
		    "Trying it changes nothing on this computer, and nothing "
		    "is kept when it's turned off.");
		left = "Try It";
		right = "Install";
		break;
	case PAGE_DISKS:
		if (looking)
			say(x, w, "Looking for disks...");
		else if (ndisks == 0)
			say(x, w, wrong[0] != '\0' ? wrong : "There is no disk "
			    "in this computer with at least 8 GB.");
		disks_do(m, x, w);
		left = "Back";
		right = ndisks > 0 || looking ? "Next" : "Look Again";
		break;
	case PAGE_HOW:
		hows_do(m, x, w);
		left = "Back";
		right = "Next";
		break;
	case PAGE_PARTS:
		pressed = parts_do(m, x, w);
		left = "Back";
		right = "Next";
		break;
	case PAGE_NEW:
		new_do(m, x, w);
		left = "Back";
		right = "Make It";
		break;
	case PAGE_SURE:
		if (how == HOW_PLAN) {
			erases = plan_say(x, w);
			left = "Back";
			right = erases ? "Erase and Install" : "Install";
			break;
		}
		if (how == HOW_FREE)
			snprintf(str, sizeof(str), "bryairBSD gets the free "
			    "%s of %s. What's on the disk stays. Still, have a "
			    "copy of what matters to you before you change a "
			    "disk.", size_text(d->free, size, sizeof(size)),
			    d->label);
		else
			snprintf(str, sizeof(str), "Everything on %s (%s%s%s) "
			    "will be gone, and can't be brought back.",
			    d->label, size_text(d->size, size, sizeof(size)),
			    d->has[0] != '\0' ? ", " : "", d->has);
		say(x, w, str);
		left = "Back";
		right = how == HOW_FREE ? "Install" : "Erase and Install";
		break;
	case PAGE_WORK:
		snprintf(str, sizeof(str), "%s...", step);
		say(x, w, str);
		if (s != NULL) {
			struct rect r = { x, ui.y, w, 14 };

			well_draw(s, r);
			r.w = percent < 0 ? 0 : percent > 100 ? w : w *
			    percent / 100;
			if (r.w > 0)
				accent_fill(s, r, false);
		}
		ui.y += 24;
		say(x, w, "Leave the stick in and the computer on.");
		break;
	case PAGE_DONE:
		say(x, w, "Take the stick out when the logo goes away. Then "
		    "bryairBSD starts, and asks for your name and a password.");
		right = "Restart";
		break;
	case PAGE_FAILED:
		say(x, w, wrong);
		right = "Back";
		break;
	}
	ui.y += 6;
	can[LEFT] = left != NULL;
	can[RIGHT] = right != NULL;
	parts_can();
	if (page == PAGE_PARTS && !parts_good())
		can[RIGHT] = false;
	if (!can[focus])
		focus = can[RIGHT] ? RIGHT : LEFT;
	/* On the wide page they're as wide as on the others. */
	half = half > 200 ? 200 : half;
	if (left != NULL && ui_button(&ui, (struct rect){ x, ui.y, half, 32 },
	    left, focus == LEFT ? BUTTON_MAIN : BUTTON_PLAIN))
		pressed = 0;
	if (right != NULL && ui_button(&ui, left != NULL ? (struct rect){ x + w -
	    half, ui.y, half, 32 } : (struct rect){ x, ui.y, w, 32 }, right,
	    focus == RIGHT ? BUTTON_MAIN : BUTTON_PLAIN))
		pressed = RIGHT;
	*end = ui.y + (right != NULL ? 32 : 0);
	ui_end(&ui);
	return pressed >= 0 ? go(pressed) : INSTALL_STAY;
}

int
install_width(void)
{
	return page == PAGE_PARTS ? WIDE : NARROW;
}

int
install_key(const struct key *k)
{
	bool back = page == PAGE_DISKS || page == PAGE_HOW || page ==
	    PAGE_PARTS || page == PAGE_NEW || page == PAGE_SURE;
	int i, by = k->ch == K_LEFT ? BUTTONS - 1 : 1;

	if (page == PAGE_DISKS && ndisks > 0) {
		if (k->ch == K_UP && chosen > 0)
			choose(chosen - 1);
		if (k->ch == K_DOWN && chosen < ndisks - 1)
			choose(chosen + 1);
	}
	if (page == PAGE_HOW && (k->ch == K_UP || k->ch == K_DOWN)) {
		i = (int)how + (k->ch == K_UP ? -1 : 1);
		if (i == HOW_FREE && disks[chosen].free == 0)
			i += k->ch == K_UP ? -1 : 1;
		how = i < 0 || i >= HOWS ? how : (enum how)i;
	}
	if (page == PAGE_PARTS && table.nnow > 0) {
		if (k->ch == K_UP && part > 0)
			part_choose(part - 1);
		if (k->ch == K_DOWN && part < table.nnow - 1)
			part_choose(part + 1);
		if (k->ch == K_UP || k->ch == K_DOWN)
			aim();
		parts_can();
		if (k->ch == K_DELETE && can[ACT_DELETE])
			return go(ACT_DELETE);
		if (k->ch == K_INSERT && can[ACT_NEW])
			return go(ACT_NEW);
	}
	if (page == PAGE_NEW) {
		if (k->ch == K_UP || k->ch == K_DOWN) {
			new_kind = (new_kind + (k->ch == K_UP ? 2 : 1)) % 3;
			new_guess();
		} else if (k->ch != K_LEFT && k->ch != K_RIGHT && k->ch != '\t' &&
		    (k->ch >= 127 || k->ch < ' ' || k->ch == '.' || (k->ch >= '0'
		    && k->ch <= '9')) && field_key(&new_size, k)) {
			long long most = room_in(&table.now[part],
			    new_kinds[new_kind], NULL);
			double size = strtod(new_size.text, NULL) * GB;

			/* 1000 is for all of it, from the slider. */
			new_part = most <= 0 || size <= 0 ? 0 : size >= most ?
			    1000 : (int)(size * 999 / most);
		}
	}
	if (k->ch == '\t' || k->ch == K_LEFT || k->ch == K_RIGHT)
		for (i = 0; i < BUTTONS; i++) {
			focus = (focus + by) % BUTTONS;
			if (can[focus])
				break;
		}
	if (k->ch == 27 && back)
		return go(LEFT);
	/* While the disk is being read, Enter waits for what comes. */
	if (k->ch == '\r' && page != PAGE_WORK && !looking)
		return go(can[focus] ? focus : RIGHT);
	return INSTALL_STAY;
}
