#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Make the UI fonts bundled in K1 Max Manager from their upstream releases.

Usage: make_fonts.py INTER_TTF_DIR CASCADIA_MONO_REGULAR_TTF

Inter 4.1 (extras/ttf) and Cascadia Mono 2407.24 (ttf/static), both under the
SIL Open Font License 1.1. The fonts are subset to the characters Manager
shows and renamed "K1 Sans" and "K1 Mono", so an installed copy of the
originals cannot take their place. Inter's digits are made tabular. The result
is committed under updater/assets/fonts; run this only to change it. Needs
fontTools.
"""
from pathlib import Path
import sys

from fontTools import subset
from fontTools.ttLib import TTFont

OUT = Path(__file__).resolve().parents[1] / "updater/assets/fonts"
UNICODES = [*range(0x20, 0x7F), *range(0xA0, 0x180), *range(0x2000, 0x2070), 0x20AC, 0x2122,
            *range(0x2190, 0x2194), 0x2212, 0x2215, 0x2260, 0x2264, 0x2265, 0xFEFF, 0xFFFD]


def tabular_digits(font):
    """GDI cannot select OpenType features, so map digits to tabular glyphs."""
    gsub = font["GSUB"].table
    lookups = {i for r in gsub.FeatureList.FeatureRecord if r.FeatureTag == "tnum" for i in r.Feature.LookupListIndex}
    mapping = {}
    for index in sorted(lookups):
        lookup = gsub.LookupList.Lookup[index]
        for table in lookup.SubTable:
            kind = lookup.LookupType
            if kind == 7:  # Extension lookup.
                kind, table = table.ExtensionLookupType, table.ExtSubTable
            if kind == 1:
                mapping.update(table.mapping)
    changed = set()
    for table in font["cmap"].tables:
        for code in range(ord("0"), ord("9") + 1):
            name = table.cmap.get(code)
            if name in mapping:
                table.cmap[code] = mapping[name]
                changed.add(code)
    if len(changed) != 10:
        raise SystemExit("Expected ten tabular digits")


def rename(font, family, weight_name):
    names = font["name"]
    names.names = [r for r in names.names if r.nameID not in (1, 2, 3, 4, 6, 16, 17, 18, 20, 21, 22, 25)]
    records = {1: family if not weight_name else f"{family} {weight_name}", 2: "Regular"}
    records[3] = f"{records[1]};K1MaxManager"
    records[4] = records[1]
    records[6] = records[1].replace(" ", "-")
    if weight_name:
        records[16], records[17] = family, weight_name
    for name_id, text in records.items():
        names.setName(text, name_id, 3, 1, 0x409)


def build(source, target, family, weight_name=None, tabular=False):
    font = TTFont(source, recalcTimestamp=False)
    if tabular:
        tabular_digits(font)
    options = subset.Options()
    options.layout_features = ["ccmp", "kern", "locl", "mark", "mkmk"]
    options.name_IDs = ["*"]  # Keep the copyright and license records.
    options.hinting = True
    options.notdef_outline = True
    subsetter = subset.Subsetter(options)
    subsetter.populate(unicodes=UNICODES)
    subsetter.subset(font)
    rename(font, family, weight_name)
    font.save(target)
    print(f"{target.name}: {target.stat().st_size} bytes")


def main():
    if len(sys.argv) != 3:
        sys.exit(__doc__)
    inter, mono = Path(sys.argv[1]), Path(sys.argv[2])
    OUT.mkdir(parents=True, exist_ok=True)
    for weight in ("Regular", "Medium", "SemiBold"):
        build(inter / f"Inter-{weight}.ttf", OUT / f"K1Sans-{weight}.ttf", "K1 Sans",
              None if weight == "Regular" else weight, tabular=True)
    build(mono, OUT / "K1Mono-Regular.ttf", "K1 Mono")


if __name__ == "__main__":
    main()
