#!/usr/bin/env python3
# SPDX-License-Identifier: 0BSD
"""Makes the pictures that BDE uses from what draw.py draws. It needs Pillow,
and Chromium to turn SVG into pixels:

    python3 sheet.py /path/to/chromium

It isn't part of building BDE, because icons.png is kept with the source."""
import os
import subprocess
import sys
import tempfile

from PIL import Image, ImageFilter

import draw

# The order of enum icon in src/desk.h, and the sizes in src/look.c
NAMES = """terminal folder_ file picture info power restart quit settings editor
calculator monitor paint mines brush cut copy paste trash camera home documents
downloads pictures computer sound network clock stick screens update""".split()
SIZES = (64, 48, 32, 24, 20, 16)
APPS = ("clock", "snake", "tasks")
BIG = 512


def render(names, floor):
    """All of them next to each other, very big"""
    style = "*{margin:0}svg{float:left;width:%dpx;height:%dpx}" % (BIG, BIG)
    if not floor:
        style += ".floor{display:none}"
    page = "".join(
        # Names of colors have to differ within a page.
        draw.svg(n).replace('id="', f'id="{n}').replace("url(#", f"url(#{n}")
        for n in names)
    with tempfile.TemporaryDirectory() as d:
        with open(d + "/a.html", "w") as f:
            f.write(f'<!DOCTYPE html><style>{style}</style><body '
                    f'style="width:{8 * BIG}px">{page}')
        rows = (len(names) + 7) // 8
        subprocess.run([sys.argv[1], "--headless", "--no-sandbox",
                        "--hide-scrollbars", "--disable-gpu",
                        "--default-background-color=00000000",
                        f"--window-size={8 * BIG},{rows * BIG}",
                        f"--screenshot={d}/a.png", f"file://{d}/a.html"],
                       check=True, stderr=subprocess.DEVNULL)
        big = Image.open(d + "/a.png").convert("RGBA")
        return [big.crop((i % 8 * BIG, i // 8 * BIG, (i % 8 + 1) * BIG,
                          (i // 8 + 1) * BIG)) for i in range(len(names))]


def scaled(im, size, sharp=0):
    out = im.convert("RGBa").resize((size, size), Image.LANCZOS, reducing_gap=4)
    out = out.convert("RGBA")
    if sharp:
        a = out.getchannel("A")
        out = out.filter(ImageFilter.UnsharpMask(0.6, sharp, 0))
        out.putalpha(a)
    return out


def filling(im):
    """Without the room around it, because small ones need every pixel"""
    x0, y0, x1, y1 = im.getchannel("A").point(
        lambda v: 255 if v > 40 else 0).getbbox()
    side = max(x1 - x0, y1 - y0) + 8
    x, y = (x0 + x1 - side) // 2, (y0 + y1 - side) // 2
    out = Image.new("RGBA", (side, side))
    out.paste(im, (-x, -y))
    return out


def edged(im, size):
    """With a thin dark edge, so that paper can be seen on paper"""
    wide = im.width / size * 0.42
    a = im.getchannel("A").filter(ImageFilter.GaussianBlur(wide))
    edge = Image.new("RGBA", im.size, (38, 50, 66, 0))
    edge.putalpha(a.point(lambda v: min(150, v * 2)))
    return Image.alpha_composite(edge, im)


here = os.path.dirname(os.path.abspath(__file__))
sheet = Image.new("RGBA", (sum(SIZES), SIZES[0] * len(NAMES)))
whole, plain = render(NAMES, True), render(NAMES, False)
for i in range(len(NAMES)):
    x = 0
    for size in SIZES:
        im = (scaled(whole[i], size) if size > 32 else
              scaled(edged(filling(plain[i]), size), size,
                     60 if size > 24 else 90))
        sheet.paste(im, (x, i * SIZES[0]))
        x += size
sheet.save(here + "/../icons.png", optimize=True)
for n, im in zip(APPS, render(APPS, False)):
    scaled(filling(im), 64).save(f"{here}/../../apps/{n}.png", optimize=True)
