# user/Makefile - 유저 모드 프로그램 빌드

CC := i686-elf-gcc
AS := nasm
LD := i686-elf-gcc

CFLAGS := -std=gnu99 -ffreestanding -O2 -Wall -Wextra -m32 -nostdlib -fno-builtin
LDFLAGS := -ffreestanding -nostdlib -m32 -Wl,--build-id=none

# 링커 스크립트: USER_BASE(0x01000000, kernel/usermem.h)에서 시작. 페이지 정렬을 4KiB 로 줄여 ELF 헤더가 영역 밖에 실리지 않게 한다.
LINKER_SCRIPT := -Wl,-T,user.ld -Wl,-z,max-page-size=0x1000

PROGS := hello badmem badpriv spin
BINS  := $(PROGS:%=%.elf)

.PHONY: all clean

all: $(BINS)

%.o: %.c
	$(CC) $(CFLAGS) -c $< -o $@

%.elf: %.o user.ld
	$(LD) $(LDFLAGS) $(LINKER_SCRIPT) $< -o $@

clean:
	rm -f *.o *.elf
