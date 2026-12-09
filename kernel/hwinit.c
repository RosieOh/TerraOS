// kernel/hwinit.c - IDT / PIC / PIT 초기화
// kernel.c 에서 분리됨 (동작 변경 없음)

#include <stdint.h>
#include "io.h"

// --- IDT / PIC / PIT ------------------------------------------------------

struct idt_entry {
    uint16_t base_low;
    uint16_t sel;
    uint8_t  always0;
    uint8_t  flags;
    uint16_t base_high;
} __attribute__((packed));

struct idt_ptr {
    uint16_t limit;
    uint32_t base;
} __attribute__((packed));

static struct idt_entry idt[256];
static struct idt_ptr   idtp;

extern void isr0(void);
extern void isr6(void);
extern void isr8(void);
extern void isr12(void);
extern void isr13(void);
extern void isr14(void);
extern void isr128(void);  // syscall
extern void irq0(void);
extern void irq1(void);
extern void irq12(void);

volatile uint64_t timer_ticks = 0;  // time.c에서 접근 필요

static void idt_set_gate(uint8_t num, uint32_t base, uint16_t sel, uint8_t flags) {
    idt[num].base_low = (uint16_t)(base & 0xFFFF);
    idt[num].base_high = (uint16_t)((base >> 16) & 0xFFFF);
    idt[num].sel = sel;
    idt[num].always0 = 0;
    idt[num].flags = flags;
}

void idt_install(void) {
    idtp.limit = sizeof(struct idt_entry) * 256 - 1;
    idtp.base  = (uint32_t)&idt;

    for (int i = 0; i < 256; ++i) {
        idt_set_gate((uint8_t)i, 0, 0, 0);
    }

    // 0x08: 커널 코드 세그먼트, 0x8E: present, ring0, 32비트 interrupt gate
    idt_set_gate(0,  (uint32_t)isr0,  0x08, 0x8E);
    idt_set_gate(6,  (uint32_t)isr6,  0x08, 0x8E);
    idt_set_gate(8,  (uint32_t)isr8,  0x08, 0x8E);
    idt_set_gate(12, (uint32_t)isr12, 0x08, 0x8E);
    idt_set_gate(13, (uint32_t)isr13, 0x08, 0x8E);
    idt_set_gate(14, (uint32_t)isr14, 0x08, 0x8E);
    
    // 시스템 콜 인터럽트 (0x80) - 유저 모드에서도 호출 가능하도록 설정
    // 0xEE: present, ring3, 32비트 interrupt gate (유저 모드에서 호출 가능)
    idt_set_gate(128, (uint32_t)isr128, 0x08, 0xEE);

    // PIC 리맵 후 IRQ0, IRQ1 (타이머, 키보드)
    idt_set_gate(32, (uint32_t)irq0, 0x08, 0x8E);
    idt_set_gate(33, (uint32_t)irq1, 0x08, 0x8E);
    idt_set_gate(44, (uint32_t)irq12, 0x08, 0x8E);   // 마우스 (슬레이브 PIC)

    __asm__ volatile("lidt (%0)" :: "r"(&idtp));
}

void pic_remap(void) {
    // PIC 재설정 (표준 시퀀스)
    uint8_t a1 = inb(0x21);
    uint8_t a2 = inb(0xA1);

    outb(0x20, 0x11);
    outb(0xA0, 0x11);
    outb(0x21, 0x20); // Master offset 0x20
    outb(0xA1, 0x28); // Slave offset 0x28
    outb(0x21, 0x04);
    outb(0xA1, 0x02);
    outb(0x21, 0x01);
    outb(0xA1, 0x01);

    // 모든 IRQ 허용 (나중에 마스크 조정 가능)
    outb(0x21, a1 & ~(1 << 0)); // 타이머(IRQ0) 허용
    outb(0xA1, a2);
}

void pit_init(uint32_t frequency) {
    uint32_t divisor = 1193180 / frequency;
    outb(0x43, 0x36);                // 모드 3, 채널 0, LSB/MSB
    outb(0x40, (uint8_t)(divisor & 0xFF));
    outb(0x40, (uint8_t)((divisor >> 8) & 0xFF));
}
