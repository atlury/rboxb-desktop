#!/bin/bash
# Exercise real supervisor traps with short-lived shell children only.
source "$(dirname "$0")/fixtures.sh"
tools=$desktop/toolchain.sh
# Fail the second allocation after creating a real private staging directory.
mkdir "$work/staging"
rc=0
bash -euc '
    source "$1/platform/release.sh"
    mktemp() {
        if (( $#==1 )); then exit 73; fi
        command mktemp "$@"
    }
    build_workspace "$2"
' test "$desktop" "$work/staging" || rc=$?
[[ $rc == 73 ]]
rmdir "$work/staging"
# Use the same QMP reply parser as the KMS test. Only quit permits early EOF.
(
    source "$desktop/platform/qmp.sh"
    exec 7>/dev/null
    qmp quit 8</dev/null
    if (qmp query-status 8</dev/null) 2>"$work/eof"; then exit 1; fi
    grep -q 'unexpected EOF' "$work/eof"
    mkfifo "$work/no-reply"
    exec 9<>"$work/no-reply"
    if (qmp quit "" 1 8<&9) 2>"$work/timeout"; then exit 1; fi
    grep -q 'timed out' "$work/timeout"
)
(
    source "$desktop/platform/full-qemu-ci.sh"
    WORK=$work/vm-timeout
    mkdir "$WORK"
    boot_init
    start_qemu bash -c 'trap "" TERM; : >"$1/ready"; exec sleep 30' vm "$WORK"
    vm=$qpid
    for ((i=0;i<100;i++)); do [[ -f $WORK/ready ]] && break; sleep .02; done
    [[ -f $WORK/ready ]]
    if wait_qemu 1 2>"$WORK/log"; then exit 1; fi
    grep -q 'did not exit' "$WORK/log"
    [[ -z $qpid ]]
    if kill -0 "$vm" 2>/dev/null; then exit 1; fi
)
# A timed out shell must finish its EXIT handler and reap the program it was waiting for.
cat >"$work/timed" <<'TIMED'
set -eu
trap 'exit 143' HUP INT TERM
trap 'trap "" HUP INT TERM; : >"$1/cleaned"' EXIT
bash -c 'echo "$$" >"$1/leaf"; exec sleep 30' timed "$1"
TIMED
rc=0
(
    release_child /bin/bash -c 'source "$1"; bounded 1 /bin/bash "$2/timed" "$2"' release "$tools" "$work"
) >"$work/timed.log" 2>&1 || rc=$?
if [[ $rc != 124 || ! -f $work/cleaned || ! -s $work/leaf ]]; then cat "$work/timed.log" >&2; exit 1; fi
IFS= read -r leaf <"$work/leaf"
if kill -0 "$leaf" 2>/dev/null; then exit 1; fi
cat >"$work/probe" <<'PROBE'
set -eu
trap 'if [[ -d $WORK ]]; then : >stopped; fi; exit 0' TERM
echo "$$" >ready
for ((i=0; i<100; i++)); do sleep 0.05; done
exit 1
PROBE
cat >"$work/supervisor" <<'SUPERVISOR'
set -euo pipefail
source "$1/toolchain.sh"
case $2 in
    boot)
        source "$1/platform/full-qemu-ci.sh"
        boot_init
        start_qemu /bin/bash ../probe
        wait "$qpid" ;;
    qmp|fixture)
        source "$1/platform/full-qemu-ci.sh"
        boot_init
        start_qemu /bin/bash -c 'echo "$$" >vm; exec sleep 30'
        if [[ $2 == qmp ]]; then run_qmp /bin/bash ../probe
        else
            run_qmp /bin/bash -c '
                source "$1"
                trap "exit 143" HUP INT TERM
                trap "trap \"\" HUP INT TERM; : >clean" EXIT
                (bounded_child 120 /bin/bash ../probe)
            ' qmp "$1/toolchain.sh"
        fi ;;
    release)
        trap 'trap "" HUP INT TERM; rmdir "$WORK"' EXIT
        release_child /bin/bash ../supervisor "$1" workers ;;
    bounded)
        trap 'trap "" HUP INT TERM; rmdir "$WORK"' EXIT
        release_child /bin/bash ../supervisor "$1" timer ;;
    timer)
        bounded 30 /bin/bash ../probe ;;
    workers)
        workers_init
        trap 'trap "" HUP INT TERM; workers_cancel' EXIT
        worker_start "$WORK" exec /bin/bash ../probe
        workers_wait ;;
esac
SUPERVISOR
for kind in boot qmp fixture release bounded; do
    mkdir -p "$work/$kind/active"
    cd "$work/$kind"
    export WORK=$PWD/active
    /bin/bash ../supervisor "$desktop" "$kind" >log 2>&1 &
    owner=$!
    for ((i=0; i<100; i++)); do
        if [[ -s ready ]] || ! kill -0 "$owner" 2>/dev/null; then break; fi
        sleep 0.02
    done
    kill -TERM "$owner" 2>/dev/null || :
    rc=0
    wait "$owner" || rc=$?
    if [[ $rc != 143 || ! -f stopped || -d $WORK ]]; then cat log >&2; exit 1; fi
    IFS= read -r child <ready
    if kill -0 "$child" 2>/dev/null; then exit 1; fi
    if [[ $kind == fixture ]]; then [[ -f clean ]]; fi
    if [[ $kind == qmp || $kind == fixture ]]; then
        IFS= read -r vm <vm
        if kill -0 "$vm" 2>/dev/null; then exit 1; fi
    fi
done

# Escalate a stubborn worker before the outer release kills its coordinator.
(
    trap 'exit 1' HUP INT TERM
    cd "$work"
    mkdir stubborn
    cd stubborn
    cat >coordinator <<'COORD'
source "$1"
workers_init
trap 'trap "" HUP INT TERM; workers_cancel; : >clean' EXIT
worker_start "$PWD" exec /bin/bash -c 'trap "" TERM; echo "$$" >leaf; exec sleep 30'
workers_wait
COORD
    /bin/bash -c 'source "$1"; release_child /bin/bash coordinator "$1"' test "$tools" >log 2>&1 &
    owner=$!
    trap 'trap "" HUP INT TERM; kill -TERM "$owner" 2>/dev/null || :; wait "$owner" 2>/dev/null || :' EXIT
    trap 'exit 1' HUP INT TERM
    for ((i=0; i<200; i++)); do
        if [[ -s leaf ]] || ! kill -0 "$owner" 2>/dev/null; then break; fi
        sleep .02
    done
    IFS= read -r pid <leaf
    kill -TERM "$owner"
    rc=0; wait "$owner" || rc=$?
    trap - EXIT
    if [[ $rc != 143 || ! -f clean ]] || kill -0 "$pid" 2>/dev/null; then cat log >&2; exit 1; fi
)
