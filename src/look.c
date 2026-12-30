/* SPDX-License-Identifier: 0BSD */
/* What the desktop looks like: icons, buttons and the mouse pointer. */
#include <math.h>
#include <stdlib.h>

#include "look.h"

/* All of the icons, one below the other, with these sizes in every row. They
 * are drawn by data/icons/draw.py. */
static const int icon_sizes[] = { 64, 48, 32, 24, 20, 16 };
static struct surface *icon_sheet;

bool
icons_start(const uint8_t *png, unsigned long size)
{
	icon_sheet = png_decode(png, size);
	return icon_sheet != NULL && icon_sheet->w == 204 && icon_sheet->h ==
	    64 * (ICON_APP - ICON_NONE - 1);
}

/* It's never stretched, because that makes small ones unclear. The next smaller
 * one goes into the middle instead. */
void
icon_draw(struct surface *s, enum icon icon, int x, int y, int size)
{
	int from = 0, i;

	if (icon <= ICON_NONE || icon >= ICON_APP)
		return;		/* see window_icon */
	for (i = 0; icon_sizes[i] > size && icon_sizes[i] > 16; i++)
		from += icon_sizes[i];
	i = icon_sizes[i];
	blit(s, icon_sheet, (struct rect){ from, (icon - 1) * 64, i, i }, x +
	    (size - i) / 2, y + (size - i) / 2);
}

/* Of windows. When all is square, only their top is a bit round. */
int
corner(void)
{
	static const int sizes[] = { 3, 8, 13 };

	return sizes[settings.shape];
}

/* Of the bottom of windows, and of menus */
int
corner_low(void)
{
	return settings.shape == SHAPE_SQUARE ? 0 : corner();
}

float
bend(float most)
{
	return settings.shape == SHAPE_SQUARE && most > 2 ? 2 : most;
}

void
glass_draw(struct surface *s, float cx, float cy, float radius, uint32_t dark,
    uint32_t light)
{
	int half = (int)radius, x = (int)cx - half, y = (int)cy - half;
	struct rect r = { x, y, 2 * half + 1, 2 * half + 1 };

	if (settings.shape != SHAPE_SQUARE) {
		glass_ball(s, cx, cy, radius, dark, light);
		return;
	}
	/* Dark in the middle and light at both ends, with a hard edge between:
	 * that's what makes it glass. */
	round_fill(s, r, 2, 2, mix(light, 0xffffffff, 30, 100), mix(light,
	    dark, 20, 100));
	gradient(s, (struct rect){ x + 1, y + half, r.w - 2, half }, mix(light,
	    dark, 62, 100), mix(light, dark, 12, 100));
	round_line(s, r, 2, 2, 1, mix(dark, 0xff000000, 25, 100));
}

/* The same for the small things inside a window. */
float
small_corner(struct rect r, float most)
{
	float round = settings.shape == SHAPE_ROUNDER ? r.h / 2.0f :
	    bend(most);

	return round > r.h / 2.0f ? r.h / 2.0f : round;
}

void
accent_fill(struct surface *s, struct rect r, bool hover)
{
	float round = settings.shape == SHAPE_SQUARE ? 0 : small_corner(r, 6);

	round_fill(s, r, round, round, hover ? mix(theme.accent_top,
	    0xffffffff, 14, 100) : theme.accent_top, hover ? theme.accent :
	    theme.accent_bottom);
	/* Glass, like the planet of the logo */
	round_fill(s, (struct rect){ r.x, r.y, r.w, r.h / 2 }, round, 0,
	    0x48ffffff, 0x18ffffff);
	fill(s, (struct rect){ r.x + (int)round, r.y + r.h - 1, r.w - 2 *
	    (int)round, 1 }, 0x40000000);
}

void
raised_draw(struct surface *s, struct rect r, float round, int state,
    enum button kind)
{
	uint32_t top = theme.button_top, bottom = state & UI_HOT ?
	    theme.button_over : theme.button_bottom;

	if (kind == BUTTON_MAIN) {
		top = mix(theme.accent, 0xffffffff, state & UI_HOT ? 58 : 46,
		    100);
		bottom = state & UI_HOT ? theme.accent_top : theme.accent;
	} else if (kind == BUTTON_DARK) {
		top = mix(top, 0xff39434d, theme.dark ? 45 : 32, 100);
		bottom = mix(bottom, 0xff39434d, theme.dark ? 45 : 32, 100);
	}
	raised(s, r, round, top, bottom, kind == BUTTON_MAIN ?
	    theme.accent_edge : theme.button_edge, theme.lip, state &
	    UI_DOWN);
}

void
plate_draw(struct surface *s, struct rect r)
{
	steel(s, r, theme.steel, theme.steel, 3);
}

void
well_draw(struct surface *s, struct rect r)
{
	sunken(s, r, bend(3), theme.rim, theme.lip, theme.dark ? 0x70 : 0x38);
}

void
pane_draw(struct surface *s, struct rect r)
{
	pane(s, r, bend(4), theme.pane_top, theme.pane_bottom, theme.lip);
}

void
groove_draw(struct surface *s, int x, int y, int w)
{
	fill(s, (struct rect){ x, y, w, 1 }, theme.groove);
	fill(s, (struct rect){ x, y + 1, w, 1 }, theme.lip);
}

