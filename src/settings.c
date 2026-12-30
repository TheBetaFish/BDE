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
	OPTION(left_handed, 0, 0, 1),
	OPTION(repeat_delay, 400, 150, 1000),
	OPTION(repeat_rate, 30, 5, 60),
	OPTION(term_size, 15, 10, 28),
	OPTION(term_colors, 0, 0, 4),
	OPTION(term_cursor, 0, 0, 2),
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
		.paper = 0xfffbfcfd, .paper_other = 0xfff2f5f7,
		.ink = 0xff23272b, .soft = 0xff6a737c, .line = 0xffc6ccd2,
		.field = 0xffffffff,
		.panel_top = 0xfffafbfc, .panel_bottom = 0xffe6eaed,
		.button_top = 0xfffbfcfc, .button_bottom = 0xffcdd2d7,
		.button_over = 0xffe2e7ea, .button_edge = 0xff7f868e,
		.title_top = 0xfff3f5f7, .title_bottom = 0xffb3bac2,
		.title_ink = 0xff23272b, .shine = 0xb0ffffff,
		.dim_top = 0xffeceeef, .dim_bottom = 0xffd9dcdf,
		.dim_ink = 0xff7d848b,
		.frame = 0xff525a63, .frame_dim = 0xff9aa1a8,
		.bar_top = 0xffe9edf0, .bar_bottom = 0xff969ea7,
	}, dark = {
		.dark = true,
		.paper = 0xff1c2128, .paper_other = 0xff22282f,
		.ink = 0xffe4e9ee, .soft = 0xff97a1ac, .line = 0xff3a434d,
		.field = 0xff15191f,
		.panel_top = 0xff2b323a, .panel_bottom = 0xff222830,
		.button_top = 0xff4a545f, .button_bottom = 0xff343c46,
		.button_over = 0xff465059, .button_edge = 0xff12161b,
		.title_top = 0xff56606b, .title_bottom = 0xff323a43,
		.title_ink = 0xfff0f3f6, .shine = 0x30ffffff,
		.dim_top = 0xff333a43, .dim_bottom = 0xff2a3038,
		.dim_ink = 0xff858f9a,
		.frame = 0xff0b0e12, .frame_dim = 0xff14181d,
		.bar_top = 0xff4c5661, .bar_bottom = 0xff242a32,
	};
	uint32_t c = accents[settings.accent];

	theme = settings.dark ? dark : light;
	theme.accent = c;
	theme.accent_top = mix(c, 0xffffffff, 16, 100);
	theme.accent_bottom = mix(c, 0xff000000, 22, 100);
	theme.accent_edge = mix(c, 0xff000000, 48, 100);
	theme.hover = mix(theme.paper, c, theme.dark ? 24 : 13, 100);
}
