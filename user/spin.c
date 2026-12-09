// user/spin.c - Ring 3 에서 오래 도는 프로그램. 도는 동안 타이머 IRQ 가 Ring 3 코드를 끊고(TSS.esp0 스택으로 전환)
// 스케줄러가 다른 태스크(쉘)로 넘어갔다가 돌아와도 계산이 이어지는지 확인한다.
static inline int sys(int n, int a, int b, int c) {
    int r;
    __asm__ volatile("int $0x80" : "=a"(r) : "a"(n), "b"(a), "c"(b), "d"(c) : "memory");
    return r;
}

void _start(void) {
    static const char dot[] = ".";
    volatile unsigned int acc = 0;
    for (int round = 0; round < 8; ++round) {
        for (unsigned int i = 0; i < 6000000u; ++i) acc += i ^ (acc >> 3);
        sys(1, 1, (int)dot, 1);
    }
    sys(3, acc == 0x12345678u ? 1 : 0, 0, 0);   // acc 를 사용해 루프가 지워지지 않게 함. 보통 종료 코드 0
}
