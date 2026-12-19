#!/usr/bin/env python3
"""Generate the Stage A Rockbox theme package for the real YP3.

Output: device-theme/.rockbox/{themes,wps,fonts}/...
No reflash needed: copy the .rockbox folder onto the SD card root
(merging with the existing .rockbox) and pick the theme in
Settings > Theme Settings > Browse Themes.

Memory discipline (YP3: backdrop files are not loaded, skin images
come out of the small heap): every BMP here is a thin strip or a
small sprite. Total decoded skin-image bytes are printed and kept
near the stock cabbiev2 YP3 WPS total (~11 KiB).
"""
import re
import struct
import sys
from pathlib import Path

from PIL import Image

ROOT = Path(__file__).resolve().parent.parent
OUT = ROOT / "device-theme" / ".rockbox"
WPS_DIR = OUT / "wps" / "ff7materia"
MAGENTA = (255, 0, 255)  # Rockbox skin transparency key

# materia-ui tokens (docs/materia-ui-reference.md)
INK = (240, 240, 244)
LABEL = (56, 200, 232)
MUTED = (114, 116, 140)
OUTER = (16, 16, 22)
SLOPE = (126, 128, 138)
LIGHT = (236, 238, 242)
MID = (152, 154, 168)
INNER = (68, 70, 108)
SHADOW = (24, 26, 72)


def save(img: Image.Image, name: str) -> int:
    WPS_DIR.mkdir(parents=True, exist_ok=True)
    img.convert("RGB").save(WPS_DIR / name, "BMP")
    return img.width * img.height * 2  # RGB565 bytes in skin buffer


def frame_strips() -> int:
    total = 0
    # top: outer / slope / light / inner (4 rows), 124 wide
    top = Image.new("RGB", (124, 4))
    for y, c in enumerate([OUTER, SLOPE, LIGHT, INNER]):
        for x in range(124):
            top.putpixel((x, y), c)
    total += save(top, "frame-top.bmp")
    # bottom: inner / mid / shadow / outer
    bot = Image.new("RGB", (124, 4))
    for y, c in enumerate([INNER, MID, SHADOW, OUTER]):
        for x in range(124):
            bot.putpixel((x, y), c)
    total += save(bot, "frame-bottom.bmp")
    # left / right: 4 x 148
    left = Image.new("RGB", (4, 148))
    for x, c in enumerate([OUTER, SLOPE, LIGHT, INNER]):
        for y in range(148):
            left.putpixel((x, y), c)
    total += save(left, "frame-left.bmp")
    right = Image.new("RGB", (4, 148))
    for x, c in enumerate([INNER, MID, SHADOW, OUTER]):
        for y in range(148):
            right.putpixel((x, y), c)
    total += save(right, "frame-right.bmp")
    return total


def cursor() -> int:
    """materia-ui hand cursor, same 18x11 RGB565 bitmap as simulator."""
    inc = (ROOT / "src" / "materia_assets.inc").read_text()
    m = re.search(r"materia_cursor\[18 \* 11\] = \{([^}]*)\}", inc, re.S)
    vals = [int(v) for v in re.findall(r"\d+", m.group(1))]
    assert len(vals) == 18 * 11, len(vals)
    img = Image.new("RGB", (18, 11), MAGENTA)
    for i, v in enumerate(vals):
        if v == 0:
            continue
        r = ((v >> 11) & 31) * 255 // 31
        g = ((v >> 5) & 63) * 255 // 63
        b = (v & 31) * 255 // 31
        img.putpixel((i % 18, i // 18), (r, g, b))
    return save(img, "cursor.bmp")


def noctis() -> int:
    """Front-facing 2-frame strip (idle, walk1), stacked vertically.

    Rockbox skin subimages slice a BMP vertically. 35x70 RGB565 =
    4900 bytes; the full 4-frame strip would double that.
    """
    sheet = Image.open(ROOT / "assets" / "sprites" / "noctis.png").convert("RGBA")
    strip = Image.new("RGB", (35, 70), MAGENTA)
    for f in range(2):
        frame = sheet.crop((f * 35, 0, f * 35 + 35, 35))
        strip.paste(frame, (0, f * 35), frame)
    return save(strip, "noctis.bmp")


def progress_bar() -> int:
    """ATB-style filled bar: materia gauge green vertical gradient,
    segmented every 8 px. Rockbox crops it by playback position."""
    img = Image.new("RGB", (112, 8))
    rows = [(76, 148, 108), (200, 252, 224), (200, 252, 224),
            (136, 224, 176), (136, 224, 176), (92, 188, 128),
            (60, 124, 88), (40, 84, 60)]
    for y, c in enumerate(rows):
        for x in range(112):
            img.putpixel((x, y), (24, 26, 48) if x % 8 == 7 else c)
    return save(img, "atb.bmp")


def main() -> int:
    total = frame_strips() + cursor() + noctis() + progress_bar()
    print(f"skin image total: {total} bytes ({total/1024:.1f} KiB) RGB565")
    for p in sorted(WPS_DIR.glob("*.bmp")):
        im = Image.open(p)
        print(f"  {p.name}: {im.width}x{im.height}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
