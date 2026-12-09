// kernel/tasks.c - 멀티태스킹 (협력형 + 타이머 선점형) 과 유저 모드 태스크
//
// 구조:
//  - 태스크마다 16KiB 커널 스택을 가진다. 부팅 스레드(kmain, 쉘)는 tasks[0] 으로 "입양"되며 idle 겸 대기 태스크다.
//  - 전환은 context_switch_stack() 하나로 한다: callee-saved 레지스터를 현재 스택에 저장하고 esp 를 바꾼다.
//    선점은 IRQ0 핸들러 안에서 schedule() 이 같은 함수를 호출하는 것뿐이라, 인터럽트 프레임은 그 태스크의
//    스택에 그대로 남고 다시 선택되면 핸들러가 이어서 iret 한다.
//  - 새 태스크의 첫 진입(task_start)은 IRQ 경로를 거치지 않으므로 거기서 sti 한다. (EOI 는 irq_handler 가
//    schedule() 호출 전에 보낸다 - 안 그러면 새 태스크로 넘어가 버린 뒤 PIC 가 막힌다.)
//  - 유저 태스크는 task_start 에서 enter_usermode() 로 iret 한다. 전환 때마다 TSS.esp0 를 그 태스크의 커널 스택
//    꼭대기로 바꿔서 Ring 3 에서 들어오는 인터럽트/예외/int 0x80 이 자기 스택에서 처리되게 한다.

#include <stdint.h>
#include "theme.h"
#include "tasks.h"

typedef enum {
    TASK_STATE_READY = 0,
    TASK_STATE_RUNNING = 1,
    TASK_STATE_SLEEPING = 2,
    TASK_STATE_DONE = 3
} task_state_t;

struct task {
    const char*  name;
    void         (*entry)(void);
    uint8_t*     kstack;        // kmalloc 한 커널 스택 (부팅 태스크는 0)
    uint32_t     kstack_top;
    uint32_t     saved_esp;
    task_state_t state;
    uint32_t     pid;
    int          priority;
    int          is_user;
    uint32_t     user_entry, user_esp;
    int          exit_code;
    int          fault_vector;  // 0 = 정상 종료, 아니면 Ring 3 에서 발생한 예외 번호
};

#define MAX_TASKS   8
#define KSTACK_SIZE 16384

static task_t tasks[MAX_TASKS];
static int num_tasks = 0;               // 사용한 슬롯의 최대 개수 (슬롯은 재사용된다)
static task_t* current_task = 0;
static int preemptive_enabled = 0;
static volatile uint32_t switch_count = 0;

extern void context_switch_stack(uint32_t* save_esp, uint32_t new_esp);
extern void enter_usermode(uint32_t entry_point, uint32_t stack_pointer);
extern void* kmalloc(uint32_t size);
extern void kfree(void* ptr);
extern void console_write(const char* s, uint8_t color);
extern void console_write_dec(uint32_t value, uint8_t color);
extern uint8_t make_color(uint8_t fg, uint8_t bg);
extern void gui_idle(void);

static inline uint32_t irq_save(void) {
    uint32_t f;
    __asm__ volatile("pushf; pop %0; cli" : "=r"(f) :: "memory");
    return f;
}
static inline void irq_restore(uint32_t f) {
    if (f & 0x200) __asm__ volatile("sti" ::: "memory");
}

// 부팅 스레드를 tasks[0] 으로 등록 (최초 1회)
static void tasks_boot_init(void) {
    if (current_task) return;
    tasks[0].name = "kmain";
    tasks[0].state = TASK_STATE_RUNNING;
    tasks[0].pid = 0;
    num_tasks = 1;
    current_task = &tasks[0];
}

// 끝난 태스크의 커널 스택 회수 (현재 스택은 건드리지 않는다)
static void reap_done_tasks(void) {
    for (int i = 1; i < num_tasks; ++i) {
        if (tasks[i].state == TASK_STATE_DONE && &tasks[i] != current_task && tasks[i].kstack) {
            kfree(tasks[i].kstack);
            tasks[i].kstack = 0;
        }
    }
}

static void task_start(void) {
    __asm__ volatile("sti");
    task_t* t = current_task;
    if (t->is_user) {
        enter_usermode(t->user_entry, t->user_esp);     // 돌아오지 않는다
    } else if (t->entry) {
        t->entry();
    }
    task_exit_current();
    for (;;) __asm__ volatile("hlt");
}

