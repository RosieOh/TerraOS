// kernel/paging.c - 가장 기본적인 페이지 단위 메모리 관리 (identity map)
// 0~4MiB 는 4KiB 페이지, 4~48MiB(그래픽 백버퍼 예약 영역 포함)와 선형 프레임버퍼(LFB)는
// PSE 4MiB 페이지로 identity 매핑한다.

#include <stdint.h>
#include "usermem.h"

extern uint32_t gfx_fb_phys(void);
extern uint32_t gfx_fb_size(void);

#define PDE_4M_IDENTITY_LIMIT 0x03000000u   // 48 MiB 까지 identity (유저 ELF 16MiB~, 그래픽 버퍼 32MiB~)

#define PAGE_SIZE     4096
#define NUM_ENTRIES   1024

// 페이지 디렉터리와 첫 번째 페이지 테이블
// 4KiB 정렬이 필요하므로 aligned 속성을 붙인다.
static uint32_t __attribute__((aligned(4096))) page_directory[NUM_ENTRIES];
static uint32_t __attribute__((aligned(4096))) first_page_table[NUM_ENTRIES];

static inline void load_page_directory(uint32_t* pd) {
    __asm__ volatile("mov %0, %%cr3" :: "r"(pd));
}

static inline void enable_paging(void) {
    uint32_t cr0;
    __asm__ volatile("mov %%cr0, %0" : "=r"(cr0));
    cr0 |= 0x80000000u; // PG 비트
    __asm__ volatile("mov %0, %%cr0" :: "r"(cr0));
}

void paging_init(void) {
    // 페이지 디렉터리/테이블 초기화 (모두 0으로)
    for (int i = 0; i < NUM_ENTRIES; ++i) {
        page_directory[i] = 0;
        first_page_table[i] = 0;
    }

    // 0 ~ 4MiB 영역을 identity mapping
    for (int i = 0; i < NUM_ENTRIES; ++i) {
        uint32_t addr = (uint32_t)i * PAGE_SIZE;
        // Present(1) | RW(2) | Supervisor(0)
        first_page_table[i] = addr | 0x3;
    }

    // 페이지 디렉터리의 첫 엔트리에 첫 페이지 테이블을 연결
    page_directory[0] = (uint32_t)first_page_table | 0x3;

    // 4MiB 페이지(PSE) 사용: CR4.PSE 켜기
    uint32_t cr4;
    __asm__ volatile("mov %%cr4, %0" : "=r"(cr4));
    cr4 |= 0x10;
    __asm__ volatile("mov %0, %%cr4" :: "r"(cr4));

    // 4~32 MiB: 커널 힙/프레임 할당자 영역 밖의 예약 영역(그래픽 버퍼 등). Present|RW|PS
    for (uint32_t a = 0x400000; a < PDE_4M_IDENTITY_LIMIT; a += 0x400000) {
        page_directory[a >> 22] = a | 0x83;
    }

    // 유저 영역 [USER_BASE, USER_END): User 비트를 켠 4MiB 페이지. 위 identity 매핑을 같은 주소에서 덮어쓴다.
    // 커널 이미지(1MiB~), 힙, VGA(0xB8000), 그래픽 버퍼 등 나머지는 Supervisor 전용이라 Ring 3 접근은 #PF 가 된다.
    for (uint32_t a = USER_BASE; a < USER_END; a += 0x400000) {
        page_directory[a >> 22] = a | 0x87;   // P|RW|User|PS
    }

    // 선형 프레임버퍼: 보통 0xFD000000 / 0xE0000000 부근. 캐시 비활성(PCD|PWT) 로 매핑
    uint32_t fb = gfx_fb_phys(), fb_size = gfx_fb_size();
    if (fb_size) {
        for (uint32_t a = fb & ~0x3FFFFFu; a < fb + fb_size; a += 0x400000) {
            page_directory[a >> 22] = a | 0x9B;   // P|RW|PWT|PCD|PS
        }
    }

    load_page_directory(page_directory);
    enable_paging();
}


