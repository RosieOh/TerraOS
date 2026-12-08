// kernel/console.c - VGA 텍스트 모드 콘솔 및 숫자 출력 헬퍼
// kernel.c 에서 분리됨 (동작 변경 없음)

#include <stdint.h>

static volatile uint16_t* const VIDEO_MEMORY = (uint16_t*)0xB8000;
static const int VGA_WIDTH = 80;
static const int VGA_HEIGHT = 25;

// 키보드 라인 편집(kernel.c)에서 백스페이스 처리를 위해 공유한다.
int cursor_row = 0;
int cursor_col = 0;

// --- VGA 텍스트 모드 콘솔 --------------------------------------------------

uint8_t make_color(uint8_t fg, uint8_t bg) {
    return (bg << 4) | (fg & 0x0F);
}

static uint16_t make_vga_entry(char c, uint8_t color) {
    return (uint16_t)c | ((uint16_t)color << 8);
}

void put_char_at(int row, int col, char c, uint8_t color) {
    if (row < 0 || row >= VGA_HEIGHT || col < 0 || col >= VGA_WIDTH) {
        return;
    }
    VIDEO_MEMORY[row * VGA_WIDTH + col] = make_vga_entry(c, color);
}

void clear_screen(uint8_t color) {
    uint16_t blank = make_vga_entry(' ', color);
    for (int y = 0; y < VGA_HEIGHT; ++y) {
        for (int x = 0; x < VGA_WIDTH; ++x) {
            VIDEO_MEMORY[y * VGA_WIDTH + x] = blank;
        }
    }
    cursor_row = 0;
    cursor_col = 0;
}

static void console_newline(void) {
    cursor_col = 0;
    ++cursor_row;
    if (cursor_row >= VGA_HEIGHT) {
        cursor_row = VGA_HEIGHT - 1;
        // 아직은 스크롤을 구현하지 않고 마지막 줄에만 계속 쓴다.
    }
}

void console_putc(char c, uint8_t color) {
    if (c == '\n') {
        console_newline();
        return;
    }

    put_char_at(cursor_row, cursor_col, c, color);
    ++cursor_col;
    if (cursor_col >= VGA_WIDTH) {
        console_newline();
    }
}

void console_write(const char* s, uint8_t color) {
    while (*s) {
        console_putc(*s++, color);
    }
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
