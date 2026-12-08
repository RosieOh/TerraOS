// kernel/gui.c - 그래픽 모드 UI ("FRIDAY" 디자인 언어: 차분한 프리미엄 다크)
//  - 부팅 화면: 근검정 바탕 + 은은한 블루 글로우, 가벼운 제품명, 헤어라인 진행바, 서브시스템 라인
//  - 홈: 큰 시계 + 인사말 + 명령 바(셸 입력) + 바로가기 타일 + FRIDAY 카드 / 셸: 터미널 창 / 상태: 카드 대시보드
//  - 상단 탭 스트립 + 툴바형 상태 행
// 색/치수/모션 값은 gtheme.h 에만 있다. 콘솔 출력은 console.c 의 RAM 섀도 버퍼(80x25 셀)에 쌓이고,
// 여기서 안티앨리어싱 폰트로 그린다. 홈의 명령 바는 같은 섀도 버퍼의 현재 입력 줄을 보여준다.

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

#define F_CAP    (&gfont_cap12)
#define F_BODY   (&gfont_body15)
#define F_BODYM  (&gfont_bodym15)
#define F_TITLE  (&gfont_title20)
#define F_LIGHT  (&gfont_light40)
#define F_CLOCK  (&gfont_clock112)
#define F_MONO   (&gfont_16)

// 섀도 콘솔: 80x25 셀 (콘솔은 이 버퍼에 쓴다). 터미널 창은 행 2~22, 열 2~77 영역을 보여준다.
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

enum { VIEW_HOME, VIEW_SHELL, VIEW_DASH, VIEW_BOOT };
static int g_view = VIEW_HOME;
static int g_prev_view = VIEW_HOME;       // 대시보드에서 돌아갈 화면
static uint32_t g_view_t0 = 0;            // 화면 전환 시각 (등장 모션 기준)

int gui_active(void) { return g_active; }
void gui_timer_ready(void) { g_timer_ready = 1; }
static uint32_t now_ms(void) { return (uint32_t)timer_ticks * 10u; }

static void set_view(int v) { g_view = v; g_view_t0 = now_ms(); }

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
static char* put_pct10(char* d, uint32_t v10) {           // 0.1 단위 -> "12.3"
    d = put_dec(d, v10 / 10);
    *d++ = '.';
    return put_dec(d, v10 % 10);
}
static int str_eq(const char* a, const char* b) {
    while (*a && *a == *b) { ++a; ++b; }
    return *a == *b;
}
static int str_prefix(const char* s, const char* p) {      // p 가 s 의 앞부분이면 1
    while (*p) { if (*s++ != *p++) return 0; }
    return 1;
}

// --- 모션: 항목별 등장(페이드 + 위로 6px, ease-out, 30ms 간격) -------------------------
// item_begin() 이후의 모든 그리기에 투명도/오프셋이 적용된다. 0 을 반환하면 아직 보이지 않는 항목이다.

static uint32_t g_ma = 255;     // 현재 항목 불투명도 0..255
static int      g_dy = 0;       // 현재 항목 y 오프셋 (등장 중 아래에서 올라옴)

static int item_begin(int idx) {
    int age = (int)(now_ms() - g_view_t0) - idx * G_RISE_STAGGER;
    if (age <= 0) { g_ma = 0; g_dy = G_RISE_PX; return 0; }
    if (age >= G_RISE_MS) { g_ma = 255; g_dy = 0; return 1; }
    int p = age * 256 / G_RISE_MS, q = 256 - p;
    int e = 256 - q * q * q / 65536;                        // ease-out cubic (0..256)
    g_ma = (uint32_t)(e * 255 / 256);
    g_dy = (256 - e) * G_RISE_PX / 256;
    return g_ma != 0;
}
static void item_end(void) { g_ma = 255; g_dy = 0; }

static uint32_t MA(uint32_t a) { return a * g_ma / 255; }

static void u_rect(int x, int y, int w, int h, uint32_t c, uint32_t a) { gfx_fill_rect_a(x, y + g_dy, w, h, c, MA(a)); }
static void u_rr(int x, int y, int w, int h, int r, uint32_t c, uint32_t a) { gfx_fill_rrect(x, y + g_dy, w, h, r, c, MA(a)); }
static void u_stroke(int x, int y, int w, int h, int r, int t, uint32_t c, uint32_t a) {
    gfx_stroke_rrect(x, y + g_dy, w, h, r, t, c, MA(a));
}
static void u_disc(int cx, int cy, int r, uint32_t c, uint32_t a) { gfx_disc(cx, cy + g_dy, r, c, MA(a)); }
static void u_arc(int cx, int cy, int r, int t, int s, int sw, uint32_t c, uint32_t a) {
    gfx_arc(cx, cy + g_dy, r, t, s, sw, c, MA(a));
}
static int u_text(const gfont_t* f, int x, int y, const char* s, uint32_t c, uint32_t a, int sp) {
    return gfx_text(f, x, y + g_dy, s, c, MA(a), sp);
}
static int tw(const gfont_t* f, const char* s, int sp) { return gfx_text_width(f, s, sp); }
static void u_text_r(const gfont_t* f, int xr, int y, const char* s, uint32_t c, uint32_t a, int sp) {
    u_text(f, xr - tw(f, s, sp), y, s, c, a, sp);
}
static void u_text_c(const gfont_t* f, int xc, int y, const char* s, uint32_t c, uint32_t a, int sp) {
    u_text(f, xc - tw(f, s, sp) / 2, y, s, c, a, sp);
}
// 높이 h 인 상자 안에서 글자(대문자 높이 기준)를 세로 가운데에 놓았을 때의 줄 상단 y
static int ty_mid(const gfont_t* f, int by, int h) { return by + h / 2 + f->baseline * 3 / 8 - f->baseline; }

