// kernel/ui.c - FRIDAY 스타일 HUD: 그리기 헬퍼, 헤더/상태바, 부팅 시퀀스, 대시보드
// VGA 텍스트 모드(80x25) 전용. 색/글리프는 theme.h 에서만 정의한다.

#include <stdint.h>
#include "io.h"
#include "ui.h"
#include "gui.h"

// console.c
extern void put_char_at(int row, int col, char c, uint8_t color);
extern void clear_screen(uint8_t color);
extern void console_set_window(int top, int bottom, int left, int right);
extern void console_clear_window(uint8_t color);
extern void console_set_cursor(int row, int col);
// 기타 모듈
extern volatile uint64_t timer_ticks;
extern uint32_t time_get_seconds(void);
extern void time_format_seconds(uint32_t seconds, char* buffer, int buffer_size);
extern void memory_get_info(uint32_t* total, uint32_t* used);
extern void heap_get_info(uint32_t* total, uint32_t* used, uint32_t* free);
extern int  task_get_count(void);
extern int  task_get_info(int idx, const char** name, uint32_t* pid, int* state, int* prio);
extern int  smp_get_cpu_count(void);
extern int  keyboard_read_char_async(char* ch);
extern uint32_t _kernel_end;

static int hud_active = 0;
static int timer_ready = 0;
static int boot_skip = 0;
static int boot_idx = 0;

// --- 그리기 헬퍼 ------------------------------------------------------------------

int ui_put_str_at(int row, int col, const char* s, uint8_t color) {
    int n = 0;
    while (s[n]) {
        put_char_at(row, col + n, s[n], color);
        ++n;
    }
    return n;
}

int ui_put_dec_at(int row, int col, uint32_t v, uint8_t color) {
    char buf[12];
    int i = 0;
    if (v == 0) buf[i++] = '0';
    while (v > 0 && i < 11) {
        buf[i++] = (char)('0' + v % 10);
        v /= 10;
    }
    for (int k = 0; k < i; ++k) {
        put_char_at(row, col + k, buf[i - 1 - k], color);
    }
    return i;
}

void ui_fill(int row, int col, int h, int w, char ch, uint8_t color) {
    for (int y = 0; y < h; ++y) {
        for (int x = 0; x < w; ++x) {
            put_char_at(row + y, col + x, ch, color);
        }
    }
}

void ui_draw_hline(int row, int col, int len, char ch, uint8_t color) {
    for (int i = 0; i < len; ++i) put_char_at(row, col + i, ch, color);
}

void ui_draw_vline(int row, int col, int len, char ch, uint8_t color) {
    for (int i = 0; i < len; ++i) put_char_at(row + i, col, ch, color);
}

void ui_draw_box(int row, int col, int h, int w, int style, uint8_t color) {
    if (h < 2 || w < 2) return;
    char hl = style == UI_BOX_DOUBLE ? GL_DH : GL_SH;
    char vl = style == UI_BOX_DOUBLE ? GL_DV : GL_SV;
    char tl = style == UI_BOX_DOUBLE ? GL_DTL : GL_STL;
    char tr = style == UI_BOX_DOUBLE ? GL_DTR : GL_STR;
    char bl = style == UI_BOX_DOUBLE ? GL_DBL : GL_SBL;
    char br = style == UI_BOX_DOUBLE ? GL_DBR : GL_SBR;
    ui_draw_hline(row, col, w, hl, color);
    ui_draw_hline(row + h - 1, col, w, hl, color);
    ui_draw_vline(row, col, h, vl, color);
    ui_draw_vline(row, col + w - 1, h, vl, color);
    put_char_at(row, col, tl, color);
    put_char_at(row, col + w - 1, tr, color);
    put_char_at(row + h - 1, col, bl, color);
    put_char_at(row + h - 1, col + w - 1, br, color);
}

