/* SPDX-License-Identifier: 0BSD */
/* The real screen on bryairBSD: the console's framebuffer, and the mice and
 * keyboards that the kernel offers as /dev/input/event*. */
#include "desk.h"
#include "kms.h"
#include "session.h"

#ifdef __FreeBSD__

#include <sys/param.h>
#include <sys/consio.h>
#include <sys/fbio.h>
#include <sys/ioctl.h>
#include <sys/kbio.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <sys/sysctl.h>

#include <dev/evdev/input.h>

#include <errno.h>
#include <limits.h>
#include <fcntl.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <termios.h>
#include <unistd.h>

enum { MAXDEVICES = 48, NAMES = 64 };

static int tty = -1;
static int came_from;		/* the console that was shown before, or 0 */
static struct termios old_termios;
static bool changed;
static uint8_t *fb;
static size_t fb_size;
static unsigned fb_stride;
static int shift_red = 16, shift_green = 8, shift_blue;
static bool visible = true;
static bool on_card;		/* the screen is a graphics card's: see kms.h */
static volatile sig_atomic_t switch_away, switch_back, ended;

/* While Alt is held for switching to another console and back, the console has
 * to see it being let go. Otherwise the kernel believes that it's still held
 * when we end, and nothing can be typed. So we only take the keyboard after. */
static bool alt_held[2], keyboard_taken;
static int64_t keyboard_at;
/* The console may still have been drawing when we took the screen. */
static int64_t redraw_at;

static struct device {
	int fd;
	int number;		/* of /dev/input/eventN */
	bool absolute, skip;
	int min[2], max[2];
	float at[2];		/* 0 to 1 */
	float dx, dy;
	bool moved;
} devices[MAXDEVICES];
static int ndevices;
static int64_t rescan_at;

static void
on_signal(int sig)
{
	if (sig == SIGUSR1)
		switch_away = 1;
	else if (sig == SIGUSR2)
		switch_back = 1;
	else
		ended = 1;
}

/* The console draws whatever is written to it on top of our picture. So while
 * it's ours, what we and the apps have to say goes to a file. */
static int said_before[2] = { -1, -1 };
static char log_path[PATH_MAX];

static void
log_begin(void)
{
	int fd, i;

	snprintf(log_path, sizeof(log_path), "%s/.cache", home_folder());
	mkdir(log_path, 0700);
	snprintf(log_path, sizeof(log_path), "%s/.cache/bryair-desktop.log",
	    home_folder());
	fd = open(log_path, O_WRONLY | O_CREAT | O_TRUNC | O_APPEND | O_CLOEXEC,
	    0600);
	if (fd < 0)
		fd = open("/dev/null", O_WRONLY | O_CLOEXEC);
	if (fd < 0)
		return;
	fflush(stdout);
	for (i = 0; i < 2; i++)
		if (isatty(i + 1)) {
			said_before[i] = fcntl(i + 1, F_DUPFD_CLOEXEC, 3);
			dup2(fd, i + 1);
		}
	close(fd);
}

static void
log_end(void)
{
	static const char here[] = "bryair-desktop: messages are in ";
	struct stat st;
	int i;

	if (said_before[1] >= 0 && fstat(2, &st) == 0 && S_ISREG(st.st_mode) &&
	    st.st_size > 0 && (write(said_before[1], here, sizeof(here) - 1) <
	    0 || write(said_before[1], log_path, strlen(log_path)) < 0 ||
	    write(said_before[1], "\n", 1) < 0))
		;	/* nobody to tell */
	for (i = 0; i < 2; i++)
		if (said_before[i] >= 0) {
			dup2(said_before[i], i + 1);
			close(said_before[i]);
			said_before[i] = -1;
		}
}

/* Give the console back. Also called when something went badly wrong, so it
 * keeps to calls that are safe then. */
static void
console_restore(void)
{
	struct vt_mode mode = { .mode = VT_AUTO };

	if (!changed)
		return;
	changed = false;
	if (on_card)
		kms_stop(session_goes_on());
	if (!session_goes_on())
		ioctl(tty, KDSETMODE, KD_TEXT);
	ioctl(tty, KDSKBMODE, K_XLATE);
	ioctl(tty, VT_SETMODE, &mode);
	tcsetattr(tty, TCSAFLUSH, &old_termios);
	log_end();
}

static void
on_crash(int sig)
{
	console_restore();
	signal(sig, SIG_DFL);
	raise(sig);
}

static bool
has_bit(const uint8_t *bits, int bit)
{
	return bits[bit / 8] >> (bit % 8) & 1;
}

