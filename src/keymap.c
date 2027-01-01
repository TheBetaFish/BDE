/* SPDX-License-Identifier: 0BSD */
/* Tells Wayland programs what our keys type, in the text format that they
 * read, which is XKB's. It's made from the same table that we use. */
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "keymap.h"
#include "keys.h"

/* Keys that have a name instead of a character */
static const struct {
	int code;
	const char *name;
} named[] = {
	{ 1, "Escape" }, { 14, "BackSpace" }, { 28, "Return" },
	{ 29, "Control_L" }, { 42, "Shift_L" }, { 54, "Shift_R" },
	{ 56, "Alt_L" }, { 58, "Caps_Lock" }, { 59, "F1" }, { 60, "F2" },
	{ 61, "F3" }, { 62, "F4" }, { 63, "F5" }, { 64, "F6" }, { 65, "F7" },
	{ 66, "F8" }, { 67, "F9" }, { 68, "F10" }, { 87, "F11" },
	{ 88, "F12" }, { 55, "KP_Multiply" }, { 71, "KP_7" }, { 72, "KP_8" },
	{ 73, "KP_9" }, { 74, "KP_Subtract" }, { 75, "KP_4" }, { 76, "KP_5" },
	{ 77, "KP_6" }, { 78, "KP_Add" }, { 79, "KP_1" }, { 80, "KP_2" },
	{ 81, "KP_3" }, { 82, "KP_0" }, { 83, "KP_Decimal" },
	{ 96, "KP_Enter" }, { 97, "Control_R" }, { 98, "KP_Divide" },
	{ 99, "Print" }, { 102, "Home" }, { 103, "Up" },
	{ 104, "Prior" }, { 105, "Left" }, { 106, "Right" }, { 107, "End" },
	{ 108, "Down" }, { 109, "Next" }, { 110, "Insert" },
	{ 111, "Delete" }, { 113, "XF86AudioMute" },
	{ 114, "XF86AudioLowerVolume" }, { 115, "XF86AudioRaiseVolume" },
	{ 119, "Pause" }, { 125, "Super_L" }, { 126, "Super_R" },
	{ 127, "Menu" }, { 158, "XF86Back" }, { 159, "XF86Forward" },
	{ 163, "XF86AudioNext" }, { 164, "XF86AudioPlay" },
	{ 165, "XF86AudioPrev" },
};

/* Accents that wait for a letter, by their number in Unicode */
static const struct {
	uint16_t accent;
	const char *name;
} dead[] = {
	{ 0x300, "dead_grave" }, { 0x301, "dead_acute" },
	{ 0x302, "dead_circumflex" }, { 0x303, "dead_tilde" },
	{ 0x306, "dead_breve" }, { 0x307, "dead_abovedot" },
	{ 0x308, "dead_diaeresis" }, { 0x30a, "dead_abovering" },
	{ 0x30b, "dead_doubleacute" }, { 0x30c, "dead_caron" },
	{ 0x327, "dead_cedilla" }, { 0x328, "dead_ogonek" },
};

static size_t used, space;
static char *into;

#define FOUR	"map[Shift] = Level2; map[LevelThree] = Level3; " \
		"map[Shift+LevelThree] = Level4; " \
		"level_name[Level1] = \"Base\"; level_name[Level2] = \"Shift\"; " \
		"level_name[Level3] = \"AltGr\"; " \
		"level_name[Level4] = \"AltGr and Shift\"; "

static void __attribute__((format(printf, 1, 2)))
put(const char *format, ...)
{
	va_list ap;
	int n;

	va_start(ap, format);
	n = vsnprintf(into + used, space - used, format, ap);
	va_end(ap);
	if (n > 0 && used + (size_t)n < space)
		used += (size_t)n;
}

static bool
is_letter(const uint32_t *pair)
{
	/* As key_from_code() decides it: does Caps Lock change it? */
	return key_capital(pair[0]) == pair[1] && pair[1] != pair[0];
}

/* What one key types with one layout */
static void
put_key(const uint32_t *key, int group)
{
	int n = key[2] != 0 ? LEVELS : 2, i;
	size_t k;

	put(" type[Group%d] = \"%s\", symbols[Group%d] = [", group, n == 2 ?
	    (is_letter(key) ? "ALPHABETIC" : "TWO_LEVEL") : !is_letter(key) ?
	    "FOUR_LEVEL" : is_letter(key + 2) ? "FOUR_LEVEL_ALPHABETIC" :
	    "FOUR_LEVEL_SEMIALPHABETIC", group);
	for (i = 0; i < n; i++) {
		put("%s", i > 0 ? ", " : " ");
		if (key[i] & KEY_DEAD) {
			for (k = 0; k < sizeof(dead) / sizeof(*dead) - 1; k++)
				if (dead[k].accent == (key[i] & 0xffff))
					break;
			put("%s", dead[k].name);
		} else if (key[i] == 0)
			put("NoSymbol");
		else
			put("0x%x", key[i] < 256 ? key[i] : 0x1000000 | key[i]);
	}
	put(" ]");
}

