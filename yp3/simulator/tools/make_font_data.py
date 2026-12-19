#!/usr/bin/env python3
"""Generate the simulator's small bitmap-font tables.

ASCII glyphs are rasterized from Liberation Mono Regular and the Japanese
subset from Noto Sans CJK Regular.  This is a build-time tool only; the
generated C table is what the portable core uses.  See
THIRD_PARTY_NOTICES.md for the font licences.
"""

from pathlib import Path
from PIL import Image, ImageDraw, ImageFont

ROOT = Path(__file__).resolve().parents[1]
ASCII_FONT = "/usr/share/fonts/truetype/liberation/LiberationMono-Regular.ttf"
CJK_FONT = "/usr/share/fonts/opentype/noto/NotoSansCJK-Regular.ttc"

JAPANESE = (
    "ほしくずのうた夜空星屑月明かり青鳥夢続桜雨上風光影旅歌音海山川森街朝夕"
    "春夏秋冬愛心希望未来過去現在物語旋律電子少年少女王国城剣魔法冒険世界時間"
    "記憶約束涙笑顔永遠一瞬始終音色旋風雷炎氷雪花太陽地球宇宙銀河彗星流星星座"
    "神話伝説英雄勇者魔王姫騎士龍虎狼猫犬兎魚蝶蜂花束手紙写真映画音楽演奏舞台"
    "幕開閉扉鍵宝箱地図羅針盤方位北南東西中央左右前後上下内外高低大小長短明暗"
    "強弱速遅新古若老男女父母兄弟姉妹友達先生学生学校教室図書館駅港空港列車船"
    "飛行機自転車自動車電話時計眼鏡帽子靴鞄傘鍵盤弦笛太鼓鐘鈴声響静寂騒音歓声"
    "拍手喝采勝利敗北挑戦訓練修行成長進化変身覚醒解放封印結界呪文陣召喚精霊"
    "妖精天使悪魔神獣聖盾鎧兜弓矢槍斧杖短長大双銃砲弾薬回復毒麻痺眠混乱石化"
    "即死蘇生治癒防御攻撃回避命中会心必殺奥義連携合体分身幻影"
)


def rasterize(font, char, width, height, offset, threshold):
    image = Image.new("L", (width, height), 0)
    draw = ImageDraw.Draw(image)
    draw.text(offset, char, font=font, fill=255)
    rows = []
    for y in range(height):
        value = 0
        for x in range(width):
            if image.getpixel((x, y)) > threshold:
                value |= 1 << (7 - x)
        rows.append(value)
    return rows


def rasterize_downscaled(font, char, width, height, threshold):
    """Render large, then box-downscale; direct 8px CJK rasterization
    turns dense kanji into blobs, while this keeps the main strokes."""
    big = Image.new("L", (64, 64), 0)
    draw = ImageDraw.Draw(big)
    draw.text((4, 0), char, font=font, fill=255)
    small = big.resize((width, height), Image.BOX)
    rows = []
    for y in range(height):
        value = 0
        for x in range(width):
            if small.getpixel((x, y)) > threshold:
                value |= 1 << (7 - x)
        rows.append(value)
    return rows


def main():
    ascii_font = ImageFont.truetype(ASCII_FONT, 9)
    cjk_font = ImageFont.truetype(CJK_FONT, 56, index=0)

    unique_japanese = "".join(dict.fromkeys(JAPANESE))
    out = ROOT / "src" / "font_data.inc"
    with out.open("w", encoding="utf-8") as f:
        f.write("/* Generated bitmap glyphs. ASCII: Liberation Mono Regular.\n")
        f.write("   Japanese subset: Noto Sans CJK Regular.\n")
        f.write("   See THIRD_PARTY_NOTICES.md. Regenerate with\n")
        f.write("   tools/make_font_data.py. */\n")
        f.write("static const uint8_t font_ascii[95][8] = {\n")
        for code in range(32, 127):
            rows = rasterize(ascii_font, chr(code), 6, 8, (0, -1), 90)
            label = chr(code) if chr(code) not in "*/\\" else ""
            f.write("    {" + ", ".join(f"0x{v:02x}" for v in rows) + f"}}, /* {code} {label} */\n")
        f.write("};\n\n")
        f.write("typedef struct { uint32_t codepoint; uint8_t rows[8]; } FontGlyph;\n")
        f.write("static const FontGlyph font_japanese[] = {\n")
        for char in unique_japanese:
            rows = rasterize_downscaled(cjk_font, char, 8, 8, 100)
            f.write(
                "    {0x%04x, {" % ord(char)
                + ", ".join(f"0x{v:02x}" for v in rows)
                + "}}, /* " + char + " */\n"
            )
        f.write("};\n")
    print(f"wrote {out}: 95 ASCII + {len(unique_japanese)} Japanese glyphs")


if __name__ == "__main__":
    main()