static task_t* task_alloc_slot(void) {
    tasks_boot_init();
    reap_done_tasks();
    for (int i = 1; i < num_tasks; ++i) {
        if (tasks[i].state == TASK_STATE_DONE && !tasks[i].kstack) return &tasks[i];
    }
    if (num_tasks >= MAX_TASKS) return 0;
    return &tasks[num_tasks++];
}

static task_t* task_create_common(const char* name, void (*entry)(void), int is_user,
                                  uint32_t user_entry, uint32_t user_stack) {
    uint32_t fl = irq_save();
    task_t* t = task_alloc_slot();
    if (!t) { irq_restore(fl); return 0; }
    uint8_t* stack = (uint8_t*)kmalloc(KSTACK_SIZE);
    if (!stack) { t->state = TASK_STATE_DONE; irq_restore(fl); return 0; }

    uint32_t pid = (uint32_t)(t - tasks);
    t->name = name;
    t->entry = entry;
    t->kstack = stack;
    t->kstack_top = ((uint32_t)stack + KSTACK_SIZE) & ~0xFu;
    t->pid = pid;
    t->priority = 0;
    t->is_user = is_user;
    t->user_entry = user_entry;
    t->user_esp = user_stack;
    t->exit_code = 0;
    t->fault_vector = 0;

    // 초기 스택: context_switch_stack 이 pop 4번 + ret 하면 task_start 로 들어간다.
    uint32_t* sp = (uint32_t*)t->kstack_top;
    *--sp = 0;                          // task_start 의 가짜 리턴 주소
    *--sp = (uint32_t)task_start;       // ret 목적지
    *--sp = 0;                          // ebp
    *--sp = 0;                          // ebx
    *--sp = 0;                          // esi
    *--sp = 0;                          // edi
    t->saved_esp = (uint32_t)sp;
    t->state = TASK_STATE_READY;
    irq_restore(fl);
    return t;
}

task_t* task_create(const char* name, void (*entry)(void)) {
    return task_create_common(name, entry, 0, 0, 0);
}

task_t* task_create_user(const char* name, uint32_t user_entry, uint32_t user_stack) {
    return task_create_common(name, 0, 1, user_entry, user_stack);
}

// 다음에 실행할 태스크: 현재 다음 슬롯부터 한 바퀴 돌며 우선순위(낮을수록 우선)가 가장 높은 실행 가능 태스크.
// 동순위면 가장 먼저 만나는 것(라운드 로빈). 실행 가능한 게 없으면 부팅 태스크(idle).
static task_t* pick_next(void) {
    task_t* best = 0;
    int best_prio = 1000;
    int start = (int)(current_task - tasks);
    for (int k = 1; k <= num_tasks; ++k) {
        task_t* t = &tasks[(start + k) % num_tasks];
        if ((t->state == TASK_STATE_READY || t->state == TASK_STATE_RUNNING) && t->priority < best_prio) {
            best = t;
            best_prio = t->priority;
        }
    }
    return best ? best : &tasks[0];
}

// 인터럽트가 꺼진 상태에서 호출
static void switch_to(task_t* next) {
    task_t* prev = current_task;
    if (next == prev) return;
    if (prev->state == TASK_STATE_RUNNING) prev->state = TASK_STATE_READY;
    next->state = TASK_STATE_RUNNING;
    current_task = next;
    if (next->kstack_top) tss_set_kernel_stack(next->kstack_top);
    ++switch_count;
    context_switch_stack(&prev->saved_esp, next->saved_esp);
}

// 타이머 IRQ 에서 호출 (EOI 는 이미 보낸 뒤)
void schedule(void) {
    if (!preemptive_enabled || !current_task) return;
    switch_to(pick_next());
}

void task_yield(void) {
    if (!current_task) return;
    uint32_t fl = irq_save();
    switch_to(pick_next());
    irq_restore(fl);
}

void preemptive_enable(void)  { tasks_boot_init(); preemptive_enabled = 1; }
void preemptive_disable(void) { preemptive_enabled = 0; }
void preemptive_init(void)    { tasks_boot_init(); reap_done_tasks(); }

void task_set_priority(uint32_t pid, int nice) {
    for (int i = 0; i < num_tasks; ++i) {
        if (tasks[i].pid == pid) {
            if (nice < -20) nice = -20;
            if (nice > 19) nice = 19;
            tasks[i].priority = nice + 20;
            return;
        }
    }
}

