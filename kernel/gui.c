// kernel/gui.c - 그래픽 모드 UI (FRIDAY 테마)
//  - 부팅 애니메이션(글로우 링 진행바, 서브시스템 라인 페이드인, 인사말)
//  - 데스크톱: 상단 바 / 반투명 터미널 창 / 하단 힌트 바
//  - 대시보드(status / hud): SYSTEM, MEMORY(부드러운 바), TASKS
// 콘솔 출력은 console.c 의 RAM 섀도 버퍼(80x25 셀)에 쌓이고, 여기서 안티앨리어싱 폰트로 그린다.

#include <stdint.h>
#include "io.h"
#include "gfx.h"
#include "gtheme.h"
#include "gui.h"

extern volatile uint64_t timer_ticks;
extern int cursor_row, cursor_col;                       // console.c
extern void console_use_shadow(uint16_t* buf);
extern void console_set_window(int top, int bottom, int left, int right);
extern void console_clear_window(uint8_t color);
extern uint32_t time_get_seconds(void);
extern void time_format_seconds(uint32_t seconds, char* buffer, int buffer_size);
extern void memory_get_info(uint32_t* total, uint32_t* used);
extern void heap_get_info(uint32_t* total, uint32_t* used, uint32_t* free);
extern int  task_get_count(void);
extern int  task_get_info(int idx, const char** name, uint32_t* pid, int* state, int* prio);
extern int  smp_get_cpu_count(void);
extern int  ui_poll_key(void);
extern uint32_t _kernel_end;

#define F16 (&gfont_16)
#define F24 (&gfont_24)

// 섀도 콘솔: 80x25 셀 (콘솔은 이 버퍼에 쓴다). 데스크톱 창은 ui.h 의 창 영역(행 2~22, 열 2~77)을 보여준다.
#define SH_COLS 80
#define SH_ROWS 25
#define TERM_R0 2
#define TERM_C0 2
static uint16_t shadow[SH_COLS * SH_ROWS];

static int g_active = 0;
static int g_timer_ready = 0;
static int g_w, g_h;
static uint32_t g_last_tick = 0;
static uint32_t g_frames = 0, g_fps = 0, g_fps_tick = 0;

enum { VIEW_DESKTOP, VIEW_DASH, VIEW_BOOT };
static int g_view = VIEW_DESKTOP;

int gui_active(void) { return g_active; }
void gui_timer_ready(void) { g_timer_ready = 1; }
static uint32_t now_ms(void) { return (uint32_t)timer_ticks * 10u; }

// --- 작은 문자열 도구 ---------------------------------------------------------------

static char* put_str(char* d, const char* s) { while (*s) *d++ = *s++; *d = 0; return d; }
static char* put_dec(char* d, uint32_t v) {
    char t[12]; int n = 0;
    if (!v) t[n++] = '0';
    while (v && n < 11) { t[n++] = (char)('0' + v % 10); v /= 10; }
    while (n) *d++ = t[--n];
    *d = 0;
    return d;
}
static char* put_hex(char* d, uint32_t v) {
    static const char* hx = "0123456789ABCDEF";
    *d++ = '0'; *d++ = 'x';
    for (int i = 7; i >= 0; --i) *d++ = hx[(v >> (i * 4)) & 0xF];
    *d = 0;
    return d;
}
static int text_w(const gfont_t* f, const char* s, int sp) { return gfx_text_width(f, s, sp); }
static void text_right(const gfont_t* f, int xr, int y, const char* s, uint32_t c, uint32_t a, int sp) {
    gfx_text(f, xr - text_w(f, s, sp), y, s, c, a, sp);
}
static void text_center(const gfont_t* f, int xc, int y, const char* s, uint32_t c, uint32_t a, int sp) {
    gfx_text(f, xc - text_w(f, s, sp) / 2, y, s, c, a, sp);
}

// --- 배경 (정적 그라데이션+비네트+그리드, 프레임마다 복사 후 움직이는 빛을 얹는다) ---------

#define BLOB 192
static uint8_t blob[BLOB * BLOB];

