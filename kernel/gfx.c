// kernel/gfx.c - 선형 프레임버퍼 소프트웨어 렌더러
// 부동소수점 없이 정수/고정소수점만 사용한다. 모든 그리기는 백버퍼에 하고 gfx_present() 로 한 번에 복사한다.

#include <stdint.h>
#include "gfx.h"

// --- 프레임버퍼 / 백버퍼 상태 -------------------------------------------------------

static int       g_ok = 0;
static int       g_w = 0, g_h = 0;
static uint32_t  g_fb_phys = 0, g_fb_pitch = 0, g_fb_size = 0;
static uint32_t* g_back = 0;      // 백버퍼 (w*h*4, pitch 없이 촘촘하게)
static uint32_t* g_bg = 0;        // 배경 레이어
static uint32_t  g_bytes = 0;
static uint32_t  g_ram_kb = 0;
// 클립 사각형 [x0,x1) x [y0,y1): 모든 그리기 함수가 이 안쪽만 칠한다 (더티 영역 재그리기/창 콘텐츠 클리핑용)
static int       g_cx0 = 0, g_cy0 = 0, g_cx1 = 0, g_cy1 = 0;
uint32_t gfx_ram_kb(void) { return g_ram_kb; }

int      gfx_available(void)  { return g_ok; }
int      gfx_width(void)      { return g_w; }
int      gfx_height(void)     { return g_h; }
uint32_t gfx_fb_phys(void)    { return g_ok ? g_fb_phys : 0; }
uint32_t gfx_fb_size(void)    { return g_ok ? g_fb_size : 0; }
uint32_t* gfx_backbuffer(void) { return g_back; }

// Multiboot 정보 구조체(프레임버퍼 필드만)
typedef struct {
    uint32_t flags;
    uint32_t mem_lower, mem_upper;
    uint8_t  pad[72 - 12];            // 12..71 (boot_device ~ apm_table)
    uint32_t vbe_control_info, vbe_mode_info;
    uint16_t vbe_mode, vbe_interface_seg, vbe_interface_off, vbe_interface_len;
    uint64_t fb_addr;
    uint32_t fb_pitch, fb_width, fb_height;
    uint8_t  fb_bpp, fb_type;
    uint8_t  color_info[8];           // 스펙은 오프셋 110 이지만 GRUB 은 112 에 정렬해 둔다 -> 둘 다 확인
} __attribute__((packed)) mb_info_t;

// R(16,8) G(8,8) B(0,8) = 0x00RRGGBB 이면 참
static int rgb_888(const uint8_t* c) {
    return c[0] == 16 && c[1] == 8 && c[2] == 8 && c[3] == 8 && c[4] == 0 && c[5] == 8;
}

int gfx_init(uint32_t mbi_addr) {
    const mb_info_t* mb = (const mb_info_t*)mbi_addr;
    g_ok = 0;
    if (!mb) return 0;
    if (!(mb->flags & (1u << 12))) return 0;            // 프레임버퍼 정보 없음
    if (mb->fb_type != 1) return 0;                     // 1 = 직접 RGB (2 = EGA 텍스트)
    if (mb->fb_bpp != 32) return 0;
    if (!rgb_888(mb->color_info) && !rgb_888(mb->color_info + 2)) return 0;
    if (mb->fb_addr >> 32) return 0;                    // 32비트 주소 공간 밖
    if (mb->fb_width < 640 || mb->fb_height < 480 || mb->fb_width > 1280 || mb->fb_height > 800) return 0;

    uint32_t w = mb->fb_width, h = mb->fb_height;
    uint32_t bytes = w * h * 4;
    uint32_t layer = (bytes + 0xFFFFF) & ~0xFFFFFu;     // 1 MiB 올림
    // 백버퍼+배경 레이어가 RAM 안에 들어가는지 확인 (mem_upper 는 1 MiB 위의 KiB)
    uint32_t ram_top = ((mb->flags & 1) ? (mb->mem_upper + 1024) * 1024 : 0);
    if (ram_top < GFX_RESERVED_BASE + 2 * layer + 0x100000) return 0;

    g_w = (int)w;
    g_h = (int)h;
    g_fb_phys = (uint32_t)mb->fb_addr;
    g_fb_pitch = mb->fb_pitch;
    g_fb_size = mb->fb_pitch * h;
    g_bytes = bytes;
    g_ram_kb = (mb->mem_lower + mb->mem_upper);
    g_back = (uint32_t*)GFX_RESERVED_BASE;
    g_bg = (uint32_t*)(GFX_RESERVED_BASE + layer);
    g_cx0 = 0; g_cy0 = 0; g_cx1 = g_w; g_cy1 = g_h;
    g_ok = 1;
    return 1;
}

