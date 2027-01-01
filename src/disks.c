/* SPDX-License-Identifier: 0BSD */
/* See disks.h. */
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/wait.h>

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "desk.h"
#include "disks.h"
#include "session.h"

#define HELPER "/usr/libexec/bryair/disks"
#define LIST "/var/run/bryair/disks"

/* ---- Root's side ---- */

static pid_t
helper(const char *what, const char *which, const char *user)
{
	pid_t pid = fork();

	if (pid == 0) {
		int none = open("/dev/null", O_RDWR);

		dup2(none, 0);
		dup2(none, 1);
		dup2(none, 2);
#ifdef __FreeBSD__
		closefrom(3);
#endif
		execl(HELPER, "disks", what, which, user, (char *)NULL);
		_exit(127);
	}
	return pid;
}

/* The same as in the list, and nothing that could be something else */
static bool
fits(const char *part)
{
	size_t n = strspn(part, "abcdefghijklmnopqrstuvwxyz0123456789");

	return n > 0 && part[n] == '\0' && n < sizeof(disks[0].part);
}

bool
disks_serve(const char *user, const char *part, bool eject)
{
	static pid_t busy[DISKS];
	int i, room = -1;

	for (i = 0; i < DISKS; i++) {
		if (busy[i] > 0 && waitpid(busy[i], NULL, WNOHANG) != 0)
			busy[i] = 0;
		if (busy[i] <= 0)
			room = i;
	}
	if (room < 0 || !fits(part) || access(HELPER, X_OK) < 0)
		return false;
	busy[room] = helper(eject ? "eject" : "mount", part, eject ? NULL :
	    user);
	return busy[room] > 0;
}

void
disks_end(void)
{
	pid_t pid = access(HELPER, X_OK) == 0 ? helper("logout", NULL, NULL) :
	    0;

	if (pid > 0)
		waitpid(pid, NULL, 0);
}

/* ---- The desktop's side ---- */

struct disk disks[DISKS];
int ndisks;

static const char *made_up;
static int64_t look_at;
static struct timespec changed;
static bool looked;
static int64_t soon;
static char shown[16];		/* the disk that has got a window */
static char wanted[24];		/* someone clicked on this one */

void
disks_pretend(const char *folder)
{
	made_up = folder;
}

const char *
disk_name(const struct disk *d)
{
	static char name[64];
	double size = (double)d->size;
	static const char *const units[] = { "MB", "GB", "TB" };
	int i;

	if (d->label[0] != '\0')
		return d->label;
	size /= 1e6;
	for (i = 0; i < 2 && size >= 1000; i++)
		size /= 1000;
	snprintf(name, sizeof(name), "%s, %.*f %s", strncmp(d->disk, "cd",
	    2) == 0 ? "Disc" : strncmp(d->disk, "mmcsd", 5) == 0 ? "Card" :
	    "USB", size < 10 && i > 0 ? 1 : 0, size, units[i]);
	return name;
}

bool
disk_can_eject(const struct disk *d)
{
	return d->disk[0] != '\0';
}

static int
list_read(FILE *f, struct disk *to)
{
	char line[512], *p, *part[6];
	int n = 0, i;

	while (n < DISKS && fgets(line, sizeof(line), f) != NULL) {
		line[strcspn(line, "\n")] = '\0';
		p = line;
		for (i = 0; i < 6 && p != NULL; i++)
			part[i] = strsep(&p, "\t");
		if (i < 6)
			continue;
		to[n] = (struct disk){ .size = strtoll(part[3], NULL, 10) };
		snprintf(to[n].part, sizeof(to[n].part), "%.23s", part[0]);
		snprintf(to[n].disk, sizeof(to[n].disk), "%.15s", part[1]);
		snprintf(to[n].kind, sizeof(to[n].kind), "%.15s", part[2]);
		snprintf(to[n].label, sizeof(to[n].label), "%.63s", part[4]);
		snprintf(to[n].where, sizeof(to[n].where), "%.255s", part[5]);
		n++;
	}
	return n;
}

#ifdef __linux__
/* Where the desktop is a window, the one around it opens them. */
static int
mounts_read(struct disk *to)
{
	FILE *f = fopen("/proc/self/mounts", "r");
	char line[512], dev[128], at[256], *from, *out;
	int n = 0;

	while (f != NULL && n < DISKS && fgets(line, sizeof(line), f) !=
	    NULL) {
		if (sscanf(line, "%127s %255s", dev, at) != 2 ||
		    (strncmp(at, "/run/media/", 11) != 0 && strncmp(at,
		    "/media/", 7) != 0))
			continue;
		/* A space is \040 here. */
		for (from = out = at; *from != '\0'; out++) {
			if (from[0] == '\\' && from[1] >= '0' && from[1] <=
			    '3' && from[2] != '\0' && from[3] != '\0') {
				*out = (char)((from[1] - '0') * 64 + (from[2] -
				    '0') * 8 + from[3] - '0');
				from += 4;
			} else
				*out = *from++;
		}
		*out = '\0';
		if (access(at, R_OK | X_OK) < 0)
			continue;
		to[n] = (struct disk){ 0 };
		snprintf(to[n].part, sizeof(to[n].part), "%.23s", dev);
		snprintf(to[n].label, sizeof(to[n].label), "%.63s",
		    strrchr(at, '/') + 1);
		snprintf(to[n].where, sizeof(to[n].where), "%s", at);
		n++;
	}
	if (f != NULL)
		fclose(f);
	return n;
}
#endif