static void build_background(void) {
    uint32_t* b = gfx_backbuffer();
    int cx = g_w / 2, cy = g_h / 2;
    for (int y = 0; y < g_h; ++y) {
        uint32_t base = gfx_lerp(G_BG_TOP, G_BG_BOTTOM, (uint32_t)(y * 256 / (g_h - 1)));
        int ny = (y - cy) * 256 / cy;
        for (int x = 0; x < g_w; ++x) {
            int nx = (x - cx) * 256 / cx;
            int r2 = (nx * nx + ny * ny) >> 8;              // 0..512
            uint32_t dark = (uint32_t)(r2 * 120 >> 9);      // 모서리에서 ~47% 어둡게
            b[y * g_w + x] = gfx_lerp(base, G_BLACK, dark);
        }
    }
    // 아주 옅은 그리드 (HUD 느낌)
    for (int y = 0; y < g_h; y += 48) gfx_fill_rect_a(0, y, g_w, 1, G_ACCENT, 7);
    for (int x = 0; x < g_w; x += 48) gfx_fill_rect_a(x, 0, 1, g_h, G_ACCENT, 7);
    gfx_save_background();

    for (int j = 0; j < BLOB; ++j) {                        // 부드러운 원형 글로우 스프라이트
        for (int i = 0; i < BLOB; ++i) {
            int dx = i - BLOB / 2, dy = j - BLOB / 2;
            int d = (int)gfx_isqrt((uint32_t)(dx * dx + dy * dy));
            int t = 255 - d * 255 / (BLOB / 2);
            if (t < 0) t = 0;
            blob[j * BLOB + i] = (uint8_t)(t * t / 255);
        }
    }
}

static void draw_blob(int cx, int cy, uint32_t color, uint32_t strength) {
    for (int j = 0; j < BLOB; ++j) {
        for (int i = 0; i < BLOB; ++i) {
            uint32_t a = blob[j * BLOB + i];
            if (a) gfx_blend_pixel(cx - BLOB / 2 + i, cy - BLOB / 2 + j, color, a * strength / 255);
        }
    }
}

// 움직이는 빛 두 덩이 + 천천히 내려가는 스캔 라인
static void animated_background(uint32_t ms) {
    int t = (int)(ms / 60);
    draw_blob(g_w * 30 / 100 + gfx_sin(t) * (g_w / 7) / 4096,
              g_h * 40 / 100 + gfx_cos(t * 3 / 2) * (g_h / 8) / 4096, G_ACCENT, 34);
    draw_blob(g_w * 72 / 100 + gfx_cos(t * 2 / 3 + 40) * (g_w / 8) / 4096,
              g_h * 62 / 100 + gfx_sin(t + 90) * (g_h / 7) / 4096, 0x2F7BFF, 30);
    int sy = (int)(ms / 9 % (uint32_t)(g_h + 160)) - 80;
    static const uint8_t prof[7] = {3, 7, 12, 16, 12, 7, 3};
    for (int k = 0; k < 7; ++k) gfx_fill_rect_a(0, sy + k, g_w, 1, G_ACCENT, prof[k]);
}

// --- 공통 위젯 ----------------------------------------------------------------------

static void glass(int x, int y, int w, int h, int glow) {
    gfx_shadow(x, y, w, h, G_RADIUS, 22, 0, 10, G_BLACK, G_SHADOW_ALPHA);
    if (glow) gfx_shadow(x, y, w, h, G_RADIUS, 12, 0, 0, G_ACCENT, 46);
    gfx_fill_rrect_v(x, y, w, h, G_RADIUS, G_GLASS_TOP, G_GLASS_BOTTOM, G_GLASS_ALPHA_T, G_GLASS_ALPHA_B);
    gfx_fill_rect_a(x + G_RADIUS, y + 1, w - 2 * G_RADIUS, 1, 0xFFFFFF, 26);   // 윗면 하이라이트
    gfx_stroke_rrect(x, y, w, h, G_RADIUS, 1, G_ACCENT, 78);
}

static void panel_title(int x, int y, const char* title) {
    gfx_fill_rrect(x + 20, y + 19, 4, 14, 2, G_ACCENT, 255);
    gfx_text(F16, x + 32, y + 16, title, G_ACCENT, 255, 3);
}

