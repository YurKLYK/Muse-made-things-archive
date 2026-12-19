from pathlib import Path
import struct
from collections import Counter

project = Path(__file__).resolve().parents[1]
font = project / "assets/fonts/misaki_gothic.bdf"
sprite = project / "assets/sprites/noctis.ysp"

glyphs = {}
ascent = None
bitmap = False
for line in font.read_text(encoding="ascii").splitlines():
    if not line:
        continue
    key, *arguments = line.split()
    if key == "FONT_ASCENT":
        ascent = int(arguments[0])
    elif key == "STARTCHAR":
        rows = []
        bitmap = False
    elif key == "ENCODING":
        code = int(arguments[0])
    elif key == "BBX":
        box = tuple(map(int, arguments))
    elif key == "BITMAP":
        bitmap = True
    elif key == "ENDCHAR":
        if 128 <= code <= 0xffff:
            assert code not in glyphs and box[0] <= 8 and len(rows) <= 8
            glyphs[code] = box, rows
        bitmap = False
    elif bitmap:
        rows.append(int(key, 16))
assert ascent == 6 and glyphs

bounds = [box for box, count in Counter(box for box, _ in glyphs.values()).most_common()]
assert len(bounds) <= 256
indices = {box: index for index, box in enumerate(bounds)}
with (project / "device/font_asset.inc").open("w", newline="\n", encoding="ascii") as out:
    print("/* Generated from the reference Misaki BDF. */", file=out)
    print("static const int8_t boxes[][4] = {", file=out)
    for box in bounds:
        print("    {" + ", ".join(map(str, box)) + "},", file=out)
    print("};", file=out)
    print("static const uint8_t glyph_records[][11] = {", file=out)
    for code, (box, rows) in sorted(glyphs.items()):
        values = [code & 255, code >> 8, indices[box], *rows]
        print("    {" + ", ".join(f"0x{v:02x}" for v in values) + "},", file=out)
    print("};", file=out)

data = sprite.read_bytes()
magic, width, height, frames_x, frames_y, count, transparent = struct.unpack_from("<4s4H2B", data)
assert magic == b"YSP1" and count <= 64
palette = struct.unpack_from(f"<{count}H", data, 16)
pixels = data[16 + 2 * count:]
assert len(pixels) == width * height * frames_x * frames_y
with (project / "device/sprite_asset.c").open("w", newline="\n", encoding="ascii") as out:
    print('/* Generated from the reference Noctis sprite sheet. */', file=out)
    print('#include "materia_device.h"\n#include <string.h>', file=out)
    print('#ifndef MATERIA_DEVICE', file=out)
    print('static const uint8_t pixels[] = {', file=out)
    for offset in range(0, len(pixels), 24):
        print('    ' + ', '.join(map(str, pixels[offset:offset+24])) + ',', file=out)
    print('};', file=out)
    print('static const uint16_t palette[] = {' + ', '.join(map(str, palette)) + '};', file=out)
    print('#else', file=out)
    words = []
    offsets = []
    sheet_width = width * frames_x
    for frame_y in range(frames_y):
        for frame_x in range(frames_x):
            for row in range(height):
                offsets.append(len(words))
                base = (frame_y * height + row) * sheet_width + frame_x * width
                col = 0
                while col < width:
                    if pixels[base + col] == transparent:
                        col += 1
                        continue
                    first = col
                    while col < width and pixels[base + col] != transparent:
                        col += 1
                    words.append((first << 8) | (col - first))
                    for pixel in pixels[base + first:base + col]:
                        color = palette[pixel]
                        words.append(((color & 255) << 8) | (color >> 8))
    offsets.append(len(words))
    assert len(words) < 65536
    print("static const uint16_t row_offsets[] = {", file=out)
    for offset in range(0, len(offsets), 16):
        print("    " + ", ".join(map(str, offsets[offset:offset+16])) + ",", file=out)
    print("};", file=out)
    print("static const uint16_t span_words[] = {", file=out)
    for offset in range(0, len(words), 16):
        print("    " + ", ".join(map(str, words[offset:offset+16])) + ",", file=out)
    print("};", file=out)
    print('#endif', file=out)
    print(f"""
void materia_embedded_sprite(Yp3SpriteSheet *sheet)
{{
    *sheet = (Yp3SpriteSheet){{
        .frame_w = {width}, .frame_h = {height}, .frames_x = {frames_x}, .frames_y = {frames_y},
        .palette_count = {count}, .transparent_index = {transparent},
#ifdef MATERIA_DEVICE
        .row_offsets = row_offsets, .span_words = span_words,
#else
        .pixels = (uint8_t *)pixels, .pixel_bytes = sizeof(pixels),
#endif
    }};
#ifndef MATERIA_DEVICE
    memcpy(sheet->palette, palette, sizeof(palette));
#endif
}}

void yp3_sprite_free(Yp3SpriteSheet *sheet)
{{
    memset(sheet, 0, sizeof(*sheet));
}}
""", file=out)

