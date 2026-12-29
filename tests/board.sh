#!/bin/bash
source "$(dirname "$0")/fixtures.sh"
[[ $# == 1 || $# == 2 ]] || fail_build "usage: $0 LAUNCHER [ALSA_PCM]"
launch=$1
remote() { bounded 20 "$launch" "$@"; }
remote_child() { bounded_child 20 "$launch" "$@"; }
for name in core auth share pqc pqc-wire mldsa; do
    remote "rbd-$name" </dev/null >"$work/remote"
    bounded 10 "$desktop/bin/rbd-$name" >"$work/local"
    same "$work/remote" "$work/local"
    echo "$name matches host"
done
frame() { local name=$1; shift; remote_child "$@" </dev/null | cmp - "$suite/golden/$name.png"; }
frame classic-light rbd-render
for name in classic-dark beos-light beos-dark; do frame "$name" rbd-render "$name"; done
frame classic-light-2x rbd-render classic-light 2x
frame agent-screen-1 olo-screen --look
frame desk-suite rbd-desk --look
remote_child rbd-desk --live </dev/null | cmp - "$desktop/platform/live-desktop.png"
printf 'tree 1\nset 1 7+5=\nwindows\n' | remote_child olo-screen --agent-repl >"$work/agent"
grep -Fq 'win screen=1 controller=agent focus=DeskCalc display=12 clicks=4' "$work/agent"
if grep -Fq 'err ' "$work/agent"; then exit 1; fi
echo '7 golden PNGs, live PNG and private agent action OK'
grant='1 2 1 42 3 200 2'
while read -r now revoked expected; do
    for value in $grant $grant 1 100 "$now" 80 "$revoked"; do
        octet "$value"; printf '\0\0\0\0\0\0\0'
    done | remote_child rbd-desk --schedule-check | cmp - <(octet "$expected")
done <<'CLOCK'
99 0 1
100 0 2
100 1 0
200 0 0
79 0 0
CLOCK
echo 'schedule waiting, due, revoked, expired and clock rollback OK'
for cmd in 'rbd-desk --live-raw' scene; do
    remote $cmd </dev/null >"$work/frame"
    fixture scale <"$work/frame" >"$work/expected"
    remote_child scale <"$work/frame" | cmp - "$work/expected"
    echo "${cmd%% *} Vulkan nearest 1280x800 exact"
done
if [[ $# == 2 ]]; then remote clock "$2" </dev/null; fi
