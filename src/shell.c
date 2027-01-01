/* SPDX-License-Identifier: 0BSD */
/* What's around the windows: the bar, the menu, the menus that open with the
 * right button, the calendar, the window switcher and messages. */
#include <ctype.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <time.h>

#include "disks.h"
#include "gate.h"
#include "install.h"
#include "keys.h"
#include "net.h"
#include "programs.h"
#include "screens.h"
#include "update.h"
#include "session.h"
#include "shell.h"
#include "sound.h"
#include "status.h"
#include "wall.h"

/* ---- What can be started ---- */

static void open_terminal(void) { terminal_open(NULL, NULL); }
static void open_files(void) { files_open(NULL); }
static void open_editor(void) { editor_open(NULL); }
static void open_paint(void) { paint_open(NULL); }
static void open_settings(void) { settings_open(-1); }

/* The bar's settings count on this order, so new ones go at the end. */
const struct program programs[] = {
	{ "Terminal", ICON_TERMINAL, open_terminal, "shell console command" },
	{ "Files", ICON_FOLDER, open_files, "folders documents pictures" },
	{ "Text Editor", ICON_EDITOR, open_editor, "write notes notepad" },
	{ "Paint", ICON_PAINT, open_paint, "draw picture brush" },
	{ "Calculator", ICON_CALCULATOR, calculator_open, "math numbers" },
	{ "System Monitor", ICON_MONITOR, monitor_open,
	    "processes memory processor task manager" },
	{ "Mines", ICON_MINES, mines_open, "game play minesweeper" },
	{ "Settings", ICON_SETTINGS, open_settings, "options preferences" },
	{ "About bryairBSD", ICON_INFO, about_open, "version computer" },
};
const int nprograms = sizeof(programs) / sizeof(*programs);

static void set_background(void) { settings_open(PAGE_BACKGROUND); }
static void set_look(void) { settings_open(PAGE_LOOK); }
static void set_windows(void) { settings_open(PAGE_WINDOWS); }
static void set_bar(void) { settings_open(PAGE_BAR); }
static void set_sound(void) { settings_open(PAGE_SOUND); }
static void set_network(void) { settings_open(PAGE_NETWORK); }
static void set_input(void) { settings_open(PAGE_INPUT); }
static void set_screens(void) { settings_open(PAGE_SCREENS); }
static void set_updates(void) { settings_open(PAGE_UPDATES); }
static void set_time(void) { settings_open(PAGE_TIME); }
static void set_terminal(void) { settings_open(PAGE_TERMINAL); }

static void power_off(void) { session_power(false); }
static void restart(void) { session_power(true); }

static void leave_power_off(void) { desk_leave(power_off); }
static void leave_restart(void) { desk_leave(restart); }

static void
ask_power_off(void)
{
	ask_open("Shut down the computer?", "Shut Down", leave_power_off);
}

static void
ask_restart(void)
{
	ask_open("Restart the computer?", "Restart", leave_restart);
}

static void
ask_install(void)
{
	ask_open("Close everything, and install?", "Install", desk_quit);
}

/* These are found by typing. */
static const struct program others[] = {
	{ "Change Background", ICON_PICTURE, set_background,
	    "wallpaper picture desktop settings" },
	{ "Colors and Look", ICON_BRUSH, set_look,
	    "theme dark light mode accent corners settings" },
	{ "Window Settings", ICON_SETTINGS, set_windows,
	    "animations shadows buttons" },
	{ "Bar Settings", ICON_SETTINGS, set_bar,
	    "taskbar panel" },
	{ "Sound Settings", ICON_SOUND, set_sound,
	    "volume speakers headphones microphone audio" },
	{ "Network Settings", ICON_NETWORK, set_network,
	    "wi-fi wifi wireless internet cable" },
	{ "System Updates", ICON_UPDATE, set_updates,
	    "upgrade version newest system" },
	{ "Screen Settings", ICON_SCREENS, set_screens,
	    "monitor display resolution pixels" },
	{ "Date and Time Settings", ICON_CLOCK, set_time,
	    "zone clock hour summer country city" },
	{ "Mouse and Keyboard Settings", ICON_SETTINGS, set_input,
	    "speed scroll repeat layout language accents" },
	{ "Terminal Settings", ICON_SETTINGS, set_terminal, "font colors" },
	{ "Take a Screenshot", ICON_CAMERA, screenshot, "picture screen" },
	/* This one is only there on the USB stick. */
	{ "Install bryairBSD", ICON_COMPUTER, ask_install, "setup disk" },
	/* A session has the first and the third of these, and the desktop has
	 * the second when it was started by hand. */
	{ "Lock the Screen", ICON_COMPUTER, desk_lock, "away" },
	{ "Quit the Desktop", ICON_QUIT, desk_quit, "exit leave" },
	{ "Log Out", ICON_QUIT, desk_quit, "exit quit leave" },
	{ "Restart", ICON_RESTART, ask_restart, "reboot" },
	{ "Shut Down", ICON_POWER, ask_power_off, "power off turn" },
};
enum { OTHERS = sizeof(others) / sizeof(*others), POWERS = 3,
	LOG_OUT = OTHERS - POWERS, QUIT = LOG_OUT - 1, LOCK = QUIT - 1,
	INSTALL = LOCK - 1 };

/* ---- Things that open over the windows ---- */

struct overlay {
	bool open;		/* false while it fades away, too */
	struct rect at;
	struct surface *pic;
	bool dirty;
	struct motion motion;
	void (*paint)(struct surface *);
	int rise;		/* it comes from this much lower */
};

static void menu_paint(struct surface *);
static void popup_paint(struct surface *);
static void calendar_paint(struct surface *);
static void switcher_paint(struct surface *);
static void tip_paint(struct surface *);
static void level_paint(struct surface *);
static void volume_paint(struct surface *);
static void toast_paint(struct surface *);

enum { MENU, CALENDAR, VOLUME, POPUP, SWITCHER, TIP, LEVEL, TOAST, OVERLAYS };
static struct overlay overlays[OVERLAYS] = {
	[MENU] = { .paint = menu_paint, .rise = 14 },
	[CALENDAR] = { .paint = calendar_paint, .rise = 14 },
	[VOLUME] = { .paint = volume_paint, .rise = 14 },
	[POPUP] = { .paint = popup_paint, .rise = -5 },
	[SWITCHER] = { .paint = switcher_paint },
	[TIP] = { .paint = tip_paint },
	[LEVEL] = { .paint = level_paint },
	[TOAST] = { .paint = toast_paint, .rise = 12 },
};

static bool
showing(const struct overlay *o)
{
	return o->pic != NULL && (o->open || o->motion.length > 0);
}

static void
overlay_show(int which, struct rect at)
{
	struct overlay *o = &overlays[which];
	struct rect from = at;

	if (showing(o))
		damage(grown(o->motion.at, SHADOW));
	if (o->pic == NULL || o->pic->w != at.w || o->pic->h != at.h) {
		surface_free(o->pic);
		o->pic = surface_new(at.w, at.h);
		if (o->pic == NULL)
			return;
	}
	from.y += settings.bar_top && o->rise > 0 ? -o->rise : o->rise;
	if (o->open)
		motion_begin(&o->motion, at, at, 255, 255, 0);
	else
		motion_begin(&o->motion, from, at, 0, 255, which == MENU ||
		    which == CALENDAR || which == VOLUME ? 150 : 100);
	if (o->motion.length == 0)
		damage(grown(at, SHADOW));
	o->at = at;
	o->open = o->dirty = true;
}

static void
overlay_hide(int which)
{
	struct overlay *o = &overlays[which];
	struct rect to = o->at;

	if (!o->open)
		return;
	o->open = false;
	to.y += (settings.bar_top && o->rise > 0 ? -o->rise : o->rise) / 2;
	motion_begin(&o->motion, o->motion.at, to, o->motion.alpha, 0, 90);
	damage(grown(o->at, SHADOW));
}

static void
overlay_dirty(int which)
{
	overlays[which].dirty = true;
}

static void
panel(struct surface *s)
{
	struct rect r = { 0, 0, s->w, s->h };
	int round = corner_low();

	plate_draw(s, r);
	fill(s, (struct rect){ 1, 1, s->w - 2, 1 }, theme.shine);
	fill(s, (struct rect){ 1, 2, 1, s->h - 3 }, theme.lip);
	fill(s, (struct rect){ s->w - 2, 2, 1, s->h - 3 }, 0x20000000);
	fill(s, (struct rect){ 1, s->h - 2, s->w - 2, 1 }, 0x30000000);
	round_cut(s, r, round, round);
	round_line(s, r, round, round, 1, theme.frame);
}

/* ---- The bar ---- */

enum part { PART_NONE, PART_START, PART_PIN, PART_TASK, PART_UPDATE, PART_KEYS, PART_NET,
	PART_SOUND, PART_CLOCK, PART_REST };

static struct slot {
	enum part part;
	int index;
	struct rect r;
} slots[MAXWINDOWS + 24];
static int nslots;
static struct surface *bar, *bar_back, *logo_small, *logo_menu;
static bool bar_dirty = true;
static struct slot over;		/* the pointer is there */
static char clock_text[64];
static int64_t tip_at;
static int point_x, point_y;

static int
bar_size(void)
{
	static const int sizes[] = { 32, 40, 50 };

	return sizes[settings.bar_size];
}