// 내부를 지우고 단선 프레임과 "┤ TITLE ├" 제목을 그린다.
void ui_draw_panel(int row, int col, int h, int w, const char* title) {
    ui_fill(row, col, h, w, ' ', ATTR_VALUE);
    ui_draw_box(row, col, h, w, UI_BOX_SINGLE, ATTR_FRAME);
    put_char_at(row, col, GL_STL, ATTR_VALUE);   // 모서리 강조
    put_char_at(row, col + w - 1, GL_STR, ATTR_VALUE);
    put_char_at(row + h - 1, col, GL_SBL, ATTR_VALUE);
    put_char_at(row + h - 1, col + w - 1, GL_SBR, ATTR_VALUE);
    if (title) {
        int n = 0;
        while (title[n]) ++n;
        put_char_at(row, col + 2, GL_SRT, ATTR_FRAME);
        put_char_at(row, col + 3, ' ', ATTR_FRAME);
        ui_put_str_at(row, col + 4, title, ATTR_FRAME);
        put_char_at(row, col + 4 + n, ' ', ATTR_FRAME);
        put_char_at(row, col + 5 + n, GL_SLT, ATTR_FRAME);
    }
}

// cur/total * scale (32비트 연산만 사용: 64비트 나눗셈은 libgcc 가 필요하다)
static uint32_t ui_scale(uint32_t cur, uint32_t total, uint32_t scale) {
    if (total == 0) return 0;
    while (total > 0xFFFFF) {
        total >>= 1;
        cur >>= 1;
    }
    if (total == 0) return 0;
    return (cur * scale) / total;
}

void ui_draw_progress(int row, int col, int width, uint32_t cur, uint32_t total,
                      uint8_t fill_color, uint8_t empty_color) {
    if (total == 0) cur = 0;
    if (cur > total) cur = total;
    int filled = (int)ui_scale(cur, total, (uint32_t)width);
    for (int i = 0; i < width; ++i) {
        if (i < filled) put_char_at(row, col + i, GL_BLOCK, fill_color);
        else put_char_at(row, col + i, GL_SHADE, empty_color);
    }
}

// --- 키 입력 / 지연 -----------------------------------------------------------------

int ui_poll_key(void) {
    char ch;
    if (keyboard_read_char_async(&ch)) return 1;
    // 키보드 IRQ 가 아직 켜지지 않은 부팅 초기에도 동작하도록 컨트롤러를 직접 확인
    if ((inb(0x64) & 0x21) == 0x01) {          // 데이터 있음 + 보조(마우스) 바이트가 아님
        uint8_t sc = inb(0x60);
        if (!(sc & 0x80)) return 1;
    }
    return 0;
}

void ui_timer_ready(void) { timer_ready = 1; gui_timer_ready(); }

int ui_delay_ms(uint32_t ms, int skippable) {
    if (gui_active()) return gui_delay_ms(ms, skippable);
    if (!timer_ready) return 0;
    uint64_t target = timer_ticks + (ms + 9) / 10;   // 100Hz
    while (timer_ticks < target) {
        if (skippable && ui_poll_key()) return 1;
        __asm__ volatile("hlt");
    }
    return 0;
}

// --- 헤더 / 상태바 ------------------------------------------------------------------

#define HEADER_TITLE   "T E R R A  O S"
#define HEADER_TAGLINE "F.R.I.D.A.Y. INTERFACE ONLINE"

void ui_header_update(void) {
    char up[16];
    ui_fill(0, 0, 1, UI_COLS, ' ', ATTR_VALUE);
    put_char_at(0, 2, GL_DIAMOND, ATTR_DIM);
    ui_put_str_at(0, 4, HEADER_TITLE, ATTR_FRAME);
    ui_put_str_at(0, 25, HEADER_TAGLINE, ATTR_DIM);
    time_format_seconds(time_get_seconds(), up, sizeof(up));
    ui_put_str_at(0, 61, "UP", ATTR_DIM);
    ui_put_str_at(0, 64, up, ATTR_VALUE);
    put_char_at(0, 77, GL_DIAMOND, ATTR_DIM);
}

static int status_label(int col, const char* label, uint8_t c) {
    return ui_put_str_at(UI_ROWS - 1, col, label, c);
}

