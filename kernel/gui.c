// kernel/gui.c - 그래픽 모드 UI ("FRIDAY" 디자인 언어: 차분한 프리미엄 다크)
//  - 부팅 화면: 근검정 바탕 + 은은한 블루 글로우, 가벼운 제품명, 헤어라인 진행바, 서브시스템 라인
//  - 홈(바탕화면): 큰 시계 + 인사말 + 명령 바(셸 입력) + 바로가기 타일 + FRIDAY 카드. 그 위에 Shell/Status/Tasks/Memory 창이 뜬다
//  - 상단 탭 스트립 + 툴바형 상태 행, 아래쪽 독(열린 창 목록), PS/2 마우스 커서 (mouse.c)
//  - 창: 제목 줄 드래그로 이동, 오른쪽 아래 모서리로 크기 조절, 최소화/닫기, 클릭하면 앞으로 + 포커스
//  - 그리기는 더티 사각형 단위: 클립 사각형(gfx_clip_*) 안에서만 장면을 다시 그리고 그 영역만 프레임버퍼로 복사한다.
//    커서는 매번 백버퍼 위에 그렸다가 복원(save-under)하므로 백버퍼에는 항상 커서 없는 장면이 남는다.
// 색/치수/모션 값은 gtheme.h 에만 있다. 콘솔 출력은 console.c 의 RAM 섀도 버퍼(80x25 셀)에 쌓이고,
// 여기서 안티앨리어싱 폰트로 그린다. 홈의 명령 바는 같은 섀도 버퍼의 현재 입력 줄을 보여준다.

#include <stdint.h>
#include "io.h"
#include "rtc.h"
#include "gfx.h"
#include "gtheme.h"
#include "gui.h"
#include "mouse.h"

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

enum { VIEW_HOME, VIEW_BOOT };            // 홈(바탕화면) 위에 창이 떠 있는 구조. 부팅 중에는 VIEW_BOOT
static int g_view = VIEW_HOME;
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
// st: 0 보통, 1 호버(밝아짐), 2 눌림(포인트 틴트)
static int pill_w(const char* label, const gfont_t* f, int h, int dot) {
    return tw(f, label, 0) + 2 * (h / 2 + 2) + (dot ? 14 : 0) - (h / 2 - 4);
}
static int pill_s(int x, int y, int h, const char* label, const gfont_t* f, int kind, int dot, int st) {
    int pad = h / 2 + 2, dw = dot ? 14 : 0;
    int w = pill_w(label, f, h, dot);
    uint32_t fg = G_MUTED, bg = 0xFFFFFF, bga = 15, ba = 0, bc = G_HAIRLINE;
    if (kind == 1) { fg = G_ON_ACCENT; bg = G_ACCENT; bga = 255; }
    else if (kind == 2) { fg = G_HOT; bg = G_HOT; bga = 26; bc = G_HOT; ba = 70; }
    else if (kind == 3) { fg = G_OK; bg = G_OK; bga = 26; bc = G_OK; ba = 60; }
    else if (kind == 4) { fg = G_ACCENT; bg = G_ACCENT; bga = G_TINT_A; bc = G_ACCENT; ba = 70; }
    else { ba = G_HAIRLINE_A; }
    if (st && kind != 1) {                                    // 호버: 채움/테두리가 한 단계 밝아짐, 눌림: 포인트 틴트
        bga += st == 2 ? 28 : 16;
        ba += 40;
        if (kind == 0) { fg = G_TEXT; if (st == 2) { bg = G_ACCENT; bc = G_ACCENT; } }
    }
    if (st && kind == 1) bg = gfx_lerp(G_ACCENT, 0xFFFFFF, st == 2 ? 0 : 50);
    if (st == 2 && kind == 1) bg = gfx_lerp(G_ACCENT, 0x000000, 40);
    u_rr(x, y, w, h, h / 2, bg, bga);
    if (kind != 1) u_stroke(x, y, w, h, h / 2, 1, bc, ba);
    int tx = x + pad - (h / 2 - 4) / 2;
    if (dot) { u_disc(tx + 3, y + h / 2, 3, kind == 1 ? G_ON_ACCENT : fg, 255); tx += dw; }
    u_text(f, tx, ty_mid(f, y, h), label, fg, 255, 0);
    return w;
}
static int pill(int x, int y, int h, const char* label, const gfont_t* f, int kind, int dot) {
    return pill_s(x, y, h, label, f, kind, dot, 0);
}
static void disp_frames_reset(void);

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

