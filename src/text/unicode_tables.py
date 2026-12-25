"""Writes unicode_tables.h. Usage: python3 unicode_tables.py <folder with UCD files>

Needs these from https://www.unicode.org/Public/17.0.0/ucd/ :
GraphemeBreakProperty.txt, emoji-data.txt, DerivedCoreProperties.txt,
EastAsianWidth.txt, CaseFolding.txt
"""

import pathlib
import sys

source = pathlib.Path(sys.argv[1])
target = pathlib.Path(__file__).with_name("unicode_tables.h")

BREAKS = ["Other", "CR", "LF", "Control", "Extend", "ZWJ", "Regional_Indicator",
          "Prepend", "SpacingMark", "L", "V", "T", "LV", "LVT"]
PICTOGRAPH, CONSONANT, LINKER, CONJUNCT_EXTEND, WIDE = 16, 32, 64, 128, 256


def records(name):
    for line in (source / name).read_text(encoding="utf-8").splitlines():
        fields = [field.strip() for field in line.split("#")[0].split(";")]
        if len(fields) < 2:
            continue
        first, _, last = fields[0].partition("..")
        yield range(int(first, 16), int(last or first, 16) + 1), fields[1:]


properties = [0] * 0x110000

for points, (name, *_) in records("GraphemeBreakProperty.txt"):
    for point in points:
        properties[point] |= BREAKS.index(name)

for points, (name, *_) in records("emoji-data.txt"):
    flag = {"Extended_Pictographic": PICTOGRAPH, "Emoji_Presentation": WIDE}.get(name, 0)
    for point in points:
        properties[point] |= flag

conjuncts = {"Consonant": CONSONANT, "Linker": LINKER, "Extend": CONJUNCT_EXTEND}
for points, fields in records("DerivedCoreProperties.txt"):
    if fields[0] == "InCB":
        for point in points:
            properties[point] |= conjuncts[fields[1]]

for points, (width, *_) in records("EastAsianWidth.txt"):
    if width in ("W", "F"):
        for point in points:
            properties[point] |= WIDE

ranges = []
for point, value in enumerate(properties):
    if not value:
        continue
    if ranges and ranges[-1][1] == point - 1 and ranges[-1][2] == value:
        ranges[-1][1] = point
    else:
        ranges.append([point, point, value])

folds = [(points[0], int(fields[1], 16)) for points, fields in records("CaseFolding.txt")
         if fields[0] in ("C", "S")]

lines = [
    "// Copyright 1991-2025 Unicode, Inc. https://www.unicode.org/terms_of_use.html",
    "#pragma once",
    "",
    "#include <stdint.h>",
    "",
    "enum {",
    *[f"    BREAK_{name.upper()} = {value}," for value, name in enumerate(BREAKS)],
    "    BREAK_MASK = 15,",
    f"    PICTOGRAPH = {PICTOGRAPH},",
    f"    CONSONANT = {CONSONANT},",
    f"    LINKER = {LINKER},",
    f"    CONJUNCT_EXTEND = {CONJUNCT_EXTEND},",
    f"    WIDE = {WIDE},",
    "};",
    "",
    "static const struct {",
    "    uint32_t first, last, properties;",
    "} property_ranges[] = {",
    *[f"    {{0x{first:X}, 0x{last:X}, {value}}}," for first, last, value in ranges],
    "};",
    "",
    "static const struct {",
    "    uint32_t from, to;",
    "} case_folds[] = {",
    *[f"    {{0x{start:X}, 0x{end:X}}}," for start, end in folds],
    "};",
]
target.write_text("\n".join(lines) + "\n", encoding="utf-8")
