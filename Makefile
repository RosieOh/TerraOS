# Makefile - terraOS 32비트 hobby OS 최소 빌드/실행

TARGET       := terraOS
BUILD_DIR    := build
ISO_DIR      := $(BUILD_DIR)/iso
BIN_DIR      := $(BUILD_DIR)/bin
USER_DIR     := user
TOOLS_DIR    := tools

CC           := i686-elf-gcc
AS           := nasm
LD           := i686-elf-gcc

CFLAGS       := -std=gnu99 -ffreestanding -O2 -Wall -Wextra -m32
LDFLAGS      := -ffreestanding -O2 -nostdlib -m32 -Wl,-T,kernel/linker.ld

QEMU         := qemu-system-i386
# grub-mkrescue 이름은 배포판마다 다르다 (Homebrew: i686-elf-grub-mkrescue)
GRUB_MKRESCUE := $(firstword $(shell command -v grub-mkrescue i686-elf-grub-mkrescue grub2-mkrescue 2>/dev/null) grub-mkrescue)

BOOT_SRCS    := boot/boot.asm
KERNEL_SRCS  := kernel/kernel.c kernel/console.c kernel/hwinit.c kernel/interrupts.asm kernel/paging.c kernel/ramfs.c kernel/tasks.c kernel/syscall.c kernel/gdt.c kernel/usermode.asm kernel/switch.asm kernel/serial.c kernel/rtc.c kernel/selftest.c kernel/elf.c kernel/ramfs_hello.c kernel/memory.c kernel/keyboard.c kernel/log.c kernel/time.c kernel/env.c kernel/vfs.c kernel/signal.c kernel/pipe.c kernel/network.c kernel/graphics.c kernel/smp.c kernel/shell.c kernel/path.c kernel/devfs.c kernel/heap.c kernel/exec.c kernel/debug.c kernel/monitor.c kernel/design.c kernel/ui.c kernel/gfx.c kernel/gfont_data.c kernel/gfont_inter.c kernel/gui.c kernel/mouse.c

BOOT_OBJ     := $(BIN_DIR)/boot.o
KERNEL_OBJ   := $(BIN_DIR)/kernel.o $(BIN_DIR)/console.o $(BIN_DIR)/hwinit.o $(BIN_DIR)/interrupts.o $(BIN_DIR)/paging.o $(BIN_DIR)/ramfs.o $(BIN_DIR)/tasks.o $(BIN_DIR)/syscall.o $(BIN_DIR)/gdt.o $(BIN_DIR)/usermode.o $(BIN_DIR)/switch.o $(BIN_DIR)/serial.o $(BIN_DIR)/rtc.o $(BIN_DIR)/selftest.o $(BIN_DIR)/elf.o $(BIN_DIR)/ramfs_hello.o $(BIN_DIR)/memory.o $(BIN_DIR)/keyboard.o $(BIN_DIR)/log.o $(BIN_DIR)/time.o $(BIN_DIR)/env.o $(BIN_DIR)/vfs.o $(BIN_DIR)/signal.o $(BIN_DIR)/pipe.o $(BIN_DIR)/network.o $(BIN_DIR)/graphics.o $(BIN_DIR)/smp.o $(BIN_DIR)/shell.o $(BIN_DIR)/path.o $(BIN_DIR)/devfs.o $(BIN_DIR)/heap.o $(BIN_DIR)/exec.o $(BIN_DIR)/debug.o $(BIN_DIR)/monitor.o $(BIN_DIR)/design.o $(BIN_DIR)/ui.o $(BIN_DIR)/gfx.o $(BIN_DIR)/gfont_data.o $(BIN_DIR)/gfont_inter.o $(BIN_DIR)/gui.o $(BIN_DIR)/mouse.o
KERNEL_ELF   := $(BIN_DIR)/kernel.elf

GRUB_CFG_DIR := $(ISO_DIR)/boot/grub
GRUB_CFG     := $(GRUB_CFG_DIR)/grub.cfg
ISO_IMAGE    := $(BUILD_DIR)/$(TARGET).iso

