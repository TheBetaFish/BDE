/* SPDX-License-Identifier: 0BSD */
/* The file browser. Nothing it does deletes anything for good, other than
 * emptying the trash. */
#include <sys/stat.h>
#include <sys/statvfs.h>
#include <sys/wait.h>

#include <dirent.h>
#include <errno.h>
#include <fcntl.h>
#include <limits.h>
#include <pthread.h>
#include <signal.h>
#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>
#include <unistd.h>

#include "disks.h"
#include "look.h"
#include "programs.h"

enum { HEAD = 34, FOOT = 40, STATUS = 20, NAMES = 21, ROW = 22, SIDE = 150,
	PLACE = 25, CELL_W = 126, CELL_H = 116,
	THUMB_W = 104, THUMB_H = 72 };

struct entry {
	char *name;
	bool folder, link, on;		/* on: it's one of those selected */
	bool tried;			/* no use in looking for its picture */
	off_t size;
	time_t time;
	enum icon icon;
	struct surface *thumb;
};

struct files {
	char path[PATH_MAX];
	struct entry *entries;
	int n, at, hover;		/* at: where the keys go from */
	struct scroll scroll;
	char error[160];
	int over;		/* a button in the head, or a place + 10 */
	struct field typed;	/* the path, while it's edited */
	bool typing;
	bool picking;		/* it's only open for this: */
	struct pick pick;
	char endings[128];
	struct field name;	/* what to save it as */
	struct timespec changed;	/* the folder, when it was read */
	int64_t look_at;		/* when to look at it again */
	off_t room;		/* that's left on the disk, or -1 */
	int job;		/* what cp or mv has to say, or -1 */
	char said[256];
	size_t nsaid;
};

/* Files that were copied or cut. */
static struct {
	char **paths;
	int n;
	bool cut;
} clip;

static const struct app files_app;

/* ---- Reading a folder ---- */

static int
by_order(const void *a, const void *b)
{
	const struct entry *x = a, *y = b;
	int c = 0;

	if (x->folder != y->folder)
		return x->folder ? -1 : 1;
	if (settings.files_sort == 1)
		c = x->size < y->size ? 1 : x->size > y->size ? -1 : 0;
	else if (settings.files_sort == 2)
		c = x->time < y->time ? 1 : x->time > y->time ? -1 : 0;
	if (c == 0)
		c = strcasecmp(x->name, y->name);
	if (c == 0)
		c = strcmp(x->name, y->name);
	return settings.files_reverse ? -c : c;
}

static void
forget(struct entry *entries, int n)
{
	int i;

	for (i = 0; i < n; i++) {
		free(entries[i].name);
		surface_free(entries[i].thumb);
	}
	free(entries);
}

static bool in_trash(struct files *f);
static bool trash_folder(char *path, const char *in);
static struct rect view(struct window *w);
static struct rect item_rect(struct window *w, int i);

static void
measure(struct window *w)
{
	struct files *f = w->data;
	struct rect v = view(w);
	int all = 0;

	if (f->n > 0) {
		struct rect last = item_rect(w, f->n - 1);

		all = last.y + last.h - v.y + (int)f->scroll.at +
		    (settings.files_grid ? 6 : 0);
	}
	scroll_size(&f->scroll, all, v.h);
}

static void
item_show(struct window *w, int i)
{
	struct files *f = w->data;
	struct rect r = item_rect(w, i);
	int y = r.y - view(w).y + (int)f->scroll.at;

	scroll_show(w, &f->scroll, y - 3, y + r.h + 3);
}

/* Some folders in the user's own have a use that everyone knows. */
static enum icon
folder_icon(const char *in, const char *name)
{
	const char *home = getenv("HOME");

	if (home == NULL || strcmp(in, home) != 0)
		return ICON_FOLDER;
	return strcmp(name, "Documents") == 0 ? ICON_DOCUMENTS :
	    strcmp(name, "Downloads") == 0 ? ICON_DOWNLOADS :
	    strcmp(name, "Pictures") == 0 ? ICON_PICTURES : ICON_FOLDER;
}

/* Read the folder. When it's the same one again, what's selected and where
 * it's scrolled to stay the same. */
static void
load(struct window *w, const char *select, bool again)
{
	struct files *f = w->data;
	struct entry *old = f->entries;
	int nold = f->n, room = 0, i, k;
	char was[NAME_MAX + 1] = "";
	struct statvfs disk;
	struct dirent *d;
	struct stat st;
	DIR *dir;

	if (again && f->at >= 0 && f->at < f->n)
		snprintf(was, sizeof(was), "%s", f->entries[f->at].name);
	else if (select != NULL)
		snprintf(was, sizeof(was), "%s", select);
	f->entries = NULL;
	f->n = 0;
	f->error[0] = '\0';
	f->at = -1;
	f->hover = -1;
	if (!again)
		f->scroll = (struct scroll){ 0 };
	if (!f->picking)
		window_title(w, in_trash(f) ? "Trash" : strcmp(f->path,
		    home_folder()) == 0 ? "Home" : base_name(f->path));
	window_dirty(w);
	f->room = statvfs(f->path, &disk) == 0 ? (off_t)disk.f_bavail *
	    (off_t)disk.f_frsize : -1;
	f->changed = (struct timespec){ 0 };
	if (stat(f->path, &st) == 0)
		f->changed = st.st_mtim;
	dir = opendir(f->path);
	if (dir == NULL)
		snprintf(f->error, sizeof(f->error),
		    "This folder can't be opened: %s", strerror(errno));
	while (dir != NULL && (d = readdir(dir)) != NULL) {
		struct entry e = { 0 };

		if (strcmp(d->d_name, ".") == 0 ||
		    strcmp(d->d_name, "..") == 0 ||
		    (d->d_name[0] == '.' && !settings.files_hidden))
			continue;
		if (fstatat(dirfd(dir), d->d_name, &st,
		    AT_SYMLINK_NOFOLLOW) == 0) {
			e.link = S_ISLNK(st.st_mode);
			if (!e.link || fstatat(dirfd(dir), d->d_name, &st,
			    0) == 0) {
				e.folder = S_ISDIR(st.st_mode);
				e.size = st.st_size;
			}
			e.time = st.st_mtime;
		}
		if (f->picking && !e.folder && !(f->pick.endings == NULL ?
		    is_picture(d->d_name) : has_ending(d->d_name,
		    f->pick.endings)))
			continue;
		e.icon = e.folder ? folder_icon(f->path, d->d_name) :
		    is_picture(d->d_name) ? ICON_PICTURE : ICON_FILE;
		if (f->n == room) {
			struct entry *more;

			room = room > 0 ? room * 2 : 64;
			more = realloc(f->entries, room * sizeof(*more));
			if (more == NULL)
				break;
			f->entries = more;
		}
		e.name = strdup(d->d_name);
		if (e.name == NULL)
			break;
		f->entries[f->n++] = e;
	}
	if (dir != NULL)
		closedir(dir);
	if (f->n > 0)
		qsort(f->entries, f->n, sizeof(*f->entries), by_order);
	for (i = 0; i < f->n; i++) {
		struct entry *e = &f->entries[i];

		if (was[0] != '\0' && strcmp(e->name, was) == 0) {
			f->at = i;
			e->on = !again;
		}
		for (k = 0; k < nold && again; k++)
			if (strcmp(old[k].name, e->name) == 0) {
				e->on = old[k].on;
				if (old[k].time == e->time &&
				    old[k].size == e->size) {
					e->thumb = old[k].thumb;
					e->tried = old[k].tried;
					old[k].thumb = NULL;
				}
				break;
			}
	}
	forget(old, nold);
	measure(w);
	if (!again && f->at >= 0)
		item_show(w, f->at);
	window_tick(w, 0);
}

