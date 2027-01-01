/* SPDX-License-Identifier: 0BSD */
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "gate.h"
#include "install.h"
#include "keys.h"
#include "net.h"
#include "pick.h"
#include "place.h"
#include "session.h"
#include "shell.h"

/* ---- Forms: a few lines to fill in, and a button ---- */

enum { FIELDS = 5, FIELD_H = 30, FIELD_ROW = 52, SIDES = 28 };

struct form {
	const char *button, *cancel;		/* no cancel is NULL */
	int n, active;
	struct {
		const char *label;
		struct field f;
	} row[FIELDS];
	const char *check;			/* a switch, or NULL */
	int checked;
	struct ui ui;
	char wrong[160];
	int name, full;		/* the rows with these, or -1. The user name */
	bool own_name;		/* follows the other until it's changed */
};

enum { FORM_NOTHING, FORM_GO, FORM_CANCEL };

static void
form_add(struct form *f, const char *label, bool hidden)
{
	f->row[f->n].label = label;
	f->row[f->n++].f.hidden = hidden;
}

static const char *
form_text(const struct form *f, int row)
{
	return f->row[row].f.text;
}

static void
form_wrong(struct form *f, const char *why, int row)
{
	snprintf(f->wrong, sizeof(f->wrong), "%s", why);
	f->active = row;
	f->row[row].f.all = f->row[row].f.text[0] != '\0';
}

static void
form_forget(struct form *f)
{
	int i;

	for (i = 0; i < f->n; i++)
		if (f->row[i].f.hidden) {
			forget(f->row[i].f.text, sizeof(f->row[i].f.text));
			f->row[i].f.at = 0;
			f->row[i].f.all = false;
		}
}

/* Lay it out from x, y; draw it or handle the mouse; and give back what was
 * pressed. *end is how far down it goes. */
static int
form_do(struct form *f, struct surface *s, const struct mouse *m, int x, int y,
    int w, bool active, int *end)
{
	struct ui *u = &f->ui;
	int i, what = FORM_NOTHING, half = (w - 10) / 2;

	ui_begin(u, s, m, x, y, w);
	for (i = 0; i < f->n; i++) {
		struct rect r = { x, u->y + 20, w, FIELD_H };

		if (s != NULL) {
			steel_text(s, x, u->y + 14, f->row[i].label, 13, 0,
			    theme.soft);
			field_draw(s, r, &f->row[i].f, NULL, active && i ==
			    f->active);
		}
		if (m != NULL && m->what == MOUSE_DOWN && rect_has(r, m->x,
		    m->y)) {
			f->active = i;
			field_click(&f->row[i].f, r, m->x);
		}
		u->y += FIELD_ROW;
	}
	if (f->check != NULL) {
		ui_switch(u, f->check, &f->checked);
		u->y += 4;
	}
	if (f->wrong[0] != '\0')
		u->y += text_lines(s, x, u->y + 2, w, f->wrong, 14, theme.dark ?
		    0xffff8a80 : 0xffb3261e) + 4;
	u->y += 10;
	if (ui_button(u, (struct rect){ f->cancel != NULL ? x + w - half : x,
	    u->y, f->cancel != NULL ? half : w, 32 }, f->button, BUTTON_MAIN))
		what = FORM_GO;
	if (f->cancel != NULL && ui_button(u, (struct rect){ x, u->y, half,
	    32 }, f->cancel, BUTTON_PLAIN))
		what = FORM_CANCEL;
	*end = u->y + 32;
	ui_end(u);
	return what;
}

