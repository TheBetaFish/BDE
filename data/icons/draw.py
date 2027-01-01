#!/usr/bin/env python3
# SPDX-License-Identifier: 0BSD
"""Draws the icons, each as an SVG of 128 by 128, and says where they go.

    python3 draw.py FOLDER

writes them all there. sheet.py makes the pictures that BDE uses from them."""
import math
import os
import sys

defs = []


def grad(*stops, a=(0, 0), b=(0, 1), units=False):
    """A color that changes from one place to another; returns its name."""
    name = f"g{len(defs)}"
    inner = "".join(
        f'<stop offset="{o}" stop-color="{c[:7]}"' +
        (f' stop-opacity="{int(c[7:9], 16) / 255:.3f}"' if len(c) > 7 else "")
        + "/>" for o, c in stops)
    u = ' gradientUnits="userSpaceOnUse"' if units else ""
    defs.append(f'<linearGradient id="{name}" x1="{a[0]}" y1="{a[1]}" '
                f'x2="{b[0]}" y2="{b[1]}"{u}>{inner}</linearGradient>')
    return f"url(#{name})"


def ball(*stops, c=(.36, .28), r=.78):
    name = f"g{len(defs)}"
    inner = "".join(
        f'<stop offset="{o}" stop-color="{col[:7]}"' +
        (f' stop-opacity="{int(col[7:9], 16) / 255:.3f}"' if len(col) > 7
         else "") + "/>" for o, col in stops)
    defs.append(f'<radialGradient id="{name}" cx="{c[0]}" cy="{c[1]}" '
                f'r="{r}">{inner}</radialGradient>')
    return f"url(#{name})"


def path(d, fill="none", edge=None, w=1.5, more=""):
    e = (f' stroke="{edge}" stroke-width="{w}" stroke-linejoin="round" '
         'stroke-linecap="round"') if edge else ""
    return f'<path d="{d}" fill="{fill}"{e} {more}/>'


def rect(x, y, w, h, r, fill, edge=None, sw=1.5, more=""):
    e = f' stroke="{edge}" stroke-width="{sw}"' if edge else ""
    return (f'<rect x="{x}" y="{y}" width="{w}" height="{h}" rx="{r}" '
            f'fill="{fill}"{e} {more}/>')


def oval(x, y, rx, ry, fill, edge=None, w=1.5, more=""):
    e = f' stroke="{edge}" stroke-width="{w}"' if edge else ""
    return (f'<ellipse cx="{x}" cy="{y}" rx="{rx}" ry="{ry}" fill="{fill}"{e} '
            f'{more}/>')


def group(inner, how):
    return f'<g transform="{how}">{inner}</g>'


def floor(x, y, rx, ry, a=.42):
    """The shadow on the ground. Small icons don't have one."""
    return (f'<ellipse class="floor" cx="{x}" cy="{y}" rx="{rx}" ry="{ry}" '
            f'fill="#000814" opacity="{a}" filter="url(#soft)"/>')


def drop(inner, dx=2, dy=3, a=.35):
    return (f'<g class="floor" transform="translate({dx} {dy})" opacity="{a}" '
            f'filter="url(#dark)">{inner}</g>{inner}')


def steel():
    return grad((0, "#fdfdfe"), (.45, "#c9d0d8"), (.55, "#9aa5b0"),
                (1, "#e4e9ee"))


def metal(a=(0, 0), b=(1, 0)):
    return grad((0, "#7d8894"), (.2, "#f4f6f8"), (.42, "#aeb8c2"),
                (.7, "#e9edf0"), (1, "#707b87"), a=a, b=b)


def page(x, y, w, h, fold=20, lines=True, tint="#ffffff"):
    """A sheet of paper with a corner that's turned down"""
    f = grad((0, tint), (.6, "#fbfcfd"), (1, "#d9e1ea"), b=(.5, 1))
    out = path(f"M{x} {y}H{x+w-fold}L{x+w} {y+fold}V{y+h}H{x}Z", f, "#8593a3")
    out += path(f"M{x+w-fold-1} {y+2}L{x+w-1} {y+fold+6}H{x+w-fold-1}Z",
                "#5a708830")
    out += path(f"M{x+w-fold} {y}L{x+w} {y+fold}H{x+w-fold+3}"
                f"Q{x+w-fold} {y+fold} {x+w-fold} {y+fold-3}Z",
                grad((0, "#ffffff"), (1, "#b4c2d2"), b=(.7, 1)), "#8593a3")
    if lines:
        for i in range(6):
            ly = y + 24 + i * 11
            if ly > y + h - 10:
                break
            x1 = x + w - fold - 6 if i == 0 else x + w - (11 if i % 3 else 26)
            out += path(f"M{x+11} {ly}H{x1}", edge="#a3b0bf", w=3.4)
    return out


def folder(inside=""):
    back = path("M13 38Q13 31 20 31H45Q49 31 52 35L56 40H107Q113 40 113 46V102"
                "H13Z", grad((0, "#f3cf6b"), (1, "#c98f1e")), "#9a6c12", 1.6)
    paper = group(rect(24, 38, 78, 50, 2, grad((0, "#ffffff"),
                                               (1, "#dfe7f0")), "#9aa7b5", 1.2)
                  + path("M33 45H88", edge="#c0ccd8", w=2.5),
                  "rotate(-2 60 60)")
    front = path("M7 57Q6 50 13 50H115Q122 50 121 57L114 104Q113 110 107 110"
                 "H21Q15 110 14 104Z", grad((0, "#fff0b0"), (.35, "#fbd978"),
                                            (1, "#e5a52e")), "#a8761a", 1.6)
    shine = path("M9.5 56Q9 52.5 13 52.500H115Q119 52.5 118.5 56"
                 "L116.5 70Q60 66 11.5 82Z",
                 grad((0, "#ffffffc8"), (1, "#ffffff20")))
    edge = path("M20 107.500H108", edge="#fff2c0", w=1.4)
    return (floor(66, 110, 56, 8) + back + (inside or paper) + front + shine +
            edge)


