/* SPDX-License-Identifier: 0BSD */
/* The people who use this computer. Only root can call most of these. */
#ifndef ACCOUNTS_H
#define ACCOUNTS_H

#include <stdbool.h>
#include <stddef.h>

enum { NAME_SIZE = 33, FULL_SIZE = 80, SECRET_SIZE = 128 };

struct account {
	char name[NAME_SIZE];	/* what programs call them */
	char full[FULL_SIZE];	/* what people do */
};

/* Without root and the system's own, which nobody logs in as here */
int accounts_list(struct account *list, int most);
bool account_check(const char *name, const char *password);
/* May they change the system? */
bool account_manages(const char *name);
/* What went wrong with these, or NULL */
const char *account_add(const struct account *a, const char *password,
    bool manages);
const char *account_password(const char *name, const char *password);

/* Let them use the sound card. */
void account_hears(const char *name);
/* Can this be a name for programs? */
bool account_name_fits(const char *name);
/* Overwrite something secret. */
void forget(void *p, size_t n);
/* For tests: accounts that are only in here */
void accounts_pretend(bool with_one);

#endif
