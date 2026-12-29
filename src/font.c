/* SPDX-License-Identifier: 0BSD */
/*
 * bryairBSD's own typeface. Every letter is a pen stroke of even width, given
 * as a few lines and curves, so it can be drawn at any size and weight.
 *
 * The numbers are in hundredths of the text size, with y going up from the
 * baseline. They describe the middle of the stroke. The pen's commands are:
 *   M x y			go there without drawing
 *   L x y ...			lines
 *   Q cx cy x y		a curve with one control point
 *   C ax ay bx by x y		a curve with two
 *   O cx cy rx ry from to	part of an ellipse, in degrees
 */
#include <math.h>
#include <stdlib.h>
#include <string.h>

#include "gfx.h"

enum { XHEIGHT = 50, CAPS = 70, BELOW = -20, HIGHER = 17 };

static const char *const letters[95] = {
	[' ' - 32] = "",
	['!' - 32] = "M0 70 L0 22 M0 0 L0 1",
	['"' - 32] = "M0 70 L0 52 M14 70 L14 52",
	['#' - 32] = "M14 68 L8 2 M34 68 L28 2 M2 46 L42 46 M0 24 L40 24",
	['$' - 32] = "M37 57 C32 70 3 70 3 51 C3 32 39 40 39 19 C39 0 6 0 0 13 M20 78 L20 -8",
	['%' - 32] = "O12 56 12 14 0 360 O48 14 12 14 0 360 M50 70 L10 0",
	['&' - 32] = "M52 0 L10 46 C2 56 8 70 20 70 C32 70 37 56 28 47 L10 33 C-6 20 0 0 19 0 C34 0 46 14 46 32",
	['\'' - 32] = "M0 70 L0 52",
	['(' - 32] = "M14 76 C-4 52 -4 14 14 -12",
	[')' - 32] = "M0 76 C18 52 18 14 0 -12",
	['*' - 32] = "M14 70 L14 42 M2 63 L26 49 M26 63 L2 49",
	['+' - 32] = "M18 48 L18 12 M0 30 L36 30",
	[',' - 32] = "M5 2 L0 -12",
	['-' - 32] = "M0 28 L22 28",
	['.' - 32] = "M0 0 L0 1",
	['/' - 32] = "M0 -6 L28 76",
	['0' - 32] = "O21 35 21 35 0 360",
	['1' - 32] = "M4 56 L22 70 L22 0",
	['2' - 32] = "M1 54 C3 75 40 76 40 51 C40 34 12 20 0 0 L42 0",
	['3' - 32] = "M2 60 C8 74 38 74 38 54 C38 42 28 38 15 38 C30 38 41 32 41 19 C41 -6 5 -6 0 12",
	['4' - 32] = "M33 0 L33 70 L0 20 L44 20",
	['5' - 32] = "M38 70 L6 70 L3 38 C14 48 42 46 42 22 C42 -6 7 -6 0 10",
	['6' - 32] = "O21 22 21 22 0 360 M34 70 C16 58 0 42 0 22",
	['7' - 32] = "M0 70 L41 70 L14 0",
	['8' - 32] = "O21 53 17 17 0 360 O21 18 21 18 0 360",
	['9' - 32] = "O21 48 21 22 0 360 M42 48 C42 28 26 12 8 0",
	[':' - 32] = "M0 0 L0 1 M0 43 L0 44",
	[';' - 32] = "M5 2 L0 -12 M5 43 L5 44",
	['<' - 32] = "M32 50 L0 30 L32 10",
	['=' - 32] = "M0 39 L36 39 M0 21 L36 21",
	['>' - 32] = "M0 50 L32 30 L0 10",
	['?' - 32] = "M0 56 C4 75 36 74 36 52 C36 38 17 38 17 21 M17 0 L17 1",
	['@' - 32] = "O32 27 11 13 0 360 M43 40 L43 20 C44 10 60 12 60 30 C60 54 48 66 31 66 C12 66 0 50 0 28 C0 0 24 -14 48 -5",
	['A' - 32] = "M0 0 L27 70 L54 0 M10 24 L44 24",
	['B' - 32] = "M0 0 L0 70 L24 70 O24 54 17 16 90 -90 M0 38 L25 38 O25 19 20 19 90 -90 L0 0",
	['C' - 32] = "O31 35 31 35 48 312",
	['D' - 32] = "M0 0 L0 70 L18 70 O18 35 35 35 90 -90 L0 0",
	['E' - 32] = "M38 70 L0 70 L0 0 L39 0 M0 37 L34 37",
	['F' - 32] = "M38 70 L0 70 L0 0 M0 35 L33 35",
	['G' - 32] = "O31 35 31 35 48 360 L36 35",
	['H' - 32] = "M0 70 L0 0 M48 70 L48 0 M0 37 L48 37",
	['I' - 32] = "M0 70 L0 0",
	['J' - 32] = "M28 70 L28 18 O14 18 14 18 0 -170",
	['K' - 32] = "M0 70 L0 0 M42 70 L0 26 M14 41 L45 0",
	['L' - 32] = "M0 70 L0 0 L36 0",
	['M' - 32] = "M0 0 L0 70 L30 18 L60 70 L60 0",
	['N' - 32] = "M0 0 L0 70 L48 0 L48 70",
	['O' - 32] = "O33 35 33 35 0 360",
	['P' - 32] = "M0 0 L0 70 L24 70 O24 51 19 19 90 -90 L0 32",
	['Q' - 32] = "O33 35 33 35 0 360 M42 17 L62 -4",
	['R' - 32] = "M0 0 L0 70 L24 70 O24 51 19 19 90 -90 L0 32 M22 32 L45 0",
	['S' - 32] = "M41 57 C35 74 3 75 3 53 C3 30 44 41 44 18 C44 -5 6 -6 0 14",
	['T' - 32] = "M0 70 L50 70 M25 70 L25 0",
	['U' - 32] = "M0 70 L0 24 O24 24 24 24 180 360 L48 70",
	['V' - 32] = "M0 70 L26 0 L52 70",
	['W' - 32] = "M0 70 L19 0 L38 62 L57 0 L76 70",
	['X' - 32] = "M0 70 L46 0 M46 70 L0 0",
	['Y' - 32] = "M0 70 L24 34 L48 70 M24 34 L24 0",
	['Z' - 32] = "M2 70 L44 70 L0 0 L46 0",
	['[' - 32] = "M14 76 L0 76 L0 -12 L14 -12",
	['\\' - 32] = "M0 76 L28 -6",
	[']' - 32] = "M0 76 L14 76 L14 -12 L0 -12",
	['^' - 32] = "M0 42 L16 70 L32 42",
	['_' - 32] = "M0 -10 L44 -10",
	['`' - 32] = "M0 72 L10 60",
	['a' - 32] = "O20 25 20 25 0 360 M40 50 L40 0",
	['b' - 32] = "M0 70 L0 0 O20 25 20 25 0 360",
	['c' - 32] = "O20 25 20 25 52 308",
	['d' - 32] = "O20 25 20 25 0 360 M40 70 L40 0",
	['e' - 32] = "M0 27 L40 27 O20 25 20 25 5 316",
	['f' - 32] = "M24 70 C12 72 9 66 9 55 L9 0 M0 50 L22 50",
	['g' - 32] = "O20 25 20 25 0 360 M40 50 L40 -2 C40 -24 12 -24 4 -14",
	['h' - 32] = "M0 70 L0 0 M0 31 O18 31 18 19 180 0 L36 0",
	['i' - 32] = "M0 50 L0 0 M0 68 L0 69",
	['j' - 32] = "M10 50 L10 -8 C10 -18 6 -20 0 -20 M10 68 L10 69",
	['k' - 32] = "M0 70 L0 0 M32 50 L0 19 M12 31 L35 0",
	['l' - 32] = "M0 70 L0 0",
	['m' - 32] = "M0 50 L0 0 M0 35 O14 35 14 15 180 0 L28 0 M28 35 O42 35 14 15 180 0 L56 0",
	['n' - 32] = "M0 50 L0 0 M0 31 O18 31 18 19 180 0 L36 0",
	['o' - 32] = "O21 25 21 25 0 360",
	['p' - 32] = "M0 50 L0 -20 O20 25 20 25 0 360",
	['q' - 32] = "O20 25 20 25 0 360 M40 50 L40 -20",
	['r' - 32] = "M0 50 L0 0 M0 30 C1 44 9 51 22 50",
	['s' - 32] = "M31 41 C27 53 3 53 3 38 C3 23 33 29 33 13 C33 -4 4 -4 0 10",
	['t' - 32] = "M9 66 L9 13 C9 2 14 0 24 0 M0 50 L23 50",
	['u' - 32] = "M0 50 L0 19 O18 19 18 19 180 360 M36 50 L36 0",
	['v' - 32] = "M0 50 L19 0 L38 50",
	['w' - 32] = "M0 50 L14 0 L28 46 L42 0 L56 50",
	['x' - 32] = "M0 50 L35 0 M35 50 L0 0",
	['y' - 32] = "M0 50 L19 2 M38 50 L16 -9 C12 -19 8 -20 1 -20",
	['z' - 32] = "M1 50 L33 50 L0 0 L34 0",
	['{' - 32] = "M18 76 C6 76 9 68 9 52 C9 38 8 32 0 32 C8 32 9 26 9 12 C9 -4 6 -12 18 -12",
	['|' - 32] = "M0 76 L0 -14",
	['}' - 32] = "M0 76 C12 76 9 68 9 52 C9 38 10 32 18 32 C10 32 9 26 9 12 C9 -4 12 -12 0 -12",
	['~' - 32] = "M0 26 C8 40 16 34 20 30 C24 26 32 20 40 34",
};

