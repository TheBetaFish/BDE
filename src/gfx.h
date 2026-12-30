/* SPDX-License-Identifier: 0BSD */
/* Drawing on the CPU, with all of its cores. Pixels are premultiplied
 * 0xAARRGGBB; colors that are passed in are plain 0xAARRGGBB. */
#ifndef GFX_H
#define GFX_H

#include <stdbool.h>
#include <stdint.h>

struct rect {
	int x, y, w, h;
};

struct card;			/* a picture on the graphics card */

struct surface {
	int w, h;
	int stride;		/* in pixels */
	uint32_t *px;
	struct rect clip;	/* nothing is drawn outside of it */
	bool owned;
	uint64_t *sums;		/* for surface_changes */
	bool far;		/* it's only on the graphics card */
	struct card *card;	/* its copy there, or NULL */
};

/* Draws on what's far. Only these can: fill, round_fill, round_line, shadow, and
 * blit with all that begins so, except for blit_between. */
struct painter {
	/* All of a picture goes to "at", and what's in the clip is seen. */
	void (*picture)(struct surface *to, struct surface *from,
	    struct rect at, struct rect clip, int alpha, bool opaque);
	/* A width of 0 fills it. */
	void (*round)(struct surface *to, struct rect r, float top_radius,
	    float bottom_radius, float width, uint32_t top, uint32_t bottom);
	void (*shadow)(struct surface *to, struct rect r, float blur,
	    uint32_t color, struct rect all, struct rect hole);
	void (*touched)(struct surface *s, struct rect r);
	void (*forget)(struct card *c);
};
extern const struct painter *painter;

struct surface *surface_new(int w, int h);
/* This part was drawn again, so a copy elsewhere is out of date. Whoever draws
 * on a surface that's shown as it is has to say so. */
void surface_touched(struct surface *s, struct rect r);
/* A part of it. What's outside of the clip isn't drawn there either. */
struct surface surface_view(struct surface *s, struct rect r);
/* Draw only here, too. Set the clip to what this returns afterwards. */
struct rect surface_clip(struct surface *s, struct rect r);
void surface_free(struct surface *s);
void surface_clear(struct surface *s, uint32_t color);
void surface_erase(struct surface *s, struct rect r);	/* see-through */

bool rect_empty(struct rect r);
struct rect rect_and(struct rect a, struct rect b);
struct rect rect_or(struct rect a, struct rect b);
bool rect_has(struct rect r, int x, int y);
bool rect_contains(struct rect outer, struct rect inner);

/* An area made of rectangles. Some may overlap a little. */
enum { REGION_MOST = 32, REGION_SLACK = 4096 };
struct region {
	struct rect r[REGION_MOST];
	int n;
};
void region_add(struct region *g, struct rect r);
/* Add what's different in r from what it was the last time this was called, or
 * all of the surface the first time. Outside of r nothing may have changed. */
void surface_changes(struct surface *s, struct rect r, struct region *g);

/* Blend a color, scaled by coverage 0..255, into one pixel. */
uint32_t premultiply(uint32_t color);
uint32_t mix(uint32_t a, uint32_t b, int t, int of);
void blend_pixel(uint32_t *dst, uint32_t color, unsigned coverage);

void fill(struct surface *s, struct rect r, uint32_t color);
void gradient(struct surface *s, struct rect r, uint32_t top, uint32_t bottom);
/* A rounded rectangle, with its own radius for the top and bottom corners. */
void round_fill(struct surface *s, struct rect r, float top_radius,
    float bottom_radius, uint32_t top, uint32_t bottom);
void round_line(struct surface *s, struct rect r, float top_radius,
    float bottom_radius, float width, uint32_t color);
void line(struct surface *s, float x0, float y0, float x1, float y1,
    float width, uint32_t color);
/* Make everything outside the rounded rectangle transparent. */
void round_cut(struct surface *s, struct rect r, float top_radius,
    float bottom_radius);
struct point2 {
	float x, y;
};
void polygon(struct surface *s, const struct point2 *p, int n, uint32_t color);
/* The soft shadow of a rectangle, leaving out what "hole" covers. */
void shadow(struct surface *s, struct rect r, float blur, uint32_t color,
    struct rect hole);
/* Brushed steel: a gradient with fine horizontal streaks. */
void steel(struct surface *s, struct rect r, uint32_t top, uint32_t bottom,
    int streaks);
/* The three things that everything is made of. "lip" is the light that the
 * lower edge catches, on the row under the rectangle. */
/* Something that sticks out, to be pressed. */
void raised(struct surface *s, struct rect r, float radius, uint32_t top,
    uint32_t bottom, uint32_t edge, uint32_t lip, bool down);
/* The rim of something that's set in. Draw it after what's inside. */
void sunken(struct surface *s, struct rect r, float radius, uint32_t edge,
    uint32_t lip, int shade);
/* Dark glass, with something that lights up behind it. */
void pane(struct surface *s, struct rect r, float radius, uint32_t top,
    uint32_t bottom, uint32_t lip);
/* A small glass ball, like the logo's. */
void glass_ball(struct surface *s, float cx, float cy, float radius,
    uint32_t dark, uint32_t light);

void blit(struct surface *dst, struct surface *src, struct rect from, int x,
    int y);
void blit_opaque(struct surface *dst, struct surface *src, struct rect from,
    int x, int y);
/* The same as blit, but fainter: alpha is 0 to 255. */
void blit_alpha(struct surface *dst, struct surface *src, int x, int y,
    int alpha);
/* Stretched to fill a rectangle. */
void blit_stretched(struct surface *dst, struct surface *src, struct rect to,
    int alpha);
/* Mix two surfaces of the same size as dst: t of 0 is a, 256 is b. */
void blit_between(struct surface *dst, struct surface *a, struct surface *b,
    struct rect r, int t);
void blur(struct surface *s, int radius);
/* Let all cores work on rows. Cost is about how many pixels are blended. */
void rows_spread(void (*rows)(void *arg, int from, int to), void *arg, int from,
    int to, int64_t cost);
struct surface *surface_scaled(struct surface *src, int w, int h);

struct surface *png_load(const char *path);
bool png_save(const char *path, const struct surface *s);
struct surface *jpeg_load(const char *path);
struct surface *jpeg_decode(const uint8_t *data, unsigned long size);
/* Whichever of them it is. */
struct surface *picture_load(const char *path);
struct surface *png_decode(const uint8_t *data, unsigned long size);

/* Text. Sizes are in pixels; y is the baseline. */
enum { TEXT_PLAIN = 0, TEXT_BOLD = 1, TEXT_MONO = 2 };
int text_width(const char *utf8, int size, int style);
int text(struct surface *s, int x, int y, const char *utf8, int size, int style,
    uint32_t color);
/* The same, but cut off with dots where it doesn't fit. */
int text_fit(struct surface *s, int x, int y, int width, const char *utf8,
    int size, int style, uint32_t color);
void text_glyph(struct surface *s, int x, int y, uint32_t ch, int size,
    int style, uint32_t color);
void text_cell(int size, int *w, int *h, int *ascent);
uint32_t utf8_next(const char **s);

#endif