static int
form_key(struct form *f, const struct key *k)
{
	bool back = k->ch == K_UP || (k->ch == '\t' && (k->mods & MOD_SHIFT));
	bool on = k->ch == K_DOWN || k->ch == '\t' || (k->ch == '\r' &&
	    f->active < f->n - 1);
	struct field *full = f->full >= 0 ? &f->row[f->full].f : NULL;
	size_t i, n = 0;
	char name[NAME_SIZE];

	if (k->ch == 27)
		return FORM_CANCEL;
	if (back || on) {
		f->active = (f->active + (back ? f->n - 1 : 1)) % f->n;
		f->row[f->active].f.all = f->row[f->active].f.text[0] != '\0';
		return FORM_NOTHING;
	}
	if (k->ch == '\r')
		return FORM_GO;
	if (!field_key(&f->row[f->active].f, k))
		return FORM_NOTHING;
	f->wrong[0] = '\0';
	if (f->active == f->name)
		f->own_name = f->row[f->name].f.text[0] != '\0';
	/* "Robin Reed" gets the user name "robin". */
	if (f->active != f->full || f->own_name)
		return FORM_NOTHING;
	for (i = 0; full->text[i] != '\0' && n < 16; i++)
		if (isalnum((unsigned char)full->text[i]))
			name[n++] = (char)tolower((unsigned char)
			    full->text[i]);
		else if (n > 0)
			break;
	name[n] = '\0';
	field_set(&f->row[f->name].f, account_name_fits(name) ? name : "");
	return FORM_NOTHING;
}

/* The rows of a new account begin at this one. */
static bool
person_read(struct form *f, int row, struct account *a)
{
	if (form_text(f, row)[0] == '\0') {
		form_wrong(f, "What is your name?", row);
		return false;
	}
	if (!account_name_fits(form_text(f, row + 1))) {
		form_wrong(f, "The user name can have small letters, digits, - "
		    "and _, and starts with a letter.", row + 1);
		return false;
	}
	if (form_text(f, row + 2)[0] == '\0') {
		form_wrong(f, "Choose a password.", row + 2);
		return false;
	}
	if (strlen(form_text(f, row + 2)) >= SECRET_SIZE) {
		form_wrong(f, "The password is too long.", row + 2);
		return false;
	}
	if (strcmp(form_text(f, row + 2), form_text(f, row + 3)) != 0) {
		form_wrong(f, "The two passwords aren't the same.", row + 3);
		return false;
	}
	snprintf(a->full, sizeof(a->full), "%.*s", FULL_SIZE - 1,
	    form_text(f, row));
	snprintf(a->name, sizeof(a->name), "%.*s", NAME_SIZE - 1,
	    form_text(f, row + 1));
	return true;
}

/* ---- The gate ---- */

enum { PLATE_W = 400, LOGO_W = 118, LOGO_H = 80, PEOPLE = 64, SHOWN = 5,
	PERSON = 44, POWERS_W = 236, POWERS_H = 48, TIME_W = 420, TIME_H = 104 };

static enum gate shut;
static void (*opens)(const char *);
static struct form form;
static bool welcome;			/* there is no account yet */
static bool live;			/* this is the installer instead */
static struct account people[PEOPLE];
static int npeople, chosen, first;	/* first: the upper one that's shown */
static struct surface *small_logo;
static bool caps_shown;
/* What the plate is about. A new computer asks for all of it, one by one. */
static enum { PAGE_KEYS, PAGE_ZONE, PAGE_WHO } page;
static struct picker picker;
static struct rect picker_rect;
static struct ui page_ui;
static bool bare;			/* there's no room for the logo */

/* What's on the background */
enum { PLATE, POWERS, TIME, PARTS };
static struct part {
	struct rect at;
	struct surface *pic;
	bool dirty;
} parts[PARTS];
static struct ui power_ui;
static bool busy;		/* nothing can be turned off now */
static char time_text[16], date_text[64];

/* On a small screen, the time and the buttons make room for the plate. */
static bool
hidden(int i)
{
	struct rect a = parts[i].at, b = parts[PLATE].at;

	return i != PLATE && a.x < b.x + b.w && b.x < a.x + a.w &&
	    a.y < b.y + b.h && b.y < a.y + a.h;
}

/* Where the title starts */
static int
top(void)
{
	return bare ? 6 : 18 + LOGO_H;
}

bool
gate_shut(void)
{
	return shut != GATE_OPEN;
}

static const char *
gate_title(void)
{
	return live ? install_title() : page == PAGE_KEYS && !welcome ?
	    "Keyboard" : page == PAGE_ZONE ? "Where Are You?" : welcome ? "Welcome to bryairBSD" : shut == GATE_LOCK ?
	    "Locked" : "bryairBSD";
}