def screen(inside, glass=("#5d6b7e", "#10151c")):
    """A flat screen on a foot, turned a little"""
    foot = oval(66, 113, 27, 7.5, steel(), "#5b6672", 1.3)
    foot += oval(66, 111, 24, 5.5, grad((0, "#ffffff"), (1, "#b9c3cd")))
    neck = path("M57 92H75L77 111H55Z", metal(), "#66717d", 1.2)
    rim = path("M12 22Q11.5 15 18.5 15L110 11Q117 11 117 18L113 88"
               "Q112.5 94 106 94.500L24 99Q17 99.5 16.5 93Z",
               grad((0, "#fbfcfd"), (.5, "#c3ccd5"), (1, "#8a96a2"), b=(.3, 1)),
               "#505b67", 1.7)
    hole = "M20.5 24.500L108.5 20.500L105 85L24.5 89.500Z"
    face = path(hole, grad((0, glass[0]), (1, glass[1])), "#1b232d", 1.6)
    clip = f'<clipPath id="face"><path d="{hole}"/></clipPath>'
    defs.append(clip)
    light = path("M20.5 24.500L108.5 20.500L107 48Q60 48 22.5 68Z",
                 grad((0, "#ffffff90"), (1, "#ffffff18")))
    return (floor(68, 115, 46, 7) + neck + foot + rim + face +
            f'<g clip-path="url(#face)">{inside}</g>' + light)


def glass_button(top, middle, low, edge, sign):
    """A round button of glass in a ring of steel"""
    return (floor(66, 114, 44, 8) +
            oval(64, 62, 53, 53, metal((0, 0), (.8, 1)), "#5b6672", 1.6) +
            oval(64, 62, 45.5, 45.5, grad((0, top), (.5, middle),
                                              (1, low)), edge, 2) +
            sign +
            path("M23 56A41.5 41.5 0 0 1 105 56Q64 72 23 56Z",
                 grad((0, "#ffffffc0"), (1, "#ffffff24"))) +
            path("M36 95Q64 112 92 95Q64 122 36 95Z", "#ffffff50"))


def gear(cx, cy, r, teeth, deep, fill, edge):
    pts = []
    for i in range(teeth):
        a = 2 * math.pi * i / teeth
        s = math.pi / teeth
        for off, rr in ((-.62, r - deep), (-.36, r), (.36, r), (.62, r - deep)):
            pts.append((cx + rr * math.cos(a + off * s),
                        cy + rr * math.sin(a + off * s)))
    d = "M" + "L".join(f"{x:.1f} {y:.1f}" for x, y in pts) + "Z"
    return path(d, fill, edge, 1.5)


def gear_thick(cx, cy, r, teeth, deep):
    body = "".join(gear(cx + i * .8, cy + i, r, teeth, deep, "#56616d",
                        "#414b56") for i in range(7, 0, -1))
    return body + gear(cx, cy, r, teeth, deep,
                       grad((0, "#f8fafb"), (.5, "#b7c1cb"), (1, "#83909d"),
                            b=(.6, 1)),
                       "#55606c")


icons = {}


def icon(fn):
    icons[fn.__name__] = fn
    return fn


@icon
def terminal():
    side = path("M13 27L21 20H121L118 95L110 104L15 101Z", "#3c4651",
                "#2a323b", 1.4)
    top = rect(8, 24, 104, 80, 5, steel(), "#4a5561", 1.6)
    bar = path("M9.5 40V29.500Q9.5 25.5 13.5 25.500H106.500Q110.5 "
               "25.5 110.5 29.500V40Z", grad((0, "#8fc0f5"), (.5, "#4a8fe0"),
                                                (.52, "#2b70c8"),
                                                (1, "#4d95e6")))
    dots = "".join(rect(x, 29, 7.5, 7, 1.5, c, "#ffffff90", 1) for x, c in
                   ((80, "#9cc4f0"), (89.5, "#9cc4f0"), (99, "#e65a46")))
    face = rect(13, 41, 94, 58, 1.5, grad((0, "#38465c"), (1, "#05080d")),
                "#0a0e14", 1.5)
    sign = (path("M25 55L41 67L25 79", edge="#ffffff", w=7) +
            path("M48 83H70", edge="#7fd0ff", w=6.5))
    light = path("M14 42H106V60Q60 58 14 78Z", grad((0, "#ffffff70"),
                                                    (1, "#ffffff14")))
    return floor(66, 106, 56, 7) + side + top + bar + dots + face + sign + light


@icon
def folder_():
    return folder()


@icon
def file():
    return group(floor(68, 118, 42, 6) + page(24, 9, 78, 107, 24),
                 "rotate(-3 64 64)")


@icon
def picture():
    def photo(inner):
        return (rect(16, 24, 94, 74, 2, grad((0, "#ffffff"), (1, "#e3e9ef")),
                     "#8593a3", 1.4) + inner)
    sky = rect(23, 31, 80, 56, 1, grad((0, "#2f86dc"), (.6, "#a9dcfb"),
                                       (1, "#fdf0c8")), "#5c6b7b", 1)
    sun = (oval(80, 47, 13, 13, "#fff6b050") + oval(80, 47, 7.5, 7.5,
           ball((0, "#ffffff"), (.5, "#ffe768"), (1, "#f8a91c"))))
    hill = (path("M23 76L45 50L58 66L66 58L86 87H23Z",
                 grad((0, "#7793b4"), (1, "#3c5b80"))) +
            path("M45 50L52 58.500L46 62L42 59L37.5 59Z", "#ffffff") +
            path("M23 87V77Q45 68 66 77T103 74V87Z", grad((0, "#8fd052"),
                                                          (1, "#2f8a2c"))))
    behind = group(photo(rect(23, 31, 80, 56, 1, "#7cbcf0", "#5c6b7b", 1)),
                   "rotate(9 64 64) translate(4 -5)")
    front = group(photo(sky + sun + hill + path(
        "M24 32H102V50Q60 48 24 66Z", grad((0, "#ffffff80"),
                                           (1, "#ffffff10")))),
        "rotate(-6 64 64) translate(-2 7)")
    return floor(66, 112, 50, 7) + behind + front


