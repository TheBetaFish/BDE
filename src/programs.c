/* SPDX-License-Identifier: 0BSD */
/* Apps that aren't part of the desktop. Each has a small text file whose name
 * ends in .app, which README.md describes. */
#include <sys/stat.h>

#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "programs.h"
#include "settings.h"

enum { MOST = 256 };

struct installed {
	struct program p;	/* has to be the first */
	char file[PATH_MAX];
	struct timespec changed;
	bool here;
	char name[64], words[128], run[256], opens[128];
	struct surface *pic;
};

/* Nothing is ever taken from this list, as windows use the pictures. */
static struct installed *list[MOST];
static int nlist;
static char beside[PATH_MAX];

void
programs_start(const char *self)
{
	char full[PATH_MAX], *slash;

	/* Started from the folder it was built in, it finds its apps there. */
	if (strchr(self, '/') == NULL || realpath(self, full) == NULL)
		return;
	slash = strrchr(full, '/');
	*slash = '\0';
	if (snprintf(beside, sizeof(beside), "%s/apps", full) >=
	    (int)sizeof(beside))
		beside[0] = '\0';
}

static struct surface *
picture_near(const char *file, const char *name)
{
	const char *slash = strrchr(file, '/');
	char path[PATH_MAX + 64];
	struct surface *s;

	if (name[0] == '\0')
		return NULL;
	if (name[0] == '/')
		snprintf(path, sizeof(path), "%s", name);
	else
		snprintf(path, sizeof(path), "%.*s/%s", (int)(slash - file),
		    file, name);
	s = picture_load(path);
	if (s != NULL && (s->w > 1024 || s->h > 1024)) {
		surface_free(s);
		return NULL;
	}
	return s;
}

static void
load(const char *file, const struct stat *st)
{
	char row[512], icon[256] = "";
	struct installed *a;
	FILE *f;
	int i;

	for (i = 0; i < nlist; i++)
		if (strcmp(list[i]->file, file) == 0 &&
		    list[i]->changed.tv_sec == st->st_mtim.tv_sec &&
		    list[i]->changed.tv_nsec == st->st_mtim.tv_nsec)
			break;
	if (i < nlist)
		a = list[i];
	else {
		if (nlist == MOST || (f = fopen(file, "r")) == NULL)
			return;
		a = calloc(1, sizeof(*a));
		if (a == NULL) {
			fclose(f);
			return;
		}
		while (fgets(row, sizeof(row), f) != NULL) {
			char *is = strchr(row, '=');

			row[strcspn(row, "\r\n")] = '\0';
			if (is == NULL || row[0] == '#')
				continue;
			*is++ = '\0';
			if (strcmp(row, "name") == 0)
				snprintf(a->name, sizeof(a->name), "%s", is);
			else if (strcmp(row, "run") == 0)
				snprintf(a->run, sizeof(a->run), "%s", is);
			else if (strcmp(row, "words") == 0)
				snprintf(a->words, sizeof(a->words), "%s", is);
			else if (strcmp(row, "opens") == 0)
				snprintf(a->opens, sizeof(a->opens), "%s", is);
			else if (strcmp(row, "icon") == 0)
				snprintf(icon, sizeof(icon), "%s", is);
		}
		fclose(f);
		snprintf(a->file, sizeof(a->file), "%s", file);
		a->changed = st->st_mtim;
		a->p = (struct program){ a->name, ICON_APP, NULL, a->words };
		a->pic = picture_near(file, icon);
		list[nlist++] = a;
	}
	if (a->name[0] == '\0' || a->run[0] == '\0')
		return;
	/* The first one of a name counts: the user's own, usually. */
	for (i = 0; i < nlist; i++)
		if (list[i]->here && strcmp(list[i]->name, a->name) == 0)
			return;
	a->here = true;
}

static void
look_in(const char *folder)
{
	DIR *dir = opendir(folder);
	struct dirent *d;

	while (dir != NULL && (d = readdir(dir)) != NULL) {
		size_t n = strlen(d->d_name);
		char file[PATH_MAX];
		struct stat st;

		if (n < 5 || strcmp(d->d_name + n - 4, ".app") != 0 ||
		    snprintf(file, sizeof(file), "%s/%s", folder, d->d_name) >=
		    (int)sizeof(file) || stat(file, &st) < 0 ||
		    !S_ISREG(st.st_mode))
			continue;
		load(file, &st);
	}
	if (dir != NULL)
		closedir(dir);
}

