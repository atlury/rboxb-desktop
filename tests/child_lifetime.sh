#!/bin/bash
# Exercise real supervisor traps with short-lived shell children only.
source "$(dirname "$0")/fixtures.sh"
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
    release)
        trap 'rmdir "$WORK"' EXIT
        release_child /bin/bash ../supervisor "$1" workers ;;
    workers)
        workers_init
        trap workers_cancel EXIT
        worker_start "$WORK" exec /bin/bash ../probe
        workers_wait ;;
esac
SUPERVISOR
for kind in boot release; do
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
done
