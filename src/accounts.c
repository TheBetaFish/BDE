/* SPDX-License-Identifier: 0BSD */
/* The people who use this computer. On bryairBSD, pw(8) does the changes. */
#include <ctype.h>
#include <stdio.h>
#include <string.h>

#include "accounts.h"

bool
account_name_fits(const char *name)
{
	size_t n = strlen(name), i;

	if (n == 0 || n > 32 || !islower((unsigned char)name[0]))
		return false;
	for (i = 0; i < n; i++)
		if (!islower((unsigned char)name[i]) && !isdigit((unsigned
		    char)name[i]) && name[i] != '_' && name[i] != '-')
			return false;
	return true;
}

/* ---- Accounts for tests ---- */

static bool pretending;
static struct {
	struct account a;
	char password[SECRET_SIZE];
	bool manages;
} pretended[8];
static int npretended;

void
accounts_pretend(bool with_one)
{
	pretending = true;
	if (with_one)
		account_add(&(struct account){ "robin", "Robin Reed" },
		    "secret", true);
}

static int
pretended_one(const char *name)
{
	int i;

	for (i = 0; i < npretended; i++)
		if (strcmp(pretended[i].a.name, name) == 0)
			return i;
	return -1;
}

#ifdef __FreeBSD__

#include <sys/types.h>
#include <sys/wait.h>

#include <err.h>
#include <errno.h>
#include <fcntl.h>
#include <grp.h>
#include <pwd.h>
#include <time.h>
#include <unistd.h>

#pragma comment(lib, "crypt")

enum { FIRST = 1000, LAST = 60000 };

/* Some accounts are not for logging in. */
static bool
nologin(const struct passwd *pw)
{
	const char *end = strrchr(pw->pw_shell, '/');

	return end != NULL && strcmp(end, "/nologin") == 0;
}

static int
real_list(struct account *list, int most)
{
	struct passwd *pw;
	int n = 0;

	setpwent();
	while (n < most && (pw = getpwent()) != NULL) {
		size_t len;

		if (pw->pw_uid < FIRST || pw->pw_uid > LAST || nologin(pw))
			continue;
		snprintf(list[n].name, sizeof(list[n].name), "%s",
		    pw->pw_name);
		/* Other things about them follow after a comma. */
		len = strcspn(pw->pw_gecos, ",");
		snprintf(list[n].full, sizeof(list[n].full), "%.*s", (int)len,
		    pw->pw_gecos);
		if (list[n].full[0] == '\0')
			snprintf(list[n].full, sizeof(list[n].full), "%s",
			    pw->pw_name);
		n++;
	}
	endpwent();
	return n;
}

static bool
real_check(const char *name, const char *password)
{
	struct passwd *pw = getpwnam(name);
	const char *hash;

	if (pw == NULL || (pw->pw_expire != 0 && pw->pw_expire <=
	    time(NULL)))
		return false;
	/* No password is needed if there is none. */
	if (pw->pw_passwd[0] == '\0')
		return password[0] == '\0';
	hash = crypt(password, pw->pw_passwd);
	return hash != NULL && strcmp(hash, pw->pw_passwd) == 0;
}

static bool
real_manages(const char *name)
{
	struct group *gr = getgrnam("wheel");
	int i;

	for (i = 0; gr != NULL && gr->gr_mem[i] != NULL; i++)
		if (strcmp(gr->gr_mem[i], name) == 0)
			return true;
	return false;
}

/* Run pw(8), which reads the password from its input. */
static const char *
pw_run(char *const argv[], const char *password)
{
	static char said[160];
	int in[2], out[2], status;
	size_t n = strlen(password), got = 0;
	ssize_t part;
	pid_t pid;

	if (pipe2(in, O_CLOEXEC) < 0)
		return strerror(errno);
	if (pipe2(out, O_CLOEXEC) < 0) {
		close(in[0]);
		close(in[1]);
		return strerror(errno);
	}
	pid = fork();
	if (pid == 0) {
		dup2(in[0], 0);
		dup2(out[1], 1);
		dup2(out[1], 2);
		execv("/usr/sbin/pw", argv);
		_exit(127);
	}
	close(in[0]);
	close(out[1]);
	if (pid > 0 && write(in[1], password, n) != (ssize_t)n)
		;	/* it says so itself */
	close(in[1]);
	while (got < sizeof(said) - 1 && (part = read(out[0], said + got,
	    sizeof(said) - 1 - got)) > 0)
		got += part;
	close(out[0]);
	said[got] = '\0';
	said[strcspn(said, "\n")] = '\0';
	if (pid < 0 || waitpid(pid, &status, 0) < 0)
		return strerror(errno);
	if (WIFEXITED(status) && WEXITSTATUS(status) == 0)
		return NULL;
	return said[0] != '\0' ? said : "The account can't be changed.";
}

