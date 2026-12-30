/* SPDX-License-Identifier: 0BSD */
/* Apps that aren't part of the desktop. Each has a small text file whose name
 * ends in .app, which README.md describes. */
#include <sys/stat.h>

#include <dirent.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include "programs.h"
#include "settings.h"

enum { MOST = 1024 };

struct installed {
	struct program p;	/* has to be the first */
	char file[PATH_MAX];
	struct timespec changed;
	bool here, hidden, terminal;
	char split;		/* what's between the words of "run" */
	char name[64], words[128], run[512], opens[128];
	char kind[96];		/* what its windows call themselves */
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

static void
data_folder(char *path, size_t room, const char *in)
{
	const char *data = getenv("XDG_DATA_HOME");

	if (data != NULL && data[0] == '/')
		snprintf(path, room, "%s%s", data, in);
	else
		snprintf(path, room, "%s/.local/share%s", home_folder(), in);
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

/* The other desktops' way to say what an app is: NAME.desktop */
static struct surface *
picture_named(const char *name)
{
	static const char *const sizes[] = { "64x64", "48x48", "128x128",
	    "96x96", "256x256", "32x32" };
	const char *data = getenv("XDG_DATA_DIRS");
	char path[PATH_MAX], own[PATH_MAX];
	struct surface *s = NULL;
	const char *d, *in = own;
	size_t i, n;

	if (name[0] == '\0' || strstr(name, "..") != NULL)
		return NULL;
	if (name[0] == '/')
		return picture_near(name, name);
	data_folder(own, sizeof(own), "");
	for (d = data != NULL ? data : "/usr/local/share:/usr/share";
	    s == NULL; ) {
		n = strcspn(in, in == own ? "" : ":");
		for (i = 0; i <= sizeof(sizes) / sizeof(*sizes) && s == NULL;
		    i++) {
			if (i < sizeof(sizes) / sizeof(*sizes))
				snprintf(path, sizeof(path), "%.*s/icons/"
				    "hicolor/%s/apps/%s.png", (int)n, in,
				    sizes[i], name);
			else
				snprintf(path, sizeof(path),
				    "%.*s/pixmaps/%s.png", (int)n, in, name);
			if (access(path, R_OK) == 0)
				s = picture_near(path, path);
		}
		in = in == own ? d : in + n + (in[n] == ':');
		if (*in == '\0')
			break;
	}
	return s;
}

/* A command as they write it: with quotes, and with letters after a percent
 * sign where files would be. */
static void
command_read(struct installed *a, const char *s)
{
	size_t n = 0;
	bool quoted = false;

	a->split = 31;
	for (; *s != '\0' && n + 1 < sizeof(a->run); s++) {
		if (*s == '"')
			quoted = !quoted;
		else if (*s == ' ' && !quoted)
			a->run[n++] = a->split;
		else if (*s == '%' && s[1] != '\0') {
			if (*++s == '%')
				a->run[n++] = '%';
		} else {
			if (*s == '\\' && s[1] != '\0')
				s++;
			a->run[n++] = *s;
		}
	}
	a->run[n] = '\0';
}

static bool
there(const char *program)
{
	const char *in = getenv("PATH");
	char path[PATH_MAX];
	size_t n;

	if (strchr(program, '/') != NULL)
		return access(program, X_OK) == 0;
	for (; in != NULL && *in != '\0'; in += n + (in[n] == ':')) {
		n = strcspn(in, ":");
		snprintf(path, sizeof(path), "%.*s/%s", (int)n, in, program);
		if (access(path, X_OK) == 0)
			return true;
	}
	return false;
}

static void
read_theirs(struct installed *a, FILE *f, char *icon, size_t room)
{
	char row[1024];
	bool in = false;

	while (fgets(row, sizeof(row), f) != NULL) {
		char *is = strchr(row, '=');

		row[strcspn(row, "\r\n")] = '\0';
		if (row[0] == '[')
			in = strcmp(row, "[Desktop Entry]") == 0;
		if (!in || is == NULL || row[0] == '#')
			continue;
		*is++ = '\0';
		row[strcspn(row, " ")] = '\0';
		is += strspn(is, " ");
		if (strcmp(row, "Name") == 0)
			snprintf(a->name, sizeof(a->name), "%s", is);
		else if (strcmp(row, "Exec") == 0)
			command_read(a, is);
		else if (strcmp(row, "Icon") == 0)
			snprintf(icon, room, "%s", is);
		else if (strcmp(row, "Keywords") == 0)
			snprintf(a->words, sizeof(a->words), "%s", is);
		else if (strcmp(row, "StartupWMClass") == 0)
			snprintf(a->kind, sizeof(a->kind), "%s", is);
		else if (strcmp(row, "Terminal") == 0)
			a->terminal = strcmp(is, "true") == 0;
		else if ((strcmp(row, "NoDisplay") == 0 || strcmp(row,
		    "Hidden") == 0) && strcmp(is, "true") == 0)
			a->hidden = true;
		else if ((strcmp(row, "Type") == 0 && strcmp(is,
		    "Application") != 0) || (strcmp(row, "TryExec") == 0 &&
		    !there(is)) || (strcmp(row, "OnlyShowIn") == 0 &&
		    strstr(is, "BDE") == NULL))
			a->hidden = true;
	}
}

static void
read_ours(struct installed *a, FILE *f, char *icon, size_t room)
{
	char row[512];

	a->split = ' ';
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
			snprintf(icon, room, "%s", is);
	}
}

static void
load(const char *file, const struct stat *st, bool ours)
{
	char icon[256] = "";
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
		(ours ? read_ours : read_theirs)(a, f, icon, sizeof(icon));
		fclose(f);
		snprintf(a->file, sizeof(a->file), "%s", file);
		a->changed = st->st_mtim;
		a->p = (struct program){ a->name, ICON_APP, NULL, a->words };
		a->pic = ours ? picture_near(file, icon) :
		    picture_named(icon);
		list[nlist++] = a;
	}
	if (a->name[0] == '\0' || a->run[0] == '\0' || a->hidden)
		return;
	/* The first one of a name counts: the user's own, usually. */
	for (i = 0; i < nlist; i++)
		if (list[i]->here && strcmp(list[i]->name, a->name) == 0)
			return;
	a->here = true;
}

