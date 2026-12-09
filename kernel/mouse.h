// kernel/mouse.h - PS/2 마우스 (i8042 보조 포트, IRQ12)
#ifndef TERRAOS_MOUSE_H
#define TERRAOS_MOUSE_H

#include <stdint.h>

#define MOUSE_BTN_L 1
#define MOUSE_BTN_R 2
#define MOUSE_BTN_M 4

typedef struct {
    int16_t dx, dy;       // 화면 좌표 기준 (아래쪽이 +y)
    int8_t  wheel;        // 휠 (+ = 아래로), 휠이 없으면 0
    uint8_t buttons;      // MOUSE_BTN_* 비트 마스크 (이 패킷 이후 상태)
} mouse_event_t;

// 보조 장치를 켜고 스트리밍을 시작한다. 마우스가 있으면 1 (IRQ12/캐스케이드 마스크 해제), 없으면 0.
int  mouse_init(void);
int  mouse_present(void);
int  mouse_has_wheel(void);
void mouse_irq_handler(void);                 // IRQ12 (인터럽트 컨텍스트)
int  mouse_poll(mouse_event_t* ev);           // 큐에서 이벤트 하나 꺼냄 (없으면 0)
uint32_t mouse_packets(void);                 // 정상 패킷 수 / 재동기 횟수 (디버그용)
uint32_t mouse_resyncs(void);

#endif
