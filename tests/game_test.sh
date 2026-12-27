#!/bin/bash
source "$(dirname "$0")/desktop_io.sh"
[[ $UID != 0 ]]
use_host
scratch
mkdir -m 700 "$work/notes"
"$RBD_HOST" game-test "$(absolute "$1")" "$work"
echo 'Game capture, release, click, cancel, slot alternation, release epochs, desktop damage and isolated replay refusal OK'