static struct rect
person_at(int i)
{
	return (struct rect){ SIDES, top() + 48 + (i - first) * PERSON,
	    PLATE_W - 2 * SIDES, PERSON - 4 };
}

/* A ball with the first letter of a name */
static void
person_draw(struct surface *s, struct rect r, const struct account *a, bool on,
    bool one)
{
	char letter[2] = { (char)toupper((unsigned char)a->full[0]), '\0' };
	float cy = r.y + r.h / 2.0f;
	uint32_t ink = on && !one ? 0xffffffff : theme.ink;
	int x = r.x + 22;

	if (on && !one)
		accent_fill(s, r, false);
	glass_draw(s, x, cy, 15, theme.accent_edge, theme.accent_top);
	if (letter[0] > ' ' && letter[0] < 127)
		text(s, x - text_width(letter, 17, TEXT_BOLD) / 2, (int)cy + 6,
		    letter, 17, TEXT_BOLD, 0xffffffff);
	text_fit(s, x + 26, (int)cy + 6, r.w - 60, a->full, 17, TEXT_BOLD,
	    ink);
}

static int
plate_width(void)
{
	int w = live ? install_width() + 2 * SIDES : PLATE_W;

	return w > monitor_main().w ? monitor_main().w : w;
}

/* ---- Pages with a list ---- */

enum { LIST_H = 292 };

static void plate_fit(void);

static void
page_open(int which)
{
	const struct layout *l = keys_layout(0);

	picker_end(&picker);
	page = which;
	page_ui = (struct ui){ 0 };
	if (page == PAGE_KEYS)
		picker_begin(&picker, keyboard_row, nlayouts, (int)(l -
		    layouts), "Search, or try the keys here");
	else if (page == PAGE_ZONE)
		picker_begin(&picker, zone_row, zones_count(),
		    zone_find(place.zone), "Search for a city or a country");
}

/* Something else is chosen: see and feel it at once. */
static void
page_chose(void)
{
	if (picker.chosen < 0)
		return;
	if (page == PAGE_KEYS) {
		keys_layouts(layouts[picker.chosen].id, "");
		if (welcome)
			place_set(PLACE_KEYBOARD, layouts[picker.chosen].id);
	} else
		place_set(PLACE_ZONE, zone_at(picker.chosen)->id);
}

static void
page_next(void)
{
	/* What was found by typing isn't used yet. */
	if (page == PAGE_KEYS || picker.chosen != zone_find(place.zone))
		page_chose();
	page_open(page == PAGE_KEYS && welcome && zones_count() > 1 ?
	    PAGE_ZONE : PAGE_WHO);
}

static int
page_do(struct surface *s, const struct mouse *m, int x, int y, int w)
{
	struct ui *u = &page_ui;
	int half = (w - 10) / 2;
	bool on, back = false;

	y += text_lines(s, x, y, w, page == PAGE_ZONE ? "For the clock. Look "
	    "for the biggest city near you, or for your country." : welcome ?
	    "Which keyboard is this?" : "For logging in this time. What you "
	    "choose in the settings stays.", 14, theme.ink) + 10;
	picker_rect = (struct rect){ x, y, w, LIST_H };
	if (s != NULL)
		picker_draw(&picker, s, picker_rect);
	if (m != NULL && picker_mouse(&picker, NULL, picker_rect, m))
		page_chose();
	y += LIST_H + 14;
	ui_begin(u, s, m, x, y, w);
	if (page == PAGE_ZONE)
		back = ui_button(u, (struct rect){ x, y, half, 32 }, "Back",
		    BUTTON_PLAIN);
	on = ui_button(u, (struct rect){ page == PAGE_ZONE ? x + half + 10 : x,
	    y, page == PAGE_ZONE ? half : w, 32 }, welcome ? "Next" : "Done",
	    BUTTON_MAIN);
	ui_end(u);
	if (on)
		page_next();
	else if (back)
		page_open(PAGE_KEYS);
	return y + 32;
}