static void
look_in(const char *folder, const char *ending)
{
	DIR *dir = opendir(folder);
	struct dirent *d;

	while (dir != NULL && (d = readdir(dir)) != NULL) {
		size_t n = strlen(d->d_name);
		char file[PATH_MAX];
		struct stat st;

		if (n <= strlen(ending) || strcmp(d->d_name + n -
		    strlen(ending), ending) != 0 ||
		    snprintf(file, sizeof(file), "%s/%s", folder, d->d_name) >=
		    (int)sizeof(file) || stat(file, &st) < 0 ||
		    !S_ISREG(st.st_mode))
			continue;
		load(file, &st, strcmp(ending, ".app") == 0);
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
	const char *in = getenv("XDG_DATA_DIRS");
	char path[PATH_MAX];
	size_t n;
	int i;

	for (i = 0; i < nlist; i++)
		list[i]->here = false;
	data_folder(path, sizeof(path), "/bde/apps");
	look_in(path, ".app");
	if (beside[0] != '\0')
		look_in(beside, ".app");
	look_in(PREFIX "/share/bde/apps", ".app");
	data_folder(path, sizeof(path), "/applications");
	look_in(path, ".desktop");
	for (in = in != NULL ? in : "/usr/local/share:/usr/share"; *in !=
	    '\0'; in += n + (in[n] == ':')) {
		n = strcspn(in, ":");
		snprintf(path, sizeof(path), "%.*s/applications", (int)n, in);
		look_in(path, ".desktop");
	}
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

/* The same for a window that says "org.example.Thing", or something like it */
const struct surface *
program_icon_for(const char *kind)
{
	int i;

	if (nlist == 0)
		programs_load();
	for (i = 0; i < nlist && kind[0] != '\0'; i++) {
		const char *base = strrchr(list[i]->file, '/') + 1;
		size_t n = strcspn(base, ".");

		if (strlen(base) > 8)
			n = strlen(base) - 8;	/* .desktop */
		if ((strncasecmp(base, kind, n) == 0 && kind[n] == '\0') ||
		    strcasecmp(list[i]->kind, kind) == 0 ||
		    strcasecmp(list[i]->name, kind) == 0)
			if (list[i]->pic != NULL)
				return list[i]->pic;
	}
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
	char words[sizeof(a->run)], near[PATH_MAX + 512], *argv[32], *s;
	const char between[] = { a->split, '\0' };
	int n = 0;

	if (p->open != NULL) {
		p->open();
		return;
	}
	snprintf(words, sizeof(words), "%s", a->run);
	for (s = strtok(words, between); s != NULL && n < 30; s =
	    strtok(NULL, between))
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
	if (a->terminal)
		terminal_open(NULL, argv);
	else
		run(argv);
}