/* In a terminal the narrow letters get feet, and zero gets a dot, so that
 * lines of code can be read. */
static const struct {
	char ch;
	const char *pen;
} mono_letters[] = {
	{ 'i', "M4 50 L19 50 L19 0 M2 0 L36 0 M18 68 L18 69" },
	{ 'l', "M4 70 L19 70 L19 0 M2 0 L36 0" },
	{ 'I', "M2 70 L34 70 M18 70 L18 0 M2 0 L34 0" },
	{ '1', "M4 58 L20 70 L20 0 M4 0 L36 0" },
	{ '0', "O19 35 19 35 0 360 M19 33 L19 37" },
	{ 'j', "M8 50 L24 50 L24 -6 C24 -18 16 -20 6 -20 M23 68 L23 69" },
	{ 'r', "M4 50 L4 0 M4 30 C5 44 14 52 32 49" },
	{ 'f', "M34 70 C18 72 13 66 13 55 L13 0 M0 50 L32 50" },
	{ 't', "M12 66 L12 13 C12 2 18 0 34 0 M0 50 L33 50" },
};

/* Characters beyond ASCII. */
static const struct {
	uint32_t ch;
	const char *pen;
} others[] = {
	{ 0x00a1, "M0 50 L0 49 M0 28 L0 -20" },
	{ 0x00bf, "M19 50 L19 49 M19 29 C19 12 0 12 0 -2 C0 -24 32 -25 36 -6" },
	{ 0x00a2, "O20 25 20 25 52 308 M21 60 L21 -10" },
	{ 0x00a3, "M36 58 C32 74 10 74 10 54 L10 14 C10 6 6 2 0 0 L38 0 M0 34 L28 34" },
	{ 0x00a4, "O20 32 13 13 0 360 M4 48 L10 42 M36 48 L30 42 M4 16 L10 22 M36 16 L30 22" },
	{ 0x00a5, "M0 70 L22 36 L44 70 M22 36 L22 0 M4 32 L40 32 M4 17 L40 17" },
	{ 0x00a6, "M0 76 L0 42 M0 20 L0 -14" },
	{ 0x00a7, "M30 62 C26 74 4 74 4 60 C4 46 34 44 34 28 C34 18 24 14 20 14 M14 48 C6 46 0 42 0 34 C0 20 30 18 30 2 C30 -12 6 -12 2 0" },
	{ 0x00aa, "O10 58 10 11 0 360 M20 70 L20 46 M0 36 L20 36" },
	{ 0x00ba, "O10 58 10 11 0 360 M0 36 L20 36" },
	{ 0x00ab, "M14 44 L0 28 L14 12 M30 44 L16 28 L30 12" },
	{ 0x00bb, "M0 44 L14 28 L0 12 M16 44 L30 28 L16 12" },
	{ 0x2039, "M14 44 L0 28 L14 12" },
	{ 0x203a, "M0 44 L14 28 L0 12" },
	{ 0x00ac, "M0 34 L36 34 L36 18" },
	{ 0x00ae, "O33 35 33 35 0 360 M24 18 L24 52 L34 52 O34 43 9 9 90 -90 L24 34 M35 34 L44 18" },
	{ 0x00b1, "M18 58 L18 24 M0 41 L36 41 M0 4 L36 4" },
	{ 0x00b2, "M0 64 C2 74 20 74 20 62 C20 54 6 46 0 38 L21 38" },
	{ 0x00b3, "M1 66 C5 73 19 73 19 63 C19 57 14 55 9 55 C15 55 20 52 20 46 C20 35 3 35 0 43" },
	{ 0x00b9, "M0 64 L9 70 L9 38" },
	{ 0x00b5, "M0 50 L0 -20 M0 19 O18 19 18 19 180 360 M36 50 L36 0" },
	{ 0x00b6, "M36 -10 L36 70 L18 70 O18 52 18 18 90 270 L22 34 M22 70 L22 -10" },
	{ 0x00bc, "M0 64 L9 70 L9 38 M50 70 L10 0 M50 0 L50 32 L34 10 L56 10" },
	{ 0x00bd, "M0 64 L9 70 L9 38 M48 70 L8 0 M36 26 C38 36 56 36 56 24 C56 16 42 8 36 0 L57 0" },
	{ 0x00be, "M1 66 C5 73 19 73 19 63 C19 57 14 55 9 55 C15 55 20 52 20 46 C20 35 3 35 0 43 M56 70 L16 0 M56 0 L56 32 L40 10 L62 10" },
	{ 0x00f7, "M0 30 L36 30 M18 48 L18 49 M18 11 L18 12" },
	{ 0x00c6, "M0 0 L32 70 L74 70 M40 70 L40 0 L75 0 M40 37 L70 37 M11 24 L40 24" },
	{ 0x00e6, "O18 25 18 25 0 360 M36 50 L36 0 M36 27 L72 27 O54 25 18 25 5 316" },
	{ 0x0152, "M72 70 L33 70 O33 35 33 35 90 270 L73 0 M42 70 L42 0 M42 37 L68 37" },
	{ 0x0153, "O20 25 20 25 0 360 M40 27 L78 27 O59 25 19 25 5 316" },
	{ 0x00d8, "O33 35 33 35 0 360 M8 -4 L58 74" },
	{ 0x00f8, "O21 25 21 25 0 360 M4 -4 L38 54" },
	{ 0x00d0, "M6 0 L6 70 L24 70 O24 35 35 35 90 -90 L6 0 M0 37 L28 37" },
	{ 0x0110, "M6 0 L6 70 L24 70 O24 35 35 35 90 -90 L6 0 M0 37 L28 37" },
	{ 0x00f0, "O20 23 20 23 0 360 M40 24 C40 46 28 62 10 72 M8 54 L34 68" },
	{ 0x0111, "O20 25 20 25 0 360 M40 70 L40 0 M22 60 L50 60" },
	{ 0x00de, "M0 0 L0 70 M0 56 L24 56 O24 36 20 20 90 -90 L0 16" },
	{ 0x00fe, "M0 70 L0 -20 O20 25 20 25 0 360" },
	{ 0x00df, "M0 0 L0 52 C0 76 34 76 34 56 C34 44 20 42 20 34 C20 26 40 26 40 13 C40 -3 20 -3 15 4" },
	{ 0x1e9e, "M0 0 L0 48 C0 78 38 78 44 64 L26 42 C54 42 52 0 28 0 L17 2" },
	{ 0x0141, "M6 70 L6 0 L42 0 M0 26 L24 42" },
	{ 0x0142, "M8 70 L8 0 M0 27 L16 42" },
	{ 0x0126, "M6 70 L6 0 M54 70 L54 0 M6 37 L54 37 M0 55 L60 55" },
	{ 0x0127, "M6 70 L6 0 M6 31 O24 31 18 19 180 0 L42 0 M0 60 L24 60" },
	{ 0x0131, "M0 50 L0 0" },
	{ 0x0237, "M10 50 L10 -8 C10 -18 6 -20 0 -20" },
	{ 0x014a, "M0 0 L0 70 M0 48 O24 46 24 24 180 0 L48 -4 C48 -16 40 -20 30 -18" },
	{ 0x014b, "M0 50 L0 0 M0 31 O18 31 18 19 180 0 L36 -6 C36 -18 30 -20 22 -19" },
	{ 0x0166, "M0 70 L50 70 M25 70 L25 0 M10 35 L40 35" },
	{ 0x0167, "M9 66 L9 13 C9 2 14 0 24 0 M0 50 L23 50 M0 28 L20 28" },
	{ 0x0138, "M0 50 L0 0 M32 50 L0 19 M12 31 L35 0" },
	{ 0x0140, "M0 70 L0 0 M14 34 L14 35" },
	{ 0x013f, "M0 70 L0 0 L36 0 M22 34 L22 35" },
	{ 0x0149, "M4 70 L0 58 M10 50 L10 0 M10 31 O28 31 18 19 180 0 L46 0" },
	{ 0x010f, "O20 25 20 25 0 360 M40 70 L40 0 M53 72 L49 58" },
	{ 0x013e, "M0 70 L0 0 M13 72 L9 58" },
	{ 0x0165, "M9 66 L9 13 C9 2 14 0 24 0 M0 50 L23 50 M24 74 L20 62" },
	{ 0x013d, "M0 70 L0 0 L36 0 M20 72 L16 58" },
	{ 0x20ac, "M46 61 C36 74 10 74 10 35 C10 -4 36 -4 46 9 M0 43 L32 43 M0 28 L30 28" },
	{ 0x20bf, "M4 0 L4 70 L26 70 O26 54 17 16 90 -90 M4 38 L27 38 O27 19 20 19 90 -90 L4 0 M12 70 L12 80 M24 70 L24 80 M12 0 L12 -10 M24 0 L24 -10" },
	{ 0x2122, "M0 70 L24 70 M12 70 L12 42 M34 42 L34 70 L45 52 L56 70 L56 42" },
	{ 0x201a, "M5 2 L0 -12" },
	{ 0x201e, "M5 2 L0 -12 M18 2 L13 -12" },
	{ 0x2020, "M16 70 L16 -10 M0 48 L32 48" },
	{ 0x2021, "M16 70 L16 -10 M0 50 L32 50 M0 12 L32 12" },
	{ 0x2030, "O12 56 12 14 0 360 O48 14 12 14 0 360 M50 70 L10 0 O80 14 12 14 0 360" },
	{ 0x2212, "M0 30 L36 30" },
	{ 0x2248, "M0 38 C8 48 16 44 20 40 C24 36 32 32 40 42 M0 18 C8 28 16 24 20 20 C24 16 32 12 40 22" },
	{ 0x2260, "M0 39 L36 39 M0 21 L36 21 M10 6 L26 54" },
	{ 0x2264, "M32 60 L0 40 L32 20 M0 4 L32 4" },
	{ 0x2265, "M0 60 L32 40 L0 20 M0 4 L32 4" },
	{ 0x221e, "M34 30 C24 48 0 50 0 30 C0 10 24 12 34 30 C44 48 68 50 68 30 C68 10 44 12 34 30" },
	{ 0x221a, "M0 34 L8 38 L20 0 L36 76 L56 76" },
	{ 0x2211, "M42 70 L0 70 L24 35 L0 0 L44 0" },
	{ 0x2202, "O20 22 20 22 0 360 M40 22 C44 60 26 78 6 66" },
	{ 0x222b, "M30 74 C18 82 16 70 16 60 L14 0 C14 -12 10 -20 0 -14" },
	{ 0x2194, "M0 30 L56 30 M14 44 L0 30 L14 16 M42 44 L56 30 L42 16" },
	{ 0x2717, "M0 60 L40 4 M38 58 L2 4" },
	{ 0x2605, "M30 70 L38 45 L62 45 L43 30 L50 5 L30 20 L10 5 L17 30 L-2 45 L22 45 L30 70" },
	{ 0x2665, "M30 4 C-14 36 2 66 20 62 C26 60 29 56 30 50 C31 56 34 60 40 62 C58 66 74 36 30 4" },
	{ 0x266a, "O9 6 9 7 0 360 M18 6 L18 70 C22 56 36 54 34 38" },
	{ 0x0393, "M0 0 L0 70 L38 70" },
	{ 0x0394, "M0 0 L27 70 L54 0 L0 0" },
	{ 0x0398, "O33 35 33 35 0 360 M18 36 L48 36" },
	{ 0x039b, "M0 0 L27 70 L54 0" },
	{ 0x039e, "M0 70 L42 70 M5 36 L37 36 M0 0 L42 0" },
	{ 0x03a0, "M0 0 L0 70 L48 70 L48 0" },
	{ 0x03a3, "M42 70 L0 70 L24 35 L0 0 L44 0" },
	{ 0x03a6, "O28 35 28 24 0 360 M28 74 L28 -4" },
	{ 0x03a8, "M0 70 L0 48 O26 48 26 24 180 360 L52 70 M26 70 L26 0" },
	{ 0x03a9, "M0 0 L20 0 C-10 22 -6 70 31 70 C68 70 72 22 42 0 L62 0" },
	{ 0x03b1, "O20 25 20 25 0 360 M42 50 L38 14 C37 2 42 -1 48 1" },
	{ 0x03b2, "M0 -20 L0 52 C0 76 34 76 34 56 C34 44 24 40 14 40 C28 40 40 34 40 20 C40 -4 8 -4 0 10" },
	{ 0x03b3, "M0 50 L20 4 L20 -20 M40 50 L20 4" },
	{ 0x03b4, "O20 23 20 23 0 360 M20 46 C2 56 0 72 18 72 C26 72 30 70 34 68" },
	{ 0x03b5, "M34 42 C28 54 3 54 3 38 C3 29 12 27 20 27 C10 27 0 24 0 13 C0 -4 28 -4 35 8" },
	{ 0x03b6, "M4 70 L34 70 C10 52 0 34 0 20 C0 -4 34 6 32 -10 C31 -17 26 -19 20 -20" },
	{ 0x03b7, "M0 50 L0 0 M0 31 O18 31 18 19 180 0 L36 -20" },
	{ 0x03b8, "O19 35 19 35 0 360 M0 36 L38 36" },
	{ 0x03b9, "M0 50 L0 12 C0 2 4 -1 11 1" },
	{ 0x03ba, "M0 50 L0 0 M32 50 L0 19 M12 31 L35 0" },
	{ 0x03bb, "M2 70 C12 72 14 66 17 58 L38 0 M20 48 L0 0" },
	{ 0x03bc, "M0 50 L0 -20 M0 19 O18 19 18 19 180 360 M36 50 L36 0" },
	{ 0x03bd, "M0 50 L19 0 L38 50" },
	{ 0x03be, "M4 70 L32 70 C4 70 4 42 28 42 C6 42 0 30 0 20 C0 -4 34 6 32 -10 C31 -17 26 -19 20 -20" },
	{ 0x03c0, "M0 50 L46 50 M10 50 L10 0 M36 50 L36 12 C36 2 40 -1 46 1" },
	{ 0x03c1, "M0 -20 L0 25 O20 25 20 25 180 -180" },
	{ 0x03c2, "M36 44 C26 54 0 52 0 26 C0 2 32 8 30 -10 C29 -17 24 -19 18 -20" },
	{ 0x03c3, "M48 50 L20 50 O20 25 20 25 90 450" },
	{ 0x03c4, "M0 50 L38 50 M18 50 L18 12 C18 2 23 -1 30 1" },
	{ 0x03c5, "M0 50 L0 20 C0 -6 36 -8 36 24 C36 36 34 44 30 50" },
	{ 0x03c6, "M14 48 C-6 40 -4 0 24 0 C54 0 54 50 36 50 C26 50 24 42 24 32 L24 -20" },
	{ 0x03c7, "M0 50 L36 -20 M36 50 L0 -20" },
	{ 0x03c8, "M0 50 L0 24 C0 -8 48 -8 48 24 L48 50 M24 62 L24 -20" },
	{ 0x03c9, "M10 50 C-6 34 -4 0 12 0 C24 0 26 12 26 28 C26 12 28 0 40 0 C56 0 58 34 42 50" },
	{ 0x0411, "M38 70 L0 70 L0 0 L22 0 O22 20 20 20 -90 90 L0 40" },
	{ 0x0413, "M0 0 L0 70 L36 70" },
	{ 0x0414, "M0 -14 L0 0 L56 0 L56 -14 M8 0 C16 18 16 44 16 70 L46 70 L46 0" },
	{ 0x0416, "M35 70 L35 0 M4 70 L35 34 L66 70 M26 44 L0 0 M44 44 L70 0" },
	{ 0x0417, "M2 60 C8 74 38 74 38 54 C38 42 28 38 15 38 C30 38 41 32 41 19 C41 -6 5 -6 0 12" },
	{ 0x0418, "M0 70 L0 0 L48 70 L48 0" },
	{ 0x041b, "M0 0 C12 2 14 24 14 70 L48 70 L48 0" },
	{ 0x041f, "M0 0 L0 70 L48 70 L48 0" },
	{ 0x0423, "M0 70 L24 26 M46 70 L20 10 C16 0 10 -2 2 1" },
	{ 0x0424, "O30 36 30 22 0 360 M30 74 L30 -4" },
	{ 0x0426, "M0 70 L0 0 L56 0 L56 -14 M46 70 L46 0" },
	{ 0x0427, "M0 70 L0 50 C0 34 10 30 22 30 C32 30 40 33 44 37 M44 70 L44 0" },
	{ 0x0428, "M0 70 L0 0 L68 0 L68 70 M34 70 L34 0" },
	{ 0x0429, "M0 70 L0 0 L78 0 L78 -14 M68 70 L68 0 M34 70 L34 0" },
	{ 0x042a, "M0 70 L14 70 L14 0 L32 0 O32 20 20 20 -90 90 L14 40" },
	{ 0x042b, "M0 70 L0 0 L18 0 O18 20 20 20 -90 90 L0 40 M56 70 L56 0" },
	{ 0x042c, "M0 70 L0 0 L22 0 O22 20 20 20 -90 90 L0 40" },
	{ 0x042d, "O24 35 31 35 132 -132 M20 36 L54 36" },
	{ 0x042e, "M0 70 L0 0 M0 36 L18 36 O48 35 30 35 0 360" },
	{ 0x042f, "M42 0 L42 70 L20 70 O20 51 19 19 90 270 L42 32 M22 32 L0 0" },
	{ 0x0404, "O31 35 31 35 48 312 M0 36 L34 36" },
	{ 0x0490, "M0 0 L0 70 L34 70 L34 84" },
	{ 0x0402, "M0 70 L44 70 M18 70 L18 0 M18 34 C28 46 52 44 52 24 C52 6 46 0 36 -2" },
	{ 0x0409, "M0 0 C10 2 12 24 12 70 L38 70 L38 0 L52 0 O52 19 18 19 -90 90 L38 38" },
	{ 0x040a, "M0 70 L0 0 M36 70 L36 0 L52 0 O52 19 18 19 -90 90 L0 38" },
	{ 0x040b, "M0 70 L44 70 M18 70 L18 0 M18 34 C28 46 52 44 52 24 L52 0" },
	{ 0x040f, "M0 70 L0 0 L48 0 L48 70 M24 0 L24 -14" },
	{ 0x0431, "O20 22 20 22 0 360 M0 22 C0 56 12 62 36 70" },
	{ 0x0444, "O22 25 22 25 0 360 M22 70 L22 -20" },
	{ 0x2013, "M0 28 L36 28" },			/* en dash */
	{ 0x2014, "M0 28 L62 28" },			/* em dash */
	{ 0x2018, "M5 70 L0 56" },
	{ 0x2019, "M5 70 L0 56" },
	{ 0x201c, "M5 70 L0 56 M18 70 L13 56" },
	{ 0x201d, "M5 70 L0 56 M18 70 L13 56" },
	{ 0x2022, "O6 30 3 3 0 360 M6 30 L6 31" },
	{ 0x2026, "M0 0 L0 1 M20 0 L20 1 M40 0 L40 1" },
	{ 0x00af, "M0 78 L28 78" },
	{ 0x00a9, "O33 35 33 35 0 360 O33 35 15 17 48 312" },
	{ 0x00b0, "O9 60 9 10 0 360" },
	{ 0x00b7, "M0 30 L0 31" },
	{ 0x00d7, "M0 46 L32 14 M32 46 L0 14" },
	{ 0x2190, "M44 30 L0 30 M16 46 L0 30 L16 14" },
	{ 0x2191, "M16 0 L16 60 M0 44 L16 60 L32 44" },
	{ 0x2192, "M0 30 L44 30 M28 46 L44 30 L28 14" },
	{ 0x2193, "M16 60 L16 0 M0 16 L16 0 L32 16" },
	{ 0x2713, "M0 28 L16 6 L44 60" },
};