void ui_status_update(void) {
    uint32_t total = 0, used = 0;
    int row = UI_ROWS - 1;
    int c = 1;
    ui_fill(row, 0, 1, UI_COLS, ' ', ATTR_VALUE);

    c += status_label(c, "TASKS ", ATTR_DIM);
    c += ui_put_dec_at(row, c, (uint32_t)task_get_count() + 1, ATTR_VALUE);  // +1: 커널 셸
    put_char_at(row, c + 1, GL_SV, ATTR_INACTIVE);
    c += 3;

    c += status_label(c, "MEM FREE ", ATTR_DIM);
    memory_get_info(&total, &used);
    if (total == 0) {
        c += ui_put_str_at(row, c, "--", ATTR_VALUE);
    } else {
        c += ui_put_dec_at(row, c, (total - used) / 1024, ATTR_VALUE);
        c += ui_put_str_at(row, c, " KB", ATTR_VALUE);
    }
    put_char_at(row, c + 1, GL_SV, ATTR_INACTIVE);

    // 오른쪽: 키 힌트
    ui_put_str_at(row, 50, "help", ATTR_FRAME);
    ui_put_str_at(row, 55, "commands", ATTR_DIM);
    ui_put_str_at(row, 66, "status", ATTR_FRAME);
    ui_put_str_at(row, 73, "HUD", ATTR_DIM);
}

void ui_tick(void) {
    if (!hud_active) return;
    ui_header_update();
    ui_status_update();
}

void ui_hud_init(void) {
    clear_screen(ATTR_VALUE);
    ui_header_update();
    ui_draw_box(1, 0, 23, UI_COLS, UI_BOX_DOUBLE, ATTR_FRAME);
    // 모서리 강조 + 중앙 노치
    put_char_at(1, 0, GL_DTL, ATTR_VALUE);
    put_char_at(1, UI_COLS - 1, GL_DTR, ATTR_VALUE);
    put_char_at(23, 0, GL_DBL, ATTR_VALUE);
    put_char_at(23, UI_COLS - 1, GL_DBR, ATTR_VALUE);
    for (int i = 0; i < 2; ++i) {
        int r = i ? 23 : 1;
        put_char_at(r, 37, '\xB5', ATTR_FRAME);
        put_char_at(r, 38, ' ', ATTR_FRAME);
        put_char_at(r, 39, GL_DIAMOND, ATTR_DIM);
        put_char_at(r, 40, ' ', ATTR_FRAME);
        put_char_at(r, 41, '\xC6', ATTR_FRAME);
    }
    ui_status_update();
    hud_active = 1;
    console_set_window(UI_WIN_TOP, UI_WIN_BOTTOM, UI_WIN_LEFT, UI_WIN_RIGHT);
}

// --- 부팅 시퀀스 ------------------------------------------------------------------

#define BOOT_ROW0  7
#define BOOT_BAR_ROW 20
#define BOOT_BAR_COL 6
#define BOOT_BAR_W 56

static void boot_center(int row, const char* s, uint8_t color) {
    int n = 0;
    while (s[n]) ++n;
    ui_put_str_at(row, (UI_COLS - n) / 2, s, color);
}

static void boot_draw_bar(uint32_t cur) {
    ui_draw_progress(BOOT_BAR_ROW, BOOT_BAR_COL, BOOT_BAR_W, cur, UI_BOOT_STEPS,
                     ATTR_FRAME, ATTR_INACTIVE);
    uint32_t pct = cur > UI_BOOT_STEPS ? 100 : cur * 100 / UI_BOOT_STEPS;
    int c = BOOT_BAR_COL + BOOT_BAR_W + 2;
    ui_fill(BOOT_BAR_ROW, c, 1, 5, ' ', ATTR_VALUE);
    c += ui_put_dec_at(BOOT_BAR_ROW, c, pct, ATTR_VALUE);
    put_char_at(BOOT_BAR_ROW, c, '%', ATTR_DIM);
}