void gfx_clip_reset(void) { g_cx0 = 0; g_cy0 = 0; g_cx1 = g_w; g_cy1 = g_h; }
void gfx_clip_set(int x, int y, int w, int h) {
    g_cx0 = x < 0 ? 0 : x;           g_cy0 = y < 0 ? 0 : y;
    g_cx1 = x + w > g_w ? g_w : x + w; g_cy1 = y + h > g_h ? g_h : y + h;
    if (g_cx1 < g_cx0) g_cx1 = g_cx0;
    if (g_cy1 < g_cy0) g_cy1 = g_cy0;
}
void gfx_clip_get(int r[4]) { r[0] = g_cx0; r[1] = g_cy0; r[2] = g_cx1 - g_cx0; r[3] = g_cy1 - g_cy0; }
void gfx_clip_intersect(int x, int y, int w, int h) {
    if (x > g_cx0) g_cx0 = x;
    if (y > g_cy0) g_cy0 = y;
    if (x + w < g_cx1) g_cx1 = x + w;
    if (y + h < g_cy1) g_cy1 = y + h;
    if (g_cx1 < g_cx0) g_cx1 = g_cx0;
    if (g_cy1 < g_cy0) g_cy1 = g_cy0;
}
// 사각형이 클립과 겹치는가 (겹치지 않으면 호출자가 통째로 건너뛸 수 있다)
int gfx_clip_hits(int x, int y, int w, int h) {
    return x < g_cx1 && x + w > g_cx0 && y < g_cy1 && y + h > g_cy0;
}

static inline void copy32(void* dst, const void* src, uint32_t dwords) {
    __asm__ volatile("cld; rep movsl" : "+D"(dst), "+S"(src), "+c"(dwords) :: "memory");
}

void gfx_present(void) {
    if (!g_ok) return;
    volatile uint8_t* fb = (volatile uint8_t*)g_fb_phys;
    if (g_fb_pitch == (uint32_t)g_w * 4) {
        copy32((void*)fb, g_back, (uint32_t)g_w * (uint32_t)g_h);
    } else {
        for (int y = 0; y < g_h; ++y) {
            copy32((void*)(fb + (uint32_t)y * g_fb_pitch), g_back + y * g_w, (uint32_t)g_w);
        }
    }
}

// 사각형 영역만 프레임버퍼로 복사 / 배경 레이어에서 복원 (화면 안쪽으로 잘라낸다)
static int clamp_rect(int* x, int* y, int* w, int* h) {
    int x1 = *x + *w, y1 = *y + *h;
    if (*x < 0) *x = 0;
    if (*y < 0) *y = 0;
    if (x1 > g_w) x1 = g_w;
    if (y1 > g_h) y1 = g_h;
    *w = x1 - *x; *h = y1 - *y;
    return *w > 0 && *h > 0;
}
void gfx_present_rect(int x, int y, int w, int h) {
    if (!g_ok || !clamp_rect(&x, &y, &w, &h)) return;
    volatile uint8_t* fb = (volatile uint8_t*)g_fb_phys;
    for (int j = y; j < y + h; ++j)
        copy32((void*)(fb + (uint32_t)j * g_fb_pitch + (uint32_t)x * 4), g_back + j * g_w + x, (uint32_t)w);
}
void gfx_restore_background_rect(int x, int y, int w, int h) {
    if (!g_ok || !clamp_rect(&x, &y, &w, &h)) return;
    for (int j = y; j < y + h; ++j) copy32(g_back + j * g_w + x, g_bg + j * g_w + x, (uint32_t)w);
}

void gfx_save_background(void)    { if (g_ok) copy32(g_bg, g_back, g_bytes / 4); }
void gfx_restore_background(void) { if (g_ok) copy32(g_back, g_bg, g_bytes / 4); }

void gfx_clear(uint32_t color) {
    if (!g_ok) return;
    uint32_t n = (uint32_t)g_w * (uint32_t)g_h;
    uint32_t* p = g_back;
    for (uint32_t i = 0; i < n; ++i) p[i] = color;
}

