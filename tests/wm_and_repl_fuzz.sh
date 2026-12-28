#!/bin/bash
source "$(dirname "$0")/fixtures.sh"
source "$suite/random.sh"
mkfifo "$work/in" "$work/out"
"$1" --live-repl <"$work/in" >"$work/out" 2>"$work/errors" &
pid=$!
trap 'trap "" HUP INT TERM; kill -KILL "$pid" 2>/dev/null || :; wait "$pid" || :; rm -rf "$work"' EXIT
trap 'exit 1' HUP INT TERM
exec 6>"$work/in" 7<"$work/out"
send() {
    printf '%s\n' "$1" >&6
    IFS= read -r -t 10 reply <&7 || fail_build "EOF or timeout on $1"
    if [[ $# == 2 && $reply != "$2" ]]; then fail_build "Unexpected $reply after $1"; fi
}
format='^state=([0-9]+) rect=(-?[0-9]+),(-?[0-9]+),([0-9]+),([0-9]+) rolled=([01]) focus=([0-9]+)$'
check() {
    local mw=${1:-480} mh=${2:-396} visible=1 height
    send wmstate
    [[ $reply =~ $format ]]
    st=${BASH_REMATCH[1]}; x=${BASH_REMATCH[2]}; y=${BASH_REMATCH[3]}
    w=${BASH_REMATCH[4]}; h=${BASH_REMATCH[5]}; rolled=${BASH_REMATCH[6]}; focus=${BASH_REMATCH[7]}
    ((st<=5 && (focus==1 || focus==2)))
    if ((st==2 || st==5)); then ((focus==2)); visible=0; fi
    height=$((rolled?22:h))
    ((w>=80 && h>=48 && x>=0 && y>=22 && x+w<=mw && y+height<=mh))
    send olobounds "win=1 vis=$visible rect=$x,$y,$w,$height"
}
send wmstate
before=$reply
for bad in 'drag 12x 3' 'resize e - 0' 'pointer a 2 3' 'reclamp 2 3x'; do
    send "$bad" err; send wmstate "$before"
done
send 'pointer 20 10 100' 'zone=3 focus=2'
check; [[ $st == 5 ]]
send 'alttab' 'focus=2'
send 'pointer 500 380 200' 'zone=2 focus=1'
check; [[ $st == 0 ]]
send 'pointer 230 10 300' 'zone=4 focus=1'
check; [[ $st == 1 ]]
send 'pointer 100 10 400' 'zone=2 focus=1'
send 'pointer 100 10 600' 'zone=2 focus=1'
check; [[ $st == 0 ]]
send 'pointer 210 10 900' 'zone=5 focus=2'
check; [[ $st == 2 ]]
send 'pointer 500 380 950' 'zone=2 focus=1'
check; [[ $st == 0 ]]
adverse() {
    if [[ -z $1 ]]; then printf '\n' >&6; check; return; fi
    send "$1"
    case $reply in ok|err|click|max_toggle|zone=*) ;; *) fail_build "Bad reply $reply" ;; esac
    if [[ $1 == reclamp* ]]; then check 80 70; send 'reclamp 480 396' ok; else check; fi
}
while IFS= read -r bad; do adverse "$bad"; done <<'CASES'
resize w 999999999999999999999999999999999999999999999999 -999999999999999999999999999999999
resize nw -2147483648 -2147483648
drag 999999999999999999999999 -999999999999999999999999
dblclick -999999999999999999999999
dblclick 999999999999999999999999
snap bogus
pointer -50000 999999 0
reclamp -100 -100

unknown_cmd arg1 arg2
CASES
adverse "$(printf '%05000d' 0 | tr 0 x)"
send 'reclamp 480 396' ok
send restore ok
seed_rng 20261224
ops=(resize resize drag max min restore snap rollup close reopen dblclick pointer alttab)
edges=(n s e w nw ne sw se)
snaps=(l r top none)
delays=(-200 50 200 400 600)
ticks=(50 200 500)
now=1000
for ((step=0;step<400;step++)); do
    choose 13
    op=${ops[rand]}
    case $op in
        resize)
            check
            sx=$x; sy=$y; sw=$w; sh=$h; sr=$rolled; prev=$st
            choose 8; edge=${edges[rand]}
            choose 1201; dx=$((rand-600)); choose 1201
            send "resize $edge $dx $((rand-600))" ok
            check
            if ((prev!=2 && prev!=5)); then
                if [[ $edge == *w* ]]; then ((x+w==sx+sw)); fi
                if [[ $edge == *e* ]]; then ((x==sx)); fi
                if [[ $sr == 0 && $edge == *n* ]]; then ((y+h==sy+sh)); fi
                if [[ $sr == 0 && $edge == *s* ]]; then ((y==sy)); fi
            fi
            continue ;;
        drag) choose 1401; dx=$((rand-700)); choose 1401; send "drag $dx $((rand-700))" ok ;;
        snap) choose 4; send "snap ${snaps[rand]}" ok ;;
        dblclick)
            choose 5; now=$((now+delays[rand]))
            if ((now<0)); then now=0; fi
            send "dblclick $now"; [[ $reply == click || $reply == max_toggle ]] ;;
        pointer)
            choose 3; now=$((now+ticks[rand]))
            choose 681; px=$((rand-20)); choose 441
            send "pointer $px $((rand-20)) $now" ;;
        alttab) send alttab ;;
        *) send "$op" ok ;;
    esac
    check
done
send quit bye
exec 6>&- 7<&-
# Keep the timeout in this shell so no watchdog or sleeper survives the REPL.
deadline=$((SECONDS+10))
while kill -0 "$pid" 2>/dev/null; do
    ((SECONDS<deadline)) || fail_build 'Timed out waiting for the REPL to exit'
    sleep .02
done
status=0
wait "$pid" || status=$?
trap 'trap "" HUP INT TERM; rm -rf -- "$work"' EXIT
trap 'exit 1' HUP INT TERM
((status==0)) || fail_build "REPL exited $status"
wire=
if [[ $# -ge 2 ]]; then
    bash "$suite/peers.sh" bad "$2"
    wire=' rbp2_wire_fuzz=4/4'
fi
echo "WM + REPL FUZZ OK: ptr_routing=ok adv=11/11 prop_steps=400/400 anchor_inv=ok olo_sync=ok$wire"
