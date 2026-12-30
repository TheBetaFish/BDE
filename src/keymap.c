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
	{ 99, "Print" }, { 100, "Alt_R" }, { 102, "Home" }, { 103, "Up" },
	{ 104, "Prior" }, { 105, "Left" }, { 106, "Right" }, { 107, "End" },
	{ 108, "Down" }, { 109, "Next" }, { 110, "Insert" },
	{ 111, "Delete" }, { 113, "XF86AudioMute" },
	{ 114, "XF86AudioLowerVolume" }, { 115, "XF86AudioRaiseVolume" },
	{ 119, "Pause" }, { 125, "Super_L" }, { 126, "Super_R" },
	{ 127, "Menu" }, { 158, "XF86Back" }, { 159, "XF86Forward" },
	{ 163, "XF86AudioNext" }, { 164, "XF86AudioPlay" },
	{ 165, "XF86AudioPrev" },
};

static size_t used, space;
static char *into;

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
	    "xkb_types \"bde\" {\nvirtual_modifiers Alt, Super;\n"
	    "type \"ONE_LEVEL\" { modifiers = none; "
	    "level_name[Level1] = \"Any\"; };\n"
	    "type \"TWO_LEVEL\" { modifiers = Shift; map[Shift] = Level2; "
	    "level_name[Level1] = \"Base\"; level_name[Level2] = \"Shift\"; "
	    "};\n"
	    "type \"ALPHABETIC\" { modifiers = Shift+Lock; "
	    "map[Shift] = Level2; map[Lock] = Level2; "
	    "level_name[Level1] = \"Base\"; level_name[Level2] = \"Caps\"; "
	    "};\n};\n"
	    "xkb_compatibility \"bde\" {\nvirtual_modifiers Alt, Super;\n"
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
	    "interpret Caps_Lock+AnyOfOrNone(all) { "
	    "action = LockMods(modifiers=Lock); };\n"
	    "interpret Any+AnyOf(all) { "
	    "action = SetMods(modifiers=modMapMods,clearLocks); };\n"
	    "indicator \"Caps Lock\" { whichModState = locked; "
	    "modifiers = Lock; };\n};\n"
	    "xkb_symbols \"bde\" {\nname[Group1] = \"English (US)\";\n");
	for (code = 1; code < 128; code++) {
		struct key low = key_from_code(code, 0, false);
		struct key high = key_from_code(code, MOD_SHIFT, false);

		for (i = 0; i < sizeof(named) / sizeof(*named); i++)
			if (named[i].code == code)
				break;
		if (code == 15)
			put("key <K15> { [ Tab, ISO_Left_Tab ] };\n");
		else if (i < sizeof(named) / sizeof(*named) || low.ch < ' ' ||
		    low.ch > 126)
			continue;	/* the others come below */
		else
			put("key <K%d> { type = \"%s\", [ 0x%x, 0x%x ] };\n",
			    code, low.ch >= 'a' && low.ch <= 'z' ?
			    "ALPHABETIC" : "TWO_LEVEL", low.ch, high.ch);
	}
	for (i = 0; i < sizeof(named) / sizeof(*named); i++)
		put("key <K%d> { [ %s ] };\n", named[i].code, named[i].name);
	put("modifier_map Shift { <K42>, <K54> };\n"
	    "modifier_map Lock { <K58> };\n"
	    "modifier_map Control { <K29>, <K97> };\n"
	    "modifier_map Mod1 { <K56>, <K100> };\n"
	    "modifier_map Mod4 { <K125>, <K126> };\n};\n};\n");
	return used + 1;
}