// --- 수학 ---------------------------------------------------------------------------

uint32_t gfx_isqrt(uint32_t v) {
    uint32_t res = 0, bit = 1u << 30;
    while (bit > v) bit >>= 2;
    while (bit) {
        if (v >= res + bit) { v -= res + bit; res = (res >> 1) + bit; }
        else res >>= 1;
        bit >>= 2;
    }
    return res;
}

// Bhaskara I 근사: sin(x) = 4x(180-x) / (40500 - x(180-x)), 오차 < 0.002
int gfx_sin(int deg) {
    deg %= 360;
    if (deg < 0) deg += 360;
    int s = 1;
    if (deg >= 180) { deg -= 180; s = -1; }
    int p = deg * (180 - deg);
    return s * ((4 * p * 4096) / (40500 - p));
}
int gfx_cos(int deg) { return gfx_sin(deg + 90); }

// atan2 근사: 결과는 1024 = 한 바퀴. 각도는 +x 축에서 반시계(수학 좌표, y 위쪽).
static int atan2_u(int y, int x) {
    int ax = x < 0 ? -x : x, ay = y < 0 ? -y : y;
    if (ax == 0 && ay == 0) return 0;
    int mn = ax < ay ? ax : ay, mx = ax < ay ? ay : ax;
    int t = (mn * 256) / mx;                              // 0..256
    int a = t / 2 + (44 * t * (256 - t)) / 65536;         // 0..128 (45도 = 128)
    if (ay > ax) a = 256 - a;
    if (x < 0) a = 512 - a;
    if (y < 0) a = (1024 - a) & 1023;
    return a;
}

// --- 색 -----------------------------------------------------------------------------

static inline uint32_t blend_px(uint32_t d, uint32_t s, uint32_t a) {
    a += a >> 7;                                           // 0..256
    uint32_t ia = 256 - a;
    uint32_t rb = (((s & 0xFF00FFu) * a + (d & 0xFF00FFu) * ia) >> 8) & 0xFF00FFu;
    uint32_t g  = (((s & 0x00FF00u) * a + (d & 0x00FF00u) * ia) >> 8) & 0x00FF00u;
    return rb | g;
}

uint32_t gfx_blend(uint32_t dst, uint32_t src, uint32_t alpha) {
    return blend_px(dst, src, alpha > 255 ? 255 : alpha);
}

uint32_t gfx_lerp(uint32_t c0, uint32_t c1, uint32_t t) {
    if (t > 256) t = 256;
    uint32_t rb = (((c0 & 0xFF00FFu) * (256 - t) + (c1 & 0xFF00FFu) * t) >> 8) & 0xFF00FFu;
    uint32_t g  = (((c0 & 0x00FF00u) * (256 - t) + (c1 & 0x00FF00u) * t) >> 8) & 0x00FF00u;
    return rb | g;
}

// --- 기본 도형 ----------------------------------------------------------------------

void gfx_put_pixel(int x, int y, uint32_t color) {
    if (x < g_cx0 || x >= g_cx1 || y < g_cy0 || y >= g_cy1) return;
    g_back[y * g_w + x] = color;
}

void gfx_blend_pixel(int x, int y, uint32_t color, uint32_t alpha) {
    if (x < g_cx0 || x >= g_cx1 || y < g_cy0 || y >= g_cy1 || alpha == 0) return;
    uint32_t* p = &g_back[y * g_w + x];
    *p = alpha >= 255 ? color : blend_px(*p, color, alpha);
}

// 한 행의 [xs, xe) 구간을 블렌드 (화면 클리핑 포함)
static void span_blend(int y, int xs, int xe, uint32_t color, uint32_t alpha) {
    if (y < g_cy0 || y >= g_cy1 || alpha == 0) return;
    if (xs < g_cx0) xs = g_cx0;
    if (xe > g_cx1) xe = g_cx1;
    if (xs >= xe) return;
    uint32_t* p = g_back + y * g_w + xs;
    int n = xe - xs;
    if (alpha >= 255) { for (int i = 0; i < n; ++i) p[i] = color; }
    else {
        for (int i = 0; i < n; ++i) p[i] = blend_px(p[i], color, alpha);
    }
}