struct rect
bar_rect(void)
{
	struct rect m = monitor_main();

	return (struct rect){ m.x, settings.bar_top ? m.y : m.y + m.h -
	    bar_size(), m.w, bar_size() };
}

/* What windows can have of a screen */
struct rect
work_area_on(struct rect m)
{
	struct rect b = bar_rect();

	if (b.x != m.x || b.w != m.w)
		return m;
	m.y += settings.bar_top ? b.h : 0;
	m.h -= b.h;
	return m;
}

struct rect
work_area(void)
{
	return work_area_on(monitor_main());
}

/* Something in a corner next to the clock, or in the middle near the bar */
static struct rect
near_clock(int w, int h)
{
	struct rect area = work_area();

	return (struct rect){ area.x + area.w - w - 6, settings.bar_top ?
	    area.y + 6 : area.y + area.h - h - 6, w, h };
}

static struct rect
near_bar(int w, int h)
{
	struct rect area = work_area();

	return (struct rect){ area.x + (area.w - w) / 2, settings.bar_top ?
	    area.y + 24 : area.y + area.h - h - 24, w, h };
}

void
bar_changed(void)
{
	bar_dirty = true;
}

static int
bar_font(void)
{
	return settings.bar_size == 2 ? 15 : 14;
}

static void
program_draw(struct surface *s, const struct program *p, int x, int y,
    int size)
{
	if (p->icon == ICON_APP)
		picture_icon(s, program_icon(p->name), p->name, x, y, size);
	else
		icon_draw(s, p->icon, x, y, size);
}

/* Where everything on the bar goes; both for drawing and for the mouse. */
static const struct program *pinned[24];

static void
bar_layout(void)
{
	int h = bar_size(), icon = h + 2, x = h + 18, n = 0, i, pins;
	int clock = text_width(clock_text, bar_font(), TEXT_BOLD) + 24;
	int room, each, most = settings.bar_names ? 176 : icon;
	int wide = bar_rect().w, sign = h >= 50 ? 38 : 32, signs = 0;

	signs = ((update.state == UPDATE_READY) + (keys_layout(1) != NULL) +
	    net_here() + sound.here) * sign;
	clock += signs > 0 ? signs + 4 : 0;

	slots[n++] = (struct slot){ PART_START, 0, { 0, 0, x, h } };
	pins = programs_pinned(pinned, 24);
	room = wide - x - clock - pins * icon - 16;
	each = nwindows > 0 ? room / nwindows : most;
	each = each > most ? most : each;
	if (settings.bar_center) {
		int all = pins * icon + nwindows * each + (pins > 0 &&
		    nwindows > 0 ? 10 : 0);

		i = (wide - all) / 2;
		if (i > x && i + all < wide - clock)
			x = i;
	}
	for (i = 0; i < pins; i++, x += icon)
		slots[n++] = (struct slot){ PART_PIN, i, { x + 1, 4, icon - 2,
		    h - 8 } };
	if (pins > 0)
		x += 10;
	for (i = 0; i < nwindows; i++, x += each)
		slots[n++] = (struct slot){ PART_TASK, i, { x + 2, 4, each - 4,
		    h - 8 } };
	x = wide - clock;
	if (update.state == UPDATE_READY) {
		slots[n++] = (struct slot){ PART_UPDATE, 0, { x, 0, sign,
		    h } };
		x += sign;
	}
	if (keys_layout(1) != NULL) {
		slots[n++] = (struct slot){ PART_KEYS, 0, { x, 0, sign, h } };
		x += sign;
	}
	if (net_here()) {
		slots[n++] = (struct slot){ PART_NET, 0, { x, 0, sign, h } };
		x += sign;
	}
	if (sound.here) {
		slots[n++] = (struct slot){ PART_SOUND, 0, { x, 0, sign, h } };
		x += sign;
	}
	x += signs > 0 ? 4 : 0;
	slots[n++] = (struct slot){ PART_CLOCK, 0, { x, 0, wide - x,
	    h } };
	nslots = n;
}

struct rect
task_place(struct window *w)
{
	struct rect b = bar_rect(), r = { b.w / 2, 0, 60, b.h };
	int i;

	bar_layout();
	for (i = 0; i < nslots; i++)
		if (slots[i].part == PART_TASK && tasks[slots[i].index] == w)
			r = slots[i].r;
	r.x += b.x;
	r.y += b.y;
	return r;
}

void
bar_wallpaper(void)
{
	/* Glass shows what's behind it, but blurred. */
	surface_free(bar_back);
	bar_back = NULL;
	if (settings.bar_look == BAR_GLASS && wallpaper != NULL) {
		bar_back = surface_new(bar_rect().w, bar_size());
		if (bar_back != NULL) {
			blit_opaque(bar_back, wallpaper, bar_rect(), 0, 0);
			blur(bar_back, 14);
		}
	}
	bar_changed();
}

void
shell_resized(void)
{
	int h = bar_size() - 9;

	surface_free(bar);
	bar = surface_new(bar_rect().w, bar_size());
	surface_free(logo_small);
	logo_small = surface_scaled(logo, h * 46 / 31, h);
	if (bar == NULL || logo_small == NULL)
		die("no memory for the bar");
	shell_close();
	bar_wallpaper();
}

void
shell_start(void)
{
	programs_load();
	logo_menu = surface_scaled(logo, 62, 42);
	if (logo_menu == NULL)
		die("no memory");
}

static bool net_menu_open(void);

static void
bar_paint(void)
{
	struct surface *s = bar;
	int h = s->h, i, size = bar_font(), round = settings.shape ==
	    SHAPE_ROUNDER ? (h - 8) / 2 : (int)bend(7);
	bool glass = settings.bar_look == BAR_GLASS && bar_back != NULL;
	uint32_t ink = glass ? 0xffffffff : theme.dark ? 0xffeef2f6 :
	    0xff23272b;
	struct rect all = { 0, 0, s->w, h };

	bar_layout();
	if (glass) {
		blit_opaque(s, bar_back, all, 0, 0);
		fill(s, all, theme.dark ? 0x90101620 : 0x58182230);
		fill(s, (struct rect){ 0, settings.bar_top ? h - 1 : 0, s->w,
		    1 }, 0x40ffffff);
	} else if (settings.bar_look == BAR_PLAIN)
		fill(s, all, theme.dark ? 0xff1d232a : 0xffe6eaee);
	else {
		steel(s, all, theme.bar_top, theme.bar_bottom, 6);
		fill(s, (struct rect){ 0, settings.bar_top ? h - 1 : 0, s->w,
		    1 }, theme.dark ? 0xff0b0e12 : 0xff4a525b);
		fill(s, (struct rect){ 0, settings.bar_top ? 0 : 1, s->w, 1 },
		    theme.dark ? 0x38ffffff : 0xe0ffffff);
	}
	for (i = 0; i < nslots; i++) {
		struct slot *p = &slots[i];
		struct rect r = p->r;
		bool hot = over.part == p->part && over.index == p->index;
		int icon = h >= 50 ? 32 : h >= 40 ? 24 : 20;
		struct window *w;
		bool on;

		if (p->part == PART_TASK && i > 0 && slots[i - 1].part ==
		    PART_PIN && !glass) {
			fill(s, (struct rect){ r.x - 8, 6, 1, h - 12 },
			    theme.dark ? 0x80000000 : 0x60000000);
			fill(s, (struct rect){ r.x - 7, 6, 1, h - 12 },
			    theme.lip);
		}
		if (p->part == PART_START) {
			struct rect in = { 4, 3, r.w - 8, h - 6 };

			if (overlays[MENU].open)
				round_fill(s, in, round, round, 0x60000000 |
				    (theme.accent & 0xffffff), 0x60000000 |
				    (theme.accent_top & 0xffffff));
			else if (hot)
				round_fill(s, in, round, round, 0x50ffffff,
				    0x30ffffff);
			blit(s, logo_small, (struct rect){ 0, 0, logo_small->w,
			    logo_small->h }, (r.w - logo_small->w) / 2,
			    (h + 1 - logo_small->h) / 2);
		} else if (p->part == PART_PIN) {
			if (hot)
				round_fill(s, r, round, round, 0x70ffffff,
				    0x40ffffff);
			program_draw(s, pinned[p->index], r.x + (r.w - icon) /
			    2, r.y + (r.h - icon) / 2, icon);
		} else if (p->part == PART_UPDATE) {
			int size = h >= 50 ? 24 : h >= 40 ? 20 : 17;

			if (hot)
				round_fill(s, (struct rect){ r.x + 1, 4, r.w -
				    2, h - 8 }, round, round, 0x60ffffff,
				    0x38ffffff);
			icon_draw(s, ICON_UPDATE, r.x + (r.w - size) / 2, (h -
			    size) / 2, size);
		} else if (p->part == PART_KEYS) {
			const char *sign = keys_layout(keys_which())->sign;
			int x = r.x + (r.w - text_width(sign, size, TEXT_BOLD))
			    / 2;

			if (hot)
				round_fill(s, (struct rect){ r.x + 1, 4, r.w -
				    2, h - 8 }, round, round, 0x60ffffff,
				    0x38ffffff);
			if (!glass && !theme.dark)
				text(s, x, (h + 10) / 2 + 1, sign, size,
				    TEXT_BOLD, 0x90ffffff);
			text(s, x, (h + 10) / 2, sign, size, TEXT_BOLD, ink);
		} else if (p->part == PART_NET || p->part == PART_SOUND) {
			int size = h >= 50 ? 24 : h >= 40 ? 20 : 17;
			int x = r.x + (r.w - size) / 2, y = (h + 1 - size) / 2;
			bool open = p->part == PART_SOUND ?
			    overlays[VOLUME].open : net_menu_open();
			int back = !glass && !theme.dark;

			if (hot || open)
				round_fill(s, (struct rect){ r.x + 1, 4, r.w -
				    2, h - 8 }, round, round, 0x60ffffff,
				    0x38ffffff);
			/* The light edge that letters have on steel */
			for (; back >= 0; back--) {
				uint32_t c = back ? 0x90ffffff : ink;

				if (p->part == PART_NET)
					sign_net(s, x, y + back, size, c);
				else
					sign_sound(s, x, y + back, size,
					    sound.volume, sound.muted, c);
			}
		} else if (p->part == PART_CLOCK) {
			int y = (h + 10) / 2;

			if (settings.bar_look == BAR_STEEL) {
				pane_draw(s, (struct rect){ r.x + 2, 4, r.w -
				    7, h - 9 });
				if (hot || overlays[CALENDAR].open)
					fill(s, (struct rect){ r.x + 3, 5,
					    r.w - 9, h - 11 }, 0x20ffffff);
				text(s, r.x + 11, y, clock_text, size,
				    TEXT_BOLD, theme.pane_ink);
				continue;
			}
			if (hot || overlays[CALENDAR].open)
				round_fill(s, (struct rect){ r.x + 3, 4,
				    r.w - 7, h - 8 }, round, round,
				    0x60ffffff, 0x38ffffff);
			if (!glass && !theme.dark)
				text(s, r.x + 12, y + 1, clock_text, size,
				    TEXT_BOLD, 0x90ffffff);
			text(s, r.x + 12, y, clock_text, size, TEXT_BOLD, ink);
		} else if (p->part == PART_TASK) {
			uint32_t color = ink;

			w = tasks[p->index];
			on = window_focused(w);
			if (on) {
				struct rect in = { r.x, r.y, r.w, r.h - 1 };

				accent_fill(s, in, hot);
				sunken(s, in, round, theme.accent_edge,
				    theme.lip, 0x60);
				color = 0xffffffff;
			} else if (glass || settings.bar_look == BAR_PLAIN)
				round_fill(s, r, round, round, glass ? (hot ?
				    0x50ffffff : 0x28ffffff) : hot ?
				    0x40808890 : 0x24808890, glass ? (hot ?
				    0x40ffffff : 0x1cffffff) : hot ?
				    0x40808890 : 0x24808890);
			else
				raised_draw(s, (struct rect){ r.x, r.y, r.w,
				    r.h - 1 }, round, hot ? UI_HOT : 0,
				    BUTTON_PLAIN);
			if (w->minimized)
				color = mix(ink, theme.dark || glass ?
				    0xff606a74 : 0xffa0a8b0, 45, 100);
			if (r.w < icon + 4)
				continue;
			if (!settings.bar_names || r.w < 60) {
				window_icon(s, w, r.x + (r.w -
				    icon) / 2, r.y + (r.h - icon) / 2, icon);
				continue;
			}
			window_icon(s, w, r.x + 8, r.y + (r.h -
			    icon) / 2, icon);
			text_fit(s, r.x + icon + 15, r.y + (r.h + 10) / 2,
			    r.w - icon - 23, w->title, size, 0, color);
		}
	}
	bar_dirty = false;
	damage_changes(bar, all, bar_rect().x, bar_rect().y);
}

