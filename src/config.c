/* SPDX-License-Identifier: 0BSD */
/* The Settings window. Everything it changes can be seen at once. */
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "gate.h"
#include "keys.h"
#include "look.h"
#include "net.h"
#include "pick.h"
#include "place.h"
#include "screens.h"
#include "update.h"
#include "programs.h"
#include "session.h"
#include "shell.h"
#include "sound.h"
#include "status.h"
#include "wall.h"

enum { SIDE = 172, WIDE = SIDE + 536, LEAST = 418, THUMB_W = 158,
	THUMB_H = 99, PAGES = 12 };

static const struct {
	const char *name;
	enum icon icon;
} pages[PAGES] = {
	{ "Background", ICON_PICTURE }, { "Look", ICON_BRUSH },
	{ "Windows", ICON_COPY }, { "Bar", ICON_COMPUTER },
	{ "Sound", ICON_SOUND }, { "Network", ICON_NETWORK },
	{ "Mouse and Keys", ICON_SETTINGS }, { "Screens", ICON_SCREENS },
	{ "Date and Time", ICON_CLOCK },
 { "Terminal", ICON_TERMINAL },
	{ "Updates", ICON_UPDATE },
	{ "Accounts", ICON_HOME },
};

/* Accounts are only there for someone who has logged in. */
static int
npages(void)
{
	return session_here() ? PAGES : PAGES - 1;
}

struct config {
	int page, tall;
	struct ui ui;
	struct scroll scroll;
	struct surface *thumbs[WALL_COUNT];
	struct settings drawn;		/* what the thumbnails look like */
	struct field try;
};

static unsigned config_id;

static struct rect
page_track(struct window *w)
{
	return (struct rect){ w->w - 11, 1, 10, w->h - 2 };
}

/* ---- The pages ---- */

static void
thumbs_update(struct config *c)
{
	bool color = c->drawn.accent != settings.accent;
	bool plain = c->drawn.wall_color != settings.wall_color;
	bool other = strcmp(c->drawn.picture, settings.picture) != 0 ||
	    c->drawn.fit != settings.fit || plain;
	int i;

	for (i = 0; i < WALL_COUNT; i++) {
		struct settings with = settings;

		if (c->thumbs[i] != NULL && !((i == WALL_WAVES ||
		    i == WALL_SOFT) && color) && !(i == WALL_COLOR && plain) &&
		    !(i == WALL_PICTURE && other))
			continue;
		if (i == WALL_PICTURE && settings.picture[0] == '\0')
			continue;
		with.wallpaper = i;
		surface_free(c->thumbs[i]);
		if (i == WALL_PICTURE) {
			/* As it looks on the screen, but small. */
			struct surface *big = wall_draw(&with, output.w / 2,
			    output.h / 2);

			c->thumbs[i] = big != NULL ? surface_scaled(big,
			    THUMB_W, THUMB_H) : NULL;
			surface_free(big);
		} else
			c->thumbs[i] = wall_draw(&with, THUMB_W, THUMB_H);
	}
	c->drawn = settings;
}

static void
picked(unsigned id, const char *path)
{
	(void)id;
	if (path == NULL)
		return;
	snprintf(settings.picture, sizeof(settings.picture), "%s", path);
	settings.wallpaper = WALL_PICTURE;
	desk_settings();
}

static void
choose_picture(void)
{
	char folder[PATH_MAX], *slash;

	snprintf(folder, sizeof(folder), "%s", settings.picture);
	slash = strrchr(folder, '/');
	if (slash == NULL || slash == folder)
		pictures_folder(folder, sizeof(folder));
	else
		*slash = '\0';
	files_pick(folder, "Choose a Picture", &(struct pick){ .done =
	    picked });
}

static bool
page_background(struct ui *u, struct config *c)
{
	static const char *const fits[] = { "Fill", "Whole", "Center", "Tile" };
	bool changed = false;
	int i, top;

	ui_heading(u, "Background");
	if (u->s != NULL)
		thumbs_update(c);
	top = u->y + 6;
	for (i = 0; i < WALL_COUNT; i++) {
		struct rect r = { u->x + i % 3 * (THUMB_W + 14), top + i / 3 *
		    (THUMB_H + 36), THUMB_W, THUMB_H };
		int state = ui_touch(u, r);

		if (state & UI_CLICK) {
			if (i == WALL_PICTURE && (settings.picture[0] == '\0' ||
			    settings.wallpaper == WALL_PICTURE))
				choose_picture();
			else {
				settings.wallpaper = i;
				changed = true;
			}
		}
		if (u->s == NULL)
			continue;
		if (c->thumbs[i] != NULL)
			blit(u->s, c->thumbs[i], (struct rect){ 0, 0, THUMB_W,
			    THUMB_H }, r.x, r.y);
		else {
			const char *say = settings.picture[0] == '\0' ?
			    "Choose\xe2\x80\xa6" : "Can't be read";

			fill(u->s, r, theme.paper_other);
			icon_draw(u->s, ICON_PICTURE, r.x + THUMB_W / 2 - 24,
			    r.y + 13, 48);
			text(u->s, r.x + (THUMB_W - text_width(say, 13, 0)) /
			    2, r.y + 78, say, 13, 0, theme.soft);
		}
		if (settings.wallpaper == i)
			round_line(u->s, (struct rect){ r.x - 3, r.y - 3,
			    r.w + 6, r.h + 6 }, bend(4), bend(4), 3,
			    theme.accent);
		else
			sunken(u->s, r, 0, state & UI_HOT ? theme.accent :
			    theme.rim, theme.lip, 0x30);
		text(u->s, r.x + (THUMB_W - text_width(wall_names[i], 13,
		    0)) / 2, r.y + THUMB_H + 18, wall_names[i], 13, settings.
		    wallpaper == i ? TEXT_BOLD : 0, theme.ink);
	}
	u->y = top + (WALL_COUNT + 2) / 3 * (THUMB_H + 36) + 2;
	if (ui_button(u, (struct rect){ u->x, u->y, 190, 30 },
	    "Choose a Picture\xe2\x80\xa6", BUTTON_PLAIN))
		choose_picture();
	if (u->s != NULL && settings.picture[0] != '\0')
		text_fit(u->s, u->x + 204, u->y + 20, u->width - 204,
		    base_name(settings.picture), 14, 0, theme.soft);
	u->y += 40;
	if (settings.wallpaper <= WALL_SUNRISE)
		changed |= ui_switch(u, "Moving background", &settings.live);
	if (settings.wallpaper == WALL_PICTURE)
		changed |= ui_choice(u, "How it fits", fits, 4, &settings.fit);
	if (settings.wallpaper == WALL_COLOR ||
	    (settings.wallpaper == WALL_PICTURE && settings.fit != FIT_FILL &&
	    settings.fit != FIT_TILE)) {
		ui_label(u, "Color", 40);
		for (i = 0; i < WALL_COLORS; i++) {
			struct rect r = { u->x + u->width - (WALL_COLORS - i) *
			    32, u->y + 6, 28, 28 };
			int state = ui_touch(u, r);

			if (state & UI_CLICK) {
				settings.wall_color = i;
				changed = true;
			}
			if (u->s == NULL)
				continue;
			round_fill(u->s, r, bend(6), bend(6), wall_colors[i],
			    wall_colors[i]);
			round_line(u->s, r, bend(6), bend(6),
			    settings.wall_color == i ? 3 : 1,
			    settings.wall_color == i ? theme.accent :
			    theme.line);
		}
		u->y += 40;
	}
	return changed;
}

