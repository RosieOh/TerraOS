#!/usr/bin/env python3
"""qemu_mouse_shots.py - QEMU 모니터(mouse_move / mouse_button / sendkey)로 마우스 UI 를 조작하며 스크린샷을 찍는다.

사용법:  python3 tools/qemu_mouse_shots.py build/terraOS.iso docs/screenshots
결과:    mouse-hover / mouse-pressed / mouse-click-tile / mouse-windows / mouse-drag / mouse-resize .png
         + QEMU -debugcon 로그(gfx fps=..., mouse pkt=..., cur=x,y, ui: open/close/minimize ...) 를 출력한다.
주의:    QEMU 의 PS/2 마우스는 상대 좌표다. mouse_move 한 번에 큰 값을 주면 나머지가 다음 이벤트까지 쌓이므로
         120 이하로 잘라서 보낸다. 시작할 때 왼쪽 위 모서리로 보내 좌표를 맞춘 뒤(커서는 화면 안으로 클램프) 절대 좌표를 추적한다.
Pillow 필요(개발용 도구).
"""
import os, socket, subprocess, sys, tempfile, time
from PIL import Image

QEMU = os.environ.get("QEMU", "qemu-system-i386")

class Qemu:
    def __init__(self, iso):
        self.tmp = tempfile.mkdtemp()
        sock = os.path.join(self.tmp, "mon.sock")
        self.dbg = os.path.join(self.tmp, "debugcon.log")
        self.p = subprocess.Popen([QEMU, "-cdrom", iso, "-vga", "std", "-m", "128", "-display", "none",
                                   "-monitor", f"unix:{sock},server,nowait", "-debugcon", f"file:{self.dbg}",
                                   "-no-reboot"], stderr=subprocess.DEVNULL)
        for _ in range(100):
            if os.path.exists(sock): break
            time.sleep(0.1)
        self.s = socket.socket(socket.AF_UNIX); self.s.connect(sock); self.s.settimeout(5)
        self.x = self.y = 0

    def cmd(self, c, wait=0.15):
        self.s.sendall((c + "\n").encode()); time.sleep(wait)
        try: self.s.recv(65536)
        except Exception: pass

    def shot(self, path):
        ppm = os.path.join(self.tmp, "s.ppm")
        self.cmd("screendump " + ppm, 0.5)
        Image.open(ppm).convert("RGB").save(path)
        print("saved", path, flush=True)

    def home(self):
        for _ in range(10): self.cmd("mouse_move -120 -120", 0.08)
        self.x = self.y = 0; time.sleep(0.2)

    def move(self, x, y, step=60, delay=0.06):
        dx, dy = x - self.x, y - self.y
        n = max(1, max(abs(dx), abs(dy)) // step)
        px, py = self.x, self.y
        for i in range(1, n + 1):
            nx, ny = self.x + dx * i // n, self.y + dy * i // n
            self.cmd(f"mouse_move {nx - px} {ny - py}", delay); px, py = nx, ny
        self.x, self.y = x, y; time.sleep(0.3)

    def down(self): self.cmd("mouse_button 1", 0.2)
    def up(self): self.cmd("mouse_button 0", 0.2); time.sleep(0.3)
    def click(self, x, y): self.move(x, y); self.down(); self.up(); time.sleep(0.3)

def main():
    iso, out = sys.argv[1], sys.argv[2]
    os.makedirs(out, exist_ok=True)
    q = Qemu(iso)
    try:
        time.sleep(13)                      # 부팅 + 홈 등장 모션
        q.home(); time.sleep(1)
        q.move(593, 386); q.shot(f"{out}/mouse-hover.png")                # Tasks 타일 호버: 1px 들어올림
        q.move(755, 386); q.down(); time.sleep(0.4); q.shot(f"{out}/mouse-pressed.png"); q.up()   # Memory 타일 눌림 -> 창 열림
        q.click(593, 386); q.move(640, 330); q.shot(f"{out}/mouse-click-tile.png")                # Tasks 타일 클릭 -> 두 번째 창
        q.click(328, 21); q.click(247, 21)                                                         # 탭으로 Status/Shell -> 창 4개 + 독
        for x in (657, 554, 459): q.click(x, 731)                                                  # 독을 눌러 Memory -> Tasks -> Status 순으로 앞으로
        q.move(400, 560); q.shot(f"{out}/mouse-windows.png")
        q.move(300, 125); q.down(); q.move(250, 200, 30); q.move(330, 260, 30)
        q.shot(f"{out}/mouse-drag.png"); q.up()                                                   # Shell 창을 제목 줄로 드래그 (버튼 누른 채)
        q.move(985, 445); q.down(); q.move(1000, 540, 30); q.shot(f"{out}/mouse-resize.png"); q.up()  # Status 창 오른쪽 아래 모서리로 크기 조절
        log = open(q.dbg).read().splitlines()
        print("\n".join(l for l in log if l.startswith("ui:")))
        print("\n".join([l for l in log if l.startswith("gfx fps")][-5:]))
    finally:
        q.p.kill()

if __name__ == "__main__":
    main()
