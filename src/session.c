/* SPDX-License-Identifier: 0BSD */
/* Logging in, and what the desktop asks of root after that. Each question is one
 * message over a socket, and so is each answer. */
#include <sys/socket.h>

#include <errno.h>
#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "desk.h"
#include "disks.h"
#include "kms.h"
#include "session.h"
#include "update.h"

enum what { ASK_WHO, ASK_DEVICE, ASK_POWER, ASK_RESTART, ASK_CHECK,
	ASK_PASSWORD, ASK_ADD, ASK_NET, ASK_SCREEN, ASK_DRIVER,
	ASK_SCREEN_OURS, ASK_PLACE, ASK_DISK, ASK_UPDATE };

struct ask {
	enum what what;
	int number, manages;
	struct account account;
	char mine[SECRET_SIZE], password[SECRET_SIZE];
	struct net_ask net;
	struct place_ask place;
	char part[24];
};

struct answer {
	bool good;
	struct account account;
	char wrong[160];
	struct net_state net;
	struct driver_state driver;
	struct place_state place;
};

static int link_fd = -1;
static int screen_card = -1;	/* root's own, to hand on */
static bool pretending;
static bool managed;		/* this is root's side, or the login screen */
static struct account who;
static int64_t wrong_at;

/* Whoever guesses has to wait. */
static bool
check(const char *name, const char *password)
{
	int64_t now = now_ms();

	if (wrong_at != 0 && now < wrong_at + 1500)
		usleep((unsigned)(wrong_at + 1500 - now) * 1000);
	if (account_check(name, password)) {
		wrong_at = 0;
		return true;
	}
	wrong_at = now_ms();
	return false;
}

/* What root does about accounts, for a user */
static const char *
account_do(const char *name, const struct ask *a)
{
	bool same;

	if (!check(name, a->mine))
		return "Your password isn't right.";
	if (a->what == ASK_ADD) {
		if (!account_manages(name))
			return "Only those who manage this computer can add "
			    "someone.";
		return account_add(&a->account, a->password, a->manages != 0);
	}
	/* The first account shares its password with root. Those who don't manage
	 * the computer never change root's, even if they know it. */
	same = account_manages(name) && account_check("root", a->mine);
	if (same && account_password("root", a->password) != NULL)
		return "The password can't be changed.";
	return account_password(name, a->password);
}

/* Only root's side makes this, and it's gone when the computer starts. */
#define GOING_DOWN "/var/run/bde.down"

/* Quietly, because the others would be told by writing across their desktop */
static void
power(bool restart)
{
	int fd = open(GOING_DOWN, O_WRONLY | O_CREAT | O_NOFOLLOW | O_CLOEXEC,
	    0644);

	if (fd >= 0)
		close(fd);
	run((char *const[]){ "/sbin/shutdown", restart ? "-r" : "-p", "-q",
	    "now", NULL });
}

/* ---- The desktop's side ---- */

static bool
ask(const struct ask *a, struct answer *back, int *fd)
{
	char room[CMSG_SPACE(sizeof(int))];
	struct iovec iov = { back, sizeof(*back) };
	struct msghdr msg = { .msg_iov = &iov, .msg_iovlen = 1,
	    .msg_control = room, .msg_controllen = sizeof(room) };
	struct cmsghdr *c;
	ssize_t n;

	memset(back, 0, sizeof(*back));
	if (link_fd < 0)
		return false;
	do
		n = send(link_fd, a, sizeof(*a), MSG_NOSIGNAL);
	while (n < 0 && errno == EINTR);
	if (n != (ssize_t)sizeof(*a))
		return false;
	do
		n = recvmsg(link_fd, &msg, MSG_CMSG_CLOEXEC);
	while (n < 0 && errno == EINTR);
	if (n != (ssize_t)sizeof(*back))
		return false;
	c = CMSG_FIRSTHDR(&msg);
	if (c != NULL && c->cmsg_level == SOL_SOCKET && c->cmsg_type ==
	    SCM_RIGHTS && c->cmsg_len == CMSG_LEN(sizeof(int))) {
		int got;

		memcpy(&got, CMSG_DATA(c), sizeof(got));
		if (fd != NULL)
			*fd = got;
		else
			close(got);
	}
	return back->good;
}

