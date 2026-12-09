// kernel/serial.c - COM1(115200 8N1) 시리얼 출력
// 콘솔 출력을 그대로 미러링해서 QEMU `-serial` 로그/CI 스모크 테스트에서 확인할 수 있게 한다.

#include <stdint.h>
#include "io.h"

#define COM1 0x3F8

static int serial_ready = 0;

void serial_init(void) {
    outb(COM1 + 1, 0x00);   // 인터럽트 끔
    outb(COM1 + 3, 0x80);   // DLAB
    outb(COM1 + 0, 0x01);   // 115200 baud
    outb(COM1 + 1, 0x00);
    outb(COM1 + 3, 0x03);   // 8N1
    outb(COM1 + 2, 0xC7);   // FIFO
    outb(COM1 + 4, 0x0B);
    serial_ready = 1;
}

void serial_putc(char c) {
    if (!serial_ready) return;
    if (c == '\n') serial_putc('\r');
    for (int i = 0; i < 100000; ++i) {          // 포트가 없는 환경에서 멈추지 않도록 상한을 둔다
        if (inb(COM1 + 5) & 0x20) break;
    }
    outb(COM1, (uint8_t)c);
}

void serial_write(const char* s) {
    while (*s) serial_putc(*s++);
}