/* Under the button to log in: which keyboard this takes it for */
static int
keys_do(struct surface *s, const struct mouse *m, int y, int w)
{
	struct ui *u = &page_ui;
	const struct layout *other = keys_layout(!keys_which());
	char say[96];
	int half = (w - 10) / 2;

	ui_begin(u, s, m, SIDES, y, w);
	snprintf(say, sizeof(say), "Keyboard: %s", keys_layout(keys_which())->
	    name);
	if (s != NULL)
		text_fit(s, SIDES, y + 20, w, say, 13, 0, theme.soft);
	y += 30;
	if (ui_button(u, (struct rect){ SIDES, y, other != NULL ? half : w,
	    28 }, "Change Keyboard", BUTTON_PLAIN))
		page_open(PAGE_KEYS);
	else if (other != NULL && ui_button(u, (struct rect){ SIDES + half +
	    10, y, half, 28 }, other->sign, BUTTON_PLAIN))
		keys_switch();
	ui_end(u);
	return y + 28;
}

/* Lay out the plate, and draw it or handle the mouse. */
static int
plate_do(struct surface *s, const struct mouse *m, int *high)
{
	int y = top() + 34, what, i, all = plate_width();
	int w = all - 2 * SIDES;
	const char *title = gate_title();
	bool caps;

	if (s != NULL) {
		plate_draw(s, (struct rect){ 0, 0, s->w, s->h });
		if (small_logo != NULL && !bare)
			blit(s, small_logo, (struct rect){ 0, 0, small_logo->w,
			    small_logo->h }, (all - small_logo->w) / 2,
			    18);
		steel_text(s, (all - text_width(title, 20, TEXT_BOLD)) / 2,
		    y, title, 20, TEXT_BOLD, theme.ink);
	}
	y += 14;
	if (live) {
		what = install_do(s, m, SIDES, y + 6, w, &y);
		*high = y + 24;
		return what;
	}
	if (page != PAGE_WHO) {
		*high = page_do(s, m, SIDES, y, w) + 24;
		return FORM_NOTHING;
	}
	if (welcome)
		y += text_lines(s, SIDES, y, w, "Make your account. Its password is "
		    "also the one for \"root\", who can change everything in "
		    "the system.", 14, theme.ink) + 10;
	else {
		for (i = first; i < npeople && i < first + SHOWN; i++) {
			struct rect r = person_at(i);

			if (s != NULL)
				person_draw(s, r, &people[i], i == chosen,
				    npeople == 1);
			if (m != NULL && m->what == MOUSE_DOWN && rect_has(r,
			    m->x, m->y) && i != chosen) {
				chosen = i;
				form_forget(&form);
				form.wrong[0] = '\0';
			}
			y = r.y + PERSON;
		}
		y += 4;
	}
	what = form_do(&form, s, m, SIDES, y, w, true, &y);
	input_mods(&caps);
	if (caps) {
		if (s != NULL)
			steel_text(s, SIDES, y + 22, "Caps Lock is on", 14, 0,
			    theme.ink);
		y += 24;
	}
	y = keys_do(s, m, y + 8, w);
	*high = y + 24;
	return what;
}

static void
part_place(int which, struct rect at)
{
	struct part *p = &parts[which];

	if (p->pic == NULL || p->at.w != at.w || p->at.h != at.h) {
		surface_free(p->pic);
		p->pic = surface_new(at.w, at.h);
	}
	if (memcmp(&p->at, &at, sizeof(at)) != 0) {
		damage(grown(p->at, SHADOW));
		damage(grown(at, SHADOW));
	}
	p->at = at;
	p->dirty = true;
}

/* The plate is as high as what's on it. */
static void
plate_fit(void)
{
	struct rect m = monitor_main();
	int high, low = parts[TIME].at.y - m.y + parts[TIME].at.h + 10, y, i;
	bool was[PARTS];

	for (i = 0; i < PARTS; i++)
		was[i] = hidden(i);
	bare = false;
	plate_do(NULL, NULL, &high);
	if (high > m.h) {
		bare = true;
		plate_do(NULL, NULL, &high);
	}
	y = (m.h - high) * 45 / 100;
	if (y < low && m.h - high > low + 10)
		y = low;
	part_place(PLATE, (struct rect){ m.x + (m.w - plate_width()) / 2,
	    m.y + (y < 0 ? 0 : y), plate_width(), high });
	for (i = 0; i < PARTS; i++)
		if (hidden(i) != was[i])
			damage(grown(parts[i].at, SHADOW));
}