static bool
path_of(struct files *f, int i, char *path)
{
	return snprintf(path, PATH_MAX, "%s%s%s", f->path,
	    strcmp(f->path, "/") == 0 ? "" : "/", f->entries[i].name) <
	    PATH_MAX;
}

static void
go(struct window *w, const char *path)
{
	struct files *f = w->data;
	char to[PATH_MAX];

	if (path[0] == '~' && (path[1] == '/' || path[1] == '\0'))
		snprintf(to, sizeof(to), "%s%s", home_folder(), path + 1);
	else if (strcmp(path, "Trash") == 0)
		trash_folder(to, "/files");
	else
		snprintf(to, sizeof(to), "%s", path);
	if (to[0] != '/') {
		toast("There's no folder called %s", path);
		return;
	}
	while (strlen(to) > 1 && to[strlen(to) - 1] == '/')
		to[strlen(to) - 1] = '\0';
	memcpy(f->path, to, strlen(to) + 1);
	f->typing = false;
	load(w, NULL, false);
}

static void
go_up(struct window *w)
{
	struct files *f = w->data;
	char *slash = strrchr(f->path, '/'), from[NAME_MAX + 1];

	if (slash == NULL || slash[1] == '\0')
		return;
	snprintf(from, sizeof(from), "%s", slash + 1);
	if (slash == f->path)
		slash++;
	*slash = '\0';
	load(w, from, false);
}

/* Other windows that show this folder look at it again soon. */
void
files_changed(const char *folder)
{
	struct window *w = NULL;

	while ((w = window_next(&files_app, w)) != NULL) {
		struct files *f = w->data;

		if (strcmp(f->path, folder) == 0) {
			f->look_at = 0;
			window_tick(w, 0);
		}
	}
}

static void
all_look(void)
{
	struct window *w = NULL;

	while ((w = window_next(&files_app, w)) != NULL)
		load(w, NULL, true);
}

/* ---- Small pictures, made one after the other on the side ---- */

static struct {
	bool busy;
	atomic_bool done;
	pthread_t thread;
	unsigned id;
	char path[PATH_MAX], name[NAME_MAX + 1];
	struct surface *result;
} thumb;

static void *
thumb_run(void *arg)
{
	struct surface *s = picture_load(thumb.path);

	(void)arg;
	if (s != NULL) {
		float sx = (float)THUMB_W / s->w, sy = (float)THUMB_H / s->h;
		float k = sx < sy ? sx : sy;
		int w = (int)(s->w * k), h = (int)(s->h * k);

		if (k < 1) {
			thumb.result = surface_scaled(s, w < 1 ? 1 : w,
			    h < 1 ? 1 : h);
			surface_free(s);
		} else
			thumb.result = s;
	}
	atomic_store(&thumb.done, true);
	return NULL;
}

/* Take what's ready, and start with the next one that can be seen. */
static bool
thumbs_step(struct window *w)
{
	struct files *f = w->data;
	struct rect v = view(w);
	sigset_t all, old;
	int i;

	if (thumb.busy && !atomic_load(&thumb.done))
		return true;
	if (thumb.busy) {
		struct window *to = window_find(thumb.id);

		pthread_join(thumb.thread, NULL);
		thumb.busy = false;
		if (to != NULL && to->app == &files_app) {
			struct files *g = to->data;

			for (i = 0; i < g->n; i++)
				if (strcmp(g->entries[i].name, thumb.name) ==
				    0 && g->entries[i].thumb == NULL) {
					g->entries[i].thumb = thumb.result;
					thumb.result = NULL;
					window_dirty(to);
				}
		}
		surface_free(thumb.result);
		thumb.result = NULL;
	}
	if (!settings.files_grid)
		return false;
	for (i = 0; i < f->n; i++) {
		struct entry *e = &f->entries[i];

		if (e->icon != ICON_PICTURE || e->tried ||
		    rect_empty(rect_and(item_rect(w, i), v)))
			continue;
		e->tried = true;
		if (!path_of(f, i, thumb.path))
			continue;
		snprintf(thumb.name, sizeof(thumb.name), "%s", e->name);
		thumb.id = w->id;
		atomic_store(&thumb.done, false);
		sigfillset(&all);
		pthread_sigmask(SIG_SETMASK, &all, &old);
		thumb.busy = pthread_create(&thumb.thread, NULL, thumb_run,
		    NULL) == 0;
		pthread_sigmask(SIG_SETMASK, &old, NULL);
		return thumb.busy;
	}
	return false;
}

/* ---- Copying, moving and the trash ---- */

static void
make_path(char *path)
{
	char *p;

	for (p = path + 1; *p != '\0'; p++)
		if (*p == '/') {
			*p = '\0';
			mkdir(path, 0700);
			*p = '/';
		}
	mkdir(path, 0700);
}

/* The trash is where other desktops have it, too. */
static bool
trash_folder(char *path, const char *in)
{
	const char *data = getenv("XDG_DATA_HOME");

	if (data != NULL && data[0] == '/')
		return snprintf(path, PATH_MAX, "%s/Trash%s", data, in) <
		    PATH_MAX;
	return snprintf(path, PATH_MAX, "%s/.local/share/Trash%s",
	    home_folder(), in) < PATH_MAX;
}

static bool
in_trash(struct files *f)
{
	char path[PATH_MAX];

	return trash_folder(path, "/files") && strcmp(path, f->path) == 0;
}

/* Run cp or mv for each pair of paths, one after the other. What they
 * complain about comes back to the window. */
static void
job_start(struct window *w, const char *tool, char **pairs, int n)
{
	struct files *f = w->data;
	int fds[2] = { -1, -1 }, i;
	pid_t pid;

	if (n > 0 && pipe(fds) == 0) {
		fcntl(fds[0], F_SETFD, FD_CLOEXEC);
		fcntl(fds[0], F_SETFL, O_NONBLOCK);
		pid = fork();
		if (pid == 0) {
			setsid();
			signal(SIGCHLD, SIG_DFL);
			dup2(fds[1], 2);
			close(fds[0]);
			close(fds[1]);
			for (i = 0; i < n; i++) {
				pid = fork();
				if (pid == 0) {
					if (strcmp(tool, "cp") == 0)
						execlp("cp", "cp", "-Rp",
						    pairs[2 * i], pairs[2 * i +
						    1], (char *)NULL);
					else
						execlp("mv", "mv",
						    pairs[2 * i], pairs[2 * i +
						    1], (char *)NULL);
					_exit(127);
				}
				waitpid(pid, NULL, 0);
			}
			_exit(0);
		}
		close(fds[1]);
		if (pid > 0) {
			f->job = fds[0];
			f->nsaid = 0;
		} else
			close(fds[0]);
	}
	for (i = 0; i < 2 * n; i++)
		free(pairs[i]);
	free(pairs);
}

static int
files_fd(struct window *w)
{
	return ((struct files *)w->data)->job;
}

static void
files_readable(struct window *w)
{
	struct files *f = w->data;
	char buf[512];
	ssize_t n = read(f->job, buf, sizeof(buf));

	if (n > 0) {
		size_t room = sizeof(f->said) - 1 - f->nsaid;

		room = room > (size_t)n ? (size_t)n : room;
		memcpy(f->said + f->nsaid, buf, room);
		f->nsaid += room;
		return;
	}
	if (n < 0 && (errno == EAGAIN || errno == EINTR))
		return;
	close(f->job);
	f->job = -1;
	f->said[f->nsaid] = '\0';
	f->said[strcspn(f->said, "\n")] = '\0';
	if (f->nsaid > 0)
		toast("%s", f->said);
	else
		toast("Done");
	all_look();
}

/* Is it the folder itself, or something in it? */
static bool
within(const char *path, const char *folder)
{
	size_t n = strlen(folder);

	return strncmp(path, folder, n) == 0 && (path[n] == '\0' ||
	    path[n] == '/' || strcmp(folder, "/") == 0);
}

