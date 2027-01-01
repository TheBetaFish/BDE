/* SPDX-License-Identifier: 0BSD */
/* From keys to characters. The keys' numbers are evdev's. */
#include <string.h>

#include "keys.h"

static const struct {
	uint16_t code;
	uint32_t ch;
} others[] = {
	{ 1, 27 }, { 14, 127 }, { 15, '\t' }, { 28, '\r' }, { 55, '*' },
	{ 57, ' ' },
	{ 71, '7' }, { 72, '8' }, { 73, '9' }, { 74, '-' }, { 75, '4' },
	{ 76, '5' }, { 77, '6' }, { 78, '+' }, { 79, '1' }, { 80, '2' },
	{ 81, '3' }, { 82, '0' }, { 83, '.' }, { 96, '\r' }, { 98, '/' }, { 99, K_PRINT },
	{ 102, K_HOME }, { 103, K_UP }, { 104, K_PAGEUP }, { 105, K_LEFT },
	{ 106, K_RIGHT }, { 107, K_END }, { 108, K_DOWN }, { 109, K_PAGEDOWN },
	{ 110, K_INSERT }, { 111, K_DELETE }, { 125, K_SUPER },
	{ 126, K_SUPER }, { 127, K_MENU }, { 87, K_F1 + 10 }, { 88, K_F12 },
};

/* The keys of each row, in the order of a layout's text */
static const uint8_t rows[4][14] = {
	{ 41, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13 },
	{ 16, 17, 18, 19, 20, 21, 22, 23, 24, 25, 26, 27 },
	{ 30, 31, 32, 33, 34, 35, 36, 37, 38, 39, 40, 43 },
	{ 86, 44, 45, 46, 47, 48, 49, 50, 51, 52, 53, 89, 124 },
};

/* A letter and an accent, and both as one. Made from Unicode's table. */
static const struct {
	uint16_t accent, base, both;
} together[] = {
#include "accents.h"
};

static uint32_t keys[2][KEY_CODES][LEVELS], us[KEY_CODES][LEVELS];
static int used[2] = { 0, -1 };
static int which;		/* of these two */
static bool altgr, ready;
static uint32_t waiting;	/* an accent that was typed */

/* ---- Layouts ---- */

static uint32_t
next_char(const char **text)
{
	const unsigned char *p = (const unsigned char *)*text;
	int n = *p >= 0xf0 ? 3 : *p >= 0xe0 ? 2 : *p >= 0xc0 ? 1 : 0;
	uint32_t ch = n == 0 ? *p : *p & (0x3f >> n);

	for (p++; n > 0 && (*p & 0xc0) == 0x80; n--)
		ch = ch << 6 | (*p++ & 0x3f);
	*text = (const char *)p;
	return ch;
}

/* The capital of a letter that's on some keyboard, or the same again */
uint32_t
key_capital(uint32_t ch)
{
	if ((ch >= 'a' && ch <= 'z') || (ch >= 0xe0 && ch <= 0xfe && ch !=
	    0xf7) || (ch >= 0x3b1 && ch <= 0x3c9 && ch != 0x3c2) ||
	    (ch >= 0x430 && ch <= 0x44f))
		return ch - 32;
	if (ch >= 0x450 && ch <= 0x45f)
		return ch - 80;
	if ((ch >= 0x139 && ch <= 0x148) || (ch >= 0x179 && ch <= 0x17e))
		return ch % 2 == 0 ? ch - 1 : ch;
	if (((ch >= 0x100 && ch <= 0x177) || ch == 0x219 || ch == 0x21b ||
	    ch == 0x491) && ch != 0x131)
		return ch % 2 == 1 ? ch - 1 : ch;
	return ch;
}

