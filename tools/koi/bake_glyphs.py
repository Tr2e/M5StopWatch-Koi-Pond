import argparse
from pathlib import Path

from PIL import Image, ImageDraw, ImageFont

parser = argparse.ArgumentParser()
parser.add_argument("font", help="Path to Arial or a metric-compatible sans-serif font")
args = parser.parse_args()
glyphs = " .:;!otxXS8%#@·'-"
scale = 8
font = ImageFont.truetype(args.font, 8 * scale)
lines = ["#pragma once", "#include <cstdint>", "namespace koi {", "constexpr uint8_t glyphMask[][80] = {"]
for glyph in glyphs:
    tile = Image.new("L", (8 * scale, 10 * scale))
    draw = ImageDraw.Draw(tile)
    draw.text((3.5 * scale, 5.4 * scale), glyph, fill=255, font=font, anchor="mm")
    coverage = tile.resize((8, 10), Image.Resampling.LANCZOS)
    lines.append("    {")
    for y in range(10):
        lines.append("        " + ", ".join(str(coverage.getpixel((x, y))) for x in range(8)) + ",")
    lines.append("    },")
lines.extend(["};", "}", ""])
output = Path(__file__).resolve().parents[2] / "main/koi/koi_glyphs.h"
output.write_text("\n".join(lines))