static bool
list_get(struct disk *to, int *n)
{
	char path[PATH_MAX] = LIST;
	struct stat st;
	FILE *f;

	if (made_up != NULL)
		snprintf(path, sizeof(path), "%s/list", made_up);
	if (stat(path, &st) < 0) {
#ifdef __linux__
		if (made_up == NULL) {
			*n = mounts_read(to);
			return true;
		}
#endif
		*n = 0;
		return true;
	}
	if (looked && st.st_mtim.tv_sec == changed.tv_sec &&
	    st.st_mtim.tv_nsec == changed.tv_nsec)
		return false;
	f = fopen(path, "r");
	if (f == NULL)
		return false;
	changed = st.st_mtim;
	*n = list_read(f, to);
	fclose(f);
	return true;
}

static struct disk *
same_part(struct disk *list, int n, const char *part)
{
	int i;

	for (i = 0; i < n; i++)
		if (strcmp(list[i].part, part) == 0)
			return &list[i];
	return NULL;
}

static bool
is_open(const struct disk *d)
{
	return d->where[0] == '/';
}

static void
ask(const char *part, bool eject)
{
	char path[PATH_MAX];

	soon = now_ms() + 20000;
	if (made_up == NULL) {
		session_disk(part, eject);
		return;
	}
	snprintf(path, sizeof(path), "%s/disks", made_up);
	if (fork() == 0) {
		execl("/bin/sh", "sh", path, eject ? "eject" : "mount", part,
		    (char *)NULL);
		_exit(127);
	}
}

/* Does the user want to see this, now that it's open? */
static bool
show_it(const struct disk *d)
{
	if (strcmp(wanted, d->part) == 0) {
		wanted[0] = '\0';
		return true;
	}
	/* One window is enough for what's on one stick. */
	if (!looked || !settings.disks_open || !disk_can_eject(d) ||
	    strcmp(shown, d->disk) == 0)
		return false;
	snprintf(shown, sizeof(shown), "%s", d->disk);
	return true;
}

bool
disks_wait(void)
{
	return now_ms() < soon;
}

static void
say_why(const struct disk *d)
{
	toast(strcmp(d->where, "!broken") == 0 ? "%s can't be read" :
	    strcmp(d->where, "!unknown") == 0 ? "There's nothing known on %s" :
	    "%s can't be opened here yet", disk_name(d));
}

/* What's new is opened, and the user hears about what happened. */
static void
compare(struct disk *was, int nwas)
{
	struct disk *d, *old;
	int i;

	for (i = 0; i < ndisks; i++) {
		d = &disks[i];
		old = same_part(was, nwas, d->part);
		if (old != NULL && old->leaving && (d->where[0] == '\0' ||
		    strcmp(old->where, d->where) == 0))
			toast("%s is still in use. Close what's open from it.",
			    disk_name(d));
		if (old == NULL && d->where[0] == '\0' && settings.disks_open)
			ask(d->part, false);
		if (is_open(d) && (old == NULL || !is_open(old)) && show_it(d))
			files_open(d->where);
		else if (looked && d->where[0] == '!' && (old == NULL ||
		    strcmp(old->where, d->where) != 0))
			say_why(d);
	}
	for (i = 0; i < ndisks && strcmp(disks[i].disk, shown) != 0; i++)
		;
	if (i == ndisks)
		shown[0] = '\0';
	for (i = 0; i < nwas; i++) {
		if (same_part(disks, ndisks, was[i].part) != NULL)
			continue;
		if (was[i].leaving)
			toast("You can take %s out now", disk_name(&was[i]));
		else if (is_open(&was[i])) {
			files_leave(was[i].where);
			if (disk_can_eject(&was[i]))
				toast("%s is gone. Eject it first, so that "
				    "nothing gets lost.", disk_name(&was[i]));
		}
	}
}

bool
disks_step(int64_t now)
{
	struct disk new[DISKS], was[DISKS];
	int n, nwas = ndisks;

	if (now < look_at)
		return false;
	look_at = now + 200;
	if (!list_get(new, &n))
		return false;
	if (looked && n == ndisks && memcmp(new, disks, sizeof(*new) *
	    (size_t)n) == 0)
		return false;
	memcpy(was, disks, sizeof(was));
	memcpy(disks, new, sizeof(*new) * (size_t)n);
	ndisks = n;
	soon = 0;
	compare(was, nwas);
	looked = true;
	return true;
}

void
disk_open(int i)
{
	/* Another try may help with this one. */
	if (disks[i].where[0] == '!' && strcmp(disks[i].where, "!broken") !=
	    0) {
		say_why(&disks[i]);
		return;
	}
	snprintf(wanted, sizeof(wanted), "%s", disks[i].part);
	ask(disks[i].part, false);
}

void
disk_eject(int i)
{
	int k;

	for (k = 0; k < ndisks; k++)
		if (strcmp(disks[k].disk, disks[i].disk) == 0) {
			disks[k].leaving = true;
			if (is_open(&disks[k]))
				files_leave(disks[k].where);
		}
	ask(disks[i].disk, true);
}
