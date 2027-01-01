/* SPDX-License-Identifier: 0BSD */
/* See place.h. */
#include <sys/stat.h>
#include <sys/wait.h>

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "desk.h"
#include "keys.h"
#include "place.h"
#include "session.h"

#define ZONEINFO "/usr/share/zoneinfo"

static char under[128];		/* for tests: a folder with the files in it */

static const char *
file_at(const char *path)
{
	static char full[PATH_MAX];

	snprintf(full, sizeof(full), "%s%s", under, path);
	return full;
}

/* ---- Root's side ---- */

/* Replaces a file in one go, so that there's always a whole one. */
static bool
write_file(const char *path, const char *data, size_t n)
{
	char new[PATH_MAX], real[PATH_MAX];
	bool ok;
	int fd;

	snprintf(real, sizeof(real), "%s", file_at(path));
	if (snprintf(new, sizeof(new), "%s.new", real) >= (int)sizeof(new))
		return false;
	unlink(new);
	fd = open(new, O_WRONLY | O_CREAT | O_EXCL | O_NOFOLLOW | O_CLOEXEC,
	    0644);
	if (fd < 0)
		return false;
	ok = write(fd, data, n) == (ssize_t)n && fchmod(fd, 0644) == 0 &&
	    fsync(fd) == 0;
	ok &= close(fd) == 0;
	if (ok && rename(new, real) == 0)
		return true;
	unlink(new);
	return false;
}

