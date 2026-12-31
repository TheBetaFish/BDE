/* SPDX-License-Identifier: 0BSD */
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>

#include <ctype.h>
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include "desk.h"
#include "gate.h"
#include "net.h"
#include "session.h"

/* ---- Root's side ---- */

#ifdef __FreeBSD__

#include <sys/ioctl.h>
#include <sys/pciio.h>
#include <sys/sysctl.h>
#include <sys/wait.h>

#include <net/if.h>
#include <net/if_dl.h>
#include <net/if_types.h>
#include <netinet/in.h>

#include <arpa/inet.h>
#include <ifaddrs.h>

#define SUPPLICANT "/var/run/wpa_supplicant/"
#define OURS "/var/run/bde-wifi"
/* Does what takes long: see bryairBSD's tools/bryair/wifi.sh */
#define HELPER "/usr/libexec/bryair/wifi"

static char wlan[16];			/* the interface, or "" */
static int control = -1;
static int64_t switched;		/* when Wi-Fi was turned on */

/* Joining a network, until it's known how that went */
static struct {
	int id;				/* wpa_supplicant's number, or -1 */
	bool new;			/* it wasn't known before */
	int64_t since;
	char name[SPOT_NAME];
} joining = { .id = -1 };
static enum net_wrong wrong;
static char wrong_name[SPOT_NAME];
static unsigned tries;

static void
control_close(void)
{
	if (control >= 0)
		close(control);
	control = -1;
	unlink(OURS);
}

static bool
control_open(void)
{
	struct sockaddr_un here = { .sun_family = AF_UNIX, .sun_path = OURS };
	struct sockaddr_un there = { .sun_family = AF_UNIX };
	struct timeval soon = { .tv_usec = 400000 };

	if (control >= 0)
		return true;
	snprintf(there.sun_path, sizeof(there.sun_path), SUPPLICANT "%s", wlan);
	control = socket(AF_UNIX, SOCK_DGRAM | SOCK_CLOEXEC, 0);
	if (control < 0)
		return false;
	setsockopt(control, SOL_SOCKET, SO_RCVTIMEO, &soon, sizeof(soon));
	unlink(OURS);
	if (bind(control, (void *)&here, sizeof(here)) < 0 ||
	    chmod(OURS, 0600) < 0 ||
	    connect(control, (void *)&there, sizeof(there)) < 0) {
		control_close();
		return false;
	}
	return true;
}

/* One question to wpa_supplicant, and its answer */
static bool
supplicant(char *back, size_t size, const char *fmt, ...)
{
	char line[256];
	va_list ap;
	ssize_t n;

	va_start(ap, fmt);
	vsnprintf(line, sizeof(line), fmt, ap);
	va_end(ap);
	back[0] = '\0';
	if (!control_open())
		return false;
	/* An answer that came too late isn't the one to this. */
	while (recv(control, back, size - 1, MSG_DONTWAIT) >= 0)
		;
	back[0] = '\0';
	if (send(control, line, strlen(line), 0) < 0) {
		/* It was started again since the last time. */
		control_close();
		if (!control_open() || send(control, line, strlen(line), 0) <
		    0) {
			control_close();
			forget(line, sizeof(line));
			return false;
		}
	}
	forget(line, sizeof(line));
	do
		n = recv(control, back, size - 1, 0);
	while (n < 0 && errno == EINTR);
	if (n < 0) {
		control_close();
		return false;
	}
	back[n] = '\0';
	return strncmp(back, "FAIL", 4) != 0;
}

/* The same when the answer is only OK or not */
#define TELL(...) supplicant((char[64]){ 0 }, 64, __VA_ARGS__)

/* "caf\xc3\xa9" is how wpa_supplicant writes what isn't plain letters. False if
 * it doesn't fit, or has a NUL in it. */