static int
by_name(const void *a, const void *b)
{
	const struct installed *const *x = a, *const *y = b;

	return strcmp((*x)->name, (*y)->name);
}

void
programs_load(void)
{
	const char *data = getenv("XDG_DATA_HOME");
	char path[PATH_MAX];
	int i;

	for (i = 0; i < nlist; i++)
		list[i]->here = false;
	if (data != NULL && data[0] == '/')
		snprintf(path, sizeof(path), "%s/bde/apps", data);
	else
		snprintf(path, sizeof(path), "%s/.local/share/bde/apps",
		    home_folder());
	look_in(path);
	if (beside[0] != '\0')
		look_in(beside);
	look_in(PREFIX "/share/bde/apps");
	qsort(list, nlist, sizeof(*list), by_name);
}

int
programs_installed(const struct program **found, int room)
{
	int i, n = 0;

	for (i = 0; i < nlist && n < room; i++)
		if (list[i]->here)
			found[n++] = &list[i]->p;
	return n;
}

const struct surface *
program_icon(const char *name)
{
	int i;

	if (nlist == 0)
		programs_load();
	for (i = 0; i < nlist; i++)
		if (list[i]->here && strcmp(list[i]->name, name) == 0)
			return list[i]->pic;
	return NULL;
}

int
programs_for(const char *file, const struct program **found, int room)
{
	int i, n = 0;

	for (i = 0; i < nlist && n < room; i++)
		if (list[i]->here && list[i]->opens[0] != '\0' &&
		    has_ending(file, list[i]->opens))
			found[n++] = &list[i]->p;
	return n;
}

/* Where its name is in the list of those in the bar */
static char *
pin_find(const char *name)
{
	size_t n = strlen(name);
	char *s = settings.apps;

	while (*s != '\0') {
		if (strncmp(s, name, n) == 0 && s[n] == ';')
			return s;
		s += strcspn(s, ";");
		s += *s == ';';
	}
	return NULL;
}

bool
program_pinned(const struct program *p)
{
	int i;

	for (i = 0; i < nprograms; i++)
		if (p == &programs[i])
			return settings.pins >> i & 1;
	return pin_find(p->name) != NULL;
}

void
program_pin(const struct program *p)
{
	size_t used = strlen(settings.apps), n = strlen(p->name) + 1;
	char *at;
	int i;

	for (i = 0; i < nprograms; i++)
		if (p == &programs[i]) {
			settings.pins ^= 1 << i;
			return;
		}
	at = pin_find(p->name);
	if (at != NULL)
		memmove(at, at + n, strlen(at + n) + 1);
	else if (strchr(p->name, ';') == NULL && used + n <
	    sizeof(settings.apps))
		snprintf(settings.apps + used, sizeof(settings.apps) - used,
		    "%s;", p->name);
}

int
programs_pinned(const struct program **found, int room)
{
	const char *s = settings.apps;
	int i, n = 0;

	for (i = 0; i < nprograms && n < room; i++)
		if (settings.pins >> i & 1)
			found[n++] = &programs[i];
	/* In the order that they were put there. */
	while (*s != '\0' && n < room) {
		size_t length = strcspn(s, ";");

		for (i = 0; i < nlist; i++)
			if (list[i]->here && strlen(list[i]->name) == length &&
			    strncmp(list[i]->name, s, length) == 0) {
				found[n++] = &list[i]->p;
				break;
			}
		s += length + (s[length] == ';');
	}
	return n;
}

void
program_run(const struct program *p, const char *file)
{
	const struct installed *a = (const struct installed *)p;
	const char *slash = strrchr(a->file, '/');
	char words[sizeof(a->run)], near[PATH_MAX + 256], *argv[32], *s;
	int n = 0;

	if (p->open != NULL) {
		p->open();
		return;
	}
	snprintf(words, sizeof(words), "%s", a->run);
	for (s = strtok(words, " "); s != NULL && n < 30; s = strtok(NULL,
	    " "))
		argv[n++] = s;
	if (n == 0)
		return;
	if (file != NULL)
		argv[n++] = (char *)file;
	argv[n] = NULL;
	/* What's next to the file comes before what's installed. */
	if (strchr(argv[0], '/') == NULL) {
		snprintf(near, sizeof(near), "%.*s/%s", (int)(slash - a->file),
		    a->file, argv[0]);
		if (access(near, X_OK) == 0)
			argv[0] = near;
	} else if (access(argv[0], X_OK) < 0) {
		toast("%s can't be started: %s isn't there", a->name, argv[0]);
		return;
	}
	run(argv);
}