/* America/New_York, and nothing that leads out of there */
static bool
zone_fits(const char *id)
{
	const char *p;

	for (p = id; *p != '\0'; p++)
		if (!((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
		    (*p >= '0' && *p <= '9') || strchr("_-+/", *p) != NULL))
			return false;
	return id[0] != '\0' && id[0] != '/' && p[-1] != '/' &&
	    strstr(id, "//") == NULL;
}

static bool
zone_set(const char *id)
{
	static char data[65536];
	char path[ZONE_NAME + 32], line[ZONE_NAME + 2];
	struct stat st;
	ssize_t n;
	int fd;

	if (!zone_fits(id))
		return false;
	snprintf(path, sizeof(path), ZONEINFO "/%s", id);
	fd = open(file_at(path), O_RDONLY | O_CLOEXEC);
	if (fd < 0)
		return false;
	n = fstat(fd, &st) == 0 && S_ISREG(st.st_mode) ? read(fd, data,
	    sizeof(data)) : -1;
	close(fd);
	if (n < 44 || n == (ssize_t)sizeof(data) || memcmp(data, "TZif", 4) !=
	    0 || !write_file("/etc/localtime", data, (size_t)n))
		return false;
	/* So that a newer system brings the newest rules for it */
	snprintf(line, sizeof(line), "%s\n", id);
	return write_file("/var/db/zoneinfo", line, strlen(line));
}

static void
helper(char *const argv[])
{
	pid_t pid;
	int none;

	if (under[0] != '\0' || access(argv[0], X_OK) < 0)
		return;
	pid = fork();
	if (pid == 0) {
		none = open("/dev/ttyv0", O_RDWR);
		if (none < 0)
			none = open("/dev/null", O_RDWR);
		dup2(none, 0);
		dup2(none = open("/dev/null", O_RDWR), 1);
		dup2(none, 2);
		execv(argv[0], argv);
		_exit(127);
	}
	if (pid > 0)
		while (waitpid(pid, NULL, 0) < 0 && errno == EINTR)
			;
}

/* The system reads this when it starts: rc.conf(5) and syscons(4) */
#define KEYBOARD_FILE "/etc/rc.conf.d/syscons"

static bool
keyboard_set(const char *id)
{
	const struct layout *l = &layouts[layout_find(id)];
	char text[160], map[40];

	if (strcmp(l->id, id) != 0)
		return false;
	snprintf(text, sizeof(text), "# Changed by the desktop's settings\n"
	    "bryair_keyboard=\"%s\"\nkeymap=\"%s.kbd\"\n", l->id, l->console);
	mkdir(file_at("/etc/rc.conf.d"), 0755);
	if (!write_file(KEYBOARD_FILE, text, strlen(text)))
		return false;
	snprintf(map, sizeof(map), "%s.kbd", l->console);
	helper((char *const[]){ "/usr/sbin/kbdcontrol", "-l", map, NULL });
	return true;
}

/* A setting in a file for sh, or "" */
static void
setting(const char *path, const char *name, char *out, size_t size)
{
	FILE *f = fopen(file_at(path), "r");
	size_t n = strlen(name);
	char line[256], *p;

	out[0] = '\0';
	while (f != NULL && fgets(line, sizeof(line), f) != NULL)
		if (strncmp(line, name, n) == 0 && line[n] == '=') {
			p = line + n + 1;
			p += *p == '"';
			p[strcspn(p, "\"\n")] = '\0';
			snprintf(out, size, "%s", p);
		}
	if (f != NULL)
		fclose(f);
}

#define SCREEN_FILE "/boot/loader.conf.d/screen.conf"

static void
screen_set(const char *size)
{
	char text[64];
	int w, h, n = 0;

	if (size[0] == '\0')
		unlink(file_at(SCREEN_FILE));
	if (sscanf(size, "%5dx%5d%n", &w, &h, &n) != 2 || size[n] != '\0' ||
	    w < 640 || h < 480)
		return;
	snprintf(text, sizeof(text), "screen_size=\"%dx%d\"\n", w, h);
	mkdir(file_at("/boot/loader.conf.d"), 0755);
	write_file(SCREEN_FILE, text, strlen(text));
}

#define CLOCK_FILE "/etc/wall_cmos_clock"

static void
look(struct place_state *s)
{
	char text[40];
	FILE *f = fopen(file_at("/var/db/zoneinfo"), "r");
	int i;

	s->zone[0] = '\0';
	if (f != NULL) {
		if (fgets(s->zone, sizeof(s->zone), f) != NULL)
			s->zone[strcspn(s->zone, "\n")] = '\0';
		fclose(f);
	}
	setting(KEYBOARD_FILE, "bryair_keyboard", text, sizeof(text));
	if (text[0] == '\0') {
		/* Set by hand */
		setting("/etc/rc.conf", "keymap", text, sizeof(text));
		i = layout_for_console(text);
		snprintf(text, sizeof(text), "%s", i >= 0 ? layouts[i].id :
		    "");
	}
	snprintf(s->keyboard, sizeof(s->keyboard), "%.15s", text);
	setting(SCREEN_FILE, "screen_size", s->screen, sizeof(s->screen));
	s->local = access(file_at(CLOCK_FILE), F_OK) == 0;
}

void
place_serve(const struct place_ask *a, bool may, struct place_state *s)
{
	if (may && a->what == PLACE_ZONE)
		zone_set(a->value);
	else if (may && a->what == PLACE_KEYBOARD)
		keyboard_set(a->value);
	else if (may && a->what == PLACE_SCREEN)
		screen_set(a->value);
	else if (may && a->what == PLACE_CLOCK) {
		if (strcmp(a->value, "local") == 0)
			write_file(CLOCK_FILE, "", 0);
		else
			unlink(file_at(CLOCK_FILE));
	}
	/* The computer's clock is off by something else now. */
	if (may && (a->what == PLACE_ZONE || a->what == PLACE_CLOCK))
		helper((char *const[]){ "/sbin/adjkerntz", "-a", NULL });
	look(s);
	s->manages = may;
}

/* ---- The desktop's side ---- */

struct place_state place;
static bool known;

void
place_pretend(const char *folder)
{
	snprintf(under, sizeof(under), "%s", folder);
}

static bool
ask(enum place_what what, const char *value)
{
	struct place_ask a = { .what = what };

	snprintf(a.value, sizeof(a.value), "%s", value);
	if (under[0] != '\0') {
		place_serve(&a, true, &place);
		return true;
	}
	return session_place(&a, &place);
}

/* Programs look at this file once. This one has to look again. */
static void
clock_again(void)
{
	char path[PATH_MAX + 1];

	path[0] = ':';
	snprintf(path + 1, sizeof(path) - 1, "%s", file_at("/etc/localtime"));
	setenv("TZ", access(path + 1, R_OK) == 0 ? "UTC0" : "", 1);
	tzset();
	if (under[0] != '\0')
		setenv("TZ", path, 1);
	else
		unsetenv("TZ");
	tzset();
}

void
place_start(void)
{
	known = ask(PLACE_LOOK, "");
	if (known && under[0] != '\0')
		clock_again();
	keys_layouts(settings.keyboard[0] != '\0' ? settings.keyboard :
	    place.keyboard, settings.keyboard2);
}

bool
place_known(void)
{
	return known;
}

bool
place_set(enum place_what what, const char *value)
{
	if (!ask(what, value))
		return false;
	if (what == PLACE_ZONE)
		clock_again();
	return what == PLACE_ZONE ? strcmp(place.zone, value) == 0 :
	    what == PLACE_KEYBOARD ? strcmp(place.keyboard, value) == 0 :
	    what == PLACE_SCREEN ? strcmp(place.screen, value) == 0 :
	    place.local == (strcmp(value, "local") == 0);
}

/* ---- Time zones ---- */

static struct zone *zones;
static int nzones;

/* The countries' names, by their two letters */
static char country[26][26][40];

static void
countries_read(void)
{
	/* Linux has one from the same people as the zones, and FreeBSD its own,
	 * with two more columns. */
	static const char *const files[] = { ZONEINFO "/iso3166.tab",
	    "/usr/share/misc/iso3166" };
	char line[256], *p;
	size_t i;
	FILE *f;

	for (i = 0; i < 2; i++) {
		f = fopen(file_at(files[i]), "r");
		if (f == NULL)
			continue;
		while (fgets(line, sizeof(line), f) != NULL) {
			p = strrchr(line, '\t');
			if (line[0] < 'A' || line[0] > 'Z' || line[1] < 'A' ||
			    line[1] > 'Z' || p == NULL)
				continue;
			p[strcspn(p, "\n")] = '\0';
			/* "Bolivia, Plurinational State of" */
			p[1 + strcspn(p + 1, ",(")] = '\0';
			snprintf(country[line[0] - 'A'][line[1] - 'A'],
			    sizeof(country[0][0]), "%.39s", p + 1);
		}
		fclose(f);
		return;
	}
}

static int
by_name(const void *a, const void *b)
{
	return strcmp(((const struct zone *)a)->name, ((const struct zone *)
	    b)->name);
}

static void
zone_add(const char *id, const char *land, const char *more)
{
	const char *name = strrchr(id, '/');
	struct zone *bigger, *z;
	char *p;

	if (nzones % 64 == 0) {
		bigger = realloc(zones, sizeof(*zones) * (size_t)(nzones +
		    64));
		if (bigger == NULL)
			return;
		zones = bigger;
	}
	z = &zones[nzones++];
	snprintf(z->id, sizeof(z->id), "%.47s", id);
	snprintf(z->name, sizeof(z->name), "%.47s", name != NULL ? name + 1 :
	    id);
	for (p = z->name; *p != '\0'; p++)
		if (*p == '_')
			*p = ' ';
	snprintf(z->more, sizeof(z->more), "%.39s%s%.60s", land, more[0] !=
	    '\0' ? ", " : "", more);
}

static void
zones_read(void)
{
	char line[256], *id, *more, *end;
	FILE *f;

	if (zones != NULL)
		return;
	countries_read();
	zone_add("UTC", "The same everywhere", "");
	f = fopen(file_at(ZONEINFO "/zone.tab"), "r");
	if (f == NULL)
		return;
	while (fgets(line, sizeof(line), f) != NULL) {
		line[strcspn(line, "\n")] = '\0';
		if (line[0] < 'A' || line[0] > 'Z' || line[1] < 'A' || line[1] >
		    'Z' || (id = strchr(line, '\t')) == NULL ||
		    (id = strchr(id + 1, '\t')) == NULL)
			continue;
		more = "";
		end = strchr(++id, '\t');
		if (end != NULL) {
			*end = '\0';
			more = end + 1;
		}
		zone_add(id, country[line[0] - 'A'][line[1] - 'A'], more);
	}
	fclose(f);
	qsort(zones + 1, (size_t)nzones - 1, sizeof(*zones), by_name);
}

int
zones_count(void)
{
	zones_read();
	return nzones;
}

const struct zone *
zone_at(int i)
{
	return &zones[i];
}

int
zone_find(const char *id)
{
	int i;

	zones_read();
	if (id[0] == '\0')
		id = "UTC";
	for (i = 0; i < nzones; i++)
		if (strcmp(zones[i].id, id) == 0)
			return i;
	return -1;
}