// --- 위젯 ---------------------------------------------------------------------------

// 숨쉬는 오브: 10px 점 + 부드러운 후광 (불투명도가 1초 주기로 숨쉼)
static void orb(int cx, int cy, uint32_t color, uint32_t ms) {
    uint32_t pulse = (uint32_t)(215 + 40 * gfx_sin((int)(ms * 360 / G_PULSE_MS)) / 4096);
    u_disc(cx, cy, 14, color, 9 * pulse / 255);
    u_disc(cx, cy, 10, color, 20 * pulse / 255);
    u_disc(cx, cy, 5, color, pulse);
}

static void card(int x, int y, int w, int h) {
    u_rr(x, y, w, h, G_R_CARD, G_CARD, G_CARD_ALPHA);
    u_stroke(x, y, w, h, G_R_CARD, 1, G_HAIRLINE, G_HAIRLINE_A);
}

static void hairline(int x, int y, int w) { u_rect(x, y, w, 1, G_HAIRLINE, 17); }

// 알약 칩. kind: 0 = 보통, 1 = 포인트(채움, 어두운 글자), 2 = hot(앰버), 3 = ok(초록), 4 = 틴트(블루)
static int pill(int x, int y, int h, const char* label, const gfont_t* f, int kind, int dot) {
    int pad = h / 2 + 2, dw = dot ? 14 : 0;
    int w = tw(f, label, 0) + 2 * pad + dw - (h / 2 - 4);
    uint32_t fg = G_MUTED, bg = 0xFFFFFF, bga = 15, ba = 0, bc = G_HAIRLINE;
    if (kind == 1) { fg = G_ON_ACCENT; bg = G_ACCENT; bga = 255; }
    else if (kind == 2) { fg = G_HOT; bg = G_HOT; bga = 26; bc = G_HOT; ba = 70; }
    else if (kind == 3) { fg = G_OK; bg = G_OK; bga = 26; bc = G_OK; ba = 60; }
    else if (kind == 4) { fg = G_ACCENT; bg = G_ACCENT; bga = G_TINT_A; bc = G_ACCENT; ba = 70; }
    else { ba = G_HAIRLINE_A; }
    u_rr(x, y, w, h, h / 2, bg, bga);
    if (kind != 1) u_stroke(x, y, w, h, h / 2, 1, bc, ba);
    int tx = x + pad - (h / 2 - 4) / 2;
    if (dot) { u_disc(tx + 3, y + h / 2, 3, kind == 1 ? G_ON_ACCENT : fg, 255); tx += dw; }
    u_text(f, tx, ty_mid(f, y, h), label, fg, 255, 0);
    return w;
}

static uint32_t smooth(uint32_t* disp, uint32_t target) {   // 지수 이동 평균 (1000 단위)
    int d = (int)target - (int)*disp;
    *disp = (uint32_t)((int)*disp + (d * 3 + (d > 0 ? 7 : -7)) / 10);
    return *disp;
}

// --- 배경: 거의 검정 + 상단의 은은한 방사형 블루 글로우 (한 번만 만들어 배경 레이어에 캐시) ------