static const char *
real_password(const char *name, const char *password)
{
	return pw_run((char *const[]){ "pw", "usermod", "-n", (char *)name,
	    "-h", "0", NULL }, password);
}

/* The devices for sound belong to a group, which an account can be without if
 * it's from before BDE had sound. */
void
account_hears(const char *name)
{
	struct group *g = getgrnam("audio");
	const char *wrong;
	int i;

	if (g == NULL)
		return;
	for (i = 0; g->gr_mem[i] != NULL; i++)
		if (strcmp(g->gr_mem[i], name) == 0)
			return;
	wrong = pw_run((char *const[]){ "pw", "groupmod", "audio", "-m",
	    (char *)name, NULL }, "");
	if (wrong != NULL)
		warnx("%s can't use the sound: %s", name, wrong);
}

static const char *
real_add(const struct account *a, const char *password, bool manages)
{
	struct account other;
	bool first = real_list(&other, 1) == 0;
	const char *wrong;

	if (getpwnam(a->name) != NULL)
		return "There already is an account with that name.";
	wrong = pw_run((char *const[]){ "pw", "useradd", "-n", (char *)a->name,
	    "-c", (char *)a->full, "-m", "-M", "0700", "-s", "/bin/sh", "-G",
	    manages ? "wheel,operator,video,audio" : "video,audio", "-h", "0", NULL },
	    password);
	/* root begins without a password, and nobody else should have that. */
	if (wrong == NULL && first && real_check("root", ""))
		wrong = real_password("root", password);
	return wrong;
}

#else

void
account_hears(const char *name)
{
	(void)name;
}

static int
real_list(struct account *list, int most)
{
	(void)list;
	(void)most;
	return 0;
}

static bool
real_check(const char *name, const char *password)
{
	(void)name;
	(void)password;
	return false;
}

static bool
real_manages(const char *name)
{
	(void)name;
	return false;
}

static const char *
real_add(const struct account *a, const char *password, bool manages)
{
	(void)a;
	(void)password;
	(void)manages;
	return "Accounts are only for bryairBSD.";
}

static const char *
real_password(const char *name, const char *password)
{
	(void)name;
	(void)password;
	return "Accounts are only for bryairBSD.";
}

#endif

/* ---- Either of them ---- */

int
accounts_list(struct account *list, int most)
{
	int i;

	if (!pretending)
		return real_list(list, most);
	for (i = 0; i < npretended && i < most; i++)
		list[i] = pretended[i].a;
	return i;
}

bool
account_check(const char *name, const char *password)
{
	int i;

	if (!pretending)
		return real_check(name, password);
	i = pretended_one(name);
	return i >= 0 && strcmp(pretended[i].password, password) == 0;
}

bool
account_manages(const char *name)
{
	int i;

	if (!pretending)
		return real_manages(name);
	i = pretended_one(name);
	return i >= 0 && pretended[i].manages;
}

const char *
account_add(const struct account *a, const char *password, bool manages)
{
	size_t i;

	if (!account_name_fits(a->name))
		return "The user name can have small letters, digits, - and _, "
		    "and starts with a letter.";
	/* These divide the lines and the fields in the list of accounts. */
	for (i = 0; a->full[i] != '\0'; i++)
		if ((unsigned char)a->full[i] < ' ' || strchr(":,&",
		    a->full[i]) != NULL)
			return "The name can't have : , or & in it.";
	if (password[0] == '\0')
		return "Choose a password.";
	if (!pretending)
		return real_add(a, password, manages);
	if (npretended == 8 || pretended_one(a->name) >= 0)
		return "There already is an account with that name.";
	pretended[npretended].a = *a;
	snprintf(pretended[npretended].password, SECRET_SIZE, "%s", password);
	pretended[npretended++].manages = manages;
	return NULL;
}

const char *
account_password(const char *name, const char *password)
{
	int i;

	if (password[0] == '\0')
		return "Choose a password.";
	if (!pretending)
		return real_password(name, password);
	i = pretended_one(name);
	if (i < 0)
		return "There is no such account.";
	snprintf(pretended[i].password, SECRET_SIZE, "%s", password);
	return NULL;
}