static void
note(struct ui *u, const char *text)
{
	u->y += text_lines(u->s, u->x, u->y + 2, u->width, text, 14,
	    theme.soft) + 10;
}

/* Nothing here if there's no card that could have a driver */
static void
page_driver(struct ui *u)
{
	char say[256];

	driver_watch();
	if (driver.state == DRIVER_NONE)
		return;
	ui_heading(u, "Graphics card");
	note(u, driver.name);
	if (driver.getting)
		note(u, "Getting its driver. That can take some minutes.");
	else if (driver.state == DRIVER_RESTART)
		note(u, "Its driver is installed, and works after a restart.");
	else if (driver.state == DRIVER_WORKS) {
		snprintf(say, sizeof(say), "Its driver works%s", card_name() !=
		    NULL ? ", and the card draws the desktop." : ".");
		note(u, say);
	} else {
		note(u, driver.got < 0 ? "The driver couldn't be installed. Is "
		    "there a connection to the internet?" : driver.state ==
		    DRIVER_FAILED ? "There's a driver, but the card doesn't "
		    "work with it." : "The processor does all the drawing now. "
		    "With a driver, everything is faster. Drivers are an "
		    "add-on, and aren't part of bryairBSD.");
		if (ui_button(u, (struct rect){ u->x, u->y, 190, 30 },
		    driver.state == DRIVER_FAILED ? "Get It Again" :
		    "Get the Driver", BUTTON_PLAIN)) {
			driver_get();
			settings_dirty(PAGE_LOOK);
		}
		u->y += 40;
	}
}

static bool
page_look(struct ui *u)
{
	static const char *const modes[] = { "Light", "Dark" };
	static const char *const shapes[] = { "Square", "Round", "Rounder" };
	static const char *const speeds[] = { "Off", "Fast", "Normal", "Slow" };
	bool changed = false;
	int i;

	ui_heading(u, "Look");
	changed |= ui_choice(u, "Colors", modes, 2, &settings.dark);
	ui_label(u, "Highlight color", 44);
	for (i = 0; i < ACCENTS; i++) {
		struct rect r = { u->x + u->width - (ACCENTS - i) * 38,
		    u->y + 6, 34, 34 };
		int state = ui_touch(u, r);

		if (state & UI_CLICK) {
			settings.accent = i;
			changed = true;
		}
		if (u->s == NULL)
			continue;
		if (settings.accent == i)
			round_line(u->s, r, bend(17), bend(17), 2, theme.ink);
		glass_draw(u->s, r.x + 17, r.y + 17, state & UI_HOT ? 13.5f :
		    12, mix(accents[i], 0xff000000, 30, 100), mix(accents[i],
		    0xffffffff, 35, 100));
	}
	u->y += 48;
	changed |= ui_choice(u, "Corners", shapes, 3, &settings.shape);
	changed |= ui_switch(u, "Shadows", &settings.shadows);
	changed |= ui_choice(u, "Animations", speeds, 4, &settings.motion);
	/* It isn't there if there's no graphics card that can be used. */
	if (!settings.gpu || card_name() != NULL)
		changed |= ui_switch(u, settings.gpu || card_name() == NULL ?
		    "Use the graphics card" :
		    "Use the graphics card (off after a restart)",
		    &settings.gpu);
	page_driver(u);
	return changed;
}

static bool
page_windows(struct ui *u)
{
	static const char *const sides[] = { "Right", "Left" };
	static const char *const how[][2] = {
		{ "Drag to the top", "All of the screen" },
		{ "Drag to a side", "Half of the screen" },
		{ "Drag to a corner", "A quarter of the screen" },
		{ "Double-click the title", "Maximize, or back again" },
		{ "Right-click the title", "More choices" },
		{ "Super and drag", "Move it by any part of it" },
		{ "Alt+Tab", "Go to another window" },
		{ "Super+D", "Show the desktop" },
		{ "Super+Q", "Close" },
	};
	bool changed;
	size_t i;

	ui_heading(u, "Windows");
	changed = ui_choice(u, "Buttons in the title", sides, 2,
	    &settings.buttons_left);
	changed |= ui_switch(u, "Open USB sticks when they're plugged in",
	    &settings.disks_open);
	ui_heading(u, "Good to Know");
	for (i = 0; i < sizeof(how) / sizeof(*how); i++) {
		if (u->s != NULL) {
			text(u->s, u->x, u->y + 19, how[i][0], 14, TEXT_BOLD,
			    theme.ink);
			text(u->s, u->x + 210, u->y + 19, how[i][1], 14, 0,
			    theme.soft);
		}
		u->y += 28;
	}
	return changed;
}

