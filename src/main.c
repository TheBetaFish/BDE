/* SPDX-License-Identifier: 0BSD */
#include <errno.h>
#include <fcntl.h>
#include <signal.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <unistd.h>

#include "look.h"
#include "programs.h"

/* The logo and the icons, put into the program as they are. */
__asm__(
    ".section .rodata\n"
    ".globl logo_png\n"
    "logo_png:\n"
    ".incbin \"" LOGO "\"\n"
    ".globl logo_png_end\n"
    "logo_png_end:\n"
    ".globl icons_png\n"
    "icons_png:\n"
    ".incbin \"" ICONS "\"\n"
    ".globl icons_png_end\n"
    "icons_png_end:\n"
    ".byte 0\n"
    ".text\n");
extern const uint8_t logo_png[], logo_png_end[], icons_png[], icons_png_end[];

int64_t
now_ms(void)
{
	struct timespec ts;

	clock_gettime(CLOCK_MONOTONIC, &ts);
	return (int64_t)ts.tv_sec * 1000 + ts.tv_nsec / 1000000;
}

void
die(const char *fmt, ...)
{
	va_list ap;

	if (output.close != NULL)
		output.close();
	fprintf(stderr, "bryair-desktop: ");
	va_start(ap, fmt);
	vfprintf(stderr, fmt, ap);
	va_end(ap);
	fputc('\n', stderr);
	exit(1);
}

/* Start a program and don't wait for it. */
void
run(char *const argv[])
{
	pid_t pid = fork();
	int none;

	if (pid < 0) {
		fprintf(stderr, "bryair-desktop: fork: %s\n", strerror(errno));
		return;
	}
	if (pid == 0) {
		signal(SIGCHLD, SIG_DFL);
		signal(SIGPIPE, SIG_DFL);
		setsid();
		/* They have windows, and no terminal to read from. */
		none = open("/dev/null", O_RDONLY);
		if (none > 0) {
			dup2(none, 0);
			close(none);
		}
		if (chdir(home_folder()) < 0 && chdir("/") < 0)
			_exit(126);
		execvp(argv[0], argv);
		fprintf(stderr, "bryair-desktop: %s: %s\n", argv[0],
		    strerror(errno));
		_exit(127);
	}
}

static void
usage(void)
{
	fprintf(stderr, "usage: bryair-desktop [-s WIDTHxHEIGHT] "
	    "[-t script]\n");
	exit(2);
}

int
main(int argc, char *argv[])
{
	int w = 1280, h = 800, opt;
	const char *script = NULL;

	while ((opt = getopt(argc, argv, "s:t:")) != -1) {
		if (opt == 't')
			script = optarg;
		else if (opt != 's' || sscanf(optarg, "%dx%d", &w, &h) != 2 ||
		    w < 640 || h < 400 || w > 8192 || h > 8192)
			usage();
	}
	if (optind != argc)
		usage();
	logo = png_decode(logo_png, logo_png_end - logo_png);
	if (logo == NULL)
		die("the logo can't be read");
	if (!icons_start(icons_png, icons_png_end - icons_png))
		die("the icons can't be read");
	signal(SIGCHLD, SIG_IGN);	/* nobody waits for them */
	signal(SIGPIPE, SIG_IGN);
	settings_load();
	programs_start(argv[0]);
	if (script != NULL)
		output_test(script, w, h);
	else if (!output_wayland(w, h) && !output_console())
		die("there is no screen to use. On Linux it has to be started "
		    "from a Wayland desktop.");
	desk_run();
	output.close();
	return 0;
}
