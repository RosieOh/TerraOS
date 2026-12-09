// kernel/tasks.h - 태스크/스케줄러 공개 API
#ifndef TERRAOS_TASKS_H
#define TERRAOS_TASKS_H

#include <stdint.h>

typedef struct task task_t;

void     tss_set_kernel_stack(uint32_t esp0);          // gdt.c

task_t*  task_create(const char* name, void (*entry)(void));
task_t*  task_create_user(const char* name, uint32_t user_entry, uint32_t user_stack);
void     task_yield(void);                             // 협력형 전환
void     task_exit_current(void);                      // 현재 태스크 종료 (유저/커널 태스크는 돌아오지 않음)
void     task_kill_current(int fault_vector);          // Ring 3 예외로 태스크 강제 종료
int      task_current_is_user(void);
uint32_t task_pid(const task_t* t);
void     task_set_exit_code(int code);
int      task_get_result(const task_t* t, int* exit_code, int* fault_vector);   // DONE 이면 1
void     task_wait_children(int cooperative);          // 부팅 태스크(쉘)가 자식이 모두 끝날 때까지 대기
uint32_t task_switch_count(void);
void     preemptive_enable(void);
void     preemptive_disable(void);

#endif