static int rtc_time(int* hh, int* mm) {
    struct rtc_time t;
    if (!rtc_read_local(&t)) return 0;     // rtc.c: BCD/이진, 12/24시간, 업데이트 중 처리 + 시간대 오프셋(RTC_TZ_OFFSET_MINUTES, 기본 KST)
    *hh = t.hour; *mm = t.minute;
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

// --- 입력 / 포커스 / 창 상태 ---------------------------------------------------------------

// 히트 대상 id = 종류 | 인덱스
enum { T_NONE = 0, T_TAB = 0x100, T_TILE = 0x200, T_CHIP = 0x300, T_CMD = 0x400, T_DOCK = 0x500,
       T_WCLOSE = 0x600, T_WMIN = 0x700, T_WTITLE = 0x800, T_WGRIP = 0x900, T_WBODY = 0xA00, T_DOCKBG = 0xB00 };

static int     g_mx, g_my;
static uint8_t g_btn;
static int     g_hover = T_NONE, g_press = T_NONE;
static int     g_cursor_seen = 0;               // 마우스가 한 번이라도 움직이기 전에는 커서를 그리지 않는다
static int     g_focus = -1;                    // 포커스 창 인덱스 (-1: 홈 명령 바)
static int     g_drag = 0;                      // 0 = 없음, 1 = 창 이동, 2 = 크기 조절
static int     g_drag_win, g_drag_dx, g_drag_dy;
static uint32_t g_mem_anim = 0;                 // 메모리 링이 아직 목표값으로 수렴 중이면 1

// 상태: 0 = 보통, 1 = 호버, 2 = 눌림 (눌린 채 대상 위에 있을 때)
#define ST(id) (g_hover == (id) ? (g_press == (id) ? 2 : 1) : 0)

static void dbg(const char* a, const char* b) {      // QEMU -debugcon (0xE9) 로 이벤트 로그
    for (const char* q = "ui: "; *q; ++q) outb(0xE9, (uint8_t)*q);
    for (; *a; ++a) outb(0xE9, (uint8_t)*a);
    if (b) { outb(0xE9, ' '); for (; *b; ++b) outb(0xE9, (uint8_t)*b); }
    outb(0xE9, '\n');
}

// --- 더티 영역 ------------------------------------------------------------------------------
// 장면은 더티 사각형 안에서만 다시 그리고(클립), 그 사각형만 프레임버퍼로 복사한다.

#define DMAX 8
static int dr[DMAX][4];
static int dn = 0;

static void rects_add(int (*list)[4], int* n, int max, int x, int y, int w, int h) {
    int x1 = x + w, y1 = y + h;
    if (x < 0) x = 0;
    if (y < 0) y = 0;
    if (x1 > g_w) x1 = g_w;
    if (y1 > g_h) y1 = g_h;
    if (x >= x1 || y >= y1) return;
    for (int merged = 1; merged;) {                          // 겹치거나 맞닿은 사각형은 합친다
        merged = 0;
        for (int i = 0; i < *n; ++i) {
            int ax = list[i][0], ay = list[i][1], ax1 = ax + list[i][2], ay1 = ay + list[i][3];
            if (x <= ax1 && x1 >= ax && y <= ay1 && y1 >= ay) {
                if (ax < x) x = ax;
                if (ay < y) y = ay;
                if (ax1 > x1) x1 = ax1;
                if (ay1 > y1) y1 = ay1;
                --*n;
                for (int k = 0; k < 4; ++k) list[i][k] = list[*n][k];
                merged = 1;
                break;
            }
        }
    }
    if (*n == max) {                                         // 가득 차면 전부 하나로
        for (int i = 0; i < *n; ++i) {
            if (list[i][0] < x) x = list[i][0];
            if (list[i][1] < y) y = list[i][1];
            if (list[i][0] + list[i][2] > x1) x1 = list[i][0] + list[i][2];
            if (list[i][1] + list[i][3] > y1) y1 = list[i][1] + list[i][3];
        }
        *n = 0;
    }
    list[*n][0] = x; list[*n][1] = y; list[*n][2] = x1 - x; list[*n][3] = y1 - y;
    ++*n;
}
static void dirty_add(int x, int y, int w, int h) { rects_add(dr, &dn, DMAX, x, y, w, h); }
static void dirty_all(void) { dn = 0; dirty_add(0, 0, g_w, g_h); }
static void dirty_r(const int r[4], int pad) { if (r[2] > 0) dirty_add(r[0] - pad, r[1] - pad, r[2] + 2 * pad, r[3] + 2 * pad); }

// --- 창 ------------------------------------------------------------------------------------

enum { W_SHELL, W_STATUS, W_TASKS, W_MEMORY, W_N };
typedef struct { int x, y, w, h, minw, minh; int open, min; const char* title; const char* path; } win_t;
static win_t W[W_N] = {
    {  36, 104, 792, 478, 360, 200, 0, 0, "Shell",  "terra://shell"  },
    { 610, 140, 380, 310, 300, 170, 0, 0, "Status", "terra://status" },
    { 260, 340, 560, 270, 380, 150, 0, 0, "Tasks",  "terra://tasks"  },
    {  80, 420, 430, 290, 300, 230, 0, 0, "Memory", "terra://memory" },
};
static int zord[W_N], zn = 0;          // 아래 -> 위 (열려 있는 창, 최소화 포함)

static int win_visible(int i) { return W[i].open && !W[i].min; }

static void win_rect(int i, int r[4]) { r[0] = W[i].x; r[1] = W[i].y; r[2] = W[i].w; r[3] = W[i].h; }
static void win_dirty(int i) {         // 창 + 그림자 번짐
    dirty_add(W[i].x - G_WIN_SHADOW_BLUR - 2, W[i].y - G_WIN_SHADOW_BLUR - 2,
              W[i].w + 2 * G_WIN_SHADOW_BLUR + 4, W[i].h + 2 * G_WIN_SHADOW_BLUR + G_WIN_SHADOW_DY + 4);
}
static void win_btn_rect(int i, int which, int r[4]) {   // which 0 = 닫기, 1 = 최소화
    r[0] = W[i].x + W[i].w - 16 - G_WIN_BTN - which * (G_WIN_BTN + 4);
    r[1] = W[i].y + (G_WIN_TITLE_H - G_WIN_BTN) / 2;
    r[2] = r[3] = G_WIN_BTN;
}
static void win_grip_rect(int i, int r[4]) {
    r[0] = W[i].x + W[i].w - G_WIN_GRIP; r[1] = W[i].y + W[i].h - G_WIN_GRIP; r[2] = r[3] = G_WIN_GRIP;
}
static void win_body_rect(int i, int r[4]) {
    r[0] = W[i].x + 1; r[1] = W[i].y + G_WIN_TITLE_H; r[2] = W[i].w - 2; r[3] = W[i].h - G_WIN_TITLE_H - 1;
}

static void z_remove(int i) {
    int k = 0;
    for (int j = 0; j < zn; ++j) if (zord[j] != i) zord[k++] = zord[j];
    zn = k;
}
static void z_raise(int i) { z_remove(i); zord[zn++] = i; }

static void focus_top(void) {          // 가장 위의 보이는 창으로 포커스 이동 (없으면 홈 명령 바)
    g_focus = -1;
    for (int j = zn - 1; j >= 0; --j) if (win_visible(zord[j])) { g_focus = zord[j]; return; }
}

static void win_open(int i) {          // 열기 / 복원 / 앞으로
    if (!W[i].open) { W[i].open = 1; if (i == W_MEMORY) disp_frames_reset(); dbg("open", W[i].title); }
    else if (W[i].min) dbg("restore", W[i].title);
    W[i].min = 0;
    z_raise(i);
    g_focus = i;
    dirty_all();
}
static void win_close(int i) {
    W[i].open = 0; W[i].min = 0;
    z_remove(i);
    if (g_focus == i) focus_top();
    dbg("close", W[i].title);
    dirty_all();
}
static void win_minimize(int i) {
    W[i].min = 1;
    if (g_focus == i) focus_top();
    dbg("minimize", W[i].title);
    dirty_all();
}
static void show_desktop(void) {
    for (int i = 0; i < W_N; ++i) if (W[i].open) W[i].min = 1;
    g_focus = -1;
    dbg("desktop", 0);
    dirty_all();
}

// 독(작업 표시줄): 열린 창을 W 순서대로
static int dock_list(int* ks) { int n = 0; for (int k = 0; k < W_N; ++k) if (W[k].open) ks[n++] = k; return n; }
static int dock_item_w(int k) { return tw(F_BODYM, W[k].title, 0) + 46; }
static void dock_rect(int r[4]) {
    int ks[W_N], n = dock_list(ks), w = 16;
    for (int i = 0; i < n; ++i) w += dock_item_w(ks[i]) + (i ? 6 : 0);
    if (!n) { r[0] = r[1] = r[2] = r[3] = 0; return; }
    r[0] = (g_w - w) / 2; r[1] = g_h - G_DOCK_MARGIN - G_DOCK_H; r[2] = w; r[3] = G_DOCK_H;
}
static int dock_item_rect(int k, int r[4]) {             // 창 종류 k 의 독 항목
    int ks[W_N], n = dock_list(ks), d[4];
    dock_rect(d);
    int x = d[0] + 8;
    for (int i = 0; i < n; ++i) {
        int w = dock_item_w(ks[i]);
        if (ks[i] == k) { r[0] = x; r[1] = d[1] + 6; r[2] = w; r[3] = G_DOCK_H - 12; return 1; }
        x += w + 6;
    }
    r[0] = r[1] = r[2] = r[3] = 0;
    return 0;
}

// --- 지오메트리 (그리기와 히트 테스트가 같은 식을 쓴다) -----------------------------------------

static const char* const TAB_LABEL[3] = {"Home", "Shell", "Status"};
static void tab_rect(int i, int r[4]) {
    int x = 44 + tw(F_BODYM, "TerraOS", 0) + 26;
    for (int k = 0; k < i; ++k) x += tw(F_BODYM, TAB_LABEL[k], 0) + 36 + 4;
    r[0] = x; r[1] = 7; r[2] = tw(F_BODYM, TAB_LABEL[i], 0) + 36; r[3] = 30;
}

typedef struct { int x0, by, ty, tws, cy, ry; } hg_t;
static void home_geom(hg_t* g) {
    g->x0 = g_w / 2 - G_PAGE_W / 2;
    g->by = G_CHROME_H + 176;
    g->ty = g->by + 52 + 24;
    g->tws = (G_PAGE_W - 3 * 14) / 4;
    g->cy = g->ty + 92 + 24;
    g->ry = g->cy + 44 + 4 * 36;
}
static const char* const CHIP_LABEL[4] = {"status", "ps", "help", "clear"};
static const int CHIP_KIND[4] = {1, 0, 0, 2};
static void chip_rect(int i, int r[4]) {
    hg_t g; home_geom(&g);
    int x = g.x0 + 22;
    for (int k = 0; k < i; ++k) x += pill_w(CHIP_LABEL[k], F_BODYM, 30, 0) + 8;
    r[0] = x; r[1] = g.ry + 13; r[2] = pill_w(CHIP_LABEL[i], F_BODYM, 30, 0); r[3] = 30;
}
static void tile_rect(int i, int r[4]) {
    hg_t g; home_geom(&g);
    r[0] = g.x0 + i * (g.tws + 14); r[1] = g.ty - G_HOVER_PX; r[2] = g.tws; r[3] = 92 + G_HOVER_PX;
}
static void cmd_rect(int r[4]) { hg_t g; home_geom(&g); r[0] = g.x0 - 4; r[1] = g.by - 4; r[2] = G_PAGE_W + 8; r[3] = 60; }

static int in_rect(int x, int y, const int r[4]) { return x >= r[0] && x < r[0] + r[2] && y >= r[1] && y < r[1] + r[3]; }

static int hit_test(void) {
    int r[4];
    dock_rect(r);
    if (r[2] && in_rect(g_mx, g_my, r)) {
        int ks[W_N], n = dock_list(ks);
        for (int i = 0; i < n; ++i) { dock_item_rect(ks[i], r); if (in_rect(g_mx, g_my, r)) return T_DOCK + ks[i]; }
        return T_DOCKBG;
    }
    for (int j = zn - 1; j >= 0; --j) {
        int i = zord[j];
        if (!win_visible(i)) continue;
        win_rect(i, r);
        if (!in_rect(g_mx, g_my, r)) continue;
        win_btn_rect(i, 0, r); if (in_rect(g_mx, g_my, r)) return T_WCLOSE + i;
        win_btn_rect(i, 1, r); if (in_rect(g_mx, g_my, r)) return T_WMIN + i;
        win_grip_rect(i, r);   if (in_rect(g_mx, g_my, r)) return T_WGRIP + i;
        if (g_my < W[i].y + G_WIN_TITLE_H) return T_WTITLE + i;
        return T_WBODY + i;
    }
    for (int i = 0; i < 3; ++i) { tab_rect(i, r); if (in_rect(g_mx, g_my, r)) return T_TAB + i; }
    if (g_my < G_CHROME_H) return T_NONE;
    cmd_rect(r); if (in_rect(g_mx, g_my, r)) return T_CMD;
    for (int i = 0; i < 4; ++i) { tile_rect(i, r); if (in_rect(g_mx, g_my, r)) return T_TILE + i; }
    for (int i = 0; i < 4; ++i) { chip_rect(i, r); if (in_rect(g_mx, g_my, r)) return T_CHIP + i; }
    return T_NONE;
}

static int target_rect(int id, int r[4]) {
    int k = id & 0xFF;
    r[0] = r[1] = r[2] = r[3] = 0;
    switch (id & 0xF00) {
        case T_TAB:    tab_rect(k, r); return 1;
        case T_TILE:   tile_rect(k, r); return 1;
        case T_CHIP:   chip_rect(k, r); return 1;
        case T_CMD:    cmd_rect(r); return 1;
        case T_DOCK:   return dock_item_rect(k, r);
        case T_WCLOSE: win_btn_rect(k, 0, r); return 1;
        case T_WMIN:   win_btn_rect(k, 1, r); return 1;
        case T_WGRIP:  win_grip_rect(k, r); return 1;
        default: return 0;
    }
}
static void dirty_target(int id) { int r[4]; if (target_rect(id, r)) dirty_r(r, 5); }

static void set_hover(int id) {
    if (id == g_hover) return;
    dirty_target(g_hover);
    g_hover = id;
    dirty_target(id);
}
static void set_press(int id) {
    if (id == g_press) return;
    dirty_target(g_press);
    g_press = id;
    dirty_target(id);
}

// --- 마우스 동작 -----------------------------------------------------------------------------

extern int keyboard_inject_char(char ch);
static void inject_cmd(const char* s) { for (; *s; ++s) keyboard_inject_char(*s); keyboard_inject_char('\n'); }

static void set_focus_cmd(void) { if (g_focus != -1) { g_focus = -1; dirty_all(); } else { int r[4]; cmd_rect(r); dirty_r(r, 2); } }

static void activate(int id) {
    int k = id & 0xFF;
    switch (id & 0xF00) {
        case T_TAB:
            if (k == 0) show_desktop();
            else win_open(k == 1 ? W_SHELL : W_STATUS);
            break;
        case T_TILE: win_open(k); break;                           // 타일 순서 = 창 종류 순서 (Shell/Status/Tasks/Memory)
        case T_CHIP:
            if (k == 0) win_open(W_STATUS);
            else if (k == 1) win_open(W_TASKS);
            else inject_cmd(CHIP_LABEL[k]);                        // help / clear 는 셸 명령으로 실행
            break;
        case T_CMD: set_focus_cmd(); break;
        case T_DOCK:
            if (W[k].min) win_open(k);
            else if (g_focus == k) win_minimize(k);
            else win_open(k);
            break;
        case T_WCLOSE: win_close(k); break;
        case T_WMIN: win_minimize(k); break;
    }
}

static void win_focus(int i) {
    if (zord[zn - 1] != i || g_focus != i) { z_raise(i); g_focus = i; dirty_all(); }
}

static void on_press(void) {
    int id = hit_test();
    switch (id & 0xF00) {
        case T_WTITLE: case T_WGRIP: {
            int i = id & 0xFF;
            win_focus(i);
            g_drag = (id & 0xF00) == T_WTITLE ? 1 : 2;
            g_drag_win = i;
            if (g_drag == 1) { g_drag_dx = g_mx - W[i].x; g_drag_dy = g_my - W[i].y; }
            else { g_drag_dx = W[i].x + W[i].w - g_mx; g_drag_dy = W[i].y + W[i].h - g_my; }
            set_press(id);
            break;
        }
        case T_WBODY: win_focus(id & 0xFF); break;
        case T_CMD: set_press(id); set_focus_cmd(); break;
        case T_DOCKBG: break;
        case T_NONE: if (g_my >= G_CHROME_H) set_focus_cmd(); break;
        default: set_press(id); break;
    }
}

static void on_release(void) {
    int id = hit_test();
    int was = g_press;
    g_drag = 0;
    set_press(T_NONE);
    if (was != T_NONE && id == was && (was & 0xF00) != T_WTITLE && (was & 0xF00) != T_WGRIP) activate(id);
}

static int clampi(int v, int lo, int hi) { return v < lo ? lo : (v > hi ? hi : v); }

static void drag_update(void) {
    int i = g_drag_win;
    win_dirty(i);
    if (g_drag == 1) {
        W[i].x = clampi(g_mx - g_drag_dx, 90 - W[i].w, g_w - 90);
        W[i].y = clampi(g_my - g_drag_dy, G_CHROME_H, g_h - 70);
    } else {
        W[i].w = clampi(g_mx + g_drag_dx - W[i].x, W[i].minw, g_w - W[i].x);
        W[i].h = clampi(g_my + g_drag_dy - W[i].y, W[i].minh, g_h - W[i].y);
    }
    win_dirty(i);
}

// 큐에 쌓인 마우스 이벤트를 모두 처리한다.
static void mouse_pump(void) {
    mouse_event_t e;
    while (mouse_poll(&e)) {
        int ox = g_mx, oy = g_my;
        g_mx = clampi(g_mx + e.dx, 0, g_w - 1);
        g_my = clampi(g_my + e.dy, 0, g_h - 1);
        g_cursor_seen = 1;
        uint8_t old = g_btn;
        g_btn = e.buttons;
        if (g_drag && (g_mx != ox || g_my != oy)) drag_update();
        if (!(old & MOUSE_BTN_L) && (g_btn & MOUSE_BTN_L)) on_press();
        else if ((old & MOUSE_BTN_L) && !(g_btn & MOUSE_BTN_L)) on_release();
        set_hover(g_drag ? g_press : hit_test());      // 드래그 중에는 눌린 대상을 호버로 유지
    }
}

// --- 커서 (화살표 + 1px 외곽선 + 부드러운 그림자) -----------------------------------------------

static const char* const CUR_BMP[18] = {
    "o...........", "oo..........", "owo.........", "owwo........", "owwwo.......", "owwwwo......",
    "owwwwwo.....", "owwwwwwo....", "owwwwwwwo...", "owwwwwwwwo..", "owwwwwwwwwo.", "owwwwwwooooo",
    "owwowwo.....", "owo.owwo....", "oo..owwo....", "o....owwo...", ".....owwo...", "......oo....",
};
#define CUR_RW 16
#define CUR_RH 24
static uint32_t cur_under[CUR_RW * CUR_RH];

static void cursor_rect(int x, int y, int r[4]) { r[0] = x - 1; r[1] = y - 1; r[2] = CUR_RW; r[3] = CUR_RH; }

static void cursor_draw(int x, int y) {
    uint32_t* b = gfx_backbuffer();
    for (int j = 0; j < CUR_RH; ++j)
        for (int i = 0; i < CUR_RW; ++i) {
            int px = x - 1 + i, py = y - 1 + j;
            cur_under[j * CUR_RW + i] = ((unsigned)px < (unsigned)g_w && (unsigned)py < (unsigned)g_h) ? b[py * g_w + px] : 0;
        }
    gfx_clip_reset();
    for (int pass = 0; pass < 3; ++pass)                      // 0,1: 부드러운 그림자 (두 겹), 2: 외곽선 + 채움
        for (int j = 0; j < 18; ++j)
            for (int i = 0; i < 12; ++i) {
                char c = CUR_BMP[j][i];
                if (c == '.') continue;
                if (pass == 0) gfx_blend_pixel(x + i + 2, y + j + 3, 0x000000, 34);
                else if (pass == 1) gfx_blend_pixel(x + i + 1, y + j + 2, 0x000000, 70);
                else gfx_put_pixel(x + i, y + j, c == 'o' ? G_BG : G_TEXT);
            }
}
static void cursor_undo(int x, int y) {
    uint32_t* b = gfx_backbuffer();
    for (int j = 0; j < CUR_RH; ++j)
        for (int i = 0; i < CUR_RW; ++i) {
            int px = x - 1 + i, py = y - 1 + j;
            if ((unsigned)px < (unsigned)g_w && (unsigned)py < (unsigned)g_h) b[py * g_w + px] = cur_under[j * CUR_RW + i];
        }
}

// --- 크롬: 탭 스트립 + 툴바형 상태 행 ----------------------------------------------------

static void glow_line(int x, int y, int w) {                 // 활성 탭 위의 2px 포인트 선 + 부드러운 후광
    u_rect(x, y + 2, w, 1, G_ACCENT, 38);
    u_rect(x, y + 3, w, 1, G_ACCENT, 18);
    u_rect(x, y + 4, w, 1, G_ACCENT, 8);
    u_rect(x, y - 1, w, 1, G_ACCENT, 28);
    u_rect(x, y, w, 2, G_ACCENT, 255);
}

static void tab(const int r[4], const char* label, int active, int st) {
    int x = r[0], w = r[2];
    if (active) {
        u_rr(x, 7, w, 30, G_R_CONTROL, G_SURFACE_1, 255);
        u_stroke(x, 7, w, 30, G_R_CONTROL, 1, G_HAIRLINE, G_HAIRLINE_A);
        glow_line(x + 10, 7, w - 20);
    } else if (st) {                                          // 호버: 살짝 밝아짐, 눌림: 더 밝게 + 포인트 테두리
        u_rr(x, 7, w, 30, G_R_CONTROL, 0xFFFFFF, st == 2 ? 24 : 12);
        if (st == 2) u_stroke(x, 7, w, 30, G_R_CONTROL, 1, G_ACCENT, 70);
    }
    u_text(F_BODYM, x + 18, ty_mid(F_BODYM, 7, 30), label, active ? G_TEXT : (st ? G_MUTED : G_DIM), 255, 0);
}

static int active_tab(void) { return g_focus < 0 ? 0 : (g_focus == W_SHELL ? 1 : 2); }

static void chrome(uint32_t ms) {
    g_ma = 255; g_dy = 0;
    // 탭 스트립 (SURFACE_0) + 툴바 (SURFACE_1, 활성 탭과 이어진다)
    gfx_fill_rect_a(0, 0, g_w, G_TABSTRIP_H, G_SURFACE_0, 255);
    gfx_fill_rect_a(0, G_TABSTRIP_H, g_w, G_TOOLBAR_H, G_SURFACE_1, 255);
    gfx_fill_rect_a(0, G_CHROME_H - 1, g_w, 1, G_HAIRLINE, G_HAIRLINE_A);
    gfx_fill_rect_a(0, G_TABSTRIP_H - 1, g_w, 1, G_HAIRLINE, 12);

    orb(26, 22, G_ACCENT, ms);
    u_text(F_BODYM, 44, ty_mid(F_BODYM, 0, G_TABSTRIP_H), "TerraOS", G_TEXT, 255, 0);
    for (int i = 0; i < 3; ++i) {
        int r[4];
        tab_rect(i, r);
        tab(r, TAB_LABEL[i], i == active_tab(), ST(T_TAB + i));
    }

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
    const char* where = g_focus < 0 ? "terra://home" : W[g_focus].path;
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

static void command_bar(int x, int y, int w, int h, const char* text, uint32_t ms, int focus, int st) {
    u_rr(x, y, w, h, G_R_INPUT, G_SURFACE_1, 235);
    if (focus) {
        u_stroke(x - 3, y - 3, w + 6, h + 6, G_R_INPUT + 3, 3, G_ACCENT, 34);      // 포커스 후광 (3px)
        u_stroke(x, y, w, h, G_R_INPUT, 1, G_ACCENT, 190);                           // 포커스 테두리
    } else {
        u_stroke(x, y, w, h, G_R_INPUT, 1, st ? G_ACCENT : G_HAIRLINE, st ? 110 : G_HAIRLINE_A);
    }
    u_text(F_TITLE, x + 20, ty_mid(F_TITLE, y, h), ">", focus ? G_ACCENT : G_DIM, 255, 0);
    int tx = x + 48;
    if (text[0]) {
        tx = u_text(F_TITLE, tx, ty_mid(F_TITLE, y, h), text, G_TEXT, 255, 0);
    } else {
        u_text(F_BODY, tx + 3, ty_mid(F_BODY, y, h), "Type a command, then press Enter", G_DIM, 255, 0);
    }
    if (focus && ((ms / 530) & 1)) u_rect(tx + 1, y + 14, 2, h - 28, G_ACCENT, 255);   // 가는 캐럿
    int kw = tw(F_CAP, "Enter", 0) + 18;
    u_rr(x + w - kw - 14, y + (h - 24) / 2, kw, 24, G_R_CONTROL - 2, 0xFFFFFF, 15);
    u_text(F_CAP, x + w - kw - 14 + 9, ty_mid(F_CAP, y + (h - 24) / 2, 24), "Enter", G_DIM, 255, 0);
}

// st: 0 보통, 1 호버(또는 입력과 일치: 1px 들어올림), 2 눌림 (제자리 + 포인트 틴트)
static void tile(int x, int y, int w, int h, const char* mono, const char* label, const char* sub, int st) {
    int yy = st == 1 ? y - G_HOVER_PX : y;
    u_rr(x, yy, w, h, G_R_TILE, st ? G_SURFACE_2 : G_SURFACE_1, 215);
    if (st == 2) u_rr(x, yy, w, h, G_R_TILE, G_ACCENT, G_TINT_A);
    u_stroke(x, yy, w, h, G_R_TILE, 1, st ? G_ACCENT : G_HAIRLINE, st ? (st == 2 ? 170 : 120) : G_HAIRLINE_A);
    int mx = x + 18, my = yy + 16, ms = 40;
    u_rr(mx, my, ms, ms, 12, G_ACCENT, st ? G_TINT_STRONG_A + 14 : G_TINT_STRONG_A);   // 포인트 틴트 모노그램 사각형
    u_text_c(F_TITLE, mx + ms / 2, ty_mid(F_TITLE, my, ms), mono, G_ACCENT, 255, 0);
    u_text(F_BODYM, x + 18, yy + 64, label, G_TEXT, 255, 0);
    u_text_r(F_CAP, x + w - 14, yy + 18, sub, st ? G_MUTED : G_DIM, 255, 0);
}

static void home_view(uint32_t ms) {
    int cx = g_w / 2, y0 = G_CHROME_H;
    hg_t g; home_geom(&g);
    int x0 = g.x0;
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

    // 명령 바 (셸 입력): 클릭하면 포커스, 포커스일 때만 후광
    int n = home_input(inp, (int)sizeof(inp));
    if (item_begin(idx++)) command_bar(x0, g.by, G_PAGE_W, 52, inp, ms, g_focus < 0, ST(T_CMD));

    // 바로가기 타일 4개 (호버/입력과 맞는 타일은 1px 들어올림, 눌리면 틴트)
    static const struct { const char* mono; const char* label; const char* cmd; const char* sub; } T[4] = {
        {"Sh", "Shell",  "shell",   "terminal"}, {"St", "Status", "status", "dashboard"},
        {"Ta", "Tasks",  "ps",      "processes"}, {"Me", "Memory", "meminfo", "heap"},
    };
    for (int i = 0; i < 4; ++i) {
        if (!item_begin(idx++)) continue;
        int st = ST(T_TILE + i);
        if (!st && n > 0 && str_prefix(T[i].cmd, inp)) st = 1;
        tile(x0 + i * (g.tws + 14), g.ty, g.tws, 92, T[i].mono, T[i].label, T[i].sub, st);
    }

    // FRIDAY 카드: 헤더 + 시스템 행(헤어라인으로 구분) + 빠른 실행 칩
    int cy = g.cy, ch = 44 + 4 * 36 + 60;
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
        hairline(x0 + 20, g.ry, G_PAGE_W - 40);
        for (int i = 0; i < 4; ++i) {
            int r[4];
            chip_rect(i, r);
            pill_s(r[0], r[1], 30, CHIP_LABEL[i], F_BODYM, CHIP_KIND[i], 0, ST(T_CHIP + i));
        }
        u_text_r(F_CAP, x0 + G_PAGE_W - 24, ty_mid(F_CAP, g.ry, 56), "'home' returns here", G_DIM, 255, 0);
    }
    item_end();
}

// --- 창 콘텐츠 ------------------------------------------------------------------------------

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

// 셸 창: 창 크기만큼의 셀을 보여준다. 커서 줄이 보이도록 위쪽 줄을 건너뛴다.
#define SHELL_PAD_X 16
#define SHELL_PAD_Y 8
static void shell_geom(int bx, int by, int bw, int bh, int* tx, int* ty, int* cols, int* rows, int* first) {
    *tx = bx + SHELL_PAD_X; *ty = by + SHELL_PAD_Y;
    *cols = (bw - 2 * SHELL_PAD_X) / F_MONO->cw;
    *rows = (bh - 2 * SHELL_PAD_Y) / F_MONO->ch;
    if (*cols > G_TERM_COLS) *cols = G_TERM_COLS;
    if (*rows > G_TERM_ROWS) *rows = G_TERM_ROWS;
    if (*cols < 1) *cols = 1;
    if (*rows < 1) *rows = 1;
    int f = (cursor_row - TERM_R0) - *rows + 1;
    if (f > G_TERM_ROWS - *rows) f = G_TERM_ROWS - *rows;
    *first = f < 0 ? 0 : f;
}

static void shell_body(int bx, int by, int bw, int bh, uint32_t ms) {
    int tx, ty, cols, rows, first;
    shell_geom(bx, by, bw, bh, &tx, &ty, &cols, &rows, &first);
    for (int r = 0; r < rows; ++r) {
        int py = ty + r * F_MONO->ch;
        if (!gfx_clip_hits(tx, py, cols * F_MONO->cw, F_MONO->ch)) continue;
        for (int c = 0; c < cols; ++c) {
            uint16_t cell = shadow[(TERM_R0 + first + r) * SH_COLS + TERM_C0 + c];
            uint8_t ch = (uint8_t)cell, attr = (uint8_t)(cell >> 8);
            if (ch == ' ' || ch == 0) continue;
            uint32_t col = vga_color(attr & 15);
            int px = tx + c * F_MONO->cw;
            if (ch >= 0x20 && ch <= 0x7E) gfx_glyph(F_MONO, px, py, ch, col, 255);
            else if (!draw_cp437(px, py, ch, col)) gfx_glyph(F_MONO, px, py, '?', col, 255);
        }
    }
    if ((ms / 530) & 1) {                                        // 깜박이는 블록 커서 (후광 없이 차분하게)
        int c = cursor_col - TERM_C0, r = cursor_row - TERM_R0 - first;
        if (c >= 0 && c < cols && r >= 0 && r < rows)
            u_rr(tx + c * F_MONO->cw, ty + r * F_MONO->ch + 2, F_MONO->cw, F_MONO->ch - 4, 2, G_ACCENT, 200);
    }
}
static void shell_caret_rect(int r[4]) {
    int bd[4], tx, ty, cols, rows, first;
    win_body_rect(W_SHELL, bd);
    shell_geom(bd[0], bd[1], bd[2], bd[3], &tx, &ty, &cols, &rows, &first);
    int c = cursor_col - TERM_C0, rr = cursor_row - TERM_R0 - first;
    r[0] = tx + c * F_MONO->cw; r[1] = ty + rr * F_MONO->ch; r[2] = F_MONO->cw; r[3] = F_MONO->ch;
    if (c < 0 || c >= cols || rr < 0 || rr >= rows) r[2] = 0;
}

static const char* state_name(int s) {
    return s == 0 ? "Ready" : s == 1 ? "Running" : s == 2 ? "Sleeping" : "Done";
}

static uint32_t disp_frames = 0, disp_heap = 0;
static void disp_frames_reset(void) { disp_frames = disp_heap = 0; }

// 얇은 원형 진행 링 + 가운데 숫자
static void ring(int cx, int cy, const char* label, uint32_t used, uint32_t total, uint32_t* disp) {
    uint32_t target = total >= 1024 ? (used / 1024) * 1000 / (total / 1024) : 0;
    if (target > 1000) target = 1000;
    uint32_t v = smooth(disp, target);
    if (v != target) g_mem_anim = 1;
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

static void kv_row(int x, int y, int w, const char* k, const char* v, uint32_t vc) {
    hairline(x + 20, y, w - 40);
    u_text(F_BODY, x + 24, ty_mid(F_BODY, y, 36), k, G_MUTED, 255, 0);
    u_text_r(F_BODY, x + w - 24, ty_mid(F_BODY, y, 36), v, vc, 255, 0);
}

static void status_body(int bx, int by, int bw, int bh) {
    (void)bh;
    char buf[64], *p;
    int y = by - 1;                                          // 첫 행의 헤어라인이 제목 줄 구분선과 겹친다
    time_format_seconds(time_get_seconds(), buf, sizeof(buf));
    kv_row(bx, y, bw, "Uptime", buf, G_ACCENT);
    kv_row(bx, y + 36, bw, "Kernel", "terraOS 1.0", G_TEXT);
    p = put_str(buf, "x86-32, ");
    p = put_dec(p, (uint32_t)smp_get_cpu_count());
    put_str(p, " core, PIT 100 Hz");
    kv_row(bx, y + 72, bw, "CPU", buf, G_TEXT);
    p = put_dec(buf, (uint32_t)g_w); p = put_str(p, " x "); p = put_dec(p, (uint32_t)g_h);
    put_str(p, ", software");
    kv_row(bx, y + 108, bw, "Display", buf, G_TEXT);
    p = put_dec(buf, g_fps); put_str(p, " fps");
    kv_row(bx, y + 144, bw, "Render", buf, G_ACCENT);
    p = put_dec(buf, gfx_ram_kb() / 1024); put_str(p, " MiB");
    kv_row(bx, y + 180, bw, "RAM", buf, G_TEXT);
    kv_row(bx, y + 216, bw, "Input", mouse_present() ? (mouse_has_wheel() ? "PS/2 mouse + wheel" : "PS/2 mouse") : "keyboard only", G_TEXT);
}

static void memory_body(int bx, int by, int bw, int bh) {
    uint32_t total = 0, used = 0, ht = 0, hu = 0, hf = 0;
    memory_get_info(&total, &used);
    heap_get_info(&ht, &hu, &hf);
    int pad = (bh - 150) / 2;
    if (pad < 6) pad = 6;
    int cy = by + pad + 56 + 6;
    ring(bx + bw / 4, cy, "Frames", used, total, &disp_frames);
    ring(bx + bw * 3 / 4, cy, "Heap", hu, ht, &disp_heap);
}

static void tasks_body(int bx, int by, int bw, int bh) {
    char buf[32];
    int cx = bx + 24, ry = by + 2;
    u_text(F_CAP, cx, ty_mid(F_CAP, ry, 30), "PID", G_DIM, 255, 0);
    u_text(F_CAP, cx + 70, ty_mid(F_CAP, ry, 30), "Name", G_DIM, 255, 0);
    u_text(F_CAP, bx + bw * 55 / 100, ty_mid(F_CAP, ry, 30), "State", G_DIM, 255, 0);
    u_text_r(F_CAP, bx + bw - 24, ty_mid(F_CAP, ry, 30), "Priority", G_DIM, 255, 0);
    int n = task_get_count(), row = 0, rows = (bh - 34) / 32;
    for (int i = -1; i < n && row < rows; ++i, ++row) {
        const char* name = "kernel shell";
        uint32_t pid = 0;
        int st = 1, prio = 0;
        if (i >= 0 && !task_get_info(i, &name, &pid, &st, &prio)) { --row; continue; }
        int yy = ry + 30 + row * 32;
        hairline(bx + 20, yy, bw - 40);
        put_dec(buf, pid);
        u_text(F_BODY, cx, ty_mid(F_BODY, yy, 32), buf, G_MUTED, 255, 0);
        u_text(F_BODY, cx + 70, ty_mid(F_BODY, yy, 32), name, G_TEXT, 255, 0);
        pill(bx + bw * 55 / 100 - 4, yy + 4, 24, state_name(st), F_CAP, st == 1 ? 3 : (st == 0 ? 4 : 0), 1);
        put_dec(buf, (uint32_t)prio);
        u_text_r(F_BODY, bx + bw - 24, ty_mid(F_BODY, yy, 32), buf, G_TEXT, 255, 0);
    }
}

// 창 하나 그리기 (현재 클립과 겹칠 때만 호출된다)
static void win_draw(int i, uint32_t ms) {
    int x = W[i].x, y = W[i].y, w = W[i].w, h = W[i].h, act = g_focus == i;
    gfx_shadow(x, y, w, h, G_R_CARD, G_WIN_SHADOW_BLUR, 0, G_WIN_SHADOW_DY, 0x000000, act ? 150 : 100);
    u_rr(x, y, w, h, G_R_CARD, G_CARD, G_WIN_ALPHA);
    u_stroke(x, y, w, h, G_R_CARD, 1, act ? G_ACCENT : G_HAIRLINE, act ? 64 : G_HAIRLINE_A);
    hairline(x + 1, y + G_WIN_TITLE_H - 1, w - 2);

    // 제목 줄: 오브 점 + 제목
    int oy = y + G_WIN_TITLE_H / 2;
    if (act) u_disc(x + 26, oy, 9, G_ACCENT, 26);
    u_disc(x + 26, oy, 4, act ? G_ACCENT : G_DIM, act ? 255 : 150);
    u_text(F_BODYM, x + 42, ty_mid(F_BODYM, y, G_WIN_TITLE_H), W[i].title, act ? G_TEXT : G_MUTED, 255, 0);

    // 최소화 / 닫기
    int r[4];
    for (int k = 0; k < 2; ++k) {
        win_btn_rect(i, k, r);
        int st = ST((k ? T_WMIN : T_WCLOSE) + i);
        int cx = r[0] + r[2] / 2, cy = r[1] + r[3] / 2;
        if (st) u_disc(cx, cy, 12, k ? 0xFFFFFF : G_DANGER, st == 2 ? 70 : 40);
        uint32_t c = st ? (k ? G_TEXT : G_DANGER) : G_MUTED;
        if (k) u_rect(cx - 5, cy, 10, 1, c, 255);
        else { gfx_line(cx - 4, cy - 4, cx + 4, cy + 4, c, 255); gfx_line(cx - 4, cy + 4, cx + 4, cy - 4, c, 255); }
    }

    // 콘텐츠 (창 안쪽으로 클립)
    win_body_rect(i, r);
    int save[4];
    gfx_clip_get(save);
    gfx_clip_intersect(r[0], r[1], r[2], r[3]);
    if (gfx_clip_hits(r[0], r[1], r[2], r[3])) {
        switch (i) {
            case W_SHELL:  shell_body(r[0], r[1], r[2], r[3], ms); break;
            case W_STATUS: status_body(r[0], r[1], r[2], r[3]); break;
            case W_TASKS:  tasks_body(r[0], r[1], r[2], r[3]); break;
            default:       memory_body(r[0], r[1], r[2], r[3]); break;
        }
    }
    gfx_clip_set(save[0], save[1], save[2], save[3]);

    // 크기 조절 손잡이 (오른쪽 아래, 대각선 두 줄)
    win_grip_rect(i, r);
    uint32_t gc = ST(T_WGRIP + i) ? G_ACCENT : G_DIM;
    uint32_t ga = ST(T_WGRIP + i) ? 255 : 170;
    gfx_line(r[0] + 8, r[1] + r[3] - 5, r[0] + r[2] - 5, r[1] + 8, gc, ga);
    gfx_line(r[0] + 13, r[1] + r[3] - 5, r[0] + r[2] - 5, r[1] + 13, gc, ga);
}

static void dock_draw(void) {
    int d[4];
    dock_rect(d);
    if (!d[2]) return;
    g_ma = 255; g_dy = 0;
    gfx_shadow(d[0], d[1], d[2], d[3], d[3] / 2, 16, 0, 6, 0x000000, 110);
    u_rr(d[0], d[1], d[2], d[3], d[3] / 2, G_SURFACE_1, 240);
    u_stroke(d[0], d[1], d[2], d[3], d[3] / 2, 1, G_HAIRLINE, G_HAIRLINE_A);
    int ks[W_N], n = dock_list(ks);
    for (int i = 0; i < n; ++i) {
        int k = ks[i], r[4];
        dock_item_rect(k, r);
        int st = ST(T_DOCK + k), act = g_focus == k, mn = W[k].min;
        int rad = r[3] / 2;
        if (act) {
            u_rr(r[0], r[1], r[2], r[3], rad, G_SURFACE_2, 255);
            u_stroke(r[0], r[1], r[2], r[3], rad, 1, G_ACCENT, 90);
            u_rect(r[0] + rad, r[1] + r[3] - 2, r[2] - 2 * rad, 2, G_ACCENT, 200);      // 활성 표시: 아래쪽 포인트 선
        } else if (st) {
            u_rr(r[0], r[1], r[2], r[3], rad, st == 2 ? G_ACCENT : 0xFFFFFF, st == 2 ? G_TINT_A : 20);
        }
        u_disc(r[0] + 18, r[1] + r[3] / 2, 3, mn ? G_DIM : G_ACCENT, mn ? 160 : 255);
        u_text(F_BODYM, r[0] + 30, ty_mid(F_BODYM, r[1], r[3]), W[k].title, act ? G_TEXT : (mn ? G_DIM : G_MUTED), 255, 0);
    }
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
        char b[64], *p = put_str(b, "gfx fps=");
        p = put_dec(p, g_fps);
        p = put_str(p, " mouse pkt=");
        p = put_dec(p, mouse_packets());
        p = put_str(p, " resync=");
        p = put_dec(p, mouse_resyncs());
        p = put_str(p, " cur=");
        p = put_dec(p, (uint32_t)g_mx);
        *p++ = ',';
        p = put_dec(p, (uint32_t)g_my);
        *p++ = '\n';
        for (char* q = b; q < p; ++q) outb(0xE9, (uint8_t)*q);
    }
}

// 장면 전체를 현재 클립 안에서 그린다 (배경 -> 홈 -> 창(아래부터) -> 크롬 -> 독)
static void compose_scene(uint32_t ms) {
    g_ma = 255; g_dy = 0;
    home_view(ms);
    for (int j = 0; j < zn; ++j) {
        int i = zord[j], r[4];
        if (!win_visible(i)) continue;
        win_rect(i, r);
        if (gfx_clip_hits(r[0] - G_WIN_SHADOW_BLUR, r[1] - G_WIN_SHADOW_BLUR, r[2] + 2 * G_WIN_SHADOW_BLUR,
                          r[3] + 2 * G_WIN_SHADOW_BLUR + G_WIN_SHADOW_DY))
            win_draw(i, ms);
    }
    g_ma = 255; g_dy = 0;
    chrome(ms);
    dock_draw();
}

static void compose_rect(int x, int y, int w, int h, uint32_t ms) {
    gfx_clip_set(x, y, w, h);
    gfx_restore_background_rect(x, y, w, h);
    compose_scene(ms);
    gfx_clip_reset();
}
static void compose_full(void) { compose_rect(0, 0, g_w, g_h, now_ms()); }

static uint32_t shadow_sig(void) {
    uint32_t h = (uint32_t)(cursor_row * 131 + cursor_col);
    for (int i = 0; i < SH_COLS * SH_ROWS; ++i) h = h * 31u + shadow[i];
    return h;
}

// 틱마다: 움직이는 요소의 더티 영역을 등록한다
static void anim_dirty(uint32_t ms) {
    static uint32_t last_sig = 0, last_sec = 0xFFFFFFFFu, last_phase = 0;
    hg_t g; home_geom(&g);
    int r[4];
    dirty_add(26 - 17, 22 - 17, 34, 34);                                   // 상단 오브
    dirty_add(g.x0 + 28 - 17, g.cy + 22 - 17, 34, 34);                     // 카드 오브
    {   // 시계 콜론 (알파가 매 프레임 바뀜)
        int cx = g_w / 2, x = cx - tw(F_CLOCK, "00:00", -5) / 2 + tw(F_CLOCK, "00", -5) - 6;
        dirty_add(x, G_CHROME_H + 4, tw(F_CLOCK, ":", -5) + 24, 120);
    }
    {   // 시:분이 바뀌면 큰 시계 숫자와 인사말도 다시 그린다 (콜론 외에는 평소에 더티로 잡지 않는다)
        static int last_hm = -1;
        int hh, mm, hm = rtc_cached(&hh, &mm) ? hh * 60 + mm : -2;
        if (hm != last_hm) { last_hm = hm; dirty_add(0, G_CHROME_H, g_w, 190); }
    }
    if (ms - g_view_t0 < 1300) dirty_add(0, G_CHROME_H, g_w, g_h - G_CHROME_H);   // 홈 등장 모션
    uint32_t sec = ms / 1000;
    if (sec != last_sec) {                                                  // 초마다: 툴바 값/시각/대시보드 창
        last_sec = sec;
        dirty_add(380, G_TABSTRIP_H, g_w - 380, G_TOOLBAR_H);
        dirty_add(g_w - 260, 0, 260, G_TABSTRIP_H);
        dirty_add(g.x0, g.cy + 44, G_PAGE_W, 4 * 36);
        for (int i = W_STATUS; i < W_N; ++i) if (win_visible(i)) { win_body_rect(i, r); dirty_r(r, 0); }
    }
    if (g_mem_anim) { g_mem_anim = 0; if (win_visible(W_MEMORY)) { win_body_rect(W_MEMORY, r); dirty_r(r, 0); } }
    uint32_t phase = (ms / 530) & 1;
    uint32_t sig = shadow_sig();
    if (phase != last_phase || sig != last_sig) {                           // 캐럿 깜박임 / 콘솔 내용 변화
        last_phase = phase;
        cmd_rect(r); dirty_r(r, 0);
        if (win_visible(W_SHELL)) {
            if (sig != last_sig) { win_body_rect(W_SHELL, r); dirty_r(r, 0); }
            else { shell_caret_rect(r); dirty_r(r, 1); }
        }
        last_sig = sig;
    }
}

static int g_cur_x = -1, g_cur_y = -1;       // 마지막으로 프레임버퍼에 그린 커서 위치 (-1: 그리지 않음)

// 키 입력을 기다리는 동안 호출된다: 마우스 처리 + (틱마다) 더티 영역 재그리기 + 커서 표시.
void gui_idle(void) {
    if (!g_active || g_view == VIEW_BOOT) return;
    uint32_t t = (uint32_t)timer_ticks;
    int tick = t - g_last_tick >= G_FRAME_TICKS;
    mouse_pump();

    int pr[DMAX + 2][4], pn = 0;
    if (tick) {
        g_last_tick = t;
        anim_dirty(now_ms());
        uint32_t ms = now_ms();
        for (int i = 0; i < dn; ++i) {
            compose_rect(dr[i][0], dr[i][1], dr[i][2], dr[i][3], ms);
            rects_add(pr, &pn, DMAX + 2, dr[i][0], dr[i][1], dr[i][2], dr[i][3]);
        }
        dn = 0;
        if (pn) fps_account();
    }
    int show = g_cursor_seen && mouse_present();
    int cur_moved = show ? (g_cur_x != g_mx || g_cur_y != g_my) : (g_cur_x >= 0);
    if (!pn && !cur_moved) return;

    int cr[4];
    if (g_cur_x >= 0 && (cur_moved || pn)) { cursor_rect(g_cur_x, g_cur_y, cr); rects_add(pr, &pn, DMAX + 2, cr[0], cr[1], cr[2], cr[3]); }
    if (show) { cursor_rect(g_mx, g_my, cr); rects_add(pr, &pn, DMAX + 2, cr[0], cr[1], cr[2], cr[3]); cursor_draw(g_mx, g_my); }
    for (int i = 0; i < pn; ++i) gfx_present_rect(pr[i][0], pr[i][1], pr[i][2], pr[i][3]);
    if (show) { cursor_undo(g_mx, g_my); g_cur_x = g_mx; g_cur_y = g_my; }
    else g_cur_x = g_cur_y = -1;
}

// 셸이 명령 한 줄을 읽은 직후 호출된다. 1 을 반환하면 GUI 가 처리했으므로 셸은 건너뛴다.
//  home : 바탕화면 보기(모든 창 최소화).  shell : 셸 창 열기.
//  그 밖의 명령은 출력을 볼 수 있도록 셸 창이 보이지 않으면 열어 준다 (status/hud/clear 제외).
int gui_command_submitted(const char* line) {
    if (!g_active || g_view == VIEW_BOOT) return 0;
    if (str_eq(line, "home")) { show_desktop(); set_view(VIEW_HOME); return 1; }
    if (str_eq(line, "shell")) { win_open(W_SHELL); return 1; }
    if (line[0] && !win_visible(W_SHELL) && !str_eq(line, "status") && !str_eq(line, "hud") && !str_eq(line, "clear"))
        win_open(W_SHELL);
    return 0;
}

// --- 부팅 ---------------------------------------------------------------------------

#define BOOT_MAX 16
#define BOOT_STEPS 13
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
        else gui_idle();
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
        compose_full();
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
    g_mx = g_w / 2; g_my = g_h / 2;
    g_active = 1;
    return 1;
}

// status / hud 명령: 대시보드를 전체 화면으로 가리지 않고 Status 창으로 연다 (바로 셸 프롬프트로 돌아온다)
void gui_status_screen(void) {
    win_open(W_STATUS);
}
