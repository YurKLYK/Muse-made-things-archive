#!/usr/bin/env python3
"""Convert a PNG sprite sheet to the YP3 .ysp indexed format.

Usage:
    python3 tools/png2sprite.py input.png output.ysp 35 35

The sheet dimensions must be exact multiples of the frame size.
Transparent pixels (alpha < 128) become palette index 0.  At most 63
opaque colours are kept; larger images are adaptively quantized.
Copy the resulting .ysp to microSD (for example
/.rockbox/yp3ff7/character.ysp) to replace the character without
rebuilding firmware.
"""

import struct
import sys
from pathlib import Path

from PIL import Image


def rgb565(r, g, b):
    return ((r & 0xF8) << 8) | ((g & 0xFC) << 3) | (b >> 3)


def convert(input_path, output_path, frame_w, frame_h):
    image = Image.open(input_path).convert("RGBA")
    width, height = image.size
    if width % frame_w or height % frame_h:
        raise ValueError(
            f"sheet {width}x{height} is not a multiple of frame {frame_w}x{frame_h}"
        )
    frames_x = width // frame_w
    frames_y = height // frame_h

    # Count opaque colours.  Quantize only when necessary so small
    # hand-drawn sheets keep their exact palette.
    colors = {}
    for r, g, b, a in image.getdata():
        if a >= 128:
            colors[(r, g, b)] = colors.get((r, g, b), 0) + 1
    if len(colors) > 63:
        rgb = Image.new("RGB", image.size, (0, 0, 0))
        rgb.paste(image, mask=image.split()[3])
        quantized = rgb.quantize(colors=63, method=Image.Quantize.MEDIANCUT)
        palette_rgb = quantized.getpalette()[: 63 * 3]
        palette = [(palette_rgb[i], palette_rgb[i + 1], palette_rgb[i + 2])
                   for i in range(0, len(palette_rgb), 3)]
        qdata = list(quantized.getdata())
        adata = [a for _, _, _, a in image.getdata()]
        indexes = [0 if a < 128 else q + 1 for q, a in zip(qdata, adata)]
    else:
        palette = sorted(colors)
        lookup = {color: i + 1 for i, color in enumerate(palette)}
        indexes = [
            0 if a < 128 else lookup[(r, g, b)]
            for r, g, b, a in image.getdata()
        ]

    output = Path(output_path)
    output.parent.mkdir(parents=True, exist_ok=True)
    with output.open("wb") as f:
        f.write(b"YSP1")
        f.write(struct.pack("<HHHH", frame_w, frame_h, frames_x, frames_y))
        f.write(struct.pack("<BBBB", len(palette) + 1, 0, 0, 0))
        f.write(struct.pack("<H", 0))  # transparent palette entry
        for r, g, b in palette:
            f.write(struct.pack("<H", rgb565(r, g, b)))
        f.write(bytes(indexes))
    return {
        "frames_x": frames_x,
        "frames_y": frames_y,
        "palette_count": len(palette) + 1,
        "bytes": output.stat().st_size,
    }


def main(argv):
    if len(argv) != 5:
        print(__doc__.strip())
        return 2
    info = convert(argv[1], argv[2], int(argv[3]), int(argv[4]))
    print(
        f"wrote {argv[2]}: {info['frames_x']}x{info['frames_y']} frames, "
        f"{info['palette_count']} palette entries, {info['bytes']} bytes"
    )
    return 0


if __name__ == "__main__":
    raise SystemExit(main(sys.argv))
