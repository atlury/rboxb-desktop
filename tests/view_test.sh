#!/bin/bash
source "$(dirname "$0")/desktop_io.sh"
source "$test_dir/../platform/hex.sh"
scratch
rect() {
    local edge=${2:-2}
    byte "$1"
    le32 1048576; le32 1048576; le32 "$((1048576+edge))"; le32 "$((1048576+edge))"
    le32 0; le16 2; le16 2; printf '\013\026\041\377'; zeroes 6
}
gate() (
    cd "$work"
    printf 'RBV1\002\000\002\000' >start
    { cat start; rect 1; byte 0; } >valid
    { cat start; rect 10; rect 12; byte 0; } >shell
    { printf RBS1; block shell; le32 "$(length valid)"; } >desk
    cat desk valid >both
    printf '\013\026\041\377%.0s' 1 2 3 4 >expected
    # Keep launch failures distinct from rendering a short frame. Allow
    # for the OS to validate the newly linked viewer on its first launch.
    timed 15 "$viewer" <valid >frame
    cmp frame expected
    timed 3 "$viewer" <both >frame
    cmp frame expected
    # BSD head rejects a zero byte count. Exercise the empty prefix explicitly.
    : >invalid
    bad_view 3 invalid
    count=1
    for ((i=1;i<44;i++)); do head -c "$i" valid >invalid; bad_view 3 invalid; count=$((count+1)); done
    { cat valid; printf x; } >invalid; bad_view 3 invalid
    { head -c 43 valid; printf x; } >invalid; bad_view 3 invalid
    { printf RBV2; tail -c +5 valid; } >invalid; bad_view 3 invalid
    { cat start; rect 12; byte 0; } >invalid; bad_view 3 invalid
    { printf 'RBV1\377\377'; tail -c +7 valid; } >invalid; bad_view 3 invalid
    { cat start; rect 99; byte 0; } >invalid; bad_view 3 invalid
    bad_view 3 desk
    { cat desk; head -c 43 valid; } >invalid; bad_view 3 invalid
    cat desk desk valid >invalid; bad_view 3 invalid
    { head -c 43 valid; rect 1 8192; byte 0; } >invalid; bad_view 3 invalid
    zeroes 1048577 >invalid; bad_view 3 invalid
    cp both invalid
    le16 1 | dd of=invalid bs=1 seek=$((8+8+35+21)) conv=notrunc 2>/dev/null
    bad_view 3 invalid
    printf 'Independent window and desktop replay passed. Rejected %d incomplete or invalid inputs without output.\n' "$((count+12))"
)
tree() {
    send 'ui tree'
    until_row '{'
    version=$("$RBD_HOST" ui "$mode" "$name" "$app" "${1:-tree}" <<<"$line")
}
emit_view() {
    local payload=$work/frame
    if [[ $fmt == rgba ]]; then
        digest_bytes "$payload" >"$work/hash"
        payload=$work/hash
    fi
    printf '%s %s %s %s %s\n' "$fmt" "$1" "$w" "$h" "$(length "$payload")"
    cat "$payload"
}
shot() {
    local cached=${2:-} who tag n extra
    if [[ -n $cached ]]; then send "scene $cached"; else send scene; fi
    until_row 'scene '
    read -r tag fmt who version x y w h n extra <<<"$line"
    [[ $who == "$app" && $fmt == "$expected" && -z $extra ]]
    if [[ -n $cached ]]; then [[ $version == "$cached" && $n == 0 ]]; return; fi
    ((n>0))
    "$RBD_HOST" exact "$n" <&6 >"$work/frame"
    [[ $(length "$work/frame") == "$n" ]]
    if [[ $fmt == rgba ]]; then
        ((n==w*h*4))
    else
        ((n<=131072))
        { printf RBV1; le16 "$w"; le16 "$h"; } >"$work/header"
        head -c 8 "$work/frame" | cmp - "$work/header"
    fi
    emit_view "$1"
}
capture() {
    local mode=$1 expected=rbv1 screen=rbs1 app name version old ticket w h x y ox oy n fmt tag key check spec i
    if [[ $mode == --headless ]]; then expected=rgba; screen=rgba; fi
    export RBD_TEST_PIXELS=1
    start_desktop
    initial_frames
    if [[ ${2:-} == defaults ]]; then
        for ((app=1;app<=27;app++)); do
            name=${apps[app]}
            send "open $name"
            if ((app>4)); then until_row "frame $app "; fi
            tree
            shot "app$app"
            send close
            until_row "closed $app"
        done
        { printf 'P6\n320 180\n255\n'; zeroes 172800; } >"$home/notes/Capture.ppm"
        chmod 600 "$home/notes/Capture.ppm"
        send 'open Viewer'
        until_row 'frame 19 2'
        send scene
        until_row refused
        finish_desktop
        return
    fi
    send deskbar screen
    until_row 'screen '
    read -r tag fmt n extra <<<"$line"
    [[ $fmt == "$screen" && -z $extra ]]
    "$RBD_HOST" exact "$n" <&6 >"$work/frame"
    [[ $(length "$work/frame") == "$n" ]]
    w=1280; h=800; emit_view desktop
    app=4; name=DeskCalc
    send deskbar 'open DeskCalc' 'keyboard tree'
    until_row 'keyboard '
    [[ $line == 'keyboard window 4 DeskCalc' ]]
    until_row end
    shot start
    ox=$x; oy=$y; old=$version
    shot '' "$old"
    [[ $x == "$ox" && $y == "$oy" ]]
    send 'mouse tree'
    until_row 'ticket '
    read -r tag ticket extra <<<"$line"
    send "drag $ticket Titlebar -23 17"
    until_row moved
    shot '' "$old"
    ((x==ox-23 && y==oy+17))
    for key in 0 . 1 + 0 . 2 =; do
        tree "$key"
        send "click $version $key"
        until_row 'frame 4 '
    done
    send "click $old 9"
    until_row refused
    tree result
    shot result
    send 'resize 12 8'
    until_row 'frame 4 '
    shot resize
    for spec in '2 StyledEdit' '3 Terminal' '6 Calendar' '23 To-Do' '24 Updates' '7 Activity' '27 Disk Usage'; do
        read -r app name <<<"$spec"
        send "open $name"
        if ((app>4)); then until_row "frame $app "; fi
        check=tree
        case $app in 6) check=calendar ;; 24) check=updates ;; esac
        tree "$check"
        if ((app==2)); then
            if [[ $mode == --virtual ]]; then
                send "type $old text wrong-target"
                until_row refused
                send "type $version text Hello"
            else send 'text Hello'; fi
            until_row 'frame 2 '
            if [[ $mode == --virtual ]]; then
                send "type $version key enter"
                until_row refused
                tree private
            fi
        elif ((app==7)); then
            for key in pause refresh refresh refresh refresh refresh refresh refresh refresh; do
                send "$key"; until_row 'frame 7 '
            done
        fi
        shot "${name// /_}"
    done
    finish_desktop
}
check_views() {
    local fmt tag w h n extra matched count=0 defaults=0 i
    mkdir "$work/hashes" "$work/seen" "$work/defaults"
    while read -r fmt tag w h n extra; do
        [[ $tag =~ ^[A-Za-z0-9_-]+$ && "$w $h $n" =~ ^[0-9]+\ [0-9]+\ [0-9]+$ && -z $extra ]]
        "$RBD_HOST" exact "$n" >"$work/data"
        [[ $(length "$work/data") == "$n" ]]
        if [[ $fmt == rgba ]]; then
            cp "$work/data" "$work/hashes/$tag"
            continue
        fi
        [[ $fmt == rbv1 || $fmt == rbs1 ]]
        timed 5 "$viewer" <"$work/data" >"$work/pixels"
        (($(length "$work/pixels")==4*w*h))
        if [[ $tag == app* ]]; then
            [[ ${tag#app} =~ ^[1-9][0-9]?$ ]] && ((${tag#app}<=27))
            : >"$work/defaults/$tag"
            defaults=1
            continue
        fi
        digest_bytes "$work/pixels" >"$work/actual"
        matched=exact
        if ! cmp -s "$work/actual" "$work/hashes/$tag"; then matched='live data differs'; fi
        printf '%s %d vs %d %s\n' "$tag" "$n" "$(length "$work/pixels")" "$matched"
        [[ $matched == exact || $tag == Activity || $tag == Disk_Usage || $tag == Calendar ]]
        if [[ ! -f "$work/seen/$tag" ]]; then count=$((count+1)); fi
        : >"$work/seen/$tag"
    done
    [[ $count == 11 ]]
    diff <(ls -1 "$work/seen") <(ls -1 "$work/hashes")
    if ((defaults)); then
        for ((i=1;i<=27;i++)); do [[ -f "$work/defaults/app$i" ]]; done
        echo 'All 27 default client views replayed'
    fi
}
case $1 in
    --capture)
        [[ $EUID != 0 ]]
        use_host
        if [[ ${RBD_CAPTURE_BOUND:-} != 1 ]]; then export RBD_CAPTURE_BOUND=1; timed 80 bash "$0" "$@"; exit; fi
        binary=$(absolute "$2")
        home=$work
        mkdir -m 700 "$home/notes"
        capture --headless
        capture --virtual
        if [[ $# == 3 ]]; then read_apps "$3"; capture --virtual defaults; fi ;;
    --check) use_host; viewer=$(absolute "$2"); check_views ;;
    --gate) viewer=$(absolute "$2"); gate ;;
    *) exit 2 ;;
esac
