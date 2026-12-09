#!/usr/bin/env python3
"""gen_font.py - TTF 를 8비트 알파(안티앨리어싱) 비트맵 C 배열로 변환한다.

빌드 시점 전용 도구(Pillow 필요). 결과물 kernel/gfont_data.c 는 저장소에 커밋되어 있으므로
일반 빌드에는 Pillow 도, 폰트 파일도 필요 없다.

사용법:  python3 tools/gen_font.py JetBrainsMono-Regular.ttf > kernel/gfont_data.c
폰트: JetBrains Mono (SIL OFL 1.1) - third_party/JetBrainsMono-OFL.txt, THIRD_PARTY.md 참고
"""
import sys
from PIL import Image, ImageDraw, ImageFont

FIRST, LAST = 32, 126
# (이름, 픽셀 크기, 셀 너비, 셀 높이, 베이스라인 y) - 터미널 전용 고정폭 한 가지 크기
SIZES = [("16", 16, 10, 20, 15)]


def render(font, ch, cw, chh, base):
    img = Image.new("L", (cw, chh), 0)
    d = ImageDraw.Draw(img)
    d.text((0, base), ch, font=font, fill=255, anchor="ls")
    return list(img.getdata())


def main():
    path = sys.argv[1]
    out = ["// kernel/gfont_data.c - 자동 생성 파일 (tools/gen_font.py). 직접 수정하지 마세요.",
           "// 폰트: JetBrains Mono Regular, Copyright 2020 The JetBrains Mono Project Authors,",
           "// SIL Open Font License 1.1 (third_party/JetBrainsMono-OFL.txt)",
           "// 각 글리프는 셀(cw x ch) 전체의 8비트 알파 커버리지이다. 문자 범위: 0x20 ~ 0x7E",
           '#include <stdint.h>', '#include "gfont.h"', ""]
    for name, px, cw, chh, base in SIZES:
        font = ImageFont.truetype(path, px)
        out.append(f"static const uint8_t font{name}_bits[{LAST - FIRST + 1}][{cw * chh}] = {{")
        for code in range(FIRST, LAST + 1):
            data = render(font, chr(code), cw, chh, base)
            out.append("    {" + ",".join(str(v) for v in data) + "},")
        out.append("};")
        out.append(f"const gfont_t gfont_{name} = {{ {cw}, {chh}, {base}, {FIRST}, {LAST}, "
                   f"(const uint8_t*)font{name}_bits, 0, 0 }};")
        out.append("")
    print("\n".join(out))


if __name__ == "__main__":
    main()
