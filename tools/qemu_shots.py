#!/usr/bin/env python3
"""qemu_shots.py - ISO 를 QEMU(헤드리스)로 부팅해 QEMU 모니터 screendump 로 스크린샷(PNG)을 찍는다.

사용법:  python3 tools/qemu_shots.py build/terraOS.iso docs/screenshots
결과:    fb-boot-1.png, fb-boot-2.png, fb-home.png, fb-home-typing.png, fb-dashboard.png, fb-shell.png (+ debugcon 로그의 fps)
Pillow 필요(개발용 도구). 시나리오 시간은 소프트웨어 렌더링(TCG) 속도에 맞춰 넉넉히 잡았다.
"""
import os, socket, subprocess, sys, tempfile, time
from PIL import Image

QEMU = os.environ.get("QEMU", "qemu-system-i386")

def main():
    iso, out = sys.argv[1], sys.argv[2]
    os.makedirs(out, exist_ok=True)
    tmp = tempfile.mkdtemp()
    sock = os.path.join(tmp, "mon.sock")
    dbg = os.path.join(tmp, "debugcon.log")
    p = subprocess.Popen([QEMU, "-cdrom", iso, "-vga", "std", "-m", "128", "-display", "none",
                          "-monitor", f"unix:{sock},server,nowait", "-debugcon", f"file:{dbg}",
                          "-no-reboot"], stderr=subprocess.DEVNULL)
    for _ in range(100):
        if os.path.exists(sock): break
        time.sleep(0.1)
    s = socket.socket(socket.AF_UNIX); s.connect(sock); s.settimeout(5)
    def cmd(c):
        s.sendall((c + "\n").encode()); time.sleep(0.3)
        try: s.recv(65536)
        except Exception: pass
    def shot(name):
        ppm = os.path.join(tmp, name + ".ppm")
        cmd(f"screendump {ppm}")
        time.sleep(0.5)
        Image.open(ppm).convert("RGB").save(os.path.join(out, name + ".png"))
        print("saved", name, flush=True)
    def keys(text):
        for ch in text:
            cmd("sendkey " + {" ": "spc", "\n": "ret"}.get(ch, ch)); time.sleep(0.15)
    try:
        # 부팅 화면은 약 3초라 연속으로 여러 장을 찍어 둔다. 고를 장면은 BOOT_PICK="a,b" 로 지정.
        time.sleep(float(os.environ.get("BOOT_WAIT", "0")))
        n = int(os.environ.get("BOOT_BURST", "6"))
        for i in range(n):
            shot(f"burst-{i}")
        pick = [int(v) for v in os.environ.get("BOOT_PICK", "2,3").split(",")]
        for k, idx in enumerate(pick, 1):
            os.replace(os.path.join(out, f"burst-{idx}.png"), os.path.join(out, f"fb-boot-{k}.png"))
        time.sleep(6)                       # 홈 등장 모션이 끝날 때까지
        shot("fb-home")
        keys("sta"); time.sleep(2)
        shot("fb-home-typing")              # 명령 바 포커스 + 일치하는 타일 들어올림
        keys("tus\n"); time.sleep(5)
        shot("fb-dashboard")
        keys("x"); time.sleep(2)            # 아무 키나 -> 복귀
        keys("help\n"); time.sleep(3)
        keys("clear\n"); time.sleep(1)
        keys("ls\n"); time.sleep(2)
        shot("fb-shell")
        for f in os.listdir(out):
            if f.startswith("burst-") and not os.environ.get("KEEP"): os.remove(os.path.join(out, f))
    finally:
        p.terminate()
        try: print(open(dbg).read()[-400:])
        except Exception: pass

if __name__ == "__main__":
    main()
