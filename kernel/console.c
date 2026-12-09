// kernel/console.c - VGA 텍스트 모드 콘솔 및 숫자 출력 헬퍼
// kernel.c 에서 분리됨. 창(window) 영역 안에서 스크롤하는 콘솔을 지원한다.

#include <stdint.h>
#include "io.h"

static volatile uint16_t* VIDEO_MEMORY = (uint16_t*)0xB8000;
static int shadow_mode = 0;   // 그래픽 모드: 문자 셀을 RAM 섀도 버퍼에 쓰고 gui.c 가 그려준다

// 그래픽 모드용: 콘솔 출력을 VGA 대신 RAM 버퍼(80x25 셀)로 돌린다.
void console_use_shadow(uint16_t* buf) {
    VIDEO_MEMORY = buf;
    shadow_mode = 1;
}
static const int VGA_WIDTH = 80;
static const int VGA_HEIGHT = 25;

// 키보드 라인 편집(kernel.c)에서 사용한다.
int cursor_row = 0;
int cursor_col = 0;

// 콘솔 창 (포함 범위). 기본은 전체 화면이며 HUD 가 프레임 안쪽으로 좁힌다.
static int win_top = 0;
static int win_bottom = 24;
static int win_left = 0;
static int win_right = 79;

// --- VGA 텍스트 모드 콘솔 --------------------------------------------------

uint8_t make_color(uint8_t fg, uint8_t bg) {
    return (bg << 4) | (fg & 0x0F);
}

// CP437 문자(0x80 이상)가 부호 확장으로 속성 바이트를 망치지 않도록 uint8_t 로 변환한다.
static uint16_t make_vga_entry(char c, uint8_t color) {
    return (uint16_t)(uint8_t)c | ((uint16_t)color << 8);
}

// 하드웨어 커서를 소프트웨어 커서 위치에 맞춘다.
void console_update_cursor(void) {
    if (shadow_mode) return;
    uint16_t pos = (uint16_t)(cursor_row * VGA_WIDTH + cursor_col);
    outb(0x3D4, 0x0F);
    outb(0x3D5, (uint8_t)(pos & 0xFF));
    outb(0x3D4, 0x0E);
    outb(0x3D5, (uint8_t)((pos >> 8) & 0xFF));
}

void put_char_at(int row, int col, char c, uint8_t color) {
    if (row < 0 || row >= VGA_HEIGHT || col < 0 || col >= VGA_WIDTH) {
        return;
    }
    VIDEO_MEMORY[row * VGA_WIDTH + col] = make_vga_entry(c, color);
}

void console_set_window(int top, int bottom, int left, int right) {
    if (top < 0) top = 0;
    if (left < 0) left = 0;
    if (bottom >= VGA_HEIGHT) bottom = VGA_HEIGHT - 1;
    if (right >= VGA_WIDTH) right = VGA_WIDTH - 1;
    if (top > bottom || left > right) return;
    win_top = top;
    win_bottom = bottom;
    win_left = left;
    win_right = right;
    cursor_row = top;
    cursor_col = left;
    console_update_cursor();
}

void console_reset_window(void) {
    console_set_window(0, VGA_HEIGHT - 1, 0, VGA_WIDTH - 1);
}

void console_set_cursor(int row, int col) {
    if (row < win_top) row = win_top;
    if (row > win_bottom) row = win_bottom;
    if (col < win_left) col = win_left;
    if (col > win_right) col = win_right;
    cursor_row = row;
    cursor_col = col;
    console_update_cursor();
}

// 창 전체를 지우고 커서를 창의 왼쪽 위로 보낸다.
void console_clear_window(uint8_t color) {
    uint16_t blank = make_vga_entry(' ', color);
    for (int y = win_top; y <= win_bottom; ++y) {
        for (int x = win_left; x <= win_right; ++x) {
            VIDEO_MEMORY[y * VGA_WIDTH + x] = blank;
        }
    }
    cursor_row = win_top;
    cursor_col = win_left;
    console_update_cursor();
}

void clear_screen(uint8_t color) {
    uint16_t blank = make_vga_entry(' ', color);
    for (int y = 0; y < VGA_HEIGHT; ++y) {
        for (int x = 0; x < VGA_WIDTH; ++x) {
            VIDEO_MEMORY[y * VGA_WIDTH + x] = blank;
        }
    }
    cursor_row = win_top;
    cursor_col = win_left;
    console_update_cursor();
}

// 창 내용을 n 줄 위로 스크롤한다 (아래쪽은 color 로 채움). 커서는 건드리지 않는다.
void console_scroll_up(int n, uint8_t color) {
    int height = win_bottom - win_top + 1;
    if (n <= 0) return;
    if (n > height) n = height;
    for (int y = win_top; y <= win_bottom - n; ++y) {
        for (int x = win_left; x <= win_right; ++x) {
            VIDEO_MEMORY[y * VGA_WIDTH + x] = VIDEO_MEMORY[(y + n) * VGA_WIDTH + x];
        }
    }
    uint16_t blank = make_vga_entry(' ', color);
    for (int y = win_bottom - n + 1; y <= win_bottom; ++y) {
        for (int x = win_left; x <= win_right; ++x) {
            VIDEO_MEMORY[y * VGA_WIDTH + x] = blank;
        }
    }
}

// 현재 창의 가로 폭
int console_window_width(void) {
    return win_right - win_left + 1;
}

// 키보드 라인 편집용: 커서를 한 칸 지우며 뒤로 (창 왼쪽 끝이면 false)
int console_backspace(uint8_t color) {
    if (cursor_col <= win_left) return 0;
    --cursor_col;
    put_char_at(cursor_row, cursor_col, ' ', color);
    console_update_cursor();
    return 1;
}

static void console_newline(uint8_t color) {
    cursor_col = win_left;
    ++cursor_row;
    if (cursor_row > win_bottom) {
        cursor_row = win_bottom;
        console_scroll_up(1, (uint8_t)(color & 0xF0));
    }
}

extern void serial_putc(char c);

static void console_putc_raw(char c, uint8_t color) {
    serial_putc(c);   // COM1 미러 (QEMU -serial / CI 로그)
    if (c == '\n') {
        console_newline(color);
        return;
    }

    put_char_at(cursor_row, cursor_col, c, color);
    ++cursor_col;
    if (cursor_col > win_right) {
        console_newline(color);
    }
}

void console_putc(char c, uint8_t color) {
    console_putc_raw(c, color);
    console_update_cursor();
}

void console_write(const char* s, uint8_t color) {
    while (*s) {
        console_putc_raw(*s++, color);
    }
    console_update_cursor();
}

// 10진수 출력
void console_write_dec(uint32_t value, uint8_t color) {
    char buf[16];
    int i = 0;
    if (value == 0) {
        console_putc('0', color);
        return;
    }
    while (value > 0 && i < (int)sizeof(buf)) {
        buf[i++] = (char)('0' + (value % 10));
        value /= 10;
    }
    while (i-- > 0) {
        console_putc(buf[i], color);
    }
}

// 16진수 출력 (0xXXXXXXXX)
void console_write_hex(uint32_t value, uint8_t color) {
    static const char* digits = "0123456789ABCDEF";
    console_write("0x", color);
    for (int i = 7; i >= 0; --i) {
        uint8_t nibble = (value >> (i * 4)) & 0xF;
        console_putc(digits[nibble], color);
    }
}