static void
device_open(int number)
{
	uint8_t types[EV_CNT / 8 + 1] = { 0 }, keys[KEY_CNT / 8 + 1] = { 0 };
	uint8_t abs[ABS_CNT / 8 + 1] = { 0 };
	struct device d = { .number = number };
	char path[32];
	int i;

	if (ndevices == MAXDEVICES)
		return;
	snprintf(path, sizeof(path), "/dev/input/event%d", number);
	if (session_here()) {
		if (access(path, F_OK) < 0)
			return;
		d.fd = session_device(number);
	} else
		d.fd = open(path, O_RDONLY | O_NONBLOCK | O_CLOEXEC);
	if (d.fd < 0)
		return;
	ioctl(d.fd, EVIOCGBIT(0, sizeof(types)), types);
	ioctl(d.fd, EVIOCGBIT(EV_KEY, sizeof(keys)), keys);
	if (has_bit(types, EV_ABS))
		ioctl(d.fd, EVIOCGBIT(EV_ABS, sizeof(abs)), abs);
	if (has_bit(abs, ABS_X) && has_bit(abs, ABS_Y)) {
		/* A tablet, such as a virtual machine's, says where the
		 * pointer is. Touchpads need more than this. */
		d.skip = has_bit(keys, BTN_TOOL_FINGER);
		d.absolute = true;
		for (i = 0; i < 2; i++) {
			struct input_absinfo info;

			if (ioctl(d.fd, EVIOCGABS(ABS_X + i), &info) < 0 ||
			    info.maximum <= info.minimum)
				d.skip = true;
			else {
				d.min[i] = info.minimum;
				d.max[i] = info.maximum;
			}
		}
	}
	devices[ndevices++] = d;
}

static void
device_scan(void)
{
	int number, i;

	for (number = 0; number < NAMES; number++) {
		for (i = 0; i < ndevices; i++)
			if (devices[i].number == number)
				break;
		if (i == ndevices)
			device_open(number);
	}
	rescan_at = now_ms() + 2000;
}

static void
device_event(struct device *d, const struct input_event *e)
{
	static bool ctrl;
	bool alt = alt_held[0];

	if (e->type == EV_KEY && (e->code == KEY_LEFTALT ||
	    e->code == KEY_RIGHTALT)) {
		alt_held[e->code == KEY_RIGHTALT] = e->value != 0;
		keyboard_at = now_ms() + 50;
	}
	if (!visible || d->skip)
		return;
	if (e->type == EV_KEY && e->value != 2) {
		if (e->code == KEY_LEFTCTRL)
			ctrl = e->value;
		/* Ctrl+Alt+F1 and so on go to the other consoles. */
		if (ctrl && alt && e->value == 1 && e->code >= KEY_F1 &&
		    e->code <= KEY_F10) {
			ctrl = false;
			ioctl(tty, VT_ACTIVATE, e->code - KEY_F1 + 1);
			return;
		}
		if (e->code == BTN_TOUCH)
			input_button(BTN_LEFT, e->value);
		else if (e->code >= BTN_MISC)
			input_button(e->code, e->value);
		else
			input_key(e->code, e->value);
	} else if (e->type == EV_REL) {
		if (e->code == REL_X)
			d->dx += e->value;
		else if (e->code == REL_Y)
			d->dy += e->value;
		else if (e->code == REL_WHEEL)
			input_wheel(e->value);
	} else if (e->type == EV_ABS && d->absolute && e->code <= ABS_Y) {
		int i = e->code - ABS_X;

		d->at[i] = (float)(e->value - d->min[i]) /
		    (d->max[i] - d->min[i]);
		d->moved = true;
	}
	if (d->moved && e->type != EV_ABS) {
		input_at(d->at[0] * (output.w - 1), d->at[1] * (output.h - 1));
		d->moved = false;
	}
	if (e->type == EV_SYN && (d->dx != 0 || d->dy != 0)) {
		input_move(d->dx, d->dy);
		d->dx = d->dy = 0;
	}
}

static bool
device_read(struct device *d)
{
	struct input_event e[64];
	ssize_t n;
	int i;

	while ((n = read(d->fd, e, sizeof(e))) > 0)
		for (i = 0; i < (int)(n / sizeof(*e)); i++)
			device_event(d, &e[i]);
	return n < 0 && (errno == EAGAIN || errno == EINTR);
}

static int
console_fds(struct pollfd *fds, int room)
{
	int i;

	for (i = 0; i < ndevices && i < room - 2; i++)
		fds[i] = (struct pollfd){ devices[i].fd, POLLIN, 0 };
	fds[i++] = (struct pollfd){ tty, POLLIN, 0 };
	if (on_card)
		fds[i++] = (struct pollfd){ kms_fd(), POLLIN, 0 };
	return i;
}