void
session_start(void)
{
	const char *number = getenv("BDE_SESSION");
	struct ask a = { .what = ASK_WHO };
	struct answer back;

	if (number == NULL)
		return;
	link_fd = atoi(number);
	unsetenv("BDE_SESSION");	/* apps don't have it */
	fcntl(link_fd, F_SETFD, FD_CLOEXEC);
	if (ask(&a, &back, NULL))
		who = back.account;
	else
		link_fd = -1;
}

void
session_pretend(const char *name)
{
	struct account list[8];
	int i = accounts_list(list, 8);

	pretending = true;
	while (i-- > 0)
		if (strcmp(list[i].name, name) == 0)
			who = list[i];
}

bool
session_here(void)
{
	return link_fd >= 0 || pretending;
}

bool
session_goes_on(void)
{
	return managed || link_fd >= 0;
}

const struct account *
session_who(void)
{
	return &who;
}

int
session_device(int number)
{
	struct ask a = { .what = ASK_DEVICE, .number = number };
	struct answer back;
	int fd = -1;

	ask(&a, &back, &fd);
	return fd;
}

int
session_screen(void)
{
	struct ask a = { .what = ASK_SCREEN };
	struct answer back;
	int fd = -1;

	if (link_fd >= 0)
		ask(&a, &back, &fd);
	else if (managed)
		fd = screen_card < 0 ? -1 : fcntl(screen_card,
		    F_DUPFD_CLOEXEC, 3);
	else
		fd = kms_find();
	return fd;
}

void
session_screen_ours(bool ours)
{
	struct ask a = { .what = ASK_SCREEN_OURS, .number = ours };
	struct answer back;

	if (link_fd >= 0)
		ask(&a, &back, NULL);
}

void
session_power(bool restart)
{
	struct ask a = { .what = restart ? ASK_RESTART : ASK_POWER };
	struct answer back;

	if (link_fd >= 0)
		ask(&a, &back, NULL);
	else if (!pretending && output.real)	/* never from a test */
		power(restart);
}

bool
session_net(struct net_ask *net_ask, struct net_state *state)
{
	struct ask a = { .what = ASK_NET, .net = *net_ask };
	struct answer back;
	bool good = link_fd >= 0;

	if (good)
		good = ask(&a, &back, NULL);
	else if (output.real) {		/* started by hand, and never a test */
		net_serve(&a.net, &back.net);
		good = true;
	}
	forget(&a, sizeof(a));
	if (good)
		*state = back.net;
	return good;
}

bool
session_driver(bool get, struct driver_state *s)
{
	struct ask a = { .what = ASK_DRIVER, .number = get };
	struct answer back;

	if (link_fd >= 0) {
		if (!ask(&a, &back, NULL))
			return false;
		*s = back.driver;
		return true;
	}
	if (!output.real || geteuid() != 0)
		return false;
	driver_serve(get, s);
	return true;
}

bool
session_place(const struct place_ask *place_ask, struct place_state *s)
{
	struct ask a = { .what = ASK_PLACE, .place = *place_ask };
	struct answer back;

	if (link_fd >= 0) {
		if (!ask(&a, &back, NULL))
			return false;
		*s = back.place;
		return true;
	}
	/* The login screen, where nobody is yet who may not */
	if (!output.real && !managed)
		return false;
	place_serve(&a.place, geteuid() == 0, s);
	return true;
}

bool
session_disk(const char *part, bool eject)
{
	struct ask a = { .what = ASK_DISK, .number = eject };
	struct answer back;

	snprintf(a.part, sizeof(a.part), "%s", part);
	return link_fd >= 0 && ask(&a, &back, NULL);
}

bool
session_update(const char *word)
{
	struct ask a = { .what = ASK_UPDATE };
	struct answer back;

	snprintf(a.part, sizeof(a.part), "%s", word);
	return link_fd >= 0 && ask(&a, &back, NULL);
}

