/* SPDX-License-Identifier: 0BSD */
/* Drawing with the graphics card, through Vulkan. It isn't linked: the system's
 * libvulkan is opened if it's there, and without one the processor draws.
 *
 * The screen is a picture on the card then, and a surface that's "far". The
 * functions in gfx.h that put the screen together work on it as on any other,
 * and the pictures of windows are copied to the card when they change. */
#ifndef GPU_H
#define GPU_H

#include "gfx.h"

/* Names that everybody has for the layout of a picture in memory: which
 * channel is where, and how the card orders the pixels */
#define KIND(a, b, c, d) \
	((uint32_t)(a) | (uint32_t)(b) << 8 | (uint32_t)(c) << 16 | \
	    (uint32_t)(d) << 24)
#define KIND_XRGB KIND('X', 'R', '2', '4')
#define KIND_ARGB KIND('A', 'R', '2', '4')
#define KIND_XBGR KIND('X', 'B', '2', '4')
#define KIND_ABGR KIND('A', 'B', '2', '4')
struct kind {
	uint32_t format;
	uint32_t pad;
	uint64_t order;
};

/* A picture that two programs can use without copying it */
enum { SHARE_PLANES = 4 };
struct share {
	int w, h, n;
	uint32_t format;
	uint64_t order;
	int fd[SHARE_PLANES];
	uint32_t offset[SHARE_PLANES], stride[SHARE_PLANES];
};

/* The device is the one to use if there are several, or 0. False if there's
 * none, or if BDE_GPU=off is in the environment. BDE_GPU=any also takes one
 * that's made of software, for tests. */
bool gpu_start(uint64_t device);
void gpu_stop(void);
bool gpu_on(void);			/* it works, until now */
const char *gpu_name(void);
uint64_t gpu_device(void);		/* or 0 if that's not known */
void gpu_lose(void);			/* for tests: as if it broke */

/* A picture that's only there. It's empty at first. */
struct surface *gpu_surface(int w, int h);
void gpu_wipe(struct surface *s);	/* and it's empty again */

/* Where the finished screen goes: memory that can be read here, or memory that
 * another program shows. One of these kinds is taken for that. */
struct gpu_out;
struct gpu_out *gpu_out_new(int w, int h);
uint32_t *gpu_out_px(struct gpu_out *o);
struct gpu_out *gpu_out_share(int w, int h, const struct kind *kinds, int n,
    struct share *share);
void gpu_out_free(struct gpu_out *o);

/* Do everything that was asked for until now, and copy these parts of s to
 * where they go, if that's not NULL. It's done when this returns. False means
 * that the card can't be used any more. */
bool gpu_finish(struct surface *s, struct gpu_out *o, const struct rect *r,
    int n);

/* Pictures of other programs. The kinds that can be used, and how many. */
int gpu_kinds(const struct kind **kinds);
/* NULL if it can't be used. The files stay with the caller. */
struct card *gpu_import(const struct share *share);
void gpu_forget(struct card *c);
bool gpu_alive(const struct card *c);	/* the graphics card still has it */
/* A far surface with what's on this card, for as long as it's there */
struct surface *gpu_seen(struct card *c);

/* A surface that's rounded off by a larger one, for windows */
void gpu_masked(struct surface *to, struct surface *from, struct rect at,
    struct rect mask, float top_radius, float bottom_radius);

/* The planet: see space.c. All of it stays the same for as long as it's used,
 * except for what's in gpu_moment. */
struct gpu_planet;
struct gpu_spot {
	uint16_t lon, lat, seen, lit;
};
struct gpu_shapes {
	const float *high;
	const float *skin;		/* four for each of high */
	int n;
};
struct gpu_planet *gpu_planet_new(struct surface *still,
    const struct gpu_spot *spots, int top, const uint32_t *map, int tw, int th,
    const struct gpu_shapes *shapes);
void gpu_planet_free(struct gpu_planet *p);
void gpu_planet_draw(struct gpu_planet *p, struct surface *to, struct rect r,
    uint32_t turn, int shift);
struct gpu_rock {
	float at[4], turned[3][4], planet[2];
	uint32_t how, shape;		/* its place, and n << 24 */
};
void gpu_rock_draw(struct gpu_planet *p, struct surface *to, struct rect r,
    const struct gpu_rock *rock);

#endif