static void
clip_take(struct files *f, bool cut)
{
	char path[PATH_MAX];
	int i;

	for (i = 0; i < clip.n; i++)
		free(clip.paths[i]);
	free(clip.paths);
	clip.n = 0;
	clip.cut = cut;
	clip.paths = calloc(f->n + 1, sizeof(*clip.paths));
	for (i = 0; i < f->n && clip.paths != NULL; i++)
		if (f->entries[i].on && path_of(f, i, path) &&
		    (clip.paths[clip.n] = strdup(path)) != NULL)
			clip.n++;
	if (clip.n > 0)
		toast(cut ? "%d to be moved: now paste it somewhere" :
		    "%d copied: now paste it somewhere", clip.n);
}

static void
clip_paste(struct window *w)
{
	struct files *f = w->data;
	char **pairs = calloc(2 * clip.n + 1, sizeof(*pairs));
	char to[PATH_MAX];
	bool done = false;
	int i, n = 0;

	if (pairs == NULL || clip.n == 0 || f->job >= 0) {
		if (f->job >= 0)
			toast("Still busy with the last ones");
		free(pairs);
		return;
	}
	for (i = 0; i < clip.n; i++) {
		const char *from = clip.paths[i], *name = base_name(from);

		if (within(f->path, from)) {
			toast("A folder can't go into itself");
			continue;
		}
		/* Moving something to where it is changes nothing. */
		if (clip.cut && snprintf(to, sizeof(to), "%s/%s",
		    strcmp(f->path, "/") == 0 ? "" : f->path, name) <
		    (int)sizeof(to) && strcmp(to, from) == 0)
			continue;
		if (!free_name(to, sizeof(to), strcmp(f->path, "/") == 0 ? "" :
		    f->path, name))
			continue;
		if (clip.cut) {
			if (rename(from, to) == 0) {
				done = true;
				continue;
			}
			if (errno != EXDEV) {
				toast("%s can't be moved: %s", name,
				    strerror(errno));
				continue;
			}
		}
		pairs[2 * n] = strdup(from);
		pairs[2 * n + 1] = strdup(to);
		if (pairs[2 * n] == NULL || pairs[2 * n + 1] == NULL) {
			free(pairs[2 * n]);
			free(pairs[2 * n + 1]);
			break;
		}
		n++;
	}
	job_start(w, clip.cut ? "mv" : "cp", pairs, n);
	if (clip.cut) {
		for (i = 0; i < clip.n; i++)
			free(clip.paths[i]);
		clip.n = 0;
	}
	if (done)
		all_look();
}

static void
trash_one(struct window *w, const char *path, int *moved)
{
	char files[PATH_MAX], info[PATH_MAX], to[PATH_MAX], note[PATH_MAX];
	time_t now = time(NULL);
	const char *p;
	struct tm tm;
	char when[32];
	int fd;
	FILE *n;

	if (!trash_folder(files, "/files") || !trash_folder(info, "/info"))
		return;
	make_path(files);
	make_path(info);
	if (!free_name(to, sizeof(to), files, base_name(path)) ||
	    snprintf(note, sizeof(note), "%s/%s.trashinfo", info,
	    base_name(to)) >= (int)sizeof(note))
		return;
	/* The note says where it was, so it can be put back. */
	unlink(note);		/* nothing in the trash belongs to it */
	fd = open(note, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, 0600);
	if (fd < 0 || (n = fdopen(fd, "w")) == NULL) {
		toast("The trash can't be used: %s", strerror(errno));
		if (fd >= 0)
			close(fd);
		return;
	}
	fprintf(n, "[Trash Info]\nPath=");
	for (p = path; *p != '\0'; p++)
		if ((*p >= 'a' && *p <= 'z') || (*p >= 'A' && *p <= 'Z') ||
		    (*p >= '0' && *p <= '9') || strchr("/._-~", *p) != NULL)
			fputc(*p, n);
		else
			fprintf(n, "%%%02X", (unsigned char)*p);
	if (localtime_r(&now, &tm) != NULL)
		strftime(when, sizeof(when), "%Y-%m-%dT%H:%M:%S", &tm);
	else
		when[0] = '\0';
	fprintf(n, "\nDeletionDate=%s\n", when);
	if (fclose(n) != 0) {
		toast("The trash can't be used: %s", strerror(errno));
		unlink(note);
		return;
	}
	if (rename(path, to) == 0) {
		++*moved;
		return;
	}
	if (errno == EXDEV && ((struct files *)w->data)->job < 0) {
		char **pair = calloc(2, sizeof(*pair));

		if (pair != NULL && (pair[0] = strdup(path)) != NULL &&
		    (pair[1] = strdup(to)) != NULL) {
			job_start(w, "mv", pair, 1);
			return;
		}
	} else
		toast("%s can't be moved to the trash: %s", base_name(path),
		    strerror(errno));
	unlink(note);
}

static void
trash_selected(struct window *w)
{
	struct files *f = w->data;
	char path[PATH_MAX], home[PATH_MAX];
	int i, moved = 0;

	if (in_trash(f))
		return;
	trash_folder(home, "");
	for (i = 0; i < f->n; i++) {
		if (!f->entries[i].on || !path_of(f, i, path))
			continue;
		if (within(home, path)) {
			toast("The trash is in there, so it has to stay");
			continue;
		}
		trash_one(w, path, &moved);
	}
	if (moved > 0) {
		toast(moved == 1 ? "Moved to the trash" :
		    "%d moved to the trash", moved);
		all_look();
	}
}

static void
put_back(struct window *w)
{
	struct files *f = w->data;
	char path[PATH_MAX], info[PATH_MAX], row[3 * PATH_MAX + 8], to[PATH_MAX];
	struct stat st;
	int i;

	for (i = 0; i < f->n; i++) {
		size_t n = 0;
		char *p;
		FILE *note;

		if (!f->entries[i].on || !path_of(f, i, path) ||
		    !trash_folder(info, "/info/") || strlen(info) +
		    strlen(f->entries[i].name) + 11 > sizeof(info))
			continue;
		strcat(info, f->entries[i].name);
		strcat(info, ".trashinfo");
		to[0] = '\0';
		note = fopen(info, "r");
		while (note != NULL && fgets(row, sizeof(row), note) != NULL) {
			if (strncmp(row, "Path=", 5) != 0)
				continue;
			row[strcspn(row, "\n")] = '\0';
			for (p = row + 5; *p != '\0' && n < sizeof(to) - 1;
			    p++) {
				unsigned v;

				if (*p == '%' && sscanf(p + 1, "%2x", &v) ==
				    1 && p[2] != '\0') {
					to[n++] = (char)v;
					p += 2;
				} else
					to[n++] = *p;
			}
			to[n] = '\0';
			break;
		}
		if (note != NULL)
			fclose(note);
		if (to[0] != '/')
			toast("It isn't known where %s was",
			    f->entries[i].name);
		else if (lstat(to, &st) == 0)
			toast("There's another %s now", base_name(to));
		else if (rename(path, to) < 0)
			toast("%s can't be put back: %s", base_name(to),
			    strerror(errno));
		else {
			unlink(info);
			toast("Put back: %s", short_path(to));
		}
	}
	all_look();
}

static void
trash_empty(unsigned id, const char *about)
{
	char files[PATH_MAX], info[PATH_MAX];

	(void)id;
	(void)about;
	if (!trash_folder(files, "/files") || !trash_folder(info, "/info"))
		return;
	run((char *const[]){ "rm", "-rf", files, info, NULL });
	toast("The trash is being emptied");
}

/* ---- Opening things ---- */

static bool
is_text(const char *path)
{
	char buf[4096];
	int fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
	ssize_t n;

	if (fd < 0)
		return false;
	n = read(fd, buf, sizeof(buf));
	close(fd);
	return n >= 0 && memchr(buf, '\0', n) == NULL;
}