void task_exit_current(void) {
    if (!current_task || current_task == &tasks[0]) return;   // 부팅 태스크(쉘)는 종료하지 않는다
    uint32_t fl = irq_save();
    (void)fl;
    current_task->state = TASK_STATE_DONE;
    switch_to(pick_next());
    for (;;) __asm__ volatile("hlt");       // 다시 스케줄될 일 없음
}

void task_set_exit_code(int code) {
    if (current_task) current_task->exit_code = code;
}

void task_kill_current(int fault_vector) {
    if (current_task && current_task != &tasks[0]) {
        current_task->fault_vector = fault_vector;
        current_task->exit_code = -fault_vector;
    }
    task_exit_current();
}

const char* task_current_name(void) { return current_task && current_task->name ? current_task->name : "?"; }
int task_current_is_user(void) { return current_task && current_task->is_user; }
uint32_t task_pid(const task_t* t) { return t ? t->pid : 0; }
uint32_t task_switch_count(void) { return switch_count; }

int task_get_result(const task_t* t, int* exit_code, int* fault_vector) {
    if (!t || t->state != TASK_STATE_DONE) return 0;
    if (exit_code) *exit_code = t->exit_code;
    if (fault_vector) *fault_vector = t->fault_vector;
    return 1;
}

void task_sleep_current(void) {
    if (current_task && current_task != &tasks[0]) {
        current_task->state = TASK_STATE_SLEEPING;
        task_yield();
    }
}

uint32_t task_get_current_pid(void) {
    return current_task ? current_task->pid : 0;
}

// fork 는 지원하지 않는다: 커널 스택에 절대 주소 포인터가 있어 단순 복사로는 동작하지 않고,
// 프로세스별 주소 공간도 없다. (이전 구현은 스택을 거꾸로 복사해 항상 망가진 태스크를 만들었다.)
uint32_t task_fork_current_pid(void) {
    return (uint32_t)-1;
}

// 부팅 태스크가 자식(tasks[1..])이 모두 끝날 때까지 기다린다.
// 협력형: 매번 양보한다. 선점형: 화면(GUI)을 갱신하면서 hlt 로 타이머를 기다린다.
static int live_children(void) {
    for (int i = 1; i < num_tasks; ++i) {
        if (tasks[i].state != TASK_STATE_DONE) return 1;
    }
    return 0;
}

void task_wait_children(int cooperative) {
    while (live_children()) {
        if (cooperative) {
            task_yield();
        } else {
            gui_idle();
            __asm__ volatile("sti; hlt");
        }
    }
}

void task_print_info(void) {
    extern void monitor_task_table(void);
    console_write("TASKS\n", ATTR_FRAME);
    monitor_task_table();
}

// 모니터/HUD 가 "kernel shell" 행을 따로 그리므로 부팅 태스크(tasks[0])는 목록에서 뺀다.
int task_get_count(void) { return num_tasks > 0 ? num_tasks - 1 : 0; }

int task_get_info(int idx, const char** name, uint32_t* pid, int* state, int* prio) {
    ++idx;
    if (idx < 1 || idx >= num_tasks) return 0;
    if (name) *name = tasks[idx].name;
    if (pid) *pid = tasks[idx].pid;
    if (state) *state = (int)tasks[idx].state;
    if (prio) *prio = tasks[idx].priority;
    return 1;
}

// ---------------------------------------------------------------------------
// 데모 (쉘 `demo-coop`, `demo-preempt`) — selftest 도 같은 함수를 쓴다.
// 출력 순서를 order[] 에 기록해 두고 끝에서 검증한 뒤 "COOP OK" / "PREEMPT OK" 를 낸다.
// ---------------------------------------------------------------------------

#define DEMO_TASKS 3
#define COOP_ROUNDS 6
#define PREEMPT_ROUNDS 8
#define ORDER_MAX 64

extern volatile uint64_t timer_ticks;
static char demo_order[ORDER_MAX];
static volatile int demo_order_n = 0;
static const char demo_ids[DEMO_TASKS] = {'A', 'B', 'C'};

static void demo_say(int who, uint32_t n, uint8_t color) {
    uint32_t fl = irq_save();       // 출력 한 줄이 중간에 선점되어 섞이지 않게
    console_write("[Task", color);
    char id[2] = { demo_ids[who], 0 };
    console_write(id, color);
    console_write(" #", color);
    console_write_dec(n, color);
    console_write("] ", color);
    if (demo_order_n < ORDER_MAX) demo_order[demo_order_n++] = demo_ids[who];
    irq_restore(fl);
}

