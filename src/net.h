/* SPDX-License-Identifier: 0BSD */
/*
 * Networks: Wi-Fi and cables. What needs root is done by the part of the desktop
 * that's still root (see session.h), which asks wpa_supplicant for it.
 */
#ifndef NET_H
#define NET_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>

enum { SPOT_NAME = 33, SPOTS = 40, WIRES = 4, ADDRESS = 46 };

enum net_what { NET_LOOK, NET_SCAN, NET_JOIN, NET_FORGET, NET_ON, NET_OFF,
	NET_FIRMWARE };

/* What root is asked for */
struct net_ask {
	enum net_what what;
	char name[SPOT_NAME];		/* of a Wi-Fi network */
	char password[80];		/* or "" if there's none, or it's known */
	bool other;			/* the network doesn't show itself */
};

struct net_spot {
	char name[SPOT_NAME];
	uint8_t bars;			/* 1 to 4 */
	bool locked;			/* it has a password */
	bool known;			/* joined before */
	bool strange;			/* it's a kind that can't be joined */
};

struct net_wire {
	char name[16], address[ADDRESS];
	bool plugged;
};

enum net_wifi {
	WIFI_NONE,			/* there's no card */
	WIFI_DRIVER,			/* there is, but nothing drives it */
	WIFI_OFF,
	WIFI_STARTING,
	WIFI_LOOKING,			/* not connected */
	WIFI_JOINING,
	WIFI_ADDRESS,			/* joined, but it has no address yet */
	WIFI_JOINED,
};

enum net_wrong { NET_FINE, NET_PASSWORD, NET_FAR, NET_BUSY };

struct net_state {
	enum net_wifi wifi;
	char name[SPOT_NAME], address[ADDRESS];		/* the one in use */
	enum net_wrong wrong;		/* the last try to join one */
	char wrong_name[SPOT_NAME];
	unsigned tries;			/* that have ended so far */
	bool getting;			/* firmware is being installed */
	int got;			/* how that ended: 1 well, 2 not */
	int nwires, nspots;
	struct net_wire wires[WIRES];
	struct net_spot spots[SPOTS];	/* the strongest ones first */
};

/* Root's side. Quick: what takes long goes on by itself. */
void net_serve(struct net_ask *a, struct net_state *s);

/* The desktop's side. Without anything that could be shown there's no sign of
 * it on the bar. */
extern struct net_state net;
bool net_here(void);
void net_pretend(const char *folder);	/* for tests */
/* Look again if it's time to. True if something has changed. */
bool net_step(int64_t now);
void net_watch(bool on);		/* someone is looking at the list */
void net_do(enum net_what what);
void net_join(const char *name, const char *password, bool other);
void net_forget(const char *name);
/* Join it, or first ask for its password */
void net_choose(const char *name);
const struct net_spot *net_find(const char *name);
/* What's going on, in words */
const char *net_words(void);

/* The key that a password becomes, for a network's name (IEEE 802.11i) */
void net_key(const char *password, const char *name, size_t length,
    uint8_t key[32]);

#endif
