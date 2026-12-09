// kernel/syscall.c - 시스템 콜 인터페이스
// 유저 모드 프로그램이 커널 서비스를 요청하는 메커니즘

#include <stdint.h>
#include "usermem.h"

// 시스템 콜 번호 정의
#define SYS_WRITE   1
#define SYS_READ    2
#define SYS_EXIT    3
#define SYS_FORK    4
#define SYS_GETPID  5
#define SYS_OPEN    6
#define SYS_CLOSE   7
#define SYS_WAIT    8
#define SYS_EXEC    9
#define SYS_CHDIR   10
#define SYS_GETCWD  11
#define SYS_STAT    12
#define SYS_PIPE    13
#define SYS_DUP2    14

// ---------------------------------------------------------------------------
// 유저 포인터 검증
//
// 가정(코드 근거):
//  - gdt.c: 유저 코드/데이터 세그먼트는 base=0, limit=4GiB 플랫 모델이라
//    세그먼트만으로는 커널 메모리 접근이 막히지 않는다.
//  - paging.c: 유저 영역 [USER_BASE, USER_END) = 16~20MiB 만 User 비트가 켜져 있고 나머지는 Supervisor 전용이다.
//    그래서 Ring 3 이 커널 메모리를 만지면 #PF 가 나고 태스크만 죽는다.
//  - user/user.ld: 유저 ELF는 0x01000000(16MiB)에 링크된다.
//  - kernel/linker.ld: 커널 이미지는 1MiB부터 시작한다.
//
// 따라서 "유저 영역"을 [USER_REGION_BASE, USER_REGION_END) 로 정의하고,
// NULL/하위 1MiB(BIOS, VGA 버퍼 0xB8000 등)와 상위 2GiB 이상 주소, 그리고
// 주소 계산이 32비트에서 wrap-around 되는 범위를 거부한다.
// 커널 이미지(1MiB~)와 힙은 이 범위와 겹치므로, 이 검사는 완전한 커널 보호가
// 아니라 명백히 잘못된 포인터를 거르는 최소 방어선이다. 진짜 분리는 유저 전용
// 주소 공간(User 비트 + 별도 페이지 디렉터리)이 필요하다.
// ---------------------------------------------------------------------------
#define USER_REGION_BASE 0x00100000u
#define USER_REGION_END  0x80000000u
#define USER_STR_MAX     256u

extern int task_current_is_user(void);
static int user_range_ok(const void* ptr, uint32_t len) {
    uint32_t addr = (uint32_t)ptr;
    uint32_t base = USER_REGION_BASE, end = USER_REGION_END;
    // Ring 3 태스크가 부른 syscall 은 실제 유저 영역(usermem.h, User 비트가 켜진 페이지)만 허용한다.
    // 커널 내부 호출(쉘 syscall-test 등)은 기존 [1MiB, 2GiB) 범위를 그대로 쓴다. 유저 영역은 그 안에 포함된다.
    if (task_current_is_user()) { base = USER_BASE; end = USER_END; }
    if (addr < base || addr >= end) return 0;
    if (len == 0) return 1;
    if (len > end - addr) return 0;  // wrap-around 및 영역 초과 방지
    return 1;
}

// NUL 로 끝나는 유저 문자열 검증 (최대 USER_STR_MAX 바이트)
static int user_str_ok(const char* s) {
    if (!user_range_ok(s, 1)) return 0;
    for (uint32_t i = 0; i < USER_STR_MAX; ++i) {
        if (!user_range_ok(s + i, 1)) return 0;
        if (s[i] == '\0') return 1;
    }
    return 0;  // 종료 문자 없음
}

// 파일 디스크립터 관리 (앞에 정의하여 sys_read/sys_write에서 사용)
#define MAX_FDS 16
#define FD_STDIN  0
#define FD_STDOUT 1
#define FD_STDERR 2

typedef struct {
    int valid;
    const char* filename;
    uint32_t offset;
    int is_pipe;        // 파이프 여부
    int pipe_idx;       // 파이프 인덱스 (pipe.c의 pipes 배열 인덱스)
    int is_read_end;    // 읽기 끝인지 쓰기 끝인지 (파이프용)
} fd_entry_t;

uint32_t user_write_bytes = 0;   // Ring 3 이 SYS_WRITE 로 출력한 바이트 수 (selftest 검증용)

static fd_entry_t fd_table[MAX_FDS];
static int fd_table_initialized = 0;