// 부드러운 진행 바 (value: 0..1000)
static void bar(int x, int y, int w, int h, uint32_t v1000) {
    gfx_fill_rrect(x, y, w, h, h / 2, 0xFFFFFF, 26);
    int fw = (int)((uint32_t)w * v1000 / 1000);
    if (fw < h) fw = h;
    uint32_t hot = v1000 > 900 ? G_WARN : G_ACCENT;
    gfx_shadow(x, y, fw, h, h / 2, 8, 0, 0, hot, 70);
    gfx_fill_rrect_v(x, y, fw, h, h / 2, gfx_lerp(hot, 0xFFFFFF, 90), hot, 255, 255);
}

static uint32_t smooth(uint32_t* disp, uint32_t target) {   // 지수 이동 평균 (Q0, 1000 단위)
    int d = (int)target - (int)*disp;
    *disp = (uint32_t)((int)*disp + (d * 3 + (d > 0 ? 7 : -7)) / 10);
    return *disp;
}

// --- RTC ----------------------------------------------------------------------------

static uint8_t rtc_reg(uint8_t r) { outb(0x70, r); return inb(0x71); }
static int rtc_time(int* hh, int* mm) {
    for (int i = 0; i < 1000; ++i) { outb(0x70, 0x0A); if (!(inb(0x71) & 0x80)) break; }
    uint8_t b = rtc_reg(0x0B), m = rtc_reg(0x02), h = rtc_reg(0x04);
    if (!(b & 0x04)) { m = (uint8_t)((m >> 4) * 10 + (m & 15)); h = (uint8_t)((h >> 4) * 10 + (h & 15)); }
    if (h > 23 || m > 59) return 0;
    *hh = h; *mm = m;
    return 1;
}

// --- 상단/하단 바 -------------------------------------------------------------------

static void top_bar(uint32_t ms) {
    (void)ms;
    gfx_fill_rect_a(0, 0, g_w, G_TOPBAR_H, 0x06121C, 150);
    gfx_fill_rect_a(0, G_TOPBAR_H - 1, g_w, 1, G_ACCENT, 70);
    gfx_shadow(0, -40, g_w, 40 + G_TOPBAR_H, 0, 14, 0, 0, G_BLACK, 120);
    gfx_disc(36, 28, 6, G_ACCENT, 255);
    gfx_arc(36, 28, 12, 2, 0, 360, G_ACCENT, 120);
    gfx_text_glow(F24, 62, 13, "TERRA OS", G_ACCENT, G_ACCENT, 255, 5);
    gfx_text(F16, 62 + text_w(F24, "TERRA OS", 5) + 18, 20, "F.R.I.D.A.Y. INTERFACE", G_TEXT_DIM, 255, 2);

    char buf[32], up[16];
    int hh, mm;
    time_format_seconds(time_get_seconds(), up, sizeof(up));
    char* p = put_str(buf, "UP ");
    put_str(p, up);
    int xr = g_w - 28;
    if (rtc_time(&hh, &mm)) {
        char c[8];
        c[0] = (char)('0' + hh / 10); c[1] = (char)('0' + hh % 10);
        c[2] = ':';
        c[3] = (char)('0' + mm / 10); c[4] = (char)('0' + mm % 10); c[5] = 0;
        text_right(F24, xr, 13, c, G_TEXT, 255, 1);
        xr -= text_w(F24, c, 1) + 28;
    }
    text_right(F16, xr, 20, buf, G_TEXT_DIM, 255, 1);
}

static void chip(int x, int y, const char* key, const char* what, int* out_w) {
    int kw = text_w(F16, key, 0) + 16;
    gfx_stroke_rrect(x, y, kw, 24, 8, 1, G_ACCENT, 140);
    gfx_text(F16, x + 8, y + 2, key, G_ACCENT, 255, 0);
    int tw = gfx_text(F16, x + kw + 8, y + 2, what, G_TEXT_DIM, 255, 0) - x;
    *out_w = tw;
}

static void bottom_bar(const char* hint_a, const char* hint_b) {
    int y = g_h - G_BOTBAR_H;
    gfx_fill_rect_a(0, y, g_w, G_BOTBAR_H, 0x06121C, 150);
    gfx_fill_rect_a(0, y, g_w, 1, G_ACCENT, 70);
    int w, x = 28;
    chip(x, y + 10, hint_a, hint_b, &w);
    if (g_view == VIEW_DESKTOP) {
        x += w + 24; chip(x, y + 10, "status", "dashboard", &w);
        x += w + 24; chip(x, y + 10, "clear", "screen", &w);
    }
    char buf[48], *p;
    uint32_t total = 0, used = 0;
    memory_get_info(&total, &used);
    p = put_str(buf, "MEM FREE ");
    p = put_dec(p, (total - used) / 1024);
    p = put_str(p, " KB   FPS ");
    put_dec(p, g_fps);
    text_right(F16, g_w - 28, y + 12, buf, G_TEXT_DIM, 255, 0);
}

