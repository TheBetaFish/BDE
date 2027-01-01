/* SPDX-License-Identifier: 0BSD */
/*
 * On bryairBSD the desktop runs as the user who logged in, and a part of it
 * that's still root waits for the few things that only root can do: opening
 * keyboards and mice, turning the computer off, and what's about accounts.
 */
#ifndef SESSION_H
#define SESSION_H

#include "accounts.h"
#include "driver.h"
#include "net.h"
#include "place.h"

/* From the desktop's side */
void session_start(void);
void session_pretend(const char *name);		/* for tests */
bool session_here(void);
/* Does the screen go from this to the login screen or the desktop? */
bool session_goes_on(void);
const struct account *session_who(void);
int session_device(int number);		/* /dev/input/eventN, or -1 */
int session_screen(void);		/* for kms_start, or -1 */
/* Only root may give the card's screen to the text console, or take it back. */
void session_screen_ours(bool ours);
void session_power(bool restart);
bool session_update(const char *word);
/* What root does about networks. False if there is nobody to ask. */
bool session_net(struct net_ask *a, struct net_state *s);
/* The same about the graphics card's driver, which those who manage the
 * computer can also get */
bool session_driver(bool get, struct driver_state *s);
/* The time zone and the login screen's keyboard */
bool session_place(const struct place_ask *a, struct place_state *s);
/* Opens a USB stick, or ejects it */
bool session_disk(const char *part, bool eject);
/* Is this the user's password? After a wrong one, the next answer is slow. */
bool session_check(const char *password);
/* What went wrong with these, or NULL */
const char *session_password(const char *old, const char *password);
const char *session_add(const char *mine, const struct account *a,
    const char *password, bool manages);

/* The part that's root. "login" shows the login screen and gives back who it
 * is, or NULL. It's called in a process of its own. */
int session_manage(const char *program, const char *(*login)(void));

#endif
