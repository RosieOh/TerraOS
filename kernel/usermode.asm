; kernel/usermode.asm - 유저 모드(Ring 3) 진입
;
; void enter_usermode(uint32_t entry_point, uint32_t user_stack)
; iret 프레임(스택 위에서 아래로: EIP, CS, EFLAGS, ESP, SS)을 만들어 Ring 3 으로 넘어간다.
; 선택자는 RPL=3 이어야 한다: 유저 코드 0x18|3 = 0x1B, 유저 데이터 0x20|3 = 0x23.

BITS 32

global enter_usermode
enter_usermode:
    mov eax, [esp + 4]      ; entry_point
    mov ebx, [esp + 8]      ; user stack pointer

    cli
    mov cx, 0x23
    mov ds, cx
    mov es, cx
    mov fs, cx
    mov gs, cx

    push dword 0x23         ; SS
    push ebx                ; ESP
    push dword 0x202        ; EFLAGS: IF=1, IOPL=0
    push dword 0x1B         ; CS
    push eax                ; EIP
    xor eax, eax
    xor ebx, ebx
    xor ecx, ecx
    xor edx, edx
    xor esi, esi
    xor edi, edi
    xor ebp, ebp
    iretd