// --- 터미널 창 ----------------------------------------------------------------------

static uint32_t vga_color(uint8_t idx) {
    static const uint32_t pal[16] = {
        0x203038, 0x4A7BFF, 0x39E58B, G_ACCENT_DIM, 0xE5484D, 0xC77DFF, 0xD9A441, 0xB8CDD4,
        G_TEXT_MUTE, 0x6FA8FF, 0x6BFFB0, G_ACCENT, G_WARN, 0xE0A3FF, 0xFFE066, G_TEXT,
    };
    return pal[idx & 15];
}

// CP437 박스/블록 문자를 셀 안에 직접 그린다 (폰트에 없는 글리프)
static int draw_cp437(int x, int y, uint8_t ch, uint32_t col) {
    const int cw = F16->cw, chh = F16->ch, cx = x + cw / 2, cy = y + chh / 2;
    int L = 0, R = 0, U = 0, D = 0;
    switch (ch) {
        case 0xB3: case 0xBA: case 0xB5: case 0xC6: U = D = 1; break;
        case 0xC4: case 0xCD: L = R = 1; break;
        case 0xDA: case 0xC9: R = D = 1; break;
        case 0xBF: case 0xBB: L = D = 1; break;
        case 0xC0: case 0xC8: R = U = 1; break;
        case 0xD9: case 0xBC: L = U = 1; break;
        case 0xC3: U = D = R = 1; break;
        case 0xB4: U = D = L = 1; break;
        case 0xC2: L = R = D = 1; break;
        case 0xC1: L = R = U = 1; break;
        case 0xC5: L = R = U = D = 1; break;
        case 0xDB: gfx_fill_rect_a(x, y, cw, chh, col, 255); return 1;
        case 0xB0: gfx_fill_rect_a(x, y, cw, chh, col, 60); return 1;
        case 0x10: gfx_glyph(F16, x, y, '>', col, 255); return 1;
        case 0x04: gfx_disc(cx, cy, 3, col, 255); return 1;
        case 0xFA: gfx_disc(cx, cy, 1, col, 255); return 1;
        case 0xFE: gfx_fill_rect_a(cx - 3, cy - 3, 6, 6, col, 255); return 1;
        default: return 0;
    }
    if (L) gfx_fill_rect_a(x, cy, cw / 2 + 1, 1, col, 255);
    if (R) gfx_fill_rect_a(cx, cy, cw - cw / 2, 1, col, 255);
    if (U) gfx_fill_rect_a(cx, y, 1, chh / 2 + 1, col, 255);
    if (D) gfx_fill_rect_a(cx, cy, 1, chh - chh / 2, col, 255);
    return 1;
}