bool
has_ending(const char *name, const char *endings)
{
	const char *dot = strrchr(base_name(name), '.');
	size_t n;

	if (endings[0] == '\0')
		return true;
	while (dot != NULL && *endings != '\0') {
		n = strcspn(endings, " ");
		if (n > 0 && strlen(dot + 1) == n && strncasecmp(dot + 1,
		    endings, n) == 0)
			return true;
		endings += n + (endings[n] == ' ');
	}
	return false;
}

/* The user has made up their mind. */
static void
pick_finish(struct window *w, const char *path)
{
	struct files *f = w->data;
	struct pick p = f->pick;

	if (f->pick.done == NULL)
		return;
	f->pick.done = NULL;
	window_kill(w);
	p.done(p.id, path);
}

static char over_it[PATH_MAX];		/* what may be replaced */

static void
pick_over(unsigned id, const char *about)
{
	struct window *w = window_find(id);

	(void)about;
	if (w != NULL)
		pick_finish(w, over_it);
}

static void
pick_done(struct window *w)
{
	struct files *f = w->data;
	char path[PATH_MAX], question[NAME_MAX + 64];
	const char *name = f->name.text, *end = f->pick.endings;
	struct stat st;
	int n;

	if (!f->pick.save) {
		if (f->at < 0 || f->at >= f->n || !f->entries[f->at].on)
			return;
		if (path_of(f, f->at, path) && f->entries[f->at].folder)
			go(w, path);
		else
			pick_finish(w, path);
		return;
	}
	if (name[0] == '\0')
		return;
	if (name[0] == '~' && name[1] == '/')
		n = snprintf(path, sizeof(path), "%s%s", home_folder(), name +
		    1);
	else
		n = snprintf(path, sizeof(path), "%s%s%s", name[0] == '/' ?
		    "" : f->path, name[0] == '/' ? "" : "/", name);
	/* Without an ending it gets the first. */
	if (end != NULL && end[0] != '\0' && strchr(base_name(name), '.') ==
	    NULL && n > 0 && n < (int)sizeof(path))
		n += snprintf(path + n, sizeof(path) - n, ".%.*s",
		    (int)strcspn(end, " "), end);
	if (n < 0 || n >= (int)sizeof(path)) {
		toast("This name is too long");
		return;
	}
	if (stat(path, &st) < 0)
		pick_finish(w, path);
	else if (S_ISDIR(st.st_mode)) {
		go(w, path);
		field_set(&f->name, "");
	} else {
		memcpy(over_it, path, sizeof(over_it));
		snprintf(question, sizeof(question),
		    "There's a %.80s already. Replace it?", base_name(path));
		ask_for(question, "Replace", pick_over, w->id, NULL);
	}
}

/* When saving, a file that's clicked gives its name. */
static void
pick_named(struct files *f)
{
	if (f->picking && f->pick.save && f->at >= 0 && f->at < f->n &&
	    f->entries[f->at].on && !f->entries[f->at].folder)
		field_set(&f->name, f->entries[f->at].name);
}

static void
open_item(struct window *w, int i)
{
	struct files *f = w->data;
	const struct program *app;
	char path[PATH_MAX];
	struct stat st;

	if (i < 0 || i >= f->n || !path_of(f, i, path))
		return;
	if (f->entries[i].folder)
		go(w, path);
	else if (f->picking)
		pick_done(w);
	else if (stat(path, &st) < 0)
		ask_open("This file is gone, or it points to one that is.",
		    "OK", NULL);
	else if (access(path, R_OK) < 0)
		ask_open("You aren't allowed to read this file.", "OK", NULL);
	else if (f->entries[i].icon == ICON_PICTURE)
		picture_open(path);
	else if (!has_ending(path, "txt") && programs_for(path, &app, 1) == 1)
		program_run(app, path);
	else if (S_ISREG(st.st_mode) && is_text(path))
		editor_open(path);
	else
		ask_open("There's nothing yet that can open this file.", "OK",
		    NULL);
}

static bool
good_name(const char *name)
{
	if (strchr(name, '/') == NULL && strcmp(name, ".") != 0 &&
	    strcmp(name, "..") != 0 && strlen(name) <= NAME_MAX)
		return true;
	toast("This can't be a name");
	return false;
}

static char renamed[PATH_MAX];		/* what is getting a new name */

static void
rename_to(unsigned id, const char *name)
{
	struct window *w = window_find(id);
	char to[PATH_MAX];
	struct stat st;
	int n = (int)(base_name(renamed) - renamed);

	if (!good_name(name) || snprintf(to, sizeof(to), "%.*s%s", n, renamed,
	    name) >= (int)sizeof(to) || strcmp(to, renamed) == 0)
		return;
	if (lstat(to, &st) == 0)
		toast("There is a %s already", name);
	else if (rename(renamed, to) < 0)
		toast("It can't be renamed: %s", strerror(errno));
	else if (w != NULL)
		load(w, name, false);
	all_look();
}

static void
make(unsigned id, const char *name, bool folder)
{
	struct window *w = window_find(id);
	struct files *f;
	char path[PATH_MAX];
	int fd = 0;

	if (w == NULL || !good_name(name))
		return;
	f = w->data;
	if (snprintf(path, sizeof(path), "%s/%s", f->path, name) >=
	    (int)sizeof(path))
		return;
	if (folder ? mkdir(path, 0755) < 0 : (fd = open(path, O_WRONLY |
	    O_CREAT | O_EXCL | O_CLOEXEC, 0644)) < 0)
		toast("It can't be made: %s", strerror(errno));
	if (!folder && fd >= 0)
		close(fd);
	load(w, name, false);
}

static void
make_folder(unsigned id, const char *name)
{
	make(id, name, true);
}

static void
make_file(unsigned id, const char *name)
{
	make(id, name, false);
}

static void
select_only(struct window *w, int i)
{
	struct files *f = w->data;
	int k;

	for (k = 0; k < f->n; k++)
		f->entries[k].on = k == i;
	if (i >= 0)
		f->at = i;
	window_dirty(w);
}

static int
selected(struct files *f)
{
	int i, n = 0;

	for (i = 0; i < f->n; i++)
		n += f->entries[i].on;
	return n;
}

/* ---- What the menus and keys do ---- */

enum { F_OPEN, F_EDIT, F_PAINT, F_BACKGROUND, F_CUT, F_COPY, F_PASTE, F_RENAME,
	F_TRASH, F_FOLDER, F_FILE, F_TERMINAL, F_HIDDEN, F_GRID, F_NAME, F_SIZE,
	F_DATE, F_BACK, F_EMPTY, F_PATH, F_WINDOW, F_WITH, WITH_MOST = 6 };