static bool
page_bar(struct ui *u)
{
	static const char *const places[] = { "Bottom", "Top" };
	static const char *const sizes[] = { "Small", "Normal", "Large" };
	static const char *const looks[] = { "Steel", "Glass", "Plain" };
	static const char *const sides[] = { "Left", "Middle" };
	const struct program *apps[32];
	bool changed = false;
	int i, n;

	ui_heading(u, "Bar");
	changed |= ui_choice(u, "Place", places, 2, &settings.bar_top);
	changed |= ui_choice(u, "Size", sizes, 3, &settings.bar_size);
	changed |= ui_choice(u, "Look", looks, 3, &settings.bar_look);
	changed |= ui_choice(u, "Windows", sides, 2, &settings.bar_center);
	changed |= ui_switch(u, "Names of the windows", &settings.bar_names);
	ui_heading(u, "Kept in the Bar");
	for (i = 0; i < nprograms; i++) {
		int on = settings.pins >> i & 1;

		if (ui_switch(u, programs[i].name, &on)) {
			settings.pins ^= 1 << i;
			changed = true;
		}
	}
	n = programs_installed(apps, 32);
	for (i = 0; i < n; i++) {
		int on = program_pinned(apps[i]);

		if (ui_switch(u, apps[i]->name, &on)) {
			program_pin(apps[i]);
			changed = true;
		}
	}
	return changed;
}

/* A line of text that's about something and nothing to click */
/* Something to choose from a list: a tick if it's the one, and its name */
static int
choice_row(struct ui *u, const char *name, bool on, struct rect *r)
{
	int state;

	*r = (struct rect){ u->x, u->y, u->width, 30 };
	state = ui_touch(u, *r);
	u->y += 30;
	if (u->s == NULL)
		return state;
	fill(u->s, *r, theme.paper);
	if (on)
		accent_fill(u->s, *r, false);
	else if (state & UI_HOT)
		fill(u->s, *r, 0x30000000 | (theme.accent & 0xffffff));
	if (on) {
		line(u->s, r->x + 11, r->y + 15, r->x + 14.5f, r->y + 19, 2,
		    0xffffffff);
		line(u->s, r->x + 14.5f, r->y + 19, r->x + 21, r->y + 10, 2,
		    0xffffffff);
	}
	text_fit(u->s, r->x + 34, r->y + 20, r->w - 170, name, 14, on ?
	    TEXT_BOLD : 0, on ? 0xffffffff : theme.ink);
	return state;
}

static void
page_sound(struct ui *u)
{
	int v = sound.volume, on = !sound.muted, i, top, active = u->active;
	struct rect r;

	ui_heading(u, "Volume");
	if (!sound.here) {
		note(u, output.real ? "No sound card was found, or you may not "
		    "use it. Log out and in again if you've just plugged one "
		    "in." : "While the desktop is a window, the sound is set "
		    "outside of it.");
		return;
	}
	if (ui_slider(u, "Everything", 0, 100, 1, "", &v)) {
		sound_volume(v);
		bar_changed();
	}
	/* Let go of the slider: this is how loud that is. */
	if (u->m != NULL && u->m->what == MOUSE_UP && active != 0 && active ==
	    u->next)
		sound_try();
	if (ui_switch(u, "Sound", &on)) {
		sound_mute(!on);
		bar_changed();
	}
	ui_heading(u, "Where It Comes Out");
	top = u->y;
	for (i = 0; i < sound.ncards; i++)
		if (choice_row(u, sound.cards[i].name, sound.cards[i].unit ==
		    sound.unit, &r) & UI_CLICK)
			sound_pick(sound.cards[i].unit);
	if (u->s != NULL)
		well_draw(u->s, (struct rect){ u->x, top, u->width, u->y -
		    top });
	u->y += 10;
	if (ui_button(u, (struct rect){ u->x, u->y, 190, 30 },
	    "Play a Test Sound", BUTTON_PLAIN))
		sound_try();
	u->y += 40;
	if (!sound.records)
		return;
	ui_heading(u, "Microphone");
	v = sound.microphone;
	if (ui_slider(u, "How much it picks up", 0, 100, 1, "", &v))
		sound_microphone(v);
}

