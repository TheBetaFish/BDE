/* SPDX-License-Identifier: 0BSD */
/* The signs for sound and networks: on the bar, in menus and in the settings.
 * x, y is the upper left corner of a square with this size. */
#ifndef STATUS_H
#define STATUS_H

#include "look.h"

void sign_sound(struct surface *s, int x, int y, int size, int volume,
    bool muted, uint32_t ink);
/* bars: 0 to 4 */
void sign_wifi(struct surface *s, int x, int y, int size, int bars,
    uint32_t ink);
void sign_cable(struct surface *s, int x, int y, int size, uint32_t ink);
void sign_lock(struct surface *s, int x, int y, int size, uint32_t ink);
/* What the network is like right now */
void sign_net(struct surface *s, int x, int y, int size, uint32_t ink);
/* A line through what's off */
void sign_off(struct surface *s, int x, int y, int size, uint32_t ink);

#endif
