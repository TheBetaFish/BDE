/* SPDX-License-Identifier: 0BSD */
/*
 * Who gets in: making the first account, logging in, and the locked screen.
 * While the gate is shut, desk.c draws only the background and this, and all keys
 * and the mouse come here.
 */
#ifndef GATE_H
#define GATE_H

#include "desk.h"

enum gate { GATE_OPEN, GATE_LOGIN, GATE_LOCK };

bool gate_shut(void);
/* desk_gate() is what shuts it. When someone may go on, "open" is called. */
void gate_begin(enum gate how, void (*open)(const char *name));
void gate_resized(void);
void gate_key(const struct key *k);
void gate_mouse(const struct mouse *m);
void gate_wheel(float steps);
bool gate_needs_paint(void);
void gate_paint(void);
void gate_draw(struct surface *s);
/* What time it is may have changed. Gives back how long to wait. */
int gate_step(void);

/* Small windows about accounts */
void password_open(void);
void person_open(void);
/* Ask for the password of a Wi-Fi network. again: the last one was wrong. */
void wifi_open(const char *name, bool again);
/* Join one that doesn't show itself */
void wifi_other_open(void);

#endif
