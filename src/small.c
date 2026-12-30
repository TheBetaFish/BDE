/* SPDX-License-Identifier: 0BSD */
/* The small windows: a picture, a question, and what this computer is. */
#include <sys/utsname.h>
#ifdef __FreeBSD__
#include <sys/types.h>
#include <sys/sysctl.h>
#endif

#include <sys/stat.h>

#include <dirent.h>
#include <pwd.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include "look.h"

/* ---- Places for files ---- */

const char *
home_folder(void)
{
	const char *home = getenv("HOME");
	struct passwd *pw;

	if (home != NULL && home[0] == '/')
		return home;
	pw = getpwuid(getuid());
	return pw != NULL && pw->pw_dir[0] == '/' ? pw->pw_dir : "/";
}

const char *
base_name(const char *path)
{
	const char *slash = strrchr(path, '/');

	return slash != NULL && slash[1] != '\0' ? slash + 1 : path;
}

const char *
short_path(const char *path)
{
	static char buf[PATH_MAX];
	const char *home = home_folder();
	size_t n = strlen(home);

	if (n < 2 || strncmp(path, home, n) != 0 || (path[n] != '/' &&
	    path[n] != '\0'))
		return path;
	snprintf(buf, sizeof(buf), "~%s", path + n);
	return buf;
}

void
pictures_folder(char *path, size_t size)
{
	if (snprintf(path, size, "%s/Pictures", home_folder()) >= (int)size ||
	    (mkdir(path, 0755) < 0 && access(path, W_OK) < 0))
		snprintf(path, size, "%s", home_folder());
}

bool
is_picture(const char *path)
{
	const char *dot = strrchr(path, '.');

	return dot != NULL && (strcasecmp(dot, ".png") == 0 ||
	    strcasecmp(dot, ".jpg") == 0 || strcasecmp(dot, ".jpeg") == 0);
}

bool
free_name(char *path, size_t size, const char *folder, const char *name)
{
	const char *dot = strrchr(name, '.');
	int stem, i, n;
	struct stat st;

	if (dot == NULL || dot == name)
		dot = name + strlen(name);
	stem = (int)(dot - name);
	for (i = 1; i < 10000; i++) {
		if (i == 1)
			n = snprintf(path, size, "%s/%s", folder, name);
		else
			n = snprintf(path, size, "%s/%.*s %d%s", folder, stem,
			    name, i, dot);
		if (n < 0 || n >= (int)size)
			return false;
		if (lstat(path, &st) < 0)
			return true;
	}
	return false;
}

/* ---- Pictures ---- */

struct picture {
	struct surface *full, *shown;
	char path[PATH_MAX];
	float zoom, zoom_to;		/* 1 fits the window */
	float x, y;			/* what's in the middle, 0 to 1 */
	int from_x, from_y;
	bool dragging;
};

static void
picture_size(struct window *w, float zoom, float *pw, float *ph)
{
	struct picture *p = w->data;
	float sx = (float)w->w / p->full->w, sy = (float)w->h / p->full->h;
	float k = sx < sy ? sx : sy;

	k = (k > 1 ? 1 : k) * zoom;
	*pw = p->full->w * k < 1 ? 1 : p->full->w * k;
	*ph = p->full->h * k < 1 ? 1 : p->full->h * k;
}

/* No empty space on one side while there's more on the other. */
static void
picture_keep(struct window *w)
{
	struct picture *p = w->data;
	float pw, ph, room;

	picture_size(w, p->zoom, &pw, &ph);
	room = pw > w->w ? w->w / pw / 2 : 0.5f;
	p->x = p->x < room ? room : p->x > 1 - room ? 1 - room : p->x;
	room = ph > w->h ? w->h / ph / 2 : 0.5f;
	p->y = p->y < room ? room : p->y > 1 - room ? 1 - room : p->y;
}

