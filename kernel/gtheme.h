// kernel/gtheme.h - terraOS 그래픽 모드 테마 ("FRIDAY" 디자인 언어: 차분한 프리미엄 다크 UI)
// 그래픽 UI 의 색/치수/모션 값은 이 파일에서만 정의한다. (텍스트 모드 테마는 theme.h)
//
// 원칙: 바탕은 거의 검정, 포인트는 부드러운 파스텔 블루 하나, 글로우는 아껴서(오브/활성 탭 선/상단 은은한 빛),
//       큰 둥근 모서리 + 1px 헤어라인, 무거운 그림자 없음(떠 있는 팝업에만 약하게).
#ifndef TERRAOS_GTHEME_H
#define TERRAOS_GTHEME_H

// --- 색 (0x00RRGGBB) ----------------------------------------------------------
#define G_BG            0x050506u   // 페이지 배경
#define G_SURFACE_0     0x0A0A0Bu   // 바/표면
#define G_SURFACE_1     0x111114u
#define G_SURFACE_2     0x1A1A1Fu   // 활성 탭/올라온 표면
#define G_CARD          0x101014u   // 유리 카드 (rgba(16,16,20,.62))
#define G_CARD_ALPHA    158u
#define G_HAIRLINE      0xFFFFFFu   // 헤어라인 (rgba(255,255,255,.09))
#define G_HAIRLINE_A    23u

#define G_TEXT          0xF2F2F4u   // 본문
#define G_MUTED         0x9A9AA3u   // 보조 텍스트
#define G_DIM           0x63636Cu   // 비활성/힌트

#define G_ACCENT        0x9CC2FFu   // 유일한 포인트: 파스텔 블루
#define G_OK            0x63D59Au   // 정상/보안
#define G_HOT           0xF3C26Bu   // 경고/뜨거움 (앰버)
#define G_ON_ACCENT     0x0A0A0Bu   // 포인트 색 위의 어두운 글자
#define G_DANGER        0xE57373u   // 닫기 버튼 호버 (창 컨트롤에만 사용)

// 틴트 채움: 표면에 포인트를 12~22% 섞는다 (alpha 0..255)
#define G_TINT_A        31u         // ~12%
#define G_TINT_STRONG_A 56u         // ~22%
#define G_GLOW_A        56u         // 상단 큰 방사형 글로우 중심 알파 (~22%)

// --- 모양 (px) ----------------------------------------------------------------
#define G_R_CARD        20          // 카드
#define G_R_INPUT       14          // 입력창/큰 버튼
#define G_R_TILE        16          // 타일
#define G_R_CONTROL     9           // 작은 컨트롤
#define G_R_PILL        999         // 알약 (gfx 가 높이/2 로 제한)

#define G_TABSTRIP_H    44          // 상단 탭 스트립
#define G_TOOLBAR_H     44          // 툴바형 상태 행
#define G_CHROME_H      (G_TABSTRIP_H + G_TOOLBAR_H)
#define G_PAGE_W        640         // 홈 화면 콘텐츠 폭 (명령 바/타일/카드)

// 터미널 창 (셀 10x20 고정폭 폰트)
#define G_TERM_COLS     76
#define G_TERM_ROWS     21
#define G_TERM_PAD      22
#define G_TERM_TITLE_H  44

// 창 / 독 (떠 있는 창만 그림자를 갖는다)
#define G_WIN_ALPHA     255u        // 창 배경: 겹친 창/홈 글자가 비치지 않도록 불투명 (유리 느낌은 헤어라인 + 그림자로)
#define G_WIN_TITLE_H   40
#define G_WIN_BTN       24          // 최소화/닫기 버튼 크기
#define G_WIN_GRIP      22          // 오른쪽 아래 크기 조절 영역
#define G_WIN_SHADOW_BLUR 22
#define G_WIN_SHADOW_DY   10
#define G_DOCK_H        44
#define G_DOCK_MARGIN   14

// --- 모션 ---------------------------------------------------------------------
#define G_FRAME_TICKS   3           // 프레임 간 최소 간격 (PIT 100Hz 기준 30ms)
#define G_RISE_MS       450         // 등장: 페이드 + 위로 6px (ease-out)
#define G_RISE_STAGGER  30          // 항목당 지연
#define G_RISE_PX       6
#define G_PULSE_MS      1000        // 오브 숨쉬기 주기
#define G_HOVER_PX      1           // 타일 호버(선택) 들어올림

#endif
