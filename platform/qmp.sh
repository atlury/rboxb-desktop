#!/bin/bash
# QEMU monitor exercises for the disposable dual-head KMS image.
qmp() {
    local line rc left end=$((SECONDS+${3:-10}))
    printf '{"execute":"%s"%s}\n' "$1" "${2:-}" >&7
    while ((SECONDS<end)); do
        left=$((end-SECONDS))
        ((left>0)) || break
        if IFS= read -r -t "$left" line <&8; then :
        else
            rc=$?
            # Bash 3.2 also returns 1 on timeout. Only an early EOF on quit
            # can stand in for a reply, and the parent still verifies VM exit.
            if [[ $1 == quit && $rc == 1 && $SECONDS -lt $end ]]; then return 0; fi
            if ((SECONDS>=end || rc>128)); then fail_build "QMP $1 timed out"; fi
            fail_build "QMP $1 unexpected EOF or read failure (rc=$rc)"
        fi
        if [[ $line == *'"error"'* ]]; then fail_build "$line"; fi
        if [[ $line == *'"return"'* ]]; then return; fi
    done
    fail_build "QMP $1 timed out"
}
if [[ ${BASH_SOURCE[0]} != "$0" ]]; then return 0; fi
source "$(dirname "$0")/../tests/fixtures.sh"
socket=$1 log=$2 ppm0=$3 ppm1=$4 out0=$5 out1=$6 vm=$7
pin=$(bash "$desktop/toolchain.sh")
export PATH="$pin:$PATH" BLOOD_STD_STORE="$pin/std-store"
for ((i=0;i<400;i++)); do
    kill -0 "$vm" 2>/dev/null || fail_build 'QEMU exited before scanout'
    if [[ -f $log ]]; then
        if grep -Fq '[RBD-KMS-FAIL]' "$log"; then tail -c 2000 "$log" >&2; exit 1; fi
        if grep -Fq '[RBD-KMS-SCANOUT-READY]' "$log"; then break; fi
    fi
    sleep 0.15
done
if ! grep -F '[RBD-KMS-SCANOUT-READY]' "$log" | grep -Fq 'heads=2'; then tail -c 3000 "$log" >&2; exit 1; fi
grep -F '[RBD-' "$log"
sleep 0.4
mkfifo "$work/request" "$work/reply"
source "$desktop/platform/full-qemu-ci.sh"
# The monitor is our only child. Record it before honoring a pending signal.
WORK=$work
boot_init
launching=1
nc -U "$socket" <"$work/request" >"$work/reply" &
qpid=$!
launching=0
if ((pending)); then exit "$pending"; fi
exec 7>"$work/request" 8<"$work/reply"
IFS= read -r -t 10 greeting <&8
[[ $greeting == *'"QMP"'* ]]
capture() {
    local head=$1 path=$2 dst=$3
    [[ $path != *'"'* && $path != *'\'* && $path != *$'\n'* ]]
    qmp screendump ",\"arguments\":{\"filename\":\"$path\",\"device\":\"gpu0\",\"head\":$head}"
    fixture ppm "$head" 7>&- 8<&- <"$path" >"$dst"
    if [[ $head == 0 ]]; then
        fixture rgb 7>&- 8<&- <"$dst" >"$4"
        printf '  head 0 captured: %s (1280x800, %dB)\n' "$4" "$(size "$4")"
    fi
}
press() {
    local keys= sep= k
    for k do keys+="$sep{\"type\":\"qcode\",\"data\":\"$k\"}"; sep=,; done
    qmp send-key ",\"arguments\":{\"keys\":[$keys],\"hold-time\":40}"
    sleep 0.15
}
frames() {
    local end=$((SECONDS+8)) n
    while ((SECONDS<end)); do
        kill -0 "$vm" 2>/dev/null || fail_build 'QEMU exited during redraw'
        if grep -Fq '[RBD-KMS-FAIL]' "$log"; then exit 1; fi
        n=$(grep -Fc '[RBD-KMS-REDRAW]' "$log" || :)
        if [[ $n == "$1" ]]; then return; fi
        sleep 0.05
    done
    tail -c 700 "$log" >&2; return 1
}
qmp qmp_capabilities
capture 0 "$ppm0" "$work/before" "$out0"
capture 1 "$ppm1" "$work/mirror"
same "$work/before" "$work/mirror"
press esc; frames 0
press ctrl p; frames 1
capture 0 "$ppm1" "$work/after" "$out1"
capture 1 "$ppm0" "$work/mirror"
same "$work/after" "$work/mirror"
rc=0
cmp -l "$work/before" "$work/after" >"$work/delta" || rc=$?
delta=$(wc -l <"$work/delta")
((rc==1 && delta>50000))
printf '  LIVE EVDEV->BLOOD->KMS CRTC PIXEL DELTA: %d subpixels updated!\n' "$delta"
press f12; press a; frames 2
capture 0 "$ppm0" "$work/survivor" "$ppm0.png"
different "$work/survivor" "$work/after"
press esc; press alt tab; frames 4
capture 0 "$ppm0" "$work/inactive" "$ppm0.png"
press x; press alt tab; press x; frames 6
capture 0 "$ppm0" "$work/active" "$ppm0.png"
for name in before inactive active; do
    for ((y=100;y<114;y++)); do
        dd if="$work/$name" bs=3 skip=$((1280*y+204)) count=8 2>/dev/null
    done >"$work/$name.text"
done
same "$work/before.text" "$work/inactive.text"
different "$work/before.text" "$work/active.text"
qmp quit
exec 7>&- 8<&-
grep -Fq '[RBD-KMS-HOTUNPLUG]' "$log"
if grep -Fq '[RBD-KMS-FAIL]' "$log"; then exit 1; fi
[[ $(grep -Fc '[RBD-KMS-REDRAW]' "$log") == 6 ]]
grep -E '\[RBD-KMS-(EVDEV-ACT|REDRAW|HOTUNPLUG)\]' "$log"