static void terminal_window(uint32_t ms) {
    int ww = G_TERM_COLS * F16->cw + 2 * G_TERM_PAD;
    int wh = G_TERM_TITLE_H + G_TERM_ROWS * F16->ch + G_TERM_PAD + 4;
    int wx = (g_w - ww) / 2, wy = G_TOPBAR_H + (g_h - G_TOPBAR_H - G_BOTBAR_H - wh) / 2;
    glass(wx, wy, ww, wh, 1);
    // 제목 표시줄
    gfx_fill_rect_a(wx + 1, wy + G_TERM_TITLE_H - 1, ww - 2, 1, G_ACCENT, 40);
    gfx_disc(wx + 26, wy + 20, 5, G_ACCENT, 255);
    gfx_disc(wx + 44, wy + 20, 5, G_ACCENT_DIM, 200);
    gfx_disc(wx + 62, wy + 20, 5, G_TEXT_MUTE, 200);
    text_center(F16, wx + ww / 2, wy + 10, "terra@terraOS  -  shell", G_TEXT_DIM, 255, 1);

    int tx = wx + G_TERM_PAD, ty = wy + G_TERM_TITLE_H + 6;
    for (int r = 0; r < G_TERM_ROWS; ++r) {
        for (int c = 0; c < G_TERM_COLS; ++c) {
            uint16_t cell = shadow[(TERM_R0 + r) * SH_COLS + TERM_C0 + c];
            uint8_t ch = (uint8_t)cell, attr = (uint8_t)(cell >> 8);
            if (ch == ' ' || ch == 0) continue;
            uint32_t col = vga_color(attr & 15);
            int px = tx + c * F16->cw, py = ty + r * F16->ch;
            if (ch >= 0x20 && ch <= 0x7E) gfx_glyph(F16, px, py, ch, col, 255);
            else if (!draw_cp437(px, py, ch, col)) gfx_glyph(F16, px, py, '?', col, 255);
        }
    }
    // 깜박이는 커서 (블록)
    if ((ms / 500) & 1) {
        int c = cursor_col - TERM_C0, r = cursor_row - TERM_R0;
        if (c >= 0 && c < G_TERM_COLS && r >= 0 && r < G_TERM_ROWS) {
            int px = tx + c * F16->cw, py = ty + r * F16->ch;
            gfx_shadow(px, py + 2, F16->cw, F16->ch - 4, 0, 6, 0, 0, G_ACCENT, 90);
            gfx_fill_rect_a(px, py + 2, F16->cw, F16->ch - 4, G_ACCENT, 210);
        }
    }
}

// --- 대시보드 -----------------------------------------------------------------------

static const char* state_name(int s) {
    return s == 0 ? "READY" : s == 1 ? "RUNNING" : s == 2 ? "SLEEPING" : "DONE";
}

static uint32_t disp_frames = 0, disp_heap = 0;

static void mem_row(int x, int y, int w, const char* label, uint32_t used, uint32_t total, uint32_t* disp) {
    uint32_t target = total >= 1024 ? (used / 1024) * 1000 / (total / 1024) : 0;
    if (target > 1000) target = 1000;
    uint32_t v = smooth(disp, target);
    gfx_text(F16, x, y, label, G_TEXT_DIM, 255, 2);
    char buf[40], *p = put_dec(buf, v / 10);
    p = put_str(p, ".");
    p = put_dec(p, v % 10);
    put_str(p, " %");
    text_right(F24, x + w, y - 6, buf, v > 900 ? G_WARN : G_TEXT, 255, 0);
    bar(x, y + 28, w, 10, v);
    p = put_dec(buf, used / 1024);
    p = put_str(p, " / ");
    p = put_dec(p, total / 1024);
    put_str(p, " KB");
    gfx_text(F16, x, y + 46, buf, G_TEXT_MUTE, 255, 0);
}

static void kv(int x, int y, const char* k, const char* v, uint32_t vc) {
    gfx_text(F16, x, y, k, G_TEXT_DIM, 255, 2);
    gfx_text(F16, x + 138, y, v, vc, 255, 0);
}