static void coop_body(int who) {
    for (uint32_t i = 0; i < COOP_ROUNDS; ++i) {
        demo_say(who, i, who == 0 ? ATTR_VALUE : who == 1 ? ATTR_FRAME : ATTR_TEXT);
        task_yield();
    }
}
static void coop_taskA(void) { coop_body(0); }
static void coop_taskB(void) { coop_body(1); }
static void coop_taskC(void) { coop_body(2); }

static void preempt_body(int who) {
    for (uint32_t i = 0; i < PREEMPT_ROUNDS; ++i) {
        demo_say(who, i, who == 0 ? ATTR_VALUE : who == 1 ? ATTR_FRAME : ATTR_TEXT);
        // 양보하지 않고 약 1.5틱 동안 바쁘게 돈다: 타이머 선점이 없으면 다른 태스크는 절대 실행되지 못한다.
        uint64_t until = timer_ticks + 2;
        while (timer_ticks < until) { }
    }
}
static void preempt_taskA(void) { preempt_body(0); }
static void preempt_taskB(void) { preempt_body(1); }
static void preempt_taskC(void) { preempt_body(2); }

static void demo_report(const char* title, int expect_total, int alternating_check, const char* ok_marker) {
    uint8_t color = make_color(0x0F, 0x00);
    int counts[DEMO_TASKS] = {0, 0, 0};
    int changes = 0;
    for (int i = 0; i < demo_order_n; ++i) {
        for (int k = 0; k < DEMO_TASKS; ++k) if (demo_order[i] == demo_ids[k]) ++counts[k];
        if (i > 0 && demo_order[i] != demo_order[i - 1]) ++changes;
    }
    int ok = (demo_order_n == expect_total);
    for (int k = 0; k < DEMO_TASKS; ++k) if (counts[k] != expect_total / DEMO_TASKS) ok = 0;
    if (alternating_check) {
        // 협력형은 A B C A B C ... 로 정확히 번갈아야 한다
        for (int i = 0; i < demo_order_n; ++i) if (demo_order[i] != demo_ids[i % DEMO_TASKS]) ok = 0;
    } else {
        // 선점형은 한 태스크가 몰아서 끝나지 않고 계속 교대해야 한다 (전체 출력의 절반 이상이 이전과 다른 태스크)
        if (changes < expect_total / 2) ok = 0;
    }
    console_write("\n", color);
    console_write(title, color);
    console_write(": ", color);
    console_write_dec((uint32_t)demo_order_n, color);
    console_write(" lines, ", color);
    console_write_dec((uint32_t)changes, color);
    console_write(" task changes, switches=", color);
    console_write_dec(switch_count, color);
    console_write("\n", color);
    console_write(ok ? ok_marker : "DEMO FAILED", ok ? ATTR_VALUE : ATTR_WARN);
    console_write("\n", color);
}

int run_coop_demo(void) {
    uint8_t color = make_color(0x0F, 0x00);
    console_write("\n=== Cooperative Multitasking Demo ===\n", color);
    console_write("Three tasks yield() to each other; the order must be strictly A B C.\n\n", color);

    preemptive_init();
    preemptive_disable();
    demo_order_n = 0;
    uint32_t sw0 = switch_count;
    if (!task_create("TaskA", coop_taskA) || !task_create("TaskB", coop_taskB) || !task_create("TaskC", coop_taskC)) {
        console_write("task_create failed\n", ATTR_WARN);
        return -1;
    }
    task_wait_children(1);
    (void)sw0;
    demo_report("coop", DEMO_TASKS * COOP_ROUNDS, 1, "COOP OK");
    return 0;
}

int run_preemptive_demo(void) {
    uint8_t color = make_color(0x0F, 0x00);
    console_write("\n=== Preemptive Multitasking Demo ===\n", color);
    console_write("Three tasks never yield; the timer (100Hz) preempts them round-robin.\n\n", color);

    preemptive_init();
    demo_order_n = 0;
    if (!task_create("TaskA", preempt_taskA) || !task_create("TaskB", preempt_taskB) || !task_create("TaskC", preempt_taskC)) {
        console_write("task_create failed\n", ATTR_WARN);
        return -1;
    }
    preemptive_enable();
    task_wait_children(0);
    preemptive_disable();
    demo_report("preempt", DEMO_TASKS * PREEMPT_ROUNDS, 0, "PREEMPT OK");
    return 0;
}
