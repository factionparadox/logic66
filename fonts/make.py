#!/usr/bin/env python3
"""Make Mondas Anchor from Anchor.

Anchor is drawn as the caption generator meant it. On a tube the beam spreads,
so what was seen was heavier and rounder. This makes that, and:

  - gives the capital I its feet, which it had on the screen
  - puts the underscore at the bottom, since it was the same as a dash
  - adds the dashes, quotes, arrows and other marks that programs use now

Usage: fonts/make.py    (needs fontTools and skia-pathops)
"""
import os
from fontTools.pens.cu2quPen import Cu2QuPen
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib import TTFont
from pathops import LineCap, LineJoin, Path, op, PathOp, simplify

HERE = os.path.dirname(os.path.abspath(__file__))
WIDE = 900                      # every character is as wide as this
STEM = 150                      # and every stroke, in the original
# How much the beam adds to a stroke: across, where it is moving, and up and down.
WEIGHTS = {"Regular": (72, 44), "Bold": (125, 80)}


def box(x0, y0, x1, y1):
    p = Path()
    p.moveTo(x0, y0); p.lineTo(x1, y0); p.lineTo(x1, y1); p.lineTo(x0, y1); p.close()
    return p


def shape(*points):
    p = Path()
    p.moveTo(*points[0])
    for q in points[1:]:
        p.lineTo(*q)
    p.close()
    return p


def ring(x, y, outside, inside):
    def round_one(r):
        k, p = r * 0.5523, Path()
        p.moveTo(x + r, y)
        for a, b, c, d in ((1, 0, 0, 1), (0, -1, 1, 0), (-1, 0, 0, -1), (0, 1, -1, 0)):
            at = lambda u, v: (x + a * u + b * v, y + c * u + d * v)
            p.cubicTo(*at(r, k), *at(k, r), *at(0, r))
        p.close()
        return p
    return op(round_one(outside), round_one(inside), PathOp.DIFFERENCE)


def joined(*paths):
    whole = Path()
    for p in paths:
        whole = op(whole, p, PathOp.UNION)
    return whole


def turned(path, a, b, c, d, e, f):
    return path.transform(a, b, c, d, e, f)


def new_marks():
    """What Anchor hasn't got, at its own weight: {character: path}."""
    middle, dash = WIDE / 2, box(0, 625, 900, 775)
    dot = lambda x, y=0, s=150: box(x, y, x + s, y + s)
    right = joined(box(100, 625, 700, 775), shape((430, 1000), (560, 1000), (850, 700), (560, 400), (430, 400), (670, 700)))
    up = turned(right, 0, 1, -1, 0, middle + 700, 700 - middle)
    marks = {
        "I": joined(box(375, 0, 525, 1400), box(195, 0, 705, 150), box(195, 1250, 705, 1400)),
        "_": box(0, -300, 900, -150),
        "\u2010": box(150, 625, 750, 775), "\u2011": box(150, 625, 750, 775),
        "\u2012": dash, "\u2013": dash, "\u2014": dash, "\u2015": dash, "\u2212": box(100, 625, 800, 775),
        "\u2026": joined(dot(60), dot(375), dot(690)),
        "\u2022": box(275, 525, 625, 875),
        "\u2192": right, "\u2190": turned(right, -1, 0, 0, 1, WIDE, 0),
        "\u2191": up, "\u2193": turned(up, 1, 0, 0, -1, 0, 1400),
        "\u2713": shape((100, 650), (230, 760), (380, 560), (700, 1200), (830, 1130), (420, 300), (330, 300)),
        "\u25a0": box(150, 400, 750, 1000), "\u25cf": box(200, 450, 700, 950),
        "\u25b6": shape((200, 300), (200, 1100), (750, 700)), "\u25bc": shape((100, 950), (800, 950), (450, 400)),
        # The plain marks for these, as switches everywhere have them (IEC 60417):
        # held where it is, the whole screen, off and on.
        "\u23f8": joined(box(150, 150, 350, 1250), box(550, 150, 750, 1250)),
        "\u26f6": joined(*[turned(joined(box(0, 1100, 330, 1250), box(0, 920, 150, 1250)), x, 0, 0, y, e, f)
                           for x, y, e, f in ((1, 1, 50, 0), (-1, 1, 850, 0), (1, -1, 50, 1400), (-1, -1, 850, 1400))]),
        "\u2b58": ring(450, 700, 400, 250),
        "\u23fd": box(375, 150, 525, 1250),
        "\ufffd": op(box(100, 0, 800, 1400), box(250, 150, 650, 1250), PathOp.DIFFERENCE),
    }
    return marks