static void
picture_paint(struct window *w, struct surface *s)
{
	struct picture *p = w->data;
	float pw, ph;
	struct rect to;
	int x, y;

	picture_keep(w);
	picture_size(w, p->zoom, &pw, &ph);
	to = (struct rect){ (int)(w->w / 2.0f - p->x * pw), (int)(w->h / 2.0f -
	    p->y * ph), (int)pw, (int)ph };
	/* Squares show where a picture is see-through. */
	for (y = 0; y < s->h; y += 12)
		for (x = 0; x < s->w; x += 12)
			fill(s, (struct rect){ x, y, 12, 12 },
			    (x + y) / 12 % 2 ? theme.paper_other :
			    theme.dark ? 0xff2a313a : 0xffe2e6ea);
	/* Much smaller than it is needs the better, slower way once. */
	if (p->zoom == 1 && to.w < p->full->w) {
		if (p->shown == NULL || p->shown->w != to.w ||
		    p->shown->h != to.h) {
			surface_free(p->shown);
			p->shown = surface_scaled(p->full, to.w, to.h);
		}
		if (p->shown != NULL)
			blit(s, p->shown, (struct rect){ 0, 0, to.w, to.h },
			    to.x, to.y);
	} else
		blit_stretched(s, p->full, to, 255);
	well_draw(s, (struct rect){ 0, 0, s->w, s->h });
}

static bool
picture_show(struct window *w, const char *path)
{
	struct picture *p = w->data;
	struct surface *s = picture_load(path);

	if (s == NULL)
		return false;
	surface_free(p->full);
	surface_free(p->shown);
	p->full = s;
	p->shown = NULL;
	p->zoom = p->zoom_to = 1;
	p->x = p->y = 0.5f;
	snprintf(p->path, sizeof(p->path), "%s", path);
	window_title(w, base_name(path));
	window_dirty(w);
	return true;
}

/* The one before or after it in the same folder. */
static void
picture_other(struct window *w, bool on)
{
	struct picture *p = w->data;
	char folder[PATH_MAX], path[PATH_MAX], best[NAME_MAX + 1] = "";
	char end[NAME_MAX + 1] = "";
	const char *name = base_name(p->path);
	struct dirent *d;
	DIR *dir;

	snprintf(folder, sizeof(folder), "%.*s", (int)(name - p->path),
	    p->path);
	dir = opendir(folder[0] != '\0' ? folder : ".");
	if (dir == NULL)
		return;
	while ((d = readdir(dir)) != NULL) {
		int c = strcasecmp(d->d_name, name);

		if (!is_picture(d->d_name) || d->d_name[0] == '.')
			continue;
		c = on ? c : -c;
		if (c > 0 && (best[0] == '\0' || (on ? 1 : -1) *
		    strcasecmp(d->d_name, best) < 0))
			snprintf(best, sizeof(best), "%s", d->d_name);
		if (end[0] == '\0' || (on ? 1 : -1) * strcasecmp(d->d_name,
		    end) < 0)
			snprintf(end, sizeof(end), "%s", d->d_name);
	}
	closedir(dir);
	/* After the last one comes the first. */
	if (snprintf(path, sizeof(path), "%s%s", folder, best[0] != '\0' ?
	    best : end) < (int)sizeof(path) && strcmp(path, p->path) != 0 &&
	    !picture_show(w, path))
		toast("%s can't be read", base_name(path));
}

static void
picture_zoom(struct window *w, float by)
{
	struct picture *p = w->data;
	float to = p->zoom_to * by;

	p->zoom_to = to < 1.02f ? 1 : to > 32 ? 32 : to;
	if (settings.motion == 0)
		p->zoom = p->zoom_to;
	window_tick(w, 0);
	window_dirty(w);
}

static void
picture_tick(struct window *w)
{
	struct picture *p = w->data;

	if (p->zoom == p->zoom_to)
		return;
	p->zoom += (p->zoom_to - p->zoom) * 0.35f;
	if (p->zoom / p->zoom_to > 0.997f && p->zoom / p->zoom_to < 1.003f)
		p->zoom = p->zoom_to;
	else
		window_tick(w, 15);
	window_dirty(w);
}

static void
picture_background(const char *path)
{
	snprintf(settings.picture, sizeof(settings.picture), "%s", path);
	settings.wallpaper = WALL_PICTURE;
	desk_settings();
}

static void
picture_do(unsigned id, int cmd)
{
	struct window *w = window_find(id);
	struct picture *p;

	if (w == NULL)
		return;
	p = w->data;
	if (cmd == 0)
		picture_background(p->path);
	else if (cmd == 1)
		paint_open(p->path);
	else if (cmd <= 3)
		picture_other(w, cmd == 2);
	else
		picture_zoom(w, cmd == 4 ? 1.5f : 0);
}

