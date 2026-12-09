#!/usr/bin/env bash
# tools/selftest.sh - GRUB ISO(커널 커맨드라인 "selftest")를 헤드리스 QEMU 로 부팅하고 시리얼 마커를 확인한다.
# 사용법: tools/selftest.sh <iso> [serial-log] [timeout-sec]
set -u
ISO="${1:?usage: selftest.sh <iso> [serial.log] [timeout]}"
LOG="${2:-selftest-serial.log}"
LIMIT="${3:-60}"
QEMU="${QEMU:-qemu-system-i386}"

: > "$LOG"
"$QEMU" -cdrom "$ISO" -vga std -m 128 -display none -serial "file:$LOG" -no-reboot -rtc base=utc &
QPID=$!
for _ in $(seq 1 "$LIMIT"); do
    grep -q "SELFTEST DONE" "$LOG" 2>/dev/null && break
    kill -0 "$QPID" 2>/dev/null || break
    sleep 1
done
kill "$QPID" 2>/dev/null; wait "$QPID" 2>/dev/null

tr -d '\r' < "$LOG"
echo "-----"
rc=0
for m in "COOP OK" "PREEMPT OK" "USERMODE OK" "USERFAULT OK" "RING3 PREEMPT OK" "SELFTEST DONE"; do
    if grep -q "$m" "$LOG"; then echo "PASS  $m"; else echo "FAIL  $m"; rc=1; fi
done
exit $rc
