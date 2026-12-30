#!/usr/bin/env python3
"""Generate original TrueType, WOFF and WOFF2 test inputs. See fixtures/FIXTURES.md."""
from io import BytesIO
from pathlib import Path
from tempfile import TemporaryDirectory
from unittest.mock import patch

from fontTools import varLib
from fontTools.varLib.featureVars import addFeatureVariations
from fontTools.designspaceLib import DesignSpaceDocument
from fontTools.fontBuilder import FontBuilder
from fontTools.pens.ttGlyphPen import TTGlyphPen
from fontTools.ttLib.woff2 import WOFF2HmtxTable, compress

dest = Path(__file__).resolve().parents[2] / "userland/libfreetype/fixtures"
names = [".notdef", "bar", "space", "tip"]


def master(file, flags=3, weight=400, lift=0):
    fb = FontBuilder(1000, isTTF=True)
    fb.setupGlyphOrder(names)
    fb.setupCharacterMap({48: "bar", 65: "bar", 32: "space", 66: "tip"})
    glyphs = {}
    for name, x in zip(names, (15, -20, 0, -35)):
        pen = TTGlyphPen(None)
        if name != "space":
            pen.moveTo((x, 0))
            pen.lineTo((x, 400 + lift * 200))
            pen.lineTo((x + weight // 2, 0))
            pen.closePath()
        glyphs[name] = pen.glyph()
    fb.setupGlyf(glyphs)
    width = 600 + (weight - 400) // 2
    fb.setupHorizontalMetrics({
        ".notdef": (450, 15), "bar": (width, -20 if flags & 1 else 17),
        "space": (width, 0), "tip": (width, -35 if flags & 2 else 31),
    })
    fb.setupHorizontalHeader(ascent=800 + lift * 100, descent=-200)
    fb.setupNameTable({"familyName": "Axis Test", "styleName": "Regular"})
    fb.setupOS2(sTypoAscender=800 + lift * 100, sTypoDescender=-200,
                usWinAscent=800 + lift * 100, usWinDescent=200, usWeightClass=weight)
    fb.setupPost()
    fb.font["head"].created = fb.font["head"].modified = 3800000000
    fb.save(file)


def metrics():
    for flags, case in [(1, "1"), (2, "2"), (3, "3"), (3, "zero"),
                        (1, "reserved"), (1, "short"), (2, "short2"),
                        (3, "short3"), (3, "extra"), (3, "plain")]:
        source = BytesIO()
        master(source, flags)
        source.seek(0)
        # Change the inner stream before the writer sizes and compresses it.
        transform = WOFF2HmtxTable.transform

        def encode(table, font):
            data = transform(table, font)
            assert data[0] == flags and font["hhea"].numberOfHMetrics == 2
            if case == "zero":
                return b"\0" + data[1:] + bytes.fromhex("000fffec0000ffdd")
            if case == "reserved":
                return b"\x05" + data[1:]
            if case.startswith("short"):
                return data[:-1]
            if case == "extra":
                return data + b"\0"
            return data

        with patch.object(WOFF2HmtxTable, "transform", encode):
            compress(source, dest / f"metrics-{case}.woff2",
                     transform_tables={"hmtx"} if case == "plain" else {"glyf", "loca", "hmtx"})


def instances(tmp):
    doc = DesignSpaceDocument()
    doc.addAxisDescriptor(name="Weight", tag="wght", minimum=100, default=400, maximum=900,
                          map=[(100, 100), (400, 400), (650, 775), (900, 900)])
    doc.addAxisDescriptor(name="Lift", tag="LIFT", minimum=0, default=0, maximum=1)
    for w, lift in [(400, 0), (100, 0), (900, 0), (400, 1)]:
        file = tmp / f"{w}-{lift}.ttf"
        master(file, weight=w, lift=lift)
        doc.addSourceDescriptor(path=str(file), name=file.stem,
                                location={"Weight": w, "Lift": lift})
    font, _, _ = varLib.build(doc)
    assert {"gvar", "HVAR", "MVAR", "avar"} <= set(font.keys())
    font.recalcTimestamp = False
    font.save(dest / "axes.ttf")
    compress(dest / "axes.ttf", dest / "axes.woff2")

    # Conditions use normalized coordinates after avar, in file axis order.
    addFeatureVariations(font, [([{"wght": (0.75, 1), "LIFT": (0.5, 1)}],
                                 {"bar": "tip"})], featureTag="rclt")
    font.save(dest / "switch.ttf")
    font.flavor = "woff"
    font.save(dest / "switch.woff")
    compress(dest / "switch.ttf", dest / "switch.woff2")


if __name__ == "__main__":
    metrics()
    with TemporaryDirectory() as directory:
        instances(Path(directory))