int
steel_text(struct surface *s, int x, int y, const char *str, int size,
    int style, uint32_t color)
{
	text(s, x, theme.dark ? y - 1 : y + 1, str, size, style, theme.dark ?
	    0x90000000 : 0x90ffffff);
	return text(s, x, y, str, size, style, color);
}

void
header_draw(struct surface *s, struct rect r)
{
	gradient(s, r, mix(theme.button_top, theme.steel, 25, 100),
	    mix(theme.button_bottom, theme.steel, 25, 100));
	fill(s, (struct rect){ r.x, r.y + r.h - 1, r.w, 1 }, theme.groove);
}

/* An app without a picture gets its first letter. */
void
picture_icon(struct surface *s, const struct surface *pic, const char *name,
    int x, int y, int size)
{
	static const uint32_t tiles[6] = { 0xff2f74d0, 0xff7a55c7, 0xffc94f8f,
	    0xffcf7a28, 0xff3b9150, 0xff1f8c99 };
	struct surface *small = NULL;
	struct rect r = { x, y, size, size };
	char letter[2] = { name[0] >= 'a' && name[0] <= 'z' ? name[0] - 32 :
	    name[0] > ' ' && name[0] < 127 ? name[0] : '?', 0 };
	uint32_t c = tiles[(unsigned char)letter[0] % 6];
	int high = size * 3 / 4;

	if (pic != NULL)
		small = surface_scaled((struct surface *)pic, size, size);
	if (small != NULL) {
		blit(s, small, (struct rect){ 0, 0, size, size }, x, y);
		surface_free(small);
		return;
	}
	round_fill(s, r, bend(size / 4.0f), bend(size / 4.0f), mix(c, 0xffffffff,
	    25, 100), c);
	text(s, x + (size - text_width(letter, high, TEXT_BOLD)) / 2, y +
	    size - size / 4, letter, high, TEXT_BOLD, 0xffffffff);
}

void
window_icon(struct surface *s, const struct window *w, int x, int y, int size)
{
	if (w->app->icon == ICON_APP)
		picture_icon(s, w->pic_icon, w->title, x, y, size);
	else
		icon_draw(s, w->app->icon, x, y, size);
}

void
button_draw(struct surface *s, struct rect r, const char *label, int state,
    enum button kind)
{
	int style = kind == BUTTON_MAIN ? TEXT_BOLD : TEXT_PLAIN;
	int x = r.x + (r.w - text_width(label, 14, style)) / 2;
	int y = r.y + (r.h + 10) / 2 + (state & UI_DOWN ? 1 : 0);

	raised_draw(s, r, small_corner(r, 7), state, kind);
	if (kind == BUTTON_MAIN)
		text(s, x, y - 1, label, 14, style, 0x60000000);
	else if (!theme.dark)
		text(s, x, y + 1, label, 14, style, 0x80ffffff);
	text(s, x, y, label, 14, style, kind == BUTTON_MAIN ? 0xffffffff :
	    theme.ink);
}

/* The pointers are drawn with their hot spot at 12, 12. */
struct surface *
pointer_new(enum pointer kind)
{
	static const struct point2 arrow[] = { { 12, 12 }, { 12, 28.5f },
	    { 15.9f, 24.8f }, { 18.6f, 30.8f }, { 21.4f, 29.6f },
	    { 18.8f, 23.7f }, { 24.2f, 23.7f } };
	struct surface *s = surface_new(POINTER_SIZE, POINTER_SIZE);
	int i, pass, n = sizeof(arrow) / sizeof(*arrow);

	if (s == NULL)
		return NULL;
	if (kind == POINTER_ARROW) {
		for (i = 0; i < n; i++)
			line(s, arrow[i].x + 0.5f, arrow[i].y + 1.5f,
			    arrow[(i + 1) % n].x + 0.5f,
			    arrow[(i + 1) % n].y + 1.5f, 3.6f, 0x30000000);
		for (i = 0; i < n; i++)
			line(s, arrow[i].x, arrow[i].y, arrow[(i + 1) % n].x,
			    arrow[(i + 1) % n].y, 2.4f, 0xffffffff);
		polygon(s, arrow, n, 0xff15181c);
		return s;
	}
	for (pass = 0; pass < 2; pass++) {
		float wide = pass == 0 ? 4.4f : 1.9f;
		uint32_t c = pass == 0 ? 0xffffffff : 0xff15181c;
		float a = kind == POINTER_WIDTH ? 0 : kind == POINTER_HEIGHT ?
		    90 : kind == POINTER_FALLING ? 45 : -45;
		float dx = cosf(a * (float)M_PI / 180);
		float dy = sinf(a * (float)M_PI / 180);

		if (kind == POINTER_TEXT) {
			line(s, 12, 5, 12, 19, wide, c);
			line(s, 9, 4, 15, 4, wide, c);
			line(s, 9, 20, 15, 20, wide, c);
			continue;
		}
		line(s, 12 - 8 * dx, 12 - 8 * dy, 12 + 8 * dx, 12 + 8 * dy,
		    wide, c);
		for (i = -1; i <= 1; i += 2) {
			float ex = 12 + 8.5f * i * dx, ey = 12 + 8.5f * i * dy;

			line(s, ex, ey, ex - i * 4 * dx - 4 * dy,
			    ey - i * 4 * dy + 4 * dx, wide, c);
			line(s, ex, ey, ex - i * 4 * dx + 4 * dy,
			    ey - i * 4 * dy - 4 * dx, wide, c);
		}
	}
	return s;
}
