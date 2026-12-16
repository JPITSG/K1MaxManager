#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Render the K1 Max Manager icon: "K1" on a graphite tile.

Usage: icon.py OUTPUT.ico [PREVIEW.png]. Needs Pillow (in the project .venv).
Small sizes are drawn with their strokes on whole pixels; large sizes use the
full tile with its frame and accent dot.
"""
import sys
from PIL import Image, ImageDraw

SIZES = (256, 128, 64, 48, 40, 36, 32, 30, 27, 24, 23, 20, 18, 16)
TILE = (20, 20, 24, 255)
WHITE = (255, 255, 255, 255)


def stroke(draw, points, width, fill):
    """A polyline with round caps and joins."""
    draw.line(points, fill=fill, width=width, joint="curve")
    radius = width / 2
    for x, y in points:
        draw.ellipse((x - radius, y - radius, x + radius - 1, y + radius - 1), fill=fill)


def small(size, scale=8):
    """16-unit design with vertical strokes aligned to the pixel grid."""
    unit = size / 16
    width = max(2, round(1.5 * unit))
    at = lambda v: round(v * unit)
    canvas = Image.new("RGBA", (size * scale, size * scale), (0, 0, 0, 0))
    draw = ImageDraw.Draw(canvas)
    draw.rounded_rectangle((0, 0, size * scale - 1, size * scale - 1), radius=round(3.5 * unit * scale), fill=TILE)
    top, bottom = at(3.4), at(12.6)

    def bar(left, upper, lower):
        draw.rectangle((left * scale, upper * scale, (left + width) * scale - 1, lower * scale - 1), fill=WHITE)

    k = at(4) - width // 2
    bar(k, top, bottom)  # The K's stem.
    one = at(11.8) - width // 2
    bar(one, top, bottom)  # The 1.
    line = round(1.45 * unit * scale)
    arm = [(at(8.3) * scale, (top + 0.3 * unit) * scale), ((k + width) * scale, 8 * unit * scale),
           (at(8.3) * scale, (bottom - 0.3 * unit) * scale)]
    stroke(draw, arm, line, WHITE)
    stroke(draw, [(at(10) * scale, 5.7 * unit * scale), ((one + width / 2) * scale, (top + 0.7 * unit) * scale)],
           line, WHITE)
    return canvas.resize((size, size), Image.BOX)


def large(size, scale=4):
    """256-unit design: graphite tile, inner frame, K1 and accent dot."""
    base = size * scale
    unit = base / 256
    at = lambda *values: tuple(v * unit for v in values)
    gradient = Image.new("RGBA", (1, base))
    for y in range(base):
        t = y / max(1, base - 1)
        gradient.putpixel((0, y), tuple(round(a + (b - a) * t) for a, b in zip((44, 44, 51), (11, 11, 14))) + (255,))
    gradient = gradient.resize((base, base))
    shape = Image.new("L", (base, base), 0)
    ImageDraw.Draw(shape).rounded_rectangle(at(12, 12, 244, 244), radius=54 * unit, fill=255)
    canvas = Image.new("RGBA", (base, base), (0, 0, 0, 0))
    canvas.paste(gradient, (0, 0), shape)
    draw = ImageDraw.Draw(canvas)
    draw.rounded_rectangle(at(10.5, 10.5, 245.5, 245.5), radius=55.5 * unit, outline=(74, 74, 84, 255),
                           width=max(1, round(3 * unit)))
    frame = Image.new("RGBA", (base, base), (0, 0, 0, 0))
    ImageDraw.Draw(frame).rounded_rectangle(at(42.5, 42.5, 213.5, 213.5), radius=33.5 * unit,
                                            outline=(255, 255, 255, 56), width=max(1, round(7 * unit)))
    canvas.alpha_composite(frame)
    draw = ImageDraw.Draw(canvas)
    width = round(17 * unit)
    for points in ([(82, 90), (82, 166)], [(130, 90), (86, 130), (132, 166)], [(152, 108), (178, 90), (178, 166)]):
        stroke(draw, [at(*p) for p in points], width, WHITE)
    draw.ellipse(at(184, 24, 232, 72), fill=(20, 20, 24, 255))
    draw.ellipse(at(192, 32, 224, 64), fill=(124, 131, 255, 255))
    return canvas.resize((size, size), Image.LANCZOS)


def render(size):
    return small(size) if size <= 32 else large(size)


def main():
    if len(sys.argv) not in (2, 3):
        sys.exit(__doc__)
    images = [render(size) for size in SIZES]
    # BMP frames: the classic ICO encoding, readable by every icon loader.
    images[0].save(sys.argv[1], format="ICO", sizes=[(s, s) for s in SIZES], append_images=images[1:], bitmap_format="bmp")
    if len(sys.argv) == 3:
        sheet = Image.new("RGBA", (sum(SIZES) + 10 * len(SIZES), 256), (236, 236, 240, 255))
        x = 0
        for image in images:
            sheet.paste(image, (x, 256 - image.height), image)
            x += image.width + 10
        sheet.save(sys.argv[2])


if __name__ == "__main__":
    main()