static void build_background(void) {
    static const uint8_t bayer[16] = {0, 8, 2, 10, 12, 4, 14, 6, 3, 11, 1, 9, 15, 7, 13, 5};
    uint32_t* b = gfx_backbuffer();
    int cx = g_w / 2;
    int rx = g_w * 62 / 100, ry = g_h * 60 / 100;            // 상단 중앙에서 위/아래로 번지는 타원, 60% 에서 투명
    int br = (int)(G_BG >> 16 & 255), bgc = (int)(G_BG >> 8 & 255), bb = (int)(G_BG & 255);
    int ar = (int)(G_ACCENT >> 16 & 255) - br, ag = (int)(G_ACCENT >> 8 & 255) - bgc, ab = (int)(G_ACCENT & 255) - bb;
    for (int y = 0; y < g_h; ++y) {
        int ny = y * 256 / ry;
        for (int x = 0; x < g_w; ++x) {
            int nx = (x - cx) * 256 / rx;
            int r2 = (nx * nx + ny * ny) >> 8;                // 1.0 == 256
            uint32_t c = G_BG;
            if (r2 < 256) {
                int t = 256 - r2;                             // 부드러운 감쇠 (t^2)
                int a16 = (int)((uint32_t)G_GLOW_A * (uint32_t)(t * t) / 255u);   // Q16 알파
                int dth = bayer[(y & 3) * 4 + (x & 3)] * 4096 + 2048;             // 4x4 디더: 밴딩 방지
                int r = (br * 65536 + ar * a16 + dth) >> 16;
                int g = (bgc * 65536 + ag * a16 + dth) >> 16;
                int bl = (bb * 65536 + ab * a16 + dth) >> 16;
                c = (uint32_t)((r << 16) | (g << 8) | bl);
            }
            b[y * g_w + x] = c;
        }
    }
    gfx_save_background();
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
// 프레임마다 포트 IO 를 하지 않도록 0.5초 캐시
static int g_rtc_ok = 0, g_rtc_h = 0, g_rtc_m = 0;
static uint32_t g_rtc_at = 0xFFFFFFFFu;
static int rtc_cached(int* hh, int* mm) {
    uint32_t ms = now_ms();
    if (g_rtc_at == 0xFFFFFFFFu || ms - g_rtc_at >= 500) {
        g_rtc_ok = rtc_time(&g_rtc_h, &g_rtc_m);
        g_rtc_at = ms;
    }
    *hh = g_rtc_h; *mm = g_rtc_m;
    return g_rtc_ok;
}
static const char* greeting_for_hour(int h) {
    if (h >= 5 && h < 12) return "Good morning";
    if (h >= 12 && h < 18) return "Good afternoon";
    return "Good evening";                                    // 18~04
}

// --- 크롬: 탭 스트립 + 툴바형 상태 행 ----------------------------------------------------

static void glow_line(int x, int y, int w) {                 // 활성 탭 위의 2px 포인트 선 + 부드러운 후광
    u_rect(x, y + 2, w, 1, G_ACCENT, 38);
    u_rect(x, y + 3, w, 1, G_ACCENT, 18);
    u_rect(x, y + 4, w, 1, G_ACCENT, 8);
    u_rect(x, y - 1, w, 1, G_ACCENT, 28);
    u_rect(x, y, w, 2, G_ACCENT, 255);
}

static int tab(int x, const char* label, int active) {
    int w = tw(F_BODYM, label, 0) + 36;
    if (active) {
        u_rr(x, 7, w, 30, G_R_CONTROL, G_SURFACE_1, 255);
        u_stroke(x, 7, w, 30, G_R_CONTROL, 1, G_HAIRLINE, G_HAIRLINE_A);
        glow_line(x + 10, 7, w - 20);
    }
    u_text(F_BODYM, x + 18, ty_mid(F_BODYM, 7, 30), label, active ? G_TEXT : G_DIM, 255, 0);
    return w;
}

static void chrome(uint32_t ms) {
    g_ma = 255; g_dy = 0;
    // 탭 스트립 (SURFACE_0) + 툴바 (SURFACE_1, 활성 탭과 이어진다)
    gfx_fill_rect_a(0, 0, g_w, G_TABSTRIP_H, G_SURFACE_0, 255);
    gfx_fill_rect_a(0, G_TABSTRIP_H, g_w, G_TOOLBAR_H, G_SURFACE_1, 255);
    gfx_fill_rect_a(0, G_CHROME_H - 1, g_w, 1, G_HAIRLINE, G_HAIRLINE_A);
    gfx_fill_rect_a(0, G_TABSTRIP_H - 1, g_w, 1, G_HAIRLINE, 12);

    orb(26, 22, G_ACCENT, ms);
    int x = 44;
    x = u_text(F_BODYM, x, ty_mid(F_BODYM, 0, G_TABSTRIP_H), "TerraOS", G_TEXT, 255, 0) + 26;
    x += tab(x, "Home", g_view == VIEW_HOME) + 4;
    x += tab(x, "Shell", g_view == VIEW_SHELL) + 4;
    tab(x, "Status", g_view == VIEW_DASH);

    // 오른쪽: 초록 "OK" 알약 + (읽을 수 있으면) RTC 시각
    int xr = g_w - 22;
    int hh, mm;
    if (rtc_cached(&hh, &mm)) {
        char c[8] = {(char)('0' + hh / 10), (char)('0' + hh % 10), ':', (char)('0' + mm / 10), (char)('0' + mm % 10), 0};
        u_text_r(F_BODYM, xr, ty_mid(F_BODYM, 0, G_TABSTRIP_H), c, G_MUTED, 255, 0);
        xr -= tw(F_BODYM, c, 0) + 18;
    }
    int pw = tw(F_CAP, "System OK", 0) + 38;
    pill(xr - pw, 10, 24, "System OK", F_CAP, 3, 1);

    // 툴바: 주소(경로) 알약 + 측정값 알약
    const char* where = g_view == VIEW_HOME ? "terra://home" : g_view == VIEW_SHELL ? "terra://shell" : "terra://status";
    int ay = G_TABSTRIP_H + 7, ah = 30;
    int aw = 340;
    gfx_fill_rrect(22, ay, aw, ah, ah / 2, 0xFFFFFF, 13);
    gfx_stroke_rrect(22, ay, aw, ah, ah / 2, 1, G_HAIRLINE, G_HAIRLINE_A);
    gfx_disc(40, ay + ah / 2, 3, G_OK, 255);
    gfx_text(F_BODY, 54, ty_mid(F_BODY, ay, ah), where, G_MUTED, 255, 0);

    char buf[32], *p;
    uint32_t total = 0, used = 0;
    memory_get_info(&total, &used);
    int xr2 = g_w - 22;
    p = put_str(buf, "FPS ");
    put_dec(p, g_fps);
    int w1 = pill(xr2 - (tw(F_CAP, buf, 0) + 24), ay, ah, buf, F_CAP, 0, 0);
    xr2 -= w1 + 8;
    p = put_str(buf, "Memory ");
    p = put_dec(p, total ? (used / 1024) * 100 / (total / 1024 ? total / 1024 : 1) : 0);
    put_str(p, "%");
    int w2 = pill(xr2 - (tw(F_CAP, buf, 0) + 24), ay, ah, buf, F_CAP, 4, 0);
    xr2 -= w2 + 8;
    time_format_seconds(time_get_seconds(), buf + 3, (int)sizeof(buf) - 3);
    buf[0] = 'U'; buf[1] = 'p'; buf[2] = ' ';
    pill(xr2 - (tw(F_CAP, buf, 0) + 24), ay, ah, buf, F_CAP, 0, 0);
}

// --- 홈 -----------------------------------------------------------------------------

// 섀도 버퍼의 현재 입력 줄 (프롬프트 '►'(0x10) 뒤부터 커서 앞까지)
static int home_input(char* out, int max) {
    int r = cursor_row, n = 0, start = -1;
    if (r < 0 || r >= SH_ROWS) { out[0] = 0; return 0; }
    for (int c = cursor_col - 1; c >= 0; --c) {
        if ((uint8_t)shadow[r * SH_COLS + c] == 0x10) { start = c + 2; break; }
    }
    if (start >= 0) {
        for (int c = start; c < cursor_col && n < max - 1; ++c) {
            uint8_t ch = (uint8_t)shadow[r * SH_COLS + c];
            out[n++] = (ch >= 0x20 && ch <= 0x7E) ? (char)ch : '?';
        }
    }
    out[n] = 0;
    return n;
}

static void command_bar(int x, int y, int w, int h, const char* text, uint32_t ms) {
    u_rr(x, y, w, h, G_R_INPUT, G_SURFACE_1, 235);
    u_stroke(x - 3, y - 3, w + 6, h + 6, G_R_INPUT + 3, 3, G_ACCENT, 34);      // 포커스 후광 (3px)
    u_stroke(x, y, w, h, G_R_INPUT, 1, G_ACCENT, 190);                           // 포커스 테두리
    u_text(F_TITLE, x + 20, ty_mid(F_TITLE, y, h), ">", G_ACCENT, 255, 0);
    int tx = x + 48;
    if (text[0]) {
        tx = u_text(F_TITLE, tx, ty_mid(F_TITLE, y, h), text, G_TEXT, 255, 0);
    } else {
        u_text(F_BODY, tx + 3, ty_mid(F_BODY, y, h), "Type a command, then press Enter", G_DIM, 255, 0);
    }
    if ((ms / 530) & 1) u_rect(tx + 1 - (text[0] ? 0 : 0), y + 14, 2, h - 28, G_ACCENT, 255);   // 가는 캐럿
    int kw = tw(F_CAP, "Enter", 0) + 18;
    u_rr(x + w - kw - 14, y + (h - 24) / 2, kw, 24, G_R_CONTROL - 2, 0xFFFFFF, 15);
    u_text(F_CAP, x + w - kw - 14 + 9, ty_mid(F_CAP, y + (h - 24) / 2, 24), "Enter", G_DIM, 255, 0);
}

static void tile(int x, int y, int w, int h, const char* mono, const char* label, const char* sub, int lift) {
    int yy = lift ? y - G_HOVER_PX : y;
    u_rr(x, yy, w, h, G_R_TILE, lift ? G_SURFACE_2 : G_SURFACE_1, 215);
    u_stroke(x, yy, w, h, G_R_TILE, 1, lift ? G_ACCENT : G_HAIRLINE, lift ? 120 : G_HAIRLINE_A);
    int mx = x + 18, my = yy + 16, ms = 40;
    u_rr(mx, my, ms, ms, 12, G_ACCENT, G_TINT_STRONG_A);                          // 포인트 틴트 모노그램 사각형
    u_text_c(F_TITLE, mx + ms / 2, ty_mid(F_TITLE, my, ms), mono, G_ACCENT, 255, 0);
    u_text(F_BODYM, x + 18, yy + 64, label, G_TEXT, 255, 0);
    u_text_r(F_CAP, x + w - 14, yy + 18, sub, G_DIM, 255, 0);
}

static void home_view(uint32_t ms) {
    int cx = g_w / 2, x0 = cx - G_PAGE_W / 2, y0 = G_CHROME_H;
    char buf[64], inp[64];
    int hh, mm, have = rtc_cached(&hh, &mm), idx = 0;

    // 큰 시계 (ExtraLight, 숫자 폭 고정, 좁은 자간) + 인사말. RTC 를 못 읽으면 시계 대신 가동 시간을 보여준다.
    if (item_begin(idx++)) {
        if (have) {
            buf[0] = (char)('0' + hh / 10); buf[1] = (char)('0' + hh % 10); buf[2] = ':';
            buf[3] = (char)('0' + mm / 10); buf[4] = (char)('0' + mm % 10); buf[5] = 0;
        } else {
            uint32_t s = time_get_seconds();
            buf[0] = (char)('0' + (s / 600) % 6); buf[1] = (char)('0' + (s / 60) % 10); buf[2] = ':';
            buf[3] = (char)('0' + (s % 60) / 10); buf[4] = (char)('0' + s % 10); buf[5] = 0;
        }
        int x = cx - tw(F_CLOCK, buf, -5) / 2;
        for (int i = 0; buf[i]; ++i) {                          // 콜론은 천천히 숨쉰다
            char one[2] = {buf[i], 0};
            uint32_t a = 255;
            if (buf[i] == ':') a = (uint32_t)(170 + 85 * (gfx_sin((int)(ms * 360 / 2000)) + 4096) / 8192);
            x = u_text(F_CLOCK, x, y0 + 4, one, G_TEXT, a, -5);
        }
    }
    if (item_begin(idx++)) {
        char* p;
        if (have) { p = put_str(buf, greeting_for_hour(hh)); put_str(p, ", terra"); }
        else      { put_str(buf, "Clock unavailable - showing uptime (mm:ss)"); }
        u_text_c(F_BODY, cx, y0 + 140, buf, G_MUTED, 255, 0);
    }

    // 명령 바 (셸 입력) - 포커스 상태
    int by = y0 + 176;
    int n = home_input(inp, (int)sizeof(inp));
    if (item_begin(idx++)) command_bar(x0, by, G_PAGE_W, 52, inp, ms);

    // 바로가기 타일 4개 (입력과 맞는 타일은 1px 들어올림)
    static const struct { const char* mono; const char* label; const char* cmd; const char* sub; } T[4] = {
        {"Sh", "Shell",  "shell",   "terminal"}, {"St", "Status", "status", "dashboard"},
        {"Ta", "Tasks",  "ps",      "processes"}, {"Me", "Memory", "meminfo", "heap"},
    };
    int tgap = 14, tws = (G_PAGE_W - 3 * tgap) / 4, ty = by + 52 + 24;
    for (int i = 0; i < 4; ++i) {
        if (!item_begin(idx++)) continue;
        int lift = n > 0 && str_prefix(T[i].cmd, inp);
        tile(x0 + i * (tws + tgap), ty, tws, 92, T[i].mono, T[i].label, T[i].sub, lift);
    }

    // FRIDAY 카드: 헤더 + 시스템 행(헤어라인으로 구분) + 빠른 실행 칩
    int cy = ty + 92 + 24, ch = 44 + 4 * 36 + 60;
    if (item_begin(idx++)) {
        card(x0, cy, G_PAGE_W, ch);
        orb(x0 + 28, cy + 22, G_ACCENT, ms);
        u_text(F_BODYM, x0 + 46, ty_mid(F_BODYM, cy, 44), "FRIDAY", G_TEXT, 255, 0);
        u_text_r(F_CAP, x0 + G_PAGE_W - 22, ty_mid(F_CAP, cy, 44), "Live system", G_DIM, 255, 0);
    }
    uint32_t total = 0, used = 0, ht = 0, hu = 0, hf = 0;
    memory_get_info(&total, &used);
    heap_get_info(&ht, &hu, &hf);
    uint32_t mp = total >= 1024 ? (used / 1024) * 1000 / (total / 1024) : 0;
    static const char* const R_TXT[4] = {"System running", "Memory in use", "Tasks scheduled", "Display"};
    char c1[4][24], c3[4][40], *p;
    time_format_seconds(time_get_seconds(), c1[0], 24);
    p = put_pct10(c1[1], mp); put_str(p, "%");
    p = put_dec(c1[2], (uint32_t)task_get_count() + 1);
    p = put_dec(c1[3], g_fps); put_str(p, " fps");
    p = put_str(c3[0], "terraOS 1.0 - ");
    p = put_dec(p, (uint32_t)smp_get_cpu_count()); put_str(p, " core, PIT 100 Hz");
    p = put_dec(c3[1], used / 1024); p = put_str(p, " / "); p = put_dec(p, total / 1024); put_str(p, " KB frames");
    put_str(c3[2], "kernel shell + user tasks");
    p = put_dec(c3[3], (uint32_t)g_w); p = put_str(p, " x "); p = put_dec(p, (uint32_t)g_h); put_str(p, ", software");
    for (int i = 0; i < 4; ++i) {
        if (!item_begin(idx++)) continue;
        int ry = cy + 44 + i * 36;
        hairline(x0 + 20, ry, G_PAGE_W - 40);
        u_text(F_BODYM, x0 + 24, ty_mid(F_BODYM, ry, 36), c1[i], G_ACCENT, 255, 0);
        u_text(F_BODY, x0 + 132, ty_mid(F_BODY, ry, 36), R_TXT[i], G_TEXT, 255, 0);
        u_text_r(F_BODY, x0 + G_PAGE_W - 24, ty_mid(F_BODY, ry, 36), c3[i], G_MUTED, 255, 0);
    }
    if (item_begin(idx++)) {
        int ry = cy + 44 + 4 * 36;
        hairline(x0 + 20, ry, G_PAGE_W - 40);
        int x = x0 + 22, yy = ry + 13;
        x += pill(x, yy, 30, "status", F_BODYM, 1, 0) + 8;
        x += pill(x, yy, 30, "ps", F_BODYM, 0, 0) + 8;
        x += pill(x, yy, 30, "help", F_BODYM, 0, 0) + 8;
        x += pill(x, yy, 30, "clear", F_BODYM, 2, 0) + 8;
        u_text_r(F_CAP, x0 + G_PAGE_W - 24, ty_mid(F_CAP, ry, 56), "'home' returns here", G_DIM, 255, 0);
    }
    item_end();
}

// --- 셸 (터미널 창) -------------------------------------------------------------------

static uint32_t vga_color(uint8_t idx) {
    static const uint32_t pal[16] = {
        G_SURFACE_2, 0x7FA6E6, G_OK, G_ACCENT, 0xE57373, 0xC3A6FF, G_HOT, G_MUTED,
        G_DIM, G_ACCENT, G_OK, G_ACCENT, 0xFF8A8A, 0xD8C2FF, G_HOT, G_TEXT,
    };
    return pal[idx & 15];
}

// CP437 박스/블록 문자를 셀 안에 직접 그린다 (폰트에 없는 글리프)
static int draw_cp437(int x, int y, uint8_t ch, uint32_t col) {
    const int cw = F_MONO->cw, chh = F_MONO->ch, cx = x + cw / 2, cy = y + chh / 2;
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
        case 0x10: gfx_glyph(F_MONO, x, y, '>', col, 255); return 1;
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

static void shell_view(uint32_t ms) {
    int ww = G_TERM_COLS * F_MONO->cw + 2 * G_TERM_PAD;
    int wh = G_TERM_TITLE_H + G_TERM_ROWS * F_MONO->ch + G_TERM_PAD;
    int wx = (g_w - ww) / 2, wy = G_CHROME_H + (g_h - G_CHROME_H - wh) / 2;
    if (item_begin(0)) {
        card(wx, wy, ww, wh);
        hairline(wx + 1, wy + G_TERM_TITLE_H - 1, ww - 2);
        u_disc(wx + 28, wy + G_TERM_TITLE_H / 2, 4, G_DIM, 200);
        u_disc(wx + 44, wy + G_TERM_TITLE_H / 2, 4, G_DIM, 130);
        u_disc(wx + 60, wy + G_TERM_TITLE_H / 2, 4, G_DIM, 70);
        u_text_c(F_BODY, wx + ww / 2, ty_mid(F_BODY, wy, G_TERM_TITLE_H), "terra@terraOS", G_MUTED, 255, 0);
    }
    int tx = wx + G_TERM_PAD, ty = wy + G_TERM_TITLE_H + 6;
    if (item_begin(1)) {
        for (int r = 0; r < G_TERM_ROWS; ++r) {
            for (int c = 0; c < G_TERM_COLS; ++c) {
                uint16_t cell = shadow[(TERM_R0 + r) * SH_COLS + TERM_C0 + c];
                uint8_t ch = (uint8_t)cell, attr = (uint8_t)(cell >> 8);
                if (ch == ' ' || ch == 0) continue;
                uint32_t col = vga_color(attr & 15);
                int px = tx + c * F_MONO->cw, py = ty + r * F_MONO->ch + g_dy;
                if (ch >= 0x20 && ch <= 0x7E) gfx_glyph(F_MONO, px, py, ch, col, MA(255));
                else if (!draw_cp437(px, py, ch, col)) gfx_glyph(F_MONO, px, py, '?', col, MA(255));
            }
        }
        if ((ms / 530) & 1) {                                    // 깜박이는 블록 커서 (후광 없이 차분하게)
            int c = cursor_col - TERM_C0, r = cursor_row - TERM_R0;
            if (c >= 0 && c < G_TERM_COLS && r >= 0 && r < G_TERM_ROWS)
                u_rr(tx + c * F_MONO->cw, ty + r * F_MONO->ch + 2, F_MONO->cw, F_MONO->ch - 4, 2, G_ACCENT, 200);
        }
    }
    item_end();
}

// --- 상태 대시보드 ------------------------------------------------------------------

static const char* state_name(int s) {
    return s == 0 ? "Ready" : s == 1 ? "Running" : s == 2 ? "Sleeping" : "Done";
}

static uint32_t disp_frames = 0, disp_heap = 0;

// 얇은 원형 진행 링 + 가운데 숫자
static void ring(int cx, int cy, const char* label, uint32_t used, uint32_t total, uint32_t* disp) {
    uint32_t target = total >= 1024 ? (used / 1024) * 1000 / (total / 1024) : 0;
    if (target > 1000) target = 1000;
    uint32_t v = smooth(disp, target);
    uint32_t col = v > 900 ? G_HOT : G_ACCENT;
    const int R = 56;
    u_arc(cx, cy, R, 5, 0, 360, 0xFFFFFF, 20);
    if (v > 8) u_arc(cx, cy, R, 5, 0, (int)(v * 360 / 1000), col, 255);
    char buf[24], *p = put_dec(buf, v / 10);
    int w = tw(F_LIGHT, buf, 0), wp = tw(F_CAP, "%", 0) + 2;
    int x = cx - (w + wp) / 2;
    u_text(F_LIGHT, x, cy - F_LIGHT->baseline * 5 / 8 - 2, buf, G_TEXT, 255, 0);
    u_text(F_CAP, x + w + 2, cy + 2, "%", G_MUTED, 255, 0);
    u_text_c(F_BODYM, cx, cy + R + 16, label, G_TEXT, 255, 0);
    p = put_dec(buf, used / 1024); p = put_str(p, " / "); p = put_dec(p, total / 1024); put_str(p, " KB");
    u_text_c(F_CAP, cx, cy + R + 38, buf, G_DIM, 255, 0);
}

static void card_head(int x, int y, const char* title) {
    u_text(F_BODYM, x + 24, ty_mid(F_BODYM, y, 44), title, G_TEXT, 255, 0);
}

static void kv_row(int x, int y, int w, const char* k, const char* v, uint32_t vc) {
    hairline(x + 20, y, w - 40);
    u_text(F_BODY, x + 24, ty_mid(F_BODY, y, 36), k, G_MUTED, 255, 0);
    u_text_r(F_BODY, x + w - 24, ty_mid(F_BODY, y, 36), v, vc, 255, 0);
}

static void dashboard(uint32_t ms) {
    (void)ms;
    int gap = 16, pw = (g_w - 2 * 32 - gap) / 2;
    int y1 = G_CHROME_H + 24, h1 = 266;
    int x1 = 32, x2 = 32 + pw + gap;
    char buf[64], *p;

    if (item_begin(0)) { card(x1, y1, pw, h1); card_head(x1, y1, "System"); orb(x1 + pw - 28, y1 + 22, G_OK, ms); }
    if (item_begin(1)) {
        time_format_seconds(time_get_seconds(), buf, sizeof(buf));
        kv_row(x1, y1 + 44, pw, "Uptime", buf, G_ACCENT);
        kv_row(x1, y1 + 80, pw, "Kernel", "terraOS 1.0", G_TEXT);
        p = put_str(buf, "x86-32, ");
        p = put_dec(p, (uint32_t)smp_get_cpu_count());
        put_str(p, " core, PIT 100 Hz");
        kv_row(x1, y1 + 116, pw, "CPU", buf, G_TEXT);
        p = put_dec(buf, (uint32_t)g_w); p = put_str(p, " x "); p = put_dec(p, (uint32_t)g_h);
        put_str(p, ", software");
        kv_row(x1, y1 + 152, pw, "Display", buf, G_TEXT);
        p = put_dec(buf, g_fps); put_str(p, " fps");
        kv_row(x1, y1 + 188, pw, "Render", buf, G_ACCENT);
        p = put_dec(buf, gfx_ram_kb() / 1024); put_str(p, " MiB");
        kv_row(x1, y1 + 224, pw, "RAM", buf, G_TEXT);
    }

    if (item_begin(2)) { card(x2, y1, pw, h1); card_head(x2, y1, "Memory"); }
    if (item_begin(3)) {
        uint32_t total = 0, used = 0, ht = 0, hu = 0, hf = 0;
        memory_get_info(&total, &used);
        heap_get_info(&ht, &hu, &hf);
        ring(x2 + pw / 4, y1 + 118, "Frames", used, total, &disp_frames);
        ring(x2 + pw * 3 / 4, y1 + 118, "Heap", hu, ht, &disp_heap);
    }

    // 작업 표
    int y2 = y1 + h1 + gap, w2 = g_w - 64, rows = 5, h2 = 44 + 30 + rows * 32 + 12;
    if (item_begin(4)) {
        card(32, y2, w2, h2);
        card_head(32, y2, "Tasks");
        int cx = 32 + 24, ry = y2 + 44;
        u_text(F_CAP, cx, ty_mid(F_CAP, ry, 30), "PID", G_DIM, 255, 0);
        u_text(F_CAP, cx + 90, ty_mid(F_CAP, ry, 30), "Name", G_DIM, 255, 0);
        u_text(F_CAP, cx + 440, ty_mid(F_CAP, ry, 30), "State", G_DIM, 255, 0);
        u_text_r(F_CAP, 32 + w2 - 24, ty_mid(F_CAP, ry, 30), "Priority", G_DIM, 255, 0);
        int n = task_get_count(), row = 0;
        for (int i = -1; i < n && row < rows; ++i, ++row) {
            const char* name = "kernel shell";
            uint32_t pid = 0;
            int st = 1, prio = 0;
            if (i >= 0 && !task_get_info(i, &name, &pid, &st, &prio)) { --row; continue; }
            int yy = ry + 30 + row * 32;
            hairline(32 + 20, yy, w2 - 40);
            put_dec(buf, pid);
            u_text(F_BODY, cx, ty_mid(F_BODY, yy, 32), buf, G_MUTED, 255, 0);
            u_text(F_BODY, cx + 90, ty_mid(F_BODY, yy, 32), name, G_TEXT, 255, 0);
            pill(cx + 436, yy + 4, 24, state_name(st), F_CAP, st == 1 ? 3 : (st == 0 ? 4 : 0), 1);
            put_dec(buf, (uint32_t)prio);
            u_text_r(F_BODY, 32 + w2 - 24, ty_mid(F_BODY, yy, 32), buf, G_TEXT, 255, 0);
        }
    }
    item_end();
    gfx_text(F_CAP, g_w / 2 - tw(F_CAP, "Press any key to return", 0) / 2, g_h - 30, "Press any key to return", G_DIM, 255, 0);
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
    gfx_restore_background();                // 캐시된 배경(그라데이션 + 글로우)을 복사
    item_end();
    if (g_view == VIEW_DASH) dashboard(ms);
    else if (g_view == VIEW_SHELL) shell_view(ms);
    else home_view(ms);
    chrome(ms);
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

// 셸이 명령 한 줄을 읽은 직후 호출된다. 1 을 반환하면 GUI 가 처리했으므로 셸은 건너뛴다.
//  home / shell : 화면 전환.  홈에서 명령을 실행하면(상태 화면 제외) 출력을 보여주려고 셸 창으로 전환한다.
int gui_command_submitted(const char* line) {
    if (!g_active || g_view == VIEW_BOOT) return 0;
    if (str_eq(line, "home")) { set_view(VIEW_HOME); return 1; }
    if (str_eq(line, "shell")) { set_view(VIEW_SHELL); return 1; }
    if (g_view == VIEW_HOME && line[0] && !str_eq(line, "status") && !str_eq(line, "hud") && !str_eq(line, "clear"))
        set_view(VIEW_SHELL);
    return 0;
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
static uint32_t boot_t0 = 0;

static void boot_render(void) {
    uint32_t ms = now_ms();
    gfx_restore_background();
    g_ma = 255; g_dy = 0;
    int cx = g_w / 2;

    uint32_t target = (uint32_t)bl_n * 256;
    if (bp_disp < target) { bp_disp += (target - bp_disp + 3) / 4; if (bp_disp > target) bp_disp = target; }

    // 제품명 (가벼운 두께) + 옆의 숨쉬는 오브
    uint32_t in = ms - boot_t0 > 500 ? 255 : (ms - boot_t0) * 255 / 500;
    int nw = tw(F_LIGHT, "TerraOS", 0), ny = 262;
    int nx = cx - (nw + 34) / 2;
    g_ma = in;
    orb(nx + 6, ny + 28, G_ACCENT, ms);
    gfx_text(F_LIGHT, nx + 34, ny, "TerraOS", G_TEXT, in, 0);

    // 헤어라인 진행바 (얇은 트랙 + 부드러운 포인트 채움)
    int bw = 240, bx = cx - bw / 2, by = ny + 74;
    gfx_fill_rect_a(bx, by, bw, 1, G_HAIRLINE, 40);
    int fw = (int)(bp_disp * (uint32_t)bw / (BOOT_STEPS * 256));
    if (fw > bw) fw = bw;
    if (fw > 0) {
        gfx_fill_rect_a(bx, by - 1, fw, 3, G_ACCENT, 26);
        gfx_fill_rect_a(bx, by, fw, 1, G_ACCENT, 255);
    }
    g_ma = 255;

    // 인사말 (RTC 시각이 있을 때만 시간대 인사) / 그 전에는 짧은 안내
    if (boot_greet) {
        uint32_t age = ms - greet_t0;
        uint32_t a = age >= 500 ? 255 : age * 255 / 500;
        gfx_text(F_TITLE, cx - tw(F_TITLE, boot_greet, 0) / 2, by + 22 - (int)((255 - a) / 40), boot_greet, G_TEXT, a, 0);
    } else {
        gfx_text(F_CAP, cx - tw(F_CAP, "Starting up", 0) / 2, by + 16, "Starting up", G_DIM, 255, 0);
    }

    // 서브시스템 라인: 흐린 회색, 작은 점 (완료 = 초록, 진행 중인 마지막 줄 = 파랑)
    int x0 = cx - 190, w = 380, ly0 = by + 76;
    for (int i = 0; i < bl_n; ++i) {
        uint32_t age = ms - bl[i].t0;
        uint32_t a = age >= 320 ? 255 : age * 255 / 320;
        int y = ly0 + i * 24 + (int)((255 - a) / 50);
        int last = (i == bl_n - 1) && !boot_greet;
        gfx_disc(x0 + 4, y + 9, 3, last ? G_ACCENT : G_OK, last ? a : a * 200 / 255);
        gfx_text(F_BODY, x0 + 18, y, bl[i].name, G_MUTED, a, 0);
        if (bl[i].has_detail) gfx_text(F_CAP, x0 + w - tw(F_CAP, bl[i].detail, 0), y + 2, bl[i].detail, G_DIM, a, 0);
    }
    if (boot_fade) gfx_fill_rect_a(0, 0, g_w, g_h, G_BG, boot_fade);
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
    boot_t0 = now_ms();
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
    int h, m;
    boot_greet = rtc_time(&h, &m) ? greeting_for_hour(h) : "Welcome";   // 시각을 읽을 수 없으면 시간대 인사를 하지 않는다
    greet_t0 = now_ms();
    bp_disp = BOOT_STEPS * 256;
    if (!boot_skipped) gui_delay_ms(1500, 1);
    else boot_frame();
    fade_to_black();

    boot_fade = 0;
    console_clear_window(0x0F);
    set_view(VIEW_HOME);
    // 홈 페이드 인 (등장 모션은 이후 gui_idle 프레임에서 이어진다)
    for (int a = 255; a >= 0; a -= 51) {
        compose_frame();
        gfx_fill_rect_a(0, 0, g_w, g_h, G_BG, (uint32_t)a);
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
    g_prev_view = g_view;
    set_view(VIEW_DASH);
    disp_frames = disp_heap = 0;
    for (;;) {
        uint32_t t = (uint32_t)timer_ticks;
        compose_frame();
        present_frame();
        if (ui_poll_key()) break;
        while ((uint32_t)timer_ticks - t < G_FRAME_TICKS) __asm__ volatile("hlt");
    }
    g_view = g_prev_view;
    g_view_t0 = now_ms();
    console_clear_window(0x0F);
}