@icon
def info():
    sign = (oval(64, 38, 7.5, 7.5, "#ffffff") +
            path("M54 53H70V83H77V90H53V83H59V60H54Z", "#ffffff"))
    return glass_button("#6db2f8", "#1f62d0", "#0e3aa0", "#0c2f80", sign)


@icon
def power():
    sign = (path("M47 44A25.5 25.5 0 1 0 81 44", edge="#ffffff", w=9) +
            path("M64 33V60", edge="#ffffff", w=9))
    return glass_button("#ff9a80", "#dc3420", "#96140a", "#7c1008", sign)


@icon
def restart():
    sign = (path("M86.5 52A25.5 25.5 0 1 0 89.5 65", edge="#ffffff",
                 w=9, more='style="stroke-linecap:butt"') +
            path("M95 33V58H70Z", "#ffffff"))
    return glass_button("#a4e878", "#3a9e2a", "#1a6a14", "#165c10", sign)


@icon
def quit():
    frame = path("M22 14H82V110H22Z", grad((0, "#b98452"), (1, "#7a4c24")),
                 "#4f2f14", 1.6)
    dark = path("M30 22H74V110H30Z", grad((0, "#16202c"), (1, "#40536a")))
    door = path("M30 22L60 32V121L30 110Z", grad((0, "#f0c48c"), (.5, "#d29a5a"),
                (1, "#a86e34"), b=(1, .3)), "#5c3818", 1.5)
    panel = (path("M35.5 34L54.5 40V70L35.5 66Z", "#a8703a", "#8a5626",
                  1.2) + path("M35.5 74L54.5 78V108L35.5 102Z", "#a8703a",
                              "#8a5626", 1.2))
    knob = oval(55, 75, 3.2, 3.8, ball((0, "#fffbe0"), (1, "#b8902c")),
                "#6a4e10", .8)
    arrow = path("M68 57H92V43L120 67L92 91V77H68Z",
                 grad((0, "#b4f088"), (.5, "#4eb834"), (.52, "#349a1e"),
                      (1, "#6cd04a")), "#1d6a10", 2)
    light = path("M71 60H95V50L113 65Q92 70 71 67Z", "#ffffff70")
    return (floor(62, 116, 46, 7) + frame + dark + door + panel + knob +
            arrow + light)


@icon
def settings():
    big = gear_thick(54, 58, 44, 10, 10)
    hub = (oval(54, 58, 21, 21, metal((0, 0), (1, 1)), "#5b6672", 1.4) +
           oval(54, 58, 15.5, 15.5, grad((0, "#2a4fae"), (.5, "#1f62d0"),
                                             (1, "#6cc0fa")), "#12306e", 1.4) +
           path("M41 54A13.5 13.5 0 0 1 67 54Q54 61 41 54Z", "#ffffff90"))
    small = gear_thick(94, 92, 24, 8, 7)
    hole = oval(94, 92, 8, 8, grad((0, "#313b46"), (1, "#6a7683")), "#414b56",
                1.4)
    light = path("M19 40A40 40 0 0 1 84 32Q56 44 19 40Z", "#ffffff38")
    return floor(66, 118, 52, 6) + big + hub + light + small + hole


def pencil():
    wood = (path("M-7 0H7V62H-7Z", grad((0, "#ffd95e"), (.35, "#fff0a8"),
                 (.4, "#f6b52c"), (1, "#c97c10"), b=(1, 0)), "#8a5408", 1.5) +
            path("M-7 62H7L0 84Z", grad((0, "#f9dcb4"), (1, "#d3a468"),
                                        b=(1, 0)), "#8a5408", 1.5) +
            path("M-2.8 75.500H2.800L0 84Z", "#2a2f36"))
    top = (rect(-7.5, -9, 15, 9, 1, metal(), "#66717d", 1.2) +
           path("M-7 -9V-16Q-7 -20 0 -20T7 -16V-9Z", grad((0, "#ffb0a8"),
                (.5, "#ec7468"), (1, "#b8443c"), b=(1, 0)), "#8c2f28", 1.4))
    return wood + top


@icon
def editor():
    body = "".join(rect(18 + i, 18 + i, 80, 96, 3, "#e7edf3", "#8997a6", 1.2)
                   for i in (5, 2.5))
    sheet = rect(18, 18, 80, 96, 3, grad((0, "#ffffff"), (1, "#dde5ee"),
                                         b=(.5, 1)), "#7a8999", 1.5)
    lines = "".join(path(f"M28 {y}H{88 if y % 4 else 70}", edge="#8fb4dc",
                         w=3.2) for y in (48, 60, 73, 84, 97))
    band = path("M18 32V21Q18 18 21 18H95Q98 18 98 21V32Z",
                grad((0, "#8cc4f8"), (.5, "#3a82dc"), (1, "#2360b8")),
                "#1d4f98", 1.3)
    rings = "".join(oval(x, 20, 2.6, 2.6, "#243040") +
                    path(f"M{x} 20C{x-6} 6 {x+8} 6 {x+1} 21",
                         edge="#6a7683", w=3.4) +
                    path(f"M{x-.500} 18C{x-5} 8 {x+6} 8 {x+.500} 19",
                         edge="#f2f5f7", w=1.3) for x in range(27, 94, 11))
    return (floor(66, 117, 48, 6) + body + sheet + lines + band + rings +
            group(drop(pencil(), 3, 3, .3), "translate(108 44) rotate(38)"))


@icon
def calculator():
    side = path("M27 14L36 8H104Q109 8 109 13V104L101 114H30Z", "#39434e",
                "#262e37", 1.4)
    body = rect(20, 13, 80, 103, 7, grad((0, "#f7f9fa"), (.5, "#c0c9d2"),
                                         (1, "#8d99a5"), b=(.5, 1)), "#46515d",
                1.6)
    show = rect(28, 21, 64, 22, 3, grad((0, "#b9d8b4"), (1, "#e4f4d8")),
                "#4d5c50", 1.8)
    digits = path("M66 27V37M73 27H81V32H73V37H81", edge="#26352a", w=2.8)
    keys = ""
    for r in range(4):
        for c in range(4):
            col = (("#ffb868", "#e8791c", "#a84c08") if c == 3 else
                   ("#8492a2", "#4b5866", "#2a333d") if r == 0 else
                   ("#ffffff", "#d5dce3", "#77838f"))
            keys += rect(28 + c * 16.7, 50 + r * 15.5, 14, 12, 2.5,
                         grad((0, col[0]), (1, col[1])), col[2], 1.2)
    light = path("M21.5 60V20Q21.5 14.5 27 14.500H93Q98.5 14.5 98.5 "
                 "20V34Q60 36 21.5 60Z", "#ffffff38")
    return floor(66, 116, 46, 7) + side + body + show + digits + keys + light


