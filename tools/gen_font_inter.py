#!/usr/bin/env python3
"""gen_font_inter.py - Inter(가변 TTF)를 프로포셔널 8비트 알파 비트맵 C 배열로 변환한다.

빌드 시점 전용 도구(Pillow 필요, FreeType 가변 폰트 지원). 결과물 kernel/gfont_inter.c 는 저장소에
커밋되어 있으므로 일반 빌드에는 Pillow 도 폰트 파일도 필요 없다.

사용법:  python3 tools/gen_font_inter.py "Inter[opsz,wght].ttf" > kernel/gfont_inter.c
폰트: Inter (SIL OFL 1.1) - third_party/Inter-OFL.txt, THIRD_PARTY.md 참고
문자 범위는 ASCII(0x20~0x7E) 뿐이다. 한글 등은 포함하지 않는다.
"""
import sys
from PIL import Image, ImageDraw, ImageFont

FIRST, LAST = 32, 126
ASCII = [chr(c) for c in range(FIRST, LAST + 1)]
DIGITS = "0123456789"
# (심볼, 픽셀 크기, 가중치, 포함 문자, 숫자 폭 고정(tabular))
FONTS = [
    ("cap12",   12, 500, ASCII, False),   # 작은 라벨/칩/캡션 (Medium)
    ("body15",  15, 400, ASCII, False),   # 본문 (Regular)
    ("bodym15", 15, 500, ASCII, False),   # 강조 본문 (Medium)
    ("title20", 20, 500, ASCII, False),   # 모노그램/카드 제목 (Medium)
    ("light40", 40, 300, ASCII, True),    # 제품명/큰 숫자 (Light)
    ("clock112", 112, 200, list(DIGITS + ": "), True),  # 홈 시계 (ExtraLight, 숫자/콜론 전용)
]
PAD = 4


def build(path, name, px, wght, chars, tabular):
    font = ImageFont.truetype(path, px)
    font.set_variation_by_axes([min(max(px, 14), 32), wght])
    asc, desc = font.getmetrics()
    line = asc + desc
    digit_adv = max(font.getlength(d) for d in DIGITS) if tabular else 0
    blob, glyphs = bytearray(), []
    for code in range(FIRST, LAST + 1):
        ch = chr(code)
        adv = font.getlength(ch)
        if tabular and ch in DIGITS:
            adv = digit_adv
        if ch not in chars:
            glyphs.append((0, 0, 0, 0, 0, int(round(adv * 16)) if ch == " " else 0))
            continue
        w = int(adv) + 2 * px + 2 * PAD
        img = Image.new("L", (w, line + 2 * PAD + px), 0)
        ox = PAD + px // 2
        d = ImageDraw.Draw(img)
        dx = 0
        if tabular and ch in DIGITS:   # 가로 가운데 정렬
            dx = (digit_adv - font.getlength(ch)) / 2
        d.text((ox + dx, PAD + asc), ch, font=font, fill=255, anchor="ls")
        bb = img.getbbox()
        if not bb:
            glyphs.append((0, 0, 0, 0, 0, int(round(adv * 16))))
            continue
        crop = img.crop(bb)
        glyphs.append((len(blob), crop.width, crop.height, bb[0] - ox, bb[1] - (PAD + asc), int(round(adv * 16))))
        blob.extend(crop.getdata())
    return asc, line, glyphs, blob


def main():
    path = sys.argv[1]
    out = ["// kernel/gfont_inter.c - 자동 생성 파일 (tools/gen_font_inter.py). 직접 수정하지 마세요.",
           "// 폰트: Inter, Copyright 2020 The Inter Project Authors (https://github.com/rsms/inter),",
           "// SIL Open Font License 1.1 (third_party/Inter-OFL.txt)",
           "// 프로포셔널 폰트: 글리프마다 {오프셋, 폭, 높이, x/y 오프셋(베이스라인 기준), 전진폭(1/16 px)}.",
           "// 문자 범위: ASCII 0x20 ~ 0x7E 뿐이다 (한글 글리프 없음).",
           '#include <stdint.h>', '#include "gfont.h"', ""]
    for name, px, wght, chars, tab in FONTS:
        asc, line, glyphs, blob = build(path, name, px, wght, chars, tab)
        out.append(f"static const uint8_t {name}_bits[{max(len(blob), 1)}] = {{")
        for i in range(0, len(blob), 32):
            out.append("    " + ",".join(str(v) for v in blob[i:i + 32]) + ",")
        if not blob:
            out.append("    0")
        out.append("};")
        out.append(f"static const gglyph_t {name}_glyphs[{LAST - FIRST + 1}] = {{")
        for g in glyphs:
            out.append("    {%d,%d,%d,%d,%d,%d}," % g)
        out.append("};")
        out.append(f"const gfont_t gfont_{name} = {{ 0, {line}, {asc}, {FIRST}, {LAST}, 0, {name}_glyphs, {name}_bits }};")
        out.append("")
    print("\n".join(out))


if __name__ == "__main__":
    main()
