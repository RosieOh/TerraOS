// kernel/gtheme.h - terraOS 그래픽 모드 테마 (FRIDAY: 어두운 배경 + 시안 포인트 + 유리 패널)
// 그래픽 UI 의 색/치수는 이 파일에서만 정의한다. (텍스트 모드 테마는 theme.h)
#ifndef TERRAOS_GTHEME_H
#define TERRAOS_GTHEME_H

// --- 색 (0x00RRGGBB) ----------------------------------------------------------
#define G_ACCENT        0x00E5FFu   // 포인트 시안
#define G_ACCENT_SOFT   0x5FD4E8u   // 약한 시안 (보조 선)
#define G_ACCENT_DIM    0x3FA9BDu   // 어두운 시안 (보조 텍스트)
#define G_TEXT          0xE6F7FBu   // 본문
#define G_TEXT_DIM      0x86A9B4u   // 보조 텍스트
#define G_TEXT_MUTE     0x4D6873u   // 비활성
#define G_WARN          0xFF5C6Cu   // 경고
#define G_OK            0x39E58Bu   // 정상(보조 강조)
#define G_BLACK         0x000000u

#define G_BG_TOP        0x050B13u   // 배경 그라데이션 (위 -> 아래)
#define G_BG_BOTTOM     0x0C2030u
#define G_GLASS_TOP     0x16415Au   // 유리 패널 (위 -> 아래)
#define G_GLASS_BOTTOM  0x0A2234u
#define G_GLASS_ALPHA_T 150u
#define G_GLASS_ALPHA_B 185u
#define G_SHADOW_ALPHA  160u

// --- 치수 ---------------------------------------------------------------------
#define G_TOPBAR_H      56
#define G_BOTBAR_H      44
#define G_RADIUS        16          // 패널 모서리 반지름
#define G_MARGIN        32

// 터미널 창 (셀 16px 폰트: 10x20)
#define G_TERM_COLS     76
#define G_TERM_ROWS     21
#define G_TERM_PAD      20
#define G_TERM_TITLE_H  40

// 애니메이션
#define G_FRAME_TICKS   3           // 프레임 간 최소 간격 (PIT 100Hz 기준 30ms)

#endif
