// kernel/gfont.h - 안티앨리어싱 비트맵 폰트 (8비트 알파 커버리지)
// 고정폭(터미널용 JetBrains Mono)과 프로포셔널(UI 용 Inter) 두 종류를 같은 구조체로 다룬다.
// 문자 범위는 ASCII 뿐이다 (한글 글리프는 없다).
#ifndef TERRAOS_GFONT_H
#define TERRAOS_GFONT_H

#include <stdint.h>

// 프로포셔널 폰트의 글리프 하나 (비트맵은 잉크 영역만 잘라서 저장)
typedef struct {
    uint32_t off;        // gfont_t.pbits 안의 오프셋
    uint8_t  w, h;       // 비트맵 크기
    int8_t   xo, yo;     // 펜 위치(왼쪽, 베이스라인) 기준 비트맵 왼쪽 위 오프셋
    uint16_t adv16;      // 전진폭 (1/16 픽셀)
} gglyph_t;

typedef struct {
    int cw, ch;          // 고정폭: 셀 크기. 프로포셔널: cw == 0, ch == 줄 높이
    int baseline;        // 셀(줄) 맨 위에서 베이스라인까지
    int first, last;     // 포함 문자 범위
    const uint8_t* bits; // 고정폭: (last-first+1) 개 글리프, 글리프당 cw*ch 바이트
    const gglyph_t* glyphs; // 프로포셔널이면 글리프 표, 고정폭이면 0
    const uint8_t* pbits;   // 프로포셔널 비트맵 덩어리
} gfont_t;

// 터미널 (고정폭, JetBrains Mono)
extern const gfont_t gfont_16;
// UI (프로포셔널, Inter)
extern const gfont_t gfont_cap12;    // 12px Medium  - 라벨/칩
extern const gfont_t gfont_body15;   // 15px Regular - 본문
extern const gfont_t gfont_bodym15;  // 15px Medium  - 강조 본문
extern const gfont_t gfont_title20;  // 20px Medium  - 모노그램/제목
extern const gfont_t gfont_light40;  // 40px Light   - 제품명/큰 숫자 (탭룰러 숫자)
extern const gfont_t gfont_clock112; // 112px ExtraLight - 시계 (숫자와 ':' 만)

#endif