static const char *
account_ask(struct ask *a)
{
	static char wrong[160];
	struct answer back;
	const char *said;

	if (pretending) {
		said = account_do(who.name, a);
		forget(a, sizeof(*a));
		return said;
	}
	if (ask(a, &back, NULL))
		wrong[0] = '\0';
	else
		snprintf(wrong, sizeof(wrong), "%s", back.wrong[0] != '\0' ?
		    back.wrong : "That can't be done right now.");
	forget(a, sizeof(*a));
	return wrong[0] != '\0' ? wrong : NULL;
}

bool
session_check(const char *password)
{
	struct ask a = { .what = ASK_CHECK };
	struct answer back;
	bool good;

	if (pretending)
		return check(who.name, password);
	snprintf(a.mine, sizeof(a.mine), "%s", password);
	good = ask(&a, &back, NULL);
	forget(&a, sizeof(a));
	return good;
}

const char *
session_password(const char *old, const char *password)
{
	struct ask a = { .what = ASK_PASSWORD };

	snprintf(a.mine, sizeof(a.mine), "%s", old);
	snprintf(a.password, sizeof(a.password), "%s", password);
	return account_ask(&a);
}

const char *
session_add(const char *mine, const struct account *account,
    const char *password, bool manages)
{
	struct ask a = { .what = ASK_ADD, .account = *account,
	    .manages = manages };

	snprintf(a.mine, sizeof(a.mine), "%s", mine);
	snprintf(a.password, sizeof(a.password), "%s", password);
	return account_ask(&a);
}

#ifdef __FreeBSD__

/* ---- Root's side ---- */

#include <sys/param.h>
#include <sys/consio.h>
#include <sys/ioctl.h>
#include <sys/kbio.h>
#include <sys/procctl.h>
#include <sys/stat.h>
#include <sys/sysctl.h>
#include <sys/time.h>
#include <sys/wait.h>

#include <dev/evdev/input.h>

#include <login_cap.h>
#include <pwd.h>
#include <signal.h>
#include <termios.h>
#include <utmpx.h>

#pragma comment(lib, "util")

enum { DEVICES = 64 };

static char tty_path[32];
static int given[DEVICES];	/* devices that the user has open */
static volatile sig_atomic_t ended;

static void
on_end(int sig)
{
	(void)sig;
	ended = 1;
}

static void
say(const char *what)
{
	fprintf(stderr, "bryair-desktop: %s: %s\n", what, strerror(errno));
}

static void
answer(int fd, const struct answer *a, int device)
{
	char room[CMSG_SPACE(sizeof(int))] = { 0 };
	struct iovec iov = { (void *)a, sizeof(*a) };
	struct msghdr msg = { .msg_iov = &iov, .msg_iovlen = 1 };

	if (device >= 0) {
		struct cmsghdr *c;

		msg.msg_control = room;
		msg.msg_controllen = sizeof(room);
		c = CMSG_FIRSTHDR(&msg);
		c->cmsg_level = SOL_SOCKET;
		c->cmsg_type = SCM_RIGHTS;
		c->cmsg_len = CMSG_LEN(sizeof(int));
		memcpy(CMSG_DATA(c), &device, sizeof(device));
	}
	if (sendmsg(fd, &msg, MSG_NOSIGNAL) < 0)
		say("answering the desktop");
}

/* Nobody who still has it open can read it after this. */
/* Each one that draws opens the graphics card anew, so that nothing of one user's
 * is left for the next. The picture stays on the screen for as long as the last
 * one is open, and that's until the one after. */
static void
screen_next(void)
{
	static int last = -1;

	if (last >= 0)
		close(last);
	last = screen_card;
	screen_card = kms_find();
	if (last >= 0)
		kms_take(last);
	if (screen_card >= 0)
		kms_give(screen_card);
}

static void
device_take(int number)
{
	if (given[number] < 0)
		return;
	ioctl(given[number], EVIOCREVOKE, 0);
	close(given[number]);
	given[number] = -1;
}