/* Letters that are another one, drawn just the same. */
static const uint16_t same[][2] = {
	{ 0x391, 'A' }, { 0x392, 'B' }, { 0x395, 'E' }, { 0x396, 'Z' },
	{ 0x397, 'H' }, { 0x399, 'I' }, { 0x39a, 'K' }, { 0x39c, 'M' },
	{ 0x39d, 'N' }, { 0x39f, 'O' }, { 0x3a1, 'P' }, { 0x3a4, 'T' },
	{ 0x3a5, 'Y' }, { 0x3a7, 'X' }, { 0x3bf, 'o' }, { 0x405, 'S' },
	{ 0x406, 'I' }, { 0x408, 'J' }, { 0x410, 'A' }, { 0x412, 'B' },
	{ 0x415, 'E' }, { 0x41a, 'K' }, { 0x41c, 'M' }, { 0x41d, 'H' },
	{ 0x41e, 'O' }, { 0x420, 'P' }, { 0x421, 'C' }, { 0x422, 'T' },
	{ 0x425, 'X' }, { 0x430, 'a' }, { 0x435, 'e' }, { 0x43e, 'o' },
	{ 0x440, 'p' }, { 0x441, 'c' }, { 0x443, 'y' }, { 0x445, 'x' },
	{ 0x455, 's' }, { 0x456, 'i' }, { 0x458, 'j' },
};