static void
picture_mouse(struct window *w, const struct mouse *m)
{
	struct picture *p = w->data;
	struct item items[] = {
		{ .icon = ICON_PICTURE, .label = "Use as Background" },
		{ .icon = ICON_PAINT, .label = "Open in Paint", .cmd = 1 },
		{ 0 },
		{ .label = "Next", .hint = "Right", .cmd = 2 },
		{ .label = "Previous", .hint = "Left", .cmd = 3 },
		{ 0 },
		{ .label = "Bigger", .hint = "+", .cmd = 4 },
		{ .label = "Fit the Window", .hint = "0", .cmd = 5 },
	};
	float pw, ph;

	if (m->what == MOUSE_WHEEL)
		picture_zoom(w, m->wheel > 0 ? 1 + 0.25f * m->wheel : 1 / (1 -
		    0.25f * m->wheel));
	else if (m->what == MOUSE_DOWN && m->button == 3)
		popup_open(items, 8, picture_do, w->id);
	else if (m->what == MOUSE_DOWN && m->button == 1) {
		if (m->clicks == 2)
			picture_zoom(w, p->zoom_to > 1 ? 0 : 3);
		p->dragging = true;
		p->from_x = m->x;
		p->from_y = m->y;
	} else if (m->what == MOUSE_UP)
		p->dragging = false;
	else if (m->what == MOUSE_MOVE && p->dragging && m->held) {
		picture_size(w, p->zoom, &pw, &ph);
		p->x -= (m->x - p->from_x) / pw;
		p->y -= (m->y - p->from_y) / ph;
		p->from_x = m->x;
		p->from_y = m->y;
		window_dirty(w);
	}
}

static void
picture_key(struct window *w, const struct key *k)
{
	if (k->ch == 27)
		window_close(w);
	else if (k->ch == K_LEFT || k->ch == K_RIGHT || k->ch == ' ')
		picture_other(w, k->ch != K_LEFT);
	else if (k->ch == '+' || k->ch == '=')
		picture_zoom(w, 1.4f);
	else if (k->ch == '-')
		picture_zoom(w, 1 / 1.4f);
	else if (k->ch == '0')
		picture_zoom(w, 0);
}

static void
picture_closed(struct window *w)
{
	struct picture *p = w->data;

	surface_free(p->full);
	surface_free(p->shown);
	free(p);
}

static const struct app picture_app = {
	.icon = ICON_PICTURE, .paint = picture_paint, .key = picture_key,
	.mouse = picture_mouse, .tick = picture_tick, .closed = picture_closed,
};

void
picture_open(const char *path)
{
	struct picture *p = calloc(1, sizeof(*p));
	int w, h;

	if (p == NULL)
		return;
	p->full = picture_load(path);
	if (p->full == NULL) {
		free(p);
		ask_open("This picture can't be shown.", "OK", NULL);
		return;
	}
	p->zoom = p->zoom_to = 1;
	p->x = p->y = 0.5f;
	snprintf(p->path, sizeof(p->path), "%s", path);
	w = p->full->w;
	h = p->full->h;
	/* Keep its shape when it's too big. */
	if (w > output.w * 3 / 4) {
		h = (int)((int64_t)h * (output.w * 3 / 4) / w);
		w = output.w * 3 / 4;
	}
	if (h > output.h * 3 / 4) {
		w = (int)((int64_t)w * (output.h * 3 / 4) / h);
		h = output.h * 3 / 4;
	}
	if (window_new(&picture_app, p, base_name(path), w < 240 ? 240 : w,
	    h < 160 ? 160 : h) == NULL) {
		surface_free(p->full);
		free(p);
	}
}

/* ---- Questions ---- */

struct ask {
	char question[160], button[24];
	void (*yes)(void);
	/* Or one that's about something: */
	void (*done)(unsigned, const char *);
	unsigned id;
	struct field field;
	char about[1024];
	bool typed;		/* it asks for text */
	bool save;		/* it can also be answered with no */
	int over;		/* 1 the button, 2 cancel, 3 no */
};

static bool
ask_choice(const struct ask *a)
{
	return a->yes != NULL || a->done != NULL;
}

static struct rect
ask_button(struct window *w, int i)
{
	if (i == 2)
		return (struct rect){ 8, w->h - 34, 104, 27 };
	return (struct rect){ w->w - (i + 1) * 110 - 2, w->h - 34, 104, 27 };
}

