#!/usr/bin/env python3
"""Draw the mark of Mondas: a chip with LOGIC 66 on it in 1s and 0s.

  mondas.svg         the whole chip, on the deep blue
  mondas-small.svg   the plain one, for icons: 0110 over 0110, which is 6 and 6
  mondas-tile.svg    the plain one on the deep blue, for places that want a square
  mondas-512.png     the same, as a picture    (if cairosvg is here)
  mondas.txt         in letters, for a terminal. lib/mark.l66 makes the same

The shapes are in fonts/make.py, since Mondas WC draws them as letters.

Usage: logo/make.py    (needs skia-pathops and fontTools)
"""
import importlib.util
import os
from fontTools.pens.svgPathPen import SVGPathPen
from fontTools.pens.transformPen import TransformPen
from fontTools.ttLib import TTFont

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("shapes", os.path.join(HERE, "..", "fonts", "make.py"))
shapes = importlib.util.module_from_spec(spec)
spec.loader.exec_module(shapes)
PALE, DIM, DEEP = "#a0ceff", "#4a70b0", "#0e2350"
BITS = [format(ord(c), "08b") for c in "LOGIC 66"]


def drawn(path, colour):
    """A shape with y going up, as an element of a picture, where it goes down."""
    pen = SVGPathPen(None)
    path.draw(pen)
    return f'<path transform="scale(1,-1)" fill="{colour}" d="{pen.getCommands()}"/>'


def picture(inside, room, ground=None):
    back = f'<rect x="{-room}" y="{-room}" width="{2 * room}" height="{2 * room}" fill="{ground}"/>' if ground else ""
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="{-room} {-room} {2 * room} {2 * room}">'
            f'{back}{inside}</svg>\n')


def digits():
    """The bits, in our own lettering: the 1s bright, and the 0s dim."""
    font = TTFont(os.path.join(HERE, "..", "fonts", "MondasAnchor-Bold.ttf"))
    glyphs, names = font.getGlyphSet(), font.getBestCmap()
    cell, line = shapes.CELL, shapes.LINE       # the chip's own grid
    k = line * 0.72 / 1400                      # a digit is 1400 high, and 900 wide
    out = ""
    for digit, colour in (("0", DIM), ("1", PALE)):
        pen = SVGPathPen(glyphs)
        for j, row in enumerate(BITS):
            for i, bit in enumerate(row):
                if bit == digit:
                    x, y = (i - 3.5) * 3 * cell, (3.5 - j) * line
                    glyphs[names[ord(digit)]].draw(TransformPen(pen, (k, 0, 0, k, x - 450 * k, y - 700 * k)))
        out += f'<path transform="scale(1,-1)" fill="{colour}" d="{pen.getCommands()}"/>'
    return out


def letters():
    """The chip as text, as CHIP_LINES in lib/mark.l66 has it."""
    rows = ["     " + "   ".join(["▄▄"] * 5), "  █" + "▀" * 26 + "█"]
    for j, row in enumerate(BITS):
        leg = "  " if j % 2 else "▄▄"
        rows.append(leg + "█  " + "  ".join(row) + "  █" + leg)
    rows += ["  █" + "▄" * 26 + "█", "     " + "   ".join(["▀▀"] * 5)]
    return "\n".join(r.rstrip() for r in rows) + "\n"


def write(name, whole):
    with open(os.path.join(HERE, name), "w") as f:
        f.write(whole)


write("mondas.svg", picture(drawn(shapes.chip(), PALE) + digits(), 1080, DEEP))
write("mondas-small.svg", picture(drawn(shapes.small_chip(), PALE), 1000))
write("mondas-tile.svg", picture(drawn(shapes.small_chip(), PALE), 1250, DEEP))
write("mondas.txt", letters())
try:
    import cairosvg
    cairosvg.svg2png(open(os.path.join(HERE, "mondas-tile.svg"), "rb").read(), write_to=os.path.join(HERE, "mondas-512.png"),
                     output_width=512, output_height=512)
except ImportError:
    print("No cairosvg, so no picture")
