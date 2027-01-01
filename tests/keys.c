/* SPDX-License-Identifier: 0BSD */
/* Looks for mistakes in the keyboard layouts. With the name of a folder, it also
 * writes what Wayland programs get for each of them there. */
#include <stdio.h>
#include <string.h>

#include "../src/keymap.h"
#include "../src/keys.h"
#include "../src/letters.h"

static int wrong;

#define CHECK(ok, ...) do { if (!(ok)) { wrong++; printf(__VA_ARGS__); \
	putchar('\n'); } } while (0)

/* What someone gets who presses these keys. AltGr is written as ^ and Shift as +
 * before the key's number. */
static void
types(const char *id, const char *keys, const char *want)
{
	char got[64] = "";
	unsigned mods = 0;
	int code, used, i, n;
	uint32_t made[2];
	struct key k;

	keys_layouts(id, "");
	for (; *keys != '\0'; keys += strspn(keys, " ")) {
		mods = 0;
		for (; *keys == '^' || *keys == '+'; keys++)
			mods |= *keys == '^' ? MOD_ALTGR : MOD_SHIFT;
		sscanf(keys, "%d%n", &code, &used);
		keys += used;
		k = key_from_code(code, mods, false);
		n = key_compose(k.ch, made);
		for (i = 0; i < n; i++) {
			char text[5] = "";

			k.ch = made[i];
			text[key_text(&k, text)] = '\0';
			strcat(got, text);
		}
	}
	key_compose_end();
	CHECK(strcmp(got, want) == 0, "%s: \"%s\" instead of \"%s\"", id, got,
	    want);
}

int
main(int argc, char *argv[])
{
	static char map[KEYMAP_ROOM];
	uint32_t t[KEY_CODES][LEVELS];
	int i, code, n, k;
	struct key key;

	for (i = 0; i < nlayouts; i++) {
		const struct layout *l = &layouts[i];
		const char *rows[] = { l->top, l->upper, l->home, l->lower };
		static const int least[] = { 13, 12, 12, 11 };

		CHECK(layout_find(l->id) == i, "%s: there are two", l->id);
		for (k = 0; k < 4; k++) {
			const char *p = rows[k];

			for (n = 1; *p != '\0'; p++)
				n += *p == ' ';
			CHECK(n == least[k] || (k == 3 && n <= 13),
			    "%s: row %d has %d keys", l->id, k, n);
		}
		layout_read(l, t);
		for (code = 0; code < KEY_CODES; code++)
			for (n = 0; n < LEVELS; n++) {
				uint32_t c = t[code][n];

				if (c == 0 || (c & KEY_DEAD))
					continue;
				CHECK(c == ' ' || letter_known(c),
				    "%s: no letter for %x", l->id, c);
				CHECK(n != 1 || c != t[code][0] || c == '.',
				    "%s: key %d is the same with Shift",
				    l->id, code);
			}
		/* Every command can be typed. */
		keys_layouts(l->id, "");
		if (t[30][0] < 128)
			for (code = 33; code < 127; code++) {
				unsigned mods;

				/* These can also be an accent and a space. */
				CHECK(key_to_code((uint32_t)code, &mods) != 0 ||
				    strchr("^~`'\"", code) != NULL,
				    "%s: no %c", l->id, code);
			}
		else
			CHECK(keys_layout(1) != NULL, "%s: no other", l->id);
		key = key_from_code(46, MOD_CTRL, false);
		CHECK(key.plain == 'c' || l->id[0] == 'd',
		    "%s: Ctrl+C is %x", l->id, key.plain);
		n = (int)keymap_make(map, sizeof(map));
		CHECK(n < KEYMAP_ROOM * 3 / 4, "%s: %d is too long", l->id, n);
		if (argc > 1) {
			char path[256];
			FILE *f;

			snprintf(path, sizeof(path), "%s/%s", argv[1], l->id);
			f = fopen(path, "w");
			if (f != NULL) {
				fputs(map, f);
				fclose(f);
			}
		}
	}
	for (i = 0x300; i < 0x330; i++) {
		uint32_t made[2];

		key_compose(KEY_DEAD | (uint32_t)i, made);
		for (n = 'A'; n <= 'z'; n++) {
			uint32_t c = (uint32_t)n;

			key_compose(KEY_DEAD | (uint32_t)i, made);
			if (key_compose(c, made) == 1 && made[0] > 127)
				CHECK(letter_known(made[0]), "no letter for %x",
				    made[0]);
			key_compose_end();
		}
	}
	types("us", "35 18 38 38 24 +2", "hello!");
	types("de", "35 24 41 18 27 12 +8 ^16 ^18", "hoê+ß/@€");
	types("de", "13 18 +13 30 41 57 41 41 13 21", "éà^^ź");
	types("fr", "16 30 3 ^3 26 18 +26 23 50", "aqé~êï,");
	types("us-intl", "40 18 40 57 40 46 +41 49 40 20", "é'çñ't");
	types("es", "39 40 30 26 18 ^3 +12", "ñáè@?");
	types("br", "39 40 30 53 89", "çã;/");
	types("pl", "^30 ^38 +^45 44", "ąłŹz");
	types("ru", "35 24 51 +3 +4", "рщб\"№");
	types("gr", "39 18 30 39 +23", "έαΊ");
	types("tr", "23 40 +40 +23", "ıiİI");
	types("hu", "^4 24 53 ^47", "ô-@");
	types("cz", "3 13 30 +13 46 ^47", "ěáč@");
	if (wrong == 0)
		printf("ok   %d keyboards\n", nlayouts);
	return wrong != 0;
}