static void
files_do(unsigned id, int cmd)
{
	struct window *w = window_find(id);
	struct files *f;
	char path[PATH_MAX] = "";
	int one;

	if (w == NULL)
		return;
	f = w->data;
	one = f->at >= 0 && f->at < f->n && f->entries[f->at].on ? f->at : -1;
	if (one >= 0 && !path_of(f, one, path))
		return;
	if (cmd >= F_WITH) {
		const struct program *with[WITH_MOST];

		if (one >= 0 && cmd - F_WITH < programs_for(path, with,
		    WITH_MOST))
			program_run(with[cmd - F_WITH], path);
		return;
	}
	switch (cmd) {
	case F_OPEN:
		open_item(w, one);
		break;
	case F_WINDOW:
		files_open(path);
		break;
	case F_EDIT:
		editor_open(path);
		break;
	case F_PAINT:
		paint_open(path);
		break;
	case F_BACKGROUND:
		snprintf(settings.picture, sizeof(settings.picture), "%s",
		    path);
		settings.wallpaper = WALL_PICTURE;
		desk_settings();
		break;
	case F_CUT:
	case F_COPY:
		if (selected(f) > 0)
			clip_take(f, cmd == F_CUT);
		break;
	case F_PASTE:
		clip_paste(w);
		break;
	case F_PATH:
		clipboard_set(strdup(path));
		break;
	case F_RENAME:
		if (one < 0)
			break;
		memcpy(renamed, path, sizeof(renamed));
		prompt_open("New name:", f->entries[one].name, "Rename",
		    rename_to, id);
		break;
	case F_TRASH:
		trash_selected(w);
		break;
	case F_BACK:
		put_back(w);
		break;
	case F_EMPTY:
		ask_for("Delete everything in the trash for good?",
		    "Empty Trash", trash_empty, id, NULL);
		break;
	case F_FOLDER:
		prompt_open("Name of the new folder:", "New Folder", "Make",
		    make_folder, id);
		break;
	case F_FILE:
		prompt_open("Name of the new file:", "Notes.txt", "Make",
		    make_file, id);
		break;
	case F_TERMINAL:
		terminal_open(f->path, NULL);
		break;
	case F_HIDDEN:
		settings.files_hidden = !settings.files_hidden;
		desk_settings();
		all_look();
		break;
	case F_GRID:
		settings.files_grid = !settings.files_grid;
		desk_settings();
		all_look();
		break;
	case F_NAME:
	case F_SIZE:
	case F_DATE:
		/* The same one again turns it around. */
		settings.files_reverse = settings.files_sort == cmd - F_NAME &&
		    !settings.files_reverse;
		settings.files_sort = cmd - F_NAME;
		desk_settings();
		all_look();
		break;
	}
}

static void
item_menu(struct window *w)
{
	struct files *f = w->data;
	struct entry *e = &f->entries[f->at];
	bool several = selected(f) > 1, trash = in_trash(f);
	const struct program *with[WITH_MOST];
	char path[PATH_MAX], labels[WITH_MOST][80];
	struct item items[16 + WITH_MOST];
	int n = 0, i, nwith;

#define ADD(...) items[n++] = (struct item){ __VA_ARGS__ }
	if (!several) {
		ADD(.icon = e->icon, .label = "Open", .hint = "Enter",
		    .cmd = F_OPEN);
		if (e->folder)
			ADD(.label = "Open in New Window", .cmd = F_WINDOW);
		if (e->icon == ICON_PICTURE) {
			ADD(.icon = ICON_PAINT, .label = "Open in Paint",
			    .cmd = F_PAINT);
			ADD(.label = "Use as Background",
			    .cmd = F_BACKGROUND);
		} else if (!e->folder)
			ADD(.icon = ICON_EDITOR, .label =
			    "Open in Text Editor", .cmd = F_EDIT);
		programs_load();
		nwith = e->folder || !path_of(f, f->at, path) ? 0 :
		    programs_for(path, with, WITH_MOST);
		for (i = 0; i < nwith; i++) {
			snprintf(labels[i], sizeof(labels[i]), "Open in %s",
			    with[i]->name);
			ADD(.label = labels[i], .cmd = F_WITH + i);
		}
		ADD(0);
	}
	if (trash)
		ADD(.icon = ICON_RESTART, .label = "Put Back", .cmd = F_BACK);
	ADD(.icon = ICON_CUT, .label = "Cut", .hint = "Ctrl+X", .cmd = F_CUT);
	ADD(.icon = ICON_COPY, .label = "Copy", .hint = "Ctrl+C",
	    .cmd = F_COPY);
	if (!several) {
		ADD(.label = "Copy Path", .cmd = F_PATH);
		if (!trash)
			ADD(.label = "Rename\xe2\x80\xa6", .hint = "F2",
			    .cmd = F_RENAME);
	}
	if (!trash) {
		ADD(0);
		ADD(.icon = ICON_TRASH, .label = "Move to Trash",
		    .hint = "Delete", .cmd = F_TRASH);
	}
	popup_open(items, n, files_do, w->id);
}

static void
folder_menu(struct window *w)
{
	struct item items[16];
	int n = 0;

	if (in_trash(w->data)) {
		ADD(.icon = ICON_TRASH, .label = "Empty Trash\xe2\x80\xa6",
		    .cmd = F_EMPTY, .off = ((struct files *)w->data)->n == 0);
	} else {
		ADD(.icon = ICON_FOLDER, .label = "New Folder\xe2\x80\xa6",
		    .cmd = F_FOLDER);
		ADD(.icon = ICON_FILE, .label = "New Text File\xe2\x80\xa6",
		    .cmd = F_FILE);
		ADD(.icon = ICON_PASTE, .label = "Paste", .hint = "Ctrl+V",
		    .cmd = F_PASTE, .off = clip.n == 0);
		ADD(.icon = ICON_TERMINAL, .label = "Open Terminal Here",
		    .cmd = F_TERMINAL);
	}
	ADD(0);
	ADD(.label = "Big Pictures", .cmd = F_GRID,
	    .checked = settings.files_grid);
	ADD(.label = "Hidden Files", .hint = "Ctrl+H", .cmd = F_HIDDEN,
	    .checked = settings.files_hidden);
	ADD(0);
	ADD(.label = "Sort by Name", .cmd = F_NAME,
	    .checked = settings.files_sort == 0);
	ADD(.label = "Sort by Size", .cmd = F_SIZE,
	    .checked = settings.files_sort == 1);
	ADD(.label = "Sort by Date", .cmd = F_DATE,
	    .checked = settings.files_sort == 2);
	popup_open(items, n, files_do, w->id);
#undef ADD
}

/* ---- The window ---- */

static const struct {
	const char *name, *path;
	enum icon icon;
} places[] = {
	{ "Home", "~", ICON_HOME }, { "Documents", "~/Documents",
	    ICON_DOCUMENTS }, { "Downloads", "~/Downloads", ICON_DOWNLOADS },
	{ "Pictures", "~/Pictures", ICON_PICTURES },
	{ "Computer", "/", ICON_COMPUTER }, { "Trash", NULL, ICON_TRASH },
};
enum { PLACES = sizeof(places) / sizeof(*places),
	EJECT = 60 };		/* "over" on a disk's button */

static bool
place_path(int i, char *path)
{
	if (i >= PLACES)
		return disks[i - PLACES].where[0] == '/' && snprintf(path,
		    PATH_MAX, "%s", disks[i - PLACES].where) < PATH_MAX;
	if (places[i].path == NULL)
		return trash_folder(path, "/files");
	if (places[i].path[0] == '~')
		return snprintf(path, PATH_MAX, "%s%s", home_folder(),
		    places[i].path + 1) < PATH_MAX;
	return snprintf(path, PATH_MAX, "%s", places[i].path) < PATH_MAX;
}

static int
side_of(int width)
{
	return width >= 500 ? SIDE : 0;
}

static int
side(struct window *w)
{
	return side_of(w->w);
}

/* What the list is set into, with the names of its columns */
static struct rect
well(struct window *w)
{
	int x = side(w), low = ((struct files *)w->data)->picking ? FOOT :
	    STATUS;

	return (struct rect){ x, HEAD, w->w - x, w->h - HEAD - low };
}

/* Where the files are. */
static struct rect
view(struct window *w)
{
	struct rect r = well(w);
	int names = settings.files_grid ? 0 : NAMES;

	return (struct rect){ r.x + 1, r.y + 1 + names, r.w - 2, r.h - 2 -
	    names };
}

static int
columns(struct window *w)
{
	int n = settings.files_grid ? (view(w).w - 20) / CELL_W : 1;

	return n < 1 ? 1 : n;
}

static struct rect
item_rect(struct window *w, int i)
{
	struct rect v = view(w);
	int off = (int)((struct files *)w->data)->scroll.at, n = columns(w);

	if (!settings.files_grid)
		return (struct rect){ v.x, v.y + i * ROW - off, v.w, ROW };
	return (struct rect){ v.x + 6 + i % n * CELL_W, v.y + 6 + i / n *
	    CELL_H - off, CELL_W - 4, CELL_H - 4 };
}

