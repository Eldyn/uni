"""Add Latin-1 accented letters, ß, ¡ and ¿ to the pixel woff2 subsets.

Usage: fonts_add_latin1.py <source_dir> <output_dir>

Each face gets accents drawn on its own pixel grid and merged into the base
outline of the letter. Faces with 1px strokes get 1px accents; faces with 2px
strokes get 2px accents. Source files must be the original subsets.
"""

import sys
from dataclasses import dataclass
from pathlib import Path

from fontTools.pens.boundsPen import BoundsPen
from fontTools.pens.transformPen import TransformPen
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib import TTFont

THIN_ACCENTS = {
    "acute": [".#", "#."],
    "grave": ["#.", ".#"],
    "dieresis": ["#.#"],
    "tilde": [".#..#", "#.##."],
}
BOLD_ACCENTS = {
    "acute": [".##", "##."],
    "grave": ["##.", ".##"],
    "dieresis": ["##.##", "##.##"],
    "tilde": [".##.##", "##.##."],
}

THIN_SHARP_S = [
    ".##.",
    "#..#",
    "#..#",
    "#.#.",
    "#..#",
    "#..#",
    "#.#.",
]
BOLD_SHARP_S_7 = [
    ".####..",
    "##..##.",
    "##.##..",
    "##..##.",
    "##...##",
    "##.###.",
    "##.....",
]
BOLD_SHARP_S_8 = BOLD_SHARP_S_7[:2] + ["##..##."] + BOLD_SHARP_S_7[2:]
BOLD_SHARP_S_9 = BOLD_SHARP_S_7[:2] + ["##..##."] + BOLD_SHARP_S_7[2:4] + [
    "##..##."
] + BOLD_SHARP_S_7[4:]

ACCENTED_CODEPOINTS = {
    "acute": {"a": 0xE1, "e": 0xE9, "i": 0xED, "o": 0xF3, "u": 0xFA,
              "A": 0xC1, "E": 0xC9, "I": 0xCD, "O": 0xD3, "U": 0xDA},
    "grave": {"a": 0xE0, "e": 0xE8, "i": 0xEC, "o": 0xF2, "u": 0xF9,
              "A": 0xC0, "E": 0xC8, "I": 0xCC, "O": 0xD2, "U": 0xD9},
    "dieresis": {"a": 0xE4, "o": 0xF6, "u": 0xFC, "A": 0xC4, "O": 0xD6, "U": 0xDC},
    "tilde": {"n": 0xF1, "N": 0xD1},
}


@dataclass(frozen=True)
class FaceStyle:
    file_name: str
    cell: int
    accents: dict
    sharp_s: list


FACES = [
    FaceStyle("pixel.woff2", 2, BOLD_ACCENTS, BOLD_SHARP_S_9),
    FaceStyle("habbo.woff2", 64, THIN_ACCENTS, THIN_SHARP_S),
    FaceStyle("pypx.woff2", 128, THIN_ACCENTS, THIN_SHARP_S),
    FaceStyle("pypx-bold.woff2", 128, BOLD_ACCENTS, BOLD_SHARP_S_7),
    FaceStyle("pypx-thick.woff2", 128, BOLD_ACCENTS, BOLD_SHARP_S_8),
]


def trace_contours(rows, origin_x, bottom_y, cell):
    """Union of the set cells as closed contours in font units."""
    edges = set()

    def add(start, end):
        if (end, start) in edges:
            edges.remove((end, start))
        else:
            edges.add((start, end))

    for row_index, row in enumerate(rows):
        top = bottom_y + (len(rows) - row_index) * cell
        bottom = top - cell
        for column_index, mark in enumerate(row):
            if mark != "#":
                continue
            left = origin_x + column_index * cell
            right = left + cell
            add((left, top), (right, top))
            add((right, top), (right, bottom))
            add((right, bottom), (left, bottom))
            add((left, bottom), (left, top))

    outgoing = {}
    for start, end in edges:
        outgoing.setdefault(start, []).append(end)
    contours = []
    while outgoing:
        start = next(iter(outgoing))
        contour = [start]
        current = start
        while True:
            targets = outgoing[current]
            following = targets.pop()
            if not targets:
                del outgoing[current]
            if following == start:
                break
            contour.append(following)
            current = following
        contours.append(drop_collinear(contour))
    return contours


def drop_collinear(contour):
    kept = []
    for index, point in enumerate(contour):
        before = contour[index - 1]
        after = contour[(index + 1) % len(contour)]
        cross = (point[0] - before[0]) * (after[1] - point[1]) - (
            point[1] - before[1]
        ) * (after[0] - point[0])
        if cross != 0:
            kept.append(point)
    return kept


def signed_area(contour):
    return sum(
        x1 * y2 - x2 * y1
        for (x1, y1), (x2, y2) in zip(contour, contour[1:] + contour[:1])
    ) / 2


def glyph_contours(glyf, name):
    glyph = glyf[name]
    coordinates, end_points, flags = glyph.getCoordinates(glyf)
    assert all(flag & 1 for flag in flags), f"{name} has off-curve points"
    contours, start = [], 0
    for end in end_points:
        contours.append([tuple(point) for point in coordinates[start : end + 1]])
        start = end + 1
    return contours


