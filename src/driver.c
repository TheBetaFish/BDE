/* SPDX-License-Identifier: 0BSD */
/* See driver.h. */
#include <sys/wait.h>

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "driver.h"
#include "session.h"

#define HELPER "/usr/libexec/bryair/graphics"

static void
state_read(FILE *f, struct driver_state *s)
{
	static const struct {
		const char *word;
		enum driver state;
	} words[] = { { "missing", DRIVER_MISSING },
	    { "restart", DRIVER_RESTART }, { "failed", DRIVER_FAILED },
	    { "works", DRIVER_WORKS } };
	char line[256], *value;
	size_t i;

	while (fgets(line, sizeof(line), f) != NULL) {
		line[strcspn(line, "\n")] = '\0';
		value = strchr(line, '=');
		if (value == NULL)
			continue;
		*value++ = '\0';
		if (strcmp(line, "name") == 0)
			snprintf(s->name, sizeof(s->name), "%.95s", value);
		for (i = 0; strcmp(line, "state") == 0 && i < sizeof(words) /
		    sizeof(*words); i++)
			if (strcmp(value, words[i].word) == 0)
				s->state = words[i].state;
	}
}

/* ---- Root's side ---- */

static pid_t
helper(const char *what, int out)
{
	pid_t pid = fork();

	if (pid == 0) {
		int log = open("/var/log/graphics.log", O_WRONLY | O_CREAT |
		    O_APPEND | O_NOFOLLOW, 0600);
		int none = open("/dev/null", O_RDWR);

		dup2(out >= 0 ? out : log >= 0 ? log : none, 1);
		dup2(log >= 0 ? log : none, 2);
		dup2(none, 0);
#ifdef __FreeBSD__
		closefrom(3);
#endif
		execl(HELPER, "graphics", what, (char *)NULL);
		_exit(127);
	}
	return pid;
}

void
driver_serve(bool get, struct driver_state *s)
{
	static struct driver_state known;
	static bool looked;
	static pid_t getting;
	int ends[2], status;
	FILE *f;
	pid_t pid;

	if (getting > 0 && waitpid(getting, &status, WNOHANG) != 0) {
		getting = 0;
		known.got = WIFEXITED(status) && WEXITSTATUS(status) == 0 ? 1 :
		    -1;
		looked = false;
	}
	if (!looked && access(HELPER, X_OK) == 0 && pipe(ends) == 0) {
		looked = true;
		known.state = DRIVER_NONE;
		pid = helper("look", ends[1]);
		close(ends[1]);
		f = fdopen(ends[0], "r");
		if (f != NULL) {
			state_read(f, &known);
			fclose(f);
		} else
			close(ends[0]);
		if (pid > 0)
			waitpid(pid, NULL, 0);
	}
	if (get && getting == 0 && (known.state == DRIVER_MISSING ||
	    known.state == DRIVER_FAILED)) {
		known.got = 0;
		getting = helper("on", -1);
		if (getting < 0) {
			getting = 0;
			known.got = -1;
		}
	}
	known.getting = getting > 0;
	*s = known;
}

void
driver_worked(void)
{
	pid_t pid = access(HELPER, X_OK) == 0 ? helper("worked", -1) : 0;

	if (pid > 0)
		waitpid(pid, NULL, 0);
}

/* ---- The desktop's side ---- */

struct driver_state driver;
static const char *made_up;
static int64_t look_at = INT64_MAX;

void
driver_pretend(const char *path)
{
	made_up = path;
}

static void
ask(bool get)
{
	struct driver_state s = { .state = DRIVER_NONE };
	FILE *f;

	if (made_up == NULL) {
		if (session_driver(get, &s))
			driver = s;
		return;
	}
	f = fopen(made_up, get ? "a" : "r");
	if (f == NULL)
		return;
	if (get) {
		fputs("asked\n", f);
		driver.getting = true;
	} else {
		state_read(f, &s);
		s.getting = driver.getting;
		driver = s;
	}
	fclose(f);
}

void
driver_watch(void)
{
	if (look_at == INT64_MAX)
		look_at = 0;
}

bool
driver_step(int64_t now)
{
	struct driver_state before = driver;

	if (now < look_at)
		return false;
	ask(false);
	look_at = driver.getting ? now + 1000 : INT64_MAX - 1;
	return before.state != driver.state || before.got != driver.got ||
	    before.getting != driver.getting || strcmp(before.name,
	    driver.name) != 0;
}

void
driver_get(void)
{
	ask(true);
	look_at = 0;
}