@icon
def monitor():
    grid = "".join(path(f"M{x} 15V95", edge="#2f9a5450", w=1.4)
                   for x in range(24, 112, 12))
    grid += "".join(path(f"M15 {y}H112", edge="#2f9a5450", w=1.4)
                    for y in range(26, 94, 12))
    beat = "M18 62H40L47 50L56 80L68 30L78 66L83 56H110"
    return screen(grid + path(beat, edge="#3cf07850", w=9) +
                  path(beat, edge="#7dffa4", w=4.2),
                  ("#174a30", "#04120a"))


@icon
def paint():
    wood = path("M63 20C100 14 122 38 117 64C113 86 93 80 85 88C77 96 88 108 "
                "70 111C36 116 8 95 9 66C10 41 32 25 63 20Z",
                grad((0, "#f6d8a8"), (.5, "#dda766"), (1, "#a9692c"),
                     b=(.4, 1)), "#74451a", 1.8)
    under = group(path("M63 20C100 14 122 38 117 64C113 86 93 80 85 88C77 96 "
                       "88 108 70 111C36 116 8 95 9 66C10 41 32 25 63 20Z",
                       "#7c4c1e", "#5e3712", 1.5), "translate(2 5)")
    hole = oval(66, 88, 9, 7, "#4a2c10", "#74451a", 1.5)
    dabs = ""
    for x, y, a, b in ((30, 58, "#ff8a78", "#c01c10"), (46, 39, "#ffe27a",
                       "#e89a08"), (72, 34, "#9ce878", "#26881c"),
                       (35, 80, "#7cc4ff", "#1450c0"), (93, 48, "#d8a0f8",
                                                        "#7a24b4")):
        dabs += (oval(x + 1, y + 2, 11.5, 9, "#5e371250") +
                 oval(x, y, 11, 8.5, ball((0, a), (1, b)), b, 1) +
                 oval(x - 3, y - 3.5, 4, 2, "#ffffffc0"))
    stick = (path("M-4 0L-2.5 -62Q0 -66 2.5 -62L4 0Z",
                  grad((0, "#5aa8f4"), (.35, "#d4ecff"), (.45, "#2f78d4"),
                       (1, "#123f86"), b=(1, 0)), "#0f3470", 1.3) +
             rect(-5, 0, 10, 15, 1, metal(), "#5b6672", 1.2) +
             path("M-5.5 15H5.500C8 27 3 33 0 42C-3 33 -8 27 -5.5 15Z",
                  grad((0, "#7a4a26"), (.6, "#4c2a12"), (.62, "#d42a1c"),
                       (1, "#f05a48")), "#3a1e0a", 1.2))
    return (floor(66, 114, 52, 6) + under + wood + hole + dabs +
            group(drop(stick, 3, 4, .35), "translate(83 62) rotate(43)"))


@icon
def mines():
    out = floor(66, 114, 46, 7)

    def horn(a, long=1.0, r=36):
        body = (path(f"M-7 0L-5 -{16*long}H5L7 0Z", metal(), "#3a444f", 1.3) +
                path(f"M-5 -{16*long}Q-5 -{23*long} 0 -{23*long}"
                     f"T5 -{16*long}Z", grad((0, "#ff9a80"), (1, "#b81e10"),
                                            b=(1, 1)), "#6c0e06", 1.2))
        return group(body, f"translate(64 62) rotate({a}) translate(0 -{r})")
    for a in range(0, 360, 45):
        out += horn(a)
    out += oval(64, 62, 38.5, 38.5, ball(
        (0, "#e8eef4"), (.25, "#8b99a8"), (.6, "#414d5a"), (1, "#131a22")),
        "#0e141b", 1.6)
    out += path("M27 68Q64 84 101 68", edge="#0e141b", w=2)
    out += path("M27 70Q64 86 101 70", edge="#8c9aa890", w=1.2)
    for x, y in ((38, 74), (55, 79), (73, 79), (90, 74)):
        out += oval(x, y - 9, 2.2, 2.2, ball((0, "#ffffff"),
                                                 (1, "#5a6672")), "#0e141b", .8)
    out += oval(52, 42, 17, 10, grad((0, "#ffffffd0"), (1, "#ffffff10")),
                more='transform="rotate(-28 52 42)"')
    out += path("M44 94Q64 104 84 94Q64 110 44 94Z", "#8fc4ff70")
    return out


@icon
def brush():
    paint_ = path("M10 104C22 84 30 104 44 98C60 92 56 112 38 117C22 121 4 116 "
                  "10 104Z", grad((0, "#6cb4fa"), (1, "#0f48b0")), "#0c3a8c",
                  1.5)
    wet = path("M17 104C24 95 30 106 42 103", edge="#ffffffa0", w=2.5)
    stick = (path("M-7 -6L-5 -72Q0 -82 5 -72L7 -6Z",
                  grad((0, "#f08a4a"), (.32, "#ffdcb8"), (.42, "#d8602a"),
                       (1, "#8c3010"), b=(1, 0)), "#6c240a", 1.5) +
             rect(-9, -6, 18, 20, 1.5, metal(), "#5b6672", 1.4) +
             path("M-8.5 0H8.500M-8.5 7H8.5", edge="#7a8692", w=1.2) +
             path("M-10 14H10C15 30 6 38 1 52C-4 40 -15 30 -10 14Z",
                  grad((0, "#8a5a30"), (.5, "#5c3616"), (.55, "#1c5cc4"),
                       (1, "#5aa8f8")), "#2c2a30", 1.4) +
             path("M-4 18C-7 28 -3 36 0 42", edge="#ffffff70", w=2))
    return (floor(40, 114, 36, 6, .3) + paint_ + wet +
            group(drop(stick, 4, 3, .3), "translate(65 62) rotate(42)"))


