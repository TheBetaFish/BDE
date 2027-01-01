/* SPDX-License-Identifier: 0BSD */
/* See update.h. */
#include <sys/stat.h>
#include <sys/wait.h>

#include <fcntl.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "desk.h"
#include "session.h"
#include "update.h"

#define HELPER "/usr/sbin/update"
#define STATE "/var/run/bryair/update"

/* ---- Root's side ---- */

static pid_t
helper(const char *word)
{
	bool turn = strcmp(word, "yes") == 0 || strcmp(word, "no") == 0;
	pid_t pid = fork();

	if (pid == 0) {
		int log = open("/var/log/update.log", O_WRONLY | O_CREAT |
		    O_APPEND | O_NOFOLLOW, 0644);
		int none = open("/dev/null", O_RDWR);

		dup2(none, 0);
		dup2(log >= 0 ? log : none, 1);
		dup2(log >= 0 ? log : none, 2);
#ifdef __FreeBSD__
		closefrom(3);
#endif
		execl(HELPER, "update", turn ? "automatic" : word, turn ?
		    word : (char *)NULL, (char *)NULL);
		_exit(127);
	}
	return pid;
}

bool
update_serve(const char *word)
{
	static const char *const words[] = { "check", "get", "undo", "yes",
	    "no" };
	static pid_t busy;
	size_t i;

	if (busy > 0 && waitpid(busy, NULL, WNOHANG) != 0)
		busy = 0;
	for (i = 0; i < sizeof(words) / sizeof(*words); i++)
		if (strcmp(words[i], word) == 0)
			break;
	if (i == sizeof(words) / sizeof(*words) || access(HELPER, X_OK) < 0)
		return false;
	if (i >= 3) {			/* these take no time */
		pid_t pid = helper(words[i]);

		return pid > 0 && waitpid(pid, NULL, 0) == pid;
	}
	if (busy > 0)
		return false;
	busy = helper(words[i]);
	return busy > 0;
}

void
update_worked(void)
{
	pid_t pid = access(HELPER, X_OK) == 0 ? helper("worked") : 0;

	if (pid > 0)
		waitpid(pid, NULL, 0);
}

/* ---- The desktop's side ---- */

struct update_state update;
static const char *made_up;
static int64_t soon;

void
update_pretend(const char *folder)
{
	made_up = folder;
}

static void
state_read(FILE *f, struct update_state *s)
{
	static const struct {
		const char *word;
		enum update state;
	} words[] = { { "none", UPDATE_IDLE }, { "looking", UPDATE_LOOKING },
	    { "newest", UPDATE_NEWEST }, { "found", UPDATE_FOUND },
	    { "getting", UPDATE_GETTING }, { "ready", UPDATE_READY },
	    { "failed", UPDATE_FAILED }, { "nokey", UPDATE_FAILED } };
	char line[256], *value;
	size_t i;

	while (fgets(line, sizeof(line), f) != NULL) {
		line[strcspn(line, "\n")] = '\0';
		value = strchr(line, '=');
		if (value == NULL)
			continue;
		*value++ = '\0';
		for (i = 0; strcmp(line, "state") == 0 && i < sizeof(words) /
		    sizeof(*words); i++)
			if (strcmp(value, words[i].word) == 0)
				s->state = words[i].state;
		if (strcmp(line, "why") == 0)
			snprintf(s->why, sizeof(s->why), "%.159s", value);
		else if (strcmp(line, "size") == 0)
			s->size = strtoll(value, NULL, 10);
		else if (strcmp(line, "done") == 0)
			s->done = strtoll(value, NULL, 10);
		else if (strcmp(line, "here") == 0)
			s->here = strtoll(value, NULL, 10);
		else if (strcmp(line, "there") == 0)
			s->there = strtoll(value, NULL, 10);
		else if (strcmp(line, "auto") == 0)
			s->automatic = strcmp(value, "yes") == 0;
		else if (strcmp(line, "before") == 0)
			s->before = strcmp(value, "yes") == 0;
		else if (strcmp(line, "step") == 0) {
			s->undone = strcmp(value, "undone") == 0 ||
			    strcmp(value, "failed") == 0;
			if (strcmp(value, "undo") == 0)
				s->state = UPDATE_BACK;
		}
	}
}

bool
update_step(int64_t now)
{
	static int64_t look_at;
	static struct timespec changed;
	char path[PATH_MAX] = STATE;
	struct stat st;
	FILE *f;

	if (now < look_at)
		return false;
	look_at = now + 200;
	if (made_up != NULL)
		snprintf(path, sizeof(path), "%s/update", made_up);
	if (stat(path, &st) < 0 || (st.st_mtim.tv_sec == changed.tv_sec &&
	    st.st_mtim.tv_nsec == changed.tv_nsec))
		return false;
	f = fopen(path, "r");
	if (f == NULL)
		return false;
	changed = st.st_mtim;
	update = (struct update_state){ .state = UPDATE_IDLE };
	state_read(f, &update);
	fclose(f);
	return true;
}

bool
update_wait(void)
{
	return now_ms() < soon || update.state == UPDATE_LOOKING ||
	    update.state == UPDATE_GETTING;
}

bool
update_do(const char *word)
{
	char path[PATH_MAX];

	soon = now_ms() + 3000;
	if (made_up == NULL)
		return session_update(word);
	snprintf(path, sizeof(path), "%s/do", made_up);
	if (fork() == 0) {
		execl("/bin/sh", "sh", path, word, (char *)NULL);
		_exit(127);
	}
	return true;
}