static bool
name_read(char *out, const char *s)
{
	size_t n = 0;

	while (*s != '\0') {
		int c = (unsigned char)*s++;

		if (c == '\\' && *s != '\0') {
			char hex[3] = { 0 };

			c = (unsigned char)*s++;
			if (c == 'x' && isxdigit((unsigned char)s[0]) &&
			    isxdigit((unsigned char)s[1])) {
				memcpy(hex, s, 2);
				c = (int)strtol(hex, NULL, 16);
				s += 2;
			} else
				c = c == 'n' ? '\n' : c == 'r' ? '\r' : c ==
				    't' ? '\t' : c == 'e' ? 27 : c;
		}
		if (c == '\0' || n == SPOT_NAME - 1)
			return false;
		out[n++] = (char)c;
	}
	out[n] = '\0';
	return n > 0;
}

/* The next field up to a tab, with the rest in *s */
static char *
next_field(char **s)
{
	char *field = strsep(s, "\t");

	return field != NULL ? field : (char *)"";
}

struct known {
	int id;
	char name[SPOT_NAME];
	bool refused;
};

static int
known_list(struct known *list, int most)
{
	char back[4096], *s = back, *row;
	int n = 0;

	if (!supplicant(back, sizeof(back), "LIST_NETWORKS"))
		return 0;
	strsep(&s, "\n");		/* the names of the columns */
	while (n < most && (row = strsep(&s, "\n")) != NULL) {
		if (!isdigit((unsigned char)row[0]))
			continue;
		list[n].id = atoi(next_field(&row));
		if (!name_read(list[n].name, next_field(&row)))
			continue;
		next_field(&row);
		list[n].refused = strstr(next_field(&row), "TEMP-DISABLED") !=
		    NULL;
		n++;
	}
	return n;
}

static int
bars_of(int level)
{
	/* In dBm. Some drivers give how far it is above the noise instead. */
	if (level >= 0)
		level -= 95;
	return level >= -60 ? 4 : level >= -70 ? 3 : level >= -80 ? 2 : 1;
}

static int
spot_order(const void *a, const void *b)
{
	const struct net_spot *x = a, *y = b;

	if (x->bars != y->bars)
		return y->bars - x->bars;
	return strcasecmp(x->name, y->name);
}

static void
spots_look(struct net_state *s, const struct known *known, int nknown)
{
	char back[8192], *all = back, *row;

	if (!supplicant(back, sizeof(back), "SCAN_RESULTS"))
		return;
	strsep(&all, "\n");
	while ((row = strsep(&all, "\n")) != NULL) {
		struct net_spot spot = { .name = "" };
		char *flags;
		bool psk;
		int i;

		next_field(&row);
		next_field(&row);
		spot.bars = (uint8_t)bars_of(atoi(next_field(&row)));
		flags = next_field(&row);
		if (row == NULL || !name_read(spot.name, row))
			continue;
		psk = strstr(flags, "PSK") != NULL;
		spot.locked = strstr(flags, "WPA") != NULL || strstr(flags,
		    "RSN") != NULL || strstr(flags, "WEP") != NULL ||
		    strstr(flags, "OWE") != NULL;
		spot.strange = spot.locked && !psk;
		for (i = 0; i < nknown; i++)
			spot.known |= strcmp(known[i].name, spot.name) == 0;
		/* Many have more than one station. */
		for (i = 0; i < s->nspots; i++)
			if (strcmp(s->spots[i].name, spot.name) == 0)
				break;
		if (i == SPOTS)
			continue;
		if (i == s->nspots)
			s->spots[s->nspots++] = spot;
		else if (s->spots[i].bars < spot.bars)
			s->spots[i] = spot;
	}
	qsort(s->spots, (size_t)s->nspots, sizeof(s->spots[0]), spot_order);
}

/* Every network may be used again, not only the one that was chosen. */
static void
join_over(enum net_wrong how)
{
	if (how != NET_FINE && joining.new)
		TELL("REMOVE_NETWORK %d", joining.id);
	TELL("ENABLE_NETWORK all");
	if (how == NET_FINE)
		TELL("SAVE_CONFIG");
	else
		TELL("REASSOCIATE");
	joining.id = -1;
	wrong = how;
	snprintf(wrong_name, sizeof(wrong_name), "%s", joining.name);
	tries++;
}

