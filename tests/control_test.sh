#!/bin/bash
source "$(dirname "$0")/desktop_io.sh"
[[ $EUID != 0 ]]
use_host
if [[ ${1:-} != --timed ]]; then timed 80 bash "$0" --timed "$@"; exit; fi
shift
binary=$(absolute "$1")
read_apps "$2"
scratch
for mode in --headless --virtual; do
    home=$work/$mode
    mkdir -m 700 "$home" "$home/notes"
    start_desktop
    initial_frames
    : >"$work/roles"
    total=0
    for ((wid=1;wid<=27;wid++)); do
        name=${apps[wid]}
        send "open $name"
        if ((wid>4)); then until_row "frame $wid "; fi
        send 'ui tree'
        until_row '{'
        audit=$("$RBD_HOST" ui "$mode" "$name" "$wid" audit <<<"$line")
        read -r ticket generation count roles <<<"$audit"
        total=$((total+count))
        printf '%s\n' $roles >"$work/current"
        cat "$work/current" >>"$work/roles"
        if [[ $name == Updates ]]; then
            send "click $ticket Update"
            until_row refused
        fi
        send 'keyboard tree'
        until_row 'keyboard '
        [[ $line == "keyboard window $wid $name" ]]
        until_row end
        send 'mouse tree'
        until_row 'mouse '
        read -r tag mx my held rest <<<"$line"
        [[ $held == 0 && -z $rest ]]
        until_row 'window '
        [[ $line == "window $wid $name" ]]
        for target in Titlebar Close Zoom ResizeSE; do
            until_row 'target '
            read -r tag x y w h label rest <<<"$line"
            [[ $label == "$target" && -z $rest && "$x $y $w $h" =~ ^[0-9]+\ [0-9]+\ [0-9]+\ [0-9]+$ ]]
            ((x>=0 && y>=0 && w>0 && h>0))
        done
        until_row 'ticket '
        [[ $line == "ticket $generation."* ]]
        until_row end
        printf '%s %s %d %s\n' "$mode" "$name" "$count" "$(sort -u "$work/current" | paste -sd, -)"
        send close
        until_row "closed $wid"
    done
    finish_desktop
    printf '%s 27 windows %d controls\n' "$mode" "$total"
    sort "$work/roles" | uniq -c
done