def line(wide, *points):
    """A conductor: a line through all of the points, with square ends."""
    p = Path()
    p.moveTo(*points[0])
    for q in points[1:]:
        p.lineTo(*q)
    p.stroke(wide, LineCap.BUTT_CAP, LineJoin.MITER_JOIN, 4)
    p.convertConicsToQuads()
    return simplify(p)


def controls():
    """What can be done with a window, as a circuit diagram would say it. Each is drawn
    over two characters, so write a space after it and it keeps to the grid.

    All three are the same valve, with its envelope and its terminals. What is inside
    says what becomes of the current:

      held      two plates with a gap: the charge stays, and nothing flows
      whole     a core that has driven the envelope apart, out to every corner
      cut       the supply comes in where the envelope is broken, and goes to earth
    """
    T = 84                                      # a conductor, before the beam widens it
    x, y, r, c = 900, 700, 640, 280             # the middle, half the width, and the cut corner
    corner = [(-r + c, r), (r - c, r), (r, r - c), (r, -r + c), (r - c, -r), (-r + c, -r), (-r, -r + c), (-r, r - c)]
    e = [(x + u, y + v) for u, v in corner]
    lug = lambda u, v, w=90, h=90: box(x + u - w, y + v - h, x + u + w, y + v + h)

    held = joined(line(T, (x, y + r), *e[1:], e[0], (x, y + r)),
                  box(x - 300, y - 370, x - 130, y + 370), box(x + 130, y - 370, x + 300, y + 370),
                  line(T, (x - 800, y), (x - 200, y)), line(T, (x + 200, y), (x + 800, y)),
                  lug(-780, 0, 60, 170), lug(780, 0, 60, 170))

    parts = [op(lug(0, 0, 230, 230), lug(0, 0, 70, 70), PathOp.DIFFERENCE)]
    for a in (-1, 1):
        for b in (-1, 1):
            at = lambda u, v: (x + a * u, y + b * v)
            parts.append(line(T, at(190, 190), at(600, 600)))
            # a quarter of the envelope, further out
            parts.append(line(T * 1.4, at(230, 800), at(430, 800), at(800, 430), at(800, 230)))
    whole = joined(*parts)

    cut = joined(line(T, (x + 250, y + r), *e[1:], e[0], (x - 250, y + r)),
                 line(T, (x, y + 850), (x, y + 60)), lug(0, 840, 170, 60),
                 box(x - 400, y - 20, x + 400, y + 90), box(x - 260, y - 230, x + 260, y - 120), box(x - 120, y - 440, x + 120, y - 330))
    return {"\ue660": held, "\ue661": whole, "\ue662": cut}


def world():
    """The mark of Mondas: a world with an M cut through it to the bottom, 1900 across
    and around the point 0, 0. This is the plain one, for small sizes."""
    r, c = 950, 420
    disc = shape((-r + c, r), (r - c, r), (r, r - c), (r, -r + c), (r - c, -r), (-r + c, -r), (-r, -r + c), (-r, r - c))
    letter = shape((-540, -1000), (-540, 600), (-300, 600), (0, 170), (300, 600), (540, 600), (540, -1000),
                   (300, -1000), (300, 210), (0, -215), (-300, 210), (-300, -1000))
    return op(disc, letter, PathOp.DIFFERENCE)


def mark():
    """The whole one. Mondas was the twin of another world: one half is lit, the other is
    only an outline, and the M joins them."""
    whole, right = world(), box(0, -1000, 1000, 1000)
    edge = Path(whole)
    edge.stroke(170, LineCap.BUTT_CAP, LineJoin.MITER_JOIN, 4)
    edge.convertConicsToQuads()
    hollow = op(whole, simplify(edge), PathOp.INTERSECTION)
    return simplify(joined(op(whole, right, PathOp.DIFFERENCE), op(hollow, right, PathOp.INTERSECTION)))


# These look like others that Anchor does have.
SAME = {"\u2018": "'", "\u2019": "'", "\u201b": "'", "\u201c": '"', "\u201d": '"', "\u201a": ",", "\u2039": "<",
        "\u203a": ">", "\u00a0": " ", "\u2009": " ", "\u202f": " ", "\u2002": " ", "\u2003": " "}