static void
serve_one(int fd, const struct account *user, struct ask *a)
{
	struct answer back = { .account = *user };
	const char *wrong = NULL;
	char path[32];
	int device = -1;

	/* It comes from the user, so nothing says that it's in order. */
	a->account.name[NAME_SIZE - 1] = a->account.full[FULL_SIZE - 1] = '\0';
	a->place.value[ZONE_NAME - 1] = '\0';
	a->part[sizeof(a->part) - 1] = '\0';
	a->mine[SECRET_SIZE - 1] = a->password[SECRET_SIZE - 1] = '\0';
	switch (a->what) {
	case ASK_WHO:
		break;
	case ASK_DEVICE:
		if (a->number < 0 || a->number >= DEVICES) {
			wrong = "There is no such device.";
			break;
		}
		device_take(a->number);
		snprintf(path, sizeof(path), "/dev/input/event%d", a->number);
		device = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
		if (device < 0)
			wrong = strerror(errno);
		given[a->number] = device;
		break;
	case ASK_POWER:
	case ASK_RESTART:
		power(a->what == ASK_RESTART);
		break;
	case ASK_CHECK:
		if (!check(user->name, a->mine))
			wrong = "Your password isn't right.";
		break;
	case ASK_PASSWORD:
	case ASK_ADD:
		wrong = account_do(user->name, a);
		break;
	case ASK_SCREEN:
		screen_next();
		device = screen_card;
		if (device < 0)
			wrong = "There is no graphics card with a driver.";
		break;
	case ASK_SCREEN_OURS:
		if (screen_card >= 0)
			(a->number ? kms_give : kms_take)(screen_card);
		break;
	case ASK_NET:
		net_serve(&a->net, &back.net);
		break;
	case ASK_DRIVER:
		driver_serve(a->number == 1 && account_manages(user->name),
		    &back.driver);
		break;
	case ASK_PLACE:
		place_serve(&a->place, account_manages(user->name),
		    &back.place);
		break;
	case ASK_DISK:
		if (!disks_serve(user->name, a->part, a->number != 0))
			wrong = "That isn't possible right now.";
		break;
	case ASK_UPDATE:
		a->part[sizeof(a->part) - 1] = '\0';
		if (!account_manages(user->name) || !update_serve(a->part))
			wrong = "That isn't possible right now.";
		break;
	default:
		wrong = "That isn't known here.";
	}
	forget(a, sizeof(*a));
	back.good = wrong == NULL;
	if (wrong != NULL)
		snprintf(back.wrong, sizeof(back.wrong), "%s", wrong);
	answer(fd, &back, device);
}

/* What's in "who" and "last" */
static void
note_login(const char *name, pid_t pid, bool in)
{
	struct utmpx ut = { .ut_type = in ? USER_PROCESS : DEAD_PROCESS,
	    .ut_pid = pid };
	struct timeval tv;

	gettimeofday(&tv, NULL);
	ut.ut_tv = tv;
	snprintf(ut.ut_line, sizeof(ut.ut_line), "%s", tty_path + 5);
	snprintf(ut.ut_id, sizeof(ut.ut_id), "%s", tty_path + 8);
	if (in)
		snprintf(ut.ut_user, sizeof(ut.ut_user), "%s", name);
	pututxline(&ut);
}

