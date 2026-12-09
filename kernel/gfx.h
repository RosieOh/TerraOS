// kernel/gfx.h - 선형 프레임버퍼 소프트웨어 렌더러 (32bpp, 더블 버퍼링, 정수/고정소수점 전용)
// 색상은 0x00RRGGBB, 알파는 0(투명)~255(불투명).
#ifndef TERRAOS_GFX_H
#define TERRAOS_GFX_H

#include <stdint.h>
#include "gfont.h"

#define GFX_RGB(r, g, b) ((uint32_t)(((r) << 16) | ((g) << 8) | (b)))

// --- 초기화 -------------------------------------------------------------------
// Multiboot 정보에서 프레임버퍼를 찾아 백버퍼를 준비한다. 사용 가능하면 1, 아니면 0(텍스트 모드 유지).
int      gfx_init(uint32_t multiboot_info_addr);
int      gfx_available(void);
int      gfx_width(void);
int      gfx_height(void);
uint32_t gfx_ram_kb(void);               // Multiboot 가 알려준 RAM (KiB)
// paging.c 가 프레임버퍼 영역을 매핑할 때 사용 (사용 불가면 size == 0)
uint32_t gfx_fb_phys(void);
uint32_t gfx_fb_size(void);
// 백버퍼/배경 레이어가 놓이는 예약 물리 영역 (프레임 할당자/힙과 겹치지 않음)
#define GFX_RESERVED_BASE 0x02000000u    // 32 MiB (16 MiB 부근은 유저 ELF 로드 영역이라 피한다)

// --- 버퍼 ---------------------------------------------------------------------
uint32_t* gfx_backbuffer(void);
void gfx_present(void);                  // 백버퍼 전체를 프레임버퍼로 복사
void gfx_clear(uint32_t color);
// 부분 갱신: 사각형만 프레임버퍼로 복사 / 배경 레이어에서 복원
void gfx_present_rect(int x, int y, int w, int h);
void gfx_restore_background_rect(int x, int y, int w, int h);

// --- 클립 사각형 (모든 그리기 함수에 적용) ----------------------------------------------
void gfx_clip_reset(void);                          // 화면 전체
void gfx_clip_set(int x, int y, int w, int h);      // 화면 안쪽으로 잘라 설정
void gfx_clip_get(int r[4]);                        // x, y, w, h
void gfx_clip_intersect(int x, int y, int w, int h);
int  gfx_clip_hits(int x, int y, int w, int h);
void gfx_save_background(void);          // 현재 백버퍼를 배경 레이어로 저장
void gfx_restore_background(void);       // 배경 레이어를 백버퍼로 복사 (매 프레임 시작)

// --- 기본 도형 ----------------------------------------------------------------
void gfx_put_pixel(int x, int y, uint32_t color);
void gfx_blend_pixel(int x, int y, uint32_t color, uint32_t alpha);
void gfx_fill_rect(int x, int y, int w, int h, uint32_t color);
void gfx_fill_rect_a(int x, int y, int w, int h, uint32_t color, uint32_t alpha);
void gfx_vgradient(int x, int y, int w, int h, uint32_t top, uint32_t bottom);
void gfx_hgradient(int x, int y, int w, int h, uint32_t left, uint32_t right);
void gfx_line(int x0, int y0, int x1, int y1, uint32_t color, uint32_t alpha);   // 안티앨리어싱(Wu)

// 둥근 사각형 (모서리 안티앨리어싱). 세로 그라데이션 색/알파.
void gfx_fill_rrect(int x, int y, int w, int h, int r, uint32_t color, uint32_t alpha);
void gfx_fill_rrect_v(int x, int y, int w, int h, int r,
                      uint32_t c0, uint32_t c1, uint32_t a0, uint32_t a1);
void gfx_stroke_rrect(int x, int y, int w, int h, int r, int thick, uint32_t color, uint32_t alpha);

// 부드러운 그림자/글로우: (x,y,w,h) 사각형을 (dx,dy) 만큼 옮겨 blur 반경으로 번지게 그린다.
// 원래 사각형 안쪽(둥근 모서리 r)은 칠하지 않는다 (반투명 패널 아래로 비치지 않게).
void gfx_shadow(int x, int y, int w, int h, int r, int blur, int dx, int dy,
                uint32_t color, uint32_t alpha);

// 호(링) - 12시 방향이 0도, 시계방향. 각도는 1/1024 바퀴 단위가 아니라 도(degree) 단위.
void gfx_arc(int cx, int cy, int radius, int thick, int start_deg, int sweep_deg,
             uint32_t color, uint32_t alpha);
void gfx_disc(int cx, int cy, int radius, uint32_t color, uint32_t alpha);

// --- 텍스트 -------------------------------------------------------------------
int  gfx_text_width(const gfont_t* f, const char* s, int spacing);
// 글자 사이 spacing 픽셀 추가. 출력 끝 x 좌표 반환.
int  gfx_text(const gfont_t* f, int x, int y, const char* s, uint32_t color, uint32_t alpha, int spacing);
void gfx_glyph(const gfont_t* f, int x, int y, int ch, uint32_t color, uint32_t alpha);
// 글로우 텍스트: 얇은 번짐을 먼저 그린다.
int  gfx_text_glow(const gfont_t* f, int x, int y, const char* s, uint32_t color, uint32_t glow,
                   uint32_t alpha, int spacing);

// --- 수학 / 색 ----------------------------------------------------------------
uint32_t gfx_blend(uint32_t dst, uint32_t src, uint32_t alpha);
uint32_t gfx_lerp(uint32_t c0, uint32_t c1, uint32_t t256);   // t: 0..256
int      gfx_sin(int deg);        // Q12 (±4096), 도 단위(임의 정수)
int      gfx_cos(int deg);
uint32_t gfx_isqrt(uint32_t v);

#endif