static void
console_dispatch(struct pollfd *fds, int n)
{
	int i;

	if (ended)
		desk_end();
	if (switch_away) {
		switch_away = 0;
		visible = false;
		if (on_card) {
			kms_away();
			session_screen_ours(false);
		}
		input_lost();
		ioctl(tty, KDSKBMODE, K_XLATE);
		keyboard_taken = false;
		ioctl(tty, VT_RELDISP, VT_TRUE);
	}
	if (switch_back) {
		switch_back = 0;
		ioctl(tty, VT_RELDISP, VT_ACKACQ);
		if (on_card) {
			session_screen_ours(true);
			kms_back();
		}
		visible = true;
		keyboard_at = now_ms() + 50;
		redraw_at = now_ms() + 100;
		output_redraw();
	}
	if (redraw_at != 0 && now_ms() >= redraw_at) {
		redraw_at = 0;
		output_redraw();
	}
	if (visible && !keyboard_taken && !alt_held[0] && !alt_held[1] &&
	    now_ms() >= keyboard_at) {
		ioctl(tty, KDSKBMODE, K_CODE);
		keyboard_taken = true;
	}
	if (on_card && (fds[--n].revents != 0 || kms_timeout() == 0))
		kms_events();
	/* The console gets every key as well. Nobody is to see those. */
	if (fds[n - 1].revents != 0)
		tcflush(tty, TCIFLUSH);
	for (i = n - 2; i >= 0; i--)
		if (fds[i].revents != 0 && !device_read(&devices[i])) {
			/* It was unplugged. */
			close(devices[i].fd);
			devices[i] = devices[--ndevices];
			input_lost();
		}
	if (now_ms() >= rescan_at)
		device_scan();
}

static int
console_timeout(void)
{
	return (visible && !keyboard_taken) || redraw_at != 0 ? 20 :
	    on_card ? kms_timeout() : -1;
}

static bool
console_ready(void)
{
	return visible && (!on_card || kms_ready());
}

static void
console_present(struct surface *s, const struct rect *r, int n)
{
	bool plain = shift_red == 16 && shift_green == 8 && shift_blue == 0;
	int x, y;

	for (; n > 0; n--, r++) {
		for (y = r->y; y < r->y + r->h; y++) {
			uint32_t *from = s->px + (size_t)y * s->stride + r->x;
			uint32_t *to = (uint32_t *)(void *)(fb +
			    (size_t)y * fb_stride) + r->x;

			if (plain) {
				memcpy(to, from, r->w * sizeof(*to));
				continue;
			}
			for (x = 0; x < r->w; x++)
				to[x] = (from[x] >> 16 & 255) << shift_red |
				    (from[x] >> 8 & 255) << shift_green |
				    (from[x] & 255) << shift_blue;
		}
	}
}

static void
console_close(void)
{
	console_restore();
}

static void
console_go_back(void)
{
	ioctl(tty, VT_ACTIVATE, came_from);
}

/* From here on, the system doesn't write on this console's screen. */
static void
console_hold(void)
{
	if (changed)
		return;
	tcgetattr(tty, &old_termios);
	changed = true;
	atexit(console_restore);
	ioctl(tty, KDSETMODE, KD_GRAPHICS);
}

/* Is the logo there, which the boot loader and the kernel show? */
static bool
logo_there(void)
{
	int there = 0;
	size_t size = sizeof(there);

	return sysctlbyname("kern.vt.splash", &there, &size, NULL, 0) == 0 &&
	    there != 0;
}

/* The desktop begins with what was on the screen, so that one becomes the other. */
static struct surface *
console_look(int w, int h)
{
	struct surface *s = surface_new(w, h);
	int x, y;

	for (y = 0; s != NULL && y < h; y++) {
		const uint32_t *from = (const uint32_t *)(const void *)(fb +
		    (size_t)y * fb_stride);
		uint32_t *to = s->px + (size_t)y * s->stride;

		memcpy(to, from, w * sizeof(*to));
		for (x = 0; x < w; x++)
			to[x] = 0xff000000 | (to[x] >> shift_red & 255) << 16 |
			    (to[x] >> shift_green & 255) << 8 |
			    (to[x] >> shift_blue & 255);
	}
	return s;
}

