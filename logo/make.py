#!/usr/bin/env python3
"""Draw the mark of Mondas, from the shapes in fonts/make.py.

  mondas.svg         the mark, in the pale blue
  mondas-small.svg   the plain one, for 32 dots and fewer
  mondas-tile.svg    the mark on the deep blue, for places that want a square
  mondas-512.png     the same, as a picture    (if cairosvg is here)
  mondas.txt         in letters, for fastfetch

Usage: logo/make.py    (needs skia-pathops and fontTools)
"""
import importlib.util
import os
from fontTools.pens.svgPathPen import SVGPathPen

HERE = os.path.dirname(os.path.abspath(__file__))
spec = importlib.util.spec_from_file_location("shapes", os.path.join(HERE, "..", "fonts", "make.py"))
shapes = importlib.util.module_from_spec(spec)
spec.loader.exec_module(shapes)
PALE, DEEP = "#a0ceff", "#0e2350"


def svg(path, room, ground=None):
    pen = SVGPathPen(None)
    path.draw(pen)
    back = f'<rect x="{-room}" y="{-room}" width="{2 * room}" height="{2 * room}" fill="{ground}"/>' if ground else ""
    return (f'<svg xmlns="http://www.w3.org/2000/svg" viewBox="{-room} {-room} {2 * room} {2 * room}">{back}'
            f'<path transform="scale(1,-1)" fill="{PALE}" d="{pen.getCommands()}"/></svg>\n')


def write(name, whole):
    with open(os.path.join(HERE, name), "w") as f:
        f.write(whole)


def letters(path, wide, high):
    """The mark in half blocks: two dots to a character, one above the other. Each dot
    is on if the middle of it is inside the shape."""
    dot, tall = 1900 / wide, 1900 / high / 2    # a letter of Anchor is 9 by 22
    inside = lambda x, y: shapes.op(path, shapes.box(x - 1, y - 1, x + 1, y + 1), shapes.PathOp.INTERSECTION).area != 0
    rows = [[inside(-950 + dot * (i + .5), 950 - tall * (j + .5)) for i in range(wide)] for j in range(high * 2)]
    return "\n".join("".join(" ▀▄█"[a + 2 * b] for a, b in zip(rows[2 * j], rows[2 * j + 1])).rstrip() for j in range(high)) + "\n"


write("mondas.svg", svg(shapes.mark(), 1000))
write("mondas-small.svg", svg(shapes.world(), 1000))
write("mondas-tile.svg", svg(shapes.mark(), 1250, DEEP))
write("mondas.txt", letters(shapes.mark(), 38, 15))
try:
    import cairosvg
    cairosvg.svg2png(open(os.path.join(HERE, "mondas-tile.svg"), "rb").read(), write_to=os.path.join(HERE, "mondas-512.png"),
                     output_width=512, output_height=512)
except ImportError:
    print("No cairosvg, so no picture")