def contour_bottom(contour):
    return min(y for _, y in contour)


def orient(contours, outer_is_clockwise):
    return [
        c if (signed_area(c) < 0) == outer_is_clockwise else c[::-1] for c in contours
    ]


def shifted(contours, dx):
    return [[(x + dx, y) for x, y in contour] for contour in contours]


def ink_bounds(glyph_set, name):
    pen = BoundsPen(glyph_set)
    glyph_set[name].draw(pen)
    return pen.bounds


def patch_face(face, source_path, output_path):
    font = TTFont(source_path)
    glyph_set = font.getGlyphSet()
    cmap = font.getBestCmap()
    glyf = font["glyf"]
    hmtx = font["hmtx"]
    cell = face.cell

    x_height = ink_bounds(glyph_set, cmap[ord("x")])[3]
    cap_height = ink_bounds(glyph_set, cmap[ord("H")])[3]
    assert len(face.sharp_s) * cell == cap_height, (face.file_name, cap_height)
    letter_o = cmap[ord("o")]
    right_spacing = hmtx[letter_o][0] - ink_bounds(glyph_set, letter_o)[2]

    reference = max(glyph_contours(glyf, cmap[ord("H")]), key=lambda c: abs(signed_area(c)))
    outer_is_clockwise = signed_area(reference) < 0

    new_glyphs = {}
    new_cmap = {}

    def register(name, base_contours, added_contours, advance, codepoint):
        pen = TTGlyphPen(glyph_set)
        for contour in base_contours + orient(added_contours, outer_is_clockwise):
            pen.moveTo(contour[0])
            for point in contour[1:]:
                pen.lineTo(point)
            pen.closePath()
        new_glyphs[name] = (pen.glyph(), advance)
        new_cmap[codepoint] = name

    for accent, letters in ACCENTED_CODEPOINTS.items():
        rows = face.accents[accent]
        accent_width = len(rows[0]) * cell
        anchor_column = rows[-1].index("#")
        for letter, codepoint in letters.items():
            base_name = cmap[ord(letter)]
            contours = glyph_contours(glyf, base_name)
            if letter == "i" and len(contours) > 1:
                dot = max(contours, key=contour_bottom)
                contours = [c for c in contours if c is not dot]
            xs = [x for c in contours for x, _ in c]
            ink_left, ink_right = min(xs), max(xs)
            advance = hmtx[base_name][0]
            side_after = advance - ink_right
            base_top = cap_height if letter.isupper() else x_height
            if letter == "i":
                origin_x = ink_left - anchor_column * cell
            else:
                center = (ink_left + ink_right) / 2
                origin_x = round((center - accent_width / 2) / cell) * cell
            if origin_x < 0:
                contours = shifted(contours, -origin_x)
                advance -= origin_x
                origin_x = 0
            advance = max(advance, origin_x + accent_width + side_after)
            accent_contours = trace_contours(rows, origin_x, base_top + cell, cell)
            register(f"{base_name}{accent}", contours, accent_contours, advance, codepoint)

    sharp = trace_contours(face.sharp_s, 0, 0, cell)
    sharp_width = len(face.sharp_s[0]) * cell
    register("germandbls", [], sharp, sharp_width + right_spacing, 0xDF)

    for source_char, name, codepoint in (("!", "exclamdown", 0xA1), ("?", "questiondown", 0xBF)):
        source_name = cmap[ord(source_char)]
        left, bottom, right, top = ink_bounds(glyph_set, source_name)
        flipped = [
            [(left + right - x, bottom + top - y) for x, y in contour]
            for contour in glyph_contours(glyf, source_name)
        ]
        register(name, flipped, [], hmtx[source_name][0], codepoint)

    glyph_order = list(font.getGlyphOrder())
    for name in new_glyphs:
        if name not in glyph_order:
            glyph_order.append(name)
    font.setGlyphOrder(glyph_order)
    glyf.glyphOrder = glyph_order
    for name, (glyph, advance) in new_glyphs.items():
        glyf.glyphs[name] = glyph
        glyph.recalcBounds(glyf)
        hmtx[name] = (advance, glyph.xMin)

    for table in font["cmap"].tables:
        if table.isUnicode():
            table.cmap.update(new_cmap)

    font["maxp"].numGlyphs = len(glyph_order)
    if getattr(font["post"], "formatType", 3.0) == 2.0:
        font["post"].extraNames = []
        font["post"].mapping = {}
    font.flavor = "woff2"
    font.save(output_path)
    print(f"{face.file_name}: {len(new_glyphs)} glyphs added -> {output_path}")


def main(source_dir, output_dir):
    Path(output_dir).mkdir(parents=True, exist_ok=True)
    for face in FACES:
        patch_face(face, Path(source_dir) / face.file_name, Path(output_dir) / face.file_name)


if __name__ == "__main__":
    main(sys.argv[1], sys.argv[2])