static void
page_network(struct ui *u)
{
	int on = net.wifi >= WIFI_STARTING, i, top, shown = 0, half =
	    (u->width - 10) / 2;
	bool lit = on;
	struct rect r;
	char say[128];

	ui_heading(u, "Wi-Fi");
	if (net.wifi == WIFI_NONE)
		note(u, output.real ? "No Wi-Fi card was found that bryairBSD "
		    "can use." : "While the desktop is a window, networks are "
		    "set outside of it.");
	else if (net.wifi == WIFI_DRIVER) {
		note(u, "There's a Wi-Fi card, but it needs firmware from its "
		    "maker, which can't come with bryairBSD. With a cable or "
		    "a phone that shares its connection by USB, it can be "
		    "installed now.");
		if (net.got != 0)
			note(u, net.got == 1 ? "It's installed. The card "
			    "works after a restart." : "It couldn't be "
			    "installed. Is there a connection to the internet?");
		if (net.getting)
			note(u, "Installing it. That can take some minutes.");
		else if (ui_button(u, (struct rect){ u->x, u->y, 190, 30 },
		    "Get It", BUTTON_PLAIN))
			net_do(NET_FIRMWARE);
		u->y += net.getting ? 0 : 40;
	} else if (ui_switch(u, "Wi-Fi", &on))
		net_do(on ? NET_ON : NET_OFF);
	if (lit) {
		snprintf(say, sizeof(say), "%s%s%s", net_words(),
		    net.address[0] != '\0' ? ", with the address " : "",
		    net.address);
		note(u, say);
		top = u->y;
		for (i = 0; i < net.nspots; i++) {
			const struct net_spot *p = &net.spots[i];
			bool here = net.wifi >= WIFI_JOINING &&
			    strcmp(net.name, p->name) == 0;
			char name[SPOT_NAME];
			uint32_t ink = here ? 0xffffffff : theme.ink;

			memcpy(name, p->name, sizeof(name));
			if (choice_row(u, name, here, &r) & UI_CLICK) {
				net_choose(name);
				break;
			}
			shown++;
			if (u->s == NULL)
				continue;
			sign_wifi(u->s, r.x + r.w - 32, r.y + 5, 20, p->bars,
			    ink);
			if (p->locked)
				sign_lock(u->s, r.x + r.w - 52, r.y + 7, 15,
				    ink);
			if (p->known && !here)
				text(u->s, r.x + r.w - 64 - text_width("Known",
				    13, 0), r.y + 20, "Known", 13, 0,
				    theme.soft);
		}
		if (shown > 0 && u->s != NULL)
			well_draw(u->s, (struct rect){ u->x, top, u->width,
			    u->y - top });
		else if (shown == 0)
			note(u, "Looking for networks\xe2\x80\xa6");
		u->y += 10;
		if (ui_button(u, (struct rect){ u->x, u->y, half, 30 },
		    "Other Network\xe2\x80\xa6", BUTTON_PLAIN))
			wifi_other_open();
		if (net.wifi >= WIFI_JOINING && ui_button(u, (struct rect){
		    u->x + half + 10, u->y, half, 30 }, "Forget This Network",
		    BUTTON_PLAIN))
			net_forget(net.name);
		u->y += 40;
	}
	ui_heading(u, "Cable");
	if (net.nwires == 0)
		note(u, "There is nowhere to plug one in.");
	for (i = 0; i < net.nwires; i++) {
		const struct net_wire *w = &net.wires[i];

		if (u->s != NULL) {
			sign_cable(u->s, u->x, u->y + 5, 20, w->plugged ?
			    theme.ink : theme.soft);
			steel_text(u->s, u->x + 30, u->y + 20, w->name, 14,
			    TEXT_BOLD, theme.ink);
			snprintf(say, sizeof(say), "%s", !w->plugged ?
			    "Not plugged in" : w->address[0] == '\0' ?
			    "Plugged in, but without an address yet" :
			    w->address);
			steel_text(u->s, u->x + 120, u->y + 20, say, 14, 0,
			    w->plugged ? theme.ink : theme.soft);
		}
		u->y += 30;
	}
}

static void
keyboard_chosen(int i)
{
	snprintf(settings.keyboard, sizeof(settings.keyboard), "%s",
	    layouts[i].id);
	if (strcmp(settings.keyboard2, settings.keyboard) == 0)
		settings.keyboard2[0] = '\0';
	desk_settings();
}

static void
keyboard2_chosen(int i)
{
	snprintf(settings.keyboard2, sizeof(settings.keyboard2), "%s",
	    layouts[i].id);
	desk_settings();
}

/* What's set, and a button to change it */
static bool
setting_row(struct ui *u, const char *name, const char *is, const char *button)
{
	bool pressed;

	if (u->s != NULL) {
		steel_text(u->s, u->x, u->y + 20, name, 14, 0, theme.ink);
		text_fit(u->s, u->x + 150, u->y + 20, u->width - 150 - 120, is,
		    14, TEXT_BOLD, theme.ink);
	}
	pressed = button != NULL && ui_button(u, (struct rect){ u->x +
	    u->width - 110, u->y + 1,
	    110, 28 }, button, BUTTON_PLAIN);
	u->y += 36;
	return pressed;
}

/* The keyboards, and the one of the login screen */
static bool
page_keyboards(struct ui *u)
{
	const struct layout *one = keys_layout(0), *two = keys_layout(1);
	bool changed = false;

	if (setting_row(u, "Keyboard", one->name, "Change"))
		pick_open("Keyboard", keyboard_row, nlayouts, (int)(one -
		    layouts), "Search", keyboard_chosen);
	if (setting_row(u, "Another one", two != NULL ? two->name : "None",
	    settings.keyboard2[0] != '\0' ? "Remove" : two != NULL ?
	    "Change" : "Add")) {
		if (settings.keyboard2[0] != '\0') {
			settings.keyboard2[0] = '\0';
			changed = true;
		} else
			pick_open("Another Keyboard", keyboard_row, nlayouts,
			    two != NULL ? (int)(two - layouts) : -1, "Search",
			    keyboard2_chosen);
	}
	if (two != NULL)
		note(u, "Super and Space together change between them, and so "
		    "does a click on the sign in the bar.");
	if (place.manages && strcmp(place.keyboard, one->id) != 0) {
		note(u, "The login screen has another keyboard.");
		if (ui_button(u, (struct rect){ u->x, u->y, 250, 30 },
		    "Use This One There, Too", BUTTON_PLAIN) &&
		    !place_set(PLACE_KEYBOARD, one->id))
			toast("That can't be changed right now");
		u->y += 40;
	}
	return changed;
}

/* ---- Updates ---- */

static void
update_ask(const char *word)
{
	if (!update_do(word))
		toast("That isn't possible right now");
}