/* Small letters that are their capital, but not as high. */
static const uint16_t lowered[][2] = {
	{ 0x432, 0x412 }, { 0x433, 0x413 }, { 0x434, 0x414 },
	{ 0x436, 0x416 }, { 0x437, 0x417 }, { 0x438, 0x418 },
	{ 0x43a, 0x41a }, { 0x43b, 0x41b }, { 0x43c, 0x41c },
	{ 0x43d, 0x41d }, { 0x43f, 0x41f }, { 0x442, 0x422 },
	{ 0x446, 0x426 }, { 0x447, 0x427 }, { 0x448, 0x428 },
	{ 0x449, 0x429 }, { 0x44a, 0x42a }, { 0x44b, 0x42b },
	{ 0x44c, 0x42c }, { 0x44d, 0x42d }, { 0x44e, 0x42e },
	{ 0x44f, 0x42f }, { 0x452, 0x402 }, { 0x454, 0x404 },
	{ 0x459, 0x409 }, { 0x45a, 0x40a }, { 0x45b, 0x40b },
	{ 0x45f, 0x40f }, { 0x491, 0x490 },
};

/* Accents, around the middle of a small letter. On capitals they're higher. */
enum accent { NO_ACCENT, GRAVE, ACUTE, HAT, TILDE, BAR, BOWL, DOT, DOTS, RING,
	ACUTES, CARON, TONOS, CEDILLA, OGONEK, COMMA };