def heavier(path, across, along):
    """The path with a round beam's width added all round it."""
    if not list(path.segments):
        return path
    # The beam is wider than it is high: squash, draw round, and stretch back.
    k = across / along
    tall = path.transform(1, 0, 0, k, 0, 0)
    edge = Path(tall)
    edge.stroke(across, LineCap.ROUND_CAP, LineJoin.ROUND_JOIN, 4)
    edge.convertConicsToQuads()
    return op(tall, edge, PathOp.UNION).transform(1, 0, 0, 1 / k, 0, 0)


def make(style, across, along):
    font = TTFont(os.path.join(HERE, "Anchor.ttf"))
    glyphs, cmap, order = font.getGlyphSet(), font.getBestCmap(), font.getGlyphOrder()
    paths = {}
    for name in order:
        p = Path()
        glyphs[name].draw(p.getPen(glyphSet=glyphs))
        paths[name] = simplify(p, clockwise=True) if list(p.segments) else p
    names = dict(cmap)
    marks = new_marks()
    marks["\u20ac"] = joined(paths[cmap[ord("C")]], box(0, 470, 560, 600), box(0, 800, 560, 930))
    for ch, p in marks.items():
        name = names.get(ord(ch)) or "uni%04X" % ord(ch)
        paths[name], names[ord(ch)] = p, name
    for ch, like in SAME.items():
        names[ord(ch)] = names[ord(like)]
    font.setGlyphOrder(order + [n for n in paths if n not in order])

    # These have thinner lines, so they get less of the beam's width.
    ready = {}
    for ch, p in controls().items():
        ready["uni%04X" % ord(ch)] = heavier(p, across * 0.6, along)
        names[ord(ch)] = "uni%04X" % ord(ch)
    # The mark of Mondas, whole and plain. The lettering has softened neither.
    for code, p in ((0xE666, mark()), (0xE667, simplify(world()))):
        ready["uni%04X" % code] = turned(p, 0.93, 0, 0, 0.93, 900, 700)
        names[code] = "uni%04X" % code
    font.setGlyphOrder(font.getGlyphOrder() + list(ready))

    glyf = font["glyf"]
    for name, p in [*paths.items(), *ready.items()]:
        pen = TTGlyphPen(None)
        # A TrueType outline goes clockwise, and in quadratic curves.
        simplify(p if name in ready else heavier(p, across, along), clockwise=True).draw(Cu2QuPen(pen, 2.0))
        glyf[name] = pen.glyph()
        glyf[name].recalcBounds(glyf)
        font["hmtx"][name] = (WIDE, getattr(glyf[name], "xMin", 0))
    for table in font["cmap"].tables:
        if table.isUnicode():
            table.cmap = {c: n for c, n in names.items() if c < 0x10000 or table.format == 12}
    for tag in ("fpgm", "prep", "cvt ", "gasp", "hdmx", "VDMX", "LTSH", "kern", "GPOS", "GSUB", "GDEF", "FFTM", "post"):
        if tag in font and tag != "post":
            del font[tag]
    font["post"].formatType, font["post"].isFixedPitch = 3.0, 1
    font["post"].underlinePosition, font["post"].underlineThickness = -300, 150

    # Room for a line. Accents on capitals may reach above it.
    for table, up, down in (("hhea", "ascent", "descent"), ("OS/2", "sTypoAscender", "sTypoDescender")):
        setattr(font[table], up, 1600); setattr(font[table], down, -560)
    font["hhea"].lineGap = font["OS/2"].sTypoLineGap = 0
    font["OS/2"].usWinAscent, font["OS/2"].usWinDescent = 1600, 560
    bold = style == "Bold"
    font["OS/2"].usWeightClass = 700 if bold else 400
    font["OS/2"].fsSelection = 0x20 if bold else 0x40
    font["OS/2"].fsType = 0
    font["OS/2"].panose.bProportion = 9         # says that it is monospaced
    font["head"].macStyle = 1 if bold else 0
    was = font["name"].getDebugName(0)
    font["name"].names = []
    for n, words in {
        0: was + " Changed for Mondas in 2026: heavier strokes, a new I and underscore, and more marks. Under the same licence.",
        1: "Mondas Anchor", 2: style, 3: "Mondas Anchor " + style + " 1", 4: "Mondas Anchor" + (" Bold" if bold else ""),
        5: "Version 1.0", 6: "MondasAnchor-" + style, 13: "Creative Commons Attribution-ShareAlike 3.0",
        14: "https://creativecommons.org/licenses/by-sa/3.0/"}.items():
        font["name"].setName(words, n, 3, 1, 0x409)
    font.save(os.path.join(HERE, "MondasAnchor-%s.ttf" % style))


if __name__ == "__main__":
    for style, (across, along) in WEIGHTS.items():
        make(style, across, along)