static void
update_back(void)
{
	update_ask("undo");
}

static void
update_restart(void)
{
	session_power(true);
}

static void
restart_now(void)
{
	desk_leave(update_restart);
}

static const char *
date_say(int64_t when)
{
	static char say[60];
	char month[32];
	time_t t = (time_t)when;
	struct tm *tm = localtime(&t);

	if (tm == NULL || strftime(month, sizeof(month), "%B", tm) == 0)
		return "?";
	snprintf(say, sizeof(say), "%s %d, %d", month, tm->tm_mday,
	    tm->tm_year + 1900);
	return say;
}

static void
page_updates(struct ui *u)
{
	const struct update_state *s = &update;
	struct rect at, bar;
	bool may = place_known() && place.manages, busy;
	int automatic = s->automatic;
	char say[240];

	ui_heading(u, "This Version");
	if (s->state == UPDATE_NONE) {
		note(u, "Here, the system around the desktop has updates of its "
		    "own.");
		return;
	}
	if (s->here > 0) {
		snprintf(say, sizeof(say), "bryairBSD from %s",
		    date_say(s->here));
		if (u->s != NULL)
			text_fit(u->s, u->x, u->y + 14, u->width, say, 14,
			    TEXT_BOLD, theme.ink);
		u->y += 26;
	}
	busy = s->state == UPDATE_LOOKING || s->state == UPDATE_GETTING;
	say[0] = '\0';
	switch (s->state) {
	case UPDATE_LOOKING:
		note(u, "Looking for a newer one...");
		break;
	case UPDATE_NEWEST:
		note(u, "It's the newest one.");
		break;
	case UPDATE_FOUND:
		snprintf(say, sizeof(say), "There's a newer one, from %s. About "
		    "%.0f MB of it is different.", date_say(s->there),
		    (double)s->size / 1e6 + 0.5);
		note(u, say);
		break;
	case UPDATE_GETTING:
		if (s->size == 0) {
			note(u, "Comparing the newer one with what's here...");
			break;
		}
		snprintf(say, sizeof(say), "Getting the one from %s. Just go on "
		    "with what you do.", date_say(s->there));
		note(u, say);
		bar = (struct rect){ u->x, u->y + 2, u->width, 14 };
		if (u->s != NULL) {
			fill(u->s, bar, theme.line);
			fill(u->s, (struct rect){ bar.x + 1, bar.y + 1,
			    bar.w - 2, bar.h - 2 }, theme.field);
			bar.w = s->size > 0 && s->done <= s->size ? (int)(
			    (int64_t)(bar.w - 2) * s->done / s->size) : 0;
			fill(u->s, (struct rect){ bar.x + 1, bar.y + 1, bar.w,
			    bar.h - 2 }, theme.accent);
		}
		u->y += 28;
		break;
	case UPDATE_READY:
		note(u, "An update is ready. The next start puts it in its "
		    "place, which takes some seconds.");
		break;
	case UPDATE_BACK:
		note(u, "The next start goes back to the version before.");
		break;
	case UPDATE_FAILED:
		note(u, s->why);
		break;
	default:
		break;
	}
	if (s->undone)
		note(u, "The last update was undone, and this version is "
		    "back.");
	if (!may) {
		note(u, "Only those who manage this computer can change this.");
		return;
	}
	at = (struct rect){ u->x, u->y, 170, 30 };
	if (s->state == UPDATE_READY || s->state == UPDATE_BACK) {
		if (ui_button(u, at, "Restart Now", BUTTON_MAIN))
			restart_now();
		u->y += 42;
	} else if (!busy) {
		if (ui_button(u, at, s->state == UPDATE_FOUND ? "Get It" :
		    "Look for Updates", s->state == UPDATE_FOUND ?
		    BUTTON_MAIN : BUTTON_PLAIN))
			update_ask(s->state == UPDATE_FOUND ? "get" : "check");
		u->y += 42;
	}
	ui_heading(u, "How");
	if (ui_switch(u, "Get updates without being asked", &automatic))
		update_ask(automatic != 0 ? "yes" : "no");
	note(u, "They get ready while you work, and only a restart puts them "
	    "in place. Your own files and settings stay as they are.");
	if (s->before && !busy && s->state != UPDATE_BACK && s->state !=
	    UPDATE_READY) {
		if (ui_button(u, (struct rect){ u->x, u->y, 250, 30 },
		    "Go Back to the Version Before", BUTTON_PLAIN))
			ask_open("Go back to the version before this one?",
			    "Go Back", update_back);
		u->y += 42;
	}
}

/* ---- Screens ---- */

static int screen_at;			/* the one that's chosen */

static const char *
mode_text(const struct screen_mode *m)
{
	static char text[40];

	if (m->hz > 0)
		snprintf(text, sizeof(text), "%d x %d, %d Hz", m->w, m->h,
		    m->hz);
	else
		snprintf(text, sizeof(text), "%d x %d", m->w, m->h);
	return text;
}

static const char *
mode_row(int i, const char **more)
{
	*more = i == screens[screen_at].usual ? "usual" : "";
	return mode_text(&screens[screen_at].modes[i]);
}

static void
mode_chosen(int i)
{
	if (screen_at >= nscreens || i >= screens[screen_at].nmodes)
		return;
	screens[screen_at].mode = i;
	screens_try();
	settings_open(PAGE_SCREENS);
}

static struct screen_mode sizes[64];

static const char *
size_row(int i, const char **more)
{
	*more = sizes[i].w == output.w && sizes[i].h == output.h ? "now" : "";
	return mode_text(&sizes[i]);
}

static void
size_chosen(int i)
{
	char size[16];

	snprintf(size, sizeof(size), "%ux%u", (unsigned)sizes[i].w % 100000,
	    (unsigned)sizes[i].h % 100000);
	if (!place_set(PLACE_SCREEN, size))
		toast("That can't be changed right now");
	settings_dirty(PAGE_SCREENS);
}