static const char *const accents[] = {
	[GRAVE] = "M-7 73 L3 61",
	[ACUTE] = "M7 73 L-3 61",
	[HAT] = "M-11 61 L0 73 L11 61",
	[TILDE] = "M-13 63 C-8 73 -3 69 0 67 C3 65 8 61 13 71",
	[BAR] = "M-11 66 L11 66",
	[BOWL] = "M-11 73 C-8 59 8 59 11 73",
	[DOT] = "M0 67 L0 68",
	[DOTS] = "M-9 67 L-9 68 M9 67 L9 68",
	[RING] = "O0 68 7 7 0 360",
	[ACUTES] = "M-2 73 L-10 61 M12 73 L4 61",
	[CARON] = "M-11 73 L0 61 L11 73",
	[TONOS] = "M-8 72 L-14 58",
	[CEDILLA] = "M0 0 L-1 -7 C10 -7 10 -19 -6 -18",
	[OGONEK] = "M0 0 C-10 -8 -8 -18 5 -16",
	[COMMA] = "M3 -10 L-2 -21",
};

/* A letter with an accent */
static const struct {
	uint16_t ch, base;
	uint8_t accent;
} composed[] = {
	{ 0xc0, 'A', GRAVE }, { 0xc1, 'A', ACUTE }, { 0xc2, 'A', HAT },
	{ 0xc3, 'A', TILDE }, { 0xc4, 'A', DOTS }, { 0xc5, 'A', RING },
	{ 0xc7, 'C', CEDILLA }, { 0xc8, 'E', GRAVE }, { 0xc9, 'E', ACUTE },
	{ 0xca, 'E', HAT }, { 0xcb, 'E', DOTS }, { 0xcc, 'I', GRAVE },
	{ 0xcd, 'I', ACUTE }, { 0xce, 'I', HAT }, { 0xcf, 'I', DOTS },
	{ 0xd1, 'N', TILDE }, { 0xd2, 'O', GRAVE }, { 0xd3, 'O', ACUTE },
	{ 0xd4, 'O', HAT }, { 0xd5, 'O', TILDE }, { 0xd6, 'O', DOTS },
	{ 0xd9, 'U', GRAVE }, { 0xda, 'U', ACUTE }, { 0xdb, 'U', HAT },
	{ 0xdc, 'U', DOTS }, { 0xdd, 'Y', ACUTE }, { 0xe0, 'a', GRAVE },
	{ 0xe1, 'a', ACUTE }, { 0xe2, 'a', HAT }, { 0xe3, 'a', TILDE },
	{ 0xe4, 'a', DOTS }, { 0xe5, 'a', RING }, { 0xe7, 'c', CEDILLA },
	{ 0xe8, 'e', GRAVE }, { 0xe9, 'e', ACUTE }, { 0xea, 'e', HAT },
	{ 0xeb, 'e', DOTS }, { 0xec, 0x131, GRAVE }, { 0xed, 0x131, ACUTE },
	{ 0xee, 0x131, HAT }, { 0xef, 0x131, DOTS }, { 0xf1, 'n', TILDE },
	{ 0xf2, 'o', GRAVE }, { 0xf3, 'o', ACUTE }, { 0xf4, 'o', HAT },
	{ 0xf5, 'o', TILDE }, { 0xf6, 'o', DOTS }, { 0xf9, 'u', GRAVE },
	{ 0xfa, 'u', ACUTE }, { 0xfb, 'u', HAT }, { 0xfc, 'u', DOTS },
	{ 0xfd, 'y', ACUTE }, { 0xff, 'y', DOTS }, { 0x100, 'A', BAR },
	{ 0x101, 'a', BAR }, { 0x102, 'A', BOWL }, { 0x103, 'a', BOWL },
	{ 0x104, 'A', OGONEK }, { 0x105, 'a', OGONEK }, { 0x106, 'C', ACUTE },
	{ 0x107, 'c', ACUTE }, { 0x108, 'C', HAT }, { 0x109, 'c', HAT },
	{ 0x10a, 'C', DOT }, { 0x10b, 'c', DOT }, { 0x10c, 'C', CARON },
	{ 0x10d, 'c', CARON }, { 0x10e, 'D', CARON }, { 0x112, 'E', BAR },
	{ 0x113, 'e', BAR }, { 0x114, 'E', BOWL }, { 0x115, 'e', BOWL },
	{ 0x116, 'E', DOT }, { 0x117, 'e', DOT }, { 0x118, 'E', OGONEK },
	{ 0x119, 'e', OGONEK }, { 0x11a, 'E', CARON }, { 0x11b, 'e', CARON },
	{ 0x11c, 'G', HAT }, { 0x11d, 'g', HAT }, { 0x11e, 'G', BOWL },
	{ 0x11f, 'g', BOWL }, { 0x120, 'G', DOT }, { 0x121, 'g', DOT },
	{ 0x122, 'G', COMMA }, { 0x123, 'g', COMMA }, { 0x124, 'H', HAT },
	{ 0x125, 'h', HAT }, { 0x128, 'I', TILDE }, { 0x129, 0x131, TILDE },
	{ 0x12a, 'I', BAR }, { 0x12b, 0x131, BAR }, { 0x12c, 'I', BOWL },
	{ 0x12d, 0x131, BOWL }, { 0x12e, 'I', OGONEK },
	{ 0x12f, 0x131, OGONEK }, { 0x130, 'I', DOT }, { 0x134, 'J', HAT },
	{ 0x135, 0x237, HAT }, { 0x136, 'K', COMMA }, { 0x137, 'k', COMMA },
	{ 0x139, 'L', ACUTE }, { 0x13a, 'l', ACUTE }, { 0x13b, 'L', COMMA },
	{ 0x13c, 'l', COMMA }, { 0x143, 'N', ACUTE }, { 0x144, 'n', ACUTE },
	{ 0x145, 'N', COMMA }, { 0x146, 'n', COMMA }, { 0x147, 'N', CARON },
	{ 0x148, 'n', CARON }, { 0x14c, 'O', BAR }, { 0x14d, 'o', BAR },
	{ 0x14e, 'O', BOWL }, { 0x14f, 'o', BOWL }, { 0x150, 'O', ACUTES },
	{ 0x151, 'o', ACUTES }, { 0x154, 'R', ACUTE }, { 0x155, 'r', ACUTE },
	{ 0x156, 'R', COMMA }, { 0x157, 'r', COMMA }, { 0x158, 'R', CARON },
	{ 0x159, 'r', CARON }, { 0x15a, 'S', ACUTE }, { 0x15b, 's', ACUTE },
	{ 0x15c, 'S', HAT }, { 0x15d, 's', HAT }, { 0x15e, 'S', CEDILLA },
	{ 0x15f, 's', CEDILLA }, { 0x160, 'S', CARON }, { 0x161, 's', CARON },
	{ 0x162, 'T', CEDILLA }, { 0x163, 't', CEDILLA },
	{ 0x164, 'T', CARON }, { 0x168, 'U', TILDE }, { 0x169, 'u', TILDE },
	{ 0x16a, 'U', BAR }, { 0x16b, 'u', BAR }, { 0x16c, 'U', BOWL },
	{ 0x16d, 'u', BOWL }, { 0x16e, 'U', RING }, { 0x16f, 'u', RING },
	{ 0x170, 'U', ACUTES }, { 0x171, 'u', ACUTES },
	{ 0x172, 'U', OGONEK }, { 0x173, 'u', OGONEK }, { 0x174, 'W', HAT },
	{ 0x175, 'w', HAT }, { 0x176, 'Y', HAT }, { 0x177, 'y', HAT },
	{ 0x178, 'Y', DOTS }, { 0x179, 'Z', ACUTE }, { 0x17a, 'z', ACUTE },
	{ 0x17b, 'Z', DOT }, { 0x17c, 'z', DOT }, { 0x17d, 'Z', CARON },
	{ 0x17e, 'z', CARON }, { 0x218, 'S', COMMA }, { 0x219, 's', COMMA },
	{ 0x21a, 'T', COMMA }, { 0x21b, 't', COMMA }, { 0x386, 0x391, TONOS },
	{ 0x388, 0x395, TONOS }, { 0x389, 0x397, TONOS },
	{ 0x38a, 0x399, TONOS }, { 0x38c, 0x39f, TONOS },
	{ 0x38e, 0x3a5, TONOS }, { 0x38f, 0x3a9, TONOS },
	{ 0x3aa, 0x399, DOTS }, { 0x3ab, 0x3a5, DOTS },
	{ 0x3ac, 0x3b1, ACUTE }, { 0x3ad, 0x3b5, ACUTE },
	{ 0x3ae, 0x3b7, ACUTE }, { 0x3af, 0x3b9, ACUTE },
	{ 0x3ca, 0x3b9, DOTS }, { 0x3cb, 0x3c5, DOTS },
	{ 0x3cc, 0x3bf, ACUTE }, { 0x3cd, 0x3c5, ACUTE },
	{ 0x3ce, 0x3c9, ACUTE }, { 0x400, 0x415, GRAVE },
	{ 0x401, 0x415, DOTS }, { 0x403, 0x413, ACUTE },
	{ 0x407, 0x406, DOTS }, { 0x40c, 0x41a, ACUTE },
	{ 0x40d, 0x418, GRAVE }, { 0x40e, 0x423, BOWL },
	{ 0x419, 0x418, BOWL }, { 0x439, 0x438, BOWL },
	{ 0x450, 0x435, GRAVE }, { 0x451, 0x435, DOTS },
	{ 0x453, 0x433, ACUTE }, { 0x457, 0x131, DOTS },
	{ 0x45c, 0x43a, ACUTE }, { 0x45d, 0x438, GRAVE },
	{ 0x45e, 0x443, BOWL }, { 0x1cd, 'A', CARON }, { 0x1ce, 'a', CARON },
	{ 0x1cf, 'I', CARON }, { 0x1d0, 0x131, CARON }, { 0x1d1, 'O', CARON },
	{ 0x1d2, 'o', CARON }, { 0x1d3, 'U', CARON }, { 0x1d4, 'u', CARON },
	{ 0x1e80, 'W', GRAVE }, { 0x1e81, 'w', GRAVE },
	{ 0x1e82, 'W', ACUTE }, { 0x1e83, 'w', ACUTE }, { 0x1e84, 'W', DOTS },
	{ 0x1e85, 'w', DOTS }, { 0x1ef2, 'Y', GRAVE }, { 0x1ef3, 'y', GRAVE },
	{ 0x1ebd, 'e', TILDE }, { 0x1ebc, 'E', TILDE },
};