/* In the new process: become the user, and start the desktop. */
static _Noreturn void
session_begin(const char *program, struct passwd *pw, int fd)
{
	static char *none[] = { NULL };
	extern char **environ;
	char text[MAXPATHLEN];
	int tty, log;

	setsid();
	signal(SIGTERM, SIG_DFL);
	signal(SIGINT, SIG_DFL);
	signal(SIGPIPE, SIG_DFL);
	tty = open(tty_path, O_RDWR | O_NOCTTY);
	if (tty < 0) {
		say(tty_path);
		_exit(1);
	}
	environ = none;
	setenv("LANG", "C.UTF-8", 1);
	setenv("TERM", "xterm", 1);
	setenv("PATH", "/sbin:/bin:/usr/sbin:/usr/bin:/usr/local/sbin:"
	    "/usr/local/bin", 1);
	setenv("HOME", pw->pw_dir, 1);
	setenv("SHELL", pw->pw_shell[0] != '\0' ? pw->pw_shell : "/bin/sh", 1);
	setenv("USER", pw->pw_name, 1);
	setenv("LOGNAME", pw->pw_name, 1);
	snprintf(text, sizeof(text), "/var/run/user/%u", (unsigned)pw->pw_uid);
	if ((mkdir("/var/run/user", 0755) == 0 || errno == EEXIST) &&
	    (mkdir(text, 0700) == 0 || errno == EEXIST) &&
	    lchown(text, pw->pw_uid, pw->pw_gid) == 0)
		setenv("XDG_RUNTIME_DIR", text, 1);
	snprintf(text, sizeof(text), "%d", fd);
	setenv("BDE_SESSION", text, 1);
	fcntl(fd, F_SETFD, 0);
	if (setusercontext(NULL, pw, pw->pw_uid, LOGIN_SETALL) != 0 ||
	    getuid() != pw->pw_uid || geteuid() != pw->pw_uid) {
		say("becoming the user");
		_exit(1);
	}
	if (chdir(pw->pw_dir) < 0 && chdir("/") < 0)
		_exit(1);
	dup2(tty, 0);
	if (tty > 2)
		close(tty);
	/* The user opens this, not root. */
	snprintf(text, sizeof(text), "/var/run/user/%u/desktop.log",
	    (unsigned)getuid());
	log = open(text, O_WRONLY | O_CREAT | O_TRUNC | O_NOFOLLOW, 0600);
	if (log < 0)
		log = open("/dev/null", O_WRONLY);
	dup2(log, 1);
	dup2(log, 2);
	if (log > 2)
		close(log);
	execl(program, program, (char *)NULL);
	_exit(127);
}

/* The console belongs to the user as long as they're here. */
static void
tty_give(uid_t uid, gid_t gid)
{
	struct vt_mode mode = { .mode = VT_AUTO };
	int fd;

	/* If it wasn't left in good order. The picture stays there, so that
	 * who draws next can begin with it. */
	ioctl(0, KDSETMODE, KD_GRAPHICS);
	ioctl(0, KDSKBMODE, K_XLATE);
	ioctl(0, VT_SETMODE, &mode);
	/* Whoever still has it open can't draw on it or read it any more. */
	if (revoke(tty_path) < 0)
		say(tty_path);
	if (chown(tty_path, uid, gid) < 0 || chmod(tty_path, 0600) < 0)
		say(tty_path);
	fd = open(tty_path, O_RDWR | O_NOCTTY | O_CLOEXEC);
	if (fd > 0) {
		dup2(fd, 0);
		close(fd);
	}
}

/* Everything that was started in the session ends with it. */
static void
session_clean(void)
{
	struct procctl_reaper_kill all = { .rk_sig = SIGTERM };
	int i;

	procctl(P_PID, getpid(), PROC_REAP_KILL, &all);
	for (i = 0; i < 30; i++) {
		while (waitpid(-1, NULL, WNOHANG) > 0)
			;
		if (waitpid(-1, NULL, WNOHANG) < 0 && errno == ECHILD)
			return;
		usleep(50000);
	}
	all.rk_sig = SIGKILL;
	procctl(P_PID, getpid(), PROC_REAP_KILL, &all);
	while (waitpid(-1, NULL, 0) > 0)
		;
}

static void
session_run(const char *program, const char *name)
{
	struct passwd *pw = getpwnam(name);
	struct account user = { .name = "" };
	struct timeval soon = { .tv_sec = 1 };
	int pair[2], i, status;
	time_t began = time(NULL);
	struct ask a;
	ssize_t n;
	pid_t pid;

	if (pw == NULL || pw->pw_uid == 0 || socketpair(AF_UNIX,
	    SOCK_SEQPACKET | SOCK_CLOEXEC, 0, pair) < 0) {
		say(name);
		return;
	}
	snprintf(user.name, sizeof(user.name), "%s", pw->pw_name);
	snprintf(user.full, sizeof(user.full), "%.*s", (int)strcspn(
	    pw->pw_gecos, ","), pw->pw_gecos);
	if (user.full[0] == '\0')
		snprintf(user.full, sizeof(user.full), "%s", user.name);
	account_hears(user.name);
	tty_give(pw->pw_uid, pw->pw_gid);
	pid = fork();
	if (pid == 0)
		session_begin(program, pw, pair[1]);
	close(pair[1]);
	if (pid > 0) {
		note_login(user.name, pid, true);
		setsockopt(pair[0], SOL_SOCKET, SO_RCVTIMEO, &soon,
		    sizeof(soon));
		/* It ends when the desktop does, which closes its end. An app
		 * can't have one. */
		while (!ended) {
			n = recv(pair[0], &a, sizeof(a), 0);
			if (n == (ssize_t)sizeof(a))
				serve_one(pair[0], &user, &a);
			else if (n >= 0 || (errno != EAGAIN && errno != EINTR))
				break;
			if (waitpid(pid, &status, WNOHANG) == pid)
				break;
			if (began != 0 && time(NULL) - began >= 20) {
				driver_worked();
				update_worked();
				began = 0;
			}
		}
		if (ended) {
			kill(pid, SIGTERM);
			for (i = 0; i < 40 && waitpid(pid, &status, WNOHANG) ==
			    0; i++)
				usleep(50000);
		}
		note_login(user.name, pid, false);
	}
	close(pair[0]);
	session_clean();
	disks_end();
	for (i = 0; i < DEVICES; i++)
		device_take(i);
	tty_give(0, 0);
}