static void fd_table_init(void) {
    if (fd_table_initialized) return;
    
    // 표준 입출력 초기화
    fd_table[FD_STDIN].valid = 1;
    fd_table[FD_STDIN].filename = "<stdin>";
    fd_table[FD_STDIN].offset = 0;
    fd_table[FD_STDIN].is_pipe = 0;
    
    fd_table[FD_STDOUT].valid = 1;
    fd_table[FD_STDOUT].filename = "<stdout>";
    fd_table[FD_STDOUT].offset = 0;
    fd_table[FD_STDOUT].is_pipe = 0;
    
    fd_table[FD_STDERR].valid = 1;
    fd_table[FD_STDERR].filename = "<stderr>";
    fd_table[FD_STDERR].offset = 0;
    fd_table[FD_STDERR].is_pipe = 0;
    
    fd_table_initialized = 1;
}

// 시스템 콜 핸들러 함수들
static uint32_t sys_write(uint32_t fd, const char* buf, uint32_t len) {
    fd_table_init();
    
    if (!user_range_ok(buf, len)) return (uint32_t)-1;
    if (fd >= MAX_FDS || !fd_table[fd].valid) {
        return (uint32_t)-1;
    }
    
    // 파이프인 경우
    if (fd_table[fd].is_pipe && !fd_table[fd].is_read_end) {
        extern uint32_t pipe_write(int pipe_idx, const char* buf, uint32_t len);
        return pipe_write(fd_table[fd].pipe_idx, buf, len);
    }
    
    // stdout/stderr인 경우
    if (fd == FD_STDOUT || fd == FD_STDERR) {
        if (task_current_is_user()) user_write_bytes += len;
        extern void console_write(const char* s, uint8_t color);
        extern uint8_t make_color(uint8_t fg, uint8_t bg);
        extern void console_putc(char c, uint8_t color);
        
        uint8_t color = make_color(0x0F, 0x00);  // 흰색
        for (uint32_t i = 0; i < len && buf[i] != '\0'; ++i) {
            if (buf[i] == '\n') {
                console_putc('\n', color);
            } else {
                console_putc(buf[i], color);
            }
        }
        return len;
    }
    
    return (uint32_t)-1;
}

static uint32_t sys_read(uint32_t fd, char* buf, uint32_t len) {
    fd_table_init();
    
    if (len == 0) return 0;  // 아래 len - 1 언더플로 방지
    if (!user_range_ok(buf, len)) return (uint32_t)-1;
    if (fd >= MAX_FDS || !fd_table[fd].valid) {
        return (uint32_t)-1;
    }
    
    // 파이프인 경우
    if (fd_table[fd].is_pipe && fd_table[fd].is_read_end) {
        extern uint32_t pipe_read(int pipe_idx, char* buf, uint32_t len);
        return pipe_read(fd_table[fd].pipe_idx, buf, len);
    }
    
    // stdin인 경우
    if (fd == FD_STDIN) {
        extern char keyboard_read_char(void);
        
        uint32_t i = 0;
        while (i < len - 1) {
            char c = keyboard_read_char();
            if (c == '\n') {
                buf[i++] = '\n';
                break;
            }
            buf[i++] = c;
        }
        buf[i] = '\0';
        return i;
    }
    
    return (uint32_t)-1;
}

static void sys_exit(uint32_t status) {
    // 현재 태스크 종료 (tasks.c에서). 유저 태스크는 돌아오지 않고 쉘(부팅 태스크)로 제어가 넘어간다.
    extern void task_set_exit_code(int code);
    extern void task_exit_current(void);
    task_set_exit_code((int)status);
    task_exit_current();
}

static int fd_alloc(void) {
    fd_table_init();
    for (int i = 3; i < MAX_FDS; ++i) {
        if (!fd_table[i].valid) {
            fd_table[i].valid = 1;
            return i;
        }
    }
    return -1;
}

static void fd_free(int fd) {
    if (fd >= 0 && fd < MAX_FDS) {
        fd_table[fd].valid = 0;
        fd_table[fd].filename = 0;
        fd_table[fd].offset = 0;
    }
}

static uint32_t sys_open(const char* filename, uint32_t flags) {
    (void)flags;  // flags는 나중에 구현
    
    if (!user_str_ok(filename)) return (uint32_t)-1;
    fd_table_init();
    
    // RAM 디스크에서 파일 찾기
    extern int ramfs_read(const char* name, const char** out_data, uint32_t* out_size);
    const char* data = 0;
    uint32_t size = 0;
    
    if (!ramfs_read(filename, &data, &size)) {
        return (uint32_t)-1;  // 파일을 찾을 수 없음
    }
    
    int fd = fd_alloc();
    if (fd < 0) {
        return (uint32_t)-1;  // 파일 디스크립터 할당 실패
    }
    
    fd_table[fd].filename = filename;
    fd_table[fd].offset = 0;
    
    return (uint32_t)fd;
}