@icon
def cut():
    def half(m):
        blade = path("M-6 -56Q7 -30 7 6L-3 10Q-8 -20 -6 -56Z",
                     grad((0, "#ffffff"), (.45, "#c5ced7"), (.5, "#8d99a6"),
                          (1, "#dfe5ea"), b=(1, 0)), "#4e5a66", 1.4)
        hand = (path("M0 6C-2 22 -14 22 -17 36C-20 52 -2 58 6 46C13 34 6 22 8 "
                     "6Z", grad((0, "#7cc0fa"), (.5, "#1f62d0"),
                                (1, "#0f3a98"), b=(1, .4)), "#0c2f80", 1.6) +
                oval(-4.5, 39.5, 6.5, 8, "#000000", more="class='hole'") +
                path("M2 12C0 24 -11 25 -14 36", edge="#ffffff90", w=2.2))
        return group(blade + hand, f"translate(64 62) scale({m} 1) rotate(24)")
    mask = ('<mask id="holes"><rect width="128" height="128" fill="#fff"/>'
            '<g transform="translate(64 62) rotate(24)"><ellipse cx="-4.5" '
            'cy="39.5" rx="6.5" ry="8"/></g><g transform="translate(64 62) '
            'scale(-1 1) rotate(24)"><ellipse cx="-4.5" cy="39.5" rx="6.5"'
            ' ry="8"/></g></mask>')
    defs.append(mask)
    pin = oval(64, 64, 4.5, 4.5, ball((0, "#ffffff"), (1, "#66727e")),
               "#3c4651", 1.2)
    return (floor(64, 114, 36, 6, .3) + f'<g mask="url(#holes)">{half(-1)}'
            f'{half(1)}</g>' + pin)


@icon
def copy():
    return (floor(68, 116, 48, 6) + group(page(17, 8, 62, 84, 18),
                                          "rotate(-3 48 50)") +
            drop(page(46, 28, 66, 88, 19, tint="#eaf4ff"), -3, 3, .3))


@icon
def paste():
    board = rect(16, 16, 78, 98, 6, grad((0, "#d79c5a"), (.5, "#b06f30"),
                                         (1, "#7f4a18"), b=(.5, 1)), "#573008",
                 1.6)
    clip = (path("M36 26V18Q36 14 40 14H46Q46 6 55 6T64 14H70Q74 14 74 18V26Z",
                 steel(), "#4e5a66", 1.6) + oval(55, 14, 3.5, 3.5,
                                                 "#4a3a28", "#4e5a66", 1))
    light = path("M18.5 60V22Q18.5 18.5 22 18.500H88Q91.5 18.5 91.5 "
                 "22V30Q50 34 18.5 60Z", "#ffffff40")
    return (floor(66, 116, 50, 6) + board + light + clip +
            drop(page(46, 38, 64, 78, 18, tint="#ffffff"), -3, 3, .35))


def crumpled(x, y, r, turn):
    pts = []
    for i in range(9):
        a = 2 * math.pi * i / 9 + turn
        k = r * (1 if i % 2 else .84)
        pts.append((x + k * math.cos(a), y + k * math.sin(a)))
    d = "M" + "L".join(f"{a:.1f} {b:.1f}" for a, b in pts) + "Z"
    out = path(d, grad((0, "#ffffff"), (1, "#bccbdc"), b=(.6, 1)), "#8fa2b6",
               1.1)
    for i in range(0, 9, 2):
        out += path(f"M{x} {y}L{pts[i][0]:.1f} {pts[i][1]:.1f}",
                    edge="#a9bacb", w=1)
    return out


@icon
def trash():
    inside = (crumpled(47, 86, 16, .3) + crumpled(73, 90, 17, 1.1) +
              crumpled(60, 64, 17, 2.0) + crumpled(83, 62, 14, .7) +
              crumpled(38, 60, 12, 1.7))
    back = oval(62, 26, 42, 10, "#6f8294", "#5a6b7c", 1.4)
    glass = path("M20 26L31 106Q32 116 62 116T93 106L104 26Q100 36 62 36T20 26"
                 "Z", grad((0, "#e4f2ffb0"), (.18, "#ffffff40"), (.5,
                           "#bcd8f050"), (.85, "#8ab0d260"), (1, "#5c84aab0"),
                           b=(1, 0)), "#5a7088", 1.6)
    ribs = "".join(path(f"M{20+i*12} {34 if i in (0, 7) else 36.5}"
                        f"L{31+i*8.9} 112", edge="#ffffff70", w=1.6)
                   for i in range(1, 7))
    rim = (oval(62, 26, 42, 10, "none", "#4e5f70", 6.5) +
           oval(62, 25.5, 42, 10, "none", "#dfe8f0", 4) +
           path("M21 23A42 10 0 0 1 80 16.5", edge="#ffffff", w=2.5))
    light = path("M27 42L36 108Q42 111 48 112L42 45Z", "#ffffff90")
    low = path("M33 100Q62 112 92 100", edge="#ffffff70", w=2)
    return (floor(66, 114, 42, 8) + back + inside + glass + ribs + light + low +
            rim)


