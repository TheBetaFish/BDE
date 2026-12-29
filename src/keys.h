/* SPDX-License-Identifier: 0BSD */
#ifndef KEYS_H
#define KEYS_H

#include "desk.h"

struct key key_from_code(int code, unsigned mods, bool caps);
unsigned key_modifier(int code);
int key_to_code(char ch, bool *shift);

#endif
