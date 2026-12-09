// kernel/elf.c - ELF 실행 파일 로더
// RAM 디스크에서 ELF 파일을 읽어 프로세스로 실행

#include <stdint.h>
#include "usermem.h"
#include "tasks.h"

// ELF 헤더 구조체
#define EI_NIDENT 16

typedef struct {
    unsigned char e_ident[EI_NIDENT];
    uint16_t      e_type;
    uint16_t      e_machine;
    uint32_t      e_version;
    uint32_t      e_entry;
    uint32_t      e_phoff;
    uint32_t      e_shoff;
    uint32_t      e_flags;
    uint16_t      e_ehsize;
    uint16_t      e_phentsize;
    uint16_t      e_phnum;
    uint16_t      e_shentsize;
    uint16_t      e_shnum;
    uint16_t      e_shstrndx;
} elf_header_t;

// 프로그램 헤더 구조체
typedef struct {
    uint32_t p_type;
    uint32_t p_offset;
    uint32_t p_vaddr;
    uint32_t p_paddr;
    uint32_t p_filesz;
    uint32_t p_memsz;
    uint32_t p_flags;
    uint32_t p_align;
} elf_program_header_t;

#define PT_LOAD 1

// ELF 매직 넘버 확인
static int elf_check_magic(elf_header_t* header) {
    return (header->e_ident[0] == 0x7F &&
            header->e_ident[1] == 'E' &&
            header->e_ident[2] == 'L' &&
            header->e_ident[3] == 'F');
}

// 유저 영역은 [USER_BASE, USER_END) 하나뿐이다. 세그먼트는 거기에만 올릴 수 있고(스택 예약분 제외),
// 그 영역은 paging.c 에서 User 비트가 켜진 4MiB 페이지다. 동시에 유저 프로그램 하나만 실행할 수 있다.
extern int ramfs_read(const char* name, const char** out_data, uint32_t* out_size);
extern void console_write(const char* s, uint8_t color);
extern void console_write_dec(uint32_t v, uint8_t color);
extern void console_write_hex(uint32_t v, uint8_t color);
extern uint8_t make_color(uint8_t fg, uint8_t bg);
extern uint32_t user_write_bytes;

static int user_busy = 0;

// ELF 를 유저 영역에 올리고 entry 를 돌려준다. 실패하면 음수 오류 코드.
static int elf_load_image(const char* filename, uint32_t* entry_out) {
    const char* file_data = 0;
    uint32_t file_size = 0;

    if (!ramfs_read(filename, &file_data, &file_size)) return -1;         // 파일 없음
    if (file_size < sizeof(elf_header_t)) return -2;                       // 너무 작음

    elf_header_t* header = (elf_header_t*)file_data;
    if (!elf_check_magic(header)) return -3;                               // ELF 아님
    if (header->e_ident[4] != 1) return -4;                                // ELFCLASS32 아님
    if (header->e_ident[5] != 1) return -5;                                // 리틀 엔디안 아님
    if (header->e_machine != 3) return -6;                                 // i386 아님
    if (header->e_phoff == 0 || header->e_phnum == 0) return -7;           // 프로그램 헤더 없음
    if (header->e_phoff + (uint32_t)header->e_phnum * sizeof(elf_program_header_t) > file_size) return -7;

    uint32_t limit = USER_END - USER_STACK_RESERVE;
    elf_program_header_t* ph = (elf_program_header_t*)(file_data + header->e_phoff);

    // 1) 모두 검증한 뒤에 2) 복사한다 (검증 실패 시 유저 영역을 건드리지 않는다)
    for (uint16_t i = 0; i < header->e_phnum; ++i) {
        if (ph[i].p_type != PT_LOAD) continue;
        uint32_t va = ph[i].p_vaddr, memsz = ph[i].p_memsz, filesz = ph[i].p_filesz;
        if (filesz > memsz) return -9;
        if (va < USER_BASE || va >= limit || memsz > limit - va) return -9;   // 유저 영역 밖
        if (ph[i].p_offset > file_size || filesz > file_size - ph[i].p_offset) return -9;
    }
    if (header->e_entry < USER_BASE || header->e_entry >= limit) return -9;

    for (uint16_t i = 0; i < header->e_phnum; ++i) {
        if (ph[i].p_type != PT_LOAD) continue;
        char* dest = (char*)ph[i].p_vaddr;
        const char* src = file_data + ph[i].p_offset;
        for (uint32_t j = 0; j < ph[i].p_filesz; ++j) dest[j] = src[j];
        for (uint32_t j = ph[i].p_filesz; j < ph[i].p_memsz; ++j) dest[j] = 0;   // BSS
    }
    *entry_out = header->e_entry;
    return 0;
}

