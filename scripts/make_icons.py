#!/usr/bin/env python3
# SPDX-License-Identifier: MIT
"""Turn the SVG icons in updater/assets/icons into a C++ path table.

Only move, line, cubic and close operations are emitted, so the Windows side
needs no SVG parser. Arcs, quadratic curves, circles and rounded rectangles
become cubics here. build_updater.py runs this for every build.

Usage: make_icons.py OUTPUT.h
"""
import math
from pathlib import Path
import re
import sys
import xml.etree.ElementTree as ET

ICONS = Path(__file__).resolve().parents[1] / "updater/assets/icons"
MOVE, LINE, CURVE, CLOSE, END, DOT = range(6)
ARGUMENTS = {"m": 2, "l": 2, "h": 1, "v": 1, "c": 6, "s": 4, "q": 4, "t": 2, "a": 7, "z": 0}
NUMBER = re.compile(r"[\s,]*([+-]?(?:\d*\.\d+|\d+\.?)(?:[eE][+-]?\d+)?)")
FLAG = re.compile(r"[\s,]*([01])")
COMMAND = re.compile(r"[\s,]*([A-Za-z])")
KAPPA = 0.5522847498


def arc_curves(start, rx, ry, rotation, large, sweep, end):
    """SVG elliptical arc as cubic segments (SVG 1.1 appendix F.6)."""
    (x1, y1), (x2, y2) = start, end
    if (x1, y1) == (x2, y2):
        return []
    rx, ry = abs(rx), abs(ry)
    if not rx or not ry:
        return [(x1, y1, x2, y2, x2, y2)]
    phi = math.radians(rotation % 360)
    cos, sin = math.cos(phi), math.sin(phi)
    dx, dy = (x1 - x2) / 2, (y1 - y2) / 2
    px, py = cos * dx + sin * dy, -sin * dx + cos * dy
    scale = px * px / (rx * rx) + py * py / (ry * ry)
    if scale > 1:
        rx, ry = rx * math.sqrt(scale), ry * math.sqrt(scale)
    top = rx * rx * ry * ry - rx * rx * py * py - ry * ry * px * px
    factor = math.sqrt(max(0.0, top / (rx * rx * py * py + ry * ry * px * px)))
    if large == sweep:
        factor = -factor
    cx_, cy_ = factor * rx * py / ry, -factor * ry * px / rx
    cx = cos * cx_ - sin * cy_ + (x1 + x2) / 2
    cy = sin * cx_ + cos * cy_ + (y1 + y2) / 2
    first = math.atan2((py - cy_) / ry, (px - cx_) / rx)
    delta = math.atan2((-py - cy_) / ry, (-px - cx_) / rx) - first
    if sweep and delta < 0:
        delta += 2 * math.pi
    elif not sweep and delta > 0:
        delta -= 2 * math.pi
    pieces = max(1, math.ceil(abs(delta) / (math.pi / 2) - 1e-9))
    step = delta / pieces
    handle = 4 / 3 * math.tan(step / 4)

    def point(angle):
        return (cx + rx * math.cos(angle) * cos - ry * math.sin(angle) * sin,
                cy + rx * math.cos(angle) * sin + ry * math.sin(angle) * cos)

    def slope(angle):
        return (-rx * math.sin(angle) * cos - ry * math.cos(angle) * sin,
                -rx * math.sin(angle) * sin + ry * math.cos(angle) * cos)

    curves = []
    for i in range(pieces):
        a, b = first + i * step, first + (i + 1) * step
        (ax, ay), (bx, by), (adx, ady), (bdx, bdy) = point(a), point(b), slope(a), slope(b)
        if i == pieces - 1:
            bx, by = x2, y2
        curves.append((ax + handle * adx, ay + handle * ady, bx - handle * bdx, by - handle * bdy, bx, by))
    return curves


def parse_path(data):
    """Absolute move/line/cubic/close operations for an SVG path."""
    operations, position, command = [], 0, None
    x = y = start_x = start_y = 0.0
    cubic = quadratic = None  # Previous control points for S and T.
    while data[position:].strip(" \t\r\n,"):
        found = COMMAND.match(data, position)
        if found:
            command, position = found[1], found.end()
            if command.lower() not in ARGUMENTS:
                raise ValueError(f"Unsupported path command {command!r}")
        elif command is None or command.lower() == "z":
            raise ValueError(f"Path data without a command: {data!r}")
        elif command == "M":
            command = "L"
        elif command == "m":
            command = "l"
        kind, relative = command.lower(), command.islower()
        values = []
        for index in range(ARGUMENTS[kind]):
            pattern = FLAG if kind == "a" and index in (3, 4) else NUMBER
            number = pattern.match(data, position)
            if not number:
                raise ValueError(f"Missing argument for {command!r} in {data!r}")
            values.append(float(number[1]))
            position = number.end()
        ox, oy = (x, y) if relative else (0.0, 0.0)
        next_cubic = next_quadratic = None
        if kind == "z":
            operations.append((CLOSE,))
            x, y = start_x, start_y
        elif kind == "m":
            x, y = ox + values[0], oy + values[1]
            start_x, start_y = x, y
            operations.append((MOVE, x, y))
        elif kind in ("l", "h", "v"):
            if kind == "l":
                x, y = ox + values[0], oy + values[1]
            elif kind == "h":
                x = ox + values[0]
            else:
                y = oy + values[0]
            operations.append((LINE, x, y))
        elif kind == "a":
            end = (ox + values[5], oy + values[6])
            for curve in arc_curves((x, y), *values[:3], int(values[3]), int(values[4]), end):
                operations.append((CURVE, *curve))
            x, y = end
        else:
            points = [(ox + values[i], oy + values[i + 1]) for i in range(0, len(values), 2)]
            if kind in ("c", "s"):
                if kind == "s":
                    first = (2 * x - cubic[0], 2 * y - cubic[1]) if cubic else (x, y)
                    points.insert(0, first)
                c1, c2, end = points
                next_cubic = c2
            else:
                if kind == "t":
                    control = (2 * x - quadratic[0], 2 * y - quadratic[1]) if quadratic else (x, y)
                    points.insert(0, control)
                control, end = points
                next_quadratic = control
                c1 = (x + 2 / 3 * (control[0] - x), y + 2 / 3 * (control[1] - y))
                c2 = (end[0] + 2 / 3 * (control[0] - end[0]), end[1] + 2 / 3 * (control[1] - end[1]))
            operations.append((CURVE, *c1, *c2, *end))
            x, y = end
        cubic, quadratic = next_cubic, next_quadratic
    return operations