@icon
def camera():
    back = path("M14 38L22 31H112L118 38V96L110 103H22Z", "#1c232b",
                "#12171d", 1.4)
    hump = path("M40 34L47 20Q48 18 51 18H79Q82 18 83 20L90 34Z",
                grad((0, "#b9c3cc"), (1, "#5a6673")), "#2a333d", 1.6)
    body = rect(9, 33, 106, 70, 8, grad((0, "#8e9aa7"), (.3, "#4f5b68"),
                                        (.7, "#2c353f"), (1, "#191f26")),
                "#12171d", 1.7)
    band = rect(10, 33.8, 104, 15, 7, steel(), "#5b6672", 1)
    flash = rect(17, 53, 17, 10, 2, grad((0, "#ffffff"), (1, "#b9d4ea")),
                 "#6a7683", 1.3)
    red = oval(103, 41, 4.5, 3, ball((0, "#ff9a80"), (1, "#c01c10")),
               "#7c1008", 1)
    lens = (oval(64, 69, 31, 31, metal((0, 0), (1, 1)), "#2a333d", 1.6) +
            oval(64, 69, 25, 25, "#11161c", "#5b6672", 1.5) +
            oval(64, 69, 19, 19, ball((0, "#8fd0ff"), (.35, "#2a66c4"),
                                      (1, "#0a1440"), c=(.4, .75)), "#0a0e14",
                 1.6) +
            oval(57, 60, 9, 6, "#ffffffc8", more='transform="rotate(-32 57 60)"'
                 ) + oval(72, 79, 3.5, 2.5, "#ffffff80"))
    return floor(66, 106, 54, 7) + back + hump + body + band + flash + red + lens


@icon
def home():
    side = path("M66 60L110 46V94L66 114Z", grad((0, "#e9d5b0"),
                                                 (1, "#b89a6a")), "#7a6238",
                1.5)
    front = path("M18 62L42 34L66 60V114L18 100Z", grad((0, "#fff8e6"),
                                                        (1, "#e6d2a8")),
                 "#7a6238", 1.5)
    door = path("M36 72L50 75V109L36 105Z", grad((0, "#5aa0ec"),
                                                 (1, "#184c9c")), "#0f3470",
                1.4)
    knob = oval(46.5, 92, 1.7, 1.9, "#ffe9a0")
    window = (path("M76 68L100 59V79L76 90Z", grad((0, "#bfe4ff"),
                                                   (1, "#4a94dc")), "#ffffff",
                   2.5) + path("M88 63.500V84.500M76 79L100 69",
                                 edge="#ffffff", w=2))
    roof = (path("M42 26L92 14L118 46L66 62Z", grad((0, "#f28a6c"),
                 (.5, "#d04a30"), (1, "#9c2814"), b=(.4, 1)), "#6c1a0a", 1.6) +
            path("M42 26L10 64L17 68L42 37L62 60L66 62L68 57Z",
                 grad((0, "#ffb8a0"), (1, "#c0402a")), "#6c1a0a", 1.5))
    tiles = "".join(path(f"M{47+i*6} {33+i*7.5}L{97+i*6.5} {20+i*8}",
                         edge="#8c200e70", w=1.6) for i in range(4))
    smoke = path("M80 24V8L92 5V20Z", grad((0, "#e2b49a"), (1, "#a4664a")),
                 "#6c3a22", 1.4)
    return (floor(66, 112, 54, 8) + side + front + door + knob + window +
            smoke + roof + tiles)


@icon
def documents():
    inside = group(page(38, 9, 54, 72, 15), "rotate(-7 64 50)")
    return folder(inside)


@icon
def downloads():
    arrow = path("M66 47H90V75H106L78 106L50 75H66Z",
                 grad((0, "#c4f49c"), (.5, "#58c03c"), (.52, "#349a1e"),
                      (1, "#74d852")), "#1d6a10", 2)
    light = path("M69 50H87V78Q78 84 60 78H69Z", "#ffffff60")
    return folder() + drop(arrow + light, 2, 3, .4)


@icon
def pictures():
    inside = group(rect(28, 14, 70, 56, 2, "#ffffff", "#8593a3", 1.3) +
                   rect(33, 19, 60, 42, 1, grad((0, "#2f86dc"), (1, "#c4e8fc")),
                        "#5c6b7b", 1) +
                   oval(80, 29, 5.5, 5.5, "#ffe768") +
                   path("M33 61V52L48 34L60 48L68 41L93 61Z", "#3f9a3a"),
                   "rotate(-6 64 40)")
    return folder(inside)


@icon
def computer():
    sky = path("M15 15H115V100H15Z", grad((0, "#1b4fb0"), (.6, "#2f86e0"),
                                          (1, "#8fd4fb")))
    ring = (oval(66, 60, 21, 21, ball((0, "#a8dcff"), (.5, "#2a70d8"),
                                      (1, "#0c2470"))) +
            path("M36 70C26 76 40 76 68 66C96 56 106 46 96 48",
                 edge="#eef3f7", w=5))
    return screen(sky + ring)


@icon
def sound():
    """A loudspeaker in its box"""
    box = grad((0, "#f7f9fb"), (.5, "#c3ccd5"), (1, "#7d8995"))
    front = grad((0, "#5a6672"), (1, "#20272f"))
    cone = ball((0, "#8b97a3"), (.55, "#3f4a55"), (1, "#11161b"))
    out = floor(64, 119, 40, 7) + rect(27, 6, 74, 112, 9, box, "#4b5661", 1.6)
    out += rect(33, 12, 62, 100, 5, front, "#1a2027", 1.4)
    for y, r in ((34, 14), (78, 26)):
        out += oval(64, y, r, r, grad((0, "#e9eef2"), (1, "#76828e")),
                    "#161b20", 1.2)
        out += oval(64, y, r * .82, r * .82, cone)
        out += oval(64, y, r * .34, r * .34,
                    ball((0, "#a8dcff"), (.5, "#2a70d8"), (1, "#0c2470")))
    return out + path("M35 14H93V46Q62 50 35 74Z",
                      grad((0, "#ffffff60"), (1, "#ffffff10")))


@icon
def network():
    """A ball that sends, with waves on both sides"""
    metal = grad((0, "#f7f9fb"), (.5, "#aab5c0"), (1, "#5e6a76"), b=(1, 0))
    out = floor(64, 118, 36, 7)
    out += path("M57 58H71L80 112Q64 120 48 112Z", metal, "#46525e", 1.5)
    out += path("M54 84H75", edge="#5e6a76", w=2.4)
    for r, w in ((26, 8), (44, 8.5)):
        d = (f"M{64 - r * .78} {44 - r * .72}A{r} {r} 0 0 0 {64 - r * .78} "
             f"{44 + r * .72}M{64 + r * .78} {44 - r * .72}A{r} {r} 0 0 1 "
             f"{64 + r * .78} {44 + r * .72}")
        out += path(d, edge="#0c3f86", w=w + 3) + path(d, edge="#2f86e0", w=w)
        out += path(d, edge="#a8dcff", w=w * .3)
    return out + oval(64, 44, 15, 15, ball((0, "#d4f7ff"), (.45, "#2f86e0"),
                                            (1, "#0c2470")), "#0c2470", 1.6)