static struct rect
ask_field(struct window *w)
{
	return (struct rect){ 66, 40, w->w - 74, 28 };
}

static void
ask_paint(struct window *w, struct surface *s)
{
	struct ask *a = w->data;

	plate_draw(s, (struct rect){ 0, 0, s->w, s->h });
	icon_draw(s, a->typed ? ICON_EDITOR : ICON_INFO, 10, 6, 48);
	text_fit(s, 66, a->typed ? 27 : 37, s->w - 76, a->question, 16, 0,
	    theme.ink);
	if (a->typed)
		field_draw(s, ask_field(w), &a->field, NULL,
		    window_focused(w));
	button_draw(s, ask_button(w, 0), a->button, a->over == 1, BUTTON_MAIN);
	if (ask_choice(a))
		button_draw(s, ask_button(w, 1), "Cancel", a->over == 2,
		    BUTTON_PLAIN);
	if (a->save)
		button_draw(s, ask_button(w, 2), "Don't Save", a->over == 3,
		    BUTTON_PLAIN);
}

static void
ask_answer(struct window *w, bool yes)
{
	struct ask *a = w->data;

	window_close(w);
	if (yes && a->yes != NULL)
		a->yes();
	if (yes && a->done != NULL && (!a->typed || a->field.text[0] != '\0'))
		a->done(a->id, a->typed ? a->field.text : a->about);
}

static void
ask_key(struct window *w, const struct key *k)
{
	struct ask *a = w->data;

	if (k->ch == '\r')
		ask_answer(w, true);
	else if (k->ch == 27)
		ask_answer(w, false);
	else if (a->typed) {
		field_key(&a->field, k);
		window_dirty(w);
	}
}

static void
ask_mouse(struct window *w, const struct mouse *m)
{
	struct ask *a = w->data;
	int over = m->what == MOUSE_LEAVE ? 0 :
	    rect_has(ask_button(w, 0), m->x, m->y) ? 1 :
	    ask_choice(a) && rect_has(ask_button(w, 1), m->x, m->y) ? 2 :
	    a->save && rect_has(ask_button(w, 2), m->x, m->y) ? 3 : 0;

	if (over != a->over) {
		a->over = over;
		window_dirty(w);
	}
	if (a->typed && m->what == MOUSE_DOWN && rect_has(ask_field(w), m->x,
	    m->y)) {
		field_click(&a->field, ask_field(w), m->x);
		window_dirty(w);
	}
	if (m->what == MOUSE_UP && m->button == 1 && over == 3)
		a->about[0] = '\0';
	if (m->what == MOUSE_UP && m->button == 1 && over != 0)
		ask_answer(w, over != 2);
}

static void
free_data(struct window *w)
{
	free(w->data);
}

static const struct app ask_app = {
	.icon = ICON_INFO, .paint = ask_paint, .key = ask_key,
	.mouse = ask_mouse, .closed = free_data,
};

static struct ask *
ask_new(const char *question, const char *button)
{
	struct ask *a = calloc(1, sizeof(*a));

	if (a != NULL) {
		snprintf(a->question, sizeof(a->question), "%s", question);
		snprintf(a->button, sizeof(a->button), "%s", button);
	}
	return a;
}

static unsigned
ask_window(struct ask *a)
{
	struct window *w;
	int width = text_width(a->question, 16, 0) + 100, least = a->typed ||
	    a->save ? 420 : 340;

	w = window_new(&ask_app, a, ask_choice(a) ? a->button : "bryairBSD",
	    width < least ? least : width, a->typed ? 114 : 98);
	if (w == NULL) {
		free(a);
		return 0;
	}
	w->fixed = true;
	w->above = true;
	window_center(w);
	return w->id;
}

void
ask_open(const char *question, const char *button, void (*yes)(void))
{
	struct ask *a = ask_new(question, button);

	if (a == NULL)
		return;
	a->yes = yes;
	ask_window(a);
}

void
ask_for(const char *question, const char *button,
    void (*yes)(unsigned, const char *), unsigned id, const char *about)
{
	struct ask *a = ask_new(question, button);

	if (a == NULL)
		return;
	a->done = yes;
	a->id = id;
	snprintf(a->about, sizeof(a->about), "%s", about != NULL ? about : "");
	ask_window(a);
}

