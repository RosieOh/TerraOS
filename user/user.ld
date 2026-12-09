/* user/user.ld - 유저 프로그램 링크 스크립트: kernel/usermem.h 의 USER_BASE(16MiB)에서 시작 */
ENTRY(_start)
SECTIONS
{
    . = 0x01000000;
    .text   : { *(.text*) }
    .rodata : { *(.rodata*) }
    .data   : { *(.data*) }
    .bss    : { *(.bss*) *(COMMON) }
    /DISCARD/ : { *(.comment) *(.note*) *(.eh_frame*) }
}