struct point {
	float x, y;
	bool up;		/* move here without drawing */
};

#define MAXPOINTS 400		/* and an accent has at most 60 */

struct glyph {
	struct glyph *next;
	uint32_t ch;
	short size, style;
	short left, top, w, h;	/* top is above the baseline */
	short advance;
	uint8_t *mask;
};

static struct glyph *cache[1024];

static const char *
glyph_pen(uint32_t ch, int style)
{
	size_t i;

	for (i = 0; i < sizeof(same) / sizeof(*same); i++)
		if (same[i][0] == ch)
			ch = same[i][1];
	if (style & TEXT_MONO)
		for (i = 0; i < sizeof(mono_letters) / sizeof(*mono_letters);
		    i++)
			if ((unsigned char)mono_letters[i].ch == ch)
				return mono_letters[i].pen;
	if (ch >= 32 && ch < 127)
		return letters[ch - 32];
	for (i = 0; i < sizeof(others) / sizeof(*others); i++)
		if (others[i].ch == ch)
			return others[i].pen;
	return "M0 0 L0 70 L34 70 L34 0 L0 0";	/* a box: not in the font */
}

static int
pen_points(const char *pen, struct point *out)
{
	float v[6], x = 0, y = 0;
	int n = 0, i, k, need;
	char cmd = 'M', *end;

	while (*pen != '\0') {
		if (*pen == ' ') {
			pen++;
			continue;
		}
		if (*pen >= 'A' && *pen <= 'Z')
			cmd = *pen++;
		need = cmd == 'C' || cmd == 'O' ? 6 : cmd == 'Q' ? 4 : 2;
		for (i = 0; i < need; i++) {
			v[i] = strtof(pen, &end);
			pen = end;
		}
		k = need == 2 ? 1 : cmd == 'O' ? 40 : 14;
		for (i = 1; i <= k && n < MAXPOINTS - 1; i++) {
			float t = (float)i / k, u = 1 - t;
			struct point p = { v[0], v[1], cmd == 'M' };

			if (cmd == 'Q') {
				p.x = u * u * x + 2 * u * t * v[0] + t * t *
				    v[2];
				p.y = u * u * y + 2 * u * t * v[1] + t * t *
				    v[3];
			} else if (cmd == 'C') {
				p.x = u * u * u * x + 3 * u * u * t * v[0] +
				    3 * u * t * t * v[2] + t * t * t * v[4];
				p.y = u * u * u * y + 3 * u * u * t * v[1] +
				    3 * u * t * t * v[3] + t * t * t * v[5];
			} else if (cmd == 'O') {
				float a;

				if (i == 1) {
					a = v[4] * (float)M_PI / 180;
					out[n++] = (struct point){
					    v[0] + v[2] * cosf(a),
					    v[1] + v[3] * sinf(a), true };
				}
				a = (v[4] + (v[5] - v[4]) * t) * (float)M_PI /
				    180;
				p.x = v[0] + v[2] * cosf(a);
				p.y = v[1] + v[3] * sinf(a);
			}
			out[n++] = p;
		}
		x = out[n - 1].x;
		y = out[n - 1].y;
	}
	return n;
}

