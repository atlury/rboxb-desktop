#!/bin/bash
# Source this file from a build driver or run it to locate the checked toolchain.
set -euo pipefail
export LC_ALL=C
unset CDPATH
BLOOD_REV=11902ea066cac203fd4bf16db17514f1760ec324
SOURCE_SHA=19dfd93cc3844e1ccee316def349aa5cf3523febc07ec10067c34ac0de829ab8
case $(uname -sm) in
    'Darwin arm64')
        blood_cache=$HOME/Library/Caches/rboxb
        compiler_sha=390530da6033ccaad966ceba7b4e91098318f642119475248f27b21fdd25656f
        store_sha=495a771b8d9c89a2d2a8b8f6693925f47288b922bacf8467a34f55b26a10349c ;;
    'Linux x86_64')
        blood_cache=/cache
        compiler_sha=82bddabc4ae14bd372d4e0c111a84a18c7e43e1549831fa53937b189abdd6b93
        store_sha=67e765b40a4aa26ce6af320f4503b788142ac7904446ce9e9d85066378fba88c ;;
    # Source-only staging on a target with prebuilt workers needs no compiler.
    *) blood_cache= compiler_sha= store_sha= ;;
esac

fail_build() { printf '%s\n' "$*" >&2; exit 1; }
# Select the same shell before and after the lock helper execs /bin/bash.
# Bash 3.2 can ignore failed compound assertions even under errexit.
require_release_bash() {
    local script=$1 shell
    shift
    shell=$(type -P bash) || fail_build 'Bash 4 or newer is required on PATH'
    [[ $shell == /* && -f $shell && -x $shell ]] &&
        "$shell" -c '(( BASH_VERSINFO[0] >= 4 ))' ||
        fail_build 'Bash 4 or newer is required on PATH'
    if (( BASH_VERSINFO[0] < 4 )); then exec "$shell" "$script" "$@"; fi
}
sha_file() { sha256sum <"$1" | cut -d' ' -f1; }
hash_store() (
    cd -- "$1"
    [[ -d std-store && ! -L std-store ]] || fail_build "Expected std-store at $PWD"
    local bad
    bad=$(find std-store ! -type d ! -type f -print -quit)
    [[ -z $bad ]] || fail_build "Unexpected standard store entry $bad"
    find std-store -type f -exec sha256sum {} + | sort | sha256sum | cut -d' ' -f1
)
checked_compiler() {
    local root
    [[ -n $compiler_sha ]] || fail_build 'Unsupported Blood host'
    if (( $# == 0 )); then set -- "${BLOOD_DIR:-$blood_cache/blood-$BLOOD_REV}"; fi
    root=$(cd -- "$1" && pwd -P) || return 1
    [[ -f $root/blood && -x $root/blood && ! -L $root/blood ]] || fail_build "Expected Blood in $root"
    [[ $(sha_file "$root/blood") == "$compiler_sha" ]] || fail_build "Expected Blood $BLOOD_REV"
    [[ $(hash_store "$root") == "$store_sha" ]] || fail_build 'Wrong Blood standard store'
    printf '%s\n' "$root"
}
select_compiler() {
    local exe location
    [[ ${BLOOD_TOOLCHAIN:-local} == local && ${BLOOD_TOOLCHAIN_AUTO:-0} == 0 && -z ${BLOOD_STD_SNAPSHOT:-} ]] ||
        fail_build 'Use the pinned local compiler with automatic toolchain selection disabled'
    exe=$(type -P blood) || fail_build "Blood $BLOOD_REV required on PATH"
    location=$(checked_compiler "$(dirname -- "$exe")") || return 1
    if [[ -n ${BLOOD_STD_STORE:-} ]]; then
        [[ $(cd -- "$BLOOD_STD_STORE" && pwd -P) == "$location/std-store" ]] || fail_build 'Mismatched Blood compiler and store'
    fi
    compiler=$location/blood
    export BLOOD_TOOLCHAIN=local BLOOD_TOOLCHAIN_AUTO=0 BLOOD_CALLS=off BLOOD_STD_STORE="$location/std-store"
    unset BLOOD_DB BLOOD_STD_SNAPSHOT BLOOD_PKG_CACHE
}
checked_lean() {
    local exe=${1:-} version
    if [[ ! $exe ]]; then exe=$(ELAN_TOOLCHAIN=leanprover/lean4:v4.37.1 elan which lean) || return 1; fi
    [[ $exe == /* && -f $exe && -x $exe ]] || fail_build 'Expected an absolute path to a Lean executable'
    version=$(bounded_child 15 "$exe" --version) || return 1
    [[ $version == 'Lean (version 4.37.1,'* ]] || fail_build "Expected Lean 4.37.1, found $version"
    printf '%s\n' "$exe"
}
driver_destination() {
    local path=${1:-} parent=.
    if [[ $path == */* ]]; then parent=${path%/*}; parent=${parent:-/}; fi
    [[ -n $path && $path != */ && ! -d $path && ! -L $path && -d $parent ]] ||
        fail_build "Expected a driver file path, got '$path'"
    parent=$(cd -- "$parent" && pwd -P) || return 1
    printf '%s/%s\n' "${parent%/}" "${path##*/}"
}
# A driver and its destination share a filesystem. Recheck the final name
# after compilation so an existing directory cannot absorb the new binary.
driver_publish() {
    local dst
    dst=$(driver_destination "$2") || return 1
    chmod 700 "$1"
    mv -f -- "$1" "$dst"
}
# Each coordinator reserves time for its own EXIT cleanup. Give descendants
# a shorter grace even when a timeout wraps another timeout or a worker pool.
# Budgets are in tenths of a second, independent of the command deadline.
cleanup_budget() {
    local ticks=${RB_CLEANUP_TICKS:-} cap=$1
    case $ticks in ''|*[!0-9]*|0*|????*) ticks=$cap ;; esac
    if ((ticks>cap)); then ticks=$cap; fi
    printf '%d\n' "$ticks"
}
child_budget() {
    if (($1>40)); then echo "$(($1-20))"
    elif (($1>1)); then echo "$(($1/2))"
    else echo 1
    fi
}
stop_group() {
    local group=$1 limit=$2 tick
    kill -TERM -- "-$group" 2>/dev/null || return 0
    kill -CONT -- "-$group" 2>/dev/null || :
    for ((tick=0;tick<limit;tick++)); do
        kill -0 -- "-$group" 2>/dev/null || return 0
        sleep .1 || break
    done
    kill -KILL -- "-$group" 2>/dev/null || :
}
# A timeout must signal the entire command, including a shell's current
# foreground job. Wait in a separate supervisor that can forward cancellation
# even when called from another supervised group. Preserve redirected stdin.
bounded() {
    local ticks grace timer monitor='' pending='' status=0 old_hup old_int old_term monitor_mode=$-
    ticks=$(cleanup_budget 90)
    grace=$(child_budget "$ticks")
    timer=$(type -P timeout || type -P gtimeout) || fail_build 'Install GNU timeout or gtimeout for bounded builds'
    old_hup=$(trap -p HUP); old_int=$(trap -p INT); old_term=$(trap -p TERM)
    trap 'pending=129' HUP
    trap 'pending=130' INT
    trap 'pending=143' TERM
    if [[ $pending ]]; then exit "$pending"; fi
    set -m
    RB_CLEANUP_TICKS=$grace "$timer" --kill-after="$((ticks/10)).$((ticks%10))" "$@" <&0 &
    monitor=$!
    if [[ $monitor_mode != *m* ]]; then set +m; fi
    if [[ ! $pending ]]; then wait "$monitor" 2>/dev/null || status=$?; fi
    if [[ $pending || $status != 0 ]]; then
        trap '' HUP INT TERM
        stop_group "$monitor" "$ticks"
        if [[ $pending ]]; then wait "$monitor" 2>/dev/null || :; exit "$pending"; fi
    fi
    if [[ $old_hup ]]; then eval "$old_hup"; else trap - HUP; fi
    if [[ $old_int ]]; then eval "$old_int"; else trap - INT; fi
    if [[ $old_term ]]; then eval "$old_term"; else trap - TERM; fi
    # A monitor trap can still fire while the caller's traps are restored.
    if [[ $pending ]]; then exit "$pending"; fi
    return "$status"
}
# For callers already inside a disposable shell (including command substitution).
# Own the monitor here so the waiting shell cannot die ahead of its cleanup.
bounded_child() {
    local ticks grace
    ticks=$(cleanup_budget 90)
    grace=$(child_budget "$ticks")
    local timer monitor='' pending='' status=0
    timer=$(type -P timeout || type -P gtimeout) || fail_build 'Install GNU timeout or gtimeout for bounded builds'
    trap 'pending=129' HUP
    trap 'pending=130' INT
    trap 'pending=143' TERM
    if [[ $pending ]]; then exit "$pending"; fi
    set -m
    RB_CLEANUP_TICKS=$grace "$timer" --kill-after="$((ticks/10)).$((ticks%10))" "$@" <&0 &
    monitor=$!
    set +m
    if [[ ! $pending ]]; then wait "$monitor" 2>/dev/null || status=$?; fi
    if [[ $pending || $status != 0 ]]; then
        trap '' HUP INT TERM
        stop_group "$monitor" "$ticks"
        if [[ $pending ]]; then wait "$monitor" 2>/dev/null || :; exit "$pending"; fi
    else
        # With the monitor reaped, new signals can exit immediately. Honor
        # any signal recorded by the previous traps during the handoff.
        trap 'exit 129' HUP
        trap 'exit 130' INT
        trap 'exit 143' TERM
    fi
    exit "${pending:-$status}"
}
# The wrapper owns its child's process group. Forward signals to all
# foreground stages, then let the child finish cleanup before removing files.
release_interrupt() {
    release_pending=$1
    if [[ -n $release_pid ]]; then
        trap '' HUP INT TERM
        stop_group "$release_pid" "$release_ticks"
        wait "$release_pid" 2>/dev/null || :
        exit "$release_pending"
    fi
}
release_child() {
    local release_pid='' release_pending='' release_ticks grace
    release_ticks=$(cleanup_budget 150)
    grace=$(child_budget "$release_ticks")
    trap 'release_interrupt 129' HUP
    trap 'release_interrupt 130' INT
    trap 'release_interrupt 143' TERM
    # Monitor mode prevents Bash from starting the child with SIGINT
    # ignored. Its own traps govern any compiler groups it launches.
    if [[ $release_pending ]]; then exit "$release_pending"; fi
    set -m
    RB_CLEANUP_TICKS=$grace RB_RELEASE_CHILD=1 "$@" </dev/null &
    release_pid=$!
    set +m
    if [[ -n $release_pending ]]; then release_interrupt "$release_pending"; fi
    local status=0
    wait "$release_pid" || status=$?
    trap '' HUP INT TERM
    if ((status!=0)); then stop_group "$release_pid" "$release_ticks"; fi
    release_pid=''
    exit "$status"
}
# Parallel build loops opt in to worker supervision. Each
# owning script calls workers_cancel in its EXIT trap before deleting files.
workers_init() {
    unset RB_BUILD_WORKER
    worker_ticks=$(cleanup_budget 45)
    worker_grace=$(child_budget "$worker_ticks")
    worker_pids=()
    worker_launching=0
    worker_pending=0
    trap 'workers_interrupt 129' HUP
    trap 'workers_interrupt 130' INT
    trap 'workers_interrupt 143' TERM
}
workers_interrupt() {
    # Let the parent record $! even if interrupted just after fork.
    worker_pending=$1
    if ((worker_launching==0)); then
        trap '' HUP INT TERM
        exit "$worker_pending"
    fi
}
worker_start() {
    local scratch=$1 monitor=0
    shift
    worker_launching=1
    if [[ $- == *m* ]]; then monitor=1; else set -m; fi
    (
        set +m
        trap - EXIT HUP INT TERM
        export TMPDIR="$scratch" RB_BUILD_WORKER=1 RB_CLEANUP_TICKS=$worker_grace
        "$@"
    ) </dev/null &
    worker_pids+=("$!")
    if ((monitor==0)); then set +m; fi
    worker_launching=0
    if ((worker_pending)); then workers_interrupt "$worker_pending"; fi
}
workers_wait() {
    local pid i
    for i in ${worker_pids[@]+"${!worker_pids[@]}"}; do
        pid=${worker_pids[i]}
        # A failure leaves this group and its peers tracked for EXIT.
        wait "$pid" || return 1
        unset 'worker_pids[i]'
    done
    worker_pids=()
}
workers_cancel() {
    trap '' HUP INT TERM
    local pid tick active limit=${worker_ticks:-0}
    for pid in ${worker_pids[@]+"${worker_pids[@]}"}; do
        kill -TERM -- "-$pid" 2>/dev/null || :
        kill -CONT -- "-$pid" 2>/dev/null || :
    done
    # A leader can exit before its compiler or linker. Probe the group
    # through the grace period and reap only the recorded direct children.
    for ((tick=0;tick<limit;tick++)); do
        active=0
        for pid in ${worker_pids[@]+"${worker_pids[@]}"}; do
            if kill -0 -- "-$pid" 2>/dev/null; then active=1; break; fi
        done
        if ((active==0)); then break; fi
        sleep 0.1 || break
    done
    for pid in ${worker_pids[@]+"${worker_pids[@]}"}; do
        kill -KILL -- "-$pid" 2>/dev/null || :
        wait "$pid" 2>/dev/null || :
    done
    worker_pids=()
}
# Literal replacement in disposable source files. Reject duplicate anchors
# and binary input. Reading to EOF preserves the final newline.
replace_once() {
    local file=$1 before=$2 after=$3 source rest
    if IFS= read -r -d '' source <"$file"; then fail_build "NUL in $file"; fi
    [[ $source == *"$before"* ]] || fail_build "Missing anchor in $file"
    rest=${source#*"$before"}
    [[ $rest != *"$before"* ]] || fail_build "Ambiguous anchor in $file"
    printf '%s%s%s' "${source%%"$before"*}" "$after" "$rest" >"$file"
}
if [[ ${BASH_SOURCE[0]} == "$0" ]]; then
    checked_compiler
fi