static void
clock_update(void)
{
	time_t now = time(NULL);
	struct tm tm;
	char str[sizeof(clock_text)], how[40];

	snprintf(how, sizeof(how), "%s%s%s%s", settings.clock_date ?
	    "%a %d %b  " : "", settings.clock_24 ? "%H:%M" : "%I:%M",
	    settings.clock_seconds ? ":%S" : "", settings.clock_24 ? "" :
	    " %p");
	if (localtime_r(&now, &tm) == NULL ||
	    strftime(str, sizeof(str), how, &tm) == 0)
		return;
	if (strcmp(str, clock_text) != 0) {
		memcpy(clock_text, str, sizeof(str));
		bar_changed();
	}
}

static struct slot
bar_find(int x, int y)
{
	struct rect r = bar_rect();
	int i;

	if (!rect_has(r, x, y) || window_full_now() != NULL)
		return (struct slot){ 0 };
	bar_layout();
	for (i = 0; i < nslots; i++) {
		/* The screen's edge is part of what's next to it. */
		struct rect in = { slots[i].r.x, 0, slots[i].r.w, r.h };

		if (rect_has(in, x - r.x, y - r.y))
			return slots[i];
	}
	return (struct slot){ PART_REST, 0, { 0 } };
}

/* ---- Menus at the pointer ---- */

enum { POPUP_ROW = 25, POPUP_GAP = 8, POPUP_MOST = 24 };

static struct {
	struct {
		enum icon icon;
		char label[64], hint[24];
		int cmd, bars;
		bool line, off, checked, locked;
	} items[POPUP_MOST];
	int n, hover, x, y;
	bool moved, icons;
	void (*chosen)(unsigned, int);
	unsigned id;
} popup;

static struct rect
popup_row(int i)
{
	int y = 5, k;

	for (k = 0; k < i; k++)
		y += popup.items[k].line ? POPUP_GAP : POPUP_ROW;
	return (struct rect){ 3, y, overlays[POPUP].at.w - 6,
	    popup.items[i].line ? POPUP_GAP : POPUP_ROW };
}

static void
popup_paint(struct surface *s)
{
	int i, left = popup.icons ? 38 : 28;

	panel(s);
	for (i = 0; i < popup.n; i++) {
		struct rect r = popup_row(i);
		bool on = i == popup.hover;
		uint32_t ink = popup.items[i].off ? mix(theme.soft,
		    theme.steel, 45, 100) : on ? 0xffffffff : theme.ink;

		if (popup.items[i].line) {
			groove_draw(s, r.x + 4, r.y + 3, r.w - 8);
			continue;
		}
		if (on)
			accent_fill(s, r, false);
		if (popup.items[i].checked) {
			line(s, r.x + 10, r.y + 12, r.x + 13.5f, r.y + 16, 2,
			    ink);
			line(s, r.x + 13.5f, r.y + 16, r.x + 20, r.y + 7, 2,
			    ink);
		} else if (popup.items[i].icon != ICON_NONE) {
			if (on)
				round_fill(s, (struct rect){ r.x + 6, r.y + 2,
				    21, 21 }, bend(4), bend(4), 0xc0ffffff,
				    0xc0ffffff);
			icon_draw(s, popup.items[i].icon, r.x + 8, r.y + 4,
			    17);
		}
		text_fit(s, r.x + left, r.y + 17, r.w - left - 8,
		    popup.items[i].label, 14, 0, ink);
		if (popup.items[i].bars > 0)
			sign_wifi(s, r.x + r.w - 27, r.y + 3, 19,
			    popup.items[i].bars, ink);
		if (popup.items[i].locked)
			sign_lock(s, r.x + r.w - 44, r.y + 5, 14, ink);
		if (popup.items[i].hint[0] != '\0')
			text(s, r.x + r.w - 10 - text_width(
			    popup.items[i].hint, 12, 0), r.y + 17,
			    popup.items[i].hint, 12, 0, on ? 0xd0ffffff :
			    theme.soft);
	}
}

void
popup_open(const struct item *items, int n, void (*chosen)(unsigned, int),
    unsigned id)
{
	int i, w = 150, h = 10, x = point_x, y = point_y, icons = 0;
	struct rect area = work_area(), m;

	popup.n = n > POPUP_MOST ? POPUP_MOST : n;
	for (i = 0; i < popup.n; i++) {
		int wide;

		popup.items[i].line = items[i].label == NULL;
		popup.items[i].icon = items[i].icon;
		popup.items[i].cmd = items[i].cmd;
		popup.items[i].off = items[i].off;
		popup.items[i].checked = items[i].checked;
		popup.items[i].bars = items[i].bars;
		popup.items[i].locked = items[i].locked;
		snprintf(popup.items[i].label, sizeof(popup.items[i].label),
		    "%s", items[i].label != NULL ? items[i].label : "");
		snprintf(popup.items[i].hint, sizeof(popup.items[i].hint),
		    "%s", items[i].hint != NULL ? items[i].hint : "");
		icons |= items[i].icon != ICON_NONE;
		wide = text_width(popup.items[i].label, 14, 0) + 66;
		if (items[i].bars > 0)
			wide += 48;
		if (items[i].hint != NULL)
			wide += text_width(items[i].hint, 12, 0) + 24;
		w = wide > w ? wide : w;
		h += items[i].label == NULL ? POPUP_GAP : POPUP_ROW;
	}
	if (w > 380)
		w = 380;
	popup.icons = icons;
	popup.chosen = chosen;
	popup.id = id;
	popup.hover = -1;
	popup.x = x;
	popup.y = y;
	popup.moved = false;
	/* Keep it on the screen, and off the bar. */
	m = monitor_at(x, y);
	if (x + w > m.x + m.w - 4)
		x = m.x + m.w - 4 - w;
	if (y + h > m.y + m.h - 4)
		y = y - h;
	if (rect_has(bar_rect(), point_x, point_y))
		y = settings.bar_top ? area.y + 4 : area.y + area.h - h - 4;
	overlay_hide(MENU);
	overlay_hide(CALENDAR);
	overlay_hide(VOLUME);
	overlay_hide(TIP);
	overlays[POPUP].open = false;
	overlay_show(POPUP, (struct rect){ x < m.x + 4 ? m.x + 4 : x,
	    y < m.y + 4 ? m.y + 4 : y, w, h });
}