void
gate_resized(void)
{
	struct rect m = monitor_main();

	if (shut == GATE_OPEN)
		return;
	part_place(TIME, (struct rect){ m.x + (m.w - TIME_W) / 2, m.y + 24,
	    TIME_W, TIME_H });
	if (shut == GATE_LOGIN)
		part_place(POWERS, (struct rect){ m.x + m.w - POWERS_W - 16,
		    m.y + m.h - POWERS_H - 16, POWERS_W, POWERS_H });
	plate_fit();
}

/* Does the switch between people need a new form? */
static void
form_begin(void)
{
	npeople = 0;
	live = shut == GATE_LOGIN && install_here();
	if (live)
		install_begin();
	else if (shut == GATE_LOCK)
		people[npeople++] = *session_who();
	else
		npeople = accounts_list(people, PEOPLE);
	welcome = npeople == 0 && !live;
	page_open(welcome ? PAGE_KEYS : PAGE_WHO);
	chosen = first = 0;
	forget(&form, sizeof(form));
	form.name = form.full = -1;
	if (welcome) {
		form_add(&form, "Your name", false);
		form_add(&form, "User name", false);
		form.full = 0;
		form.name = 1;
	}
	form_add(&form, "Password", true);
	if (welcome)
		form_add(&form, "The same password again", true);
	form.button = welcome ? "Make Account" : shut == GATE_LOCK ? "Unlock" :
	    "Log In";
}

void
gate_begin(enum gate how, void (*open)(const char *name))
{
	shut = how;
	opens = open;
	if (small_logo == NULL)
		small_logo = surface_scaled(logo, LOGO_W, LOGO_H);
	form_begin();
	time_text[0] = '\0';
	gate_step();
	if (screen != NULL)
		gate_resized();
}

static void
gate_open(const char *name)
{
	int i;

	form_forget(&form);
	picker_end(&picker);
	shut = GATE_OPEN;
	for (i = 0; i < PARTS; i++) {
		surface_free(parts[i].pic);
		parts[i].pic = NULL;
		parts[i].at = (struct rect){ 0 };
	}
	output_redraw();
	opens(name);
}

static void gate_go(void);

/* What was pressed on the plate */
static void
gate_did(int what)
{
	struct account a;

	if (!live) {
		if (what == FORM_GO)
			gate_go();
	} else if (what == INSTALL_TRY)
		gate_open(accounts_list(&a, 1) > 0 ? a.name : "guest");
	/* While it's at work, there is no turning off. */
	if (live && gate_shut() && busy != install_busy()) {
		busy = install_busy();
		output_redraw();
	}
}

static void
gate_go(void)
{
	const char *name, *wrong;
	struct account a;
	bool good;

	if (welcome) {
		if (!person_read(&form, 0, &a))
			return;
		wrong = account_add(&a, form_text(&form, 2), true);
		if (wrong != NULL) {
			form_wrong(&form, wrong, 1);
			return;
		}
		name = a.name;
	} else {
		name = people[chosen].name;
		good = shut == GATE_LOCK ? session_check(form_text(&form, 0)) :
		    account_check(name, form_text(&form, 0));
		if (!good) {
			form_forget(&form);
			form_wrong(&form, "That isn't the right password.", 0);
			return;
		}
	}
	gate_open(name);
}

void
gate_key(const struct key *k)
{
	if (k->mods & MOD_SUPER)
		return;
	if (live)
		gate_did(install_key(k));
	else if (page != PAGE_WHO) {
		if (k->ch == '\r')
			page_next();
		else if (k->ch == 27 && (page == PAGE_ZONE || !welcome))
			page_open(page == PAGE_ZONE ? PAGE_KEYS : PAGE_WHO);
		else if (picker_key(&picker, picker_rect, k))
			page_chose();
	}
	else if (npeople > 1 && (k->ch == K_UP || k->ch == K_DOWN)) {
		chosen = (chosen + (k->ch == K_UP ? npeople - 1 : 1)) %
		    npeople;
		first = chosen < first ? chosen : chosen >= first + SHOWN ?
		    chosen - SHOWN + 1 : first;
		form_forget(&form);
		form.wrong[0] = '\0';
	} else
		gate_did(form_key(&form, k));
	if (gate_shut())
		plate_fit();
}

