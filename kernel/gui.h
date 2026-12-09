// kernel/gui.h - 그래픽 모드 UI (FRIDAY 디자인 언어): 부팅 애니메이션, 데스크톱, 마우스 커서, 이동/크기조절 가능한 창(Shell/Status/Tasks/Memory) + 독
#ifndef TERRAOS_GUI_H
#define TERRAOS_GUI_H

#include <stdint.h>

// 프레임버퍼를 찾아 그래픽 모드를 켠다. 성공 시 1 (콘솔 출력은 RAM 섀도 버퍼로 전환됨).
// 실패하면 0 을 반환하고 아무것도 바꾸지 않는다 -> 기존 VGA 텍스트 TUI 가 그대로 동작.
int  gui_init(uint32_t multiboot_info_addr);
int  gui_active(void);

void gui_timer_ready(void);                 // sti 이후: PIT 기반 애니메이션 활성화
void gui_idle(void);                        // 키 입력을 기다리는 동안 호출 (애니메이션/프레젠트)
int  gui_delay_ms(uint32_t ms, int skippable);

void gui_boot_begin(void);
void gui_boot_step(const char* name, const char* detail);
void gui_boot_end(void);

int  gui_command_submitted(const char* line);   // 셸이 명령 한 줄을 읽은 직후: home/shell 이면 1 (처리됨)
void gui_status_screen(void);               // status / hud: Status 창을 연다 (바로 프롬프트로 돌아옴)

#endif
