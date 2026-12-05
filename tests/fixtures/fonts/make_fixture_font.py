#!/usr/bin/env python3
# make_fixture_font.py: writes the TrueType fixture fonts of task 2-20 (TTF reader and MSDF
# generator, tools/bake/ttf.c and msdf.c). Python standard library only; no font tools, no
# third-party glyph data: every glyph below is drawn here on a 5 x 9 grid.
#
#   python tests/fixtures/fonts/make_fixture_font.py
#
# writes (byte-identical on every run):
#   tests/fixtures/fonts/bmftest.ttf       cmap formats 4 (3/1) and 12 (3/10), long loca, kern
#                                          format 0, the last glyph's advance from the hmtx tail
#   tests/fixtures/fonts/bmftest_min.ttf   the same glyphs with only cmap format 4, short loca,
#                                          no kern table, every glyph in hmtx
#   games/_text/assets/font/bmftest.ttf    a copy of bmftest.ttf for the sample game
#
# Design ("rounded pixels"): units per em 1000, one grid cell = 100 units, cap height 700,
# x-height 500, descenders to -200, ascender 900 (accents), line gap 100. A glyph is a bitmap of
# filled cells; its outline is the boundary of the filled cells (diagonal neighbours stay apart),
# traced clockwise for ink and counter-clockwise for holes (y up), collinear steps merged. Every
# convex corner is rounded by a quadratic with its control point at the corner, 30 units back
# along each side (on, off, on); concave corners stay sharp. The bitmap is shifted so its first
# used column starts at x = 50; the advance is (used columns + 1) x 100.
#
# Special glyphs for the reader's other paths:
#   U+00B0 degree: two contours of off-curve points only (implied on-curve midpoints, a contour
#          that starts off-curve), outer clockwise, inner counter-clockwise.
#   U+00C4 U+00D6 U+00DC U+00E4 U+00F6 U+00FC U+00E9: composites (base + accent) with byte and
#          word offsets.  U+00B2: a composite of '2' with WE_HAVE_A_SCALE 0.5 and offset (25, 350).
#   glyph 0 (.notdef): a box with a hole, the replacement glyph.
# Kerning pairs (font units): AV -80, VA -80, AT -60, TA -60, To -60, LT -100, F. -100, P. -100,
# r. -50, Yo -60.
#
# The hand-computed contours in tests/test_ttf.c follow from these rules (e.g. '.' is the cell
# x 50..150, y 0..100 with four rounded corners).

import os
import struct

HERE = os.path.dirname(os.path.abspath(__file__))
ROOT = os.path.normpath(os.path.join(HERE, "..", "..", ".."))

UNITS_PER_EM = 1000
CELL = 100
ROUND = 30
ASCENDER, DESCENDER, LINE_GAP = 900, -200, 100