void ui_boot_begin(void) {
    if (gui_active()) { gui_boot_begin(); return; }
    boot_idx = 0;
    boot_skip = 0;
    ui_hud_init();
    boot_center(3, "T E R R A   O S", ATTR_FRAME);
    boot_center(4, "F . R . I . D . A . Y .   I N T E R F A C E", ATTR_DIM);
    ui_draw_hline(5, 10, 60, GL_SH, ATTR_INACTIVE);
    boot_draw_bar(0);
}

void ui_boot_step(const char* name, const char* detail) {
    if (gui_active()) { gui_boot_step(name, detail); return; }
    int row = BOOT_ROW0 + boot_idx;
    ++boot_idx;

    // 1) 진행 중 표시 "[ .. ]"
    put_char_at(row, 6, '[', ATTR_DIM);
    ui_put_str_at(row, 7, " .. ", ATTR_INACTIVE);
    put_char_at(row, 11, ']', ATTR_DIM);
    ui_put_str_at(row, 14, name, ATTR_VALUE);
    if (!boot_skip) boot_skip = ui_delay_ms(60, 1);

    // 2) 완료 "[ OK ]" + 상세 + 진행 바
    ui_put_str_at(row, 7, " OK ", ATTR_FRAME);
    ui_draw_hline(row, 14, 24, GL_DOT, ATTR_INACTIVE);
    ui_put_str_at(row, 14, name, ATTR_VALUE);
    if (detail) ui_put_str_at(row, 40, detail, ATTR_DIM);
    boot_draw_bar((uint32_t)boot_idx);
    if (!boot_skip) boot_skip = ui_delay_ms(70, 1);
}

// CMOS RTC 시(hour) - 인사말용. 읽기 실패 시 -1.
static int rtc_hour(void) {
    outb(0x70, 0x0B);
    uint8_t regb = inb(0x71);
    outb(0x70, 0x04);
    uint8_t h = inb(0x71);
    if (!(regb & 0x04)) h = (uint8_t)(((h >> 4) * 10) + (h & 0x0F));
    return h < 24 ? h : -1;
}

void ui_boot_end(void) {
    if (gui_active()) { gui_boot_end(); return; }
    boot_draw_bar(UI_BOOT_STEPS);
    int h = rtc_hour();
    const char* greet = "Hello.";
    if (h >= 5 && h < 12) greet = "Good morning.";
    else if (h >= 12 && h < 18) greet = "Good afternoon.";
    else if (h >= 0) greet = "Good evening.";
    int n = 0;
    while (greet[n]) ++n;
    const char* tail = " All systems nominal.";
    int m = 0;
    while (tail[m]) ++m;
    int col = (UI_COLS - n - m) / 2;
    ui_put_str_at(21, col, greet, ATTR_FRAME);
    ui_put_str_at(21, col + n, tail, ATTR_VALUE);
    if (!boot_skip) ui_delay_ms(700, 1);
    console_clear_window(ATTR_VALUE);
}

// --- help 패널 -----------------------------------------------------------------------

struct help_entry { const char* name; const char* desc; };

static const struct help_entry help_entries[] = {
    {"help", "show this panel"},      {"status", "live HUD dashboard"},
    {"hud", "alias of status"},       {"clear", "clear the screen"},
    {"echo X", "print text"},         {"ls", "list RAMFS files"},
    {"cat F", "print a file"},        {"run F", "run ELF from RAMFS"},
    {"cd DIR", "change directory"},   {"pwd", "working directory"},
    {"mkdir D", "create directory"},  {"rm F", "remove file"},
    {"env", "show environment"},      {"export V=x", "set variable"},
    {"meminfo", "memory summary"},    {"memmap", "frame allocator"},
    {"heapinfo", "heap statistics"},  {"alloc", "alloc 64B from heap"},
    {"time", "system uptime"},        {"log", "kernel log"},
    {"cpuinfo", "CPU information"},   {"dev", "list /dev"},
    {"ps", "task list"},              {"top", "process monitor"},
    {"vmstat", "system statistics"},  {"jobs", "background jobs"},
    {"fg / bg N", "job control"},     {"nice P V", "set priority"},
    {"kill PID", "send SIGTERM"},     {"demo-coop", "cooperative demo"},
    {"demo-preempt", "preemptive demo"}, {"demo-usermode", "Ring 3 demo"},
    {"syscall-test", "syscall check"}, {"stacktrace", "show stack trace"},
    {"memdump A N", "dump memory"},   {"regs", "register dump"},
};
#define HELP_COUNT ((int)(sizeof(help_entries) / sizeof(help_entries[0])))