static void
join(const struct net_ask *a)
{
	struct known known[64];
	int n = known_list(known, 64), id = -1, top = 0, i;
	size_t length = strlen(a->name);
	char back[64], hex[2 * SPOT_NAME + 1];
	uint8_t key[32];

	if (joining.id >= 0)
		join_over(NET_BUSY);
	for (i = 0; i < n; i++) {
		if (strcmp(known[i].name, a->name) == 0)
			id = known[i].id;
		if (supplicant(back, sizeof(back), "GET_NETWORK %d priority",
		    known[i].id) && atoi(back) > top)
			top = atoi(back);
	}
	joining.new = id < 0;
	snprintf(joining.name, sizeof(joining.name), "%s", a->name);
	if (id < 0) {
		if (!supplicant(back, sizeof(back), "ADD_NETWORK") ||
		    !isdigit((unsigned char)back[0])) {
			joining.id = -1;
			wrong = NET_BUSY;
			snprintf(wrong_name, sizeof(wrong_name), "%s", a->name);
			tries++;
			return;
		}
		id = atoi(back);
		for (i = 0; i < (int)length; i++)
			sprintf(hex + i * 2, "%02x", (unsigned char)a->name[i]);
		TELL("SET_NETWORK %d ssid %s", id, hex);
		if (a->other)
			TELL("SET_NETWORK %d scan_ssid 1", id);
	}
	if (a->password[0] != '\0') {
		char text[65];

		/* The password itself isn't kept anywhere. */
		if (strlen(a->password) == 64)
			snprintf(text, sizeof(text), "%.64s", a->password);
		else {
			net_key(a->password, a->name, length, key);
			for (i = 0; i < 32; i++)
				sprintf(text + i * 2, "%02x", key[i]);
			forget(key, sizeof(key));
		}
		TELL("SET_NETWORK %d key_mgmt WPA-PSK", id);
		TELL("SET_NETWORK %d psk %s", id, text);
		forget(text, sizeof(text));
	} else if (joining.new)
		TELL("SET_NETWORK %d key_mgmt NONE", id);
	/* The one that was chosen last is the one to use when there are more. */
	TELL("SET_NETWORK %d priority %d", id, top + 1);
	joining.id = id;
	joining.since = now_ms();
	TELL("SELECT_NETWORK %d", id);
}

/* How is it going? "id" is the one that's connected, or -1. */
static void
join_step(const struct known *known, int n, int id)
{
	int i;

	if (joining.id < 0)
		return;
	if (id == joining.id) {
		join_over(NET_FINE);
		return;
	}
	for (i = 0; i < n; i++)
		if (known[i].id == joining.id && known[i].refused) {
			join_over(NET_PASSWORD);
			return;
		}
	if (now_ms() - joining.since > 30000)
		join_over(NET_FAR);
}

/* One line of what STATUS says */
static bool
status_of(const char *all, const char *name, char *out, size_t size)
{
	size_t n = strlen(name);

	while (all != NULL && *all != '\0') {
		if (strncmp(all, name, n) == 0 && all[n] == '=') {
			snprintf(out, size, "%.*s", (int)strcspn(all + n + 1,
			    "\n"), all + n + 1);
			return true;
		}
		all = strchr(all, '\n');
		all += all != NULL;
	}
	return false;
}

/* Is there something on the PCI bus that calls itself a radio? */
static bool
radio_there(void)
{
	struct pci_match_conf match = { .pc_class = 2, .flags =
	    PCI_GETCONF_MATCH_CLASS };
	struct pci_conf found[16];
	struct pci_conf_io io = { .pat_buf_len = sizeof(match),
	    .num_patterns = 1, .patterns = &match, .match_buf_len =
	    sizeof(found), .matches = found };
	int fd = open("/dev/pci", O_RDWR | O_CLOEXEC);
	unsigned i;
	bool any = false;

	if (fd < 0)
		return false;
	if (ioctl(fd, PCIOCGETCONF, &io) == 0)
		for (i = 0; i < io.num_matches; i++)
			any |= found[i].pc_subclass == 0x80;
	close(fd);
	return any;
}

