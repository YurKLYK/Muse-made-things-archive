#!/usr/bin/env python3
"""Generate original demo WAVs and the placeholder character sprite.

The melodies are tiny original chiptune loops written for this
prototype.  The sprite is an original spiky-haired traveller used only
to verify animation; replace it with your own Noctis pixel art through
tools/png2sprite.py.
"""

import math
import struct
from pathlib import Path

from PIL import Image, ImageDraw

from png2sprite import convert

ROOT = Path(__file__).resolve().parents[1]
SAMPLE_RATE = 16000
DURATION_SECONDS = 12

NOTE = {
    "C4": 261.63, "D4": 293.66, "E4": 329.63, "F4": 349.23,
    "G4": 392.00, "A4": 440.00, "B4": 493.88, "C5": 523.25,
    "D5": 587.33, "E5": 659.25, "G5": 783.99, "A5": 880.00,
    "C3": 130.81, "D3": 146.83, "E3": 164.81, "F3": 174.61,
    "G3": 196.00, "A3": 220.00, "B3": 246.94, "C4b": 261.63,
}

SONGS = [
    ("01_hoshikuzu.wav", "ほしくずのうた", "MUSE ORCHESTRA", "NIGHT FIELD",
     ["E5", "D5", "C5", "G4", "A4", "C5", "D5", "E5",
      "G5", "E5", "D5", "C5", "D5", "B4", "C5", None],
     ["C3", "G3", "A3", "G3"]),
    ("02_yozora.wav", "夜空の旋律", "MUSE ORCHESTRA", "NIGHT FIELD",
     ["A4", "C5", "E5", "D5", "C5", "A4", "G4", "A4",
      "F4", "A4", "C5", "B4", "A4", "G4", "E4", None],
     ["A3", "E3", "F3", "G3"]),
    ("03_tsukiakari.wav", "月明かりの旅", "PIXEL STRINGS", "NIGHT FIELD",
     ["G4", "A4", "B4", "D5", "B4", "A4", "G4", "E4",
      "G4", "A4", "C5", "B4", "A4", "G4", "D4", None],
     ["G3", "D3", "E3", "D3"]),
    ("04_aoitori.wav", "青い鳥", "PIXEL STRINGS", "SKY WINDOW",
     ["C5", "E5", "G5", "E5", "A5", "G5", "E5", "D5",
      "C5", "D5", "E5", "G4", "A4", "B4", "C5", None],
     ["C3", "G3", "F3", "G3"]),
    ("05_sakura.wav", "桜の夢", "MUSE ORCHESTRA", "SKY WINDOW",
     ["E4", "G4", "A4", "C5", "B4", "A4", "G4", "E4",
      "D4", "E4", "G4", "A4", "G4", "E4", "D4", None],
     ["A3", "E3", "D3", "E3"]),
]


def chunk(tag, payload):
    padding = b"\0" if len(payload) & 1 else b""
    return tag + struct.pack("<I", len(payload)) + payload + padding


def info_chunk(title, artist, album):
    def text_chunk(tag, value):
        return chunk(tag, value.encode("utf-8") + b"\0")

    payload = b"INFO"
    payload += text_chunk(b"INAM", title)
    payload += text_chunk(b"IART", artist)
    payload += text_chunk(b"IPRD", album)
    return chunk(b"LIST", payload)


