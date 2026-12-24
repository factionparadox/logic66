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


def ligatures():
    """Marks that are typed as two or three characters and mean one thing, each drawn over as
    many cells. apps/krail.l66 has the same list, and puts them in place of what was typed.

    They are made of what Anchor's own marks are made of: bars as thick as its strokes, and
    the head that its arrows have here."""
    H = STEM / 2
    bar = lambda x0, x1, y=700: box(x0, y - H, x1, y + H)
    head = lambda tip, way=1: line(STEM, (tip - way * 330, 1010), (tip - way * 20, 700), (tip - way * 330, 390))
    two = lambda x0, x1: joined(bar(x0, x1, 880), bar(x0, x1, 520))
    three = lambda x0, x1: joined(bar(x0, x1, 1000), bar(x0, x1, 700), bar(x0, x1, 400))
    slash = lambda x: line(STEM, (x - 230, 230), (x + 230, 1170))
    # The bars of a double arrow stop inside its head.
    def double(x0, x1, left, right):
        whole = two(x0 + (190 if left else 0), x1 - (190 if right else 0))
        for on, tip, way in ((left, x0, -1), (right, x1, 1)):
            if on:
                whole = joined(whole, line(STEM, (tip - way * 420, 1180), (tip - way * 20, 700), (tip - way * 420, 220)))
        return whole
    dot = lambda x, y: box(x - 85, y - 85, x + 85, y + 85)
    pair = {
        "->": joined(bar(100, 1650), head(1720)), "<-": joined(bar(150, 1700), head(80, -1)),
        "=>": double(100, 1720, False, True),
        "==": two(120, 1680), "!=": joined(two(120, 1680), slash(900)),
        "<=": joined(line(STEM, (1500, 1240), (330, 830), (1500, 420)), bar(330, 1500, 160)),
        ">=": joined(line(STEM, (300, 1240), (1470, 830), (300, 420)), bar(300, 1470, 160)),
        ":=": joined(dot(350, 880), dot(350, 520), two(640, 1680)),
        "::": joined(dot(620, 880), dot(620, 520), dot(1180, 880), dot(1180, 520)),
        "|>": op(shape((330, 130), (330, 1270), (1520, 700)), shape((480, 370), (480, 1030), (1170, 700)), PathOp.DIFFERENCE),
        "<|": op(shape((1470, 130), (1470, 1270), (280, 700)), shape((1320, 370), (1320, 1030), (630, 700)), PathOp.DIFFERENCE),
        "||": joined(box(595, -100, 745, 1500), box(1055, -100, 1205, 1500)),
    }
    triple = {
        "-->": joined(bar(100, 2550), head(2620)), "<--": joined(bar(150, 2600), head(80, -1)),
        "<->": joined(bar(150, 2550), head(80, -1), head(2620)),
        "==>": double(100, 2620, False, True), "<==": double(80, 2600, True, False), "<=>": double(80, 2620, True, True),
        "===": three(120, 2580), "!==": joined(three(120, 2580), slash(1350)),
        "...": joined(dot(500, 85), dot(1350, 85), dot(2200, 85)),
        "::=": joined(dot(450, 880), dot(450, 520), dot(1000, 880), dot(1000, 520), two(1400, 2580)),
    }
    return pair, triple


# The chip is laid out as a terminal would show it: 32 letters across, and 12 lines.
CELL, LINE = 56, 134


def chip():
    """The mark of Mondas without its digits, around the point 0, 0. It is LOGIC 66 in 1s
    and 0s, which are written over this, since they are of two colours, and may change."""
    x, y, T = 14 * CELL, 5 * LINE, CELL + 4     # half the body, and how thick its edge is
    parts = [op(box(-x, -y, x, y), box(T - x, T - y, x - T, y - T), PathOp.DIFFERENCE)]
    for i in range(-2, 3):                      # five legs above and below
        for s in (-1, 1):
            parts.append(box(i * 5 * CELL - CELL, min(s * y, s * (y + LINE / 2)), i * 5 * CELL + CELL, max(s * y, s * (y + LINE / 2))))
    for j in (-3, -1, 1, 3):                    # and four at each side
        for s in (-1, 1):
            parts.append(box(min(s * x, s * (x + 2 * CELL)), j * LINE - LINE / 4, max(s * x, s * (x + 2 * CELL)), j * LINE + LINE / 4))
    return joined(*parts)


def small_chip():
    """The plain one, for icons, 1840 across. 64 digits would be lost there, so it only
    says 0110 and 0110: 6 and 6."""
    n = 80                                      # 23 squares each way
    at = lambda x, y, w, h: box((x - 11.5) * n, (11.5 - y - h) * n, (x + w - 11.5) * n, (11.5 - y) * n)
    body = joined(at(2, 2, 19, 19), *[at(5 + 4 * k, 0, 2, 23) for k in range(4)], *[at(0, 5 + 4 * k, 23, 2) for k in range(4)])
    digit = {"0": ("###", "#.#", "#.#", "#.#", "###"), "1": (".#.", "##.", ".#.", ".#.", "###")}
    holes = [at(4 + 4 * i + x, 6 + 6 * line + y, 1, 1) for line in range(2) for i, d in enumerate("0110")
             for y, row in enumerate(digit[d]) for x, dot in enumerate(row) if dot == "#"]
    return simplify(op(body, joined(*holes), PathOp.DIFFERENCE))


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

    # Two and three cells wide, from these numbers on, in the order they are in.
    for first, some in zip((0xF8D0, 0xF8E8), ligatures()):
        for i, p in enumerate(some.values()):
            names[first + i] = "uni%04X" % (first + i)
            paths[names[first + i]] = p
    font.setGlyphOrder(font.getGlyphOrder() + [n for n in paths if n not in font.getGlyphOrder()])

    # These have thinner lines, so they get less of the beam's width.
    ready = {}
    for ch, p in controls().items():
        ready["uni%04X" % ord(ch)] = heavier(p, across * 0.6, along)
        names[ord(ch)] = "uni%04X" % ord(ch)
    # The mark of Mondas: the chip that digits go on, and the plain one. The lettering
    # has softened neither. The middle of each is at 900, 700.
    for code, p in ((0xE666, chip()), (0xE667, small_chip())):
        ready["uni%04X" % code] = turned(p, 1, 0, 0, 1, 900, 700)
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