static bool
address_of(const struct ifaddrs *i, char *out)
{
	const struct sockaddr_in6 *six = (const void *)i->ifa_addr;
	const struct sockaddr_in *four = (const void *)i->ifa_addr;

	if (i->ifa_addr->sa_family == AF_INET && four->sin_addr.s_addr != 0)
		return inet_ntop(AF_INET, &four->sin_addr, out, ADDRESS) !=
		    NULL;
	/* An address of version 4 says more to people, if there are both. */
	if (i->ifa_addr->sa_family == AF_INET6 && out[0] == '\0' &&
	    !IN6_IS_ADDR_LINKLOCAL(&six->sin6_addr))
		return inet_ntop(AF_INET6, &six->sin6_addr, out, ADDRESS) !=
		    NULL;
	return false;
}

/* What's plugged in, and the addresses. This needs no root. */
static void
wires_look(struct net_state *s)
{
	static const char *const others[] = { "wlan", "tap", "bridge", "epair",
	    "vm-", "lagg", "vlan", "usbus" };
	struct ifaddrs *all, *i;
	int w;
	size_t o;

	wlan[0] = '\0';
	if (getifaddrs(&all) < 0)
		return;
	for (i = all; i != NULL; i = i->ifa_next) {
		const struct if_data *data = i->ifa_data;

		if (i->ifa_addr == NULL || i->ifa_addr->sa_family != AF_LINK)
			continue;
		if (strncmp(i->ifa_name, "wlan", 4) == 0 && (wlan[0] == '\0' ||
		    strcmp(i->ifa_name, wlan) < 0))
			snprintf(wlan, sizeof(wlan), "%s", i->ifa_name);
		for (o = 0; o < sizeof(others) / sizeof(*others); o++)
			if (strncmp(i->ifa_name, others[o], strlen(others[o]))
			    == 0)
				break;
		if (o < sizeof(others) / sizeof(*others) || s->nwires == WIRES
		    || data == NULL || data->ifi_type != IFT_ETHER)
			continue;
		snprintf(s->wires[s->nwires].name, sizeof(s->wires[0].name),
		    "%s", i->ifa_name);
		s->wires[s->nwires++].plugged = data->ifi_link_state ==
		    LINK_STATE_UP;
	}
	for (i = all; i != NULL; i = i->ifa_next) {
		if (i->ifa_addr == NULL)
			continue;
		if (wlan[0] != '\0' && strcmp(i->ifa_name, wlan) == 0)
			address_of(i, s->address);
		for (w = 0; w < s->nwires; w++)
			if (strcmp(s->wires[w].name, i->ifa_name) == 0)
				address_of(i, s->wires[w].address);
	}
	freeifaddrs(all);
}