static void dashboard(uint32_t ms) {
    (void)ms;
    int pw = (g_w - 2 * G_MARGIN - 24) / 2;
    int y1 = G_TOPBAR_H + 28, h1 = 244;
    int x1 = G_MARGIN, x2 = G_MARGIN + pw + 24;
    char buf[64], *p;

    // SYSTEM
    glass(x1, y1, pw, h1, 1);
    panel_title(x1, y1, "SYSTEM");
    time_format_seconds(time_get_seconds(), buf, sizeof(buf));
    gfx_text(F16, x1 + 28, y1 + 56, "UPTIME", G_TEXT_DIM, 255, 2);
    gfx_text_glow(F24, x1 + 28 + 138, y1 + 50, buf, G_ACCENT, G_ACCENT, 255, 2);
    kv(x1 + 28, y1 + 96, "KERNEL", "terraOS 1.0", G_TEXT);
    p = put_str(buf, "x86-32  ");
    p = put_dec(p, (uint32_t)smp_get_cpu_count());
    put_str(p, " core   PIT 100 Hz");
    kv(x1 + 28, y1 + 126, "CPU", buf, G_TEXT);
    p = put_dec(buf, (uint32_t)g_w);
    p = put_str(p, " x ");
    p = put_dec(p, (uint32_t)g_h);
    put_str(p, " x 32   software");
    kv(x1 + 28, y1 + 156, "DISPLAY", buf, G_TEXT);
    p = put_dec(buf, g_fps);
    put_str(p, " fps");
    kv(x1 + 28, y1 + 186, "RENDER", buf, G_ACCENT);

    // MEMORY
    glass(x2, y1, pw, h1, 1);
    panel_title(x2, y1, "MEMORY");
    uint32_t total = 0, used = 0, ht = 0, hu = 0, hf = 0;
    memory_get_info(&total, &used);
    heap_get_info(&ht, &hu, &hf);
    mem_row(x2 + 28, y1 + 58, pw - 56, "FRAMES", used, total, &disp_frames);
    mem_row(x2 + 28, y1 + 134, pw - 56, "HEAP", hu, ht, &disp_heap);
    p = put_dec(buf, gfx_ram_kb() / 1024);
    p = put_str(p, " MiB RAM    kernel end ");
    put_hex(p, (uint32_t)&_kernel_end);
    gfx_text(F16, x2 + 28, y1 + h1 - 30, buf, G_TEXT_MUTE, 255, 0);

    // TASKS
    int y2 = y1 + h1 + 24, h2 = 54 + 34 + 8 * 28 + 24;
    int w2 = g_w - 2 * G_MARGIN;
    glass(G_MARGIN, y2, w2, h2, 1);
    panel_title(G_MARGIN, y2, "TASKS");
    int cx = G_MARGIN + 28, ry = y2 + 54;
    gfx_text(F16, cx, ry, "PID", G_TEXT_MUTE, 255, 2);
    gfx_text(F16, cx + 90, ry, "NAME", G_TEXT_MUTE, 255, 2);
    gfx_text(F16, cx + 440, ry, "STATE", G_TEXT_MUTE, 255, 2);
    gfx_text(F16, cx + 700, ry, "PRIO", G_TEXT_MUTE, 255, 2);
    gfx_fill_rect_a(cx, ry + 24, w2 - 56, 1, G_ACCENT, 50);
    int n = task_get_count(), rows = (h2 - 54 - 34) / 28, row = 0;
    for (int i = -1; i < n && row < rows; ++i, ++row) {
        const char* name = "kernel shell";
        uint32_t pid = 0;
        int st = 1, prio = 0;
        if (i >= 0 && !task_get_info(i, &name, &pid, &st, &prio)) { --row; continue; }
        int yy = ry + 32 + row * 28;
        uint32_t sc = st == 1 ? G_ACCENT : (st >= 2 ? G_TEXT_MUTE : G_TEXT_DIM);
        gfx_disc(cx - 12, yy + 10, 3, sc, 255);
        put_dec(buf, pid);
        gfx_text(F16, cx, yy, buf, G_TEXT, 255, 0);
        gfx_text(F16, cx + 90, yy, name, G_TEXT, 255, 0);
        gfx_text(F16, cx + 440, yy, state_name(st), sc, 255, 0);
        put_dec(buf, (uint32_t)prio);
        gfx_text(F16, cx + 700, yy, buf, G_TEXT, 255, 0);
    }
    if (n == 0) gfx_text(F16, cx + 90, ry + 68, "no other tasks scheduled", G_TEXT_MUTE, 255, 0);

    text_center(F16, g_w / 2, g_h - G_BOTBAR_H - 32, "press any key to return", G_TEXT_MUTE, 255, 2);
}

// --- 프레임 ---------------------------------------------------------------------------

static void fps_account(void) {
    ++g_frames;
    uint32_t t = (uint32_t)timer_ticks;
    if (t - g_fps_tick >= 100) {
        g_fps = g_frames * 100 / (t - g_fps_tick);
        g_frames = 0;
        g_fps_tick = t;
        // QEMU -debugcon(포트 0xE9) 로 측정값을 내보낸다 (실제 HW 에서는 무해)
        char b[32], *p = put_str(b, "gfx fps=");
        p = put_dec(p, g_fps);
        *p++ = '\n';
        for (char* q = b; q < p; ++q) outb(0xE9, (uint8_t)*q);
    }
}

static void compose_frame(void) {
    uint32_t ms = now_ms();
    gfx_restore_background();
    animated_background(ms);
    top_bar(ms);
    if (g_view == VIEW_DASH) {
        dashboard(ms);
        bottom_bar("any key", "back to shell");
    } else {
        terminal_window(ms);
        bottom_bar("help", "commands");
    }
}