static int
popup_find(int x, int y)
{
	struct rect at = overlays[POPUP].at;
	int i;

	for (i = 0; i < popup.n; i++)
		if (!popup.items[i].line && !popup.items[i].off &&
		    rect_has(popup_row(i), x - at.x, y - at.y))
			return i;
	return -1;
}

static void
popup_choose(int i)
{
	void (*chosen)(unsigned, int) = popup.chosen;
	unsigned id = popup.id;

	overlay_hide(POPUP);
	if (i >= 0 && chosen != NULL)
		chosen(id, popup.items[i].cmd);
}

static void
popup_key(const struct key *k)
{
	int step = k->ch == K_DOWN ? 1 : k->ch == K_UP ? -1 : 0, i, at;

	if (k->ch == 27)
		overlay_hide(POPUP);
	else if (k->ch == '\r' && popup.hover >= 0)
		popup_choose(popup.hover);
	else if (step != 0) {
		at = popup.hover < 0 && step < 0 ? 0 : popup.hover;
		for (i = 0; i < popup.n; i++) {
			at = (at + step + popup.n) % popup.n;
			if (!popup.items[at].line && !popup.items[at].off)
				break;
		}
		popup.hover = at;
		overlay_dirty(POPUP);
	}
}

/* ---- The menu ---- */

enum { INSTALLED = 1024, MENU_W = 280, MENU_HEAD = 54, MENU_ROW = 30,
	MENU_FOOT = 40, MENU_LIST = MENU_HEAD + 40 };

static struct {
	struct field find;
	const struct program *found[INSTALLED + 40];
	int n, hover, foot;
	int top, rows;		/* the first one shown, and how many */
} menu;

static bool
matches(const struct program *p, const char *find)
{
	const char *in[2] = { p->name, p->words };
	size_t n = strlen(find);
	int i;

	/* At the start of any of its words. */
	for (i = 0; i < 2; i++) {
		const char *s = in[i];

		while (s != NULL && *s != '\0') {
			if (strncasecmp(s, find, n) == 0)
				return true;
			s += strcspn(s, " ");
			s += strspn(s, " ");
		}
	}
	return false;
}

static bool
other_shown(int i)
{
	if (i == LOCK && install_here())
		return false;
	if (i == LOG_OUT || i == LOCK)
		return session_here();
	if (i == INSTALL)
		return install_here();
	if (i == QUIT)
		return !session_here();
	return i < LOG_OUT || output.real;
}

static void
menu_search(void)
{
	const char *find = menu.find.text;
	const struct program *all[INSTALLED + 40];
	int pass, i, n = 0;

	/* The settings and what's about the computer come last. */
	for (i = 0; i < nprograms - 2; i++)
		all[n++] = &programs[i];
	n += programs_installed(all + n, INSTALLED);
	for (; i < nprograms; i++)
		all[n++] = &programs[i];
	menu.n = menu.top = 0;
	if (*find == '\0') {
		memcpy(menu.found, all, n * sizeof(*all));
		menu.n = n;
		menu.hover = -1;
		overlay_dirty(MENU);
		return;
	}
	/* Those whose name starts like it come first. */
	for (pass = 0; pass < 2; pass++)
		for (i = 0; i < n + OTHERS; i++) {
			const struct program *p = i < n ? all[i] :
			    &others[i - n];
			bool first = strncasecmp(p->name, find,
			    strlen(find)) == 0;

			if (i >= n && !other_shown(i - n))
				continue;
			if (first == (pass == 0) && matches(p, find))
				menu.found[menu.n++] = p;
		}
	menu.hover = menu.n > 0 ? 0 : -1;
	overlay_dirty(MENU);
}

static struct rect
menu_row(int i)
{
	return (struct rect){ 7, MENU_LIST + 1 + (i - menu.top) * MENU_ROW,
	    MENU_W - 14, MENU_ROW };
}

static struct rect
menu_button(int i)
{
	int n = output.real ? 4 : 2, h = overlays[MENU].at.h;

	return (struct rect){ MENU_W - 4 - (n - i) * 36, h - MENU_FOOT + 6,
	    34, 27 };
}

static const enum icon foot_icons[4] = { ICON_SETTINGS, ICON_QUIT,
	ICON_RESTART, ICON_POWER };
static const char *const foot_names[4] = { "Settings", "Quit the Desktop",
	"Restart", "Shut Down" };

static void
menu_paint(struct surface *s)
{
	int round = corner_low(), i;
	const char *user = getenv("USER");
	struct rect list;

	panel(s);
	pane(s, (struct rect){ 0, 0, s->w, MENU_HEAD }, 0, theme.pane_top,
	    theme.accent, theme.lip);
	round_cut(s, (struct rect){ 0, 0, s->w, s->h }, round, round);
	round_line(s, (struct rect){ 0, 0, s->w, s->h }, round, round, 1,
	    theme.frame);
	blit(s, logo_menu, (struct rect){ 0, 0, logo_menu->w, logo_menu->h },
	    10, (MENU_HEAD - logo_menu->h) / 2);
	text(s, 82, 35, "bryairBSD", 20, TEXT_BOLD, 0x80000000);
	text(s, 82, 34, "bryairBSD", 20, TEXT_BOLD, 0xffffffff);
	field_draw(s, (struct rect){ 6, MENU_HEAD + 7, s->w - 12, 26 },
	    &menu.find, "Type to search", true);
	list = (struct rect){ 6, MENU_LIST, s->w - 12, s->h - MENU_LIST -
	    MENU_FOOT };
	fill(s, list, theme.paper);
	for (i = menu.top; i < menu.n && i < menu.top + menu.rows; i++) {
		struct rect r = menu_row(i);
		const struct program *p = menu.found[i];
		bool on = i == menu.hover;

		if (on)
			accent_fill(s, r, false);
		else if ((i - menu.top) % 2 == 1)
			fill(s, r, theme.paper_other);
		program_draw(s, p, r.x + 7, r.y + 3, 24);
		text_fit(s, r.x + 40, r.y + 20, r.w - 48, p->name, 14, 0, on ?
		    0xffffffff : theme.ink);
	}
	if (menu.n > menu.rows) {
		int h = menu.rows * MENU_ROW;

		fill(s, (struct rect){ s->w - 12, list.y + 1 + h * menu.top /
		    menu.n, 4, h * menu.rows / menu.n }, theme.soft);
	}
	if (menu.n == 0)
		text(s, 16, MENU_LIST + 24, "Nothing found", 14, 0,
		    theme.soft);
	well_draw(s, list);
	if (menu.foot >= 0)
		steel_text(s, 10, s->h - MENU_FOOT + 25, menu.foot == 1 &&
		    session_here() ? "Log Out" : foot_names[menu.foot],
		    14, 0, theme.soft);
	else if (user != NULL && text_width(user, 14, TEXT_BOLD) < 120)
		steel_text(s, 10, s->h - MENU_FOOT + 25, user, 14, TEXT_BOLD,
		    theme.ink);
	for (i = 0; i < (output.real ? 4 : 2); i++) {
		struct rect r = menu_button(i);

		raised_draw(s, r, bend(6), menu.foot == i ? UI_HOT : 0,
		    BUTTON_PLAIN);
		icon_draw(s, foot_icons[i], r.x + 7, r.y + 3, 20);
	}
}

void
menu_toggle(void)
{
	struct rect area = work_area();
	int around = MENU_LIST + 2 + MENU_FOOT, h;

	if (overlays[MENU].open) {
		overlay_hide(MENU);
		bar_changed();
		return;
	}
	shell_close();
	menu.find.text[0] = '\0';
	menu.find.at = 0;
	menu.find.all = false;
	menu.foot = -1;
	programs_load();
	menu_search();
	menu.rows = (area.h - 12 - around) / MENU_ROW;
	if (menu.rows > menu.n)
		menu.rows = menu.n;
	h = around + menu.rows * MENU_ROW;
	overlay_show(MENU, (struct rect){ area.x + 6, settings.bar_top ?
	    area.y + 6 : area.y + area.h - 6 - h, MENU_W, h });
	bar_changed();
}

static void
menu_start(const struct program *p)
{
	overlay_hide(MENU);
	bar_changed();
	program_run(p, NULL);
}

static void
menu_foot(int i)
{
	menu_start(i == 0 ? &programs[7] : &others[i == 1 && !session_here() ?
	    QUIT : LOG_OUT + i - 1]);
}

static void
menu_scroll(int to)
{
	int most = menu.n > menu.rows ? menu.n - menu.rows : 0;

	menu.top = to < 0 ? 0 : to > most ? most : to;
	overlay_dirty(MENU);
}

