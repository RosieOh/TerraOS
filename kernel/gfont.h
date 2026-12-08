// kernel/gfont.h - 안티앨리어싱 비트맵 폰트 (8비트 알파 커버리지)
#ifndef TERRAOS_GFONT_H
#define TERRAOS_GFONT_H

#include <stdint.h>

typedef struct {
    int cw, ch;          // 셀 크기 (고정폭)
    int baseline;        // 셀 맨 위에서 베이스라인까지
    int first, last;     // 포함 문자 범위
    const uint8_t* bits; // (last-first+1) 개 글리프, 글리프당 cw*ch 바이트
} gfont_t;

extern const gfont_t gfont_16;   // 본문/터미널
extern const gfont_t gfont_24;   // 제목/큰 숫자

#endif
