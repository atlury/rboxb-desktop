#!/bin/bash
# Linux private session. No display or physical input is opened.
source "$(dirname "$0")/desktop_io.sh"
[[ $UID != 0 ]] || { echo 'Run as the desktop user' >&2; exit 1; }
binary=$(absolute "$1")
use_host
scratch
home=$work
notes=$work/notes
mkdir -m 700 "$notes"
mode=--headless
session_audit=yes
inherited=
while read -r key value; do
    if [[ $key == Seccomp_filters: ]]; then inherited=$value; fi
done </proc/self/status

# Keep a descriptor for each broker while exercising the client and its peers.
mkfifo "$work/pids" "$work/ack"
"$RBD_HOST" brokers <"$work/pids" >"$work/ack" &
watcher=$!
background=$watcher
exec 8>"$work/pids" 9<"$work/ack"
brokers=0
filtered() {
    local pid=$1 parent=$2 key value priv= sec= filters= ppid=
    while read -r key value; do
        case $key in
            NoNewPrivs:) priv=$value ;;
            Seccomp:) sec=$value ;;
            Seccomp_filters:) filters=$value ;;
            PPid:) ppid=$value ;;
        esac
    done <"/proc/$pid/status"
    [[ $priv == 1 && $sec == 2 && $ppid == "$parent" ]]
    if [[ -n $inherited ]]; then [[ -n $filters ]] && ((filters>inherited)) || exit 1; fi
}
service() {
    local pid=$1 absent=${2:-0} path rows child ack
    for path in /proc/[0-9]*/status; do
        # Short-lived helpers can exit between the glob and the status read.
        if ! { rows=$(<"$path"); } 2>/dev/null; then continue; fi
        [[ $'\n'$rows$'\n' == *$'\nPPid:\t'"$pid"$'\n'* && $'\n'$rows$'\n' == *$'\nName:\trbd-service\n'* ]] || continue
        [[ $absent == 0 ]] || { echo "Unexpected broker for $pid" >&2; exit 1; }
        child=${path#/proc/}; child=${child%/status}
        filtered "$child" "$pid"
        printf '%s\n' "$child" >&8
        IFS= read -r -t 6 ack <&9
        [[ $ack == ok ]]
        brokers=$((brokers+1))
        return
    done
    [[ $absent == 1 ]] || { echo "No filtered service for $pid" >&2; exit 1; }
}
expect() {
    local j
    for ((j=0;j<48;j++)); do
        read_row
        if [[ $line == "$1"* ]]; then return; fi
        [[ $line != 'closed '* ]] || { echo "$line while expecting $1" >&2; exit 1; }
    done
    echo "Missing $1" >&2
    exit 1
}
silent() {
    local rc
    sleep "$1"
    # Bash 3.2 read accepts only whole seconds. Poll before reading a line.
    while :; do
        rc=0
        "$RBD_HOST" stdin-ready <&6 || rc=$?
        if [[ $rc == 3 ]]; then break; fi
        [[ $rc == 0 ]]
        read_row
        [[ -n ${2:-} && $line != "$2"* ]] || { echo "Unexpected output $line" >&2; exit 1; }
    done
}
tray() {
    local key tag x y w h name hint
    send 'tray tree'
    expect tray
    [[ $line == tray ]]
    for key in temperature graphs usb notifications awake access; do
        read_row; read -r tag x y w h name hint <<<"$line"
        [[ $tag == button && $key == "$name" && -n $hint ]]
        ((w>=26 && h>=26))
        printf -v "tray_$key" '%s' "$hint"
        printf -v "point_$key" '%s %s' "$x" "$y"
    done
    read_row; [[ $line == end ]]
}
mouse() {
    local held=${1:-0} tag x y owner key l t w h name extra cx cy
    send 'mouse tree'
    expect 'mouse '
    read -r tag x y owner extra <<<"$line"
    [[ $owner == "$held" && -z $extra ]]
    pointer="$x $y"
    read_row; [[ $line == 'window 4 DeskCalc' ]]
    targets=
    for key in Titlebar Close Zoom ResizeSE; do
        read_row; read -r tag l t w h name extra <<<"$line"
        [[ $tag == target && $name == "$key" && -z $extra ]]
        cx=$((l+w/2)); cy=$((t+h/2))
        targets+="$key $cx $cy;"
        if [[ $key == Titlebar ]]; then tx=$cx; ty=$cy; fi
    done
    ticket=
    if [[ $held == 0 ]]; then expect 'ticket '; read -r tag ticket extra <<<"$line"; [[ -n $ticket ]]; fi
    read_row; [[ $line == end ]]
}
node() {
    local i
    for ((i=0;i<node_count;i++)); do
        if [[ ${labels[i]} == "$1" ]]; then nx=${left[i]}; ny=${top[i]}; return 0; fi
    done
    return 1
}
tree() {
    local tag x y w h name app=$1 version=$2
    send tree
    expect 'window '
    [[ $line == "window $app $version" ]]
    node_count=0; labels=(); left=(); top=()
    while :; do
        read_row
        if [[ $line == end ]]; then break; fi
        read -r tag x y w h name <<<"$line"
        [[ ( $tag == button || $tag == label ) && -n $name && "$x $y $w $h" =~ ^[0-9]+\ [0-9]+\ [0-9]+\ [0-9]+$ ]]
        if node "$name"; then echo "Repeated node $name" >&2; exit 1; fi
        ((x>=0 && w>0 && x+w<=1280 && y>=0 && h>0 && y+h<=800))
        labels[node_count]=$name; left[node_count]=$x; top[node_count]=$y
        node_count=$((node_count+1))
    done
    ((node_count>=1 && node_count<=48))
    shift 2
    for name; do node "$name" || { echo "No $name in $app $version" >&2; exit 1; }; done
}
missing() { if node "$1"; then echo "Unexpected node $1" >&2; exit 1; fi; }
step() { send "$1"; expect "$2"; }
launch() { expect "launch $1 pid "; pid=${line##* }; [[ $pid =~ ^[1-9][0-9]*$ ]]; }
frames() {
    local client=$1 epoch=$2 cmd
    shift 2
    for cmd; do step "$cmd" "frame $client $epoch"; epoch=$((epoch+1)); done
}
clicks() {
    local client=$1 grant=$2 epoch=$3 key
    shift 3
    for key; do step "click $grant.$epoch $key" "frame $client $((epoch+1))"; epoch=$((epoch+1)); done
}
private_file() { [[ $(stat -c %a "$1") == 600 ]]; }
content() { printf '%s' "$2" | cmp - "$1"; }

start_desktop
expect 'nice '; echo "$line"
children=()
for i in 1 2 3 4; do
    launch "$i"
    for ((j=1;j<i;j++)); do [[ ${children[j]} != "$pid" ]]; done
    children[i]=$pid
done
mask=0
for i in 1 2 3 4; do
    expect 'frame '; read -r _ id rest <<<"$line"
    [[ $id =~ ^[1-4]$ ]]; mask=$((mask|(1<<id)))
done
[[ $mask == 30 ]]
for i in 1 2 3 4; do
    filtered "${children[i]}" "$desk"
    service "${children[i]}" "$((i==4))"
done

# Tray and Tracker
tray
[[ $tray_notifications == 'No alerts' ]]
send tray 'key right' 'key enter'
tray; [[ $tray_graphs == 'Hide live graphs' ]]
send 'key esc' deskbar 'tray tree'
expect 'tray hidden'
send 'tray usb' deskbar
tray; [[ $tray_graphs == 'Hide live graphs' ]]
for point in "$point_graphs" "$point_awake"; do send "pointer $point" down up; done
tray; [[ $tray_graphs == 'Show live graphs' ]]
tray; [[ $tray_awake == 'Dim after 10 min' ]]
send 'tray awake'
tray; [[ $tray_awake == 'Keep display awake' ]]
step 'tray graphs' 'damage 1097 41 182 165'
send deskbar 'tray tree'
expect 'tray hidden'
silent 2.2
send deskbar 'tray graphs'
echo 'Tray names, keyboard, hit boundaries, display idle mode and folded graph suspension OK'
send tray 'text leaked'
step 'click 1.2 /etc' refused
tree 1 1.2 /etc
send 'keyboard tree'
expect 'keyboard tray temperature'
expect end
send 'key esc'
step 'click 1.2 /etc' 'frame 1 3'
step 'click 1.2 /etc' refused
step 'key b' 'frame 1 4'
tree 1 1.4 Location
step 'go /usr/bin' 'frame 1 5'
tree 1 1.5 'select 2'
clicks 1 1 5 'select 2' Next
tree 1 1.7; missing 'select 1'
step 'text WHOAMI' 'frame 1 8'
tree 1 1.8 'select 1'; missing 'select 2'
clicks 1 1 8 'Clear filter'
tree 1 1.9 'select 2'
echo 'Four processes, kernel filters, named selection, paging, case-insensitive search and stale refusal OK'

step 'go /tmp' 'frame 1 10'
tree 1 1.10 'Location (attention)'
step 'go /usr' 'frame 1 11'
send 'open StyledEdit'
frames 2 3 'text Preserve me' close
tree 2 2.4 'Note (attention)'
tray; [[ $tray_notifications == 'Go to next alert' ]]
send 'workspace 3' 'tray notifications'
tree 2 2.4 'Note (attention)'
clicks 2 2 4 Save
tray; [[ $tray_notifications == 'No alerts' ]]
note=$notes/Note.txt
content "$note" 'Preserve me'; private_file "$note"
step close 'closed 2'
send 'open StyledEdit'
launch 2; new=$pid
[[ $new != "${children[2]}" ]]
expect 'frame 2 2'
step 'click 2.2 Save' refused
frames 2 3 'text !' save
content "$note" 'Preserve me!'
frames 2 5 'key enter' 'text second' 'key home' 'key up' 'key end' 'text X'
clicks 2 5 10 Undo
tree 2 5.11 Redo
clicks 2 5 11 Redo
frames 2 13 save
content "$note" $'Preserve me!X\nsecond'
frames 2 14 'key backspace' 'key down' 'key backspace' 'key backspace' 'key backspace' \
    'key backspace' 'key backspace' 'key backspace' 'key backspace' save
content "$note" 'Preserve me!'
frames 2 24 'text !' undo
tree 2 5.25 Note
echo 'Dirty close refusal, private save, reopen, cursor movement and undo/redo OK'

kill -STOP "$new"
for ((j=0;j<100;j++)); do grep -q $'State:\tT' "/proc/$new/status" && break; sleep .01; done
((j<100))
send 'open DeskCalc'
tree 4 4.2 7
ax=$nx; ay=$ny
old_labels=("${labels[@]}"); old_left=("${left[@]}"); old_top=("${top[@]}")
mouse
first_pointer=$pointer; first_targets=$targets; x=$tx; y=$ty
step "drag $ticket Titlebar -54 27" moved
step "drag $ticket Titlebar -54 27" refused
mouse; shifted=$targets
[[ $pointer == "$first_pointer" ]]
((tx==x-54 && ty==y+27))
send 'pointer 12 30'
step "drag $ticket Titlebar 54 -27" refused
mouse
step "drag $ticket Close 10 10" refused
send "pointer $((x-54)) $((y+27))" down 'pointer 193 200'
mouse 4; ((tx==193 && ty==200))
tree 4 4.2 7; ((nx==ax+193-x && ny==ay+200-y))
send cancel
mouse; [[ $targets == "$shifted" ]]
send "pointer $((x-54)) $((y+27))" down "pointer $x $y" up
mouse; [[ $targets == "$first_targets" ]]
tree 4 4.2
[[ $node_count == "${#old_labels[@]}" ]]
for ((j=0;j<node_count;j++)); do
    node "${old_labels[j]}"
    [[ $nx == "${old_left[j]}" && $ny == "${old_top[j]}" ]]
done
echo 'Live drag, named movement, replay, human takeover and cancel OK'
keys='789()456*/123+-0.<=C'
for ((j=0;j<${#keys};j++)); do
    node "${keys:j:1}"; x=$nx; y=$ny
    node "${keys:j%5:1}"; [[ $nx == "$x" ]]
    node "${keys:j/5*5:1}"; [[ $ny == "$y" ]]
done
clicks 4 4 2 7 + 5 =
expect 'damage '; [[ $line != 'damage 0 0 1280 800' ]]
send 'move left'
tree 4 4.6 7; bx=$nx; by=$ny; ((ax-bx==48))
grep -q $'State:\tT' "/proc/$new/status"
kill -KILL "$new"
expect 'closed 2'
step 'open StyledEdit' 'frame 2 2'
tree 2 6.2 Note
echo 'Stopped peer, calculator input, partial update, movement, crash, relaunch OK'

send 'open Terminal'
epoch=2
for tool in uname date uptime id whoami; do
    tree 3 "3.$epoch" "$tool"
    clicks 3 3 "$epoch" "$tool"
    epoch=$((epoch+1)); tree 3 "3.$epoch" Command
done
frames 3 8 'key up' 'key enter'
tree 3 3.9 Command
frames 3 10 'run unknown'
tree 3 3.10 'Command (attention)'
step 'click ' refused
step 'scene ' refused
step 'drag ' refused
send palette
step 'click 3.9 Command' refused
send 'key 4'
tree 4 4.6 Expression
printf -v long '%097d' 0; send "${long//0/x}open Terminal"
tree 4 4.6 Expression
silent .3
send "pointer $((bx+4)) $((by+4))" down up
expect 'frame 4 7'
epoch=8
for cmd in max restore 'snap l' restore 'resize 30 16'; do
    frames 4 "$epoch" "$cmd"
    tree 4 "4.$epoch" Expression
    epoch=$((epoch+1))
done
send 'open StyledEdit' palette 'key C' 'key a' 'key l' 'key c' 'key enter'
tree 4 4.12 Expression
for point in '1279 0' '1210 125'; do send "pointer $point" down up; done
tree 4 4.12 Expression
send deskbar 'pointer 680 29' down 'pointer 1210 125' up
tree 2 6.2 Note
send 'workspace 2'
tree 4 4.12 Expression
frames 4 13 'key esc' 'text 1/0' 'key enter'
tree 4 4.15 'Expression (attention)'
# Keep one resize pending while that renderer cannot answer.
kill -STOP "${children[4]}"
trap 'trap "" HUP INT TERM; kill -CONT "${children[4]}" 2>/dev/null || :; cleanup_test' EXIT
trap 'exit 1' HUP INT TERM
mouse
step "drag $ticket ResizeSE -16 -8" moved
send 'resize 12 8' tree
expect refused
kill -CONT "${children[4]}"
trap 'trap "" HUP INT TERM; cleanup_test' EXIT
trap 'exit 1' HUP INT TERM
expect 'frame 4 16'
tree 4 4.16 'Expression (attention)'
send 'workspace 1'
frames 2 3 'text unsaved'
for j in 1 2 3; do send min 'open StyledEdit'; tree 2 6.3 'Note (modified)'; done
send 'workspace 2' 'pointer 1115 126' down up
tree 2 6.3 'Note (modified)'
echo 'Search, transfer, workspace pointer and hidden edit retention OK'
epoch=4
for cmd in max restore 'resize 24 16'; do
    frames 2 "$epoch" "$cmd"
    tree 2 "6.$epoch" 'Note (modified)'
    epoch=$((epoch+1))
done
frames 2 7 save
content "$note" 'Preserve me!unsaved'
echo 'Pointer hit, maximize, snap, resize and dirty document continuity OK'
printf 'external change' >"$note"
printf -v long '%090d' 0
frames 2 8 "text ${long//0/a}" "text ${long//0/b}" save
tree 2 6.10 'Note (attention)'; content "$note" 'external change'
frames 2 11 recover
content "$notes/Recovered.txt" "Preserve me!unsaved${long//0/a}${long//0/b}"
step close 'closed 2'
echo 'External save conflict and no-clobber recovery OK'

i=5
for name in Clock Calendar Activity Tasks Power Doctor Preferences Keymap FontBook Notes People Diff HexView; do
    case $i in
        7) send 'tray temperature' ;;
        9) send 'tray usb' ;;
        10) send 'tray access' ;;
        *) send "open $name" ;;
    esac
    launch "$i"
    expect "frame $i 2"
    service "$pid" "$((i==13))"
    grant=$((i+2))
    tree "$i" "$grant.2" Content
    case $i in
        5)
            expect 'frame 5 3'
            step min 'damage 0 0 '
            silent 1.2
            step 'open Clock' 'frame 5 4' ;;
        6)
            for item in 'day 1' 'day 28' Previous Next Today; do node "$item"; done
            clicks 6 "$grant" 2 'day 28' Previous Next Today Month 'day 5' Day Week '^' v ;;
        7)
            for item in Overview Memory Processes Pause; do node "$item"; done
            clicks 7 "$grant" 2 Memory Pause
            tree 7 "$grant.4" Resume
            silent 2.2 'frame 7 '
            step resume 'frame 7 5'
            expect 'frame 7 6'
            step min 'damage 0 0 '
            silent 2.2 'frame 7 '
            step 'open Activity' 'frame 7 7' ;;
        8)
            for item in PID RSS Anon Threads Activity; do node "$item"; done
            clicks 8 "$grant" 2 PID RSS RSS Anon Threads Next Previous
            frames 8 10 'text TRaC' 'key backspace' 'key esc' refresh
            tree 8 "$grant.13" Content ;;
        14|15)
            frames "$i" 3 "text $name" save
            file=$notes/$name.txt
            content "$file" "$name"; private_file "$file"
            printf external >"$file"
            frames "$i" 5 'text !' save
            tree "$i" "$grant.6" 'Content (attention)'; content "$file" external
            clicks "$i" "$grant" 6 Recover
            saved=$notes/Recovered-$name.txt
            content "$saved" "$name!"; private_file "$saved" ;;
        *)
            if ((i==11)); then action=Night
            elif ((i==12)); then action='Swap Y and Z'
            elif node Next; then action=Next
            else action=Refresh; fi
            node "$action"
            clicks "$i" "$grant" 2 "$action"
            tree "$i" "$grant.3" Content
            if ((i==11)); then content "$notes/Wallpaper" $'\001'; fi
            if ((i==12)); then content "$notes/Layout" $'\001'; fi ;;
    esac
    step close "closed $i"
    echo "$name OK"
    i=$((i+1))