static bool
powers_do(struct surface *s, const struct mouse *m)
{
	struct rect one = { 10, 9, 104, 30 }, two = { 122, 9, 104, 30 };
	int hot = power_ui.hot, active = power_ui.active;

	if (s != NULL)
		plate_draw(s, (struct rect){ 0, 0, s->w, s->h });
	ui_begin(&power_ui, s, m, 0, 0, POWERS_W);
	if (ui_button(&power_ui, one, "Restart", BUTTON_PLAIN))
		session_power(true);
	if (ui_button(&power_ui, two, "Shut Down", BUTTON_PLAIN))
		session_power(false);
	ui_end(&power_ui);
	return power_ui.hot != hot || power_ui.active != active;
}

void
gate_mouse(const struct mouse *m)
{
	int hot = form.ui.hot, active = form.ui.active, high;
	int page_hot = page_ui.hot, row = picker.hover;
	struct mouse in = *m;

	if (shut == GATE_LOGIN && !busy && !hidden(POWERS)) {
		in.x = m->x - parts[POWERS].at.x;
		in.y = m->y - parts[POWERS].at.y;
		if (powers_do(NULL, &in))
			parts[POWERS].dirty = true;
	}
	in.x = m->x - parts[PLATE].at.x;
	in.y = m->y - parts[PLATE].at.y;
	gate_did(plate_do(NULL, &in, &high));
	if (gate_shut() && (m->what == MOUSE_DOWN || m->what == MOUSE_UP ||
	    live || form.ui.hot != hot || form.ui.active != active ||
	    page_ui.hot != page_hot || picker.hover != row ||
	    picker.scroll.dragging))
		plate_fit();
}

void
gate_wheel(float steps)
{
	float x, y;

	if (page == PAGE_WHO || live)
		return;
	input_where(&x, &y);
	gate_mouse(&(struct mouse){ .what = MOUSE_WHEEL, .x = (int)x, .y =
	    (int)y, .wheel = steps });
	plate_fit();
}

int
gate_step(void)
{
	time_t now = time(NULL);
	struct tm *tm = localtime(&now);
	char str[16];
	bool caps;

	if (tm == NULL)
		return 1000;
	strftime(str, sizeof(str), settings.clock_24 ? "%H:%M" : "%I:%M %p",
	    tm);
	if (strcmp(str, time_text) != 0) {
		memcpy(time_text, str, sizeof(str));
		strftime(date_text, sizeof(date_text), "%A, %B", tm);
		snprintf(date_text + strlen(date_text), sizeof(date_text) -
		    strlen(date_text), " %d", tm->tm_mday);
		parts[TIME].dirty = true;
	}
	input_mods(&caps);
	if (caps != caps_shown && parts[PLATE].pic != NULL) {
		caps_shown = caps;
		plate_fit();
	}
	if (!live)
		return 1000;
	if (install_step() && parts[PLATE].pic != NULL) {
		gate_did(INSTALL_STAY);
		plate_fit();
	}
	return install_waits() ? 200 : 1000;
}

bool
gate_needs_paint(void)
{
	int i;

	for (i = 0; gate_shut() && i < PARTS; i++)
		if (parts[i].pic != NULL && parts[i].dirty)
			return true;
	return false;
}

static void
time_paint(struct surface *s)
{
	const char *str = time_text[0] == '0' ? time_text + 1 : time_text;
	int big = 52, x = (s->w - text_width(str, big, TEXT_BOLD)) / 2;
	int dx = (s->w - text_width(date_text, 18, TEXT_BOLD)) / 2;

	surface_erase(s, (struct rect){ 0, 0, s->w, s->h });
	text(s, x + 1, 57, str, big, TEXT_BOLD, 0x90000000);
	text(s, x, 55, str, big, TEXT_BOLD, 0xffffffff);
	text(s, dx + 1, 87, date_text, 18, TEXT_BOLD, 0x90000000);
	text(s, dx, 86, date_text, 18, TEXT_BOLD, 0xffffffff);
}

