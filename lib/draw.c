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
#define raised			bde_i_raised
#define sunken			bde_i_sunken
#define pane			bde_i_pane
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
#define letter_known		bde_i_letter_known
#define letter_points		bde_i_letter_points
#define letter_sides		bde_i_letter_sides
#define letter_pieces		bde_i_letter_pieces

#include "../src/gfx.c"
#include "../src/letters.c"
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

static uint32_t
lip(const struct bde_look *look)
{
	return look->dark ? 0x26ffffff : 0xa0ffffff;
}

static float
bend(const struct bde_look *look, float most)
{
	return most < look->round ? most : look->round;
}

void
bde_plate(struct bde_image *i, const struct bde_look *look, int x, int y,
    int w, int h)
{
	struct surface s = on(i);

	steel(&s, (struct rect){ x, y, w, h }, look->panel_top,
	    look->panel_bottom, 3);
}

void
bde_well(struct bde_image *i, const struct bde_look *look, int x, int y,
    int w, int h)
{
	struct surface s = on(i);

	sunken(&s, (struct rect){ x, y, w, h }, bend(look, 3),
	    look->button_edge, lip(look), look->dark ? 0x70 : 0x38);
}

void
bde_glass(struct bde_image *i, const struct bde_look *look, int x, int y,
    int w, int h)
{
	struct surface s = on(i);

	pane(&s, (struct rect){ x, y, w, h }, bend(look, 4), mix(look->accent,
	    0xff040814, 80, 100), mix(look->accent, 0xff081022, 46, 100),
	    lip(look));
}

uint32_t
bde_glass_ink(const struct bde_look *look)
{
	return mix(look->accent, 0xffffffff, 88, 100);
}

void
bde_button(struct bde_image *i, const struct bde_look *look, int x, int y,
    int w, int h, const char *label, bool hover, bool main)
{
	struct surface s = on(i);
	int style = main ? TEXT_BOLD : 0;
	int tx = x + (w - text_width(label, 14, style)) / 2, ty = y + h / 2 +
	    5;

	raised(&s, (struct rect){ x, y, w, h }, bend(look, h / 2.0f), main ?
	    mix(look->accent, 0xffffffff, hover ? 58 : 46, 100) :
	    look->button_top, main ? hover ? mix(look->accent, 0xffffffff, 16,
	    100) : look->accent : hover ? mix(look->button_bottom,
	    look->button_top, 40, 100) : look->button_bottom, main ? mix(
	    look->accent, 0xff000000, 48, 100) : look->button_edge, lip(look),
	    false);
	if (main || !look->dark)
		bde_i_text(&s, tx, main ? ty - 1 : ty + 1, label, 14, style,
		    main ? 0x60000000 : 0x80ffffff);
	bde_i_text(&s, tx, ty, label, 14, style, main ? 0xffffffff :
	    look->ink);
}
