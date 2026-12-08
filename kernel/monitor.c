// kernel/monitor.c - 성능 모니터링 (top, vmstat) - HUD 테마 적용

#include <stdint.h>
#include "theme.h"

// 외부 함수들
extern void console_write(const char* s, uint8_t color);
extern void console_putc(char c, uint8_t color);
extern void console_write_dec(uint32_t value, uint8_t color);
extern void heap_get_info(uint32_t* total, uint32_t* used, uint32_t* free);
extern uint32_t time_get_seconds(void);
extern void time_format_seconds(uint32_t seconds, char* buffer, int buffer_size);
extern void memory_get_info(uint32_t* total, uint32_t* used);
extern int  task_get_count(void);
extern int  task_get_info(int idx, const char** name, uint32_t* pid, int* state, int* prio);

static void pad_to(int written, int width, uint8_t color) {
    for (int i = written; i < width; ++i) console_putc(' ', color);
}

static int str_width(const char* s) {
    int n = 0;
    while (s[n]) ++n;
    return n;
}

static int dec_width(uint32_t v) {
    int n = 1;
    while (v >= 10) { v /= 10; ++n; }
    return n;
}

static void kv_dec(const char* label, uint32_t value, const char* unit) {
    console_write("  ", ATTR_VALUE);
    console_write(label, ATTR_DIM);
    pad_to(str_width(label), 8, ATTR_DIM);
    console_write_dec(value, ATTR_VALUE);
    if (unit) console_write(unit, ATTR_DIM);
    console_putc('\n', ATTR_VALUE);
}

static const char* state_str(int s) {
    return s == 0 ? "READY" : s == 1 ? "RUNNING" : s == 2 ? "SLEEPING" : "DONE";
}

// 태스크 목록 표 (top / ps 공용)
void monitor_task_table(void) {
    console_write("  PID  NAME             STATE      PRIO\n", ATTR_DIM);
    // 커널 셸은 항상 실행 중인 컨텍스트이므로 첫 행으로 표시한다.
    console_write("  0    kernel shell     ", ATTR_VALUE);
    console_write("RUNNING    ", ATTR_FRAME);
    console_write("0\n", ATTR_VALUE);
    for (int i = 0; i < task_get_count(); ++i) {
        const char* name = "?";
        uint32_t pid = 0;
        int st = 0, prio = 0;
        if (!task_get_info(i, &name, &pid, &st, &prio)) continue;
        uint8_t sc = st == 1 ? ATTR_FRAME : (st >= 2 ? ATTR_INACTIVE : ATTR_DIM);
        console_write("  ", ATTR_VALUE);
        console_write_dec(pid, ATTR_VALUE);
        pad_to(dec_width(pid), 5, ATTR_VALUE);
        console_write(name, ATTR_VALUE);
        pad_to(str_width(name), 17, ATTR_VALUE);
        console_write(state_str(st), sc);
        pad_to(str_width(state_str(st)), 11, sc);
        console_write_dec((uint32_t)prio, ATTR_VALUE);
        console_putc('\n', ATTR_VALUE);
    }
}

// 프로세스 정보 표시 (top)
void monitor_top(void) {
    uint32_t total_mem = 0, used_mem = 0, heap_total = 0, heap_used = 0, heap_free = 0;
    char up[16];

    console_write("PROCESS MONITOR\n", ATTR_FRAME);
    monitor_task_table();

    memory_get_info(&total_mem, &used_mem);
    heap_get_info(&heap_total, &heap_used, &heap_free);

    console_putc('\n', ATTR_VALUE);
    kv_dec("FRAMES", used_mem / 1024, " KB used");
    kv_dec("HEAP", heap_free / 1024, " KB free");
    time_format_seconds(time_get_seconds(), up, sizeof(up));
    console_write("  ", ATTR_VALUE);
    console_write("UPTIME  ", ATTR_DIM);
    console_write(up, ATTR_VALUE);
    console_putc('\n', ATTR_VALUE);
}

// 시스템 통계 (vmstat)
void monitor_vmstat(void) {
    uint32_t total_mem = 0, used_mem = 0, heap_total = 0, heap_used = 0, heap_free = 0;

    console_write("SYSTEM STATISTICS\n", ATTR_FRAME);

    memory_get_info(&total_mem, &used_mem);
    heap_get_info(&heap_total, &heap_used, &heap_free);

    console_write("Frames\n", ATTR_FRAME);
    kv_dec("total", total_mem / 1024, " KB");
    kv_dec("used", used_mem / 1024, " KB");
    kv_dec("free", (total_mem - used_mem) / 1024, " KB");

    console_write("Heap\n", ATTR_FRAME);
    kv_dec("total", heap_total / 1024, " KB");
    kv_dec("used", heap_used / 1024, " KB");
    kv_dec("free", heap_free / 1024, " KB");

    kv_dec("uptime", time_get_seconds(), " s");
}