@icon
def stick():
    """A USB stick, lying across the corner"""
    plug = (rect(47, 6, 34, 34, 2.5, metal(), "#55606c", 1.6) +
            rect(53, 15, 8, 9, 1, "#2a333d", "#8793a0", 1) +
            rect(67, 15, 8, 9, 1, "#2a333d", "#8793a0", 1))
    body = rect(38, 38, 52, 84, 10, grad((0, "#7cc0f8"), (.35, "#2f86e0"),
                                         (1, "#123f92"), b=(1, 0)),
                "#0c2f70", 1.8)
    label = rect(47, 62, 34, 40, 4, steel(), "#0c2f70", 1.2)
    sign = (path("M64 96V69M64 90L55 83V78M64 86L73 79V75", edge="#2c4a7c",
                 w=3) +
            oval(64, 97, 3.6, 3.6, "#2c4a7c") + oval(55, 77, 3, 3, "#2c4a7c") +
            rect(70.5, 71.5, 5, 5, .5, "#2c4a7c") +
            path("M64 64.500L68 71H60Z", "#2c4a7c"))
    light = path("M42 50Q42 42 50 42H62V118H50Q42 118 42 110Z",
                 grad((0, "#ffffff70"), (1, "#ffffff08")))
    lamp = oval(64, 50, 4, 4, ball((0, "#f4ffd8"), (.5, "#9ae83c"),
                                   (1, "#3c8a10")), "#0c2f70", 1)
    return (floor(66, 116, 46, 7, .36) +
            group(plug + body + label + sign + light + lamp,
                  "translate(0 -1) rotate(38 64 64) translate(6 6) "
                  "scale(.9)"))


@icon
def screens():
    """Two of them, one behind the other"""
    def one(x, y, k, top, low):
        foot = (oval(64, 104, 20, 5, steel(), "#5b6672", 1.3) +
                path("M57 86H71L73 103H55Z", metal(), "#66717d", 1.2))
        rim = rect(10, 20, 108, 70, 6, grad((0, "#fbfcfd"), (.5, "#c3ccd5"),
                                            (1, "#8a96a2"), b=(.3, 1)),
                   "#505b67", 1.9)
        face = rect(17, 27, 94, 55, 2, grad((0, top), (1, low)), "#1b232d",
                    1.6)
        light = path("M18 28H110V48Q60 46 18 64Z",
                     grad((0, "#ffffff90"), (1, "#ffffff14")))
        return group(foot + rim + face + light,
                     f"translate({x} {y}) scale({k})")
    return (floor(68, 115, 50, 7) + one(40, 2, .68, "#5d6b7e", "#10151c") +
            drop(one(0, 24, .84, "#2f86e0", "#123f92"), 3, 2, .5))


@icon
def update():
    """An arrow of glass that goes around a planet's ring"""
    def turn(a):
        d = ("M20 60A44 44 0 0 1 91 27L100 17L106 50L73 47L82 37"
             "A30 30 0 0 0 34 60Z")
        return (group(path(d, grad((0, "#c8f4a0"), (.45, "#4cb032"),
                                   (1, "#1c7016")), "#165c10", 1.8) +
                      path("M25 56A39 39 0 0 1 90 31L98 23",
                           edge="#ffffffa0", w=3.4),
                      f"rotate({a} 64 63)"))
    return (floor(66, 114, 44, 8) + turn(0) + turn(180) +
            oval(64, 63, 15, 15, ball((0, "#d4f7ff"), (.45, "#2f86e0"),
                                      (1, "#0c2470")), "#0c2470", 1.6))


@icon
def snake():
    face = (rect(7, 9, 114, 108, 12, steel(), "#4a5561", 1.8) +
            rect(15, 17, 98, 92, 7, grad((0, "#2f4438"), (1, "#0a130d")),
                 "#0a0e0c", 2))
    d = "M88 38H46Q36 38 36 49T46 60H78Q88 60 88 71T78 82H34"
    body = (path(d, edge="#0c4a1c", w=22) + path(d, edge="#2f9e44", w=18.5) +
            path(d, edge="#62d070", w=11) +
            path("M84 33H46Q31 34 31 47M44 55H78Q92 57 93 68M76 77H36",
                 edge="#d8ffd4b0", w=3.5))
    scales = path(d, edge="#1d7a3070", w=17,
                  more='style="stroke-dasharray:2.5 8;stroke-linecap:butt"')
    head = (oval(91, 38, 14.5, 12.5, ball((0, "#c4f8bc"), (.5, "#4cbc5c"),
                                             (1, "#1a7a2c")), "#0c4a1c", 1.8) +
            oval(94, 32.5, 4.2, 4.2, "#ffffff", "#0c4a1c", 1) +
            oval(95.5, 32.5, 2, 2.6, "#101810") +
            oval(97, 43, 1.4, 1.4, "#0c4a1c") +
            path("M105 40L113 38M113 38L118 34M113 38L118 41", edge="#e8432c",
                 w=2.6))
    apple = (oval(101, 91, 10, 9.5, ball((0, "#ffc4b4"), (.4, "#ea3c28"),
                                          (1, "#8c1408")), "#6c0e06", 1.3) +
             path("M101 83Q101 76 105 74", edge="#5c3818", w=2.5) +
             path("M103 79Q108 72 113 76Q109 82 103 79Z", "#5cc040", "#24701a",
                  1))
    light = path("M17 24Q17 19 22 19H106Q111 19 111 24V46Q60 42 17 70Z",
                 grad((0, "#ffffff58"), (1, "#ffffff10")))
    return (floor(66, 118, 56, 6) + face + body + scales + apple + light + head)