bool
layout_read(const struct layout *l, uint32_t out[KEY_CODES][LEVELS])
{
	const char *text[4] = { l->top, l->upper, l->home, l->lower };
	bool third = false;
	int row, i, n;

	memset(out, 0, sizeof(uint32_t) * KEY_CODES * LEVELS);
	for (row = 0; row < 4; row++) {
		const char *p = text[row];

		for (i = 0; *p != '\0' && i < (int)sizeof(rows[0]) &&
		    rows[row][i] != 0; i++) {
			uint32_t *key = out[rows[row][i]];

			for (n = 0; *p != '\0' && *p != ' ' && n < LEVELS;
			    n++) {
				uint32_t ch = next_char(&p);

				if (ch >= 0x300 && ch < 0x370)
					ch |= KEY_DEAD;
				key[n] = ch == 1 ? 0 : ch;
			}
			if (n == 1)
				key[1] = key_capital(key[0]) != key[0] ?
				    key_capital(key[0]) : 0;
			third |= n > 2;
			p += *p == ' ';
		}
	}
	return third;
}

int
layout_find(const char *id)
{
	int i;

	for (i = nlayouts - 1; i > 0; i--)
		if (strcmp(layouts[i].id, id) == 0)
			break;
	return i;
}

int
layout_for_console(const char *console)
{
	size_t n;
	int i;

	for (i = 0; i < nlayouts; i++) {
		n = strlen(layouts[i].console);
		if (strncmp(console, layouts[i].console, n) == 0 &&
		    (console[n] == '\0' || strcmp(console + n, ".kbd") == 0))
			return i;
	}
	return -1;
}

/* Can shortcuts and commands be typed with it? */
static bool
is_latin(int i)
{
	uint32_t table[KEY_CODES][LEVELS];

	layout_read(&layouts[i], table);
	return table[30][0] < 128;
}

void
keys_layouts(const char *first, const char *second)
{
	int a = layout_find(first), b = second[0] != '\0' ?
	    layout_find(second) : -1;

	layout_read(&layouts[0], us);
	if (b < 0 && !is_latin(a))
		b = 0;			/* commands are in these letters */
	if (b == a)
		b = -1;
	used[0] = a;
	used[1] = b;
	which = 0;
	altgr = layout_read(&layouts[a], keys[0]);
	if (b >= 0)
		altgr |= layout_read(&layouts[b], keys[1]);
	waiting = 0;
	ready = true;
}

void
keys_next(void)
{
	which = used[1] >= 0 ? !which : 0;
	waiting = 0;
}

int
keys_which(void)
{
	return which;
}

const struct layout *
keys_layout(int n)
{
	return used[n] >= 0 ? &layouts[used[n]] : NULL;
}

const uint32_t (*
keys_table(int n))[LEVELS]
{
	return (const uint32_t (*)[LEVELS])keys[n];
}

bool
keys_altgr(void)
{
	return altgr;
}

/* ---- Keys ---- */

struct key
key_from_code(int code, unsigned mods, bool caps)
{
	struct key k = { 0, 0, mods, false };
	const uint32_t *key;
	bool letter;
	unsigned i;

	if (!ready)
		keys_layouts("us", "");
	if (code >= 59 && code <= 68)
		k.ch = k.plain = K_F1 + code - 59;
	for (i = 0; i < sizeof(others) / sizeof(*others); i++)
		if (others[i].code == code)
			k.ch = k.plain = others[i].ch;
	if (code <= 0 || code >= KEY_CODES || keys[which][code][0] == 0)
		return k;
	key = keys[which][code];
	/* With Ctrl and such, letters are for commands. Those are Latin ones,
	 * and accents don't wait then. */
	if ((mods & (MOD_CTRL | MOD_ALT | MOD_SUPER)) != 0 &&
	    (keys[which][30][0] >= 128 || (key[0] & KEY_DEAD)))
		key = us[code];
	k.plain = key[0];
	if ((mods & MOD_ALTGR) && key[2] != 0)
		key += 2;
	letter = key[1] != 0 && key[1] == key_capital(key[0]);
	k.ch = key[((mods & MOD_SHIFT) != 0) != (caps && letter)];
	return k;
}