void gfx_fill_rect_a(int x, int y, int w, int h, uint32_t color, uint32_t alpha) {
    for (int j = 0; j < h; ++j) span_blend(y + j, x, x + w, color, alpha);
}

void gfx_fill_rect(int x, int y, int w, int h, uint32_t color) {
    gfx_fill_rect_a(x, y, w, h, color, 255);
}

void gfx_vgradient(int x, int y, int w, int h, uint32_t top, uint32_t bottom) {
    for (int j = 0; j < h; ++j) {
        uint32_t t = h > 1 ? (uint32_t)(j * 256 / (h - 1)) : 0;
        span_blend(y + j, x, x + w, gfx_lerp(top, bottom, t), 255);
    }
}

void gfx_hgradient(int x, int y, int w, int h, uint32_t left, uint32_t right) {
    for (int i = 0; i < w; ++i) {
        uint32_t t = w > 1 ? (uint32_t)(i * 256 / (w - 1)) : 0;
        uint32_t c = gfx_lerp(left, right, t);
        for (int j = 0; j < h; ++j) gfx_put_pixel(x + i, y + j, c);
    }
}

// Xiaolin Wu 안티앨리어싱 선 (16.16 고정소수점)
void gfx_line(int x0, int y0, int x1, int y1, uint32_t color, uint32_t alpha) {
    int dx = x1 - x0, dy = y1 - y0;
    int adx = dx < 0 ? -dx : dx, ady = dy < 0 ? -dy : dy;
    int steep = ady > adx;
    if (steep) { int t = x0; x0 = y0; y0 = t; t = x1; x1 = y1; y1 = t; t = dx; dx = dy; dy = t; }
    if (x0 > x1) { int t = x0; x0 = x1; x1 = t; t = y0; y0 = y1; y1 = t; dx = -dx; dy = -dy; }
    int grad = dx == 0 ? 0 : (dy * 65536) / dx;
    int yy = y0 << 16;
    for (int x = x0; x <= x1; ++x) {
        int yi = yy >> 16;
        uint32_t f = (uint32_t)(yy >> 8) & 0xFF;       // 소수부 0..255
        uint32_t a1 = (255 - f) * alpha / 255, a2 = f * alpha / 255;
        if (steep) { gfx_blend_pixel(yi, x, color, a1); gfx_blend_pixel(yi + 1, x, color, a2); }
        else       { gfx_blend_pixel(x, yi, color, a1); gfx_blend_pixel(x, yi + 1, color, a2); }
        yy += grad;
    }
}

// --- 둥근 사각형 --------------------------------------------------------------------

#define RR_MAX 32
static uint8_t rr_tab[RR_MAX + 1][RR_MAX * RR_MAX];
static uint8_t rr_ready[RR_MAX + 1];

// 왼쪽 위 모서리 블록(r x r)의 안티앨리어싱 커버리지 (0..255)
static const uint8_t* rr_table(int r) {
    if (r > RR_MAX) r = RR_MAX;
    if (!rr_ready[r]) {
        for (int j = 0; j < r; ++j) {
            for (int i = 0; i < r; ++i) {
                int dx16 = (2 * r - 2 * i - 1) * 8, dy16 = (2 * r - 2 * j - 1) * 8;
                int d = (int)gfx_isqrt((uint32_t)(dx16 * dx16 + dy16 * dy16));
                int c = r * 16 - d + 8;
                if (c < 0) c = 0;
                if (c > 16) c = 16;
                rr_tab[r][j * r + i] = (uint8_t)(c * 255 / 16);
            }
        }
        rr_ready[r] = 1;
    }
    return rr_tab[r];
}

// 사각형 (w x h, 반지름 r) 안의 지역 좌표 (lx, ly) 커버리지. 사각형 밖은 0.
static inline uint32_t rr_cov(int lx, int ly, int w, int h, int r, const uint8_t* tab) {
    if (lx < 0 || ly < 0 || lx >= w || ly >= h) return 0;
    int cx = lx < r ? lx : (lx >= w - r ? w - 1 - lx : -1);
    int cy = ly < r ? ly : (ly >= h - r ? h - 1 - ly : -1);
    if (cx < 0 || cy < 0) return 255;
    return tab[cy * r + cx];
}

static int clamp_radius(int w, int h, int r) {
    if (r > RR_MAX) r = RR_MAX;
    if (r * 2 > w) r = w / 2;
    if (r * 2 > h) r = h / 2;
    return r < 0 ? 0 : r;
}