/* There's one screen, and nothing that it's driven with. */
static void
screens_plain(struct ui *u)
{
	struct screen_mode now = { output.w, output.h, 0 };
	char say[80];
	int n = boot_sizes(sizes, 64), i;

	if (setting_row(u, "Size", mode_text(&now), n > 1 && place.manages ?
	    "Change" : NULL)) {
		for (i = 0; i < n && (sizes[i].w != now.w || sizes[i].h !=
		    now.h); i++)
			;
		pick_open("Size of the Screen", size_row, n, i < n ? i : -1,
		    "Search", size_chosen);
	}
	snprintf(say, sizeof(say), "%dx%d", output.w, output.h);
	if (place.screen[0] != '\0' && strcmp(place.screen, say) != 0) {
		snprintf(say, sizeof(say), "It will be %s after a restart.",
		    place.screen);
		note(u, say);
	}
	if (!output.real && n == 0)
		note(u, "While the desktop is a window, it's as big as that.");
	else
		note(u, "Several screens, and sizes that change at once, need a "
		    "driver for the graphics card. Look has a button for it.");
}

static void
page_screens(struct ui *u)
{
	struct screen_info *s, swap;
	int i, w = 0, h = 0, on, main, by = 0, active = 0, map = 130;
	float zoom;
	char say[80];

	ui_heading(u, "Screens");
	if (output.arrange == NULL || nscreens == 0) {
		screens_plain(u);
		return;
	}
	if (screens_trying() > 0) {
		snprintf(say, sizeof(say), "Does it look right? If not, just "
		    "wait %d seconds.", screens_trying());
		note(u, say);
		if (ui_button(u, (struct rect){ u->x, u->y, 130, 30 },
		    "Keep It", BUTTON_MAIN))
			screens_good(true);
		else if (ui_button(u, (struct rect){ u->x + 140, u->y, 130,
		    30 }, "Go Back", BUTTON_PLAIN))
			screens_good(false);
		u->y += 42;
	}
	screen_at = screen_at < nscreens ? screen_at : 0;
	/* As they stand on the table. Those that are off are there, too. */
	for (i = 0; i < nscreens; i++) {
		const struct screen_mode *m = &screens[i].modes[screens[i].
		    mode];

		w += m->w;
		h = m->h > h ? m->h : h;
		active += screens[i].on;
	}
	zoom = (float)(u->width - 20 - 6 * nscreens) / (float)w;
	zoom = zoom * (float)h > (float)(map - 16) ? (float)(map - 16) /
	    (float)h : zoom;
	if (u->s != NULL)
		pane_draw(u->s, (struct rect){ u->x, u->y, u->width, map });
	w = u->x + (u->width - (int)((float)w * zoom) - 6 * (nscreens - 1)) / 2;
	for (i = 0; i < nscreens; i++) {
		const struct screen_mode *m = &screens[i].modes[screens[i].
		    mode];
		struct rect r = { w, u->y + 8, (int)((float)m->w * zoom),
		    (int)((float)m->h * zoom) };

		w += r.w + 6;
		if (u->s != NULL) {
			fill(u->s, r, i == screen_at ? 0xffffffff :
			    0xff7d8894);
			fill(u->s, (struct rect){ r.x + 2, r.y + 2, r.w - 4,
			    r.h - 4 }, !screens[i].on ? 0xff2a3038 : i ==
			    screen_at ? theme.accent | 0xff000000 :
			    0xff3a5068);
			if (screens[i].main)
				fill(u->s, (struct rect){ r.x + 2, r.y + r.h -
				    8, r.w - 4, 6 }, 0xffd8dee4);
			snprintf(say, sizeof(say), "%s", screens[i].on ?
			    screens[i].name : "Off");
			text_fit(u->s, r.x + 8, r.y + 20, r.w - 14, say, 13,
			    TEXT_BOLD, 0xffffffff);
		}
		if (ui_touch(u, r) & UI_CLICK)
			screen_at = i;
	}
	u->y += map + 10;
	s = &screens[screen_at];
	on = s->on;
	main = s->main;
	if (setting_row(u, "Size", mode_text(&s->modes[s->mode]), "Change"))
		pick_open("Size of the Screen", mode_row, s->nmodes, s->mode,
		    "Search", mode_chosen);
	if (nscreens < 2) {
		note(u, "When another screen is plugged in, it's used at once, "
		    "and this is where to set it up.");
		return;
	}
	setting_row(u, "Plugged in at", s->key, NULL);
	if (ui_switch(u, "Use this screen", &on)) {
		if (on == 0 && active < 2)
			toast("This is the only one that's in use");
		else {
			s->on = on != 0;
			screens_try();
			return;
		}
	}
	if (s->on && ui_switch(u, "The bar is on this one", &main) &&
	    main != 0) {
		for (i = 0; i < nscreens; i++)
			screens[i].main = i == screen_at;
		screens_try();
		return;
	}
	if (ui_button(u, (struct rect){ u->x, u->y + 4, 150, 30 },
	    "Move to the Left", BUTTON_PLAIN))
		by = -1;
	if (ui_button(u, (struct rect){ u->x + 160, u->y + 4, 150, 30 },
	    "Move to the Right", BUTTON_PLAIN))
		by = 1;
	u->y += 42;
	if (by != 0 && screen_at + by >= 0 && screen_at + by < nscreens) {
		swap = screens[screen_at];
		screens[screen_at] = screens[screen_at + by];
		screens[screen_at += by] = swap;
		screens_try();
	}
}

static void
zone_chosen(int i)
{
	if (!place_set(PLACE_ZONE, zone_at(i)->id))
		toast("The time zone can't be changed right now");
	bar_changed();
	settings_dirty(PAGE_TIME);
}