done
open_app() {
    send "open $2"
    launch "$1"
    expect "frame $1 ${4:-2}"
    service "$pid" "$3"
}
open_app 18 Expander 1
[[ ! -e $notes/Expanded.txt ]]
open_app 20 Screenshot 1
frames 20 3 capture
cp "$notes/Capture.ppm" "$work/capture"
[[ $(length "$work/capture") == 172815 ]]
printf 'P6\n320 180\n255\n' >"$work/header"
head -c 15 "$work/capture" | cmp - "$work/header"
[[ $(dd if="$work/capture" bs=1 skip=$((15+3*(60*320+50))) count=3 2>/dev/null) == 222 ]]
frames 20 4 capture
tree 20 21.4 'Content (attention)'; cmp "$notes/Capture.ppm" "$work/capture"
open_app 19 Viewer 0
tree 19 22.2 Content
frames 19 3 zoom
head -c 172814 "$work/capture" >"$notes/Capture.ppm"
frames 19 4 refresh
tree 19 22.4 'Content (attention)'
cat "$work/capture" >"$notes/Capture.ppm"
frames 19 5 refresh
tree 19 22.5 Content
open_app 22 AgentScreens 1
clicks 22 23 2 7 + 5 = Switch C
tree 22 23.8 Content
echo 'One-file extraction, redaction, exclusive capture, viewer and private controls OK'
open_app 21 Media 0
media=$pid
printf invalid >"$notes/Clip.wav"
zeroes 172800 >"$notes/Clip.rgb"
chmod 600 "$notes"/Clip.*
frames 21 3 play
tree 21 24.3 'Content (attention)'
if [[ " $* " == *' --pcm '* ]]; then
    "$RBD_HOST" wave 384000 >"$notes/Clip.wav"
    "$RBD_HOST" rgb-clip >"$notes/Clip.rgb"
    chmod 600 "$notes"/Clip.*
    frames 21 4 play
    expect 'frame 21 5'
    kill -STOP "$media"
    sleep .85
    grep -q RUNNING /proc/asound/card1/pcm0p/sub0/status
    kill -CONT "$media"
    sleep 1.6
    step tree 'window 21 24.'
    count=$((${line##*.}-3))
    found=0
    while :; do
        read_row
        if [[ $line == end ]]; then break; fi
        if [[ $line == *'Finished    Frame 20'* ]]; then found=1; fi
    done
    ((count>1 && count<20 && found==1))
    echo "HDMI PCM kept running during renderer suspension and reached frame 20 in $count commits"
fi
step 'open Activity' 'frame 7 2'
frames 7 3 pause
tree 7 25.3 Processes
send "pointer $((nx+10)) $((ny+10))" down up
expect 'frame 8 2'
step 'click 26.1 Activity' refused
tree 8 26.2 RSS
send 'click 26.2 Activity'
tree 7 25.3 Resume
send 'click 25.3 Processes'
tree 8 26.2 RSS
echo 'Activity pause, hidden suspension, Tasks search, sorting and both link paths OK'
grant=26
for spec in '23:To-Do:row 1' '24:Updates:Close' '26:Drive Setup:Refresh' '27:Disk Usage:Rescan' '25:Logs:Live'; do
    IFS=: read -r i name action <<<"$spec"
    grant=$((grant+1)); epoch=2
    if ((i==25)); then epoch=3; fi
    open_app "$i" "$name" "$((i<26))" "$epoch"
    tree "$i" "$grant.$epoch" Content "$action"
    if ((i==24)); then missing 'row 1'; echo 'Updates offline OK'; continue; fi
    if ((i>=26)); then node 'row 0'; fi
    clicks "$i" "$grant" "$epoch" "$action"
    tree "$i" "$grant.$((epoch+1))" Content
    if ((i==25)); then node Resume; fi
    echo "$name OK"
done
[[ $brokers == 19 ]]
echo 'All 27 applications matched the expected 19 filtered brokers and 8 broker-free clients'
shopt -s dotglob nullglob
for file in "$notes"/*; do private_file "$file"; done
finish_desktop 3
printf 'done\n' >&8
IFS= read -r -t 20 ack <&9
[[ $ack == done ]]
wait "$watcher"
background=
[[ ! -s $work/stderr ]] || { cat "$work/stderr" >&2; exit 1; }
echo 'PTY commands, unknown command refusal, palette, line limit and quiet output OK'
