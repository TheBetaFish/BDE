/* SPDX-License-Identifier: 0BSD */
/* What the keys of a US keyboard type. The numbers are evdev's. */
#include "keys.h"

static const char plain[] =
    "\0\0331234567890-=\177\tqwertyuiop[]\r\0asdfghjkl;'`\0\\zxcvbnm,./\0*\0 ";
static const char shifted[] =
    "\0\033!@#$%^&*()_+\177\tQWERTYUIOP{}\r\0ASDFGHJKL:\"~\0|ZXCVBNM<>?\0*\0 ";

static const struct {
	uint16_t code;
	uint32_t ch;
} others[] = {
	{ 71, '7' }, { 72, '8' }, { 73, '9' }, { 74, '-' }, { 75, '4' },
	{ 76, '5' }, { 77, '6' }, { 78, '+' }, { 79, '1' }, { 80, '2' },
	{ 81, '3' }, { 82, '0' }, { 83, '.' }, { 96, '\r' }, { 98, '/' }, { 99, K_PRINT },
	{ 102, K_HOME }, { 103, K_UP }, { 104, K_PAGEUP }, { 105, K_LEFT },
	{ 106, K_RIGHT }, { 107, K_END }, { 108, K_DOWN }, { 109, K_PAGEDOWN },
	{ 110, K_INSERT }, { 111, K_DELETE }, { 125, K_SUPER },
	{ 126, K_SUPER }, { 127, K_MENU }, { 87, K_F1 + 10 }, { 88, K_F12 },
};

struct key
key_from_code(int code, unsigned mods, bool caps)
{
	struct key k = { 0, 0, mods, false };
	unsigned i;

	if (code > 0 && code < (int)sizeof(plain) - 1 && plain[code] != 0) {
		bool letter = plain[code] >= 'a' && plain[code] <= 'z';
		bool shift = (mods & MOD_SHIFT) != 0;

		k.plain = (unsigned char)plain[code];
		k.ch = (unsigned char)(shift != (caps && letter) ?
		    shifted[code] : plain[code]);
	} else if (code >= 59 && code <= 68) {
		k.ch = k.plain = K_F1 + code - 59;
	} else {
		for (i = 0; i < sizeof(others) / sizeof(*others); i++)
			if (others[i].code == code)
				k.ch = k.plain = others[i].ch;
	}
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
	case 56: case 100:
		return MOD_ALT;
	case 125: case 126:
		return MOD_SUPER;
	}
	return 0;
}

/* For tests: the key that types a character. */
int
key_to_code(char ch, bool *shift)
{
	unsigned i;

	for (i = 1; i < sizeof(plain) - 1; i++) {
		if (plain[i] == ch || (ch == '\n' && plain[i] == '\r')) {
			*shift = false;
			return i;
		}
		if (shifted[i] == ch) {
			*shift = true;
			return i;
		}
	}
	return 0;
}