static bool
page_time(struct ui *u)
{
	static const char *const hours[] = { "12 hours", "24 hours" };
	int i = zone_find(place.zone), local = place.local;
	time_t now = time(NULL);
	struct tm *tm = localtime(&now);
	char say[200];
	bool changed = false;

	ui_heading(u, "Time Zone");
	if (tm != NULL && strftime(say, sizeof(say), settings.clock_24 ?
	    "It's %H:%M on %A, %B %d, %Y." : "It's %I:%M %p on %A, %B %d, %Y.",
	    tm) > 0)
		note(u, say);
	if (!place_known())
		note(u, "While the desktop is a window, the time is set "
		    "outside of it.");
	else {
		snprintf(say, sizeof(say), "%s%s%s", i < 0 ? place.zone :
		    zone_at(i)->name, i > 0 ? ", " : "", i > 0 ?
		    zone_at(i)->more : "");
		if (u->s != NULL)
			text_fit(u->s, u->x, u->y + 20, u->width - 120, say,
			    14, TEXT_BOLD, theme.ink);
		if (place.manages && ui_button(u, (struct rect){ u->x +
		    u->width - 110, u->y + 1, 110, 28 }, "Change",
		    BUTTON_PLAIN))
			pick_open("Time Zone", zone_row, zones_count(), i,
			    "Search for a city or a country", zone_chosen);
		u->y += 38;
		if (!place.manages)
			note(u, "Only those who manage this computer can "
			    "change it.");
		else {
			if (ui_switch(u, "Windows is on this computer, too",
			    &local) && !place_set(PLACE_CLOCK, local ?
			    "local" : "utc"))
				toast("That can't be changed right now");
			note(u, "Windows sets the computer's own clock to the "
			    "local time. This makes both agree on it.");
		}
	}
	ui_heading(u, "Clock in the Bar");
	changed |= ui_choice(u, "Time", hours, 2, &settings.clock_24);
	changed |= ui_switch(u, "Seconds", &settings.clock_seconds);
	changed |= ui_switch(u, "Date", &settings.clock_date);
	return changed;
}

static bool
page_input(struct ui *u, struct config *c)
{
	static const char *const hands[] = { "Right", "Left" };
	bool changed = false;

	ui_heading(u, "Mouse");
	if (output.real)
		changed |= ui_slider(u, "Pointer speed", 1, 9, 1, NULL,
		    &settings.mouse_speed);
	changed |= ui_slider(u, "Scrolling speed", 1, 9, 1, NULL,
	    &settings.scroll_speed);
	changed |= ui_switch(u, "Scroll the other way round",
	    &settings.natural);
	changed |= ui_choice(u, "Hand", hands, 2, &settings.left_handed);
	ui_heading(u, "Keyboard");
	changed |= page_keyboards(u);
	changed |= ui_slider(u, "A held key repeats after", 150, 1000, 50,
	    " ms", &settings.repeat_delay);
	changed |= ui_slider(u, "Repeats each second", 5, 60, 5, NULL,
	    &settings.repeat_rate);
	if (u->s != NULL)
		field_draw(u->s, (struct rect){ u->x, u->y + 6, u->width, 32 },
		    &c->try, "Hold a key to try it here", true);
	u->y += 46;
	return changed;
}

static bool
page_terminal(struct ui *u)
{
	static const char *const colors[] = { "Night", "Paper", "Green",
	    "Warm", "Contrast" };
	static const char *const cursors[] = { "Block", "Bar", "Line" };
	bool changed = false;

	ui_heading(u, "Terminal");
	changed |= ui_slider(u, "Size of the letters", 10, 28, 1, NULL,
	    &settings.term_size);
	changed |= ui_choice(u, "Colors", colors, 5, &settings.term_colors);
	changed |= ui_choice(u, "Cursor", cursors, 3, &settings.term_cursor);
	return changed;
}

static void
page_accounts(struct ui *u)
{
	const struct account *who = session_who();
	char line[200];
	int half = (u->width - 10) / 2;

	ui_heading(u, "You");
	snprintf(line, sizeof(line), "%s, with the user name %s", who->full,
	    who->name);
	ui_label(u, line, 34);
	u->y += 38;
	if (ui_button(u, (struct rect){ u->x, u->y, half, 30 },
	    "Change Password", BUTTON_PLAIN))
		password_open();
	if (ui_button(u, (struct rect){ u->x + half + 10, u->y, half, 30 },
	    "Lock the Screen", BUTTON_PLAIN))
		desk_lock();
	u->y += 40;
	ui_heading(u, "Others");
	if (u->s != NULL)
		steel_text(u->s, u->x, u->y + 21, "Everyone has files, settings "
		    "and a password of their own.", 14, 0, theme.ink);
	u->y += 38;
	if (ui_button(u, (struct rect){ u->x, u->y, half, 30 },
	    "Add a Person", BUTTON_PLAIN))
		person_open();
	u->y += 34;
}

/* Lay out the page, and draw it or handle the mouse. */
static void
page_do(struct window *w, struct surface *s, const struct mouse *m)
{
	struct config *c = w->data;
	struct ui *u = &c->ui;
	int off = (int)c->scroll.at;
	bool changed = false;

	u->w = w;
	ui_begin(u, s, m, SIDE + 12, 4 - off, w->w - SIDE - 12 - 14);
	switch (c->page) {
	case PAGE_BACKGROUND:
		changed = page_background(u, c);
		break;
	case PAGE_LOOK:
		changed = page_look(u);
		break;
	case PAGE_WINDOWS:
		changed = page_windows(u);
		break;
	case PAGE_BAR:
		changed = page_bar(u);
		break;
	case PAGE_SOUND:
		page_sound(u);
		break;
	case PAGE_NETWORK:
		page_network(u);
		break;
	case PAGE_INPUT:
		changed = page_input(u, c);
		break;
	case PAGE_SCREENS:
		page_screens(u);
		break;
	case PAGE_TIME:
		changed = page_time(u);
		break;
	case PAGE_TERMINAL:
		changed = page_terminal(u);
		break;
	case PAGE_UPDATES:
		page_updates(u);
		break;
	case PAGE_ACCOUNTS:
		page_accounts(u);
		break;
	}
	c->tall = u->y + off + 8;
	ui_end(u);
	if (changed)
		desk_settings();
}