static void
wifi_look(struct net_state *s)
{
	static int64_t looked;
	static bool radio;
	struct known known[64];
	char cards[256] = "", back[4096], text[64];
	size_t size = sizeof(cards) - 1;
	int n, id = -1;

	if (wlan[0] == '\0') {
		control_close();
		joining.id = -1;
		sysctlbyname("net.wlan.devices", cards, &size, NULL, 0);
		if (cards[0] != '\0') {
			s->wifi = switched != 0 && now_ms() - switched < 20000 ?
			    WIFI_STARTING : WIFI_OFF;
			return;
		}
		if (looked == 0 || now_ms() - looked > 10000) {
			radio = radio_there();
			looked = now_ms();
		}
		s->wifi = radio ? WIFI_DRIVER : WIFI_NONE;
		return;
	}
	if (!supplicant(back, sizeof(back), "STATUS")) {
		s->wifi = WIFI_STARTING;
		return;
	}
	s->wifi = WIFI_LOOKING;
	if (status_of(back, "wpa_state", text, sizeof(text))) {
		if (strcmp(text, "COMPLETED") == 0)
			s->wifi = s->address[0] != '\0' ? WIFI_JOINED :
			    WIFI_ADDRESS;
		else if (strstr(text, "HANDSHAKE") != NULL || strncmp(text,
		    "ASSOCIAT", 8) == 0 || strncmp(text, "AUTH", 4) == 0)
			s->wifi = WIFI_JOINING;
	}
	if (s->wifi >= WIFI_JOINING) {
		char name[4 * SPOT_NAME];

		if (!status_of(back, "ssid", name, sizeof(name)) ||
		    !name_read(s->name, name))
			s->name[0] = '\0';
		if (s->wifi > WIFI_JOINING && status_of(back, "id", text,
		    sizeof(text)))
			id = atoi(text);
	}
	n = known_list(known, 64);
	join_step(known, n, id);
	if (joining.id >= 0) {
		s->wifi = WIFI_JOINING;
		snprintf(s->name, sizeof(s->name), "%s", joining.name);
	}
	if (s->wifi < WIFI_ADDRESS)
		s->address[0] = '\0';
	spots_look(s, known, n);
}

/* 0 when it has ended */
static pid_t
help(const char *what)
{
	pid_t pid = fork();

	if (pid == 0) {
		int log = open("/var/log/wifi.log", O_WRONLY | O_CREAT |
		    O_APPEND | O_NOFOLLOW, 0600);
		int none = open("/dev/null", O_RDONLY);

		dup2(none, 0);
		dup2(log >= 0 ? log : none, 1);
		dup2(log >= 0 ? log : none, 2);
		closefrom(3);
		execl(HELPER, "wifi", what, (char *)NULL);
		_exit(127);
	}
	return pid;
}

/* Someone has to wait for the ones that turn it on and off, but not now. */
static void
others(pid_t new)
{
	static pid_t pids[8];
	int i;

	for (i = 0; i < 8; i++) {
		if (pids[i] > 0 && waitpid(pids[i], NULL, WNOHANG) != 0)
			pids[i] = 0;
		if (pids[i] == 0 && new > 0) {
			pids[i] = new;
			new = 0;
		}
	}
}

void
net_serve(struct net_ask *a, struct net_state *s)
{
	static pid_t getting;
	static int got;
	int i, status;

	/* It comes from the user, so nothing says that it's in order. */
	a->name[SPOT_NAME - 1] = a->password[sizeof(a->password) - 1] = '\0';
	for (i = 0; a->password[i] != '\0'; i++)
		if (a->password[i] < ' ' || a->password[i] > '~')
			break;
	memset(s, 0, sizeof(*s));
	wires_look(s);
	switch (a->what) {
	case NET_LOOK:
		break;
	case NET_SCAN:
		if (wlan[0] != '\0' && joining.id < 0)
			TELL("SCAN");
		break;
	case NET_JOIN:
		/* 64 is a key, and that's only digits. */
		if (wlan[0] != '\0' && a->name[0] != '\0' && a->password[i] ==
		    '\0' && (i == 0 || (i >= 8 && i <= 63) || (i == 64 &&
		    strspn(a->password, "0123456789abcdefABCDEF") == 64)))
			join(a);
		break;
	case NET_FORGET:
		if (wlan[0] != '\0') {
			struct known known[64];
			int n = known_list(known, 64);

			if (strcmp(joining.name, a->name) == 0)
				joining.id = -1;
			for (i = 0; i < n; i++)
				if (strcmp(known[i].name, a->name) == 0)
					TELL("REMOVE_NETWORK %d", known[i].id);
			TELL("SAVE_CONFIG");
		}
		break;
	case NET_ON:
		switched = now_ms();
		others(help("on"));
		break;
	case NET_OFF:
		switched = 0;
		control_close();
		others(help("off"));
		break;
	case NET_FIRMWARE:
		if (getting <= 0)
			getting = help("firmware");
		got = 0;
		break;
	}
	forget(a, sizeof(*a));
	others(0);
	if (getting > 0 && waitpid(getting, &status, WNOHANG) == getting) {
		got = WIFEXITED(status) && WEXITSTATUS(status) == 0 ? 1 : 2;
		getting = 0;
	}
	s->getting = getting > 0;
	s->got = got;
	wifi_look(s);
	s->wrong = wrong;
	s->tries = tries;
	memcpy(s->wrong_name, wrong_name, sizeof(wrong_name));
}

