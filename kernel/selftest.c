// kernel/selftest.c - 부팅 자가 점검 (CI 스모크 테스트용)
// 멀티부트 커맨드라인에 "selftest" 가 있을 때만 실행된다 (make selftest / make selftest-iso).
// 결과는 콘솔과 COM1 시리얼에 마커로 남는다: COOP OK / PREEMPT OK / USERMODE OK / USERFAULT OK / SELFTEST DONE

#include <stdint.h>
#include "rtc.h"

extern void console_write(const char* s, uint8_t color);
extern void console_write_dec(uint32_t v, uint8_t color);
extern uint8_t make_color(uint8_t fg, uint8_t bg);
extern int run_coop_demo(void);
extern int run_preemptive_demo(void);
extern int run_usermode_demo(void);

static int has_word(const char* s, const char* w) {
    for (; *s; ++s) {
        int i = 0;
        while (w[i] && s[i] == w[i]) ++i;
        if (!w[i] && (s[i] == 0 || s[i] == ' ')) return 1;
    }
    return 0;
}

static void put2(int v, uint8_t color) {
    if (v < 10) console_write("0", color);
    console_write_dec((uint32_t)v, color);
}

static void print_clock(void) {
    uint8_t color = make_color(0x0F, 0x00);
    struct rtc_time u, l;
    if (!rtc_read_utc(&u) || !rtc_read_local(&l)) { console_write("RTC: unreadable\n", color); return; }
    console_write("RTC utc=", color);
    console_write_dec((uint32_t)u.year, color); console_write("-", color); put2(u.month, color); console_write("-", color); put2(u.day, color);
    console_write(" ", color); put2(u.hour, color); console_write(":", color); put2(u.minute, color); console_write(":", color); put2(u.second, color);
    console_write(" local(" RTC_TZ_NAME ")=", color);
    console_write_dec((uint32_t)l.year, color); console_write("-", color); put2(l.month, color); console_write("-", color); put2(l.day, color);
    console_write(" ", color); put2(l.hour, color); console_write(":", color); put2(l.minute, color); console_write(":", color); put2(l.second, color);
    console_write("\n", color);
}

void selftest_maybe_run(uint32_t magic, uint32_t mbi) {
    if (magic != 0x2BADB002 || !mbi) return;
    uint32_t flags = *(volatile uint32_t*)mbi;
    if (!(flags & (1u << 2))) return;                       // cmdline 필드 없음
    const char* cmdline = (const char*)*(volatile uint32_t*)(mbi + 16);
    if (!cmdline || !has_word(cmdline, "selftest")) return;

    uint8_t color = make_color(0x0F, 0x00);
    console_write("SELFTEST BEGIN\n", color);
    print_clock();
    run_coop_demo();
    run_preemptive_demo();
    run_usermode_demo();
    console_write("SELFTEST DONE\n", color);

    // QEMU 종료 (ACPI 전원 끄기 포트). 실제 하드웨어에서는 아무 일도 없고 쉘로 계속 진행한다.
    __asm__ volatile("outw %0, %1" :: "a"((uint16_t)0x2000), "Nd"((uint16_t)0x604));
}