/* Ask who it is, in a process of its own. */
static bool
login_run(const char *(*login)(void), char *name, size_t size)
{
	int out[2], status = 1;
	const char *who_it_is;
	ssize_t n;
	pid_t pid;

	name[0] = '\0';
	if (pipe2(out, O_CLOEXEC) < 0)
		return false;
	pid = fork();
	if (pid == 0) {
		signal(SIGTERM, SIG_DFL);
		who_it_is = login();
		if (who_it_is != NULL && write(out[1], who_it_is,
		    strlen(who_it_is)) < 0)
			exit(1);
		exit(0);
	}
	close(out[1]);
	while ((n = read(out[0], name, size - 1)) < 0 && errno == EINTR &&
	    !ended)
		;
	name[n > 0 ? n : 0] = '\0';
	close(out[0]);
	if (pid > 0 && ended)
		kill(pid, SIGTERM);
	while (pid > 0 && waitpid(pid, &status, 0) < 0 && errno == EINTR)
		if (ended)
			kill(pid, SIGTERM);
	return pid > 0 && WIFEXITED(status) && WEXITSTATUS(status) == 0;
}

int
session_manage(const char *program, const char *(*login)(void))
{
	struct sigaction sa = { .sa_handler = on_end };
	int number, before = 0, i, status = 0, logo = 1;
	char name[NAME_SIZE];

	if (geteuid() != 0 || program[0] != '/')
		die("only the system can start the login screen");
	if (ioctl(0, VT_GETINDEX, &number) < 0)
		die("the login screen needs a console");
	snprintf(tty_path, sizeof(tty_path), "/dev/ttyv%x", number - 1);
	for (i = 0; i < DEVICES; i++)
		given[i] = -1;
	unlink(GOING_DOWN);
	/* What the session leaves behind becomes ours, to be ended. */
	procctl(P_PID, getpid(), PROC_REAP_ACQUIRE, NULL);
	signal(SIGCHLD, SIG_DFL);
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGINT, &sa, NULL);
	ioctl(0, VT_GETACTIVE, &before);
	managed = true;
	ioctl(0, KDSETMODE, KD_GRAPHICS);
	ioctl(0, VT_ACTIVATE, number);
	ioctl(0, VT_WAITACTIVE, number);
	while (!ended) {
		tty_give(0, 0);
		screen_next();
		if (!login_run(login, name, sizeof(name))) {
			status = ended ? 0 : 1;
			break;
		}
		if (name[0] != '\0')
			session_run(program, name);
	}
	/* When the computer is going down, the logo is there until the end. */
	if (access(GOING_DOWN, F_OK) == 0 && sysctlbyname("kern.vt.splash",
	    NULL, NULL, &logo, sizeof(logo)) == 0)
		return status;
	ioctl(0, KDSETMODE, KD_TEXT);
	if (before > 0 && before != number)
		ioctl(0, VT_ACTIVATE, before);
	return status;
}

#else

int
session_manage(const char *program, const char *(*login)(void))
{
	(void)program;
	(void)login;
	die("the login screen is only for bryairBSD");
	return 1;
}

#endif
