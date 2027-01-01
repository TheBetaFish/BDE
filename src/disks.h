/* SPDX-License-Identifier: 0BSD */
/* USB sticks, cards and discs: which there are, and opening and ejecting them.
 * /usr/libexec/bryair/disks does that, which root runs. It says what there is in
 * a file that's looked at now and then. */
#ifndef DISKS_H
#define DISKS_H

#include <stdbool.h>
#include <stdint.h>

enum { DISKS = 16 };

struct disk {
	char part[24], disk[16], kind[16];
	char label[64];
	char where[256];	/* "" isn't open, and "!" is why it can't be */
	int64_t size;
	bool leaving;		/* it's being ejected */
};

extern struct disk disks[DISKS];
extern int ndisks;

/* Root's side. They go on by themselves. */
bool disks_serve(const char *user, const char *part, bool eject);
void disks_end(void);			/* the user has logged out */

/* The desktop's side */
void disks_pretend(const char *folder);	/* with a "list" and a "disks" */
bool disks_step(int64_t now);		/* true if something has changed */
bool disks_wait(void);			/* something should soon change */
void disk_open(int i);
void disk_eject(int i);
const char *disk_name(const struct disk *d);
bool disk_can_eject(const struct disk *d);

#endif
