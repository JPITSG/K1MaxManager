#!/usr/bin/env python3
# SPDX-License-Identifier: GPL-2.0-or-later
"""Draw the device in the updater header using the actual ANSI key geometry."""
import json
from pathlib import Path
import sys

from PIL import Image, ImageDraw, ImageFilter, ImageFont

UNIT = 84
LEGENDS = [
    "Esc F1 F2 F3 F4 F5 F6 F7 F8 F9 F10 F11 F12 Prt Mic *",
    "` 1 2 3 4 5 6 7 8 9 0 - = Backspace Ins Home PgUp",
    "Tab Q W E R T Y U I O P [ ] \\ Del End PgDn",
    "Caps A S D F G H J K L ; ' Enter",
    "Shift Z X C V B N M , . / Shift ^",
    "Ctrl Win Alt _ Alt Win Fn Ctrl < v >",
]


def render(layout):
    # Model the low-profile case and caps before projecting the board.
    plate = Image.new("RGBA", (18 * UNIT + 32, int(6.25 * UNIT) + 32))
    w, h = plate.size
    draw = ImageDraw.Draw(plate)
    draw.rounded_rectangle((1, 1, w-2, h-2), 25, "#161822", "#808597", 4)
    draw.rounded_rectangle((9, 9, w-10, h-10), 18, "#242632")
    light = Image.new("RGBA", plate.size)
    leds = ImageDraw.Draw(light)
    spectrum = ["#ff7950", "#ff3787", "#ed3be9", "#8855ff", "#417eff", "#34dbff", "#21fcd6"]
    legends = " ".join(LEGENDS).split()
    assert len(legends) == len(layout)
    for key in layout:
        x, y = key["x"], key["y"]
        color = spectrum[int((x + y * 0.62) / 3.2)]
        leds.rounded_rectangle((16+x*UNIT, 16+y*UNIT, 16+(x+key.get("w", 1))*UNIT, 16+(y+1)*UNIT), 12, color)
    plate.alpha_composite(light.filter(ImageFilter.GaussianBlur(7)))
    draw = ImageDraw.Draw(plate)
    large, small = ImageFont.load_default(24), ImageFont.load_default(16)
    for key, label in zip(layout, legends):
        x, y, width = key["x"], key["y"], key.get("w", 1)
        l, t = round(16+x*UNIT), round(16+y*UNIT)
        r, b = l + round(width*UNIT), t + UNIT
        dark = (y == 0 and 6.5 <= x <= 10) or (y > 0 and (width > 1 and label != "_" or x >= 15))
        face, rim, edge = ("#383d4b", "#616776", "#1a1c27") if dark else ("#595f70", "#858c9d", "#2d303f")
        if label == "Esc":
            face, rim, edge = "#ff693c", "#ffac76", "#ae371e"
        draw.rounded_rectangle((l+3, t+4, r-3, b-3), 12, "#141625")
        draw.rounded_rectangle((l+4, t+3, r-4, b-6), 11, edge)
        draw.rounded_rectangle((l+6, t+2, r-6, b-14), 10, face, rim, 2)
        if label != "_":
            draw.text(((l+r)/2, (t+b)/2-5), label, "#f5f6ff", large if len(label) == 1 else small, anchor="mm")
    for x, color in [(15.5, "#a2aab9"), (16, "#68ffd3"), (16.5, "#a2aab9")]:
        draw.ellipse((x*UNIT, 312, x*UNIT+10, 322), color)

    board = plate.resize((w, 340), Image.Resampling.LANCZOS)
    board = board.transform((w+140, 340), Image.Transform.AFFINE, (1, .4, -138, 0, 1, 0), Image.Resampling.BICUBIC)
    device = Image.new("RGBA", (w+270, 580))
    for depth, color in [(28, "#121522"), (23, "#292d3a"), (6, "#565969")]:
        layer = Image.new("RGBA", board.size, color)
        layer.putalpha(board.getchannel("A"))
        device.alpha_composite(layer, (65, 102+depth))
    device.alpha_composite(board, (65, 102))
    device = device.rotate(3, Image.Resampling.BICUBIC)
    result = Image.new("RGBA", device.size)
    for radius, offset, opacity in [(26, 28, .32), (10, 12, .3)]:
        shadow = Image.new("RGBA", device.size, "#131735")
        shadow.putalpha(device.getchannel("A").filter(ImageFilter.GaussianBlur(radius)).point(lambda p: p*opacity))
        result.alpha_composite(shadow, (0, offset))
    result.alpha_composite(device)
    return result.resize((900, 292), Image.Resampling.LANCZOS)


if __name__ == "__main__":
    board = json.loads(Path(sys.argv[1]).read_text())
    render(board["layouts"]["LAYOUT_ansi_87"]["layout"]).save(sys.argv[2])