/* All of a character. What goes over the sides, like the accent of an i, comes
 * after the first *body points. */
static int
char_points(uint32_t ch, int style, struct point *out, int *body)
{
	int accent = NO_ACCENT, n, i, more;
	float lo = 1e9f, hi = -1e9f, dx, dy = 0;
	bool low = false;
	size_t k;

	for (k = 0; ch > 127 && k < sizeof(composed) / sizeof(*composed); k++)
		if (composed[k].ch == ch) {
			accent = composed[k].accent;
			ch = composed[k].base;
			break;
		}
	for (k = 0; ch > 127 && k < sizeof(lowered) / sizeof(*lowered); k++)
		if (lowered[k][0] == ch) {
			ch = lowered[k][1];
			low = true;
			break;
		}
	n = *body = pen_points(glyph_pen(ch, style), out);
	for (i = 0; i < n; i++) {
		if (low) {
			out[i].x *= 0.8f;
			out[i].y *= out[i].y > 0 ? (float)XHEIGHT / CAPS : 1;
		}
		lo = fminf(lo, out[i].x);
		hi = fmaxf(hi, out[i].x);
		if (out[i].y > XHEIGHT + 5)
			dy = HIGHER;
	}
	if (accent == NO_ACCENT)
		return n;
	dx = (lo + hi) / 2;
	if (accent == TONOS) {
		dx = lo;
		dy = 0;
	} else if (accent >= CEDILLA) {
		dy = 0;
		if (accent == OGONEK)
			dx = hi - 2;
	}
	more = pen_points(accents[accent], out + n);
	for (i = n; i < n + more; i++) {
		out[i].x += dx;
		out[i].y += dy;
	}
	return n + more;
}

/* Move the heights that most letters share to the middle of a pixel, so that
 * small text is sharp. */
static float
fit_height(float y, float scale)
{
	static const int at[] = { BELOW, 0, XHEIGHT, CAPS };
	float to[4];
	int i;

	for (i = 0; i < 4; i++)
		to[i] = roundf(at[i] * scale) + 0.5f;
	for (i = 0; i < 2; i++)
		if (y < at[i + 1])
			break;
	return to[i] + (y - at[i]) * (to[i + 1] - to[i]) / (at[i + 1] - at[i]);
}