static void present_frame(void) {
    gfx_present();
    fps_account();
}

// 키 입력을 기다리는 동안 호출된다.
void gui_idle(void) {
    if (!g_active || g_view == VIEW_BOOT) return;
    uint32_t t = (uint32_t)timer_ticks;
    if (t - g_last_tick < G_FRAME_TICKS) return;
    g_last_tick = t;
    compose_frame();
    present_frame();
}

// --- 부팅 ---------------------------------------------------------------------------

#define BOOT_MAX 16
#define BOOT_STEPS 12
static struct { const char* name; char detail[28]; int has_detail; uint32_t t0; } bl[BOOT_MAX];
static int bl_n = 0;
static uint32_t bp_disp = 0;            // 표시용 진행도 (Q8 단계 수)
static uint32_t boot_fade = 0;          // 검정 오버레이 알파 (0..255)
static const char* boot_greet = 0;
static uint32_t greet_t0 = 0;

static int rtc_hour_now(void) { int h, m; return rtc_time(&h, &m) ? h : -1; }

static void boot_render(void) {
    uint32_t ms = now_ms();
    gfx_restore_background();
    animated_background(ms);

    int cx = g_w / 2, ry = 196, R = 98;
    uint32_t target = (uint32_t)bl_n * 256;
    if (bp_disp < target) { bp_disp += (target - bp_disp + 3) / 4; if (bp_disp > target) bp_disp = target; }
    int sweep = (int)(bp_disp * 360 / (BOOT_STEPS * 256));
    if (sweep > 360) sweep = 360;

    // 링: 트랙 + 글로우 + 진행 호 + 회전하는 짧은 호
    gfx_arc(cx, ry, R, 8, 0, 360, 0xFFFFFF, 24);
    if (sweep > 4) {
        gfx_arc(cx, ry, R + 5, 18, 0, sweep, G_ACCENT, 26);
        gfx_arc(cx, ry, R + 2, 12, 0, sweep, G_ACCENT, 60);
        gfx_arc(cx, ry, R, 8, 0, sweep, G_ACCENT, 255);
    }
    int spin = (int)(ms / 6 % 360);
    gfx_arc(cx, ry, R - 22, 3, spin, 80, G_ACCENT, 150);
    gfx_arc(cx, ry, R - 22, 3, spin + 180, 40, G_ACCENT, 90);
    char pct[8];
    uint32_t pc = bp_disp * 100 / (BOOT_STEPS * 256);
    if (pc > 100) pc = 100;
    char* p = put_dec(pct, pc);
    put_str(p, "%");
    text_center(F24, cx, ry - 16, pct, G_TEXT, 255, 0);

    // 로고
    int lw = text_w(F24, "TERRA OS", 12);
    gfx_text_glow(F24, cx - lw / 2, 318, "TERRA OS", G_ACCENT, G_ACCENT, 255, 12);
    text_center(F16, cx, 358, "F.R.I.D.A.Y.   I N T E R F A C E", G_TEXT_DIM, 255, 2);

    // 서브시스템 라인 (페이드 인 + 살짝 위로 올라옴)
    int x0 = cx - 215, w = 430;
    for (int i = 0; i < bl_n; ++i) {
        uint32_t age = ms - bl[i].t0;
        uint32_t a = age >= 260 ? 255 : age * 255 / 260;
        int y = 404 + i * 22 + (int)((255 - a) / 40);
        gfx_disc(x0 + 5, y + 10, 3, G_ACCENT, a);
        gfx_text(F16, x0 + 20, y, bl[i].name, G_TEXT, a, 0);
        if (bl[i].has_detail) text_right(F16, x0 + w, y, bl[i].detail, G_TEXT_DIM, a, 0);
    }
    if (boot_greet) {
        uint32_t age = ms - greet_t0;
        uint32_t a = age >= 400 ? 255 : age * 255 / 400;
        const char* tail = "All systems nominal.";
        int gw = text_w(F24, boot_greet, 0), tw = text_w(F16, tail, 0);
        int gx = cx - (gw + 16 + tw) / 2;
        gfx_text_glow(F24, gx, 690, boot_greet, G_ACCENT, G_ACCENT, a, 0);
        gfx_text(F16, gx + gw + 16, 696, tail, G_TEXT, a, 0);
    }
    if (boot_fade) gfx_fill_rect_a(0, 0, g_w, g_h, G_BLACK, boot_fade);
}