static void
menu_point(int x, int y)
{
	struct rect at = overlays[MENU].at;
	int hover = menu.find.text[0] != '\0' ? menu.hover : -1, foot = -1, i;

	for (i = menu.top; i < menu.n && i < menu.top + menu.rows; i++)
		if (rect_has(menu_row(i), x - at.x, y - at.y))
			hover = i;
	for (i = 0; i < (output.real ? 4 : 2); i++)
		if (rect_has(menu_button(i), x - at.x, y - at.y))
			foot = i;
	if (hover != menu.hover || foot != menu.foot) {
		menu.hover = hover;
		menu.foot = foot;
		overlay_dirty(MENU);
	}
}

static void
menu_key(const struct key *k)
{
	int step = k->ch == K_DOWN || k->ch == '\t' ? 1 : k->ch == K_UP ? -1 :
	    0;

	if (k->ch == 27) {
		overlay_hide(MENU);
		bar_changed();
	} else if (k->ch == '\r') {
		if (menu.hover >= 0)
			menu_start(menu.found[menu.hover]);
	} else if (step != 0 && menu.n > 0) {
		if (menu.hover < 0)
			menu.hover = step > 0 ? 0 : menu.n - 1;
		else
			menu.hover = (menu.hover + step + menu.n) % menu.n;
		if (menu.hover < menu.top)
			menu_scroll(menu.hover);
		else if (menu.hover >= menu.top + menu.rows)
			menu_scroll(menu.hover - menu.rows + 1);
		overlay_dirty(MENU);
	} else if (field_key(&menu.find, k))
		menu_search();
	else
		overlay_dirty(MENU);
}

enum { PIN_OPEN = 1000, PIN_TOGGLE };

static const struct program *pin_about;

static void
pin_do(unsigned id, int cmd)
{
	(void)id;
	if (cmd == PIN_OPEN)
		program_run(pin_about, NULL);
	else {
		program_pin(pin_about);
		desk_settings();
	}
}

static void
pin_menu(const struct program *p)
{
	struct item items[] = {
		{ .icon = p->icon == ICON_APP ? ICON_NONE : p->icon,
		    .label = "Open", .cmd = PIN_OPEN },
		{ 0 },
		{ .label = program_pinned(p) ? "Remove From Bar" : "Keep in Bar",
		    .cmd = PIN_TOGGLE },
	};

	pin_about = p;
	popup_open(items, 3, pin_do, 0);
}

/* ---- The menus of the desktop and the bar ---- */

enum { D_TERMINAL, D_FILES, D_NEXT, D_BACKGROUND, D_LOOK, D_DARK, D_SHOT,
	D_SHOW, D_SETTINGS, D_BAR, D_TIME, D_CLOCK24, D_SECONDS, D_DATE, D_MONITOR,
	D_TOP, D_CENTER, D_NAMES };

static void
desktop_do(unsigned id, int cmd)
{
	bool changed = true;

	(void)id;
	switch (cmd) {
	case D_NEXT:
		/* Those that need nothing to be picked first. */
		settings.wallpaper = (settings.wallpaper + 1) % WALL_COLOR;
		toast("Background: %s", wall_names[settings.wallpaper]);
		break;
	case D_DARK:
		settings.dark = !settings.dark;
		break;
	case D_CLOCK24:
		settings.clock_24 = !settings.clock_24;
		break;
	case D_SECONDS:
		settings.clock_seconds = !settings.clock_seconds;
		break;
	case D_DATE:
		settings.clock_date = !settings.clock_date;
		break;
	case D_TOP:
		settings.bar_top = !settings.bar_top;
		break;
	case D_CENTER:
		settings.bar_center = !settings.bar_center;
		break;
	case D_NAMES:
		settings.bar_names = !settings.bar_names;
		break;
	default:
		changed = false;
	}
	if (changed) {
		desk_settings();
		return;
	}
	if (cmd == D_TERMINAL)
		open_terminal();
	else if (cmd == D_FILES)
		open_files();
	else if (cmd == D_BACKGROUND)
		set_background();
	else if (cmd == D_LOOK)
		set_look();
	else if (cmd == D_SHOT)
		screenshot();
	else if (cmd == D_SHOW)
		show_desktop();
	else if (cmd == D_SETTINGS)
		open_settings();
	else if (cmd == D_TIME)
		settings_open(PAGE_TIME);
	else if (cmd == D_BAR)
		set_bar();
	else if (cmd == D_MONITOR)
		monitor_open();
}

void
desktop_menu(void)
{
	struct item items[] = {
		{ .icon = ICON_PICTURE, .label = "Change Background",
		    .cmd = D_BACKGROUND },
		{ .label = "Next Background", .cmd = D_NEXT },
		{ .icon = ICON_BRUSH, .label = "Colors and Look",
		    .cmd = D_LOOK },
		{ .label = "Dark Mode", .cmd = D_DARK,
		    .checked = settings.dark },
		{ 0 },
		{ .icon = ICON_TERMINAL, .label = "Open Terminal",
		    .hint = "Super+T", .cmd = D_TERMINAL },
		{ .icon = ICON_FOLDER, .label = "Open Files",
		    .hint = "Super+E", .cmd = D_FILES },
		{ .icon = ICON_CAMERA, .label = "Take a Screenshot",
		    .hint = "PrtSc", .cmd = D_SHOT },
		{ 0 },
		{ .label = "Show or Hide Windows", .hint = "Super+D",
		    .cmd = D_SHOW, .off = nwindows == 0 },
		{ .icon = ICON_SETTINGS, .label = "Settings",
		    .hint = "Super+I", .cmd = D_SETTINGS },
	};

	popup_open(items, sizeof(items) / sizeof(*items), desktop_do, 0);
}

static void
bar_menu(void)
{
	struct item items[] = {
		{ .label = "On Top of the Screen", .cmd = D_TOP,
		    .checked = settings.bar_top },
		{ .label = "In the Middle", .cmd = D_CENTER,
		    .checked = settings.bar_center },
		{ .label = "Show Names", .cmd = D_NAMES,
		    .checked = settings.bar_names },
		{ 0 },
		{ .label = "Show or Hide Windows", .hint = "Super+D",
		    .cmd = D_SHOW, .off = nwindows == 0 },
		{ .icon = ICON_MONITOR, .label = "System Monitor",
		    .cmd = D_MONITOR },
		{ .icon = ICON_SETTINGS, .label = "Bar Settings",
		    .cmd = D_BAR },
	};

	popup_open(items, sizeof(items) / sizeof(*items), desktop_do, 0);
}

static void
clock_menu(void)
{
	struct item items[] = {
		{ .label = "24 Hours", .cmd = D_CLOCK24,
		    .checked = settings.clock_24 },
		{ .label = "Seconds", .cmd = D_SECONDS,
		    .checked = settings.clock_seconds },
		{ .label = "Date", .cmd = D_DATE,
		    .checked = settings.clock_date },
		{ 0 },
		{ .icon = ICON_CLOCK, .label = "Date and Time Settings",
		    .cmd = D_TIME },
	};

	popup_open(items, sizeof(items) / sizeof(*items), desktop_do, 0);
}

/* ---- The calendar ---- */

static struct {
	int year, month;		/* that's shown */
	int over;			/* 1 back, 2 on */
} calendar;

static struct rect
calendar_arrow(int i)
{
	return (struct rect){ i == 0 ? 7 : 249, 7, 34, 26 };
}

static void
calendar_paint(struct surface *s)
{
	static const char *const days[7] = { "Mo", "Tu", "We", "Th", "Fr",
	    "Sa", "Su" };
	time_t now = time(NULL);
	struct tm today, tm = { .tm_year = calendar.year, .tm_mon =
	    calendar.month, .tm_mday = 1, .tm_hour = 12, .tm_isdst = -1 };
	struct rect list = { 7, 39, s->w - 14, s->h - 39 - 28 };
	char buf[64];
	int i, d, first, last;

	panel(s);
	if (localtime_r(&now, &today) == NULL || mktime(&tm) == -1)
		return;
	first = (tm.tm_wday + 6) % 7;
	strftime(buf, sizeof(buf), "%B %Y", &tm);
	steel_text(s, (s->w - text_width(buf, 15, TEXT_BOLD)) / 2, 25, buf, 15,
	    TEXT_BOLD, theme.ink);
	for (i = 0; i < 2; i++) {
		struct rect r = calendar_arrow(i);
		float x = r.x + 17, k = i == 0 ? 3 : -3;

		raised_draw(s, r, bend(6), calendar.over == i + 1 ? UI_HOT : 0,
		    BUTTON_PLAIN);
		line(s, x + k, r.y + 8, x - k, r.y + 13, 2, theme.mark);
		line(s, x + k, r.y + 18, x - k, r.y + 13, 2, theme.mark);
	}
	fill(s, list, theme.paper);
	header_draw(s, (struct rect){ list.x, list.y, list.w, 22 });
	for (i = 0; i < 7; i++)
		text(s, 12 + i * 38 + (38 - text_width(days[i], 12,
		    TEXT_BOLD)) / 2, list.y + 15, days[i], 12, TEXT_BOLD,
		    theme.soft);
	tm.tm_mon++;
	tm.tm_mday = 0;
	tm.tm_isdst = -1;
	mktime(&tm);
	last = tm.tm_mday;
	for (d = 1; d <= last; d++) {
		int at = first + d - 1;
		struct rect r = { 12 + at % 7 * 38, list.y + 24 + at / 7 * 28,
		    38, 28 };
		bool on = d == today.tm_mday && calendar.month ==
		    today.tm_mon && calendar.year == today.tm_year;

		snprintf(buf, sizeof(buf), "%d", d);
		if (on)
			accent_fill(s, grown(r, -2), false);
		text(s, r.x + (38 - text_width(buf, 14, on ? TEXT_BOLD : 0)) /
		    2, r.y + 19, buf, 14, on ? TEXT_BOLD : 0, on ? 0xffffffff :
		    at % 7 >= 5 ? theme.soft : theme.ink);
	}
	strftime(buf, sizeof(buf), "Today is %A, %d %B", &today);
	well_draw(s, list);
	steel_text(s, (s->w - text_width(buf, 13, 0)) / 2, s->h - 10, buf, 13,
	    0, theme.soft);
}

