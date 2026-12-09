// kernel/rtc.c - CMOS RTC 읽기
// - 상태 레지스터 A 의 UIP(업데이트 진행 중) 비트가 꺼질 때까지 기다린 뒤 읽고, 두 번 연속 같은 값이 나올 때까지 반복한다.
// - 상태 레지스터 B: bit2 = 이진(1)/BCD(0), bit1 = 24시간제(1)/12시간제(0). 12시간제는 hour 의 bit7 이 PM.

#include <stdint.h>
#include "io.h"
#include "rtc.h"

static uint8_t cmos_read(uint8_t reg) {
    outb(0x70, reg);
    return inb(0x71);
}

static int rtc_updating(void) {
    return (cmos_read(0x0A) & 0x80) != 0;
}

struct raw { uint8_t s, m, h, d, mo, y, c; };

static void read_raw(struct raw* r) {
    for (int i = 0; i < 10000 && rtc_updating(); ++i) { }
    r->s = cmos_read(0x00); r->m = cmos_read(0x02); r->h = cmos_read(0x04);
    r->d = cmos_read(0x07); r->mo = cmos_read(0x08); r->y = cmos_read(0x09);
    r->c = cmos_read(0x32);
}

static int raw_eq(const struct raw* a, const struct raw* b) {
    return a->s == b->s && a->m == b->m && a->h == b->h && a->d == b->d &&
           a->mo == b->mo && a->y == b->y && a->c == b->c;
}

static uint8_t bcd(uint8_t v) { return (uint8_t)((v >> 4) * 10 + (v & 0x0F)); }

int rtc_read_utc(struct rtc_time* t) {
    struct raw a, b;
    read_raw(&a);
    for (int i = 0; i < 5; ++i) {
        read_raw(&b);
        if (raw_eq(&a, &b)) break;
        a = b;
    }
    uint8_t regb = cmos_read(0x0B);
    int binary = (regb & 0x04) != 0;
    int h24 = (regb & 0x02) != 0;

    int pm = 0;
    if (!h24) { pm = (a.h & 0x80) != 0; a.h &= 0x7F; }
    int s = a.s, m = a.m, h = a.h, d = a.d, mo = a.mo, y = a.y, c = a.c;
    if (!binary) { s = bcd((uint8_t)s); m = bcd((uint8_t)m); h = bcd((uint8_t)h); d = bcd((uint8_t)d);
                   mo = bcd((uint8_t)mo); y = bcd((uint8_t)y); c = bcd((uint8_t)c); }
    if (!h24) { h %= 12; if (pm) h += 12; }   // 12시 = 0시(AM) / 12시(PM)

    if (s > 59 || m > 59 || h > 23 || d < 1 || d > 31 || mo < 1 || mo > 12) return 0;
    t->second = s; t->minute = m; t->hour = h; t->day = d; t->month = mo;
    t->year = (c >= 19 && c <= 30) ? c * 100 + y : 2000 + y;
    return 1;
}

static int days_in_month(int year, int month) {
    static const int dm[12] = {31,28,31,30,31,30,31,31,30,31,30,31};
    int leap = (year % 4 == 0 && year % 100 != 0) || year % 400 == 0;
    return dm[month - 1] + (month == 2 && leap);
}

int rtc_read_local(struct rtc_time* t) {
    if (!rtc_read_utc(t)) return 0;
    int total = t->hour * 60 + t->minute + RTC_TZ_OFFSET_MINUTES;
    int day_shift = 0;
    while (total < 0)     { total += 24 * 60; --day_shift; }
    while (total >= 1440) { total -= 24 * 60; ++day_shift; }
    t->hour = total / 60; t->minute = total % 60;
    while (day_shift > 0) {
        if (++t->day > days_in_month(t->year, t->month)) { t->day = 1; if (++t->month > 12) { t->month = 1; ++t->year; } }
        --day_shift;
    }
    while (day_shift < 0) {
        if (--t->day < 1) { if (--t->month < 1) { t->month = 12; --t->year; } t->day = days_in_month(t->year, t->month); }
        ++day_shift;
    }
    return 1;
}