static struct glyph *
glyph_get(uint32_t ch, int size, int style)
{
	unsigned slot = (ch * 131 + size * 17 + style * 7) % 1024;
	struct point p[MAXPOINTS + 60];
	float scale = size / 100.0f, width, minx = 1e9f, maxx = -1e9f, x0, x1;
	float y0 = 1e9f, y1 = -1e9f, half;
	struct glyph *g;
	int n, body, i, x, y;

	for (g = cache[slot]; g != NULL; g = g->next)
		if (g->ch == ch && g->size == size && g->style == style)
			return g;
	g = calloc(1, sizeof(*g));
	if (g == NULL)
		abort();
	g->ch = ch;
	g->size = size;
	g->style = style;
	g->next = cache[slot];
	cache[slot] = g;

	width = size * (style & TEXT_BOLD ? 0.135f : 0.088f);
	if (width < 1.1f)
		width = 1.1f;
	half = width / 2;
	n = char_points(ch, style, p, &body);
	for (i = 0; i < body; i++) {
		minx = fminf(minx, p[i].x);
		maxx = fmaxf(maxx, p[i].x);
	}
	if (n == 0) {
		g->advance = (int)roundf(size * 0.28f);
		if (style & TEXT_MONO)
			text_cell(size, &x, NULL, NULL), g->advance = x;
		return g;
	}

	/* The outer strokes go in the middle of a pixel too. */
	if (style & TEXT_MONO) {
		int cell;
		float w, room;

		text_cell(size, &cell, NULL, NULL);
		room = cell - width - 0.4f;
		w = (maxx - minx) * scale;
		if (w > room)
			w = room;
		w = roundf(w);
		x0 = floorf((cell - w) / 2) + 0.5f;
		x1 = x0 + w;
		if (x1 + half > cell + 0.3f)
			x0--, x1--;
		g->advance = cell;
	} else {
		/* Room at both sides. Digits all take the same. */
		float side = size * (style & TEXT_BOLD ? 0.115f : 0.095f);

		x0 = floorf(side) + 0.5f;
		x1 = x0 + roundf((maxx - minx) * scale);
		g->advance = (int)roundf(x1 + side);
		if (ch >= '0' && ch <= '9') {
			int all = (int)roundf(size * 0.62f);
			int shift = (all - g->advance) / 2;

			x0 += shift;
			x1 += shift;
			g->advance = all;
		}
	}
	/* The accent keeps its own width, around the middle. */
	for (i = body; i < n; i++)
		p[i].x = (x0 + x1) / 2 + (p[i].x - (minx + maxx) / 2) * scale;
	for (i = 0; i < n; i++) {
		if (i < body)
			p[i].x = maxx > minx ? x0 + (p[i].x - minx) * (x1 -
			    x0) / (maxx - minx) : x0;
		p[i].y = fit_height(p[i].y, scale);
		y0 = fminf(y0, p[i].y);
		y1 = fmaxf(y1, p[i].y);
	}
	for (i = body; i < n; i++) {
		x0 = fminf(x0, p[i].x);
		x1 = fmaxf(x1, p[i].x);
	}
	/* One that's wide on a letter that's narrow needs more room. */
	if (!(style & TEXT_MONO) && ch != 0x10f && x0 < half) {
		int more = (int)ceilf(half - x0);

		for (i = 0; i < n; i++)
			p[i].x += more;
		x0 += more;
		x1 += more;
		g->advance += 2 * more;
	}
	g->left = (int)floorf(x0 - half - 1);
	g->w = (int)ceilf(x1 + half + 1) - g->left;
	g->top = (int)ceilf(y1 + half + 1);
	g->h = g->top - (int)floorf(y0 - half - 1);
	g->mask = calloc(g->w, g->h);
	if (g->mask == NULL)
		abort();
	for (y = 0; y < g->h; y++) {
		for (x = 0; x < g->w; x++) {
			float px = g->left + x + 0.5f, py = g->top - y - 0.5f;
			float best = 1e9f, c;

			for (i = 0; i < n; i++) {
				float ax, ay, dx, dy, len, t;

				if (p[i].up)
					continue;
				ax = p[i - 1].x;
				ay = p[i - 1].y;
				dx = p[i].x - ax;
				dy = p[i].y - ay;
				len = dx * dx + dy * dy;
				t = len > 0 ? ((px - ax) * dx + (py - ay) *
				    dy) / len : 0;
				t = t < 0 ? 0 : t > 1 ? 1 : t;
				dx = px - ax - t * dx;
				dy = py - ay - t * dy;
				best = fminf(best, dx * dx + dy * dy);
			}
			c = half + 0.5f - sqrtf(best);
			g->mask[y * g->w + x] = c <= 0 ? 0 : c >= 1 ? 255 :
			    (uint8_t)(c * 255);
		}
	}
	return g;
}

static void
glyph_draw(struct surface *s, struct glyph *g, int x, int y, uint32_t color)
{
	struct rect at = { x + g->left, y - g->top, g->w, g->h };
	struct rect r = rect_and(at, s->clip);
	int i, j;

	for (j = r.y; j < r.y + r.h; j++)
		for (i = r.x; i < r.x + r.w; i++) {
			unsigned m = g->mask[(j - at.y) * g->w + i - at.x];

			if (m != 0)
				blend_pixel(&s->px[(size_t)j * s->stride + i],
				    color, m);
		}
}

uint32_t
utf8_next(const char **s)
{
	const unsigned char *p = (const unsigned char *)*s;
	int more = p[0] < 0x80 ? 0 : p[0] >= 0xf0 ? 3 : p[0] >= 0xe0 ? 2 :
	    p[0] >= 0xc0 ? 1 : -1, i;
	uint32_t ch = more <= 0 ? p[0] : p[0] & (0x3f >> more);

	*s += 1;
	if (more < 0)
		return 0xfffd;
	for (i = 1; i <= more; i++) {
		if ((p[i] & 0xc0) != 0x80)
			return 0xfffd;
		ch = ch << 6 | (p[i] & 0x3f);
		*s += 1;
	}
	return ch;
}

int
text_width(const char *str, int size, int style)
{
	int w = 0;

	while (*str != '\0')
		w += glyph_get(utf8_next(&str), size, style)->advance;
	return w;
}

int
text(struct surface *s, int x, int y, const char *str, int size, int style,
    uint32_t color)
{
	while (*str != '\0') {
		struct glyph *g = glyph_get(utf8_next(&str), size, style);

		glyph_draw(s, g, x, y, color);
		x += g->advance;
	}
	return x;
}

int
text_fit(struct surface *s, int x, int y, int width, const char *str, int size,
    int style, uint32_t color)
{
	int dots, end = x + width;

	if (text_width(str, size, style) <= width)
		return text(s, x, y, str, size, style, color);
	dots = text_width("\xe2\x80\xa6", size, style);
	while (*str != '\0') {
		struct glyph *g = glyph_get(utf8_next(&str), size, style);

		if (x + g->advance + dots > end)
			break;
		glyph_draw(s, g, x, y, color);
		x += g->advance;
	}
	return text(s, x, y, "\xe2\x80\xa6", size, style, color);
}

void
text_glyph(struct surface *s, int x, int y, uint32_t ch, int size, int style,
    uint32_t color)
{
	glyph_draw(s, glyph_get(ch, size, style), x, y, color);
}

void
text_cell(int size, int *w, int *h, int *ascent)
{
	if (w != NULL)
		*w = (int)roundf(size * 0.58f);
	if (h != NULL)
		*h = (int)roundf(size * 1.24f);
	if (ascent != NULL)
		*ascent = (int)roundf(size * 0.94f);
}