void gfx_fill_rrect_v(int x, int y, int w, int h, int r,
                      uint32_t c0, uint32_t c1, uint32_t a0, uint32_t a1) {
    if (!g_ok || w <= 0 || h <= 0) return;
    r = clamp_radius(w, h, r);
    const uint8_t* tab = r > 0 ? rr_table(r) : 0;
    for (int ly = 0; ly < h; ++ly) {
        int py = y + ly;
        if (py < g_cy0 || py >= g_cy1) continue;
        uint32_t t = h > 1 ? (uint32_t)(ly * 256 / (h - 1)) : 0;
        uint32_t col = c0 == c1 ? c0 : gfx_lerp(c0, c1, t);
        uint32_t a = a0 == a1 ? a0 : (uint32_t)((int)a0 + ((int)a1 - (int)a0) * ly / h);
        int cy = r > 0 ? (ly < r ? ly : (ly >= h - r ? h - 1 - ly : -1)) : -1;
        if (cy < 0) { span_blend(py, x, x + w, col, a); continue; }
        for (int i = 0; i < r; ++i) {
            uint32_t ca = a * tab[cy * r + i] / 255;
            gfx_blend_pixel(x + i, py, col, ca);
            gfx_blend_pixel(x + w - 1 - i, py, col, ca);
        }
        span_blend(py, x + r, x + w - r, col, a);
    }
}

void gfx_fill_rrect(int x, int y, int w, int h, int r, uint32_t color, uint32_t alpha) {
    gfx_fill_rrect_v(x, y, w, h, r, color, color, alpha, alpha);
}

void gfx_stroke_rrect(int x, int y, int w, int h, int r, int t, uint32_t color, uint32_t alpha) {
    if (!g_ok || w <= 2 * t || h <= 2 * t || t <= 0) return;
    r = clamp_radius(w, h, r);
    int ir = r - t;
    if (ir < 0) ir = 0;
    const uint8_t* ot = r > 0 ? rr_table(r) : 0;
    const uint8_t* it = ir > 0 ? rr_table(ir) : 0;
    int iw = w - 2 * t, ih = h - 2 * t;
    for (int ly = 0; ly < h; ++ly) {
        int py = y + ly;
        if (py < g_cy0 || py >= g_cy1) continue;
        int x0a, x1a, x0b, x1b;                       // 처리할 열 구간 두 개
        if (ly < t || ly >= h - t) { x0a = 0; x1a = w; x0b = x1b = 0; }
        else if (ly < r || ly >= h - r) { x0a = 0; x1a = r; x0b = w - r; x1b = w; }
        else { x0a = 0; x1a = t; x0b = w - t; x1b = w; }
        for (int pass = 0; pass < 2; ++pass) {
            int xs = pass ? x0b : x0a, xe = pass ? x1b : x1a;
            for (int lx = xs; lx < xe; ++lx) {
                uint32_t co = ot ? rr_cov(lx, ly, w, h, r, ot) : 255;
                uint32_t ci = rr_cov(lx - t, ly - t, iw, ih, ir, it ? it : ot);
                if (ir == 0) ci = (lx - t >= 0 && ly - t >= 0 && lx - t < iw && ly - t < ih) ? 255 : 0;
                uint32_t c = co * (255 - ci) / 255;
                gfx_blend_pixel(x + lx, py, color, c * alpha / 255);
            }
        }
    }
}

// --- 그림자 / 글로우 ----------------------------------------------------------------
// 박스 블러는 가로/세로 1차원 프로파일의 곱으로 근사할 수 있다.

static uint16_t sh_px[1400];
static uint16_t sh_py[900];

static void sh_profile(uint16_t* out, int len, int start, int size, int blur) {
    // out[i] 는 좌표 start - blur + i 에서의 값 (0..256)
    for (int i = 0; i < len; ++i) {
        int g = start - blur + i;
        int dist = g < start ? start - g : (g >= start + size ? g - (start + size) + 1 : 0);
        if (dist == 0) { out[i] = 256; continue; }
        if (dist >= blur) { out[i] = 0; continue; }
        int t = (blur - dist) * 256 / blur;                      // 0..256
        out[i] = (uint16_t)((t * t >> 8) * (768 - 2 * t) >> 8);  // smoothstep
    }
}