static void
calendar_move(int months)
{
	calendar.month += months;
	calendar.year += calendar.month < 0 ? -1 : calendar.month > 11 ? 1 : 0;
	calendar.month = (calendar.month + 12) % 12;
	overlay_dirty(CALENDAR);
}

static void
calendar_toggle(void)
{
	time_t now = time(NULL);
	struct tm tm;

	if (overlays[CALENDAR].open) {
		shell_close();
		return;
	}
	shell_close();
	if (localtime_r(&now, &tm) == NULL)
		return;
	calendar.year = tm.tm_year;
	calendar.month = tm.tm_mon;
	calendar.over = 0;
	overlay_show(CALENDAR, near_clock(290, 264));
	bar_changed();
}

/* ---- Networks ---- */

enum { NET_ROWS = 14, N_OTHER = 100, N_ON, N_OFF, N_GET, N_SETTINGS };

/* The list stays in its order while it's open, so that nobody joins another
 * network than the one they were about to click. */
static struct {
	char names[NET_ROWS][SPOT_NAME];
	int n, x, y;
	enum net_wifi wifi;
	bool getting;
	char name[SPOT_NAME];
} net_list;

static void
net_chosen(unsigned id, int cmd)
{
	(void)id;
	if (cmd < net_list.n)
		net_choose(net_list.names[cmd]);
	else if (cmd == N_OTHER)
		wifi_other_open();
	else if (cmd == N_ON || cmd == N_OFF)
		net_do(cmd == N_ON ? NET_ON : NET_OFF);
	else if (cmd == N_GET)
		net_do(NET_FIRMWARE);
	else if (cmd == N_SETTINGS)
		set_network();
}

static bool
net_menu_open(void)
{
	return overlays[POPUP].open && popup.chosen == net_chosen;
}

static bool
net_list_add(void)
{
	bool any = false;
	int i, j;

	for (i = 0; i < net.nspots && net_list.n < NET_ROWS; i++) {
		for (j = 0; j < net_list.n; j++)
			if (strcmp(net_list.names[j], net.spots[i].name) == 0)
				break;
		if (j < net_list.n || net.spots[i].strange)
			continue;
		memcpy(net_list.names[net_list.n++], net.spots[i].name,
		    SPOT_NAME);
		any = true;
	}
	return any;
}

static void
net_menu_show(void)
{
	struct item items[NET_ROWS + 8] = { 0 };
	bool lit = net.wifi >= WIFI_STARTING;
	int n = 0, i;

	items[n].label = net_words();
	items[n++].off = true;
	n++;
	for (i = 0; i < net_list.n && lit; i++) {
		const struct net_spot *p = net_find(net_list.names[i]);

		items[n].label = net_list.names[i];
		items[n].cmd = i;
		items[n].bars = p != NULL ? p->bars : 1;
		items[n].locked = p != NULL && p->locked;
		items[n].off = p == NULL;
		items[n++].checked = net.wifi >= WIFI_ADDRESS &&
		    strcmp(net.name, net_list.names[i]) == 0;
	}
	if (net_list.n > 0 && lit)
		n++;
	if (lit)
		items[n++] = (struct item){ .label =
		    "Other Network\xe2\x80\xa6", .cmd = N_OTHER };
	if (net.wifi == WIFI_DRIVER)
		items[n++] = (struct item){ .label = "Get What the Card Needs",
		    .cmd = N_GET, .off = net.getting };
	if (net.wifi >= WIFI_OFF)
		items[n++] = (struct item){ .label = lit ? "Turn Wi-Fi Off" :
		    "Turn Wi-Fi On", .cmd = lit ? N_OFF : N_ON };
	items[n++] = (struct item){ .icon = ICON_NETWORK,
	    .label = "Network Settings", .cmd = N_SETTINGS };
	net_list.wifi = net.wifi;
	net_list.getting = net.getting;
	memcpy(net_list.name, net.name, SPOT_NAME);
	popup_open(items, n, net_chosen, 0);
}

static void
net_menu(void)
{
	net_do(NET_SCAN);
	net_list.n = 0;
	net_list.x = point_x;
	net_list.y = point_y;
	net_list_add();
	net_menu_show();
	bar_changed();
}

/* Something about the networks is different. */
static void
net_changed(void)
{
	int x = point_x, y = point_y, hover = popup.hover;
	bool moved = popup.moved;

	bar_changed();
	if (!net_menu_open() || (!net_list_add() && net_list.wifi == net.wifi &&
	    net_list.getting == net.getting && strcmp(net_list.name,
	    net.name) == 0))
		return;
	/* The same menu again, in the same place */
	damage(grown(overlays[POPUP].at, SHADOW));
	point_x = net_list.x;
	point_y = net_list.y;
	net_menu_show();
	motion_begin(&overlays[POPUP].motion, overlays[POPUP].at,
	    overlays[POPUP].at, 255, 255, 0);
	point_x = x;
	point_y = y;
	popup.moved = moved;
	popup.hover = popup_find(x, y);
	if (popup.hover < 0 && hover < popup.n)
		popup.hover = hover;
}

/* ---- Sound ---- */

enum { VOLUME_W = 300 };

static struct ui volume_ui;
static int64_t level_until;

/* Lay out the panel, and draw it or handle the mouse. Gives back its height. */
static int
volume_do(struct surface *s, const struct mouse *m)
{
	struct ui *u = &volume_ui;
	struct rect sign = { 12, 12, 34, 32 };
	int v = sound.volume, i, state;
	char say[16];
	bool more = false;

	ui_begin(u, s, m, 12, 12, VOLUME_W - 24);
	state = ui_touch(u, sign);
	if (state & UI_CLICK) {
		sound_mute(!sound.muted);
		settings_dirty(PAGE_SOUND);
	}
	if (s != NULL) {
		raised_draw(s, sign, bend(6), state & UI_HOT ? state : 0,
		    BUTTON_PLAIN);
		sign_sound(s, sign.x + 7, sign.y + 6, 20, sound.volume,
		    sound.muted, theme.mark);
		snprintf(say, sizeof(say), "%d", sound.volume);
		steel_text(s, VOLUME_W - 14 - text_width(say, 14, TEXT_BOLD),
		    33, say, 14, TEXT_BOLD, theme.ink);
	}
	u->width = VOLUME_W - 24 - 38;
	if (ui_slider(u, "", 0, 100, 1, NULL, &v)) {
		sound_volume(v);
		settings_dirty(PAGE_SOUND);
	}
	u->width = VOLUME_W - 24;
	u->y = 54;
	if (sound.ncards > 1) {
		if (s != NULL)
			groove_draw(s, 10, u->y, VOLUME_W - 20);
		u->y += 7;
		for (i = 0; i < sound.ncards; i++) {
			struct rect r = { 5, u->y, VOLUME_W - 10, 28 };
			bool on = sound.cards[i].unit == sound.unit;

			state = ui_touch(u, r);
			if ((state & UI_CLICK) && !on) {
				sound_pick(sound.cards[i].unit);
				settings_dirty(PAGE_SOUND);
			}
			u->y += r.h;
			if (s == NULL)
				continue;
			if (state & UI_HOT)
				accent_fill(s, r, false);
			if (on) {
				uint32_t ink = state & UI_HOT ? 0xffffffff :
				    theme.ink;

				line(s, r.x + 11, r.y + 14, r.x + 14.5f, r.y +
				    18, 2, ink);
				line(s, r.x + 14.5f, r.y + 18, r.x + 21, r.y +
				    9, 2, ink);
			}
			text_fit(s, r.x + 31, r.y + 19, r.w - 40,
			    sound.cards[i].name, 14, 0, state & UI_HOT ?
			    0xffffffff : theme.ink);
		}
		u->y += 6;
	}
	if (ui_button(u, (struct rect){ 12, u->y, VOLUME_W - 24, 28 },
	    "Sound Settings", BUTTON_PLAIN))
		more = true;
	i = u->y + 28 + 12;
	ui_end(u);
	if (more) {
		shell_close();
		set_sound();
	}
	return i;
}

static void
volume_paint(struct surface *s)
{
	panel(s);
	volume_do(s, NULL);
}

static void
volume_show(void)
{
	int h = volume_do(NULL, NULL);

	overlay_show(VOLUME, near_clock(VOLUME_W, h));
	bar_changed();
}

