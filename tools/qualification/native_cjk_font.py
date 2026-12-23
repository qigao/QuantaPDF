"""Rebuild the original grid glyphs for the native horizontal CMap tests.

Uses the same optional fontTools dependency as native_ttf_reference.py.
The native tests use this TTF without running the generator or installing CJK fonts.
"""
from pathlib import Path

from fontTools.fontBuilder import FontBuilder
from fontTools.pens.ttGlyphPen import TTGlyphPen


OUTPUT = Path(__file__).resolve().parents[2] / "tests/fixtures/fonts/QuantaGrid.ttf"

# Rectangles on a 16-unit square, in font coordinates. Glyph order deliberately
# differs from both the source codes and the CIDs in the test PDF.
GLYPHS = {
    ".notdef": [(2, 2, 14, 14)],
    "uni56FD": [(1, 1, 3, 15), (13, 1, 15, 15), (3, 13, 13, 15), (3, 1, 13, 3),
                (4, 11, 12, 12), (5, 8, 11, 9), (4, 4, 12, 5), (7, 5, 9, 11),
                (10, 6, 11, 7)],
    "space": [],
    "uni4E2D": [(1, 4, 3, 12), (13, 4, 15, 12), (3, 10, 13, 12),
                (3, 4, 13, 6), (7, 1, 9, 15)],
    "H": [(1, 2, 2, 14), (6, 2, 7, 14), (2, 7, 6, 9)],
    "uni4E00": [(1, 7, 15, 9)],
    "uni4E01": [(1, 12, 15, 14), (8, 2, 10, 12), (5, 2, 8, 4)],
}


def build(editable=False):
    font = FontBuilder(1024, isTTF=True)
    font.setupGlyphOrder(list(GLYPHS))
    font.setupCharacterMap({0x48: "H", 0x20: "space", 0x4E2D: "uni4E2D",
                            0x56FD: "uni56FD", 0x4E00: "uni4E00", 0x4E01: "uni4E01"})
    shapes, metrics = {}, {}
    for name, strokes in GLYPHS.items():
        pen = TTGlyphPen(None)
        for x0, y0, x1, y1 in strokes:
            pen.moveTo((64 * x0, 64 * y0))
            pen.lineTo((64 * x0, 64 * y1))
            pen.lineTo((64 * x1, 64 * y1))
            pen.lineTo((64 * x1, 64 * y0))
            pen.closePath()
        shapes[name] = pen.glyph()
        metrics[name] = ({"H": 512, "space": 256}.get(name, 1024),
                         min((64 * r[0] for r in strokes), default=0))
    font.setupGlyf(shapes)
    font.setupHorizontalMetrics(metrics)
    font.setupHorizontalHeader(ascent=1024, descent=0)
    family = "QuantaGridEdit" if editable else "QuantaGrid"
    font.setupNameTable({"familyName": family, "styleName": "Regular",
                         "uniqueFontIdentifier": family + " Regular", "version": "Version 1.0",
                         "fullName": family + " Regular", "psName": family + "-Regular"})
    font.setupOS2(sTypoAscender=1024, sTypoDescender=0, usWinAscent=1024, usWinDescent=0,
                  fsType=8 if editable else 4)
    font.setupPost()
    font.font.recalcTimestamp = False
    font.font["head"].created = font.font["head"].modified = 3800000000
    font.save(OUTPUT.with_name(family + ".ttf"))


if __name__ == "__main__":
    build()
    build(editable=True)