void
prompt_open(const char *question, const char *initial, const char *button,
    void (*done)(unsigned, const char *), unsigned id)
{
	struct ask *a = ask_new(question, button);

	if (a == NULL)
		return;
	a->done = done;
	a->id = id;
	a->typed = true;
	field_set(&a->field, initial);
	ask_window(a);
}

unsigned
ask_save(const char *name, void (*done)(unsigned, const char *), unsigned id)
{
	char question[128];
	struct ask *a;

	snprintf(question, sizeof(question), "Save the changes to %.90s?",
	    name);
	a = ask_new(question, "Save");
	if (a == NULL)
		return 0;
	a->done = done;
	a->id = id;
	a->save = true;
	snprintf(a->about, sizeof(a->about), "save");
	return ask_window(a);
}

/* ---- About ---- */

struct about {
	char lines[5][2][96];
	int n;
};

static void
about_paint(struct window *w, struct surface *s)
{
	struct about *a = w->data;
	int i, y = 254, tw;
	struct surface *big;

	plate_draw(s, (struct rect){ 0, 0, s->w, s->h });
	pane_draw(s, (struct rect){ 1, 1, s->w - 2, 226 });
	big = surface_scaled(logo, 236, 160);
	if (big != NULL)
		blit(s, big, (struct rect){ 0, 0, 236, 160 }, (s->w - 236) / 2,
		    14);
	surface_free(big);
	tw = text_width("bryairBSD", 32, TEXT_BOLD);
	text(s, (s->w - tw) / 2, 210, "bryairBSD", 32, TEXT_BOLD,
	    theme.pane_ink);
	for (i = 0; i < a->n; i++, y += 21) {
		tw = text_width(a->lines[i][0], 14, TEXT_BOLD);
		steel_text(s, 108 - tw, y, a->lines[i][0], 14, TEXT_BOLD,
		    theme.soft);
		text_fit(s, 120, y, s->w - 128, a->lines[i][1], 14, 0,
		    theme.ink);
	}
}

static void
about_key(struct window *w, const struct key *k)
{
	if (k->ch == 27 || k->ch == '\r')
		window_close(w);
}

static const struct app about_app = {
	.icon = ICON_INFO, .paint = about_paint, .key = about_key,
	.closed = free_data,
};

static void
about_line(struct about *a, const char *name, const char *value)
{
	snprintf(a->lines[a->n][0], sizeof(a->lines[0][0]), "%s", name);
	snprintf(a->lines[a->n++][1], sizeof(a->lines[0][1]), "%s", value);
}

static void
processor(char *buf, size_t room)
{
#ifdef __FreeBSD__
	if (sysctlbyname("hw.model", buf, &room, NULL, 0) < 0)
		buf[0] = '\0';
#else
	FILE *f = fopen("/proc/cpuinfo", "r");
	char row[256], *colon;

	buf[0] = '\0';
	while (f != NULL && fgets(row, sizeof(row), f) != NULL)
		if (strncmp(row, "model name", 10) == 0 &&
		    (colon = strchr(row, ':')) != NULL) {
			colon[1 + strcspn(colon + 1, "\n")] = '\0';
			snprintf(buf, room, "%s", colon + 2);
			break;
		}
	if (f != NULL)
		fclose(f);
#endif
}

void
about_open(void)
{
	struct about *a = calloc(1, sizeof(*a));
	struct utsname u;
	struct window *w;
	char buf[96];

	if (a == NULL)
		return;
	if (uname(&u) == 0) {
		snprintf(buf, sizeof(buf), "%.40s %.40s", u.sysname,
		    u.release);
		about_line(a, "Kernel", buf);
	}
	processor(buf, sizeof(buf));
	if (buf[0] != '\0')
		about_line(a, "Processor", buf);
	if (card_name() != NULL)
		about_line(a, "Graphics", card_name());
	snprintf(buf, sizeof(buf), "%.1f GB", (double)sysconf(_SC_PHYS_PAGES) *
	    sysconf(_SC_PAGESIZE) / 1e9);
	about_line(a, "Memory", buf);
	snprintf(buf, sizeof(buf), "%d \xc3\x97 %d", output.w, output.h);
	about_line(a, "Screen", buf);
	w = window_new(&about_app, a, "About bryairBSD", 400,
	    242 + a->n * 21);
	if (w == NULL)
		free(a);
	else
		w->fixed = true;
}