@icon
def clock():
    ticks = "".join(path(f"M64 {25 if i % 3 else 24}V{29 if i % 3 else 33}",
                         edge="#2c3844", w=2.4 if i % 3 else 4,
                         more=f'transform="rotate({i*30} 64 61)"')
                    for i in range(12))
    hands = (path("M64 61L45 49", edge="#1c2630", w=6.5) +
             path("M64 61L82 34", edge="#1c2630", w=5) +
             path("M58.5 56L88 84",
                  edge="#d8301c", w=2.2) +
             oval(64, 61, 5, 5, ball((0, "#ff9a80"), (1, "#b81e10")),
                  "#6c0e06", 1))
    return (floor(66, 114, 44, 8) +
            oval(66, 63, 53, 53, "#4c5763", "#39434e", 1.5) +
            oval(64, 61, 53, 53, metal((0, 0), (1, 1)), "#55606c", 1.6) +
            oval(64, 61, 43.5, 43.5, "#6c7884", "#4a5561", 1.5) +
            oval(64, 61, 41.5, 41.5, grad((0, "#dfe7ef"), (.4, "#ffffff"),
                                              (1, "#f0f4f8"))) + ticks + hands +
            path("M24.5 52A40.5 40.5 0 0 1 103.5 52Q70 48 24.5 62Z",
                 grad((0, "#ffffffb0"), (1, "#c8e0f820"))) +
            path("M27 74Q64 96 101 74Q64 106 27 74Z", "#a8c8e818"))


@icon
def tasks():
    board = rect(17, 14, 90, 102, 7, grad((0, "#5f9fe8"), (.5, "#2a66c0"),
                                          (1, "#143f88"), b=(.5, 1)),
                 "#0f3070", 1.7)
    sheet = rect(26, 27, 72, 81, 2, grad((0, "#ffffff"), (1, "#dfe7f0"),
                                         b=(.5, 1)), "#7a8ca0", 1.3)
    rows = ""
    for i, y in enumerate((40, 62, 84)):
        rows += rect(34, y, 14, 14, 2.5, grad((0, "#ffffff"),
                                                (1, "#d3dde8")), "#6b7c8e", 1.6)
        rows += path(f"M55 {y+7}H{89 if i != 1 else 80}", edge="#9aa9b9", w=4)
        if i < 2:
            rows += path(f"M35.5 {y+5}L41 {y+11}L52 {y-5}", edge="#1f7a14",
                         w=6.5) + path(f"M35.5 {y+5}L41 {y+11}L52 {y-5}",
                                         edge="#52c03a", w=3.8)
    clip = (path("M42 28V17Q42 13 46 13H53Q53 5 62 5T71 13H78Q82 13 82 17V28Z",
                 steel(), "#4e5a66", 1.6) + oval(62, 13.5, 3.5, 3.5,
                                                 "#2a4a80", "#4e5a66", 1))
    light = path("M19.5 70V22Q19.5 16.5 25 16.500H99Q104.5 16.5 104.5 "
                 "22V32Q60 34 19.5 70Z", "#ffffff30")
    return floor(66, 117, 50, 6) + board + sheet + rows + light + clip


@icon
def browser():
    sea = ball((0, "#bfe6ff"), (.3, "#4aa4f0"), (.7, "#1450b8"),
               (1, "#081f5c"))
    land = grad((0, "#a4dc60"), (1, "#2c8a2a"))
    hole = '<clipPath id="ball"><circle cx="64" cy="60" r="44"/></clipPath>'
    defs.append(hole)
    ground = (path("M28 34C40 20 52 24 54 32C62 32 60 42 52 44C50 54 40 52 38 60"
                   "C30 60 22 52 28 34Z", land, "#1c6a1c", 1.2) +
              path("M44 66C54 62 64 68 62 78C60 88 54 92 52 104C44 98 40 78 44 "
                   "66Z", land, "#1c6a1c", 1.2) +
              path("M72 24C86 18 104 30 108 48C104 58 96 50 92 58C96 72 88 86 "
                   "82 84C76 78 78 66 72 62C66 54 70 48 76 46C74 40 66 34 72 24Z",
                   land, "#1c6a1c", 1.2))
    lines = "".join(path(f"M{64-w} 60A{w} 44 0 0 1 {64+w} 60A{w} 44 0 0 1 "
                         f"{64-w} 60Z", edge="#ffffff38", w=1.4)
                    for w in (16, 33))
    lines += path("M20 60H108M27 38Q64 50 101 38M27 82Q64 70 101 82",
                  edge="#ffffff38", w=1.4)

    front = "M8 86C20 94 50 86 78 73C106 60 124 45 121 35"
    return (floor(66, 114, 42, 8) + oval(64, 60, 44, 44, sea, "#081f5c", 1.6) +
            f'<g clip-path="url(#ball)">{ground}{lines}</g>' +
            path("M25 48A41 41 0 0 1 103 48Q66 64 25 48Z",
                 grad((0, "#ffffffc0"), (1, "#ffffff20"))) +
            path("M36 91Q64 108 92 91Q64 116 36 91Z", "#9cdcff60") +
            path(front, edge="#3f4b57", w=11) + path(front, edge="#aab5c0", w=8.5)
            + path(front, edge="#f6f8fa", w=3.5))


SOFT = ('<filter id="soft" x="-40%" y="-200%" width="180%" height="500%">'
        '<feGaussianBlur stdDeviation="4 2.5"/></filter><filter id="dark" '
        'x="-30%" y="-30%" width="160%" height="160%"><feColorMatrix values="'
        '0 0 0 0 0  0 0 0 0 0.02  0 0 0 0 0.06  0 0 0 1 0"/><feGaussianBlur '
        'stdDeviation="2.2"/></filter>')


def svg(name):
    del defs[:]
    body = icons[name]()
    return ('<svg xmlns="http://www.w3.org/2000/svg" width="128" height="128" '
            f'viewBox="0 0 128 128"><defs>{SOFT}{"".join(defs)}</defs>{body}'
            '</svg>\n')


if __name__ == "__main__":
    os.makedirs(sys.argv[1], exist_ok=True)
    for n in icons:
        with open(os.path.join(sys.argv[1], n.rstrip("_") + ".svg"), "w") as f:
            f.write(svg(n))
