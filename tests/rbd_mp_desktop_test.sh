#!/bin/bash
# The daemon, desktop client and agent get distinct descriptor sets. Only
# the first two inherit the shared memfd, which the desktop client seals.
source "$(dirname "$0")/peers.sh"
[[ $# == 1 ]] || fail_build "Usage: $0 DESKTOP_PEER"
if [[ $1 != --attached ]]; then
    prepare_peers mp "$1"
    # Occupy the launcher's target slots. The fixture must remap its own FDs.
    bounded 35 "$work/pairs" mp "$suite/rbd_mp_desktop_test.sh" 3</dev/null 4</dev/null 5</dev/null 6</dev/null 7</dev/null
    exit
fi
attached_peers mp
timeout 30 "$peer" daemon 3 5 7 4>&- 6>&- 2>"$work/daemon" & running+=("$!")
timeout 30 "$peer" client 4 7 3>&- 5>&- 6>&- 2>"$work/client" & running+=("$!")
timeout 30 "$peer" agent 6 3>&- 4>&- 5>&- 7>&- 2>"$work/agent" & running+=("$!")
exec 3>&- 4>&- 5>&- 6>&- 7>&-
wait_peers daemon client agent
peer_markers daemon peercred=ok fb_crc=ok reorder_diff=ok taint_json=ok half_open=ok frame_epoch=2
peer_markers client fb=32x16 sealed=ok clicked=Save
peer_markers agent checks=6/6 taint_json=ok rbp2_v2=ok
printf 'MP 3-PROC DESKTOP OK: %s | %s | %s\n' "$(cat "$work/daemon")" "$(cat "$work/client")" "$(cat "$work/agent")"
