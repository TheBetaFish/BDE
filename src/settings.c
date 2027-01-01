/* SPDX-License-Identifier: 0BSD */
#include <sys/stat.h>

#include <errno.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "desk.h"

struct settings settings;
struct theme theme;

const uint32_t accents[ACCENTS] = { 0xff2f74d0, 0xff7a55c7, 0xffc94f8f,
	0xffc8403a, 0xffd07a1e, 0xff3f9a4c, 0xff1f8f97, 0xff66717d };
const char *const accent_names[ACCENTS] = { "Blue", "Purple", "Pink", "Red",
	"Orange", "Green", "Teal", "Graphite" };
const uint32_t wall_colors[WALL_COLORS] = { 0xff1d3f7a, 0xff14181f, 0xff4a525b,
	0xff8d969f, 0xffd9dde1, 0xff4b2f7a, 0xff8a2f5c, 0xff8c2f2a, 0xffb0642a,
	0xff2f6b3a, 0xff1b6a70, 0xff5a4a3c };

/* Everything that's a number, with the values it may have. */
static const struct option {
	const char *name;
	size_t at;
	int usual, least, most;
} options[] = {
#define OPTION(name, usual, least, most) \
	{ #name, offsetof(struct settings, name), usual, least, most }
	OPTION(wallpaper, WALL_PLANET, 0, WALL_COUNT - 1),
	OPTION(fit, FIT_FILL, 0, FIT_TILE),
	OPTION(wall_color, 0, 0, WALL_COLORS - 1),
	OPTION(live, 1, 0, 1),
	OPTION(accent, 0, 0, ACCENTS - 1),
	OPTION(dark, 0, 0, 1),
	OPTION(motion, 2, 0, 3),
	OPTION(shape, SHAPE_SQUARE, 0, SHAPE_ROUNDER),
	OPTION(shadows, 1, 0, 1),
	OPTION(buttons_left, 0, 0, 1),
	OPTION(bar_top, 0, 0, 1),
	OPTION(bar_size, 1, 0, 2),
	OPTION(bar_look, BAR_STEEL, 0, BAR_PLAIN),
	OPTION(bar_center, 0, 0, 1),
	OPTION(bar_names, 1, 0, 1),
	OPTION(pins, 0x3, 0, 0xffff),
	OPTION(clock_24, 1, 0, 1),
	OPTION(clock_seconds, 0, 0, 1),
	OPTION(clock_date, 1, 0, 1),
	OPTION(mouse_speed, 5, 1, 9),
	OPTION(scroll_speed, 5, 1, 9),
	OPTION(natural, 0, 0, 1),
	OPTION(disks_open, 1, 0, 1),
	OPTION(left_handed, 0, 0, 1),
	OPTION(repeat_delay, 400, 150, 1000),
	OPTION(repeat_rate, 30, 5, 60),
	OPTION(term_size, 15, 10, 28),
	OPTION(term_colors, 0, 0, 4),
	OPTION(term_cursor, 0, 0, 2),
	OPTION(gpu, 1, 0, 1),
	OPTION(files_grid, 0, 0, 1),
	OPTION(files_hidden, 0, 0, 1),
	OPTION(files_sort, 0, 0, 2),
	OPTION(files_reverse, 0, 0, 1),
#undef OPTION
};
enum { OPTIONS = sizeof(options) / sizeof(*options) };

static int *
value_of(const struct option *o)
{
	return (int *)(void *)((char *)&settings + o->at);
}

static bool
settings_path(char *path, size_t size, const char *name)
{
	const char *config = getenv("XDG_CONFIG_HOME");
	int n;

	if (config != NULL && config[0] == '/')
		n = snprintf(path, size, "%s/bryair-desktop%s", config, name);
	else
		n = snprintf(path, size, "%s/.config/bryair-desktop%s",
		    home_folder(), name);
	return n > 0 && n < (int)size;
}

void
settings_reset(void)
{
	int i;

	for (i = 0; i < OPTIONS; i++)
		*value_of(&options[i]) = options[i].usual;
	settings.picture[0] = settings.apps[0] = '\0';
	settings.keyboard[0] = settings.keyboard2[0] =
	    settings.screens[0] = '\0';
}

void
settings_load(void)
{
	char path[PATH_MAX], row[PATH_MAX + 32], *value;
	FILE *f;
	int i;

	settings_reset();
	if (settings_path(path, sizeof(path), "/settings") &&
	    (f = fopen(path, "r")) != NULL) {
		while (fgets(row, sizeof(row), f) != NULL) {
			row[strcspn(row, "\n")] = '\0';
			value = strchr(row, '=');
			if (row[0] == '#' || value == NULL)
				continue;
			*value++ = '\0';
			if (strcmp(row, "picture") == 0)
				snprintf(settings.picture,
				    sizeof(settings.picture), "%s", value);
			if (strcmp(row, "apps") == 0)
				snprintf(settings.apps,
				    sizeof(settings.apps), "%s", value);
			if (strcmp(row, "keyboard") == 0)
				snprintf(settings.keyboard,
				    sizeof(settings.keyboard), "%.15s", value);
			if (strcmp(row, "screens") == 0)
				snprintf(settings.screens,
				    sizeof(settings.screens), "%.1023s", value);
			if (strcmp(row, "keyboard2") == 0)
				snprintf(settings.keyboard2,
				    sizeof(settings.keyboard2), "%.15s", value);
			/* Until everything became square, its name was this,
			 * and round was usual. */
			if (strcmp(row, "corners") == 0 &&
			    strcmp(value, "2") == 0)
				settings.shape = SHAPE_ROUNDER;
			for (i = 0; i < OPTIONS; i++) {
				long v;
				char *end;

				if (strcmp(row, options[i].name) != 0)
					continue;
				v = strtol(value, &end, 10);
				/* What makes no sense is left as usual. */
				if (end != value && *end == '\0' &&
				    v >= options[i].least &&
				    v <= options[i].most)
					*value_of(&options[i]) = (int)v;
			}
		}
		fclose(f);
	}
	theme_update();
}

static void
make_folders(char *path)
{
	char *p;

	for (p = path + 1; *p != '\0'; p++)
		if (*p == '/') {
			*p = '\0';
			mkdir(path, 0755);
			*p = '/';
		}
	mkdir(path, 0755);
}

void
settings_save(void)
{
	char path[PATH_MAX], new[PATH_MAX];
	bool ok = true;
	FILE *f;
	int i;

	if (!settings_path(path, sizeof(path), ""))
		return;
	make_folders(path);
	if (!settings_path(path, sizeof(path), "/settings") ||
	    !settings_path(new, sizeof(new), "/settings.new"))
		return;
	/* The old ones stay if this goes wrong. */
	f = fopen(new, "w");
	if (f == NULL) {
		fprintf(stderr, "bryair-desktop: %s: %s\n", new,
		    strerror(errno));
		return;
	}
	for (i = 0; i < OPTIONS; i++)
		fprintf(f, "%s=%d\n", options[i].name, *value_of(&options[i]));
	if (strchr(settings.picture, '\n') == NULL)
		fprintf(f, "picture=%s\n", settings.picture);
	fprintf(f, "apps=%s\n", settings.apps);
	fprintf(f, "screens=%s\n", settings.screens);
	fprintf(f, "keyboard=%s\nkeyboard2=%s\n", settings.keyboard,
	    settings.keyboard2);
	ok = !ferror(f);
	if (fclose(f) != 0 || !ok || rename(new, path) < 0) {
		fprintf(stderr, "bryair-desktop: can't save the settings: "
		    "%s\n", strerror(errno));
		remove(new);
	}
}

void
theme_update(void)
{
	static const struct theme light = {
		.paper = 0xfffdfdfe, .paper_other = 0xffeef2f6,
		.ink = 0xff1b2025, .soft = 0xff56606b, .line = 0xffd0d6db,
		.field = 0xffffffff,
		.steel = 0xffc9ced4, .rim = 0xff6b747e, .lip = 0xa0ffffff,
		.groove = 0xff9da5ad, .trough = 0xffb3bac1,
		.button_top = 0xfffdfdfe, .button_bottom = 0xffc6ccd2,
		.button_over = 0xffdbe2e8, .button_edge = 0xff5d6771,
		.title_top = 0xfff2f4f6, .title_ink = 0xff1b2025,
		.dim_top = 0xffd9dde1, .dim_ink = 0xff69727c,
		.shine = 0xe0ffffff,
		.frame = 0xff3a424a, .frame_dim = 0xff6f7881,
		.bar_top = 0xffeef1f3, .bar_bottom = 0xff9ea6ae,
	}, dark = {
		.dark = true,
		.paper = 0xff171b20, .paper_other = 0xff1f252b,
		.ink = 0xffe8edf2, .soft = 0xffa2acb7, .line = 0xff303840,
		.field = 0xff101317,
		.steel = 0xff3a424b, .rim = 0xff0a0d10, .lip = 0x26ffffff,
		.groove = 0xff22282e, .trough = 0xff20262c,
		.button_top = 0xff66717d, .button_bottom = 0xff414a54,
		.button_over = 0xff535e69, .button_edge = 0xff0d1013,
		.title_top = 0xff626d79, .title_ink = 0xfff2f5f8,
		.dim_top = 0xff424b54, .dim_ink = 0xff8f99a4,
		.shine = 0x40ffffff,
		.frame = 0xff060809, .frame_dim = 0xff0d1013,
		.bar_top = 0xff586370, .bar_bottom = 0xff272d34,
	};
	uint32_t c = accents[settings.accent];

	theme = settings.dark ? dark : light;
	theme.accent = c;
	theme.mark = theme.dark ? mix(c, 0xffffffff, 58, 100) : c;
	theme.accent_top = mix(c, 0xffffffff, 16, 100);
	theme.accent_bottom = mix(c, 0xff000000, 22, 100);
	theme.accent_edge = mix(c, 0xff000000, 48, 100);
	/* The logo's glass, in the color the user picked */
	theme.pane_top = mix(c, 0xff040814, 80, 100);
	theme.pane_bottom = mix(c, 0xff081022, 46, 100);
	theme.pane_ink = mix(c, 0xffffffff, 88, 100);
	theme.pane_soft = mix(c, 0xffffffff, 52, 100);
	theme.hover = mix(theme.paper, c, theme.dark ? 24 : 13, 100);
}
