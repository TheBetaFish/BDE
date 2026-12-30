/* SPDX-License-Identifier: 0BSD */
#ifndef KEYMAP_H
#define KEYMAP_H

#include <stddef.h>

enum { KEYMAP_ROOM = 32768 };
/* Returns how long it is, with the zero at its end. */
size_t keymap_make(char *text, size_t room);

#endif
