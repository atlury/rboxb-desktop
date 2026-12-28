#!/bin/bash
# Shared descriptor setup for the two IPC suites and the malformed wire cases.
set -euo pipefail
suite=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)
source "$suite/../toolchain.sh"

prepare_peers() {
    select_compiler
    umask 077
    work=$(mktemp -d)
    trap 'trap "" HUP INT TERM; rm -rf -- "$work"' EXIT
    trap "exit 1" HUP INT TERM
    export mode=$1 peer=$2 work
    cp "$suite"/peers/*.blood "$work/"
    (cd "$work" && bounded_child 120 "$compiler" build --release --opt z -o "$work/pairs")
}
cleanup_peers() {
    local pid
    for pid in ${running[@]+"${running[@]}"}; do
        kill "$pid" 2>/dev/null || :
        wait "$pid" 2>/dev/null || :
    done
}
attached_peers() {
    [[ ${mode:-} == "$1" && -n ${peer:-} && -d ${work:-} && -O $work ]]
    running=()
    trap 'trap "" HUP INT TERM; cleanup_peers' EXIT
    trap "exit 1" HUP INT TERM
}
wait_peers() {
    local role i=0 code failed=0
    for role do
        code=0; wait "${running[i]}" || code=$?
        unset 'running[i]'
        if ((code!=0)); then
            printf 'IPC %s exited %d\n' "$role" "$code" >&2
            failed=1
        fi
        i=$((i+1))
    done
    trap - EXIT
    if ((failed)); then
        for role do cat "$work/$role" >&2; done
        exit 1
    fi
}
peer_markers() {
    local role=$1 key
    shift
    for key do
        if ! grep -Fq -- "$key" "$work/$role"; then
            cat "$work/$role" >&2
            fail_build "Missing $role marker $key"
        fi
    done
}
if [[ ${BASH_SOURCE[0]} != "$0" ]]; then return 0; fi

# The four rejected wire inputs are part of the window manager fuzz suite.
case ${1:-} in
    pair) exec bash "$suite/pqc_ipc_test.sh" "${@:2}" ;;
    mp) exec bash "$suite/rbd_mp_desktop_test.sh" "${@:2}" ;;
    bad)
        [[ $# == 2 ]]
        prepare_peers bad "$2"
        for label in truncated_len huge_len bad_ct_len garbage_1088; do
            export label
            case $label in
                truncated_len) printf '\004\000' ;;
                huge_len) printf '\377\377\377\377' ;;
                bad_ct_len) printf '\040\0\0\0'; head -c 32 /dev/zero | tr '\000' '\252' ;;
                garbage_1088) printf '\100\004\0\0'
                    for ((n=0;n<1088;n++)); do printf "\\$(printf '%03o' "$((n*37&255))")"; done ;;
            esac >"$work/input"
            bounded 15 "$work/pairs" bad "$suite/peers.sh"
        done
        ;;
    --attached)
        attached_peers bad
        timeout 10 "$peer" server <&3 >&3 3>&- 4>&- 2>"$work/server" & running+=("$!")
        exec 3>&-
        head -c 1188 <&4 >"$work/header"
        [[ $(wc -c <"$work/header") == 1188 ]]
        cat "$work/input" >&4
        exec 4>&-
        rc=0; wait "${running[0]}" || rc=$?
        trap - EXIT
        ((rc>0 && rc<124)) || fail_build "Unexpected peer status for $label ($rc)"
        ;;
    *) exit 2 ;;
esac
