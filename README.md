# terraOS

32비트 하비 운영체제 프로젝트입니다. 교육 및 학습 목적으로 개발되었으며, Multiboot 호환 커널을 포함합니다.

## 📋 목차

- [주요 기능](#주요-기능)
- [그래픽 UI (FRIDAY 디자인 언어)](#그래픽-ui-friday-디자인-언어)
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
- **마우스 입력**: PS/2 마우스 드라이버(`mouse.c`, i8042 보조 포트, IRQ12 + 슬레이브 PIC 캐스케이드, 3/4바이트 패킷, 휠 감지, 잘못된 패킷 재동기). 그래픽 모드에서 커서/클릭/창 관리에 쓰입니다 ([그래픽 UI](#그래픽-ui-friday-디자인-언어) 참고)
- **인터럽트 처리**: IDT, PIC 리맵, PIT 타이머(100Hz)
- **메모리 관리**: 단순 힙 할당자(`heap.c`), 프레임 할당자(`memory.c`), 4MiB identity 페이징(아래 [알려진 제한](#알려진-제한) 참고)
- **멀티태스킹**: 태스크별 16KiB 커널 스택 + `context_switch_stack` 으로 전환하는 협력형(`task_yield`) / IRQ0 타이머 선점형(라운드 로빈, 최대 8 태스크) 스케줄러. 부팅 스레드(쉘)가 idle 겸 대기 태스크. `demo-coop`/`demo-preempt` 가 3개 태스크로 순서를 검증하고 `COOP OK`/`PREEMPT OK` 를 출력
- **시스템 콜**: `int 0x80` 인터페이스 (write/read/exit/fork/open/close/exec/pipe/dup2 등)
- **유저 모드(Ring 3)**: GDT 에 TSS 를 올리고 `ltr`, 태스크 전환마다 `TSS.esp0` 갱신. `paging.c` 가 유저 영역 `[16MiB, 20MiB)`(`kernel/usermem.h`)만 User 비트가 있는 4MiB 페이지로 매핑하고 나머지(커널 이미지/힙/VGA/프레임버퍼)는 Supervisor 전용. `iret` 으로 진입하며 `int 0x80` syscall, `exit` 으로 쉘 복귀, Ring 3 의 커널 메모리 접근(#PF)/특권 명령(#GP)은 해당 태스크만 종료하고 커널은 계속 동작. 타이머 IRQ 가 Ring 3 코드를 끊었다 이어가는 것도 확인(`user/spin.c`)
- **ELF 로더**: `PT_LOAD` 세그먼트를 유저 영역 안인지 검증한 뒤 복사(영역 밖이면 거부), 유저 스택 64KiB 예약. 유저 영역이 하나라 동시에 유저 프로그램 하나만 실행 (`run hello.elf`, 테스트용 `badmem.elf`/`badpriv.elf`/`spin.elf`)
- **시계**: `rtc.c` 가 CMOS RTC 를 올바르게 읽음(업데이트 중 비트 대기 + 이중 읽기, BCD/이진, 12/24시간) → `RTC_TZ_OFFSET_MINUTES`(기본 KST UTC+9, `kernel/rtc.h`, `-DRTC_TZ_OFFSET_MINUTES=0` 처럼 빌드 시 변경)만큼 더해 홈 화면/인사말에 로컬 시각 표시
- **자가 점검(CI)**: 커널 커맨드라인 `selftest` 로 부팅하면 위 기능을 검증하고 COM1 시리얼에 `COOP OK` `PREEMPT OK` `USERMODE OK` `USERFAULT OK` `RING3 PREEMPT OK` `SELFTEST DONE` 을 출력 (`make selftest`)
- **RAMFS / DevFS**: 메모리 기반 파일 시스템과 `/dev` 유사 디바이스 등록(null, zero, console)
- **쉘 명령어**: `kmain` 내부의 명령어 루프, 파이프/리다이렉션 파싱(`shell.c`), 환경 변수, 경로 관리
- **로깅 / 디버깅**: 커널 로그, 스택 트레이스, 메모리/레지스터 덤프, `top`/`vmstat` 출력

### 부분 구현 / 검증되지 않음
- **파이프**: 커널 내부 버퍼와 syscall은 있으나 프로세스 단위 FD 테이블이 없는 전역 테이블입니다.

### 골격/미구현
- **VFS**: 마운트 테이블과 RAMFS 읽기만 있는 골격이며, 커널의 다른 코드에서 호출되지 않습니다.
- **시그널**: `signal.c`에 전송/핸들러 코드는 있으나 스케줄러나 `kill` 명령과 연결되어 있지 않습니다.
- **네트워크**: `network.c`는 소켓 구조체/상수와 소켓 테이블 생성·bind·listen 정도의 골격입니다. NIC 드라이버, 패킷 송수신, TCP/IP 스택은 없습니다.
- **SMP**: `smp.c`는 약 40줄의 단일 코어 스텁입니다 (`cpu_count = 1`, APIC 초기화 없음, AP 부팅 없음).
- **그래픽(레거시)**: `graphics.c`는 플레이스홀더입니다. 실제 그래픽 모드는 `gfx.c` / `gui.c`가 담당합니다 ([그래픽 UI](#그래픽-ui-friday-디자인-언어) 참고).

## 🖥️ 그래픽 UI (FRIDAY 디자인 언어)

GRUB 멀티부트로 **1024x768x32 선형 프레임버퍼**를 받아 차분한 프리미엄 다크 UI 를 그립니다. 디자인은 FRIDAY Browser 앱의 디자인 언어(근검정 바탕, 파스텔 블루 단일 포인트, 유리 카드와 헤어라인, 아껴 쓰는 글로우, 부드러운 등장 모션)를 TerraOS 에 맞게 옮긴 것입니다. 프레임버퍼가 없으면 아래의 [텍스트 모드 HUD](#ui-friday-스타일-hud)가 그대로 동작합니다.

| 부팅 (서브시스템 줄 페이드인) | 부팅 (완료 + 인사말) |
|---|---|
| ![boot 1](docs/screenshots/fb-boot-1.png) | ![boot 2](docs/screenshots/fb-boot-2.png) |

| 홈 (시계 + 명령 바 + 타일 + FRIDAY 카드) | 홈: `sta` 입력 중 (포커스 후광, 일치 타일 들어올림) |
|---|---|
| ![home](docs/screenshots/fb-home.png) | ![home typing](docs/screenshots/fb-home-typing.png) |

| 상태 (`status` / `hud`) | 셸 (터미널 창) |
|---|---|
| ![dashboard](docs/screenshots/fb-dashboard.png) | ![shell](docs/screenshots/fb-shell.png) |

**마우스 / 창 관리** (QEMU 모니터의 `mouse_move`/`mouse_button` 으로 조작한 스크린샷)

| 타일 호버 (1px 들어올림) | 타일 눌림 (포인트 틴트) |
|---|---|
| ![hover](docs/screenshots/mouse-hover.png) | ![pressed](docs/screenshots/mouse-pressed.png) |

| 타일 클릭 → 창 열림 (독에 표시) | 여러 창 + 독 (활성 창 강조) |
|---|---|
| ![click tile](docs/screenshots/mouse-click-tile.png) | ![windows](docs/screenshots/mouse-windows.png) |

| 제목 줄 드래그 중 | 오른쪽 아래 모서리로 크기 조절 |
|---|---|
| ![drag](docs/screenshots/mouse-drag.png) | ![resize](docs/screenshots/mouse-resize.png) |

> 프레임버퍼가 없을 때의 텍스트 모드 폴백(`make run-text`)도 그대로 부팅합니다: [스크린샷](docs/screenshots/fb-textmode-fallback.png)
>
> 이전 테마(시안 네온 "HUD")의 스크린샷은 `docs/screenshots/previous-theme/` 에 참고용으로 남겨 두었습니다.

- **홈(바탕화면)**: 가는 ExtraLight 큰 시계(RTC 가 읽힐 때만. 못 읽으면 시계 대신 가동 시간을 표시하고 인사말도 하지 않음), RTC 시각 기반 인사말, 명령 바(= 셸 입력 줄, 클릭하면 포커스 후광), 바로가기 타일(Shell/Status/Tasks/Memory), 실시간 시스템 정보 행과 빠른 실행 칩이 있는 "FRIDAY" 카드. 타일은 마우스를 올리거나 입력이 일치하면 1px 올라오고 테두리가 밝아지며, 누르면 포인트 틴트가 됩니다. 칩: `status`/`ps` 는 창을 열고 `help`/`clear` 는 셸 명령으로 실행합니다. 홈에서 명령을 실행하면 출력이 보이도록 셸 창이 열리고, `home` 은 모든 창을 최소화(바탕화면 보기), `shell` 은 셸 창을 엽니다. `status`/`hud` 는 이제 전체 화면 대신 Status 창을 엽니다.
- **크롬**: 상단 탭 스트립(활성 탭에 부드러운 2px 포인트 선), 주소/측정값 알약이 있는 툴바 행, 초록 "System OK" 알약. 탭(Home/Shell/Status)은 클릭할 수 있습니다: Home = 바탕화면 보기, Shell/Status = 해당 창 열기/앞으로. 호버하면 밝아지고 누르면 한 단계 더 밝아집니다. 활성 탭은 포커스된 창을 따라갑니다(Tasks/Memory 는 Status 계열).
- **마우스 커서**: 화살표 스프라이트(1px 외곽선 + 두 겹의 부드러운 그림자). 백버퍼 위에 그렸다가 프레임버퍼로 복사한 뒤 복원하므로 백버퍼에는 항상 커서 없는 장면이 남고, 화면 가장자리에서 잘립니다. 마우스가 한 번이라도 움직이기 전에는 그리지 않으며 텍스트 모드 폴백에는 없습니다.
- **창 관리**: Shell / Status / Tasks / Memory 네 종류의 창이 바탕화면 위에 뜹니다(동시에 모두 열 수 있음, 종류당 한 개). 제목 줄(오브 점 + 제목 + 최소화/닫기 버튼)을 끌어 이동하고, 오른쪽 아래 모서리를 끌어 크기를 조절하며(종류별 최소 크기), 클릭하면 앞으로 올라오고 포커스됩니다. 콘텐츠는 창 안쪽으로 클립됩니다. 창은 기존 카드 룩(20px 반지름, 헤어라인, 활성 창은 포인트 헤어라인)에 떠 있는 창에만 부드러운 그림자를 씁니다. 셸 창은 창 크기만큼의 셀을 보여주며 커서 줄이 항상 보이도록 위쪽 줄을 건너뜁니다. 하단의 슬림한 **독**은 열린 창을 보여주고(활성 창은 강조, 최소화된 창은 흐리게) 클릭하면 복원/앞으로/최소화합니다.
- **키보드**: 입력은 그대로 셸로 갑니다(창 포커스와 무관). 방향키/탭 이동 같은 키보드 내비게이션은 원래 없었고(드라이버가 확장 스캔코드를 처리하지 않음) 이번에도 추가하지 않았습니다.
- **모션**: 항목마다 30ms 간격으로 페이드 + 6px 상승하는 등장(ease-out, 0.45s), 1초 주기로 숨쉬는 오브와 콜론, 얇은 호(arc) 진행 링. 스캔라인/홀로그램 효과는 없습니다.
- **색/치수**: 모두 `kernel/gtheme.h` 한 곳에 있습니다 (배경 `#050506`, 표면 `#0A0A0B/#111114/#1A1A1F`, 카드 `rgba(16,16,20,.62)`, 헤어라인 `rgba(255,255,255,.09)`, 텍스트 `#F2F2F4`/`#9A9AA3`/`#63636C`, 포인트 `#9CC2FF`, 초록 `#63D59A`, 앰버 `#F3C26B`).
- **프레임버퍼**: `boot/boot.asm` 의 멀티부트 헤더가 1024x768x32 를 요청하고, `kernel/gfx.c` 가 멀티부트 정보 구조체(addr/pitch/width/height/bpp)를 읽습니다. LFB(보통 `0xFD000000`)는 `paging.c` 에서 PSE 4MiB 페이지로 매핑합니다.
- **메모리 배치**: 백버퍼와 배경 레이어(각 3 MiB)는 물리 32 MiB(`GFX_RESERVED_BASE`)부터 예약합니다. 프레임 할당자(0~4MiB), 힙(커널 끝~+1MiB), 유저 ELF 로드 영역(16MiB~)과 겹치지 않습니다.
- **렌더러(`gfx.c`)**: 더블 버퍼링 + `rep movsl` 프레젠트, 픽셀/사각형/선(Wu 안티앨리어싱), 알파 블렌딩, 둥근 사각형(안티앨리어싱), 그라데이션, 안티앨리어싱 호(링), 고정폭/프로포셔널 알파 비트맵 텍스트. 부동소수점 없이 정수/고정소수점만 사용합니다.
- **폰트**: UI 는 **Inter**(12/15/20/40px 와 큰 시계용 112px ExtraLight, 숫자 폭 고정)를 프로포셔널 8비트 알파 비트맵으로 변환해 `kernel/gfont_inter.c` 에 넣었고(`tools/gen_font_inter.py`), 터미널 창만 **JetBrains Mono** 16px(`kernel/gfont_data.c`)를 씁니다. 생성 시에만 Pillow 가 필요하고 라이선스는 둘 다 SIL OFL 1.1 입니다([THIRD_PARTY.md](THIRD_PARTY.md), `third_party/`). **ASCII(0x20~0x7E) 글리프만 있고 한글은 없습니다.** UI 문자열은 영어입니다. 커닝은 적용하지 않습니다.
- **배경 캐시**: 바탕색 + 상단 방사형 블루 글로우(4x4 디더로 밴딩 방지)를 시작할 때 한 번만 그려 배경 레이어에 저장하고, 프레임마다 복사만 합니다.
- **부팅 화면**: 근검정 바탕, 가벼운 제품명과 오브, 헤어라인 진행바, 서브시스템 줄(작은 초록/파랑 점)이 흐리게 페이드인. 인사말은 RTC 를 읽을 수 있을 때만 시간대에 맞게("Good morning/afternoon/evening"), 못 읽으면 "Welcome". PIT 로 타이밍을 맞추며 약 3초이고 아무 키로 건너뜁니다. RTC 는 보통 UTC 이므로 `RTC_TZ_OFFSET_MINUTES`(기본 KST, UTC+9)를 더한 로컬 시각을 보여줍니다.
- **셸**: 콘솔 출력(`console.c`)을 RAM 섀도 버퍼(80x25 셀)로 돌리고 `gui.c` 가 이 셀을 Shell 창에 그립니다. 홈의 명령 바는 같은 버퍼의 현재 입력 줄을 보여줍니다. 키보드 입력과 셸 코드는 그대로이며(`gui_command_submitted` 훅 한 줄) CP437 박스 문자는 직접 그립니다.
- **더티 렉트 렌더링**: `gfx.c` 에 클립 사각형(`gfx_clip_*`)과 부분 프레젠트(`gfx_present_rect`)를 추가했습니다. 장면은 "더티 사각형" 안에서만 다시 그립니다(배경 복원 → 홈 → 창(아래부터) → 크롬 → 독). 매 틱 움직이는 요소(오브 두 개, 시계 콜론, 시:분이 바뀔 때의 큰 시계·인사말)와 변한 곳(호버/눌림 대상, 드래그 중인 창의 이전·이후 영역, 캐럿 깜박임, 콘솔 내용 변화, 1초마다 값이 바뀌는 알약/창)만 사각형으로 등록하고, 창을 열고 닫거나 포커스가 바뀔 때만 전체를 다시 그립니다. 마우스 커서만 움직일 때는 이전/새 커서 영역 두 곳만 프레임버퍼로 복사합니다.
- **측정(QEMU TCG, Apple Silicon, 소프트웨어 렌더링)**: 프레임 제한(30ms) 때문에 최대 **33 fps** 이고, 가만히 있을 때와 창 드래그/크기 조절 중 모두 `-debugcon` 로그에서 **30~33 fps** 가 나왔습니다(`FPS` 알약과 같은 값: 틱마다 다시 그린 프레임 수). 이 변경 전 홈 화면은 매 프레임 전체를 다시 그려 약 22 fps 였습니다. 창을 열거나 닫는 순간의 전체 재그리기는 한 프레임(약 45ms)입니다. 실제 하드웨어에서의 값은 측정하지 못했습니다.

### 실행 (그래픽 모드)
QEMU 의 `-kernel` 직접 로더는 비디오 모드를 설정하지 못하므로, `make run` 은 GRUB ISO 로 부팅합니다.
```bash
brew install i686-elf-grub xorriso      # macOS: i686-elf-grub-mkrescue 를 Makefile 이 자동 탐색
make run                                # make iso + QEMU (-vga std, 1024x768x32)
make run-text                           # GRUB 없이 -kernel: 텍스트 모드 HUD 폴백
python3 tools/qemu_shots.py build/terraOS.iso docs/screenshots   # 헤드리스 스크린샷 (Pillow 필요)
python3 tools/qemu_mouse_shots.py build/terraOS.iso docs/screenshots   # QEMU 모니터로 마우스를 조작하며 mouse-*.png 촬영
```

### 그래픽 UI 의 알려진 한계
- 소프트웨어 렌더링이라 QEMU(TCG)에서 약 33 fps 입니다(위 측정 참고). 창이 많이 겹친 상태에서 큰 창을 끌면 이전/새 영역 전체를 다시 그리므로 느려질 수 있습니다.
- 마우스는 PS/2(i8042 보조 포트)만 지원합니다. USB 마우스, 터치패드 고급 기능, 마우스 휠을 이용한 스크롤은 없습니다(휠 값은 읽지만 UI 가 쓰지 않음). 실제 하드웨어의 PS/2 마우스에서는 검증하지 못했습니다. 우클릭/가운데 클릭은 무시합니다. 커서 모양은 화살표 하나뿐입니다(크기 조절 커서 없음). 터미널 창의 CP437 박스 문자는 흉내만 내서 모서리가 거칩니다. 프로포셔널 폰트는 커닝/서브픽셀 위치가 없습니다.
- 프레임버퍼는 UC(PCD|PWT)로 매핑합니다. 실제 하드웨어에서는 PAT 의 Write-Combining 이 더 빠르지만 아직 사용하지 않습니다. 실제 하드웨어에서는 검증하지 못했습니다.
- 32bpp `0x00RRGGBB` 선형 프레임버퍼만 지원하며, 그 외(또는 RAM 이 부족한 경우)는 텍스트 모드로 폴백합니다. 해상도는 GRUB 이 정해 주는 값을 따릅니다(레이아웃은 1024x768 기준).
- `demo-*` / `run` 은 끝날 때까지 쉘이 기다리지만 그동안 화면(GUI)은 계속 갱신됩니다.  마우스 커서/창 이동·클릭도 이 대기 중에 처리됩니다(`demo-preempt`/`run spin.elf`/`demo-coop` 도중 마우스를 움직여 확인, fps 33). 창은 종류당 하나이고, 셸 창은 80x25 콘솔 중 76x21 영역만 보여줍니다. 창은 종류당 하나이고, 셸 창은 80x25 콘솔 중 76x21 영역만 보여줍니다.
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

- **페이징은 identity map 뿐입니다** (`kernel/paging.c`): 0~4MiB 는 4KiB 페이지, 4~48MiB 와 선형 프레임버퍼는 PSE 4MiB 페이지로 매핑합니다. 유저 영역 `[16MiB, 20MiB)` 한 곳만 User 비트가 있고 나머지는 Supervisor 전용입니다. 프로세스별 주소 공간이 없어 유저 프로그램은 한 번에 하나만 실행할 수 있고, 유저 프로그램끼리의 격리는 없습니다.
- **시그널은 `MAX_PROCESSES` = 8 인 정적 배열입니다** (`kernel/signal.c`): `process_signals[8]` 고정 크기이며 PID 8 이상은 `-1`을 반환합니다. 태스크 수 상한(`MAX_TASKS` = 8)과도 맞물려 있습니다.
- `fork`(SYS_FORK)와 `wait`(SYS_WAIT)는 지원하지 않고 -1 을 반환합니다 (프로세스별 스택/주소 공간과 자식 종료 통지가 없음). Ring 3 에서의 `exec` 도 지원하지 않습니다.
- 태스크 커널 스택은 16KiB(`KSTACK_SIZE`)로 고정이고, 파일 디스크립터는 전역 테이블 16개(`MAX_FDS`)입니다.
- 시스템 콜의 유저 포인터 검증(`user_range_ok`): Ring 3 태스크가 부른 syscall 은 유저 영역 `[16MiB, 20MiB)` 만 허용하고, 커널 내부 호출은 기존 [1MiB, 2GiB) 범위와 wrap-around 를 확인합니다. 커널의 데이터 접근은 CR0.WP 를 켜지 않아 유저 영역 쓰기 권한에 영향받지 않습니다.
- 자가 점검(`selftest` 커널 커맨드라인)은 GRUB ISO 로 부팅할 때만 확인했습니다. `QEMU -kernel -append selftest` 는 QEMU 가 넘겨주는 멀티부트 커맨드라인 포인터를 신뢰할 수 없어 점검이 시작되지 않습니다(텍스트 모드 폴백 부팅 자체는 정상).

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
│   ├── gfont.h / gfont_inter.c / gfont_data.c # 안티앨리어싱 폰트 (Inter 프로포셔널 / JetBrains Mono 터미널, 생성 파일)
│   ├── gui.c / gui.h  # 그래픽 UI (부팅, 홈, 마우스 커서, 창 관리 + 독, 더티 렉트 합성)
│   ├── mouse.c / mouse.h # PS/2 마우스 드라이버 (IRQ12)
│   ├── gtheme.h       # 그래픽 테마 토큰 (색/치수/모션)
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
│   ├── elf_to_c.py    # ELF를 C 배열로 변환
│   └── qemu_mouse_shots.py # QEMU 모니터로 마우스 UI 를 조작하며 스크린샷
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
- `run <file>` - ELF 파일을 Ring 3 로 실행하고 종료까지 대기 (`run hello.elf`)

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
- `demo-usermode` - 유저 모드 (Ring 3) 데모: hello(syscall 출력/exit) + 커널 메모리 접근(#PF)/특권 명령(#GP)/타이머 선점 검증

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