def render_song(melody, bass):
    total = SAMPLE_RATE * DURATION_SECONDS
    step = total // 16
    samples = []
    for i in range(total):
        index = min(15, i // step)
        local = (i % step) / step
        envelope = min(1.0, local * 12) * (1.0 - 0.55 * local)
        value = 0.0
        note = melody[index]
        if note:
            freq = NOTE[note]
            phase = 2 * math.pi * freq * i / SAMPLE_RATE
            # Triangle-ish lead plus a quiet square harmonic.
            triangle = 2 * abs(2 * ((freq * i / SAMPLE_RATE) % 1) - 1) - 1
            value += 0.42 * envelope * triangle
            value += 0.10 * envelope * (1 if math.sin(phase * 2) >= 0 else -1)
        bass_note = bass[(index // 4) % len(bass)]
        bass_freq = NOTE[bass_note]
        value += 0.20 * math.sin(2 * math.pi * bass_freq * i / SAMPLE_RATE)
        # Gentle arpeggio sparkle on eighth notes.
        if index % 2 == 0 and note:
            arp_freq = NOTE[note] * 2
            value += 0.05 * envelope * math.sin(
                2 * math.pi * arp_freq * i / SAMPLE_RATE
            )
        value = max(-0.92, min(0.92, value))
        samples.append(int(value * 32767))
    return struct.pack("<%dh" % len(samples), *samples)


def write_wav(path, title, artist, album, melody, bass):
    pcm = render_song(melody, bass)
    fmt = struct.pack(
        "<HHIIHH", 1, 1, SAMPLE_RATE, SAMPLE_RATE * 2, 2, 16
    )
    body = b"WAVE" + chunk(b"fmt ", fmt)
    body += info_chunk(title, artist, album)
    body += chunk(b"data", pcm)
    path.write_bytes(b"RIFF" + struct.pack("<I", len(body)) + body)


# Colours for the placeholder traveller.
HAIR = (248, 216, 88, 255)
HAIR_DARK = (216, 160, 48, 255)
SKIN = (248, 200, 160, 255)
OUTFIT = (40, 48, 80, 255)
OUTFIT_DARK = (24, 32, 56, 255)
SILVER = (200, 208, 224, 255)
STEEL = (160, 176, 200, 255)
BROWN = (104, 72, 48, 255)
BLACK = (16, 20, 32, 255)
CYAN = (80, 200, 232, 255)


def draw_character(draw, ox, oy, direction, frame):
    """Draw one 32x32 frame. direction: 0 down, 1 left, 2 right, 3 up."""
    leg_phase = [0, 1, 0, -1][frame]
    arm_phase = [0, -1, 0, 1][frame]
    bob = 1 if frame in (1, 3) else 0
    oy += bob

    # Large sword on the back, visible in every direction.
    if direction in (0, 3):
        draw.polygon(
            [(ox + 23, oy + 3), (ox + 28, oy + 8), (ox + 18, oy + 24),
             (ox + 14, oy + 20)],
            fill=STEEL, outline=BLACK,
        )
        draw.rectangle([ox + 13, oy + 19, ox + 17, oy + 23], fill=BROWN)
    else:
        side = 1 if direction == 2 else -1
        x = ox + (23 if side > 0 else 5)
        draw.polygon(
            [(x, oy + 4), (x + 4 * side, oy + 8), (x + 2 * side, oy + 25),
             (x - 2 * side, oy + 22)],
            fill=STEEL, outline=BLACK,
        )

    # Legs and boots.
    if direction in (0, 3):
        draw.rectangle([ox + 11, oy + 23, ox + 14, oy + 29 + leg_phase], fill=OUTFIT_DARK)
        draw.rectangle([ox + 18, oy + 23, ox + 21, oy + 29 - leg_phase], fill=OUTFIT_DARK)
        draw.rectangle([ox + 10, oy + 29 + leg_phase, ox + 15, oy + 31 + leg_phase], fill=BROWN)
        draw.rectangle([ox + 17, oy + 29 - leg_phase, ox + 22, oy + 31 - leg_phase], fill=BROWN)
    else:
        draw.rectangle([ox + 12, oy + 23, ox + 15, oy + 29 + leg_phase], fill=OUTFIT_DARK)
        draw.rectangle([ox + 17, oy + 23, ox + 20, oy + 29 - leg_phase], fill=OUTFIT)
        draw.rectangle([ox + 11, oy + 29 + leg_phase, ox + 16, oy + 31 + leg_phase], fill=BROWN)
        draw.rectangle([ox + 16, oy + 29 - leg_phase, ox + 22, oy + 31 - leg_phase], fill=BROWN)

    # Torso, belt and shoulder guard.
    draw.rectangle([ox + 10, oy + 14, ox + 22, oy + 24], fill=OUTFIT, outline=BLACK)
    draw.rectangle([ox + 10, oy + 21, ox + 22, oy + 23], fill=BROWN)
    draw.rectangle([ox + 15, oy + 21, ox + 17, oy + 23], fill=SILVER)
    draw.ellipse([ox + 8, oy + 13, ox + 15, oy + 18], fill=SILVER, outline=BLACK)
    draw.point((ox + 11, oy + 15), fill=CYAN)

    # Arms swing opposite the legs.
    draw.rectangle([ox + 7, oy + 15 + arm_phase, ox + 10, oy + 22 + arm_phase],
                   fill=OUTFIT_DARK)
    draw.rectangle([ox + 22, oy + 15 - arm_phase, ox + 25, oy + 22 - arm_phase],
                   fill=OUTFIT_DARK)
    draw.rectangle([ox + 7, oy + 22 + arm_phase, ox + 10, oy + 24 + arm_phase], fill=SKIN)
    draw.rectangle([ox + 22, oy + 22 - arm_phase, ox + 25, oy + 24 - arm_phase], fill=SKIN)

    # Head and spiky hair.
    if direction == 3:
        draw.rectangle([ox + 11, oy + 6, ox + 21, oy + 15], fill=HAIR_DARK)
    else:
        draw.rectangle([ox + 11, oy + 6, ox + 21, oy + 15], fill=SKIN)
    spikes = [
        [(10, 8), (7, 1), (13, 5)],
        [(13, 6), (13, 0), (17, 5)],
        [(17, 5), (21, 0), (22, 7)],
        [(20, 7), (26, 3), (23, 10)],
        [(11, 8), (8, 4), (13, 10)],
    ]
    for spike in spikes:
        draw.polygon([(ox + x, oy + y) for x, y in spike], fill=HAIR, outline=HAIR_DARK)
    draw.rectangle([ox + 10, oy + 5, ox + 22, oy + 8], fill=HAIR)

    if direction == 0:
        draw.rectangle([ox + 13, oy + 11, ox + 14, oy + 12], fill=CYAN)
        draw.rectangle([ox + 18, oy + 11, ox + 19, oy + 12], fill=CYAN)
        draw.line([ox + 15, oy + 14, ox + 17, oy + 14], fill=BROWN)
    elif direction == 1:
        draw.rectangle([ox + 14, oy + 8, ox + 22, oy + 15], fill=HAIR)
        draw.rectangle([ox + 12, oy + 11, ox + 13, oy + 12], fill=CYAN)
    elif direction == 2:
        draw.rectangle([ox + 10, oy + 8, ox + 18, oy + 15], fill=HAIR)
        draw.rectangle([ox + 19, oy + 11, ox + 20, oy + 12], fill=CYAN)


def make_sprite():
    sheet = Image.new("RGBA", (128, 128), (0, 0, 0, 0))
    draw = ImageDraw.Draw(sheet)
    for direction in range(4):
        for frame in range(4):
            draw_character(draw, frame * 32, direction * 32, direction, frame)
    png = ROOT / "assets" / "sprites" / "cloud_placeholder.png"
    ysp = ROOT / "assets" / "sprites" / "cloud_placeholder.ysp"
    png.parent.mkdir(parents=True, exist_ok=True)
    sheet.save(png)
    info = convert(png, ysp, 32, 32)
    print(f"sprite: {png.name} -> {ysp.name} ({info['bytes']} bytes)")


def main():
    demo_dir = ROOT / "assets" / "demo"
    demo_dir.mkdir(parents=True, exist_ok=True)
    for filename, title, artist, album, melody, bass in SONGS:
        write_wav(demo_dir / filename, title, artist, album, melody, bass)
        print(f"demo: {filename} ({title})")
    make_sprite()


if __name__ == "__main__":
    main()
