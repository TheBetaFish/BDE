/* SPDX-License-Identifier: 0BSD */
/* What the desktop looks like: icons, buttons and the mouse pointer. */
#include <math.h>
#include <stdlib.h>

#include "look.h"

/* The light on the upper half of something smooth, with a hard lower end */
static void
shine(struct surface *s, struct rect r, float radius, uint32_t top,
    uint32_t bottom)
{
	round_fill(s, (struct rect){ r.x + 1, r.y + 1, r.w - 2, r.h * 46 /
	    100 }, radius > 1 ? radius - 1 : 0, 0, top, bottom);
}

/* A screen: dark glass in a frame of steel */
static struct rect
screen(struct surface *s, struct rect r, float u, uint32_t top,
    uint32_t bottom)
{
	int b = (int)roundf(1.3f * u);

	round_fill(s, r, 2.6f * u, 2.6f * u, 0xfff4f6f8, 0xff7d8791);
	round_line(s, r, 2.6f * u, 2.6f * u, 1, 0xff4a535c);
	r = (struct rect){ r.x + b, r.y + b, r.w - 2 * b, r.h - 2 * b };
	round_fill(s, r, 1.5f * u, 1.5f * u, top, bottom);
	round_line(s, r, 1.5f * u, 1.5f * u, 1, 0xa0000000);
	return r;
}

/* A sheet of paper with a corner turned down */
static void
sheet(struct surface *s, struct rect r, float u)
{
	float cut = 4.6f * u, x = r.x, y = r.y, w = r.w, h = r.h;
	struct point2 all[] = { { x, y }, { x + w - cut, y }, { x + w, y +
	    cut }, { x + w, y + h }, { x, y + h } };
	struct point2 in[] = { { x + 1, y + 1 }, { x + w - cut - 0.4f, y + 1 },
	    { x + w - 1, y + cut + 0.4f }, { x + w - 1, y + h - 1 }, { x + 1,
	    y + h - 1 } };
	struct point2 low[] = { { x + 1, y + h * 0.55f }, { x + w - 1, y + h *
	    0.40f }, { x + w - 1, y + h - 1 }, { x + 1, y + h - 1 } };
	struct point2 fold[] = { { x + w - cut, y }, { x + w, y + cut },
	    { x + w - cut, y + cut } };
	struct point2 under[] = { { x + w - cut - 0.6f * u, y + 1 }, { x + w -
	    1, y + cut + 1.4f * u }, { x + w - cut - 0.6f * u, y + cut + 1.4f *
	    u } };

	polygon(s, all, 5, 0xff76808a);
	polygon(s, in, 5, 0xffffffff);
	polygon(s, low, 4, 0xffe6ebf0);
	polygon(s, under, 3, 0x30203040);
	polygon(s, fold, 3, 0xff8d98a4);
	line(s, x + w - cut + 0.8f, y + 1.2f, x + w - 1.2f, y + cut - 0.8f,
	    u, 0xffd3dbe3);
}

