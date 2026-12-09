// user/badmem.c - Ring 3 에서 커널 메모리(1MiB, 커널 이미지)를 읽으려는 프로그램.
// 커널은 #PF 를 받아 이 태스크만 죽여야 한다. 아래 SYS_EXIT 에 도달하면 보호가 뚫린 것이다.
void _start(void) {
    volatile unsigned int* kernel_mem = (volatile unsigned int*)0x00100000;
    unsigned int v = *kernel_mem;
    (void)v;
    __asm__ volatile("int $0x80" :: "a"(3), "b"(99));
    for (;;) {}
}