# Rows top to bottom: row 0 is y 600..700, row 6 is y 0..100, rows 7 and 8 (optional) are the
# descender, y -100..0 and -200..-100. '#' is ink.
BITMAPS = {
    '!': ["#", "#", "#", "#", "#", ".", "#"],
    '"': ["#.#", "#.#", "...", "...", "...", "...", "..."],
    '#': [".#.#.", ".#.#.", "#####", ".#.#.", "#####", ".#.#.", ".#.#."],
    '$': ["..#..", ".####", "#.#..", ".###.", "..#.#", "####.", "..#.."],
    '%': ["##...", "##..#", "...#.", "..#..", ".#...", "#..##", "...##"],
    '&': [".#...", "#.#..", "#.#..", ".#...", "#.#.#", "#..#.", ".##.#"],
    "'": ["#", "#", ".", ".", ".", ".", "."],
    '(': ["..#", ".#.", "#..", "#..", "#..", ".#.", "..#"],
    ')': ["#..", ".#.", "..#", "..#", "..#", ".#.", "#.."],
    '*': [".....", "#.#.#", ".###.", "#####", ".###.", "#.#.#", "....."],
    '+': [".....", "..#..", "..#..", "#####", "..#..", "..#..", "....."],
    ',': ["..", "..", "..", "..", "..", ".#", ".#", "#."],
    '-': ["....", "....", "....", "####", "....", "....", "...."],
    '.': [".", ".", ".", ".", ".", ".", "#"],
    '/': ["....#", "...#.", "...#.", "..#..", ".#...", ".#...", "#...."],
    '0': [".###.", "#...#", "#..##", "#.#.#", "##..#", "#...#", ".###."],
    '1': ["..#..", ".##..", "..#..", "..#..", "..#..", "..#..", ".###."],
    '2': [".###.", "#...#", "....#", "...#.", "..#..", ".#...", "#####"],
    '3': ["#####", "...#.", "..#..", "...#.", "....#", "#...#", ".###."],
    '4': ["...#.", "..##.", ".#.#.", "#..#.", "#####", "...#.", "...#."],
    '5': ["#####", "#....", "####.", "....#", "....#", "#...#", ".###."],
    '6': ["..##.", ".#...", "#....", "####.", "#...#", "#...#", ".###."],
    '7': ["#####", "....#", "...#.", "..#..", ".#...", ".#...", ".#..."],
    '8': [".###.", "#...#", "#...#", ".###.", "#...#", "#...#", ".###."],
    '9': [".###.", "#...#", "#...#", ".####", "....#", "...#.", ".##.."],
    ':': [".", ".", "#", ".", ".", "#", "."],
    ';': ["..", "..", ".#", "..", "..", ".#", ".#", "#."],
    '<': ["...#", "..#.", ".#..", "#...", ".#..", "..#.", "...#"],
    '=': [".....", ".....", "#####", ".....", "#####", ".....", "....."],
    '>': ["#...", ".#..", "..#.", "...#", "..#.", ".#..", "#..."],
    '?': [".###.", "#...#", "....#", "...#.", "..#..", ".....", "..#.."],
    '@': [".###.", "#...#", "#.###", "#.#.#", "#.###", "#....", ".####"],
    'A': [".###.", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"],
    'B': ["####.", "#...#", "#...#", "####.", "#...#", "#...#", "####."],
    'C': [".###.", "#...#", "#....", "#....", "#....", "#...#", ".###."],
    'D': ["####.", "#...#", "#...#", "#...#", "#...#", "#...#", "####."],
    'E': ["#####", "#....", "#....", "####.", "#....", "#....", "#####"],
    'F': ["#####", "#....", "#....", "####.", "#....", "#....", "#...."],
    'G': [".###.", "#...#", "#....", "#.###", "#...#", "#...#", ".####"],
    'H': ["#...#", "#...#", "#...#", "#####", "#...#", "#...#", "#...#"],
    'I': ["###", ".#.", ".#.", ".#.", ".#.", ".#.", "###"],
    'J': ["..###", "...#.", "...#.", "...#.", "...#.", "#..#.", ".##.."],
    'K': ["#...#", "#..#.", "#.#..", "##...", "#.#..", "#..#.", "#...#"],
    'L': ["#....", "#....", "#....", "#....", "#....", "#....", "#####"],
    'M': ["#...#", "##.##", "#.#.#", "#.#.#", "#...#", "#...#", "#...#"],
    'N': ["#...#", "#...#", "##..#", "#.#.#", "#..##", "#...#", "#...#"],
    'O': [".###.", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."],
    'P': ["####.", "#...#", "#...#", "####.", "#....", "#....", "#...."],
    'Q': [".###.", "#...#", "#...#", "#...#", "#.#.#", "#..#.", ".##.#"],
    'R': ["####.", "#...#", "#...#", "####.", "#.#..", "#..#.", "#...#"],
    'S': [".####", "#....", "#....", ".###.", "....#", "....#", "####."],
    'T': ["#####", "..#..", "..#..", "..#..", "..#..", "..#..", "..#.."],
    'U': ["#...#", "#...#", "#...#", "#...#", "#...#", "#...#", ".###."],
    'V': ["#...#", "#...#", "#...#", "#...#", "#...#", ".#.#.", "..#.."],
    'W': ["#...#", "#...#", "#...#", "#.#.#", "#.#.#", "#.#.#", ".#.#."],
    'X': ["#...#", "#...#", ".#.#.", "..#..", ".#.#.", "#...#", "#...#"],
    'Y': ["#...#", "#...#", ".#.#.", "..#..", "..#..", "..#..", "..#.."],
    'Z': ["#####", "....#", "...#.", "..#..", ".#...", "#....", "#####"],
    '[': ["###", "#..", "#..", "#..", "#..", "#..", "###"],
    '\\': ["#....", ".#...", ".#...", "..#..", "...#.", "...#.", "....#"],
    ']': ["###", "..#", "..#", "..#", "..#", "..#", "###"],
    '^': ["..#..", ".#.#.", "#...#", ".....", ".....", ".....", "....."],
    '_': [".....", ".....", ".....", ".....", ".....", ".....", ".....", "#####"],
    '`': ["#.", ".#", "..", "..", "..", "..", ".."],
    'a': [".....", ".....", ".###.", "....#", ".####", "#...#", ".####"],
    'b': ["#....", "#....", "####.", "#...#", "#...#", "#...#", "####."],
    'c': [".....", ".....", ".###.", "#....", "#....", "#...#", ".###."],
    'd': ["....#", "....#", ".####", "#...#", "#...#", "#...#", ".####"],
    'e': [".....", ".....", ".###.", "#...#", "#####", "#....", ".###."],
    'f': ["..##", ".#..", "####", ".#..", ".#..", ".#..", ".#.."],
    'g': [".....", ".....", ".####", "#...#", "#...#", "#...#", ".####", "....#", ".###."],
    'h': ["#....", "#....", "####.", "#...#", "#...#", "#...#", "#...#"],
    'i': ["#", ".", "#", "#", "#", "#", "#"],
    'j': ["..#", "...", "..#", "..#", "..#", "..#", "..#", "#.#", ".#."],
    'k': ["#...", "#...", "#..#", "#.#.", "##..", "#.#.", "#..#"],
    'l': ["#", "#", "#", "#", "#", "#", "#"],
    'm': [".....", ".....", "##.#.", "#.#.#", "#.#.#", "#.#.#", "#.#.#"],
    'n': [".....", ".....", "####.", "#...#", "#...#", "#...#", "#...#"],
    'o': [".....", ".....", ".###.", "#...#", "#...#", "#...#", ".###."],
    'p': [".....", ".....", "####.", "#...#", "#...#", "#...#", "####.", "#....", "#...."],
    'q': [".....", ".....", ".####", "#...#", "#...#", "#...#", ".####", "....#", "....#"],
    'r': [".....", ".....", "#.##.", "##..#", "#....", "#....", "#...."],
    's': [".....", ".....", ".####", "#....", ".###.", "....#", "####."],
    't': [".#..", ".#..", "####", ".#..", ".#..", ".#..", "..##"],
    'u': [".....", ".....", "#...#", "#...#", "#...#", "#...#", ".####"],
    'v': [".....", ".....", "#...#", "#...#", "#...#", ".#.#.", "..#.."],
    'w': [".....", ".....", "#...#", "#...#", "#.#.#", "#.#.#", ".#.#."],
    'x': [".....", ".....", "#...#", ".#.#.", "..#..", ".#.#.", "#...#"],
    'y': [".....", ".....", "#...#", "#...#", "#...#", "#...#", ".####", "....#", ".###."],
    'z': [".....", ".....", "#####", "...#.", "..#..", ".#...", "#####"],
    '{': ["..#", ".#.", ".#.", "#..", ".#.", ".#.", "..#"],
    '|': ["#", "#", "#", "#", "#", "#", "#", "#"],
    '}': ["#..", ".#.", ".#.", "..#", ".#.", ".#.", "#.."],
    '~': [".....", ".....", ".#...", "#.#.#", "...#.", ".....", "....."],
    0xA8: ["#.#", "...", "...", "...", "...", "...", "..."],   # dieresis, y 600..700
    0xB4: [".#", "#.", "..", "..", "..", "..", ".."],         # acute, y 500..700
}
NOTDEF = ["#####", "#...#", "#...#", "#...#", "#...#", "#...#", "#####"]


def trace(bitmap):
    """Contours of a bitmap: lists of (x, y, convex) vertices in grid units, ink on the right."""
    cells = set()
    for row, line in enumerate(bitmap):
        for col, ch in enumerate(line):
            if ch == '#':
                cells.add((col, 6 - row))   # cell spans x col..col+1, y (6 - row)..(7 - row)
    edges = set()
    for (x, y) in cells:
        for e in (((x, y + 1), (x + 1, y + 1)), ((x + 1, y + 1), (x + 1, y)), ((x + 1, y), (x, y)), ((x, y), (x, y + 1))):
            if (e[1], e[0]) in edges:
                edges.remove((e[1], e[0]))
            else:
                edges.add(e)
    out_of = {}
    for a, b in edges:
        out_of.setdefault(a, []).append(b)
    contours = []
    while edges:
        start = min(edges, key=lambda e: (-e[0][1], e[0][0], -e[1][1], e[1][0]))
        loop = [start[0]]
        a, b = start
        edges.remove(start)
        out_of[a].remove(b)
        while b != start[0]:
            d = (b[0] - a[0], b[1] - a[1])
            choices = out_of[b]
            if len(choices) > 1:   # diagonal neighbours: turn right, so they stay apart
                right = (d[1], -d[0])
                nxt = [c for c in choices if (c[0] - b[0], c[1] - b[1]) == right][0]
            else:
                nxt = choices[0]
            loop.append(b)
            edges.remove((b, nxt))
            choices.remove(nxt)
            a, b = b, nxt
        # merge collinear steps
        n = len(loop)
        corners = []
        for i in range(n):
            p, v, q = loop[i - 1], loop[i], loop[(i + 1) % n]
            din = (v[0] - p[0], v[1] - p[1])
            dout = (q[0] - v[0], q[1] - v[1])
            cross = din[0] * dout[1] - din[1] * dout[0]
            if cross != 0:
                corners.append((v[0], v[1], cross < 0))
        top = max(range(len(corners)), key=lambda i: (corners[i][1], -corners[i][0]))
        contours.append(corners[top:] + corners[:top])
    return contours


def outline(bitmap):
    """TrueType contours [(x, y, on_curve), ...] in font units and the advance."""
    cols = [c for line in bitmap for c, ch in enumerate(line) if ch == '#']
    first, last = min(cols), max(cols)
    shift = 50 - first * CELL
    contours = []
    for corners in trace(bitmap):
        pts = []
        n = len(corners)
        for i in range(n):
            px, py, _ = corners[i - 1]
            vx, vy, convex = corners[i]
            qx, qy, _ = corners[(i + 1) % n]
            X, Y = vx * CELL + shift, vy * CELL
            if not convex:
                pts.append((X, Y, True))
                continue
            def unit(a, b):
                return (0 if a == 0 else (1 if a > 0 else -1), 0 if b == 0 else (1 if b > 0 else -1))
            din = unit(vx - px, vy - py)
            dout = unit(qx - vx, qy - vy)
            pts.append((X - ROUND * din[0], Y - ROUND * din[1], True))
            pts.append((X, Y, False))
            pts.append((X + ROUND * dout[0], Y + ROUND * dout[1], True))
        contours.append(pts)
    return contours, (last - first + 1) * CELL + CELL


def degree_outline():
    outer = [(50, 700, False), (350, 700, False), (350, 400, False), (50, 400, False)]
    inner = [(125, 625, False), (125, 475, False), (275, 475, False), (275, 625, False)]
    return [outer, inner], 400


# ---------------------------------------------------------------- glyph table
class Glyph:
    def __init__(self, contours=None, advance=0, components=None):
        self.contours = contours or []
        self.advance = advance
        self.components = components or []   # (glyph index, dx, dy, scale or None)


glyphs = []
cmap = {}
notdef, adv = outline(NOTDEF)
glyphs.append(Glyph(notdef, adv))
for cp in range(32, 127):
    ch = chr(cp)
    if ch == ' ':
        glyphs.append(Glyph([], 400))
    else:
        c, a = outline(BITMAPS[ch])
        glyphs.append(Glyph(c, a))
    cmap[cp] = len(glyphs) - 1
for cp in (0xA8, 0xB4):
    c, a = outline(BITMAPS[cp])
    glyphs.append(Glyph(c, a))
    cmap[cp] = len(glyphs) - 1


def bounds_of(index, scale=1.0, dx=0, dy=0):
    g = glyphs[index]
    xs, ys = [], []
    for contour in g.contours:
        for x, y, _ in contour:
            xs.append(x * scale + dx)
            ys.append(y * scale + dy)
    for (ci, cdx, cdy, cs) in g.components:
        b = bounds_of(ci, scale * (cs or 1.0), dx + cdx * scale, dy + cdy * scale)
        if b:
            xs += [b[0], b[2]]
            ys += [b[1], b[3]]
    return (min(xs), min(ys), max(xs), max(ys)) if xs else None


def center_x(index):
    b = bounds_of(index)
    return (b[0] + b[2]) / 2


def composite(cp, base_ch, accent_cp, dy):
    base, accent = cmap[ord(base_ch)], cmap[accent_cp]
    dx = int(round(center_x(base) - center_x(accent)))
    glyphs.append(Glyph([], glyphs[base].advance, [(base, 0, 0, None), (accent, dx, dy, None)]))
    cmap[cp] = len(glyphs) - 1


composite(0xC4, 'A', 0xA8, 200)
composite(0xD6, 'O', 0xA8, 200)
composite(0xDC, 'U', 0xA8, 200)
composite(0xE4, 'a', 0xA8, 0)
composite(0xF6, 'o', 0xA8, 0)
composite(0xFC, 'u', 0xA8, 0)
composite(0xE9, 'e', 0xB4, 100)
c, a = degree_outline()
glyphs.append(Glyph(c, a))
cmap[0xB0] = len(glyphs) - 1
glyphs.append(Glyph([], 400, [(cmap[ord('2')], 25, 350, 0.5)]))
cmap[0xB2] = len(glyphs) - 1
assert glyphs[-1].advance == glyphs[-2].advance   # the hmtx tail rule in bmftest.ttf

KERNING = [('A', 'V', -80), ('V', 'A', -80), ('A', 'T', -60), ('T', 'A', -60), ('T', 'o', -60), ('L', 'T', -100),
           ('F', '.', -100), ('P', '.', -100), ('r', '.', -50), ('Y', 'o', -60)]


# ---------------------------------------------------------------- tables
def simple_glyph(g):
    pts = [p for contour in g.contours for p in contour]
    b = bounds_of(glyphs.index(g)) if pts else None
    ends, n = [], 0
    for contour in g.contours:
        n += len(contour)
        ends.append(n - 1)
    flags, xs, ys = [], b"", b""
    px = py = 0
    for x, y, on in pts:
        dx, dy = x - px, y - py
        px, py = x, y
        f = 1 if on else 0
        if dx == 0:
            f |= 0x10
        elif -255 <= dx <= 255:
            f |= 0x02 | (0x10 if dx > 0 else 0)
            xs += struct.pack(">B", abs(dx))
        else:
            xs += struct.pack(">h", dx)
        if dy == 0:
            f |= 0x20
        elif -255 <= dy <= 255:
            f |= 0x04 | (0x20 if dy > 0 else 0)
            ys += struct.pack(">B", abs(dy))
        else:
            ys += struct.pack(">h", dy)
        flags.append(f)
    fb = b""   # run-length: REPEAT (0x08) with a count byte
    i = 0
    while i < len(flags):
        run = 1
        while i + run < len(flags) and flags[i + run] == flags[i] and run < 256:
            run += 1
        if run > 2:
            fb += struct.pack(">BB", flags[i] | 0x08, run - 1)
            i += run
        else:
            fb += struct.pack(">B", flags[i])
            i += 1
    head = struct.pack(">hhhhh", len(g.contours), int(b[0]), int(b[1]), int(b[2]), int(b[3]))
    return head + b"".join(struct.pack(">H", e) for e in ends) + struct.pack(">H", 0) + fb + xs + ys


def composite_glyph(index, g):
    b = bounds_of(index)
    out = struct.pack(">hhhhh", -1, int(b[0]), int(b[1]), int(b[2]), int(b[3]))
    for k, (ci, dx, dy, scale) in enumerate(g.components):
        flags = 0x0002 | (0x0020 if k + 1 < len(g.components) else 0) | (0x0200 if k == 0 else 0)
        words = not (-128 <= dx <= 127 and -128 <= dy <= 127)
        if words:
            flags |= 0x0001
        if scale is not None:
            flags |= 0x0008
        out += struct.pack(">HH", flags, ci)
        out += struct.pack(">hh", dx, dy) if words else struct.pack(">bb", dx, dy)
        if scale is not None:
            out += struct.pack(">h", int(round(scale * 16384)))
    return out


def pad4(b):
    return b + b"\0" * (-len(b) % 4)


def build_font(full):
    glyf, loca = b"", [0]
    for i, g in enumerate(glyphs):
        data = composite_glyph(i, g) if g.components else (simple_glyph(g) if g.contours else b"")
        glyf += pad4(data)   # 4-byte aligned glyphs (short loca stores offset / 2)
        loca.append(len(glyf))
    if full:
        loca_bytes = b"".join(struct.pack(">I", o) for o in loca)
    else:
        loca_bytes = b"".join(struct.pack(">H", o // 2) for o in loca)

    all_b = [bounds_of(i) for i in range(len(glyphs))]
    real = [b for b in all_b if b]
    xmin, ymin = min(b[0] for b in real), min(b[1] for b in real)
    xmax, ymax = max(b[2] for b in real), max(b[3] for b in real)

    head = struct.pack(">IIIIHHqqhhhhHHhhh", 0x00010000, 0x00010000, 0, 0x5F0F3CF5, 0x000B, UNITS_PER_EM, 0, 0,
                       int(xmin), int(ymin), int(xmax), int(ymax), 0, 8, 2, 1 if full else 0, 0)
    hmetrics = len(glyphs) - 1 if full else len(glyphs)
    hhea = struct.pack(">IhhhHhhhhhhhhhhhH", 0x00010000, ASCENDER, DESCENDER, LINE_GAP, max(g.advance for g in glyphs),
                       0, 0, 0, 1, 0, 0, 0, 0, 0, 0, 0, hmetrics)
    hmtx = b""
    for i, g in enumerate(glyphs):
        lsb = int(all_b[i][0]) if all_b[i] else 0
        hmtx += struct.pack(">Hh", g.advance, lsb) if i < hmetrics else struct.pack(">h", lsb)
    max_points = max(sum(len(c) for c in g.contours) for g in glyphs)
    max_contours = max(len(g.contours) for g in glyphs)
    maxp = struct.pack(">IHHHHHHHHHHHHHH", 0x00010000, len(glyphs), max_points, max_contours, 40, 4, 2,
                       0, 0, 0, 0, 0, 0, 2, 1)

    # cmap format 4: ASCII by idDelta, Latin-1 A8..FC by idRangeOffset (0 = missing), the end segment.
    lat = list(range(0xA8, 0xFD))
    segs = [(32, 126, (1 - 32) & 0xFFFF, None), (0xA8, 0xFC, 0, [cmap.get(c, 0) for c in lat]), (0xFFFF, 0xFFFF, 1, None)]
    seg_count = len(segs)
    ends = b"".join(struct.pack(">H", s[1]) for s in segs)
    starts = b"".join(struct.pack(">H", s[0]) for s in segs)
    deltas = b"".join(struct.pack(">H", s[2]) for s in segs)
    offsets, array, used = b"", b"", 0
    for i, s in enumerate(segs):
        if s[3] is None:
            offsets += struct.pack(">H", 0)
        else:
            offsets += struct.pack(">H", 2 * (seg_count - i) + 2 * used)
            array += b"".join(struct.pack(">H", gid) for gid in s[3])
            used += len(s[3])
    search = 1
    selector = 0
    while search * 2 <= seg_count:
        search *= 2
        selector += 1
    body = struct.pack(">HHHH", seg_count * 2, search * 2, selector, seg_count * 2 - search * 2) + ends + struct.pack(">H", 0) + starts + deltas + offsets + array
    fmt4 = struct.pack(">HHH", 4, 6 + len(body), 0) + body
    groups = []
    for cp in sorted(cmap):
        gid = cmap[cp]
        if groups and groups[-1][1] == cp - 1 and groups[-1][2] + (cp - groups[-1][0]) == gid:
            groups[-1][1] = cp
        else:
            groups.append([cp, cp, gid])
    fmt12 = struct.pack(">HHIII", 12, 0, 16 + 12 * len(groups), 0, len(groups)) + b"".join(struct.pack(">III", *g) for g in groups)
    if full:
        cmap_table = struct.pack(">HH", 0, 2) + struct.pack(">HHI", 3, 1, 20) + struct.pack(">HHI", 3, 10, 20 + len(fmt4)) + fmt4 + fmt12
    else:
        cmap_table = struct.pack(">HH", 0, 1) + struct.pack(">HHI", 3, 1, 12) + fmt4

    tables = {"cmap": cmap_table, "glyf": glyf, "head": head, "hhea": hhea, "hmtx": hmtx, "loca": loca_bytes, "maxp": maxp}
    if full:
        pairs = sorted((cmap[ord(a)] << 16 | cmap[ord(b)], v) for a, b, v in KERNING)
        n = len(pairs)
        sr, es = 1, 0
        while sr * 2 <= n:
            sr *= 2
            es += 1
        sub = struct.pack(">HHHHHH", 0, 14 + 6 * n, 0x0001, n, sr * 6, es) + struct.pack(">H", n * 6 - sr * 6) + \
            b"".join(struct.pack(">HHh", k >> 16, k & 0xFFFF, v) for k, v in pairs)
        tables["kern"] = struct.pack(">HH", 0, 1) + sub

    def checksum(data):
        data = pad4(data)
        return sum(struct.unpack(">%dI" % (len(data) // 4), data)) & 0xFFFFFFFF

    tags = sorted(tables)
    n = len(tags)
    sr, es = 1, 0
    while sr * 2 <= n:
        sr *= 2
        es += 1
    directory = struct.pack(">IHHHH", 0x00010000, n, sr * 16, es, n * 16 - sr * 16)
    offset = 12 + 16 * n
    records, blobs = b"", b""
    head_at = 0
    for tag in tags:
        data = tables[tag]
        if tag == "head":
            head_at = offset
        records += struct.pack(">4sIII", tag.encode(), checksum(data), offset, len(data))
        blobs += pad4(data)
        offset += len(pad4(data))
    font = bytearray(directory + records + blobs)
    adjust = (0xB1B0AFBA - checksum(bytes(font))) & 0xFFFFFFFF
    font[head_at + 8:head_at + 12] = struct.pack(">I", adjust)
    return bytes(font)


def write(path, data):
    os.makedirs(os.path.dirname(path), exist_ok=True)
    with open(path, "wb") as f:
        f.write(data)
    print("%s: %d bytes" % (os.path.relpath(path, ROOT).replace("\\", "/"), len(data)))


full = build_font(True)
write(os.path.join(HERE, "bmftest.ttf"), full)
write(os.path.join(HERE, "bmftest_min.ttf"), build_font(False))
write(os.path.join(ROOT, "games", "_text", "assets", "font", "bmftest.ttf"), full)
print("%d glyphs, %d code points, %d kerning pairs" % (len(glyphs), len(cmap), len(KERNING)))
