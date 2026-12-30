/* SPDX-License-Identifier: 0BSD */
/* The desktop's own drawing and letters, for apps. Its functions have short
 * names, which would get in the way of an app's, so they get others here. */
/* An app's pictures are smaller, and threads in a library would surprise it. */
#define GFX_ALONE
#define surface_new		bde_i_surface_new
#define surface_view		bde_i_surface_view
#define surface_free		bde_i_surface_free
#define surface_clip		bde_i_surface_clip
#define surface_changes		bde_i_surface_changes
#define region_add		bde_i_region_add
#define surface_clear		bde_i_surface_clear
#define surface_erase		bde_i_surface_erase
#define surface_scaled		bde_i_surface_scaled
#define rect_empty		bde_i_rect_empty
#define rect_and		bde_i_rect_and
#define rect_or			bde_i_rect_or
#define rect_has		bde_i_rect_has
#define rect_contains		bde_i_rect_contains
#define premultiply		bde_i_premultiply
#define mix			bde_i_mix
#define blend_pixel		bde_i_blend_pixel
#define fill			bde_i_fill
#define gradient		bde_i_gradient
#define round_fill		bde_i_round_fill
#define round_line		bde_i_round_line
#define round_cut		bde_i_round_cut
#define line			bde_i_line
#define polygon			bde_i_polygon
#define shadow			bde_i_shadow
#define steel			bde_i_steel
#define glass_ball		bde_i_glass_ball
#define blit			bde_i_blit
#define blit_opaque		bde_i_blit_opaque
#define blit_alpha		bde_i_blit_alpha
#define blit_stretched		bde_i_blit_stretched
#define blit_between		bde_i_blit_between
#define blur			bde_i_blur
#define text			bde_i_text
#define text_width		bde_i_text_width
#define text_fit		bde_i_text_fit
#define text_glyph		bde_i_text_glyph
#define text_cell		bde_i_text_cell
#define utf8_next		bde_i_utf8_next

#include "../src/gfx.c"
#include "../src/font.c"

#undef line
#undef text
#include "bde.h"

/* On no image nothing is drawn. */
static struct surface
on(struct bde_image *i)
{
	if (i == NULL)
		return (struct surface){ 0 };
	return (struct surface){ .w = i->w, .h = i->h, .stride = i->stride,
	    .px = i->px, .clip = { 0, 0, i->w, i->h } };
}

void
bde_fill(struct bde_image *i, int x, int y, int w, int h, uint32_t color)
{
	struct surface s = on(i);

	fill(&s, (struct rect){ x, y, w, h }, color);
}

void
bde_shade(struct bde_image *i, int x, int y, int w, int h, uint32_t top,
    uint32_t bottom)
{
	struct surface s = on(i);

	gradient(&s, (struct rect){ x, y, w, h }, top, bottom);
}

void
bde_round(struct bde_image *i, int x, int y, int w, int h, float radius,
    uint32_t top, uint32_t bottom)
{
	struct surface s = on(i);

	round_fill(&s, (struct rect){ x, y, w, h }, radius, radius, top,
	    bottom);
}

void
bde_outline(struct bde_image *i, int x, int y, int w, int h, float radius,
    float width, uint32_t color)
{
	struct surface s = on(i);

	round_line(&s, (struct rect){ x, y, w, h }, radius, radius, width,
	    color);
}

void
bde_line(struct bde_image *i, float x0, float y0, float x1, float y1,
    float width, uint32_t color)
{
	struct surface s = on(i);

	bde_i_line(&s, x0, y0, x1, y1, width, color);
}

int
bde_text(struct bde_image *i, int x, int y, const char *str, int size,
    int style, uint32_t color)
{
	struct surface s = on(i);

	return bde_i_text(&s, x, y, str, size, style, color);
}

int
bde_text_width(const char *str, int size, int style)
{
	return text_width(str, size, style);
}

void
bde_button(struct bde_image *i, const struct bde_look *look, int x, int y,
    int w, int h, const char *label, bool hover, bool main)
{
	float round = look->round < (uint32_t)h / 2 ? look->round : h / 2.0f;
	uint32_t top = main ? mix(look->accent, 0xffffffff, 18, 100) :
	    look->button_top;
	uint32_t bottom = main ? mix(look->accent, 0xff000000, 12, 100) :
	    look->button_bottom;

	if (hover) {
		top = mix(top, 0xffffffff, 20, 100);
		bottom = mix(bottom, look->accent, main ? 0 : 20, 100);
	}
	bde_round(i, x, y, w, h, round, top, bottom);
	bde_outline(i, x, y, w, h, round, 1, main ? mix(look->accent,
	    0xff000000, 45, 100) : look->button_edge);
	bde_text(i, x + (w - text_width(label, 14, main ? TEXT_BOLD : 0)) / 2,
	    y + h / 2 + 5, label, 14, main ? TEXT_BOLD : 0, main ? 0xffffffff :
	    look->ink);
}