static int
item_find(struct window *w, int x, int y)
{
	struct files *f = w->data;
	struct rect v = view(w);
	int i, off = (int)f->scroll.at;

	if (!rect_has(v, x, y) || x >= v.x + v.w - 12)
		return -1;
	i = settings.files_grid ? (y - v.y - 6 + off) / CELL_H * columns(w) :
	    (y - v.y + off) / ROW;
	for (i = i < 0 ? 0 : i; i < f->n; i++) {
		struct rect r = item_rect(w, i);

		if (rect_has(r, x, y))
			return i;
		if (r.y > y)
			break;
	}
	return -1;
}

static struct rect
head_button(struct window *w, int i)	/* 1 up, 2 home, 3 path, 4 view */
{
	if (i == 3)
		return (struct rect){ 72, 2, w->w - 72 - 40, 26 };
	return (struct rect){ i == 4 ? w->w - 35 : 1 + (i - 1) * 34, 2, 34,
	    26 };
}

/* At the bottom, when a file is picked: 5 cancel, 6 open or save, 7 name */
static struct rect
foot_button(struct window *w, int i)
{
	int y = w->h - FOOT + 9;

	if (i == 7)
		return (struct rect){ 1, y, w->w - 192, 28 };
	return (struct rect){ w->w - (i == 5 ? 181 : 89), y, 88, 28 };
}

static struct rect
place_rect(int i)
{
	/* The disks have a line above them. */
	return (struct rect){ 1, HEAD + 1 + i * PLACE + (i >= PLACES ? 9 : 0),
	    SIDE - 7, PLACE };
}

static struct rect
eject_rect(int i)
{
	struct rect r = place_rect(PLACES + i);

	return (struct rect){ r.x + r.w - 24, r.y + 2, 22, 21 };
}

static void
eject_draw(struct surface *s, struct rect r, bool hot, uint32_t color)
{
	struct point2 up[] = { { r.x + 6, r.y + 12 }, { r.x + 11, r.y + 6 },
	    { r.x + 16, r.y + 12 } };

	if (hot)
		round_fill(s, r, 3, 3, 0x40808890, 0x40808890);
	polygon(s, up, 3, color);
	fill(s, (struct rect){ r.x + 6, r.y + 14, 10, 2 }, color);
}

static struct rect
files_track(struct window *w)
{
	struct rect v = view(w);

	return (struct rect){ v.x + v.w - 10, v.y + 1, 10, v.h - 2 };
}

static void
size_text(char *buf, size_t room, off_t size)
{
	static const char *const units[] = { "bytes", "kB", "MB", "GB", "TB" };
	double v = size;
	int u = 0;

	while (v >= 1000 && u < 4) {
		v /= 1000;
		u++;
	}
	snprintf(buf, room, u > 0 && v < 10 ? "%.1f %s" : "%.0f %s", v,
	    units[u]);
}

static void
row_paint(struct surface *s, struct files *f, int i, struct rect r)
{
	struct entry *e = &f->entries[i];
	uint32_t ink = e->on ? 0xffffffff : theme.ink;
	uint32_t soft = e->on ? 0xd0ffffff : theme.soft;
	bool wide = r.w - 12 >= 420;
	int size_x = r.x + r.w - 238, time_x = r.x + r.w - 152;
	char buf[64];
	struct tm tm;

	if (e->on)
		accent_fill(s, r, false);
	else if (i == f->hover || i % 2 == 1) {
		uint32_t c = i == f->hover ? theme.hover : theme.paper_other;

		fill(s, r, c);
	}
	icon_draw(s, e->icon, r.x + 7, r.y + 1, 20);
	text_fit(s, r.x + 34, r.y + 16, (wide ? size_x - 16 : r.x + r.w - 8) -
	    r.x - 34, e->name, 14, 0, ink);
	if (!wide)
		return;
	if (e->folder)
		snprintf(buf, sizeof(buf), "\xe2\x80\x93");
	else
		size_text(buf, sizeof(buf), e->size);
	text(s, time_x - 22 - text_width(buf, 13, 0), r.y + 16, buf, 13, 0,
	    soft);
	if (localtime_r(&e->time, &tm) != NULL && strftime(buf, sizeof(buf),
	    "%d %b %Y  %H:%M", &tm) > 0)
		text(s, time_x, r.y + 16, buf, 13, 0, soft);
}

static void
cell_paint(struct surface *s, struct files *f, int i, struct rect r)
{
	struct entry *e = &f->entries[i];
	struct surface *t = e->thumb;
	int w = text_width(e->name, 13, 0), room = r.w - 10;

	if (e->on)
		accent_fill(s, r, false);
	else if (i == f->hover)
		round_fill(s, r, bend(7), bend(7), theme.hover, theme.hover);
	if (t != NULL) {
		struct rect at = { r.x + (r.w - t->w) / 2, r.y + 8 +
		    (THUMB_H - t->h) / 2, t->w, t->h };

		blit(s, t, (struct rect){ 0, 0, t->w, t->h }, at.x, at.y);
		round_line(s, ((struct rect){ at.x - 1, at.y - 1, at.w + 2,
		    at.h + 2 }), 0, 0, 1, e->on ? 0xc0ffffff :
		    theme.line);
	} else
		icon_draw(s, e->icon, r.x + r.w / 2 - 32, r.y + 10, 64);
	text_fit(s, w < room ? r.x + (r.w - w) / 2 : r.x + 5, r.y + r.h - 12,
	    room, e->name, 13, 0, e->on ? 0xffffffff : theme.ink);
}

static void
head_paint(struct window *w, struct surface *s)
{
	struct files *f = w->data;
	int i;

	plate_draw(s, (struct rect){ 0, 0, s->w, HEAD });
	for (i = 1; i <= 4; i++) {
		struct rect r = head_button(w, i);
		uint32_t c = theme.mark;
		int x = r.x, k;

		if (i == 3)
			continue;
		button_draw(s, r, "", f->over == i, BUTTON_PLAIN);
		if (i == 1) {
			line(s, x + 17, 8, x + 17, 20, 2, c);
			line(s, x + 12, 13, x + 17, 8, 2, c);
			line(s, x + 22, 13, x + 17, 8, 2, c);
		} else if (i == 2) {
			struct point2 roof[] = { { x + 17, 6.5f }, { x + 26,
			    14.5f }, { x + 8, 14.5f } };

			polygon(s, roof, 3, c);
			fill(s, (struct rect){ x + 11, 14, 5, 7 }, c);
			fill(s, (struct rect){ x + 18, 14, 5, 7 }, c);
			fill(s, (struct rect){ x + 16, 14, 2, 3 }, c);
		} else if (settings.files_grid)
			for (k = 0; k < 3; k++)
				fill(s, (struct rect){ x + 9, 8 + k * 5, 16,
				    2 }, c);
		else
			for (k = 0; k < 4; k++)
				fill(s, (struct rect){ x + 10 + k % 2 * 8,
				    8 + k / 2 * 8, 6, 6 }, c);
	}
	if (!f->typing)
		field_set(&f->typed, in_trash(f) ? "Trash" : short_path(f->path));
	field_draw(s, head_button(w, 3), &f->typed, NULL, f->typing);
}

/* What there is, or how much of it is selected; and what still fits */
static void
status_paint(struct files *f, struct surface *s)
{
	int n = selected(f), i, y = s->h - 4;
	off_t all = 0;
	char buf[96], size[32];

	for (i = 0; i < f->n; i++)
		if (!f->entries[i].folder && (n == 0 || f->entries[i].on))
			all += f->entries[i].size;
	size_text(size, sizeof(size), all);
	snprintf(buf, sizeof(buf), n > 0 ? "%d selected, %s" : f->n == 1 ?
	    "%d thing, %s" : "%d things, %s", n > 0 ? n : f->n, size);
	steel_text(s, side_of(s->w) + 4, y, buf, 13, 0, theme.soft);
	if (f->room < 0)
		return;
	size_text(size, sizeof(size), f->room);
	snprintf(buf, sizeof(buf), "%s free", size);
	steel_text(s, s->w - 4 - text_width(buf, 13, 0), y, buf, 13, 0,
	    theme.soft);
}

