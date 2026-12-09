// kernel/rtc.h - CMOS RTC 읽기 + 시간대 오프셋
#ifndef TERRAOS_RTC_H
#define TERRAOS_RTC_H

#include <stdint.h>

// 로컬 시간 = RTC(UTC) + RTC_TZ_OFFSET_MINUTES. 기본 KST(UTC+9).
// 다른 시간대: 빌드 시 -DRTC_TZ_OFFSET_MINUTES=0 (UTC), -DRTC_TZ_OFFSET_MINUTES=-300 (EST) 등으로 바꾼다.
#ifndef RTC_TZ_OFFSET_MINUTES
#define RTC_TZ_OFFSET_MINUTES (9 * 60)
#endif
#ifndef RTC_TZ_NAME
#define RTC_TZ_NAME "KST"
#endif

struct rtc_time {
    int year, month, day;      // month 1~12, day 1~31
    int hour, minute, second;  // 24시간제
};

int rtc_read_utc(struct rtc_time* t);    // RTC 원본(UTC 로 가정). 읽기 실패 시 0
int rtc_read_local(struct rtc_time* t);  // UTC + RTC_TZ_OFFSET_MINUTES (날짜 넘김 처리)

#endif