static void
volume_toggle(void)
{
	bool open = overlays[VOLUME].open;

	shell_close();
	volume_ui = (struct ui){ 0 };
	if (!open)
		volume_show();
}

/* True if the mouse is in there. */
static bool
volume_mouse(enum mouse_what what, int button)
{
	struct rect at = overlays[VOLUME].at;
	struct mouse m = { .what = what, .x = point_x - at.x, .y = point_y -
	    at.y, .button = button, .held = volume_ui.active != 0 };
	int hot = volume_ui.hot, active = volume_ui.active;
	struct sound was = sound;

	if (!overlays[VOLUME].open || (!rect_has(at, point_x, point_y) &&
	    active == 0 && hot == 0))
		return false;
	volume_do(NULL, &m);
	if (volume_ui.hot != hot || volume_ui.active != active ||
	    memcmp(&was, &sound, sizeof(was)) != 0) {
		overlay_dirty(VOLUME);
		bar_changed();
	}
	/* It's heard how loud it is now. */
	if (what == MOUSE_UP && active != 0 && was.volume != sound.volume)
		sound_try();
	return active != 0 || rect_has(at, point_x, point_y);
}

/* Shown for a moment when the volume is changed without the panel */
static void
level_paint(struct surface *s)
{
	struct rect track = { 56, 25, s->w - 56 - 60, 10 };
	char say[8];

	surface_clear(s, 0);
	pane(s, (struct rect){ 0, 0, s->w, s->h }, bend(8), theme.pane_top,
	    theme.pane_bottom, 0);
	sign_sound(s, 16, 16, 28, sound.volume, sound.muted, theme.pane_ink);
	round_fill(s, track, bend(5), bend(5), 0x60000000, 0x60000000);
	if (!sound.muted && sound.volume > 0) {
		track.w = track.w * sound.volume / 100;
		round_fill(s, track, bend(5), bend(5), theme.accent_top,
		    theme.accent_bottom);
	}
	snprintf(say, sizeof(say), "%d", sound.volume);
	text(s, s->w - 16 - text_width(say, 16, TEXT_BOLD), 36, sound.muted ?
	    "Off" : say, 16, TEXT_BOLD, theme.pane_ink);
}

static void
volume_step(int by)
{
	if (by == 0)
		sound_mute(!sound.muted);
	else
		sound_volume(sound.volume + by);
	bar_changed();
	settings_dirty(PAGE_SOUND);
	if (overlays[VOLUME].open) {
		overlay_dirty(VOLUME);
		return;
	}
	level_until = now_ms() + 1400;
	overlay_show(LEVEL, near_bar(300, 60));
}

void
volume_key(int which)
{
	if (sound.here)
		volume_step(which * 5);
}

/* ---- Going through the windows with Alt and Tab ---- */

static struct {
	unsigned ids[16];
	int n, at;
} switcher;

static void
switcher_paint(struct surface *s)
{
	int i;

	panel(s);
	for (i = 0; i < switcher.n; i++) {
		struct window *w = window_find(switcher.ids[i]);
		struct rect r = { 8, 8 + i * 38, s->w - 16, 38 };

		if (w == NULL)
			continue;
		if (i == switcher.at)
			accent_fill(s, r, false);
		window_icon(s, w, r.x + 7, r.y + 3, 32);
		text_fit(s, r.x + 46, r.y + 24, r.w - 56, w->title, 15, 0,
		    i == switcher.at ? 0xffffffff : w->minimized ? theme.soft :
		    theme.ink);
	}
}

void
switcher_step(bool back)
{
	struct window *list[MAXWINDOWS];
	struct rect m;
	int i, n;

	if (!overlays[SWITCHER].open) {
		n = last_used(list);
		if (n == 0)
			return;
		shell_close();
		switcher.n = n > 16 ? 16 : n;
		for (i = 0; i < switcher.n; i++)
			switcher.ids[i] = list[i]->id;
		/* The first one is in use already. */
		switcher.at = 0;
		n = 16 + switcher.n * 38;
		m = monitor_main();
		overlay_show(SWITCHER, (struct rect){ m.x + m.w / 2 - 190,
		    m.y + (m.h - n) / 2, 380, n });
	}
	switcher.at = (switcher.at + (back ? switcher.n - 1 : 1)) % switcher.n;
	overlay_dirty(SWITCHER);
}

void
switcher_done(void)
{
	struct window *w;

	if (!overlays[SWITCHER].open)
		return;
	overlay_hide(SWITCHER);
	w = window_find(switcher.ids[switcher.at]);
	if (w != NULL)
		window_show(w);
}

/* ---- Names and messages ---- */

static char tip_text[128], toast_text[256];
static int64_t toast_until;

static void
tip_paint(struct surface *s)
{
	surface_clear(s, 0);
	pane(s, (struct rect){ 0, 0, s->w, s->h }, bend(5), theme.pane_top,
	    theme.pane_bottom, 0);
	text_fit(s, 10, 19, s->w - 16, tip_text, 13, 0, theme.pane_ink);
}

static void
tip_show(void)
{
	struct rect b = bar_rect(), r = { 0, 0, 0, 28 };

	if (over.part == PART_PIN)
		snprintf(tip_text, sizeof(tip_text), "%s",
		    pinned[over.index]->name);
	else if (over.part == PART_TASK && over.index < nwindows)
		snprintf(tip_text, sizeof(tip_text), "%s",
		    tasks[over.index]->title);
	else if (over.part == PART_UPDATE)
		snprintf(tip_text, sizeof(tip_text), "An update is ready for "
		    "the next start");
	else if (over.part == PART_KEYS)
		snprintf(tip_text, sizeof(tip_text), "%s",
		    keys_layout(keys_which())->name);
	else if (over.part == PART_NET)
		snprintf(tip_text, sizeof(tip_text), "%s", net_words());
	else if (over.part == PART_SOUND && sound.muted)
		snprintf(tip_text, sizeof(tip_text), "The sound is off");
	else if (over.part == PART_SOUND)
		snprintf(tip_text, sizeof(tip_text), "Volume: %d",
		    sound.volume);
	else
		return;
	r.w = text_width(tip_text, 13, 0) + 20;
	r.w = r.w > 400 ? 400 : r.w;
	r.x = over.r.x + (over.r.w - r.w) / 2;
	r.x = r.x < 4 ? 4 : r.x + r.w > b.w - 4 ? b.w - 4 - r.w : r.x;
	r.x += b.x;
	r.y = settings.bar_top ? b.y + b.h + 6 : b.y - 34;
	overlay_show(TIP, r);
}

static void
toast_paint(struct surface *s)
{
	surface_clear(s, 0);
	pane(s, (struct rect){ 0, 0, s->w, s->h }, bend(8), theme.pane_top,
	    theme.pane_bottom, 0);
	icon_draw(s, ICON_INFO, 11, 8, 24);
	text_fit(s, 44, 25, s->w - 56, toast_text, 14, 0, theme.pane_ink);
}

void
toast(const char *fmt, ...)
{
	va_list ap;
	int w;

	va_start(ap, fmt);
	vsnprintf(toast_text, sizeof(toast_text), fmt, ap);
	va_end(ap);
	if (screen == NULL)
		return;
	w = text_width(toast_text, 14, 0) + 62;
	w = w > bar_rect().w - 40 ? bar_rect().w - 40 : w;
	overlay_show(TOAST, near_bar(w, 40));
	toast_until = now_ms() + 3500;
}

/* ---- What the window manager calls ---- */

bool
shell_needs_paint(void)
{
	int i;

	clock_update();
	for (i = 0; i < OVERLAYS; i++)
		if (overlays[i].motion.length > 0 || (overlays[i].open &&
		    overlays[i].dirty))
			return true;
	return bar_dirty;
}

void
shell_paint(void)
{
	int i;

	if (bar_dirty)
		bar_paint();
	for (i = 0; i < OVERLAYS; i++) {
		struct overlay *o = &overlays[i];

		if (!o->open || !o->dirty)
			continue;
		o->paint(o->pic);
		o->dirty = false;
		damage_changes(o->pic, (struct rect){ 0, 0, o->pic->w,
		    o->pic->h }, o->motion.at.x, o->motion.at.y);
	}
}

bool
shell_step(int64_t now)
{
	bool any = false;
	int i;

	for (i = 0; i < OVERLAYS; i++) {
		struct overlay *o = &overlays[i];

		if (o->motion.length == 0)
			continue;
		any = true;
		damage(grown(o->motion.at, SHADOW));
		motion_step(&o->motion, now);
		damage(grown(o->motion.at, SHADOW));
	}
	return any;
}

