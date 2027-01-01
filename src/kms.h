/* SPDX-License-Identifier: 0BSD */
/*
 * A screen that belongs to a graphics card, through what the kernel calls DRM
 * and KMS. bryairBSD and Linux both have it, once there's a driver for the card.
 *
 * There are two pictures in the card's memory. One is shown while the next one
 * is made in the other, and the card changes over when a new picture begins on
 * the screen, so nobody ever sees half of one. The card draws straight into them
 * if there's Vulkan for it, and otherwise they're copied there.
 */
#ifndef KMS_H
#define KMS_H

#include <stdbool.h>

#include "gfx.h"

/* The first card that has a screen, or -1. It has to be root who opens it. */
int kms_find(void);

/* Uses the card and its screen from here on. The file is this one's then. */
bool kms_start(int fd, int *w, int *h);
void kms_arrange(void);		/* as the settings say now */
bool kms_look(void);		/* for other screens, which then are used */
void kms_buffers(void);		/* again, as the drawing side has changed */
bool kms_ready(void);
void kms_present(struct surface *s, const struct rect *r, int n);
int kms_fd(void);
void kms_events(void);
int kms_timeout(void);		/* how long until kms_events is due anyway */
/* Someone else has the screen for now, and it's ours again. */
void kms_away(void);
void kms_back(void);
void kms_stop(bool goes_on);	/* does the next picture come from us, too? */

/* For root, who gives the screen to one user after the other */
void kms_take(int fd);		/* its programs can't change the screen now */
void kms_give(int fd);

#endif