void gfx_shadow(int x, int y, int w, int h, int r, int blur, int dx, int dy,
                uint32_t color, uint32_t alpha) {
    if (!g_ok || blur < 1 || w + 2 * blur > 1400 || h + 2 * blur > 900) return;
    int sx = x + dx, sy = y + dy;
    int lw = w + 2 * blur, lh = h + 2 * blur;
    sh_profile(sh_px, lw, sx, w, blur);
    sh_profile(sh_py, lh, sy, h, blur);
    r = clamp_radius(w, h, r);
    for (int j = 0; j < lh; ++j) {
        int py = sy - blur + j;
        if (py < g_cy0 || py >= g_cy1 || sh_py[j] == 0) continue;
        int inside = py >= y && py < y + h;               // 원래 사각형이 지나는 행
        int cyc = py < y + r ? y + r : (py >= y + h - r ? y + h - 1 - r : -1);   // 모서리 행이면 원 중심 y
        uint32_t ay = sh_py[j] * alpha >> 8;              // 0..alpha
        uint32_t* row = g_back + py * g_w;
        for (int i = 0; i < lw; ++i) {
            int px = sx - blur + i;
            if (px < g_cx0 || px >= g_cx1) continue;
            uint32_t a = sh_px[i] * ay >> 8;
            if (inside && px >= x && px < x + w) {
                // 패널 안쪽: 둥근 모서리 바깥 픽셀만 거리 기반으로 부드럽게 채운다
                int cxc = px < x + r ? x + r : (px >= x + w - r ? x + w - 1 - r : -1);
                if (cyc < 0) { i += (x + w - px) - 1; continue; }
                if (cxc < 0) { i += (x + w - r - px) - 1; continue; }
                int ddx = px - cxc, ddy = py - cyc;
                int dd = (int)gfx_isqrt((uint32_t)(ddx * ddx + ddy * ddy)) - r;
                if (dd <= 0) continue;
                int t = dd >= blur ? 0 : (blur - dd) * 256 / blur;
                uint32_t v = (uint32_t)((t * t >> 8) * (768 - 2 * t) >> 8) * alpha >> 8;
                if (v < a) a = v;
            }
            if (a) row[px] = blend_px(row[px], color, a);
        }
    }
}

// --- 호 / 원 ------------------------------------------------------------------------

void gfx_disc(int cx, int cy, int radius, uint32_t color, uint32_t alpha) {
    if (!gfx_clip_hits(cx - radius - 1, cy - radius - 1, 2 * radius + 3, 2 * radius + 3)) return;
    int R16 = radius * 16;
    for (int dy = -radius - 1; dy <= radius + 1; ++dy) {
        for (int dx = -radius - 1; dx <= radius + 1; ++dx) {
            int d = (int)gfx_isqrt((uint32_t)((dx * dx + dy * dy) * 256));
            int c = R16 - d + 8;
            if (c <= 0) continue;
            if (c > 16) c = 16;
            gfx_blend_pixel(cx + dx, cy + dy, color, (uint32_t)c * alpha / 16);
        }
    }
}

void gfx_arc(int cx, int cy, int radius, int thick, int start_deg, int sweep_deg,
             uint32_t color, uint32_t alpha) {
    if (sweep_deg <= 0 || thick <= 0) return;
    if (!gfx_clip_hits(cx - radius - 2, cy - radius - 2, 2 * radius + 5, 2 * radius + 5)) return;
    int full = sweep_deg >= 360;
    int start_u = ((start_deg % 360 + 360) % 360) * 1024 / 360;
    int sweep_u = sweep_deg * 1024 / 360;
    int ro = radius + 1;
    int rin = radius - thick;
    int ri = rin - 1;
    int R16 = radius * 16, I16 = rin * 16;
    for (int dy = -ro; dy <= ro; ++dy) {
        int ox = (int)gfx_isqrt((uint32_t)(ro * ro - dy * dy));
        int ix = (ri > 0 && (dy < 0 ? -dy : dy) < ri) ? (int)gfx_isqrt((uint32_t)(ri * ri - dy * dy)) : -1;
        for (int dx = -ox; dx <= ox; ++dx) {
            if (ix >= 0 && dx > -ix && dx < ix) { dx = ix - 1; continue; }
            int d = (int)gfx_isqrt((uint32_t)((dx * dx + dy * dy) * 256));
            int co = R16 - d + 8, ci = d - I16 + 8;
            if (co <= 0 || ci <= 0) continue;
            if (co > 16) co = 16;
            if (ci > 16) ci = 16;
            if (!full) {
                int phi = atan2_u(dx, -dy);                 // 12시 기준 시계방향
                if (((phi - start_u) & 1023) >= sweep_u) continue;
            }
            gfx_blend_pixel(cx + dx, cy + dy, color, (uint32_t)(co * ci) * alpha / 256);
        }
    }
    if (!full) {
        // 둥근 끝(캡)
        int mid = radius - thick / 2;
        int cr = thick / 2;
        for (int k = 0; k < 2; ++k) {
            int deg = start_deg + (k ? sweep_deg : 0);
            int px = cx + (mid * gfx_sin(deg)) / 4096;
            int py = cy - (mid * gfx_cos(deg)) / 4096;
            gfx_disc(px, py, cr, color, alpha);
        }
    }
}

