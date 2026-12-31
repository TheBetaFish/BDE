/* SPDX-License-Identifier: 0BSD */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "gate.h"
#include "install.h"
#include "look.h"
#include "session.h"

/* It's only on the stick. */
#define PROGRAM "/usr/sbin/bryair-install"

enum { DISKS = 32, SHOWN = 4, ROW = 48 };

enum page { PAGE_ASK, PAGE_DISKS, PAGE_SURE, PAGE_WORK, PAGE_DONE,
	PAGE_FAILED };

static struct disk {
	char name[32], label[80], has[80];
	long long size, free;
} disks[DISKS];

static enum page page;
static int ndisks, chosen, first, keep;
static bool looking;		/* the list isn't complete yet */
static int focus;		/* the button that Enter presses */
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
start(const char *what, const char *how)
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
		execl(program, program, what, how, (char *)NULL);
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
	focus = page == PAGE_SURE ? 0 : 1;
}

static void
look(void)
{
	ndisks = chosen = first = keep = 0;
	show(PAGE_DISKS);
	looking = start("list", NULL);
}

static void
work(void)
{
	percent = 0;
	snprintf(step, sizeof(step), "Starting");
	show(PAGE_WORK);
	if (!start(disks[chosen].name, keep ? "free" : "whole")) {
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
	else if (sscanf(said, "%d %n", &percent, &n) == 1 && n > 0)
		snprintf(step, sizeof(step), "%s", said + n);
}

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
	case PAGE_SURE:
		return keep ? "Install it there?" : "Erase this disk?";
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
	if (size >= 1000000000000)
		snprintf(room, n, "%.1f TB", (double)size / 1e12);
	else
		snprintf(room, n, "%lld GB", size / 1000000000);
	return room;
}

static void
choose(int which)
{
	if (which != chosen)
		keep = 0;
	chosen = which;
	first = chosen < first ? chosen : chosen >= first + SHOWN ? chosen -
	    SHOWN + 1 : first;
}

/* A button was pressed: 0 for the left one, 1 for the right one */
static int
go(int button)
{
	switch (page) {
	case PAGE_ASK:
		if (button == 0)
			return INSTALL_TRY;
		look();
		break;
	case PAGE_DISKS:
		if (button == 0)
			show(PAGE_ASK);
		else if (ndisks > 0 && !looking)
			show(PAGE_SURE);
		else if (!looking)
			look();
		break;
	case PAGE_SURE:
		if (button == 0)
			show(PAGE_DISKS);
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
	if (ndisks > 0 && disks[chosen].free > 0) {
		snprintf(str, sizeof(str), "Keep what's on it, use %s free",
		    size_text(disks[chosen].free, size, sizeof(size)));
		ui_switch(&ui, str, &keep);
	}
}

static void
say(int x, int w, const char *str)
{
	ui.y += text_lines(ui.s, x, ui.y, w, str, 14, theme.ink) + 8;
}

int
install_do(struct surface *s, const struct mouse *m, int x, int y, int w,
    int *end)
{
	const char *left = NULL, *right = NULL;
	const struct disk *d = &disks[chosen];
	char str[400], size[32];
	int half = (w - 10) / 2, pressed = -1;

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
	case PAGE_SURE:
		if (keep)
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
		right = keep ? "Install" : "Erase and Install";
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
		say(x, w, "Take the stick out when the screen goes dark. Then "
		    "bryairBSD starts, and asks for your name and a password.");
		right = "Restart";
		break;
	case PAGE_FAILED:
		say(x, w, wrong);
		right = "Back";
		break;
	}
	ui.y += 6;
	if (left != NULL && ui_button(&ui, (struct rect){ x, ui.y, half, 32 },
	    left, focus == 0 ? BUTTON_MAIN : BUTTON_PLAIN))
		pressed = 0;
	if (right != NULL && ui_button(&ui, left != NULL ? (struct rect){ x + w -
	    half, ui.y, half, 32 } : (struct rect){ x, ui.y, w, 32 }, right,
	    focus == 1 ? BUTTON_MAIN : BUTTON_PLAIN))
		pressed = 1;
	*end = ui.y + (right != NULL ? 32 : 0);
	ui_end(&ui);
	return pressed >= 0 ? go(pressed) : INSTALL_STAY;
}

int
install_key(const struct key *k)
{
	bool two = page == PAGE_ASK || page == PAGE_DISKS || page == PAGE_SURE;

	if (page == PAGE_DISKS && ndisks > 0) {
		if (k->ch == K_UP && chosen > 0)
			choose(chosen - 1);
		if (k->ch == K_DOWN && chosen < ndisks - 1)
			choose(chosen + 1);
		if (k->ch == ' ' && disks[chosen].free > 0)
			keep = !keep;
	}
	if (two && (k->ch == '\t' || k->ch == K_LEFT || k->ch == K_RIGHT))
		focus = !focus;
	if (k->ch == 27 && (page == PAGE_DISKS || page == PAGE_SURE))
		return go(0);
	if (k->ch == '\r')
		return go(two ? focus : 1);
	return INSTALL_STAY;
}