#else

void
net_serve(struct net_ask *a, struct net_state *s)
{
	(void)a;
	memset(s, 0, sizeof(*s));
}

#endif

/* ---- The desktop's side ---- */

struct net_state net;
static const char *pretend;		/* a folder with "state", for tests */
static int64_t look_at, scan_at;
static bool watched;
static unsigned tries_seen;
static bool ours;			/* the last try to join began here */

void
net_pretend(const char *folder)
{
	pretend = folder;
}

/* A test's networks: a line for each, such as "spot Home 4 locked", and what's
 * asked for goes to the end of a file. */
static bool
pretend_ask(const struct net_ask *a, struct net_state *s)
{
	static const char *const asks[] = { "look", "scan", "join", "forget",
	    "on", "off", "firmware" };
	char path[PATH_MAX], row[256], word[16], name[64], rest[64];
	int number, n;
	FILE *f;

	if (a->what != NET_LOOK && a->what != NET_SCAN) {
		snprintf(path, sizeof(path), "%s/asked", pretend);
		f = fopen(path, "a");
		if (f != NULL) {
			fprintf(f, "%s [%s] [%s]%s\n", asks[a->what], a->name,
			    a->password, a->other ? " other" : "");
			fclose(f);
		}
	}
	memset(s, 0, sizeof(*s));
	snprintf(path, sizeof(path), "%s/state", pretend);
	f = fopen(path, "r");
	if (f == NULL)
		return false;
	while (fgets(row, sizeof(row), f) != NULL) {
		rest[0] = '\0';
		number = 0;
		n = sscanf(row, "%15s %63s %d %63[^\n]", word, name, &number,
		    rest);
		if (n < 2)
			continue;
		if (strcmp(word, "wifi") == 0) {
			s->wifi = (enum net_wifi)number;
			snprintf(s->name, SPOT_NAME, "%.32s", name);
			snprintf(s->address, ADDRESS, "%.45s", rest);
		} else if (strcmp(word, "wrong") == 0) {
			s->wrong = (enum net_wrong)number;
			snprintf(s->wrong_name, SPOT_NAME, "%.32s", name);
			s->tries = (unsigned)atoi(rest);
		} else if (strcmp(word, "wire") == 0 && s->nwires < WIRES) {
			struct net_wire *w = &s->wires[s->nwires++];

			snprintf(w->name, sizeof(w->name), "%.15s", name);
			snprintf(w->address, ADDRESS, "%.45s", rest);
			w->plugged = number != 0;
		} else if (strcmp(word, "spot") == 0 && s->nspots < SPOTS) {
			struct net_spot *p = &s->spots[s->nspots++];

			snprintf(p->name, SPOT_NAME, "%.32s", name);
			p->bars = (uint8_t)number;
			p->locked = strstr(rest, "locked") != NULL;
			p->known = strstr(rest, "known") != NULL;
			p->strange = strstr(rest, "strange") != NULL;
		}
	}
	fclose(f);
	return true;
}

/* Gives back whether the answer isn't the same as the last one. */
static bool
ask(struct net_ask *a)
{
	struct net_state now;
	bool changed;

	if (pretend != NULL ? !pretend_ask(a, &now) : !session_net(a, &now))
		memset(&now, 0, sizeof(now));
	forget(a, sizeof(*a));
	changed = memcmp(&now, &net, sizeof(now)) != 0;
	net = now;
	return changed;
}