static uint32_t sys_close(uint32_t fd) {
    if (fd < 3) {
        return 0;  // 표준 입출력은 닫을 수 없음
    }
    
    fd_free((int)fd);
    return 0;
}

static uint32_t sys_read_file(uint32_t fd, char* buf, uint32_t len) {
    if (fd == FD_STDIN) {
        return sys_read(fd, buf, len);
    }
    
    if (!user_range_ok(buf, len)) return (uint32_t)-1;
    
    if (fd >= MAX_FDS || !fd_table[fd].valid) {
        return (uint32_t)-1;
    }
    
    // RAM 디스크에서 파일 읽기
    extern int ramfs_read(const char* name, const char** out_data, uint32_t* out_size);
    const char* data = 0;
    uint32_t size = 0;
    
    if (!ramfs_read(fd_table[fd].filename, &data, &size)) {
        return (uint32_t)-1;
    }
    
    uint32_t offset = fd_table[fd].offset;
    if (offset >= size) {
        return 0;  // EOF
    }
    
    uint32_t to_read = len;
    if (offset + to_read > size) {
        to_read = size - offset;
    }
    
    for (uint32_t i = 0; i < to_read; ++i) {
        buf[i] = data[offset + i];
    }
    
    fd_table[fd].offset += to_read;
    return to_read;
}

static uint32_t sys_fork(void) {
    // 현재 태스크 복제
    extern uint32_t task_fork_current_pid(void);
    uint32_t new_pid = task_fork_current_pid();
    if (new_pid == (uint32_t)-1) {
        return (uint32_t)-1;
    }
    
    // 새 프로세스의 PID 반환 (부모 프로세스)
    // 자식 프로세스는 0 반환 (나중에 개선)
    return new_pid;
}

static uint32_t sys_getpid(void) {
    // 현재 프로세스 ID 반환 (tasks.c에서)
    extern uint32_t task_get_current_pid(void);
    return task_get_current_pid();
}

static uint32_t sys_wait(uint32_t pid) {
    (void)pid;
    // 깨워 줄 쪽(자식 종료 통지)이 없어서 재우면 영영 못 깨어난다. 아직 지원하지 않는다.
    return (uint32_t)-1;
}

static uint32_t sys_exec(const char* filename) {
    if (!user_str_ok(filename)) return (uint32_t)-1;
    if (task_current_is_user()) return (uint32_t)-1;   // 유저 영역이 하나뿐이라 Ring 3 에서의 exec 는 지원하지 않는다
    
    // ELF 파일 로드 및 실행
    extern int elf_load_and_execute(const char* filename);
    int result = elf_load_and_execute(filename);
    if (result == 0) {
        // 현재 프로세스를 종료하고 새 프로세스로 전환
        extern void task_exit_current(void);
        task_exit_current();
        return 0;
    }
    return (uint32_t)-1;
}

static uint32_t sys_pipe(uint32_t* pipefd) {
    if (pipefd && !user_range_ok(pipefd, 2 * sizeof(uint32_t))) return (uint32_t)-1;
    
    // 파이프 생성
    extern int pipe_create(uint32_t* read_fd, uint32_t* write_fd);
    uint32_t read_fd, write_fd;
    if (pipe_create(&read_fd, &write_fd) != 0) {
        return (uint32_t)-1;
    }
    
    // 파이프 인덱스 계산 (pipe_create가 100 + pipe_count * 2를 반환하므로)
    int pipe_idx = (read_fd - 100) / 2;
    
    // 파일 디스크립터 할당
    fd_table_init();
    int read_fd_idx = fd_alloc();
    int write_fd_idx = fd_alloc();
    
    if (read_fd_idx < 0 || write_fd_idx < 0) {
        if (read_fd_idx >= 0) fd_free(read_fd_idx);
        if (write_fd_idx >= 0) fd_free(write_fd_idx);
        return (uint32_t)-1;
    }
    
    // 파이프 FD 설정
    fd_table[read_fd_idx].is_pipe = 1;
    fd_table[read_fd_idx].pipe_idx = pipe_idx;  // 실제 파이프 인덱스
    fd_table[read_fd_idx].is_read_end = 1;
    fd_table[read_fd_idx].filename = "<pipe>";
    
    fd_table[write_fd_idx].is_pipe = 1;
    fd_table[write_fd_idx].pipe_idx = pipe_idx;  // 같은 파이프 인덱스
    fd_table[write_fd_idx].is_read_end = 0;
    fd_table[write_fd_idx].filename = "<pipe>";
    
    // 사용자 공간에 FD 반환
    if (pipefd) {
        pipefd[0] = read_fd_idx;
        pipefd[1] = write_fd_idx;
    }
    
    return 0;
}