int
shell_timeout(int64_t now)
{
	int wait = 1000;

	if (settings.clock_seconds) {
		struct timespec ts;

		clock_gettime(CLOCK_REALTIME, &ts);
		wait = 1001 - (int)(ts.tv_nsec / 1000000);
	}
	net_watch(net_menu_open() || settings_shows(PAGE_NETWORK));
	if (!gate_shut() && update_step(now)) {
		static enum update was;

		if (update.state == UPDATE_READY && was != UPDATE_READY)
			toast("An update is ready for the next start");
		if ((update.state == UPDATE_READY) != (was == UPDATE_READY))
			bar_changed();
		was = update.state;
		settings_dirty(PAGE_UPDATES);
	}
	if (!gate_shut() && disks_step(now))
		files_disks();
	if ((disks_wait() || update_wait()) && wait > 200)
		wait = 200;
	if (output.look != NULL && output.look())
		settings_dirty(PAGE_SCREENS);
	if (screens_step(now))
		settings_dirty(PAGE_SCREENS);
	if (driver_step(now))
		settings_dirty(PAGE_LOOK);
	if (net_step(now)) {
		net_changed();
		settings_dirty(PAGE_NETWORK);
	}
	if (sound_step(now)) {
		bar_changed();
		if (overlays[VOLUME].open)
			volume_show();
		settings_dirty(PAGE_SOUND);
	}
	if ((net_menu_open() || settings_shows(PAGE_NETWORK)) && wait > 500)
		wait = 500;
	if (overlays[LEVEL].open) {
		if (now >= level_until)
			overlay_hide(LEVEL);
		else if (level_until - now < wait)
			wait = (int)(level_until - now);
	}
	if (overlays[TOAST].open) {
		if (now >= toast_until)
			overlay_hide(TOAST);
		else if (toast_until - now < wait)
			wait = (int)(toast_until - now);
	}
	if (tip_at != 0) {
		if (now >= tip_at) {
			tip_at = 0;
			tip_show();
		} else if (tip_at - now < wait)
			wait = (int)(tip_at - now);
	}
	return wait;
}

void
shell_draw(struct surface *s)
{
	struct rect b = bar_rect();
	int i;

	if (window_full_now() == NULL)
		blit_opaque(s, bar, (struct rect){ 0, 0, b.w, b.h }, b.x,
		    b.y);
	for (i = 0; i < OVERLAYS; i++) {
		struct overlay *o = &overlays[i];
		struct rect at = o->motion.at;

		if (!showing(o) || rect_empty(rect_and(grown(at, SHADOW),
		    s->clip)))
			continue;
		box_shadow(s, at, 14, o->motion.alpha);
		blit_alpha(s, o->pic, at.x, at.y, o->motion.alpha);
	}
}

bool
shell_open(void)
{
	return overlays[MENU].open || overlays[POPUP].open ||
	    overlays[CALENDAR].open || overlays[VOLUME].open;
}

void
shell_close(void)
{
	overlay_hide(MENU);
	overlay_hide(POPUP);
	overlay_hide(CALENDAR);
	overlay_hide(VOLUME);
	overlay_hide(TIP);
	tip_at = 0;
	bar_changed();
}

void
shell_forget(void)
{
	over = (struct slot){ 0 };
	overlay_hide(TIP);
	tip_at = 0;
}

static void
set_over(struct slot now)
{
	bool names = now.part == PART_PIN || now.part == PART_KEYS ||
	    now.part == PART_UPDATE ||
	    now.part == PART_NET ||
	    now.part == PART_SOUND || (now.part == PART_TASK &&
	    (!settings.bar_names || now.r.w < 60));

	if (now.part == over.part && now.index == over.index)
		return;
	over = now;
	bar_changed();
	tip_at = 0;
	if (names && !shell_open())
		/* Once one is there, the next ones come at once. */
		tip_at = now_ms() + (overlays[TIP].open ? 1 : 450);
	overlay_hide(TIP);
}

bool
shell_point(int x, int y)
{
	struct overlay *o;
	int i;

	point_x = x;
	point_y = y;
	if (overlays[POPUP].open) {
		int at = popup_find(x, y);

		if (abs(x - popup.x) + abs(y - popup.y) > 6)
			popup.moved = true;
		if (at != popup.hover) {
			popup.hover = at;
			overlay_dirty(POPUP);
		}
		if (rect_has(overlays[POPUP].at, x, y)) {
			set_over((struct slot){ 0 });
			return true;
		}
	}
	if (overlays[CALENDAR].open) {
		struct rect at = overlays[CALENDAR].at;
		int which = 0;

		for (i = 0; i < 2; i++)
			if (rect_has(calendar_arrow(i), x - at.x, y - at.y))
				which = i + 1;
		if (which != calendar.over) {
			calendar.over = which;
			overlay_dirty(CALENDAR);
		}
	}
	if (overlays[MENU].open)
		menu_point(x, y);
	if (volume_mouse(MOUSE_MOVE, 0)) {
		set_over((struct slot){ 0 });
		return true;
	}
	for (i = 0; i <= POPUP; i++) {
		o = &overlays[i];
		if (o->open && rect_has(o->at, x, y)) {
			set_over((struct slot){ 0 });
			return true;
		}
	}
	set_over(bar_find(x, y));
	/* While a menu is open, the windows don't light up. */
	return over.part != PART_NONE || shell_open();
}

bool
shell_press(int button)
{
	struct slot at;
	struct window *w;
	int i;

	for (i = POPUP; i >= 0; i--)
		if (overlays[i].open && rect_has(overlays[i].at, point_x,
		    point_y)) {
			if (i == POPUP)
				popup.moved = true;
			if (i == VOLUME)
				volume_mouse(MOUSE_DOWN, button);
			return true;	/* done when it's let go */
		}
	at = bar_find(point_x, point_y);
	if (at.part == PART_START && button == 1) {
		menu_toggle();
		return true;
	}
	if (at.part == PART_CLOCK && button == 1) {
		calendar_toggle();
		return true;
	}
	if (at.part == PART_SOUND && button == 1) {
		volume_toggle();
		return true;
	}
	if (at.part == PART_NET && button == 1 && net_menu_open()) {
		shell_close();
		return true;
	}
	if (shell_open())
		shell_close();
	overlay_hide(TIP);
	tip_at = 0;
	switch (at.part) {
	case PART_NONE:
		return false;
	case PART_START:
		desktop_menu();
		break;
	case PART_CLOCK:
		if (button == 3)
			clock_menu();
		break;
	case PART_UPDATE:
		settings_open(PAGE_UPDATES);
		break;
	case PART_KEYS:
		if (button == 3)
			settings_open(PAGE_INPUT);
		else
			keys_switch();
		break;
	case PART_NET:
		net_menu();
		break;
	case PART_SOUND:
		if (button == 2)
			volume_step(0);
		else
			set_sound();
		break;
	case PART_PIN:
		if (button == 3)
			pin_menu(pinned[at.index]);
		else
			program_run(pinned[at.index], NULL);
		break;
	case PART_TASK:
		w = tasks[at.index];
		if (button == 3)
			window_menu(w);
		else if (button == 2)
			window_close(w);
		else if (window_focused(w))
			window_minimize(w);
		else
			window_show(w);
		break;
	case PART_REST:
		if (button == 3)
			bar_menu();
		break;
	}
	return true;
}

bool
shell_release(int button)
{
	struct rect at;

	if (overlays[POPUP].open) {
		/* The click that opened it doesn't choose anything yet. */
		if (popup.moved && popup.hover >= 0)
			popup_choose(popup.hover);
		return true;
	}
	if (overlays[MENU].open && rect_has(overlays[MENU].at, point_x,
	    point_y)) {
		bool on_row = menu.hover >= 0 && rect_has(menu_row(menu.hover),
		    point_x - overlays[MENU].at.x, point_y -
		    overlays[MENU].at.y);

		if (menu.foot >= 0)
			menu_foot(menu.foot);
		else if (on_row && button == 3) {
			const struct program *p = menu.found[menu.hover];

			if (p < others || p >= others + OTHERS)
				pin_menu(p);
		} else if (on_row)
			menu_start(menu.found[menu.hover]);
		return true;
	}
	if (volume_mouse(MOUSE_UP, button))
		return true;
	at = overlays[CALENDAR].at;
	if (overlays[CALENDAR].open && rect_has(at, point_x, point_y)) {
		if (calendar.over != 0)
			calendar_move(calendar.over == 1 ? -1 : 1);
		return true;
	}
	return false;
}

bool
shell_wheel(float steps)
{
	if (overlays[CALENDAR].open && rect_has(overlays[CALENDAR].at,
	    point_x, point_y))
		calendar_move(steps > 0 ? -1 : 1);
	if (overlays[MENU].open && rect_has(overlays[MENU].at, point_x,
	    point_y)) {
		menu_scroll(menu.top + (steps > 0 ? -1 : 1));
		menu_point(point_x, point_y);
	}
	if (over.part == PART_SOUND || (overlays[VOLUME].open &&
	    rect_has(overlays[VOLUME].at, point_x, point_y)))
		volume_step(steps > 0 ? 5 : -5);
	return shell_open() || over.part != PART_NONE;
}

bool
shell_key(const struct key *k)
{
	if (overlays[POPUP].open)
		popup_key(k);
	else if (overlays[MENU].open)
		menu_key(k);
	else if (overlays[CALENDAR].open) {
		if (k->ch == K_LEFT || k->ch == K_RIGHT)
			calendar_move(k->ch == K_LEFT ? -1 : 1);
		else
			shell_close();
	} else if (overlays[VOLUME].open) {
		if (k->ch == K_LEFT || k->ch == K_DOWN)
			volume_step(-5);
		else if (k->ch == K_RIGHT || k->ch == K_UP)
			volume_step(5);
		else
			shell_close();
	} else if (overlays[SWITCHER].open) {
		if (k->ch == 27)
			overlay_hide(SWITCHER);
	} else
		return false;
	return true;
}
