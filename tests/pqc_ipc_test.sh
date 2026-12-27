#!/bin/bash
# 1–26. Two OS processes share an AF_UNIX byte stream over stdin and stdout.
source "$(dirname "$0")/peers.sh"
[[ $# == 1 ]] || fail_build "Usage: $0 WIRE_PEER"
if [[ $1 != --attached ]]; then
    prepare_peers pair "$1"
    bounded 35 "$work/pairs" pair "$suite/pqc_ipc_test.sh" 3</dev/null 4</dev/null
    exit
fi
attached_peers pair
timeout 30 "$peer" server <&3 >&3 3>&- 4>&- 2>"$work/server" & running+=("$!")
timeout 30 "$peer" client <&4 >&4 3>&- 4>&- 2>"$work/client" & running+=("$!")
# Release both parent copies so an early exit delivers EOF to the other side.
exec 3>&- 4>&-
wait_peers server client
peer_markers server mlkem768=ok rbp2_v2=ok replay_rejected=ok tamper_rejected=ok
peer_markers client roundtrip=4/4 rbp2_v2=ok
printf 'AF_UNIX 2-PROC IPC OK: %s | %s\n' "$(cat "$work/server")" "$(cat "$work/client")"
