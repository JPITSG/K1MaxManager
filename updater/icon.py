#!/usr/bin/env python3
"""Render the updater icon: a keycap with an upgrade arrow on a blue tile.

Usage: icon.py OUTPUT.ico [PREVIEW.png]. Needs Pillow (in the project .venv).
Drawn at 1024 px and downsampled per size for clean edges.
"""
import sys
from PIL import Image, ImageDraw, ImageFilter

SIZES = (256, 128, 64, 48, 40, 32, 24, 20, 16)
BASE = 1024


def gradient(size, top_left, bottom_right):
    tile = Image.new("RGBA", (size, size))
    pixels = tile.load()
    for y in range(size):
        for x in range(size):
            t = (x + y) / (2 * (size - 1))
            pixels[x, y] = tuple(round(a + (b - a) * t) for a, b in zip(top_left, bottom_right)) + (255,)
    return tile


def mask(size, draw_shape):
    layer = Image.new("L", (size, size), 0)
    draw_shape(ImageDraw.Draw(layer))
    return layer


def render():
    canvas = Image.new("RGBA", (BASE, BASE), (0, 0, 0, 0))
    tile_mask = mask(BASE, lambda d: d.rounded_rectangle((40, 40, 984, 984), radius=220, fill=255))
    canvas.paste(gradient(BASE, (59, 130, 246), (124, 58, 237)), (0, 0), tile_mask)

    # Soft top highlight inside the tile.
    shine = mask(BASE, lambda d: d.ellipse((-260, -700, 1284, 430), fill=34)).filter(ImageFilter.GaussianBlur(90))
    shine = Image.composite(shine, Image.new("L", (BASE, BASE), 0), tile_mask)
    canvas.paste(Image.new("RGBA", (BASE, BASE), (255, 255, 255, 255)), (0, 0), shine)

    # Keycap shadow, skirt and top face.
    shadow = mask(BASE, lambda d: d.rounded_rectangle((232, 300, 792, 836), radius=120, fill=110)).filter(ImageFilter.GaussianBlur(28))
    canvas.paste(Image.new("RGBA", (BASE, BASE), (17, 24, 64, 255)), (0, 24), shadow)
    draw = ImageDraw.Draw(canvas)
    draw.rounded_rectangle((232, 268, 792, 808), radius=120, fill=(203, 213, 230, 255))
    draw.rounded_rectangle((286, 288, 738, 716), radius=92, fill=(248, 250, 252, 255))

    # Upgrade arrow on the face, in the tile's blue.
    arrow = (37, 99, 235, 255)
    draw.polygon([(512, 344), (650, 492), (568, 492), (568, 588), (456, 588), (456, 492), (374, 492)], fill=arrow)
    draw.rounded_rectangle((418, 618, 606, 660), radius=21, fill=arrow)
    return canvas


def main():
    if len(sys.argv) not in (2, 3):
        sys.exit(__doc__)
    master = render()
    images = [master.resize((size, size), Image.LANCZOS) for size in SIZES]
    # BMP frames: the classic ICO encoding, readable by every icon loader.
    images[0].save(sys.argv[1], format="ICO", sizes=[(s, s) for s in SIZES], append_images=images[1:], bitmap_format="bmp")
    if len(sys.argv) == 3:
        sheet = Image.new("RGBA", (sum(SIZES) + 10 * len(SIZES), 256), (13, 15, 19, 255))
        x = 0
        for image in images:
            sheet.paste(image, (x, 256 - image.height), image)
            x += image.width + 10
        sheet.save(sys.argv[2])


if __name__ == "__main__":
    main()