def rounded_rect(x, y, width, height, rx, ry):
    rx, ry = min(rx, width / 2), min(ry, height / 2)
    right, bottom = x + width, y + height
    if not rx or not ry:
        return [(MOVE, x, y), (LINE, right, y), (LINE, right, bottom), (LINE, x, bottom), (CLOSE,)]
    hx, hy = rx * (1 - KAPPA), ry * (1 - KAPPA)
    return [(MOVE, x + rx, y), (LINE, right - rx, y),
            (CURVE, right - hx, y, right, y + hy, right, y + ry), (LINE, right, bottom - ry),
            (CURVE, right, bottom - hy, right - hx, bottom, right - rx, bottom), (LINE, x + rx, bottom),
            (CURVE, x + hx, bottom, x, bottom - hy, x, bottom - ry), (LINE, x, y + ry),
            (CURVE, x, y + hy, x + hx, y, x + rx, y), (CLOSE,)]


def ellipse(cx, cy, rx, ry):
    hx, hy = rx * KAPPA, ry * KAPPA
    return [(MOVE, cx + rx, cy),
            (CURVE, cx + rx, cy + hy, cx + hx, cy + ry, cx, cy + ry),
            (CURVE, cx - hx, cy + ry, cx - rx, cy + hy, cx - rx, cy),
            (CURVE, cx - rx, cy - hy, cx - hx, cy - ry, cx, cy - ry),
            (CURVE, cx + hx, cy - ry, cx + rx, cy - hy, cx + rx, cy), (CLOSE,)]


def icon_operations(path):
    root = ET.parse(path).getroot()
    if root.get("viewBox") != "0 0 24 24":
        raise ValueError(f"{path.name}: expected a 24 x 24 view box")
    operations = []
    for element in root:
        tag = element.tag.rsplit("}", 1)[-1]
        value = lambda name, default=0.0: float(element.get(name, default))
        if tag == "path":
            operations += parse_path(element.get("d", ""))
        elif tag == "circle":
            operations += ellipse(value("cx"), value("cy"), value("r"), value("r"))
        elif tag == "rect":
            rx = value("rx", element.get("ry", 0))
            operations += rounded_rect(value("x"), value("y"), value("width"), value("height"), rx, value("ry", rx))
        else:
            raise ValueError(f"{path.name}: unsupported element <{tag}>")
    return dots(operations)


def dots(operations):
    """A subpath of one tiny line is a dot, which GDI+ would not stroke."""
    result = []
    for i, operation in enumerate(operations):
        previous = result[-1] if result else None
        following = operations[i + 1][0] if i + 1 < len(operations) else END
        if (operation[0] == LINE and previous and previous[0] == MOVE and following in (MOVE, DOT, END)
                and math.dist(previous[1:], operation[1:]) < 0.1):
            result[-1] = (DOT, (previous[1] + operation[1]) / 2, (previous[2] + operation[2]) / 2)
        else:
            result.append(operation)
    return result


def identifier(stem):
    return "".join(part.capitalize() for part in stem.split("-"))


def header(directory=ICONS):
    files = sorted(Path(directory).glob("*.svg"))
    if not files:
        raise ValueError(f"No icons in {directory}")
    lines = ["// Generated by scripts/make_icons.py from updater/assets/icons. Do not edit.",
             "// Lucide icons, ISC license; some derived from Feather, MIT. See LICENSE there.",
             "#pragma once", "", "namespace ui {", "",
             "enum class Icon { " + ", ".join(identifier(f.stem) for f in files) + " };", "",
             "// Operations on a 24 x 24 grid: 0 move x y, 1 line x y,",
             "// 2 curve x1 y1 x2 y2 x y, 3 close, 4 end, 5 dot x y."]
    for file in files:
        numbers = []
        for operation in icon_operations(file) + [(END,)]:
            numbers.append(f"{operation[0]}")
            numbers += [f"{round(v, 4):g}f" if not float(round(v, 4)).is_integer() else f"{int(round(v, 4))}"
                        for v in operation[1:]]
        lines.append(f"inline constexpr float path_{identifier(file.stem)}[] = {{{','.join(numbers)}}};")
    lines += ["", "inline constexpr const float *icon_paths[] = {",
              "    " + ", ".join(f"path_{identifier(f.stem)}" for f in files), "};", "",
              "} // namespace ui", ""]
    return "\n".join(lines)


def write(path, directory=ICONS):
    Path(path).write_text(header(directory))


if __name__ == "__main__":
    if len(sys.argv) != 2:
        sys.exit(__doc__)
    write(sys.argv[1])
