/* SPDX-License-Identifier: 0BSD */
/* How loud it is, and where it comes out. */
#ifndef SOUND_H
#define SOUND_H

#include <stdbool.h>
#include <stdint.h>

enum { SOUND_CARDS = 8 };

struct sound_card {
	int unit;
	char name[64];
};

struct sound {
	bool here;			/* there's something to hear it with */
	int volume;			/* 0 to 100 */
	int muted;
	bool records;			/* there's a microphone */
	int microphone;			/* 0 to 100 */
	int unit;			/* the card in use */
	int ncards;
	struct sound_card cards[SOUND_CARDS];
};
extern struct sound sound;

void sound_pretend(const char *path);	/* for tests: keep it in this file */
bool sound_step(int64_t now);		/* true if something has changed */
void sound_volume(int volume);		/* this also ends "muted" */
void sound_mute(bool on);
void sound_microphone(int volume);
void sound_pick(int unit);
void sound_try(void);			/* let it be heard */

#endif