static void
files_paint(struct window *w, struct surface *s)
{
	struct files *f = w->data;
	struct rect v = view(w), in = well(w), all;
	int i;

	plate_draw(s, (struct rect){ 0, 0, s->w, s->h });
	fill(s, in, theme.paper);
	all = surface_clip(s, v);
	i = item_find(w, v.x + 10, v.y + 8);
	for (i = i < 0 ? 0 : i; i < f->n; i++) {
		struct rect r = item_rect(w, i);

		if (r.y >= v.y + v.h)
			break;
		if (r.y + r.h <= v.y)
			continue;
		if (settings.files_grid)
			cell_paint(s, f, i, r);
		else
			row_paint(s, f, i, r);
	}
	/* The rows go on where there are no more files. */
	for (i = f->n; !settings.files_grid && f->n > 0; i++) {
		struct rect r = item_rect(w, i);

		if (r.y >= v.y + v.h)
			break;
		if (i % 2 == 1)
			fill(s, r, theme.paper_other);
	}
	s->clip = all;
	if (f->error[0] != '\0' || f->n == 0)
		text_fit(s, v.x + 16, v.y + 30, v.w - 32, f->error[0] != '\0' ?
		    f->error : f->picking ? f->pick.endings == NULL ?
		    "There are no pictures here" : f->pick.save ?
		    "There are no files like this here yet" :
		    "There's nothing here to open" :
		    "This folder is empty", 15, 0, theme.soft);
	scroll_draw(s, &f->scroll, files_track(w));
	if (!settings.files_grid) {
		static const char *const names[] = { "Name", "Size",
		    "Changed" };
		int right = v.x + v.w - 12, at[3] = { v.x + 34, right - 162 -
		    text_width("Size", 12, TEXT_BOLD), right - 140 };

		header_draw(s, (struct rect){ v.x, v.y - NAMES, v.w, NAMES });
		for (i = 0; i < (v.w - 12 >= 420 ? 3 : 1); i++) {
			bool on = settings.files_sort == i, up =
			    settings.files_reverse;
			int x = at[i], y = v.y - 6;

			text(s, x, y + 1, names[i], 12, TEXT_BOLD, theme.lip);
			x = text(s, x, y, names[i], 12, TEXT_BOLD, on ?
			    theme.ink : theme.soft) + 5;
			if (on) {
				struct point2 way[] = { { x, up ? y - 2 : y -
				    7 }, { x + 7, up ? y - 2 : y - 7 },
				    { x + 3.5f, up ? y - 7 : y - 2 } };

				polygon(s, way, 3, theme.mark);
			}
			if (i > 0)
				fill(s, (struct rect){ at[i] - 12, v.y - NAMES +
				    3, 1, NAMES - 7 }, theme.groove);
		}
	}
	well_draw(s, in);
	if (side(w) > 0) {
		struct rect list = { 0, HEAD, SIDE - 5, in.h };
		char path[PATH_MAX];

		fill(s, list, theme.paper);
		if (ndisks > 0)
			fill(s, (struct rect){ 9, place_rect(PLACES).y - 5,
			    SIDE - 23, 1 }, theme.groove);
		for (i = 0; i < PLACES + ndisks; i++) {
			struct rect r = place_rect(i);
			bool on = place_path(i, path) && strcmp(path,
			    f->path) == 0;

			if (on)
				accent_fill(s, r, false);
			else if (f->over == 10 + i)
				fill(s, r, theme.hover);
			if (i >= PLACES) {
				struct disk *d = &disks[i - PLACES];
				struct rect b = eject_rect(i - PLACES);
				uint32_t ink = on ? 0xffffffff : d->where[0] ==
				    '/' ? theme.ink : theme.soft;

				icon_draw(s, ICON_STICK, r.x + 7, r.y + 2, 20);
				text_fit(s, r.x + 34, r.y + 18, b.x - r.x - 36,
				    disk_name(d), 14, 0, ink);
				if (disk_can_eject(d))
					eject_draw(s, b, f->over == EJECT + i -
					    PLACES, d->leaving ? theme.groove :
					    ink);
				continue;
			}
			icon_draw(s, places[i].icon, r.x + 7, r.y + 2, 20);
			text(s, r.x + 34, r.y + 18, places[i].name, 14, 0, on ?
			    0xffffffff : theme.ink);
		}
		well_draw(s, list);
	}
	if (f->picking) {
		if (f->pick.save)
			field_draw(s, foot_button(w, 7), &f->name, "Name",
			    !f->typing);
		button_draw(s, foot_button(w, 5), "Cancel", f->over == 5,
		    BUTTON_PLAIN);
		button_draw(s, foot_button(w, 6), f->pick.save ? "Save" :
		    "Open", f->over == 6, BUTTON_MAIN);
	} else
		status_paint(f, s);
	head_paint(w, s);
}

static void
files_resized(struct window *w)
{
	measure(w);
	window_tick(w, 0);
}

static void
files_tick(struct window *w)
{
	struct files *f = w->data;
	int64_t now = now_ms();
	struct stat st;

	scroll_step(w, &f->scroll);
	if (thumbs_step(w))
		window_tick(w, 15);
	/* Did anything else change what's in here? */
	if (now >= f->look_at) {
		f->look_at = now + 1000;
		if (stat(f->path, &st) == 0 &&
		    (st.st_mtim.tv_sec != f->changed.tv_sec ||
		    st.st_mtim.tv_nsec != f->changed.tv_nsec))
			load(w, NULL, true);
	}
	window_tick(w, (int)(f->look_at - now));
}

static void
move_to(struct window *w, int i, bool more)
{
	struct files *f = w->data;

	if (f->n == 0)
		return;
	i = i < 0 ? 0 : i >= f->n ? f->n - 1 : i;
	if (more) {
		f->entries[i].on = true;
		f->at = i;
		window_dirty(w);
	} else
		select_only(w, i);
	item_show(w, i);
	pick_named(f);
	window_tick(w, 0);
}