// --- 텍스트 -------------------------------------------------------------------------

// 글리프 한 개의 전진폭 (1/16 px)
static int adv16(const gfont_t* f, int ch) {
    if (!f->glyphs) return f->cw * 16;
    if (ch < f->first || ch > f->last) return 0;
    return f->glyphs[ch - f->first].adv16;
}

int gfx_text_width(const gfont_t* f, const char* s, int spacing) {
    int n = 0, a = 0;
    for (; s[n]; ++n) a += adv16(f, (unsigned char)s[n]) + spacing * 16;
    return n ? (a - spacing * 16 + 8) / 16 : 0;
}

// 알파 커버리지 비트맵 한 장을 (x,y) 에 칠한다
static void blit_alpha(const uint8_t* bm, int bw, int bh, int x, int y, uint32_t color, uint32_t alpha) {
    if (!gfx_clip_hits(x, y, bw, bh)) return;
    for (int j = 0; j < bh; ++j) {
        int py = y + j;
        if (py < g_cy0 || py >= g_cy1) continue;
        uint32_t* row = g_back + py * g_w;
        for (int i = 0; i < bw; ++i) {
            uint32_t c = bm[j * bw + i];
            if (!c) continue;
            int px = x + i;
            if (px < g_cx0 || px >= g_cx1) continue;
            uint32_t a = alpha >= 255 ? c : c * alpha / 255;
            row[px] = a >= 255 ? color : blend_px(row[px], color, a);
        }
    }
}

// 고정폭: (x,y) = 셀 왼쪽 위.  프로포셔널: (x,y) = 줄 왼쪽 위 (펜 위치), 글리프 하나만 그린다.
void gfx_glyph(const gfont_t* f, int x, int y, int ch, uint32_t color, uint32_t alpha) {
    if (ch < f->first || ch > f->last) return;
    if (f->glyphs) {
        const gglyph_t* g = &f->glyphs[ch - f->first];
        if (g->w) blit_alpha(f->pbits + g->off, g->w, g->h, x + g->xo, y + f->baseline + g->yo, color, alpha);
        return;
    }
    blit_alpha(f->bits + (ch - f->first) * f->cw * f->ch, f->cw, f->ch, x, y, color, alpha);
}

// 글자 사이 spacing 픽셀 추가 (음수 가능). 출력 끝 x 좌표 반환.
int gfx_text(const gfont_t* f, int x, int y, const char* s, uint32_t color, uint32_t alpha, int spacing) {
    int pen = x * 16;                       // 1/16 px 단위로 누적해 반올림 오차를 줄인다
    for (; *s; ++s) {
        gfx_glyph(f, (pen + 8) >> 4, y, (unsigned char)*s, color, alpha);
        pen += adv16(f, (unsigned char)*s) + spacing * 16;
    }
    return (pen + 8) >> 4;
}

int gfx_text_glow(const gfont_t* f, int x, int y, const char* s, uint32_t color, uint32_t glow,
                  uint32_t alpha, int spacing) {
    static const int8_t off[8][2] = {{-2,0},{2,0},{0,-2},{0,2},{-1,-1},{1,-1},{-1,1},{1,1}};
    uint32_t ga = alpha * 38 / 255;
    for (int k = 0; k < 8; ++k) gfx_text(f, x + off[k][0], y + off[k][1], s, glow, ga, spacing);
    return gfx_text(f, x, y, s, color, alpha, spacing);
}