static uint32_t sys_dup2(uint32_t oldfd, uint32_t newfd) {
    fd_table_init();
    
    if (oldfd >= MAX_FDS || !fd_table[oldfd].valid) {
        return (uint32_t)-1;
    }
    
    // newfd가 이미 열려있으면 닫기
    if (newfd < MAX_FDS && fd_table[newfd].valid) {
        fd_free(newfd);
    }
    
    // newfd 할당
    if (newfd >= MAX_FDS) {
        int allocated_fd = fd_alloc();
        if (allocated_fd < 0) {
            return (uint32_t)-1;
        }
        newfd = allocated_fd;
    } else {
        fd_table[newfd].valid = 1;
    }
    
    // oldfd의 내용을 newfd에 복사
    fd_table[newfd].filename = fd_table[oldfd].filename;
    fd_table[newfd].offset = fd_table[oldfd].offset;
    fd_table[newfd].is_pipe = fd_table[oldfd].is_pipe;
    fd_table[newfd].pipe_idx = fd_table[oldfd].pipe_idx;
    fd_table[newfd].is_read_end = fd_table[oldfd].is_read_end;
    
    return newfd;
}

// 시스템 콜 디스패처
uint32_t syscall_handler(uint32_t syscall_num, uint32_t arg1, uint32_t arg2, uint32_t arg3) {
    switch (syscall_num) {
        case SYS_WRITE:
            return sys_write(arg1, (const char*)arg2, arg3);
        case SYS_READ:
            // 파일 디스크립터에 따라 분기
            if (arg1 == FD_STDIN) {
                return sys_read(arg1, (char*)arg2, arg3);
            } else {
                return sys_read_file(arg1, (char*)arg2, arg3);
            }
        case SYS_EXIT:
            sys_exit(arg1);
            return 0;
        case SYS_FORK:
            return sys_fork();
        case SYS_GETPID:
            return sys_getpid();
        case SYS_OPEN:
            return sys_open((const char*)arg1, arg2);
        case SYS_CLOSE:
            return sys_close(arg1);
        case SYS_WAIT:
            return sys_wait(arg1);
        case SYS_EXEC:
            return sys_exec((const char*)arg1);
        case SYS_CHDIR:
            {
                extern int path_chdir(const char* path);
                if (!user_str_ok((const char*)arg1)) return (uint32_t)-1;
                return path_chdir((const char*)arg1) == 0 ? 0 : (uint32_t)-1;
            }
        case SYS_GETCWD:
            {
                extern const char* path_getcwd(void);
                const char* cwd = path_getcwd();
                if (arg1 && (arg2 == 0 || !user_range_ok((void*)arg1, arg2))) {
                    return (uint32_t)-1;
                }
                if (cwd && arg1 && arg2 > 0) {
                    int i = 0;
                    while (cwd[i] && i < (int)arg2 - 1) {
                        ((char*)arg1)[i] = cwd[i];
                        ++i;
                    }
                    ((char*)arg1)[i] = '\0';
                    return i;
                }
                return (uint32_t)-1;
            }
        case SYS_STAT:
            {
                // 간단한 stat 구현 (파일 존재 여부만)
                extern int ramfs_read(const char* name, const char** out_data, uint32_t* out_size);
                const char* data = 0;
                uint32_t size = 0;
                if (!user_str_ok((const char*)arg1)) return (uint32_t)-1;
                if (arg2 && !user_range_ok((void*)arg2, 2 * sizeof(uint32_t))) return (uint32_t)-1;
                if (ramfs_read((const char*)arg1, &data, &size)) {
                    // stat 구조체에 정보 채우기 (간단히)
                    if (arg2) {
                        ((uint32_t*)arg2)[0] = size;  // 파일 크기
                        ((uint32_t*)arg2)[1] = 1;      // 파일 존재
                    }
                    return 0;
                }
                return (uint32_t)-1;
            }
        case SYS_PIPE:
            return sys_pipe((uint32_t*)arg1);
        case SYS_DUP2:
            return sys_dup2(arg1, arg2);
        default:
            return (uint32_t)-1;  // 잘못된 syscall 번호
    }
}

