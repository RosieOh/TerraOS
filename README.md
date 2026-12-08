# terraOS

32비트 하비 운영체제 프로젝트입니다. 교육 및 학습 목적으로 개발되었으며, Multiboot 호환 커널을 포함합니다.

## 📋 목차

- [주요 기능](#주요-기능)
- [그래픽 UI (FRIDAY 테마)](#그래픽-ui-friday-테마)
- [UI (FRIDAY 스타일 HUD, 텍스트 모드 폴백)](#ui-friday-스타일-hud)
- [알려진 제한](#알려진-제한)
- [요구사항](#요구사항)
- [빌드 방법](#빌드-방법)
- [실행 방법](#실행-방법)
- [프로젝트 구조](#프로젝트-구조)
- [개발 환경 설정](#개발-환경-설정)
- [사용 가능한 명령어](#사용-가능한-명령어)
- [기술 스택](#기술-스택)

## 🚀 주요 기능

> 아래 표기는 소스 코드를 직접 읽고 확인한 구현 수준입니다. 빌드/부팅 검증은 로컬 크로스 툴체인 유무에 따라 다르며, **골격/미구현**은 자료구조나 API 이름만 있고 실제 동작은 하지 않는 항목입니다.

### 구현됨 (소스 기준)
- **Multiboot 호환 부트로더**: `boot/boot.asm`, GRUB 또는 `qemu -kernel`로 부팅
- **VGA 텍스트 모드 콘솔**: 80x25 텍스트 출력
- **키보드 입력**: PS/2 키보드 인터럽트 처리 (스캔코드 → ASCII)
- **인터럽트 처리**: IDT, PIC 리맵, PIT 타이머(100Hz)
- **메모리 관리**: 단순 힙 할당자(`heap.c`), 프레임 할당자(`memory.c`), 4MiB identity 페이징(아래 [알려진 제한](#알려진-제한) 참고)
- **멀티태스킹**: 협력형 데모, 타이머 기반 선점형 스케줄러(최대 8 태스크, 4KiB 스택)
- **시스템 콜**: `int 0x80` 인터페이스 (write/read/exit/fork/open/close/exec/pipe/dup2 등)
- **ELF 로더**: 프로그램 헤더를 `p_vaddr`에 단순 복사하는 수준 (페이지 매핑 없음)
- **RAMFS / DevFS**: 메모리 기반 파일 시스템과 `/dev` 유사 디바이스 등록(null, zero, console)
- **쉘 명령어**: `kmain` 내부의 명령어 루프, 파이프/리다이렉션 파싱(`shell.c`), 환경 변수, 경로 관리
- **로깅 / 디버깅**: 커널 로그, 스택 트레이스, 메모리/레지스터 덤프, `top`/`vmstat` 출력

### 부분 구현 / 검증되지 않음
- **유저 모드(Ring 3)**: `usermode.asm`과 유저 세그먼트는 있으나 TSS가 로드되지 않고 페이지 테이블에 User 비트가 없어, 실제 Ring 3 실행이 동작하는지 확인되지 않았습니다.
- **파이프**: 커널 내부 버퍼와 syscall은 있으나 프로세스 단위 FD 테이블이 없는 전역 테이블입니다.

### 골격/미구현
- **VFS**: 마운트 테이블과 RAMFS 읽기만 있는 골격이며, 커널의 다른 코드에서 호출되지 않습니다.
- **시그널**: `signal.c`에 전송/핸들러 코드는 있으나 스케줄러나 `kill` 명령과 연결되어 있지 않습니다.
- **네트워크**: `network.c`는 소켓 구조체/상수와 소켓 테이블 생성·bind·listen 정도의 골격입니다. NIC 드라이버, 패킷 송수신, TCP/IP 스택은 없습니다.
- **SMP**: `smp.c`는 약 40줄의 단일 코어 스텁입니다 (`cpu_count = 1`, APIC 초기화 없음, AP 부팅 없음).
- **그래픽(레거시)**: `graphics.c`는 플레이스홀더입니다. 실제 그래픽 모드는 `gfx.c` / `gui.c`가 담당합니다 ([그래픽 UI](#그래픽-ui-friday-테마) 참고).

## 🖥️ 그래픽 UI (FRIDAY 테마)

텍스트 모드 HUD가 "BIOS 같다"는 피드백에 따라, GRUB 멀티부트로 **1024x768x32 선형 프레임버퍼**를 받아 부드러운 데스크톱 느낌의 UI를 그립니다. 프레임버퍼가 없으면 아래의 [텍스트 모드 HUD](#ui-friday-스타일-hud)가 그대로 동작합니다.

| 부팅 애니메이션 (진행 37%) | 부팅 애니메이션 (진행 73%) |
|---|---|
| ![boot 1](docs/screenshots/gfx-boot-1.png) | ![boot 2](docs/screenshots/gfx-boot-2.png) |

| 대시보드 (`status` / `hud`) | 셸 (반투명 터미널 창) |
|---|---|
| ![dashboard](docs/screenshots/gfx-dashboard.png) | ![shell](docs/screenshots/gfx-shell.png) |

- **프레임버퍼**: `boot/boot.asm` 의 멀티부트 헤더가 1024x768x32 를 요청하고, `kernel/gfx.c` 가 멀티부트 정보 구조체(addr/pitch/width/height/bpp)를 읽습니다. LFB(보통 `0xFD000000`)는 `paging.c` 에서 PSE 4MiB 페이지로 매핑합니다.
- **메모리 배치**: 백버퍼와 배경 레이어(각 3 MiB)는 물리 32 MiB(`GFX_RESERVED_BASE`)부터 예약합니다. 프레임 할당자(0~4MiB), 힙(커널 끝~+1MiB), 유저 ELF 로드 영역(16MiB~)과 겹치지 않습니다.
- **렌더러(`gfx.c`)**: 더블 버퍼링 + `rep movsl` 프레젠트, 픽셀/사각형/선(Wu 안티앨리어싱), 알파 블렌딩, 둥근 사각형(안티앨리어싱), 수직/수평 그라데이션, 박스 블러를 가로·세로 프로파일의 곱으로 근사한 그림자/글로우, 안티앨리어싱 호(링). 부동소수점 없이 정수/고정소수점만 사용합니다.
- **폰트**: JetBrains Mono 를 16px / 24px 의 8비트 알파 비트맵으로 변환해 `kernel/gfont_data.c` 에 넣었습니다 (`tools/gen_font.py`, Pillow는 생성 시에만 필요). 라이선스는 SIL OFL 1.1 이며 [THIRD_PARTY.md](THIRD_PARTY.md) 와 `third_party/JetBrainsMono-OFL.txt` 에 있습니다.
- **FRIDAY 테마**: 어두운 배경 + 비네트 + 천천히 움직이는 빛과 스캔 라인, 시안(`#00E5FF`) 포인트와 글로우, 둥근 반투명 유리 패널과 부드러운 그림자. 색/치수는 `kernel/gtheme.h` 에 모여 있습니다.
- **부팅 화면**: 글로우 링 진행바, `TERRA OS` 로고, 서브시스템 줄 페이드인, RTC 기반 인사말. PIT 로 타이밍을 맞추며 약 3초이고 아무 키로 건너뜁니다.
- **대시보드**: 상단 바(시계/업타임), SYSTEM, MEMORY(부드럽게 움직이는 바), TASKS 패널, 하단 힌트 바. 데이터는 기존 `memory_get_info` / `heap_get_info` / `task_get_info` 를 씁니다.
- **셸**: 콘솔 출력(`console.c`)을 RAM 섀도 버퍼(80x25 셀)로 돌리고 `gui.c` 가 이 셀을 안티앨리어싱 폰트로 터미널 창에 그립니다. 키보드 입력과 셸 코드는 그대로입니다. CP437 박스 문자는 직접 그립니다.
- **측정(QEMU TCG, Apple Silicon, 소프트웨어 렌더링)**: 전체 화면 합성 + 프레젠트가 프레임당 약 40ms (**25~26 fps**) 입니다. 매 프레임 배경 복사(3 MiB), 그림자/글로우, 유리 패널, 텍스트를 전부 다시 그리며 더티 렉트 최적화는 아직 없습니다. fps 는 `-debugcon` 으로도 출력됩니다.

### 실행 (그래픽 모드)
QEMU 의 `-kernel` 직접 로더는 비디오 모드를 설정하지 못하므로, `make run` 은 GRUB ISO 로 부팅합니다.
```bash
brew install i686-elf-grub xorriso      # macOS: i686-elf-grub-mkrescue 를 Makefile 이 자동 탐색
make run                                # make iso + QEMU (-vga std, 1024x768x32)
make run-text                           # GRUB 없이 -kernel: 텍스트 모드 HUD 폴백
python3 tools/qemu_shots.py build/terraOS.iso docs/screenshots   # 헤드리스 스크린샷 (Pillow 필요)
```

### 그래픽 UI 의 알려진 한계
- 소프트웨어 렌더링이라 QEMU(TCG)에서 약 25 fps 입니다. 더티 렉트/패널 캐시가 없습니다.
- 프레임버퍼는 UC(PCD|PWT)로 매핑합니다. 실제 하드웨어에서는 PAT 의 Write-Combining 이 더 빠르지만 아직 사용하지 않습니다. 실제 하드웨어에서는 검증하지 못했습니다.
- 32bpp `0x00RRGGBB` 선형 프레임버퍼만 지원하며, 그 외(또는 RAM 이 부족한 경우)는 텍스트 모드로 폴백합니다. 해상도는 GRUB 이 정해 주는 값을 따릅니다(레이아웃은 1024x768 기준).
- 셸 명령은 동기적으로 실행되므로 `demo-*` 같은 긴 명령 중에는 화면이 갱신되지 않습니다. 마우스/창 이동은 없습니다 (1~2단계 범위).
- 한글 등 비 ASCII 글자는 폰트에 없습니다 (0x20~0x7E 만 포함).

## 🎨 UI (FRIDAY 스타일 HUD)

프레임버퍼가 없을 때 쓰이는 폴백입니다. 영화 속 AI 비서 FRIDAY 같은 홀로그램 HUD 느낌을 VGA 텍스트 모드(80x25)만으로 구현했습니다. 시안(cyan) 계열 팔레트와 CP437 박스 문자를 사용합니다.

| 부팅 시퀀스 | 셸 |
|---|---|
| ![boot](docs/screenshots/01-boot-progress.png) | ![shell](docs/screenshots/03-shell.png) |

| `help` 패널 | `status` / `hud` 대시보드 |
|---|---|
| ![help](docs/screenshots/04-help.png) | ![status](docs/screenshots/05-status.png) |

- **헤더/상태바**: 상단에 `T E R R A  O S` · 태그라인 · 업타임, 하단에 태스크 수 · 남은 프레임 메모리 · 키 힌트 (1초마다 갱신)
- **부팅 시퀀스**: 서브시스템 초기화 직후마다 `[ OK ]` 줄과 블록 문자(`0xDB`/`0xB0`) 진행 바를 표시하고, RTC 시각에 맞춰 인사말을 출력합니다. PIT로 속도를 맞추며 약 2초 안에 끝나고, 아무 키나 누르면 건너뜁니다.
- **셸**: `terra:/ ►` 프롬프트, 프레임 안쪽 창에서 스크롤, `help`는 프레임 패널, `status`(별칭 `hud`)는 SYSTEM/MEMORY/TASKS 패널을 0.25초마다 갱신하는 라이브 대시보드입니다 (아무 키나 누르면 복귀).
- **코드 구조**: 색/글리프는 `kernel/theme.h` 한 곳에 상수로 모았고(팔레트를 바꾸려면 이 파일만 수정), `kernel/ui.c`/`ui.h`에 `ui_put_str_at`, `ui_draw_hline`, `ui_draw_box`, `ui_draw_panel`, `ui_draw_progress` 같은 재사용 헬퍼가 있습니다. 콘솔(`console.c`)은 창(window) 영역 안에서 스크롤합니다.

스크린샷은 QEMU 모니터의 `screendump`로 캡처했습니다 (`qemu-system-i386 -kernel build/bin/kernel.elf -display none -monitor ...`).

## ⚠️ 알려진 제한

소스에 하드코딩된 한계입니다. 구조적 제약이므로 사용·확장 시 주의하세요.

- **페이징은 identity map 뿐입니다** (`kernel/paging.c`): 0~4MiB 는 4KiB 페이지, 4~48MiB 와 선형 프레임버퍼는 PSE 4MiB 페이지로 매핑하며, 모두 Supervisor 전용(User 비트 없음)입니다. 그 밖의 주소에 접근하면 페이지 폴트가 발생합니다. 프로세스별 주소 공간도 없습니다.
- **시그널은 `MAX_PROCESSES` = 8 인 정적 배열입니다** (`kernel/signal.c`): `process_signals[8]` 고정 크기이며 PID 8 이상은 `-1`을 반환합니다. 태스크 수 상한(`MAX_TASKS` = 8)과도 맞물려 있습니다.
- **`demo-coop` / `demo-preempt` 데모는 동작하지 않습니다**: `demo-coop`은 TaskA 종료 후 루프가 멈추고, `demo-preempt`의 컨텍스트 스위치는 예외를 일으킵니다. 이전에는 IRQ 핸들러가 잘못된 인자를 받아 타이머 틱 자체가 처리되지 않아 가려져 있던 문제입니다 (HUD 작업에서 IRQ 인자 전달을 고치며 드러남).
- 태스크 스택은 4KiB(`STACK_SIZE`)로 고정이고, 파일 디스크립터는 전역 테이블 16개(`MAX_FDS`)입니다.
- 시스템 콜의 유저 포인터 검증(`user_range_ok`)은 [1MiB, 2GiB) 범위와 wrap-around만 확인하는 최소 방어선이며, 커널 메모리를 완전히 보호하지는 않습니다.

## 📦 요구사항

### 필수 도구
- **크로스 컴파일러**: `i686-elf-gcc` (GCC 크로스 컴파일러)
- **어셈블러**: `nasm`
- **에뮬레이터**: `qemu-system-i386`
- **Python 3**: 빌드 스크립트용

### 선택적 도구
- **GRUB + xorriso**: ISO 이미지 생성용 (`grub-mkrescue`; Homebrew 는 `i686-elf-grub-mkrescue`). 그래픽 UI 를 보려면 필요합니다.
- **Pillow**: `tools/gen_font.py` / `tools/qemu_shots.py` 를 쓸 때만 (생성물은 커밋되어 있어 일반 빌드에는 불필요)

### macOS 설치 예시
```bash
# Homebrew를 사용한 설치
brew install i686-elf-gcc
brew install nasm
brew install qemu
brew install i686-elf-grub xorriso   # ISO 생성(그래픽 모드 실행에 필요)
```

### Linux 설치 예시
```bash
# Ubuntu/Debian (i686-elf-gcc 패키지는 배포판에 없을 수 있어 소스 빌드가 필요할 수 있음)
# CI는 대안으로 gcc-multilib 의 호스트 gcc -m32 를 사용합니다 (.github/workflows/build.yml)
sudo apt-get install nasm qemu-system-x86 grub-pc-bin gcc-multilib

# Arch Linux
sudo pacman -S gcc-multilib nasm qemu-arch-extra grub
```

## 🔨 빌드 방법

### 전체 빌드
```bash
make all
```

이 명령은 다음을 수행합니다:
1. 유저 프로그램 빌드 (`user/` 디렉토리)
2. 커널 소스 컴파일
3. ELF 파일을 C 배열로 변환
4. 최종 커널 ELF 생성

### 개별 빌드 타겟
```bash
# 유저 프로그램만 빌드
make user-programs

# ISO 이미지 생성
make iso

# 빌드 정리
make clean          # 오브젝트 파일 삭제
make distclean      # 전체 빌드 디렉토리 삭제

# 툴체인 정보 확인
make toolchain-info
```

## ▶️ 실행 방법

### GRUB ISO 로 실행 (권장, 그래픽 UI)
```bash
make run
```

GRUB 이 1024x768x32 프레임버퍼를 설정해 주므로 그래픽 UI 가 켜집니다. (`make run-iso` 는 같은 동작의 별칭)

### QEMU 직접 로드 (텍스트 모드 폴백)
```bash
make run-text
```

GRUB 없이 커널을 직접 로드합니다. QEMU 는 비디오 모드를 설정하지 않으므로 텍스트 모드 HUD 가 동작합니다 (`multiboot knows VBE. we don't` 경고는 정상입니다).

### 수동 실행
```bash
# 커널 ELF 직접 실행
qemu-system-i386 -display cocoa -kernel build/bin/kernel.elf

# ISO 이미지 실행
qemu-system-i386 -display cocoa -vga std -m 128 -cdrom build/terraOS.iso
```

## 📁 프로젝트 구조

```
terraOS/
├── boot/              # 부트로더
│   └── boot.asm       # Multiboot 호환 부트로더
├── kernel/            # 커널 소스 코드
│   ├── kernel.c       # 메인 커널 코드 (kmain, 쉘 루프, 메모리 초기화)
│   ├── console.c      # VGA 콘솔 / 숫자 출력 헬퍼
│   ├── hwinit.c       # IDT / PIC / PIT 초기화
│   ├── io.h           # 포트 I/O (inb/outb)
│   ├── interrupts.asm # 인터럽트 핸들러
│   ├── paging.c       # 페이징 관리
│   ├── tasks.c        # 태스크 스케줄링
│   ├── syscall.c      # 시스템 콜 처리
│   ├── gdt.c          # GDT 설정
│   ├── usermode.asm   # 유저 모드 전환
│   ├── elf.c          # ELF 로더
│   ├── ramfs.c        # RAM 파일 시스템
│   ├── memory.c       # 메모리 관리
│   ├── keyboard.c     # 키보드 드라이버
│   ├── log.c          # 로깅 시스템
│   ├── time.c         # 시간 관리
│   ├── env.c          # 환경 변수
│   ├── vfs.c          # 가상 파일 시스템
│   ├── signal.c       # 시그널 처리
│   ├── pipe.c         # 파이프
│   ├── network.c      # 네트워크 스택
│   ├── graphics.c     # (레거시 플레이스홀더)
│   ├── gfx.c / gfx.h  # 프레임버퍼 렌더러 (더블 버퍼, 알파, 둥근 사각형, 그림자, 호)
│   ├── gfont.h / gfont_data.c # 안티앨리어싱 폰트 (JetBrains Mono, 생성 파일)
│   ├── gui.c / gui.h  # 그래픽 UI (부팅 애니메이션, 대시보드, 터미널 창)
│   ├── gtheme.h       # 그래픽 테마 상수
│   ├── smp.c          # SMP 지원
│   ├── shell.c        # 쉘 인터프리터
│   ├── path.c         # 경로 관리
│   ├── devfs.c        # 디바이스 파일 시스템
│   ├── heap.c         # 힙 할당자
│   ├── exec.c         # 실행 관리
│   ├── debug.c        # 디버깅 도구
│   ├── monitor.c      # 시스템 모니터링
│   ├── design.c       # UI 디자인 시스템
│   └── linker.ld      # 링커 스크립트
├── user/              # 유저 모드 프로그램
│   ├── hello.c        # 예제 프로그램
│   └── Makefile       # 유저 프로그램 빌드
├── tools/             # 빌드 도구
│   └── elf_to_c.py    # ELF를 C 배열로 변환
├── build/             # 빌드 출력 (자동 생성)
│   ├── bin/           # 오브젝트 파일 및 커널 ELF
│   └── iso/           # ISO 이미지 파일
├── .github/workflows/ # CI (best-effort 빌드)
├── LICENSE            # MIT
├── Makefile           # 메인 빌드 파일
├── README.md          # 이 파일
└── .gitignore         # Git 무시 파일
```

## 🛠️ 개발 환경 설정

### 크로스 컴파일러 설정

크로스 컴파일러가 설치되어 있지 않은 경우, 다음 명령으로 확인:

```bash
i686-elf-gcc --version
```

설치되어 있지 않다면, 소스에서 빌드하거나 패키지 매니저를 사용하여 설치하세요.

### 디버깅

GDB를 사용한 디버깅:

```bash
# QEMU를 디버그 모드로 실행
qemu-system-i386 -display cocoa -kernel build/bin/kernel.elf -s -S

# 다른 터미널에서 GDB 연결
gdb build/bin/kernel.elf
(gdb) target remote localhost:1234
```

## 💻 사용 가능한 명령어

terraOS 쉘에서 사용할 수 있는 명령어:

### 기본 명령어
- `help` - 사용 가능한 명령어 목록 표시
- `clear` - 화면 지우기
- `echo <text>` - 텍스트 출력
- `ls` - RAMFS 파일 목록
- `cat <file>` - 파일 내용 출력
- `run <file>` - ELF 파일 실행

### 시스템 정보
- `meminfo` - 메모리 정보 표시
- `memmap` - 메모리 맵 정보
- `time` - 시스템 업타임
- `cpuinfo` - CPU 정보
- `ps` - 실행 중인 프로세스 목록
- `top` - 프로세스 모니터
- `vmstat` - 시스템 통계

### 파일 시스템
- `mkdir <dir>` - 디렉토리 생성
- `rm <file>` - 파일 삭제
- `cd <dir>` - 디렉토리 변경
- `pwd` - 현재 작업 디렉토리 출력
- `dev` - 디바이스 목록

### 환경 변수
- `export VAR=value` - 환경 변수 설정
- `env` - 모든 환경 변수 표시

### 멀티태스킹 데모
- `demo-coop` - 협력형 멀티태스킹 데모
- `demo-preempt` - 선점형 멀티태스킹 데모
- `demo-usermode` - 유저 모드 (Ring 3) 데모

### 시스템 관리
- `nice <pid> <value>` - 프로세스 우선순위 설정
- `kill <pid>` - 프로세스에 시그널 전송
- `jobs` - 백그라운드 작업 목록
- `fg <job>` - 작업을 포그라운드로
- `bg <job>` - 작업을 백그라운드로

### 디버깅
- `heapinfo` - 힙 할당 정보
- `stacktrace` - 스택 트레이스
- `memdump <addr> <size>` - 메모리 덤프
- `regs` - 레지스터 덤프
- `log` - 커널 로그 표시
- `syscall-test` - 시스템 콜 테스트

## 🔧 기술 스택

- **언어**: C (GNU99), x86 Assembly (NASM)
- **아키텍처**: x86 (32비트)
- **부트로더**: Multiboot 1
- **빌드 시스템**: Make
- **에뮬레이터**: QEMU
- **크로스 컴파일러**: i686-elf-gcc

## 📝 참고사항

- 이 프로젝트는 교육 목적으로 개발되었습니다.
- 실제 운영 환경에서 사용하기에는 부족한 부분이 많습니다.
- 버그 리포트와 기여를 환영합니다.

## 📄 라이선스

MIT 라이선스입니다. 자세한 내용은 [LICENSE](LICENSE)를 참고하세요.

## 🤝 기여

이슈 리포트와 풀 리퀘스트를 환영합니다. 프로젝트를 포크하여 개선사항을 제안해주세요.

---

**terraOS** - 32비트 하비 운영체제 프로젝트