void ui_help_panel(void) {
    int per_col = (HELP_COUNT + 1) / 2;
    console_clear_window(ATTR_VALUE);
    ui_draw_panel(UI_WIN_TOP, UI_WIN_LEFT, per_col + 2, UI_WIN_RIGHT - UI_WIN_LEFT + 1, "COMMANDS");
    for (int i = 0; i < HELP_COUNT; ++i) {
        int col = i / per_col;
        int row = UI_WIN_TOP + 1 + (i % per_col);
        int x = UI_WIN_LEFT + 2 + col * 37;
        ui_put_str_at(row, x, help_entries[i].name, ATTR_FRAME);
        ui_put_str_at(row, x + 15, help_entries[i].desc, ATTR_VALUE);
    }
    console_set_cursor(UI_WIN_TOP + per_col + 2, UI_WIN_LEFT);
}

// --- status / hud 대시보드 ----------------------------------------------------------------

static void dash_kv(int row, int col, const char* label, uint8_t vcolor, const char* value) {
    ui_put_str_at(row, col, label, ATTR_DIM);
    ui_fill(row, col + 8, 1, 26, ' ', ATTR_VALUE);
    ui_put_str_at(row, col + 8, value, vcolor);
}

static void dash_bar(int row, int col, const char* label, uint32_t used, uint32_t total) {
    ui_put_str_at(row, col, label, ATTR_DIM);
    ui_draw_progress(row, col + 8, 16, used, total, ATTR_FRAME, ATTR_INACTIVE);
    ui_fill(row, col + 25, 1, 5, ' ', ATTR_VALUE);
    int pct = (int)ui_scale(used, total, 100);
    int c = col + 25;
    c += ui_put_dec_at(row, c, (uint32_t)pct, pct > 90 ? ATTR_WARN : ATTR_VALUE);
    put_char_at(row, c, '%', ATTR_DIM);
    // 사용/전체 KB
    ui_fill(row + 1, col + 8, 1, 26, ' ', ATTR_VALUE);
    int d = col + 8;
    d += ui_put_dec_at(row + 1, d, used / 1024, ATTR_VALUE);
    d += ui_put_str_at(row + 1, d, " / ", ATTR_INACTIVE);
    d += ui_put_dec_at(row + 1, d, total / 1024, ATTR_VALUE);
    ui_put_str_at(row + 1, d, " KB", ATTR_DIM);
}

static const char* state_name(int s) {
    switch (s) {
        case 0: return "READY";
        case 1: return "RUNNING";
        case 2: return "SLEEPING";
        default: return "DONE";
    }
}

