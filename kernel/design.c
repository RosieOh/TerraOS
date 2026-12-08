// kernel/design.c - terraOS 디자인 시스템 (메시지/프롬프트/박스)
// 색과 글리프는 theme.h, 좌표 기반 헬퍼는 ui.c 를 사용한다. CP437 전용(UTF-8 문자 금지).

#include <stdint.h>
#include "theme.h"

// 외부 함수들
extern void console_write(const char* s, uint8_t color);
extern void console_putc(char c, uint8_t color);
extern void console_write_dec(uint32_t value, uint8_t color);
extern int  console_window_width(void);
extern void ui_boot_begin(void);

// 로고 출력 (HUD 이전의 단순 출력용)
void design_print_logo(void) {
    console_write("\n  T E R R A  O S\n", ATTR_FRAME);
    console_write("  F.R.I.D.A.Y. INTERFACE\n\n", ATTR_DIM);
}

// 구분선 출력 (현재 창 폭)
void design_print_separator(char c) {
    int w = console_window_width();
    for (int i = 0; i < w; ++i) {
        console_putc(c, ATTR_DIM);
    }
}

// "[ OK ] msg" 형태의 상태 메시지
static void design_tag(const char* tag, uint8_t tag_color, const char* message, uint8_t msg_color) {
    console_putc('[', ATTR_DIM);
    console_write(tag, tag_color);
    console_putc(']', ATTR_DIM);
    console_putc(' ', msg_color);
    console_write(message, msg_color);
    console_putc('\n', msg_color);
}

void design_success(const char* message) { design_tag(" OK ", ATTR_FRAME, message, ATTR_VALUE); }
void design_warning(const char* message) { design_tag("WARN", ATTR_WARN, message, ATTR_WARN); }
void design_error(const char* message)   { design_tag("FAIL", ATTR_WARN, message, ATTR_WARN); }
void design_info(const char* message)    { design_tag("INFO", ATTR_DIM, message, ATTR_VALUE); }

// 박스 출력 (테이블/리스트용): "┌─┤ TITLE ├──...", 내용 줄은 "│ " 로 시작
void design_print_box(const char* title) {
    int w = console_window_width();
    int len = 0;
    while (title[len]) ++len;
    console_putc(GL_STL, ATTR_FRAME);
    console_putc(GL_SH, ATTR_FRAME);
    console_putc(GL_SRT, ATTR_FRAME);
    console_putc(' ', ATTR_FRAME);
    console_write(title, ATTR_FRAME);
    console_putc(' ', ATTR_FRAME);
    console_putc(GL_SLT, ATTR_FRAME);
    for (int i = len + 6; i < w - 1; ++i) {
        console_putc(GL_SH, ATTR_FRAME);
    }
    console_putc(GL_STR, ATTR_FRAME);   // 마지막 칸에서 자동 줄바꿈된다
}

void design_box_line_prefix(void) {
    console_putc(GL_SV, ATTR_FRAME);
    console_putc(' ', ATTR_VALUE);
}

void design_close_box(void) {
    int w = console_window_width();
    console_putc(GL_SBL, ATTR_FRAME);
    for (int i = 0; i < w - 2; ++i) {
        console_putc(GL_SH, ATTR_FRAME);
    }
    console_putc(GL_SBR, ATTR_FRAME);   // 마지막 칸에서 자동 줄바꿈된다
}

// 진행 바 (인라인): "label [████░░░░] 40%"
void design_progress_bar(uint32_t current, uint32_t total, const char* label) {
    if (label) {
        console_write(label, ATTR_DIM);
        console_write(" ", ATTR_DIM);
    }

    uint32_t percent = (total > 0) ? (current * 100) / total : 0;
    if (percent > 100) percent = 100;

    int bar_width = 20;
    int filled = (int)((percent * bar_width) / 100);

    for (int i = 0; i < bar_width; ++i) {
        if (i < filled) console_putc(GL_BLOCK, ATTR_FRAME);
        else console_putc(GL_SHADE, ATTR_INACTIVE);
    }
    console_putc(' ', ATTR_VALUE);
    console_write_dec(percent, ATTR_VALUE);
    console_write("%\n", ATTR_DIM);
}

// 부팅 화면: HUD 프레임 + 애니메이션 부팅 시퀀스 시작 (ui.c)
void design_boot_screen(void) {
    ui_boot_begin();
}

// 프롬프트:  terra:/path ► 
void design_print_prompt(void) {
    extern const char* path_getcwd(void);
    const char* cwd = path_getcwd();
    if (!cwd) cwd = "/";

    console_write("terra", ATTR_FRAME);
    console_putc(':', ATTR_INACTIVE);
    console_write(cwd, ATTR_DIM);
    console_putc(' ', ATTR_VALUE);
    console_putc(GL_PROMPT, ATTR_FRAME);
    console_putc(' ', ATTR_VALUE);
}
