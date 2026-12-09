// user/badpriv.c - Ring 3 에서 특권 명령(cli)을 실행하는 프로그램. #GP 로 태스크만 죽어야 한다.
void _start(void) {
    __asm__ volatile("cli");
    __asm__ volatile("int $0x80" :: "a"(3), "b"(99));
    for (;;) {}
}