size_t
keymap_make(char *text, size_t room)
{
	int code;
	size_t i;

	used = 0;
	into = text;
	space = room;
	put("xkb_keymap {\nxkb_keycodes \"bde\" {\nminimum = 8;\n"
	    "maximum = 255;\n");
	for (code = 1; code < 248; code++)
		put("<K%d> = %d;\n", code, code + 8);
	put("indicator 1 = \"Caps Lock\";\n};\n"
	    "xkb_types \"bde\" {\nvirtual_modifiers Alt, Super, LevelThree;\n"
	    "type \"ONE_LEVEL\" { modifiers = none; "
	    "level_name[Level1] = \"Any\"; };\n"
	    "type \"TWO_LEVEL\" { modifiers = Shift; map[Shift] = Level2; "
	    "level_name[Level1] = \"Base\"; level_name[Level2] = \"Shift\"; "
	    "};\n"
	    "type \"ALPHABETIC\" { modifiers = Shift+Lock; "
	    "map[Shift] = Level2; map[Lock] = Level2; "
	    "level_name[Level1] = \"Base\"; level_name[Level2] = \"Caps\"; "
	    "};\n"
	    "type \"FOUR_LEVEL\" { modifiers = Shift+LevelThree; "
	    FOUR "};\n"
	    "type \"FOUR_LEVEL_SEMIALPHABETIC\" { "
	    "modifiers = Shift+Lock+LevelThree; map[Lock] = Level2; "
	    "map[Lock+LevelThree] = Level3; "
	    "map[Lock+Shift+LevelThree] = Level4; " FOUR "};\n"
	    "type \"FOUR_LEVEL_ALPHABETIC\" { "
	    "modifiers = Shift+Lock+LevelThree; map[Lock] = Level2; "
	    "map[Lock+LevelThree] = Level4; "
	    "map[Lock+Shift+LevelThree] = Level3; " FOUR "};\n};\n"
	    "xkb_compatibility \"bde\" {\nvirtual_modifiers Alt, Super, LevelThree;\n"
	    "interpret.useModMapMods = AnyLevel;\n"
	    "interpret.repeat = False;\n"
	    "interpret Alt_L+AnyOf(all) { virtualModifier = Alt; "
	    "action = SetMods(modifiers=modMapMods,clearLocks); };\n"
	    "interpret Alt_R+AnyOf(all) { virtualModifier = Alt; "
	    "action = SetMods(modifiers=modMapMods,clearLocks); };\n"
	    "interpret Super_L+AnyOf(all) { virtualModifier = Super; "
	    "action = SetMods(modifiers=modMapMods,clearLocks); };\n"
	    "interpret Super_R+AnyOf(all) { virtualModifier = Super; "
	    "action = SetMods(modifiers=modMapMods,clearLocks); };\n"
	    "interpret ISO_Level3_Shift+AnyOf(all) { "
	    "virtualModifier = LevelThree; "
	    "action = SetMods(modifiers=modMapMods,clearLocks); };\n"
	    "interpret Caps_Lock+AnyOfOrNone(all) { "
	    "action = LockMods(modifiers=Lock); };\n"
	    "interpret Any+AnyOf(all) { "
	    "action = SetMods(modifiers=modMapMods,clearLocks); };\n"
	    "indicator \"Caps Lock\" { whichModState = locked; "
	    "modifiers = Lock; };\n};\n"
	    "xkb_symbols \"bde\" {\nname[Group1] = \"%s\";\n",
	    keys_layout(0)->name);
	if (keys_layout(1) != NULL)
		put("name[Group2] = \"%s\";\n", keys_layout(1)->name);
	put("key <K15> { [ Tab, ISO_Left_Tab ] };\nkey <K57> { [ space ] };\n"
	    "key <K100> { [ %s ] };\n", keys_altgr() ? "ISO_Level3_Shift" :
	    "Alt_R");
	for (code = 1; code < KEY_CODES; code++) {
		const uint32_t *one = keys_table(0)[code];
		const uint32_t *two = keys_table(1)[code];

		if (one[0] == 0)
			continue;
		put("key <K%d> {", code);
		put_key(one, 1);
		if (keys_layout(1) != NULL) {
			put(",");
			put_key(two[0] != 0 ? two : one, 2);
		}
		put(" };\n");
	}
	for (i = 0; i < sizeof(named) / sizeof(*named); i++)
		put("key <K%d> { [ %s ] };\n", named[i].code, named[i].name);
	put("modifier_map Shift { <K42>, <K54> };\n"
	    "modifier_map Lock { <K58> };\n"
	    "modifier_map Control { <K29>, <K97> };\n"
	    "modifier_map Mod1 { <K56>%s };\n"
	    "modifier_map Mod4 { <K125>, <K126> };\n%s};\n};\n",
	    keys_altgr() ? "" : ", <K100>",
	    keys_altgr() ? "modifier_map Mod5 { <K100> };\n" : "");
	return used + 1;
}
