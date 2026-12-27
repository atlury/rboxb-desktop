#!/bin/bash
# Start the existing peers on real AF_UNIX streams with per-role descriptor sets.
set -euo pipefail
suite=$(cd "$(dirname "$0")" && pwd -P)
source "$suite/../toolchain.sh"
if [[ $1 != --attached ]]; then
    select_compiler
    umask 077
    work=$(mktemp -d)
    trap 'rm -rf -- "$work"' EXIT
    export RBD_PEERS="$suite/peers.sh" mode=$1 peer=$2 work
    cp "$suite"/peers/*.blood "$work/"
    (cd "$work" && bounded 120 "$compiler" build --release --opt z -o "$work/pairs")
    if [[ $mode == bad ]]; then
        for label in truncated_len huge_len bad_ct_len garbage_1088; do
            export label
            case $label in
                truncated_len) printf '\004\000' ;;
                huge_len) printf '\377\377\377\377' ;;
                bad_ct_len) printf '\040\0\0\0'; head -c 32 /dev/zero | tr '\000' '\252' ;;
                garbage_1088) printf '\100\004\0\0'
                    for ((n=0;n<1088;n++)); do printf "\\$(printf '%03o' "$((n*37&255))")"; done ;;
            esac >"$work/input"
            bounded 15 "$work/pairs" bad
        done
    else
        bounded 35 "$work/pairs" "$mode"
    fi
    exit
fi
running=()
cleanup() {
    local pid
    for pid in "${running[@]}"; do kill "$pid" 2>/dev/null || :; done
}
trap cleanup EXIT
check_peer() {
    local pid=$1 role=$2 key
    shift 2
    if ! wait "$pid"; then cat "$work/$role" >&2; exit 1; fi
    for key do grep -Fq -- "$key" "$work/$role"; done
}
if [[ $mode == mp ]]; then
    timeout 30 "$peer" daemon 3 5 7 4>&- 6>&- 2>"$work/daemon" & running+=("$!")
    timeout 30 "$peer" client 4 7 3>&- 5>&- 6>&- 2>"$work/client" & running+=("$!")
    timeout 30 "$peer" agent 6 3>&- 4>&- 5>&- 7>&- 2>"$work/agent" & running+=("$!")
    exec 3>&- 4>&- 5>&- 6>&- 7>&-
    check_peer "${running[0]}" daemon peercred=ok fb_crc=ok reorder_diff=ok taint_json=ok half_open=ok frame_epoch=2
    check_peer "${running[1]}" client fb=32x16 sealed=ok clicked=Save
    check_peer "${running[2]}" agent checks=6/6 taint_json=ok rbp2_v2=ok
    printf 'MP 3-PROC DESKTOP OK: %s | %s | %s\n' "$(cat "$work/daemon")" "$(cat "$work/client")" "$(cat "$work/agent")"
elif [[ $mode == pair || $mode == bad ]]; then
    limit=30
    if [[ $mode == bad ]]; then limit=10; fi
    timeout "$limit" "$peer" server <&3 >&3 3>&- 4>&- 2>"$work/server" & running+=("$!")
    if [[ $mode == pair ]]; then
        timeout 30 "$peer" client <&4 >&4 3>&- 4>&- 2>"$work/client" & running+=("$!")
        exec 3>&- 4>&-
        check_peer "${running[0]}" server mlkem768=ok rbp2_v2=ok replay_rejected=ok tamper_rejected=ok
        check_peer "${running[1]}" client roundtrip=4/4 rbp2_v2=ok
        printf 'AF_UNIX 2-PROC IPC OK: %s | %s\n' "$(cat "$work/server")" "$(cat "$work/client")"
    else
        exec 3>&-
        head -c 1188 <&4 >"$work/header"
        [[ $(wc -c <"$work/header") == 1188 ]]
        cat "$work/input" >&4
        exec 4>&-
        rc=0
        wait "${running[0]}" || rc=$?
        ((rc>0 && rc<124)) || fail_build "Unexpected peer status for $label ($rc)"
    fi
else exit 2
fi
trap - EXIT