USER_HELLO_ELF := $(USER_DIR)/hello.elf
USER_HELLO_C := kernel/ramfs_hello.c

.PHONY: all run run-iso run-text iso iso-selftest selftest clean distclean toolchain-info user-programs

# 기본은 GRUB 없이도 바로 QEMU에 커널을 올려서 테스트할 수 있도록
all: user-programs $(KERNEL_ELF)

# 유저 프로그램 빌드
user-programs:
	$(MAKE) -C $(USER_DIR)

# 유저 프로그램(hello/badmem/badpriv)을 ELF -> C 배열 하나로 변환 (user-programs 가 먼저 ELF 를 만든다)
# (user-programs 는 phony 라 항상 먼저 돌아 ELF 가 최신이 된다. 소스가 바뀌지 않았으면 user/Makefile 이 아무것도 하지 않는다.)
$(USER_HELLO_C): user-programs
	python3 $(TOOLS_DIR)/elf_to_c.py $(USER_HELLO_ELF) hello_elf $(USER_DIR)/badmem.elf badmem_elf $(USER_DIR)/badpriv.elf badpriv_elf $(USER_DIR)/spin.elf spin_elf > $@

toolchain-info:
	@echo "Using compiler: $(CC)"
	@$(CC) --version || echo "WARNING: cross-compiler $(CC) 가 설치되지 않았을 수 있습니다."

$(BIN_DIR):
	mkdir -p $(BIN_DIR)

$(ISO_DIR):
	mkdir -p $(ISO_DIR)/boot/grub

$(BOOT_OBJ): $(BOOT_SRCS) | $(BIN_DIR)
	$(AS) -f elf32 $< -o $@

$(BIN_DIR)/kernel.o: kernel/kernel.c kernel/io.h kernel/theme.h kernel/ui.h | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/console.o: kernel/console.c kernel/io.h | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/hwinit.o: kernel/hwinit.c kernel/io.h | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/interrupts.o: kernel/interrupts.asm | $(BIN_DIR)
	$(AS) -f elf32 $< -o $@

$(BIN_DIR)/paging.o: kernel/paging.c kernel/usermem.h | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/ramfs.o: kernel/ramfs.c | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/tasks.o: kernel/tasks.c kernel/tasks.h kernel/theme.h | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/syscall.o: kernel/syscall.c kernel/usermem.h | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/gdt.o: kernel/gdt.c kernel/tasks.h | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/usermode.o: kernel/usermode.asm | $(BIN_DIR)
	$(AS) -f elf32 $< -o $@

$(BIN_DIR)/switch.o: kernel/switch.asm | $(BIN_DIR)
	$(AS) -f elf32 $< -o $@

$(BIN_DIR)/serial.o: kernel/serial.c kernel/io.h | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/rtc.o: kernel/rtc.c kernel/rtc.h kernel/io.h | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/selftest.o: kernel/selftest.c kernel/rtc.h kernel/tasks.h | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/elf.o: kernel/elf.c kernel/usermem.h kernel/tasks.h | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/ramfs_hello.o: kernel/ramfs_hello.c | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/memory.o: kernel/memory.c | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/keyboard.o: kernel/keyboard.c | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/log.o: kernel/log.c kernel/theme.h | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/time.o: kernel/time.c | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/env.o: kernel/env.c | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/vfs.o: kernel/vfs.c | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/signal.o: kernel/signal.c | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/pipe.o: kernel/pipe.c | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/network.o: kernel/network.c | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/graphics.o: kernel/graphics.c | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/smp.o: kernel/smp.c | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/shell.o: kernel/shell.c | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/path.o: kernel/path.c | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/devfs.o: kernel/devfs.c | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/heap.o: kernel/heap.c | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/exec.o: kernel/exec.c | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/debug.o: kernel/debug.c kernel/theme.h | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/monitor.o: kernel/monitor.c kernel/theme.h | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/design.o: kernel/design.c kernel/theme.h | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/ui.o: kernel/ui.c kernel/ui.h kernel/theme.h kernel/io.h kernel/rtc.h | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/gfx.o: kernel/gfx.c kernel/gfx.h kernel/gfont.h | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/gfont_data.o: kernel/gfont_data.c kernel/gfont.h | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/gfont_inter.o: kernel/gfont_inter.c kernel/gfont.h | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/gui.o: kernel/gui.c kernel/gui.h kernel/gfx.h kernel/gfont.h kernel/gtheme.h kernel/io.h kernel/rtc.h kernel/mouse.h | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(BIN_DIR)/mouse.o: kernel/mouse.c kernel/mouse.h kernel/io.h | $(BIN_DIR)
	$(CC) $(CFLAGS) -c $< -o $@