void
gate_paint(void)
{
	int i, high;

	for (i = 0; gate_shut() && i < PARTS; i++) {
		struct part *p = &parts[i];
		struct rect all = { 0, 0, p->at.w, p->at.h };

		if (p->pic == NULL || !p->dirty)
			continue;
		p->dirty = false;
		if (i == TIME)
			time_paint(p->pic);
		else {
			if (i == PLATE)
				plate_do(p->pic, NULL, &high);
			else
				powers_do(p->pic, NULL);
			round_cut(p->pic, all, corner(), corner());
			round_line(p->pic, all, corner(), corner(), 1,
			    theme.frame);
		}
		surface_touched(p->pic, all);
		damage(p->at);
	}
}

void
gate_draw(struct surface *s)
{
	int i;

	for (i = 0; i < PARTS; i++) {
		if (parts[i].pic == NULL || (i == POWERS && busy) ||
		    hidden(i))
			continue;
		if (i != TIME)
			box_shadow(s, parts[i].at, i == PLATE ? 18 : 7, 255);
		blit(s, parts[i].pic, (struct rect){ 0, 0, parts[i].at.w,
		    parts[i].at.h }, parts[i].at.x, parts[i].at.y);
	}
}

/* ---- Small windows ---- */

enum { FORM_W = 380 };

struct about {
	struct form form;
	bool (*go)(struct about *);	/* true if that's all */
	char spot[SPOT_NAME];		/* the Wi-Fi network */
};

static int
about_do(struct window *w, struct surface *s, const struct mouse *m)
{
	struct about *a = w->data;
	int end, what;

	a->form.ui.w = w;
	what = form_do(&a->form, s, m, 18, 12, w->w - 36, window_focused(w),
	    &end);
	if (s == NULL && w->h != end + 18)
		window_fit(w, w->w, end + 18);
	return what;
}

static bool
person_go(struct about *a)
{
	struct form *f = &a->form;
	struct account new;
	const char *wrong;

	if (!person_read(f, 0, &new))
		return false;
	wrong = session_add(form_text(f, 4), &new, form_text(f, 2), f->checked);
	if (wrong != NULL) {
		form_wrong(f, wrong, strncmp(wrong, "Your", 4) == 0 ? 4 : 1);
		return false;
	}
	toast("%s can log in now", new.full);
	return true;
}

static bool
password_go(struct about *a)
{
	struct form *f = &a->form;
	const char *wrong;

	if (form_text(f, 1)[0] == '\0')
		form_wrong(f, "Choose a password.", 1);
	else if (strlen(form_text(f, 1)) >= SECRET_SIZE)
		form_wrong(f, "The password is too long.", 1);
	else if (strcmp(form_text(f, 1), form_text(f, 2)) != 0)
		form_wrong(f, "The two passwords aren't the same.", 2);
	else if ((wrong = session_password(form_text(f, 0), form_text(f,
	    1))) != NULL)
		form_wrong(f, wrong, 0);
	else {
		toast("You have a new password");
		return true;
	}
	return false;
}

/* What can be a password for Wi-Fi: 8 to 63 characters, or 64 digits that are
 * the key itself */
static bool
wifi_password(const char *p)
{
	size_t n = strlen(p), i;

	for (i = 0; i < n; i++)
		if (p[i] < ' ' || p[i] > '~')
			return false;
	return (n >= 8 && n <= 63) || (n == 64 && strspn(p,
	    "0123456789abcdefABCDEF") == 64);
}

static bool
wifi_go(struct about *a)
{
	struct form *f = &a->form;
	bool other = a->spot[0] == '\0';
	int row = f->n - 1;
	const char *name = other ? form_text(f, 0) : a->spot;
	const char *password = form_text(f, row);

	if (name[0] == '\0' || strlen(name) >= SPOT_NAME)
		form_wrong(f, name[0] == '\0' ? "What is it called?" :
		    "Names of networks aren't that long.", 0);
	else if (!(other && password[0] == '\0') && !wifi_password(password))
		form_wrong(f, "It has at least 8 letters, digits or signs.",
		    row);
	else {
		net_join(name, password, other);
		return true;
	}
	return false;
}