// ELF 를 로드해 Ring 3 태스크로 실행하고 끝날 때까지 기다린다 (쉘이 자는 동안 스케줄러가 돌린다).
// 반환: 0 = 실행했음(종료 상태는 out 인자), 음수 = 로드 오류, -10 = 이미 유저 프로그램 실행 중.
int user_run(const char* filename, int* exit_code, int* fault_vector) {
    if (user_busy) return -10;
    uint32_t entry = 0;
    int r = elf_load_image(filename, &entry);
    if (r < 0) return r;

    user_busy = 1;
    task_t* t = task_create_user(filename, entry, USER_STACK_TOP);
    if (!t) { user_busy = 0; return -8; }
    preemptive_enable();
    task_wait_children(0);
    preemptive_disable();
    int code = 0, fault = 0;
    task_get_result(t, &code, &fault);
    if (exit_code) *exit_code = code;
    if (fault_vector) *fault_vector = fault;
    user_busy = 0;
    return 0;
}

// 쉘 `run <file>` / SYS_EXEC 용 래퍼: 0 = 로드되어 실행됨
int elf_load_and_execute(const char* filename) {
    uint8_t color = make_color(0x0F, 0x00);
    int code = 0, fault = 0;
    int r = user_run(filename, &code, &fault);
    if (r < 0) return r;
    if (fault) {
        console_write("[run] ", color);
        console_write(filename, color);
        console_write(" was killed by exception vector ", color);
        console_write_dec((uint32_t)fault, color);
        console_write("\n", color);
    } else {
        console_write("[run] ", color);
        console_write(filename, color);
        console_write(" exited with status ", color);
        console_write_dec((uint32_t)code, color);
        console_write("\n", color);
    }
    return 0;
}

// `demo-usermode`: hello(Ring 3, syscall 출력, exit) + 커널 메모리 접근(#PF) + 특권 명령(#GP) 이 모두 태스크만 죽이는지 확인
int run_usermode_demo(void) {
    uint8_t color = make_color(0x0F, 0x00);
    int ok = 1;
    int code, fault;

    console_write("\n=== User Mode Demo ===\n", color);

    uint32_t before = user_write_bytes;
    code = -1; fault = -1;
    int r = user_run("hello.elf", &code, &fault);
    int hello_ok = (r == 0 && code == 0 && fault == 0 && user_write_bytes > before);
    console_write(hello_ok ? "hello.elf: ring3 + syscall + exit OK\n" : "hello.elf: FAILED\n", color);
    if (hello_ok) console_write("USERMODE OK\n", color);
    ok &= hello_ok;

    r = user_run("badmem.elf", &code, &fault);
    int mem_ok = (r == 0 && fault == 14);
    console_write(mem_ok ? "badmem.elf: kernel memory read -> #PF, task killed OK\n" : "badmem.elf: FAILED\n", color);
    r = user_run("badpriv.elf", &code, &fault);
    int priv_ok = (r == 0 && fault == 13);
    console_write(priv_ok ? "badpriv.elf: privileged instruction -> #GP, task killed OK\n" : "badpriv.elf: FAILED\n", color);
    if (mem_ok && priv_ok) console_write("USERFAULT OK\n", color);
    ok &= mem_ok && priv_ok;

    // Ring 3 코드가 타이머 IRQ 로 끊겼다 이어지는지: spin.elf 가 도는 동안 컨텍스트 스위치가 일어나야 하고 결과는 정상 종료여야 한다
    uint32_t sw0 = task_switch_count();
    r = user_run("spin.elf", &code, &fault);
    uint32_t sw = task_switch_count() - sw0;
    int spin_ok = (r == 0 && fault == 0 && code == 0 && sw >= 4);
    console_write("\nspin.elf: ring3 preempted by timer ", color);
    console_write_dec(sw, color);
    console_write(spin_ok ? " switches, resumed OK\nRING3 PREEMPT OK\n" : " switches: FAILED\n", color);
    ok &= spin_ok;
    return ok ? 0 : -1;
}
