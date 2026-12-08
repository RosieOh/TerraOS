// kernel/theme.h - terraOS 테마 (FRIDAY 스타일 홀로그램 HUD)
// 색상/글리프를 한 곳에서 정의한다. 테마를 바꾸려면 이 파일만 수정하면 된다.
#ifndef TERRAOS_THEME_H
#define TERRAOS_THEME_H

// --- VGA 16색 팔레트 -------------------------------------------------------
#define VGA_BLACK         0x00
#define VGA_BLUE          0x01
#define VGA_GREEN         0x02
#define VGA_CYAN          0x03
#define VGA_RED           0x04
#define VGA_MAGENTA       0x05
#define VGA_BROWN         0x06
#define VGA_LIGHT_GRAY    0x07
#define VGA_DARK_GRAY     0x08
#define VGA_LIGHT_BLUE    0x09
#define VGA_LIGHT_GREEN   0x0A
#define VGA_LIGHT_CYAN    0x0B
#define VGA_LIGHT_RED     0x0C
#define VGA_LIGHT_MAGENTA 0x0D
#define VGA_YELLOW        0x0E
#define VGA_WHITE         0x0F

// --- 테마 역할별 색 (전경색) -------------------------------------------------
#define THEME_BG          VGA_BLACK        // 배경: 항상 검정
#define THEME_FRAME       VGA_LIGHT_CYAN   // 프레임 / 제목
#define THEME_DIM         VGA_CYAN         // 보조 텍스트
#define THEME_VALUE       VGA_WHITE        // 값 / 본문
#define THEME_INACTIVE    VGA_DARK_GRAY    // 비활성
#define THEME_WARN        VGA_LIGHT_RED    // 경고/오류 전용

// --- 속성 바이트 (배경<<4 | 전경) --------------------------------------------
#define THEME_ATTR(fg)    ((unsigned char)(((THEME_BG) << 4) | ((fg) & 0x0F)))
#define ATTR_FRAME        THEME_ATTR(THEME_FRAME)
#define ATTR_DIM          THEME_ATTR(THEME_DIM)
#define ATTR_VALUE        THEME_ATTR(THEME_VALUE)
#define ATTR_INACTIVE     THEME_ATTR(THEME_INACTIVE)
#define ATTR_WARN         THEME_ATTR(THEME_WARN)
#define ATTR_TEXT         ATTR_VALUE       // 셸 기본 텍스트

// --- CP437 글리프 (QEMU/VGA BIOS 폰트에 모두 존재) ------------------------------
#define GL_DH     '\xCD'   // ═
#define GL_DV     '\xBA'   // ║
#define GL_DTL    '\xC9'   // ╔
#define GL_DTR    '\xBB'   // ╗
#define GL_DBL    '\xC8'   // ╚
#define GL_DBR    '\xBC'   // ╝
#define GL_SH     '\xC4'   // ─
#define GL_SV     '\xB3'   // │
#define GL_STL    '\xDA'   // ┌
#define GL_STR    '\xBF'   // ┐
#define GL_SBL    '\xC0'   // └
#define GL_SBR    '\xD9'   // ┘
#define GL_SLT    '\xC3'   // ├
#define GL_SRT    '\xB4'   // ┤
#define GL_BLOCK  '\xDB'   // █
#define GL_SHADE  '\xB0'   // ░
#define GL_DIAMOND '\x04'  // ♦ 모서리 포인트
#define GL_PROMPT '\x10'   // ► 프롬프트
#define GL_DOT    '\xFA'   // · 중간점
#define GL_BULLET '\xFE'   // ■

#endif