/* Use the console that we were started from, or else a free one, and show it. */
static void
console_find(bool keep)
{
	char path[32];
	int number, before = 0, dev;

	if (ioctl(0, VT_GETINDEX, &number) == 0) {
		tty = fcntl(0, F_DUPFD_CLOEXEC, 3);
		if (tty < 0)
			die("no console to draw on: %s", strerror(errno));
	} else {
		dev = open("/dev/ttyv0", O_RDWR | O_CLOEXEC | O_NOCTTY);
		if (dev < 0 || ioctl(dev, VT_OPENQRY, &number) < 0 ||
		    number <= 0)
			die("no console to draw on: %s", strerror(errno));
		close(dev);
		snprintf(path, sizeof(path), "/dev/ttyv%x", number - 1);
		tty = open(path, O_RDWR | O_CLOEXEC | O_NOCTTY);
		if (tty < 0)
			die("%s: %s", path, strerror(errno));
	}
	ioctl(tty, VT_GETACTIVE, &before);
	if (before == number)
		return;
	/* It's in the background, such as when it's started with the system. */
	if (before > 0) {
		came_from = before;
		atexit(console_go_back);
	}
	if (keep)
		console_hold();
	ioctl(tty, VT_ACTIVATE, number);
	ioctl(tty, VT_WAITACTIVE, number);
}

/* The screen as the kernel's console shows it, which is slow, but there's nothing
 * faster without a driver for the graphics card. */
static void
framebuffer_open(int *w, int *h)
{
	long page = sysconf(_SC_PAGESIZE);
	struct fb_rgboffs offs;
	struct fbtype type;

	if (ioctl(tty, FBIOGTYPE, &type) < 0 ||
	    ioctl(tty, FBIO_GETLINEWIDTH, &fb_stride) < 0)
		die("this console can't show pictures. Start the computer "
		    "with UEFI.");
	if (type.fb_depth != 32)
		die("the screen has %d bits per pixel, and only 32 work so "
		    "far", type.fb_depth);
	if (fb_stride < (unsigned)type.fb_width * 4)
		die("the screen's lines are too short");
	if (ioctl(tty, FBIO_GETRGBOFFS, &offs) == 0) {
		shift_red = offs.red;
		shift_green = offs.green;
		shift_blue = offs.blue;
	}
	fb_size = roundup2((size_t)fb_stride * type.fb_height, page);
	fb = mmap(NULL, fb_size, PROT_READ | PROT_WRITE, MAP_SHARED, tty, 0);
	if (fb == MAP_FAILED)
		die("can't reach the screen: %s", strerror(errno));
	*w = type.fb_width;
	*h = type.fb_height;
}

bool
output_console(void)
{
	static const int crashes[] = { SIGSEGV, SIGBUS, SIGILL, SIGABRT,
	    SIGFPE };
	struct vt_mode mode = { .mode = VT_PROCESS, .relsig = SIGUSR1,
	    .acqsig = SIGUSR2 };
	struct sigaction sa = { .sa_handler = on_signal };
	struct termios raw;
	bool keep = logo_there();
	size_t i;
	int was, w, h, screen;

	console_find(keep);
	/* The login screen and the desktop leave their picture there. */
	if (!keep && session_goes_on() && ioctl(tty, KDGETMODE, &was) == 0)
		keep = was == KD_GRAPHICS;
	device_scan();
	if (ndevices == 0)
		die("can't read any mouse or keyboard in /dev/input. "
		    "Try it as root.");

	sigaction(SIGUSR1, &sa, NULL);
	sigaction(SIGUSR2, &sa, NULL);
	sigaction(SIGTERM, &sa, NULL);
	sigaction(SIGINT, &sa, NULL);
	sigaction(SIGHUP, &sa, NULL);
	console_hold();
	for (i = 0; i < sizeof(crashes) / sizeof(*crashes); i++)
		signal(crashes[i], on_crash);
	raw = old_termios;
	cfmakeraw(&raw);
	tcsetattr(tty, TCSAFLUSH, &raw);
	if (ioctl(tty, VT_SETMODE, &mode) < 0)
		die("can't take over the console: %s", strerror(errno));
	log_begin();
	redraw_at = now_ms() + 100;

	output = (struct output){ .name = "console", .real = true,
	    .ready = console_ready, .present = console_present,
	    .fds = console_fds, .dispatch = console_dispatch,
	    .timeout = console_timeout, .close = console_close };
	/* BDE_SCREEN=console is for when a driver doesn't do what it should. */
	screen = getenv("BDE_SCREEN") != NULL && strcmp(getenv("BDE_SCREEN"),
	    "console") == 0 ? -1 : session_screen();
	on_card = screen >= 0 && kms_start(screen, &w, &h);
	if (on_card) {
		output.present = kms_present;
		output.card = kms_buffers;
		output.arrange = kms_arrange;
		output.look = kms_look;
	} else
		framebuffer_open(&w, &h);
	output.w = w;
	output.h = h;
	if (keep && !on_card)
		output.before = console_look(output.w, output.h);
	return true;
}

#else

bool
output_console(void)
{
	return false;
}

#endif