void
icon_draw(struct surface *s, enum icon icon, int x, int y, int size)
{
	float u = size / 20.0f, w = 1.6f * u;
	struct rect r;

#define X(v) (x + (v) * u)
#define Y(v) (y + (v) * u)
#define R(a, b, c, d) (struct rect){ (int)roundf(X(a)), (int)roundf(Y(b)), \
    (int)roundf((c) * u), (int)roundf((d) * u) }
	switch (icon) {
	case ICON_NONE:
		break;
	case ICON_TERMINAL:
		r = screen(s, R(1, 2, 18, 16), u, 0xff2c3a52, 0xff060a12);
		shine(s, r, 1.5f * u, 0x70ffffff, 0x20ffffff);
		line(s, X(5), Y(7.2f), X(8.2f), Y(10), w, 0xffffffff);
		line(s, X(8.2f), Y(10), X(5), Y(12.8f), w, 0xffffffff);
		line(s, X(10.4f), Y(13.2f), X(14.6f), Y(13.2f), w, 0xff6cc4ff);
		break;
	case ICON_FOLDER: {
		int low;

		/* A light rim, for when it's on something blue itself. */
		r = R(1.5f, 4, 17, 13);
		round_fill(s, (struct rect){ r.x - 1, r.y - 1, r.w + 2, r.h +
		    2 }, 2.4f * u, 2.4f * u, 0xb0ffffff, 0xb0ffffff);
		r = R(1.5f, 2.6f, 8, 8);
		round_fill(s, r, 1.8f * u, 1, 0xff5a9fe6, 0xff1c4f9c);
		r = R(1.5f, 4, 17, 8);
		round_fill(s, r, 1.6f * u, 1, 0xff3a7dce, 0xff1c4f9c);
		/* There's something in it. */
		r = R(3, 5.1f, 14, 4);
		round_fill(s, r, 0.6f * u, 0, 0xffe8f1fa, 0xffb9cde2);
		/* The front, as glossy as the planet */
		r = R(1.5f, 6.1f, 17, 11);
		round_fill(s, r, 1.4f * u, 1.8f * u, 0xff63b0f4, 0xff1a55b4);
		low = r.h * 46 / 100;
		round_fill(s, (struct rect){ r.x + 1, r.y + low, r.w - 2, r.h -
		    low - 1 }, 0, 1.6f * u, 0xff2466c8, 0xff3d93ea);
		shine(s, r, 1.4f * u, 0xa8ffffff, 0x30ffffff);
		round_line(s, r, 1.4f * u, 1.8f * u, 1, 0xff123f86);
		fill(s, (struct rect){ r.x + 1 + (int)u, r.y + 1, r.w - 2 -
		    2 * (int)u, 1 }, 0xb0ffffff);
		break;
	}
	case ICON_FILE:
	case ICON_PICTURE:
		sheet(s, R(3.5f, 1.5f, 13, 17), u);
		if (icon == ICON_FILE) {
			line(s, X(6.5f), Y(6.5f), X(10), Y(6.5f), u,
			    0xff9aa3ac);
			line(s, X(6.5f), Y(10), X(13.5f), Y(10), u,
			    0xff9aa3ac);
			line(s, X(6.5f), Y(13.5f), X(11), Y(13.5f), u,
			    0xff9aa3ac);
		} else {
			struct point2 hill[] = { { X(5), Y(15.5f) },
			    { X(9), Y(9) }, { X(11.5f), Y(12.5f) },
			    { X(13), Y(11) }, { X(15), Y(15.5f) } };

			polygon(s, hill, 5, 0xff2a6cc8);
			line(s, X(8.8f), Y(9.6f), X(5.8f), Y(14.4f), u,
			    0x80a8d8ff);
			glass_ball(s, X(7.6f), Y(6), 2 * u, 0xffe09a20,
			    0xffffd060);
		}
		break;
	case ICON_APP:
		break;		/* see window_icon */
	case ICON_INFO:
		glass_ball(s, X(10), Y(10), 8.6f * u, 0xff1b3f9a, 0xff58b4f6);
		line(s, X(10), Y(9.2f), X(10), Y(14), w * 1.2f, 0xffffffff);
		line(s, X(10), Y(5.9f), X(10), Y(6), w * 1.3f, 0xffffffff);
		break;
	case ICON_POWER:
	case ICON_RESTART: {
		int i, from = icon == ICON_POWER ? 4 : 5, to = 32;
		uint32_t c = icon == ICON_POWER ? 0xffc8392f : 0xff2a6cc8;

		for (i = from; i < to - (icon == ICON_POWER ? 4 : 1); i++) {
			float a = (float)M_PI * 2 * i / 32 - (float)M_PI / 2;
			float b = (float)M_PI * 2 * (i + 1) / 32 -
			    (float)M_PI / 2;

			line(s, X(10 + 6.6f * cosf(a)), Y(10.6f + 6.6f *
			    sinf(a)), X(10 + 6.6f * cosf(b)), Y(10.6f + 6.6f *
			    sinf(b)), w * 1.2f, c);
		}
		if (icon == ICON_POWER)
			line(s, X(10), Y(2.6f), X(10), Y(9), w * 1.2f, c);
		else {
			struct point2 head[] = { { X(9), Y(0.4f) },
			    { X(14.6f), Y(4) }, { X(9), Y(7.6f) } };

			polygon(s, head, 3, c);
		}
		break;
	}
	case ICON_QUIT:
		r = R(2.5f, 2.5f, 10, 15);
		round_line(s, r, 2 * u, 2 * u, w, theme.soft);
		line(s, X(8), Y(10), X(17.5f), Y(10), w * 1.2f, 0xff2a6cc8);
		line(s, X(14), Y(6.6f), X(17.5f), Y(10), w * 1.2f, 0xff2a6cc8);
		line(s, X(14), Y(13.4f), X(17.5f), Y(10), w * 1.2f, 0xff2a6cc8);
		break;
	case ICON_SETTINGS: {
		struct point2 p[32];
		int i;

		for (i = 0; i < 32; i++) {
			float a = (float)M_PI * 2 * (i + 0.5f) / 32;
			float d = i % 4 < 2 ? 9.2f : 6.9f;

			p[i] = (struct point2){ X(10 + d * cosf(a)),
			    Y(10 + d * sinf(a)) };
		}
		polygon(s, p, 32, theme.dark ? 0xff98a4af : 0xff56616c);
		glass_ball(s, X(10), Y(10), 7 * u, 0xff6a7580, 0xffdde4ea);
		glass_ball(s, X(10), Y(10), 2.9f * u, 0xff1b3f9a, 0xff58b4f6);
		break;
	}
	case ICON_EDITOR:
		sheet(s, R(2.5f, 1.5f, 13, 17), u);
		line(s, X(5.5f), Y(6), X(9), Y(6), u, 0xff9aa3ac);
		line(s, X(5.5f), Y(9), X(11), Y(9), u, 0xff9aa3ac);
		line(s, X(5.5f), Y(12), X(8), Y(12), u, 0xff9aa3ac);
		line(s, X(17.6f), Y(5.6f), X(10.4f), Y(14.2f), 3.4f * u,
		    0xffb86a10);
		line(s, X(17.6f), Y(5.6f), X(10.4f), Y(14.2f), 2 * u,
		    0xfff7b83c);
		line(s, X(17), Y(5.2f), X(10.4f), Y(13.1f), 0.8f * u,
		    0xc0ffffff);
		line(s, X(10.2f), Y(14.4f), X(9.4f), Y(15.6f), 1.4f * u,
		    0xff3a3026);
		break;
	case ICON_CALCULATOR: {
		int i;

		r = R(3, 1.5f, 14, 17);
		round_fill(s, r, 2.4f * u, 2.4f * u, 0xfff2f5f7, 0xff87919b);
		round_line(s, r, 2.4f * u, 2.4f * u, 1, 0xff4a535c);
		r = R(4.8f, 3.4f, 10.4f, 4.4f);
		round_fill(s, r, u, u, 0xff16284a, 0xff24539c);
		shine(s, r, u, 0x60ffffff, 0x28ffffff);
		round_line(s, r, u, u, 1, 0xff0c1830);
		for (i = 0; i < 9; i++)
			line(s, X(6.3f + i % 3 * 3.7f), Y(10.2f + i / 3 * 2.8f),
			    X(6.5f + i % 3 * 3.7f), Y(10.2f + i / 3 * 2.8f),
			    2.2f * u, i % 3 == 2 ? 0xff2a6cc8 :
			    0xff4a535c);
		break;
	}
	case ICON_MONITOR:
		r = R(1.2f, 2.5f, 17.6f, 15);
		r = screen(s, r, u, 0xff1f4632, 0xff06120c);
		shine(s, r, 1.5f * u, 0x60ffffff, 0x18ffffff);
		{
			static const float at[7][2] = { { 3.4f, 11.5f },
			    { 6.2f, 11.5f }, { 7.8f, 6.2f }, { 10.2f, 14.6f },
			    { 12, 9.4f }, { 13.2f, 11.5f }, { 16.6f, 11.5f } };
			int i;

			for (i = 0; i < 6; i++)
				line(s, X(at[i][0]), Y(at[i][1]),
				    X(at[i + 1][0]), Y(at[i + 1][1]),
				    1.5f * u, 0xff62e08a);
		}
		break;
	case ICON_PAINT: {
		static const uint32_t dabs[4] = { 0xffe0473c, 0xfff2b632,
		    0xff46ad55, 0xff3f8be2 };
		int i;

		glass_ball(s, X(10), Y(10), 8.8f * u, 0xffb88a58, 0xfff0d8b2);
		for (i = 0; i < 4; i++) {
			float a = 3.0f + i * 1.05f;

			line(s, X(10 + 5.2f * cosf(a)), Y(10 + 5.2f * sinf(a)),
			    X(10.2f + 5.2f * cosf(a)), Y(10 + 5.2f * sinf(a)),
			    3.6f * u, dabs[i]);
		}
		line(s, X(12.4f), Y(14), X(12.6f), Y(14), 3 * u, 0xff5b4226);
		break;
	}
	case ICON_MINES: {
		int i;

		for (i = 0; i < 4; i++) {
			float a = (float)M_PI * i / 4;
			float dx = 8.6f * cosf(a), dy = 8.6f * sinf(a);

			line(s, X(10 - dx), Y(10 - dy), X(10 + dx), Y(10 + dy),
			    1.7f * u, theme.dark ? 0xffa9b4bf :
			    0xff5a6672);
		}
		glass_ball(s, X(10), Y(10), 6 * u, theme.dark ? 0xff39434e :
		    0xff161b21, theme.dark ? 0xffa9b4bf : 0xff7b8894);
		break;
	}
	case ICON_BRUSH:
		line(s, X(16.5f), Y(3.5f), X(9.5f), Y(10.5f), 2.6f * u,
		    0xffb0713a);
		line(s, X(8.6f), Y(11.4f), X(5), Y(15.5f), 4.4f * u,
		    theme.accent);
		line(s, X(5), Y(15.5f), X(3.2f), Y(17), 2 * u, theme.accent);
		break;
	case ICON_CUT:
		line(s, X(5), Y(3), X(12.5f), Y(13), w, theme.soft);
		line(s, X(15), Y(3), X(7.5f), Y(13), w, theme.soft);
		r = R(3.4f, 12.4f, 5, 5);
		round_line(s, r, 2.5f * u, 2.5f * u, w, theme.accent);
		r = R(11.6f, 12.4f, 5, 5);
		round_line(s, r, 2.5f * u, 2.5f * u, w, theme.accent);
		break;
	case ICON_COPY:
	case ICON_PASTE:
		r = R(3, 2.5f, 10, 12);
		round_fill(s, r, 1.6f * u, 1.6f * u, icon == ICON_PASTE ?
		    0xffc48a4a : theme.paper, icon == ICON_PASTE ? 0xffa06a30 :
		    theme.paper);
		round_line(s, r, 1.6f * u, 1.6f * u, 1.3f * u, theme.soft);
		r = R(7, 6, 10, 12);
		round_fill(s, r, 1.6f * u, 1.6f * u, theme.paper, theme.paper);
		round_line(s, r, 1.6f * u, 1.6f * u, 1.3f * u, theme.accent);
		break;
	case ICON_TRASH:
		r = R(4.5f, 6, 11, 12);
		round_fill(s, r, u, 2.4f * u, 0xffd5dce2, 0xff6d7882);
		/* It's round: the light is on one side of it. */
		fill(s, R(5.6f, 7, 1.4f, 9), 0x90ffffff);
		fill(s, R(13.4f, 7, 2, 9), 0x30000000);
		round_line(s, r, u, 2.4f * u, 1, 0xff56606a);
		line(s, X(8), Y(2.8f), X(12), Y(2.8f), 1.8f * u, 0xff66717b);
		line(s, X(3.2f), Y(4.9f), X(16.8f), Y(4.9f), 2.2f * u,
		    0xff56606a);
		line(s, X(3.6f), Y(4.5f), X(16.4f), Y(4.5f), u, 0xffe2e8ed);
		line(s, X(8), Y(9), X(8), Y(15), u, 0xff4c5660);
		line(s, X(12), Y(9), X(12), Y(15), u, 0xff4c5660);
		break;
	case ICON_CAMERA:
		r = R(1.5f, 5, 17, 12);
		round_fill(s, r, 2.6f * u, 2.6f * u, 0xffa3aeb8, 0xff343d46);
		shine(s, r, 2.6f * u, 0x60ffffff, 0x18ffffff);
		round_line(s, r, 2.6f * u, 2.6f * u, 1, 0xff2a323a);
		r = R(6.5f, 3, 7, 4);
		round_fill(s, r, 1.4f * u, 0, 0xff66717c, 0xff5c6771);
		glass_ball(s, X(10), Y(11), 4.4f * u, 0xff1b3f9a, 0xff8fd0ff);
		break;
	case ICON_COUNT:
		break;
	}
#undef X
#undef Y
#undef R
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
