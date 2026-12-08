// kernel/ui.h - 텍스트 모드 HUD UI 헬퍼 (VGA 80x25, CP437)
#ifndef TERRAOS_UI_H
#define TERRAOS_UI_H

#include <stdint.h>
#include "theme.h"

#define UI_COLS 80
#define UI_ROWS 25

// HUD 레이아웃: 행0 헤더, 행1~23 프레임, 행24 상태바. 셸 창은 프레임 안쪽.
#define UI_WIN_TOP    2
#define UI_WIN_BOTTOM 22
#define UI_WIN_LEFT   2
#define UI_WIN_RIGHT  77

#define UI_BOX_SINGLE 0
#define UI_BOX_DOUBLE 1

// --- 저수준 그리기 헬퍼 (절대 좌표) --------------------------------------------
int  ui_put_str_at(int row, int col, const char* s, uint8_t color);   // 출력 폭 반환
int  ui_put_dec_at(int row, int col, uint32_t v, uint8_t color);
void ui_fill(int row, int col, int h, int w, char ch, uint8_t color);
void ui_draw_hline(int row, int col, int len, char ch, uint8_t color);
void ui_draw_vline(int row, int col, int len, char ch, uint8_t color);
void ui_draw_box(int row, int col, int h, int w, int style, uint8_t color);
void ui_draw_panel(int row, int col, int h, int w, const char* title);  // 단선 패널 + 제목
void ui_draw_progress(int row, int col, int width, uint32_t cur, uint32_t total,
                      uint8_t fill_color, uint8_t empty_color);

// --- HUD ----------------------------------------------------------------------
void ui_hud_init(void);       // 헤더/프레임/상태바를 그리고 셸 창을 설정
void ui_header_update(void);
void ui_status_update(void);
void ui_tick(void);           // 1초마다 타이머 IRQ에서 호출
int  ui_poll_key(void);       // 키가 눌렸으면 1 (키 하나를 소비)
int  ui_delay_ms(uint32_t ms, int skippable);   // 키 입력으로 중단되면 1

// --- 부팅 시퀀스 ----------------------------------------------------------------
#define UI_BOOT_STEPS 12
void ui_boot_begin(void);
void ui_boot_step(const char* name, const char* detail);
void ui_boot_end(void);
void ui_timer_ready(void);    // sti 이후 호출: PIT 기반 지연 활성화

// --- 셸 ---------------------------------------------------------------------------
void ui_help_panel(void);
void ui_status_screen(void);  // status / hud 명령

#endif