/* What a key or the mouse has asked for */
static void
about_answer(struct window *w, int what)
{
	struct about *a = w->data;

	if (what == FORM_CANCEL || (what == FORM_GO && a->go(a))) {
		window_close(w);
		return;
	}
	window_dirty(w);
	about_do(w, NULL, NULL);	/* it may be higher now */
}

static void
about_paint(struct window *w, struct surface *s)
{
	plate_draw(s, (struct rect){ 0, 0, s->w, s->h });
	about_do(w, s, NULL);
}

static void
about_mouse(struct window *w, const struct mouse *m)
{
	int what = about_do(w, NULL, m);

	if (m->what == MOUSE_DOWN || m->what == MOUSE_UP)
		about_answer(w, what);
}

static void
about_key(struct window *w, const struct key *k)
{
	about_answer(w, form_key(&((struct about *)w->data)->form, k));
}

static void
about_closed(struct window *w)
{
	forget(w->data, sizeof(struct about));
	free(w->data);
}

static const struct app about_app = {
	.icon = ICON_SETTINGS, .paint = about_paint, .key = about_key,
	.mouse = about_mouse, .closed = about_closed,
};

static void
about_window(struct about *a, const char *title)
{
	struct window *w;
	int end;

	form_do(&a->form, NULL, NULL, 18, 12, FORM_W - 36, true, &end);
	w = window_new(&about_app, a, title, FORM_W, end + 18);
	if (w == NULL) {
		free(a);
		return;
	}
	w->fixed = true;
	window_center(w);
}

void
password_open(void)
{
	struct about *a = calloc(1, sizeof(*a));

	if (a == NULL)
		return;
	a->go = password_go;
	a->form.name = a->form.full = -1;
	form_add(&a->form, "The password you have now", true);
	form_add(&a->form, "New password", true);
	form_add(&a->form, "The new one again", true);
	a->form.button = "Change It";
	a->form.cancel = "Cancel";
	about_window(a, "Change Password");
}

void
person_open(void)
{
	struct about *a = calloc(1, sizeof(*a));

	if (a == NULL)
		return;
	a->go = person_go;
	form_add(&a->form, "Their name", false);
	form_add(&a->form, "User name", false);
	form_add(&a->form, "Password", true);
	form_add(&a->form, "The same password again", true);
	form_add(&a->form, "Your own password", true);
	a->form.full = 0;
	a->form.name = 1;
	a->form.check = "Can change the system";
	a->form.button = "Add";
	a->form.cancel = "Cancel";
	about_window(a, "Add a Person");
}

/* Whether it's a new window for this, or one that's open already */
static struct about *
wifi_window(const char *name)
{
	struct window *w = NULL;
	struct about *a;

	while ((w = window_next(&about_app, w)) != NULL) {
		a = w->data;
		if (!w->dying && a->go == wifi_go && strcmp(a->spot, name) ==
		    0) {
			window_show(w);
			return NULL;
		}
	}
	a = calloc(1, sizeof(*a));
	if (a == NULL)
		return NULL;
	a->go = wifi_go;
	a->form.name = a->form.full = -1;
	a->form.button = "Connect";
	a->form.cancel = "Cancel";
	snprintf(a->spot, sizeof(a->spot), "%s", name);
	return a;
}

void
wifi_open(const char *name, bool again)
{
	struct about *a = wifi_window(name);
	char title[SPOT_NAME + 16];

	if (a == NULL)
		return;
	form_add(&a->form, "Password for this network", true);
	if (again)
		form_wrong(&a->form, "That password isn't right.", 0);
	snprintf(title, sizeof(title), "Join %s", name);
	about_window(a, title);
}

void
wifi_other_open(void)
{
	struct about *a = wifi_window("");

	if (a == NULL)
		return;
	form_add(&a->form, "Name of the network", false);
	form_add(&a->form, "Password (empty if it has none)", true);
	about_window(a, "Join Another Network");
}