static void dash_draw_dynamic(void) {
    char buf[16];
    uint32_t total = 0, used = 0, h_total = 0, h_used = 0, h_free = 0;

    // SYSTEM
    time_format_seconds(time_get_seconds(), buf, sizeof(buf));
    dash_kv(4, 4, "UPTIME", ATTR_VALUE, buf);
    ui_fill(6, 12, 1, 26, ' ', ATTR_VALUE);
    ui_put_dec_at(6, 12, (uint32_t)timer_ticks, ATTR_VALUE);

    // MEMORY
    memory_get_info(&total, &used);
    dash_bar(3, 42, "FRAMES", used, total);
    heap_get_info(&h_total, &h_used, &h_free);
    dash_bar(5, 42, "HEAP", h_used, h_total);

    // TASKS
    int n = task_get_count();
    int row = 11;
    ui_fill(row, 4, 9, 72, ' ', ATTR_VALUE);
    put_char_at(row, 4, GL_BULLET, ATTR_FRAME);
    ui_put_dec_at(row, 6, 0, ATTR_VALUE);
    ui_put_str_at(row, 11, "kernel shell", ATTR_VALUE);
    ui_put_str_at(row, 36, "RUNNING", ATTR_FRAME);
    ui_put_dec_at(row, 50, 0, ATTR_VALUE);
    for (int i = 0; i < n && i < 8; ++i) {
        const char* name = "?";
        uint32_t pid = 0;
        int st = 0, prio = 0;
        if (!task_get_info(i, &name, &pid, &st, &prio)) continue;
        ++row;
        uint8_t sc = st == 1 ? ATTR_FRAME : (st >= 2 ? ATTR_INACTIVE : ATTR_DIM);
        put_char_at(row, 4, st == 1 ? GL_BULLET : GL_DOT, sc);
        ui_put_dec_at(row, 6, pid, ATTR_VALUE);
        ui_put_str_at(row, 11, name, ATTR_VALUE);
        ui_put_str_at(row, 36, state_name(st), sc);
        ui_put_dec_at(row, 50, (uint32_t)prio, ATTR_VALUE);
    }
    if (n == 0) {
        ui_put_str_at(row + 2, 11, "no other tasks scheduled", ATTR_INACTIVE);
    }
}

void ui_status_screen(void) {
    if (gui_active()) { gui_status_screen(); return; }
    int w = (UI_WIN_RIGHT - UI_WIN_LEFT + 1) / 2;   // 38
    console_clear_window(ATTR_VALUE);

    ui_draw_panel(UI_WIN_TOP, UI_WIN_LEFT, 7, w, "SYSTEM");
    dash_kv(3, 4, "KERNEL", ATTR_VALUE, "terraOS 1.0");
    ui_put_str_at(5, 4, "CPU", ATTR_DIM);
    {
        int c = 12;
        c += ui_put_str_at(5, c, "x86-32  ", ATTR_VALUE);
        c += ui_put_dec_at(5, c, (uint32_t)smp_get_cpu_count(), ATTR_VALUE);
        ui_put_str_at(5, c, " core  PIT 100Hz", ATTR_VALUE);
    }
    ui_put_str_at(6, 4, "TICKS", ATTR_DIM);
    dash_kv(7, 4, "SHELL", ATTR_FRAME, "READY");

    ui_draw_panel(UI_WIN_TOP, UI_WIN_LEFT + w, 7, w, "MEMORY");
    ui_put_str_at(7, 42, "KERNEL END", ATTR_DIM);
    {
        static const char* hx = "0123456789ABCDEF";
        uint32_t v = (uint32_t)&_kernel_end;
        ui_put_str_at(7, 53, "0x", ATTR_VALUE);
        for (int i = 0; i < 8; ++i) {
            put_char_at(7, 55 + i, hx[(v >> ((7 - i) * 4)) & 0xF], ATTR_VALUE);
        }
    }

    ui_draw_panel(9, UI_WIN_LEFT, 12, UI_WIN_RIGHT - UI_WIN_LEFT + 1, "TASKS");
    ui_put_str_at(10, 6, "PID", ATTR_DIM);
    ui_put_str_at(10, 11, "NAME", ATTR_DIM);
    ui_put_str_at(10, 36, "STATE", ATTR_DIM);
    ui_put_str_at(10, 50, "PRIO", ATTR_DIM);

    {
        const char* hint = "press any key to return";
        int n = 0;
        while (hint[n]) ++n;
        ui_put_str_at(22, (UI_COLS - n) / 2, hint, ATTR_INACTIVE);
    }

    for (;;) {
        dash_draw_dynamic();
        ui_status_update();
        for (int i = 0; i < 5; ++i) {
            if (ui_delay_ms(50, 1)) goto done;
        }
    }
done:
    console_clear_window(ATTR_VALUE);
}
