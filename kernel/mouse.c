// kernel/mouse.c - PS/2 마우스 드라이버
// i8042 컨트롤러의 보조(aux) 포트에 붙은 마우스를 켜고, IRQ12 로 3바이트(휠이 있으면 4바이트) 패킷을 받는다.
//  - 초기화: 보조 포트 활성화 -> 컨트롤러 설정 바이트에서 IRQ12 허용 -> 기본값(F6) -> 휠 확인(샘플레이트 200/100/80 후 ID=3)
//            -> 샘플레이트 100 -> 스트리밍 활성화(F4)
//  - 패킷 첫 바이트의 bit3 은 항상 1 이다. 아니면 동기가 어긋난 것이므로 바이트를 버리고 다시 맞춘다.
//  - 오버플로 비트가 서 있는 패킷은 버린다. 이벤트는 작은 링 버퍼에 쌓고 GUI 가 가져간다.

#include <stdint.h>
#include "io.h"
#include "mouse.h"

#define KBC_DATA   0x60
#define KBC_STATUS 0x64
#define KBC_CMD    0x64

static int      m_present = 0, m_wheel = 0;
static uint8_t  pkt[4];
static int      pkt_n = 0, pkt_len = 3;
static uint32_t n_packets = 0, n_resync = 0;

#define Q_SIZE 64
static mouse_event_t q[Q_SIZE];
static volatile uint32_t q_r = 0, q_w = 0;

// 컨트롤러 입력 버퍼가 빌 때까지 (쓰기 가능). 타임아웃 시 0.
static int wait_write(void) {
    for (int i = 0; i < 100000; ++i) if (!(inb(KBC_STATUS) & 2)) return 1;
    return 0;
}
static int wait_read(void) {
    for (int i = 0; i < 100000; ++i) if (inb(KBC_STATUS) & 1) return 1;
    return 0;
}
static void kbc_cmd(uint8_t c) { if (wait_write()) outb(KBC_CMD, c); }
static void kbc_data(uint8_t d) { if (wait_write()) outb(KBC_DATA, d); }

// 마우스(보조 장치)에 바이트 전송 후 ACK(0xFA) 확인. 성공 1.
static int mouse_write(uint8_t b) {
    for (int tries = 0; tries < 3; ++tries) {
        kbc_cmd(0xD4);
        kbc_data(b);
        if (!wait_read()) return 0;
        uint8_t r = inb(KBC_DATA);
        if (r == 0xFA) return 1;
        if (r != 0xFE) return 0;           // 0xFE = 재전송 요청
    }
    return 0;
}
static int mouse_read(uint8_t* out) {
    if (!wait_read()) return 0;
    *out = inb(KBC_DATA);
    return 1;
}
static void flush_output(void) {
    for (int i = 0; i < 64 && (inb(KBC_STATUS) & 1); ++i) (void)inb(KBC_DATA);
}

int mouse_present(void)  { return m_present; }
int mouse_has_wheel(void) { return m_wheel; }
uint32_t mouse_packets(void) { return n_packets; }
uint32_t mouse_resyncs(void) { return n_resync; }

int mouse_init(void) {
    uint32_t flags;
    __asm__ volatile("pushf; pop %0; cli" : "=r"(flags) :: "memory");   // 초기화 중에는 IRQ 로 바이트를 가로채지 않도록 한다
    m_present = 0; m_wheel = 0; pkt_n = 0; pkt_len = 3; q_r = q_w = 0;

    flush_output();
    kbc_cmd(0xA8);                                   // 보조 포트 활성화
    kbc_cmd(0x20);                                   // 설정 바이트 읽기
    uint8_t cfg = 0;
    if (wait_read()) cfg = inb(KBC_DATA);
    cfg |= 0x02;                                     // bit1: IRQ12 허용
    cfg &= (uint8_t)~0x20;                           // bit5: 보조 클럭 켜기
    kbc_cmd(0x60);
    kbc_data(cfg);

    uint8_t id = 0;
    int ok = mouse_write(0xFF);                      // 리셋 -> 0xAA, 0x00 (자체 점검)
    if (ok) { uint8_t t; mouse_read(&t); mouse_read(&t); }
    if (!ok) {                                       // 리셋이 안 되는 장치도 있으니 기본값 명령으로 한 번 더 확인
        ok = mouse_write(0xF6);
    } else {
        ok = mouse_write(0xF6);                      // 기본값 (샘플레이트 100, 해상도 4 count/mm)
    }
    if (ok) {
        // 스크롤 휠 확인: 샘플레이트 200 -> 100 -> 80 설정 후 장치 ID 가 3 이면 휠 마우스
        static const uint8_t magic[3] = {200, 100, 80};
        for (int i = 0; i < 3; ++i) { mouse_write(0xF3); mouse_write(magic[i]); }
        if (mouse_write(0xF2) && mouse_read(&id) && id == 3) { m_wheel = 1; pkt_len = 4; }
        mouse_write(0xF3); mouse_write(100);         // 샘플레이트 100 Hz
        ok = mouse_write(0xF4);                      // 데이터 보고(스트리밍) 활성화
    }
    flush_output();
    if (ok) {
        m_present = 1;
        outb(0x21, inb(0x21) & (uint8_t)~(1u << 2)); // 마스터 PIC: IRQ2 (슬레이브 캐스케이드)
        outb(0xA1, inb(0xA1) & (uint8_t)~(1u << 4)); // 슬레이브 PIC: IRQ12
    }
    if (flags & 0x200) __asm__ volatile("sti" ::: "memory");
    return m_present;
}

static void push_event(int dx, int dy, int wheel, uint8_t buttons) {
    uint32_t w = q_w;
    if (((w + 1) % Q_SIZE) == q_r) return;           // 가득 참: 가장 새 이벤트를 버린다
    q[w].dx = (int16_t)dx; q[w].dy = (int16_t)dy; q[w].wheel = (int8_t)wheel; q[w].buttons = buttons;
    q_w = (w + 1) % Q_SIZE;
}

static void handle_byte(uint8_t b) {
    if (pkt_n == 0 && !(b & 0x08)) { ++n_resync; return; }   // 첫 바이트는 bit3 이 항상 1: 아니면 동기 어긋남 -> 버림
    pkt[pkt_n++] = b;
    if (pkt_n < pkt_len) return;
    pkt_n = 0;
    if (pkt[0] & 0xC0) { ++n_resync; return; }               // x/y 오버플로: 값이 믿을 수 없으니 버린다
    int dx = pkt[1] - ((pkt[0] & 0x10) ? 256 : 0);
    int dy = pkt[2] - ((pkt[0] & 0x20) ? 256 : 0);
    int wheel = 0;
    if (m_wheel) { wheel = (int8_t)(pkt[3] & 0x08 ? (pkt[3] | 0xF0) : (pkt[3] & 0x0F)); }
    ++n_packets;
    push_event(dx, -dy, wheel, pkt[0] & 7);
}

void mouse_irq_handler(void) {
    // 컨트롤러에 쌓인 보조 장치 바이트를 모두 읽는다 (bit5 = 보조 포트 데이터)
    for (int i = 0; i < 16; ++i) {
        uint8_t st = inb(KBC_STATUS);
        if (!(st & 1)) break;
        uint8_t b = inb(KBC_DATA);
        if (st & 0x20) handle_byte(b);
    }
}

int mouse_poll(mouse_event_t* ev) {
    if (q_r == q_w) return 0;
    *ev = q[q_r];
    q_r = (q_r + 1) % Q_SIZE;
    return 1;
}
