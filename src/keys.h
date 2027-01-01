/* SPDX-License-Identifier: 0BSD */
#ifndef KEYS_H
#define KEYS_H

#include "desk.h"

/* An accent that waits for the letter it goes on: this, and its number as one
 * of Unicode's combining characters */
enum { KEY_DEAD = 0x400000 };
/* What a key types: alone, with Shift, with AltGr and with both */
enum { LEVELS = 4, KEY_CODES = 128 };

struct layout {
	const char *id;			/* as it's called in the settings */
	const char *name;
	const char *console;		/* what the text console calls it */
	const char *sign;		/* for the bar */
	/* The keys from the one under Esc to the right. What a key types is
	 * written together, and there's a space before the next. A single
	 * small letter stands for its capital, too. */
	const char *top, *upper, *home, *lower;
	bool quotes;			/* accents alone are ' and " */
};
extern const struct layout layouts[];
extern const int nlayouts;

uint32_t key_capital(uint32_t ch);
int layout_find(const char *id);		/* or 0, which is US */
int layout_for_console(const char *console);	/* or -1 */
/* What all keys of one type. Returns if that's letters as we have them. */
bool layout_read(const struct layout *l, uint32_t out[KEY_CODES][LEVELS]);

/* Sets one to use, and another to change to, or "". If commands can't be typed with
 * the first one, the other is US unless it's something else. */
void keys_layouts(const char *first, const char *second);
void keys_next(void);			/* changes to the other */
int keys_which(void);			/* 0 is the first, 1 the other */
const struct layout *keys_layout(int which);	/* or NULL */
const uint32_t (*keys_table(int which))[LEVELS];
bool keys_altgr(void);			/* is the right Alt key AltGr? */

struct key key_from_code(int code, unsigned mods, bool caps);
unsigned key_modifier(int code);
/* The key that types a character, and what to hold for that. 0 is none. */
int key_to_code(uint32_t ch, unsigned *mods);
/* Puts accents and letters together. Returns how many characters it made, which
 * may be none yet, and two if they don't go together. */
int key_compose(uint32_t ch, uint32_t out[2]);
void key_compose_end(void);
/* What a key types as bytes. 0 if it isn't text, or a command. */
int key_text(const struct key *k, char out[4]);

#endif