static void
files_key(struct window *w, const struct key *k)
{
	struct files *f = w->data;
	int n = columns(w), page = view(w).h / (settings.files_grid ? CELL_H :
	    ROW) * n, i, at = f->at;
	bool ctrl = k->mods & MOD_CTRL, more = k->mods & MOD_SHIFT;

	if (f->typing) {
		if (k->ch == '\r') {
			char path[1024];

			memcpy(path, f->typed.text, sizeof(path));
			go(w, path);
		} else if (k->ch == 27)
			f->typing = false;
		else
			field_key(&f->typed, k);
		window_dirty(w);
		return;
	}
	if (f->picking && k->ch == 27) {
		window_close(w);
		return;
	}
	if (f->picking && f->pick.save) {
		/* What's typed is the name. Up and down are for the list. */
		if (k->ch == '\r')
			pick_done(w);
		else if (k->ch != K_UP && k->ch != K_DOWN && k->ch !=
		    K_PAGEUP && k->ch != K_PAGEDOWN && !(ctrl && (k->plain ==
		    'l' || k->plain == 'h'))) {
			field_key(&f->name, k);
			window_dirty(w);
			return;
		}
		if (k->ch == '\r')
			return;
	}
	if (ctrl) {
		switch (k->plain) {
		case 'h':
			files_do(w->id, F_HIDDEN);
			break;
		case 'c':
			files_do(w->id, F_COPY);
			break;
		case 'x':
			files_do(w->id, F_CUT);
			break;
		case 'v':
			files_do(w->id, F_PASTE);
			break;
		case 'l':
			f->typing = true;
			window_dirty(w);
			break;
		case 'a':
			for (i = 0; i < f->n && !f->picking; i++)
				f->entries[i].on = true;
			window_dirty(w);
			break;
		}
		return;
	}
	if (k->ch == K_DOWN)
		move_to(w, at < 0 ? 0 : at + n, more);
	else if (k->ch == K_UP && (k->mods & MOD_ALT))
		go_up(w);
	else if (k->ch == K_UP)
		move_to(w, at < 0 ? 0 : at - n < 0 ? at : at - n, more);
	else if (k->ch == K_RIGHT && n > 1)
		move_to(w, at + 1, more);
	else if (k->ch == K_LEFT && n > 1)
		move_to(w, at - 1, more);
	else if (k->ch == K_PAGEDOWN)
		move_to(w, at + page, more);
	else if (k->ch == K_PAGEUP)
		move_to(w, at - page, more);
	else if (k->ch == K_HOME)
		move_to(w, 0, false);
	else if (k->ch == K_END)
		move_to(w, f->n - 1, false);
	else if (k->ch == '\r')
		open_item(w, at);
	else if (k->ch == 127)
		go_up(w);
	else if (k->ch == K_DELETE && !f->picking)
		trash_selected(w);
	else if (k->ch == K_F1 + 1 && !f->picking)
		files_do(w->id, F_RENAME);
	else if (k->ch > ' ' && k->ch < 127) {
		/* The next name that starts with this letter. */
		for (i = 1; i <= f->n; i++) {
			int next = (at + i + f->n) % f->n;
			char have[2] = { f->entries[next].name[0], 0 };
			char want[2] = { (char)k->ch, 0 };

			if (strcasecmp(have, want) == 0) {
				move_to(w, next, false);
				break;
			}
		}
	}
}

static void
files_down(struct window *w, const struct mouse *m, int item, int over)
{
	struct files *f = w->data;
	char path[PATH_MAX];
	int i;

	if (over == 3 && m->button == 1) {
		if (f->typing)
			field_click(&f->typed, head_button(w, 3), m->x);
		f->typing = true;
		window_dirty(w);
		return;
	}
	f->typing = false;
	window_dirty(w);
	if (over >= 5 && over <= 7) {
		if (over == 5)
			window_close(w);
		else if (over == 6)
			pick_done(w);
		else
			field_click(&f->name, foot_button(w, 7), m->x);
		return;
	}
	if (over == 1 && m->button == 1)
		go_up(w);
	else if (over == 2 && m->button == 1)
		go(w, "~");
	else if (over == 4 && m->button == 1)
		files_do(w->id, F_GRID);
	else if (over >= EJECT && m->button == 1) {
		if (over - EJECT < ndisks)
			disk_eject(over - EJECT);
	} else if (over >= 10 && m->button == 1) {
		i = over - 10;
		if (place_path(i, path)) {
			if (i < PLACES && places[i].path == NULL)
				make_path(path);
			go(w, path);
		} else if (i >= PLACES && i - PLACES < ndisks)
			disk_open(i - PLACES);
	} else if (m->y >= HEAD && m->y < view(w).y && m->x >= side(w)) {
		/* The names of the columns sort by them. */
		if (m->button == 1)
			files_do(w->id, m->x > w->w - 164 ? F_DATE : m->x >
			    w->w - 260 ? F_SIZE : F_NAME);
	} else if (!rect_has(view(w), m->x, m->y))
		return;
	else if (m->button == 3) {
		if (f->picking)
			return;
		if (item >= 0 && !f->entries[item].on)
			select_only(w, item);
		if (item >= 0) {
			f->at = item;
			item_menu(w);
		} else {
			select_only(w, -1);
			folder_menu(w);
		}
	} else if (m->button == 1 && item >= 0) {
		if ((m->mods & MOD_CTRL) && !f->picking) {
			f->entries[item].on = !f->entries[item].on;
			f->at = item;
		} else if ((m->mods & MOD_SHIFT) && f->at >= 0 &&
		    !f->picking) {
			int a = f->at < item ? f->at : item;
			int b = f->at < item ? item : f->at;

			for (i = 0; i < f->n; i++)
				f->entries[i].on = i >= a && i <= b;
		} else {
			select_only(w, item);
			pick_named(f);
			if (m->clicks == 2)
				open_item(w, item);
		}
	} else if (m->button == 1)
		select_only(w, -1);
}

static void
files_mouse(struct window *w, const struct mouse *m)
{
	struct files *f = w->data;
	int item = -1, over = 0, i;

	if (m->what == MOUSE_WHEEL) {
		scroll_by(w, &f->scroll, -m->wheel * 3 * ROW);
		return;
	}
	if (scroll_mouse(w, &f->scroll, files_track(w), m)) {
		window_tick(w, 0);
		return;
	}
	if (m->what != MOUSE_LEAVE) {
		item = item_find(w, m->x, m->y);
		for (i = 1; i <= 4; i++)
			if (rect_has(head_button(w, i), m->x, m->y))
				over = i;
		for (i = 0; i < PLACES + ndisks && side(w) > 0; i++)
			if (rect_has(place_rect(i), m->x, m->y))
				over = 10 + i;
		for (i = 0; i < ndisks && side(w) > 0; i++)
			if (disk_can_eject(&disks[i]) && rect_has(
			    eject_rect(i), m->x, m->y))
				over = EJECT + i;
		for (i = 5; i <= (f->pick.save ? 7 : 6) && f->picking; i++)
			if (rect_has(foot_button(w, i), m->x, m->y))
				over = i;
	}
	if (item != f->hover || over != f->over) {
		f->hover = item;
		f->over = over;
		window_dirty(w);
	}
	if (m->what == MOUSE_DOWN)
		files_down(w, m, item, over);
}

static void
files_closed(struct window *w)
{
	struct files *f = w->data;

	if (f->picking && f->pick.done != NULL)
		f->pick.done(f->pick.id, NULL);
	if (f->job >= 0)
		close(f->job);
	forget(f->entries, f->n);
	free(f);
}

static const struct app files_app = {
	.icon = ICON_FOLDER, .paint = files_paint, .resized = files_resized,
	.key = files_key, .mouse = files_mouse, .tick = files_tick,
	.fd = files_fd, .readable = files_readable, .closed = files_closed,
};

static struct window *
files_new(const char *title, const struct pick *pick)
{
	struct files *f = calloc(1, sizeof(*f));
	struct window *w;

	if (f == NULL)
		return NULL;
	f->job = -1;
	if (pick != NULL) {
		f->picking = true;
		f->pick = *pick;
		if (pick->endings != NULL) {
			snprintf(f->endings, sizeof(f->endings), "%s",
			    pick->endings);
			f->pick.endings = f->endings;
		}
		if (pick->name != NULL)
			field_set(&f->name, pick->name);
	}
	w = window_new(&files_app, f, title, 690, 420);
	if (w == NULL) {
		free(f);
		return NULL;
	}
	w->min_w = pick != NULL ? 420 : 300;
	w->min_h = 180;
	return w;
}

void
files_open(const char *path)
{
	struct window *w = files_new("Files", NULL);

	if (w != NULL)
		go(w, path != NULL ? path : "~");
}

unsigned
files_pick(const char *path, const char *title, const struct pick *pick)
{
	struct window *w = files_new(title, pick);

	if (w == NULL)
		return 0;
	go(w, path);
	return w->id;
}

/* What's in there can't be looked at any more, so nothing stays in it. */
void
files_leave(const char *path)
{
	struct window *w = NULL;
	size_t n = strlen(path);

	while ((w = window_next(&files_app, w)) != NULL) {
		struct files *f = w->data;

		if (strncmp(f->path, path, n) == 0 && (f->path[n] == '/' ||
		    f->path[n] == '\0'))
			go(w, "~");
	}
}

void
files_disks(void)
{
	struct window *w = NULL;

	while ((w = window_next(&files_app, w)) != NULL)
		window_dirty(w);
}
