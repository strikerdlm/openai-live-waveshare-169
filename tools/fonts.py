"""Extract 4-bit glyphs from the pinned SDK's Roboto atlas for the RGB565 renderer."""
import re
import sys
from pathlib import Path


def extract(source, size):
    text = source.read_text(encoding="utf-8")
    data = text.split("glyph_bitmap[] = {", 1)[1].split("};", 1)[0]
    data = re.sub(r"/\*.*?\*/", "", data, flags=re.S)
    bitmaps = [int(x.strip(), 0) for x in data.split(",") if x.strip()]
    rows = re.findall(r"\{\.bitmap_index = (\d+), \.adv_w = (\d+), \.box_w = (\d+), "
                      r"\.box_h = (\d+), \.ofs_x = (-?\d+), \.ofs_y = (-?\d+)\}", text)
    ranges = re.findall(r"\.range_start = (\d+), \.range_length = (\d+), \.glyph_id_start = (\d+)", text)
    if ranges[:2] != [("32", "95", "1"), ("160", "224", "96")] or len(rows) < 320:
        raise ValueError("Unexpected glyph map in pinned SDK")
    glyphs = []
    end = 0
    for row in rows[:320]:
        index, advance, w, h, x, y = map(int, row)
        end = index + (w * h + 1) // 2
        if end > len(bitmaps) or index > 65535:
            raise ValueError("Invalid font bitmap")
        glyphs.append(f"{{{index},{(advance + 8)//16},{w},{h},{x},{y}}}")
    data = ",".join(map(str, bitmaps[:end]))
    return (f"constexpr uint8_t data{size}[] = {{{data}}};\n"
            f"constexpr Glyph glyph{size}[] = {{{','.join(glyphs)}}};\n"
            f"constexpr Font font{size} = {{data{size}, glyph{size}}};\n")


if __name__ == "__main__":
    root = Path(sys.argv[1])
    banner = ("// SPDX-License-Identifier: Apache-2.0\n"
              "// Copyright 2011 Google Inc. All Rights Reserved.\n"
              "// Roboto Medium 2.138 rasterized by OpenAI. Subset and repacked by Pocket Live.\n")
    Path(sys.argv[2]).write_text(banner + "".join(
        extract(root / f"live_font_{size}.c", size) for size in (16, 18, 28)), encoding="utf-8")