bool
net_here(void)
{
	return net.wifi != WIFI_NONE || net.nwires > 0;
}

void
net_watch(bool on)
{
	if (on && !watched)
		look_at = scan_at = 0;
	watched = on;
}

/* How the last try to join a network went */
static void
result(void)
{
	bool mine = ours;

	tries_seen = net.tries;
	ours = false;
	if (!mine)
		return;
	if (net.wrong == NET_FINE)
		toast("Connected to %s", net.wrong_name);
	else if (net.wrong == NET_PASSWORD)
		wifi_open(net.wrong_name, true);
	else if (net.wrong == NET_FAR)
		toast("%s can't be reached", net.wrong_name);
	else
		toast("%s can't be joined right now", net.wrong_name);
}

bool
net_step(int64_t now)
{
	static bool first = true;
	struct net_ask a = { .what = NET_LOOK };
	bool changed;

	if (now < look_at)
		return false;
	if (watched && now >= scan_at) {
		a.what = NET_SCAN;
		scan_at = now + 15000;
	}
	changed = ask(&a);
	if (first)
		tries_seen = net.tries;
	first = false;
	/* Often when something is about to happen, and else now and then */
	look_at = now + (ours || net.wifi == WIFI_STARTING || net.wifi ==
	    WIFI_JOINING || net.wifi == WIFI_ADDRESS ? 700 : watched ? 1500 :
	    5000);
	if (net.tries != tries_seen)
		result();
	return changed;
}

void
net_do(enum net_what what)
{
	struct net_ask a = { .what = what };

	ask(&a);
	look_at = 0;
}

void
net_join(const char *name, const char *password, bool other)
{
	struct net_ask a = { .what = NET_JOIN, .other = other };

	snprintf(a.name, sizeof(a.name), "%s", name);
	snprintf(a.password, sizeof(a.password), "%s", password);
	tries_seen = net.tries;
	ours = true;
	ask(&a);
	look_at = 0;
}

void
net_forget(const char *name)
{
	struct net_ask a = { .what = NET_FORGET };

	snprintf(a.name, sizeof(a.name), "%s", name);
	ask(&a);
	look_at = 0;
}

const struct net_spot *
net_find(const char *name)
{
	int i;

	for (i = 0; i < net.nspots; i++)
		if (strcmp(net.spots[i].name, name) == 0)
			return &net.spots[i];
	return NULL;
}

void
net_choose(const char *name)
{
	const struct net_spot *p = net_find(name);

	if (p == NULL || (net.wifi >= WIFI_JOINING && strcmp(net.name, name) ==
	    0))
		return;
	if (p->strange)
		ask_open("This kind of network can't be joined yet.", "OK",
		    NULL);
	else if (p->locked && !p->known)
		wifi_open(name, false);
	else
		net_join(name, "", false);
}

const char *
net_words(void)
{
	static char line[SPOT_NAME + 64];
	int i;

	switch (net.wifi) {
	case WIFI_JOINED:
		snprintf(line, sizeof(line), "Connected to %s", net.name);
		return line;
	case WIFI_ADDRESS:
		snprintf(line, sizeof(line), "Getting an address from %s",
		    net.name);
		return line;
	case WIFI_JOINING:
		snprintf(line, sizeof(line), "Connecting to %s", net.name);
		return line;
	default:
		break;
	}
	for (i = 0; i < net.nwires; i++)
		if (net.wires[i].plugged)
			return net.wires[i].address[0] != '\0' ?
			    "Connected with a cable" :
			    "Getting an address by cable";
	switch (net.wifi) {
	case WIFI_DRIVER:
		return "The Wi-Fi card needs firmware";
	case WIFI_OFF:
		return "Wi-Fi is off";
	case WIFI_STARTING:
		return "Starting Wi-Fi";
	default:
		return "Not connected";
	}
}