static void boot_frame(void) {
    boot_render();
    gfx_present();
}

// 애니메이션을 돌리며 ms 동안 대기. 키가 눌리면 1 (skippable 일 때)
int gui_delay_ms(uint32_t ms, int skippable) {
    if (!g_active) return 0;
    if (!g_timer_ready) { if (g_view == VIEW_BOOT) boot_frame(); return 0; }
    uint32_t target = (uint32_t)timer_ticks + (ms + 9) / 10;
    while ((uint32_t)timer_ticks < target) {
        uint32_t t = (uint32_t)timer_ticks;
        if (skippable && ui_poll_key()) return 1;
        if (g_view == VIEW_BOOT) boot_frame();
        while ((uint32_t)timer_ticks - t < G_FRAME_TICKS && (uint32_t)timer_ticks < target) {
            __asm__ volatile("hlt");
        }
    }
    return 0;
}

void gui_boot_begin(void) {
    g_view = VIEW_BOOT;
    bl_n = 0;
    bp_disp = 0;
    boot_fade = 0;
    boot_greet = 0;
    boot_frame();
}

static int boot_skipped = 0;

void gui_boot_step(const char* name, const char* detail) {
    if (bl_n < BOOT_MAX) {
        bl[bl_n].name = name;
        // 호출자가 같은 버퍼를 재사용하므로 문자열을 복사해 둔다
        bl[bl_n].has_detail = detail != 0;
        for (int k = 0; k < 27 && detail && detail[k]; ++k) { bl[bl_n].detail[k] = detail[k]; bl[bl_n].detail[k + 1] = 0; }
        if (detail && !detail[0]) bl[bl_n].detail[0] = 0;
        bl[bl_n].t0 = now_ms();
        ++bl_n;
    }
    if (!boot_skipped) boot_skipped = gui_delay_ms(170, 1);
    else boot_frame();
}

static void fade_to_black(void) {
    for (uint32_t a = 0; a <= 255; a += 51) { boot_fade = a; boot_frame(); }
}

void gui_boot_end(void) {
    int h = rtc_hour_now();
    boot_greet = "Hello.";
    if (h >= 5 && h < 12) boot_greet = "Good morning.";
    else if (h >= 12 && h < 18) boot_greet = "Good afternoon.";
    else if (h >= 0) boot_greet = "Good evening.";
    greet_t0 = now_ms();
    bp_disp = BOOT_STEPS * 256;
    if (!boot_skipped) gui_delay_ms(1500, 1);
    else boot_frame();
    fade_to_black();

    boot_fade = 0;
    g_view = VIEW_DESKTOP;
    console_clear_window(0x0F);
    // 데스크톱 페이드 인
    for (int a = 255; a >= 0; a -= 51) {
        compose_frame();
        gfx_fill_rect_a(0, 0, g_w, g_h, G_BLACK, (uint32_t)a);
        gfx_present();
    }
    g_last_tick = (uint32_t)timer_ticks;
}

// --- 초기화 / 대시보드 진입 ---------------------------------------------------------

int gui_init(uint32_t mbi) {
    if (!gfx_init(mbi)) return 0;
    g_w = gfx_width();
    g_h = gfx_height();
    for (int i = 0; i < SH_COLS * SH_ROWS; ++i) shadow[i] = (uint16_t)(' ' | (0x0F << 8));
    console_use_shadow(shadow);
    console_set_window(TERM_R0, TERM_R0 + G_TERM_ROWS - 1, TERM_C0, TERM_C0 + G_TERM_COLS - 1);
    build_background();
    g_active = 1;
    return 1;
}

void gui_status_screen(void) {
    g_view = VIEW_DASH;
    disp_frames = disp_heap = 0;
    for (;;) {
        uint32_t t = (uint32_t)timer_ticks;
        compose_frame();
        present_frame();
        if (ui_poll_key()) break;
        while ((uint32_t)timer_ticks - t < G_FRAME_TICKS) __asm__ volatile("hlt");
    }
    g_view = VIEW_DESKTOP;
    console_clear_window(0x0F);
}