/* ---- The window ---- */

static struct rect
page_row(int i)
{
	return (struct rect){ 1, 1 + i * 30, SIDE - 7, 30 };
}

static void
config_paint(struct window *w, struct surface *s)
{
	struct config *c = w->data;
	struct rect all, list = { 0, 0, SIDE - 5, s->h - 36 };
	int i;

	plate_draw(s, (struct rect){ 0, 0, s->w, s->h });
	all = surface_clip(s, (struct rect){ SIDE, 0, s->w - SIDE, s->h });
	page_do(w, s, NULL);
	scroll_size(&c->scroll, c->tall, w->h);
	scroll_draw(s, &c->scroll, page_track(w));
	s->clip = all;
	fill(s, list, theme.paper);
	for (i = 0; i < npages(); i++) {
		struct rect r = page_row(i);
		bool on = i == c->page;

		if (on)
			accent_fill(s, r, false);
		else if (i % 2 == 1)
			fill(s, r, theme.paper_other);
		icon_draw(s, pages[i].icon, r.x + 7, r.y + 3, 24);
		text(s, r.x + 38, r.y + 20, pages[i].name, 14, 0, on ?
		    0xffffffff : theme.ink);
	}
	well_draw(s, list);
	button_draw(s, (struct rect){ 0, w->h - 30, SIDE - 5, 28 },
	    "Start Over", 0, BUTTON_PLAIN);
}

/* The window is as high as its page needs. */
static int
high_for(const struct config *c)
{
	return c->tall < LEAST ? LEAST : c->tall > 560 ? 560 : c->tall;
}

static void
config_fit(struct window *w)
{
	struct config *c = w->data;

	page_do(w, NULL, NULL);
	window_fit(w, w->w, high_for(c));
}

static void
config_page(struct window *w, int page)
{
	struct config *c = w->data;

	if (page < 0 || page >= npages() || page == c->page)
		return;
	c->page = page;
	c->scroll = (struct scroll){ 0 };
	c->ui.hot = c->ui.active = 0;
	window_dirty(w);
	config_fit(w);
}

static void
start_over(void)
{
	settings_reset();
	desk_settings();
}

static void
config_mouse(struct window *w, const struct mouse *m)
{
	struct config *c = w->data;
	int i;

	if (m->what == MOUSE_WHEEL) {
		scroll_by(w, &c->scroll, -m->wheel * 80);
		return;
	}
	if (scroll_mouse(w, &c->scroll, page_track(w), m))
		return;
	if (m->x < SIDE && c->ui.active == 0) {
		if (m->what != MOUSE_DOWN || m->button != 1)
			return;
		for (i = 0; i < npages(); i++)
			if (rect_has(page_row(i), m->x, m->y))
				config_page(w, i);
		if (rect_has((struct rect){ 0, w->h - 30, SIDE - 5, 28 },
		    m->x, m->y))
			ask_open("Put all settings back to how they were at "
			    "first?", "Start Over", start_over);
		return;
	}
	page_do(w, NULL, m);
}

static void
config_key(struct window *w, const struct key *k)
{
	struct config *c = w->data;

	if (k->ch == 27)
		window_close(w);
	else if (k->ch == K_DOWN)
		config_page(w, c->page + 1);
	else if (k->ch == K_UP)
		config_page(w, c->page - 1);
	else if (c->page == PAGE_INPUT) {
		field_key(&c->try, k);
		window_dirty(w);
	} else if (k->ch == K_PAGEDOWN)
		scroll_by(w, &c->scroll, w->h * 0.8f);
	else if (k->ch == K_PAGEUP)
		scroll_by(w, &c->scroll, w->h * -0.8f);
}

static void
config_tick(struct window *w)
{
	scroll_step(w, &((struct config *)w->data)->scroll);
}

static void
config_closed(struct window *w)
{
	struct config *c = w->data;
	int i;

	for (i = 0; i < WALL_COUNT; i++)
		surface_free(c->thumbs[i]);
	free(c);
}

static const struct app config_app = {
	.icon = ICON_SETTINGS, .paint = config_paint, .key = config_key,
	.mouse = config_mouse, .tick = config_tick, .closed = config_closed,
};

bool
settings_shows(int page)
{
	struct window *w = window_find(config_id);

	return w != NULL && !w->dying && !w->minimized &&
	    ((struct config *)w->data)->page == page;
}

void
settings_dirty(int page)
{
	struct window *w = window_find(config_id);

	if (settings_shows(page)) {
		window_dirty(w);
		config_fit(w);
	}
}

/* There's only ever one of them. */
void
settings_open(int page)
{
	struct window *w = window_find(config_id);
	struct config *c;

	if (w != NULL) {
		config_page(w, page);
		window_show(w);
		return;
	}
	c = calloc(1, sizeof(*c));
	if (c == NULL)
		return;
	c->page = page < 0 ? 0 : page;
	page_do(&(struct window){ .data = c, .w = WIDE, .h = 560 }, NULL,
	    NULL);
	w = window_new(&config_app, c, "Settings", WIDE, high_for(c));
	if (w == NULL) {
		free(c);
		return;
	}
	w->min_w = WIDE;
	w->min_h = LEAST;
	config_id = w->id;
}
