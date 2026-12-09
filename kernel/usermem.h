// kernel/usermem.h - 유저 영역(User region) 정의
// paging.c(User 비트 매핑), elf.c(로더 범위 검사), syscall.c(포인터 검증)가 같은 값을 쓰도록 한 곳에 둔다.
// 이 영역은 syscall.c 의 [1MiB, 2GiB) 기본 검증 범위 안에 있어야 한다.
#ifndef TERRAOS_USERMEM_H
#define TERRAOS_USERMEM_H

#define USER_BASE       0x01000000u               // 16 MiB: 유저 코드/데이터 링크 주소 (user/user.ld)
#define USER_SIZE       0x00400000u               // 4 MiB: PSE 페이지 1장 (User|RW)
#define USER_END        (USER_BASE + USER_SIZE)
#define USER_STACK_TOP  (USER_END - 16u)          // 유저 스택은 영역 맨 위에서 아래로 자란다
#define USER_STACK_RESERVE 0x00010000u            // ELF 세그먼트가 침범할 수 없는 스택 예약 크기 (64 KiB)

#endif
