/* SPDX-License-Identifier: 0BSD */
/* The typeface's letters as shapes, before they're pixels or a font file. */
#ifndef LETTERS_H
#define LETTERS_H

#include <stdbool.h>
#include <stdint.h>

/* The heights that most letters share, and how far under the baseline they go.
 * In hundredths of the text size, in the middle of the stroke. */
enum { XHEIGHT = 50, CAPS = 70, BELOW = -20 };

struct point {
	float x, y;
	bool up;		/* move here without drawing */
	bool curve;		/* the line to here is a part of a curve */
};

/* A straight piece of a stroke: where a * x + b * y <= c for all its sides.
 * a and b have a length of 1, so what's over is the distance. */
struct piece {
	int n;
	float a[12], b[12], c[12];
};

enum { LETTER_FINEST = 4, LETTER_MOST = 460 * LETTER_FINEST };

/* Is it in the typeface? Others show as a box. */
bool letter_known(uint32_t ch);
/* The pen's width in hundredths of the text size, and how high it is for its
 * width: lines across look thicker than they are. Accents have less room, so
 * bold ones are thinner. */
#define PEN_PLAIN 8.8f
#define PEN_BOLD 13.5f
#define PEN_HEIGHT 0.88f
#define PEN_ACCENT 0.75f

/* The middle of the strokes. Curves are cut into straight lines, more of them
 * the higher "fine" is, up to LETTER_FINEST. What goes over the sides, like the
 * accent of an i, comes after the first *body points. */
int letter_points(uint32_t ch, bool mono, int fine, struct point *out,
    int *body);
void letter_sides(const struct point *p, int n, float *left, float *right);
/* What a pen of this width and height covers. There are fewer pieces than
 * points. */
int letter_pieces(const struct point *p, int n, float width, float height,
    struct piece *out);

#endif