$(KERNEL_ELF): $(BOOT_OBJ) $(KERNEL_OBJ) | user-programs
	$(LD) $(LDFLAGS) $(BOOT_OBJ) $(KERNEL_OBJ) -o $@

$(GRUB_CFG): | $(ISO_DIR)
	@echo "set timeout=0"                       >  $(GRUB_CFG)
	@echo "insmod all_video"                   >> $(GRUB_CFG)
	@echo "set default=0"                      >> $(GRUB_CFG)
	@echo ""                                   >> $(GRUB_CFG)
	@echo "menuentry \"terraOS\" {"           >> $(GRUB_CFG)
	@echo "    multiboot /boot/kernel.elf"    >> $(GRUB_CFG)
	@echo "    boot"                          >> $(GRUB_CFG)
	@echo "}"                                 >> $(GRUB_CFG)

$(ISO_IMAGE): $(KERNEL_ELF) $(GRUB_CFG)
	cp $(KERNEL_ELF) $(ISO_DIR)/boot/kernel.elf
	$(GRUB_MKRESCUE) -o $(ISO_IMAGE) $(ISO_DIR)

iso: $(ISO_IMAGE)

# 자가 점검용 ISO: 같은 커널에 커맨드라인 "selftest" 만 더한다 (멀티태스킹/유저 모드 검증 후 시리얼에 마커 출력)
SELFTEST_ISO_DIR := $(BUILD_DIR)/iso-selftest
SELFTEST_ISO     := $(BUILD_DIR)/$(TARGET)-selftest.iso

$(SELFTEST_ISO): $(KERNEL_ELF)
	mkdir -p $(SELFTEST_ISO_DIR)/boot/grub
	cp $(KERNEL_ELF) $(SELFTEST_ISO_DIR)/boot/kernel.elf
	printf 'set timeout=0\ninsmod all_video\nset default=0\nmenuentry "terraOS selftest" {\n    multiboot /boot/kernel.elf selftest\n    boot\n}\n' > $(SELFTEST_ISO_DIR)/boot/grub/grub.cfg
	$(GRUB_MKRESCUE) -o $(SELFTEST_ISO) $(SELFTEST_ISO_DIR)

iso-selftest: $(SELFTEST_ISO)

# 헤드리스 QEMU 로 부팅해 시리얼 로그의 마커(COOP/PREEMPT/USERMODE/USERFAULT OK)를 검사한다
selftest: $(SELFTEST_ISO)
	$(TOOLS_DIR)/selftest.sh $(SELFTEST_ISO) $(BUILD_DIR)/selftest-serial.log 60

# 기본 실행: GRUB ISO 로 부팅한다. GRUB 이 1024x768x32 선형 프레임버퍼를 설정해 주므로
# 그래픽 UI(FRIDAY 테마)가 켜진다. (QEMU 의 -kernel 직접 로더는 비디오 모드를 설정하지 못한다.)
run: $(ISO_IMAGE)
	$(QEMU) -display cocoa -vga std -m 128 -cdrom $(ISO_IMAGE)

# run-iso 는 run 의 별칭 (이전 이름 유지)
run-iso: run

# GRUB 없이 QEMU 가 multiboot 커널을 직접 로드: 프레임버퍼가 없으므로 텍스트 모드 TUI 폴백이 동작한다.
run-text: $(KERNEL_ELF)
	$(QEMU) -display cocoa -kernel $(KERNEL_ELF)

clean:
	rm -rf $(BIN_DIR)

distclean: clean
	rm -rf $(BUILD_DIR)