unsigned
key_modifier(int code)
{
	switch (code) {
	case 42: case 54:
		return MOD_SHIFT;
	case 29: case 97:
		return MOD_CTRL;
	case 100:
		if (altgr)
			return MOD_ALTGR;
		/* FALLTHROUGH */
	case 56:
		return MOD_ALT;
	case 125: case 126:
		return MOD_SUPER;
	}
	return 0;
}

int
key_to_code(uint32_t ch, unsigned *mods)
{
	static const unsigned how[LEVELS] = { 0, MOD_SHIFT, MOD_ALTGR,
	    MOD_ALTGR | MOD_SHIFT };
	int code, n;
	unsigned i;

	if (!ready)
		keys_layouts("us", "");
	for (n = 0; n < LEVELS; n++)
		for (code = 1; code < KEY_CODES; code++)
			if (keys[which][code][n] == ch) {
				*mods = how[n];
				return code;
			}
	*mods = 0;
	for (i = 0; i < sizeof(others) / sizeof(*others); i++)
		if (others[i].ch == (ch == '\n' ? '\r' : ch))
			return others[i].code;
	return 0;
}

/* ---- Accents ---- */

/* An accent without a letter */
static uint32_t
alone(uint32_t accent)
{
	static const struct {
		uint16_t accent, ch;
	} signs[] = { { 0x300, '`' }, { 0x301, 0xb4 }, { 0x302, '^' },
	    { 0x303, '~' }, { 0x306, 0x2d8 }, { 0x307, 0x2d9 },
	    { 0x308, 0xa8 }, { 0x30a, 0xb0 }, { 0x30b, 0x2dd },
	    { 0x30c, 0x2c7 }, { 0x327, 0xb8 }, { 0x328, 0x2db } };
	size_t i;

	if (layouts[used[which]].quotes && (accent == 0x301 || accent == 0x308))
		return accent == 0x301 ? '\'' : '"';
	for (i = 0; i < sizeof(signs) / sizeof(*signs); i++)
		if (signs[i].accent == accent)
			return signs[i].ch;
	return accent;
}

int
key_compose(uint32_t ch, uint32_t out[2])
{
	uint32_t accent = waiting & ~(uint32_t)KEY_DEAD;
	size_t i;

	if (waiting == 0) {
		out[0] = ch;
		if (!(ch & KEY_DEAD))
			return 1;
		waiting = ch;
		return 0;
	}
	waiting = 0;
	if (ch == ' ' || ch == (accent | KEY_DEAD)) {
		out[0] = alone(accent);
		return 1;
	}
	/* Keys without a character, such as Backspace, take it back. */
	if (ch < ' ' || ch == 127 || ch >= KEY_SPECIAL) {
		if (ch & KEY_DEAD) {
			waiting = ch;
			out[0] = alone(accent);
			return 1;
		}
		out[0] = ch;
		return ch == 127 || ch == 27 ? 0 : 1;
	}
	if (accent == 0x301 && (ch == 'c' || ch == 'C') &&
	    layouts[used[which]].quotes) {
		out[0] = ch == 'c' ? 0xe7 : 0xc7;
		return 1;
	}
	for (i = 0; i < sizeof(together) / sizeof(*together); i++)
		if (together[i].accent == accent && together[i].base == ch) {
			out[0] = together[i].both;
			return 1;
		}
	out[0] = alone(accent);
	out[1] = ch;
	return 2;
}

void
key_compose_end(void)
{
	waiting = 0;
}

int
key_text(const struct key *k, char out[4])
{
	uint32_t c = k->ch;

	if (c < ' ' || c == 127 || c >= KEY_SPECIAL || (k->mods & (MOD_CTRL |
	    MOD_ALT)) != 0)
		return 0;
	if (c < 0x80) {
		out[0] = (char)c;
		return 1;
	}
	if (c < 0x800) {
		out[0] = (char)(0xc0 | c >> 6);
		out[1] = (char)(0x80 | (c & 63));
		return 2;
	}
	out[0] = (char)(0xe0 | c >> 12);
	out[1] = (char)(0x80 | (c >> 6 & 63));
	out[2] = (char)(0x80 | (c & 63));
	return 3;
}
