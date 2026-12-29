#!/bin/bash
source "$(dirname "$0")/fixtures.sh"
desk=$1
frame() {
    local dest=$work/$1 total head y
    shift
    printf '%s\n' "$@" wmstate raw quit | bounded_child 10 "$desk" --live-repl >"$work/reply"
    total=$(size "$work/reply"); head=$((total-1024004))
    ((head>0))
    head -c "$head" "$work/reply" >"$work/header"
    tail -c 4 "$work/reply" | cmp - <(printf 'bye\n')
    if grep -q 'err$' "$work/header"; then return 1; fi
    focus=$(sed -nE 's/^.*focus=([0-9]+)$/\1/p' "$work/header" | tail -1)
    [[ $focus =~ ^[0-9]+$ ]]
    span "$work/reply" "$head" 1024000 >"$dest"
    [[ $(size "$dest") == 1024000 ]]
    for ((y=38;y<66;y++)); do
        dd if="$dest" bs=4 skip=$((640*y+26)) count=204 2>/dev/null
    done >"$dest.text"
}
frame base
frame defaults drag
frame explicit 'drag 28 12'
same "$work/defaults" "$work/explicit"
frame partial 'drag 28'
same "$work/partial" "$work/explicit"
frame alt alttab
printf 'damage\ndamage\nalttab\ndamage\nkey X\ndamage\nquit\n' | bounded_child 10 "$desk" --live-repl >"$work/damage"
{ printf 'rgba\n'; cat "$work/base"; printf 'idle\nfocus=2\nrgba\n'; cat "$work/alt"; printf 'ok\nidle\nbye\n'; } | cmp - "$work/damage"
frame typed 'key X'
different "$work/base.text" "$work/typed.text"
frame spaced 'key space' 'key X'
different "$work/spaced.text" "$work/typed.text"
while IFS='|' read -r lose recover; do
    frame after "$lose" 'key X' "$recover"
    [[ $focus == 1 ]]
    same "$work/after.text" "$work/base.text"
    frame after "$lose" "$recover" 'key X'
    same "$work/after.text" "$work/typed.text"
done <<'CASES'
alttab|alttab
pointer 300 70 100|alttab
min|restore
close|reopen
rollup|rollup
palette|key esc
CASES
frame after palette alttab 'pointer 300 70 100'; [[ $focus == 1 ]]
for x in 20 210; do frame after "pointer $x 10 100"; [[ $focus == 2 ]]; done
different <(head -c 56320 "$work/base") <(head -c 56320 "$work/alt")
frame max max
for expected in 1 2; do
    if [[ $expected == 1 ]]; then frame overlap 'drag 200 0' 'pointer 300 70 100'; ref=max
    else frame overlap 'drag 200 0' alttab 'pointer 300 70 100'; ref=base; fi
    [[ $focus == "$expected" ]]
    same <(span "$work/overlap" 180400 4) <(span "$work/$ref" 180400 4)
done
echo 'Live frames OK (focus, modal, hidden and rolled windows, recovery, overlapping paint and hit order)'
lookup() { words 2 0 1 8 1 12 4 0 1 18 1 1 36 1 57 "$1"; }
for order in '0 1 1 0' '1 0 1 0'; do
    { words 36 57 36 58 37 57 57 36 1 0 10 12 32 0 1; printf kern
      words 8 0 4 $order 2 6 38; lookup -80; lookup 20
    } | bounded_child 5 "$desk" --gpos-stdin >"$work/gpos"
    [[ $(tr -s '[:space:]' ' ' <"$work/gpos" | sed 's/ $//') == '-60 0 0 0' ]]
done
echo 'GPOS duplicate and reordered kern references applied once per lookup'
for n in 16 16777216; do
    head -c "$n" /dev/zero >"$work/input"
    bounded 20 "$desk" --gpos-stdin <"$work/input" >"$work/gpos"
    same "$work/gpos" <(printf '0\n0\n0\n0\n')
done
bounded 120 "$desk" --zlib-dyn <"$work/input" >"$work/packed"
fixture inflate 16777216 <"$work/packed" >"$work/inflated"
same "$work/input" "$work/inflated"
for pair in gpos-stdin:15 gpos-stdin:16777217 zlib-dyn:16777217; do
    head -c "${pair#*:}" /dev/zero >"$work/input"
    rc=0
    bounded 20 "$desk" "--${pair%:*}" <"$work/input" >"$work/reply" 2>"$work/err" || rc=$?
    [[ $rc == 1 && ! -s $work/reply ]]
done
fixture noise 191 65539 </dev/null >"$work/noise"
for item in small noise mixed repeated; do
    case $item in
        small) header=5; printf 'RBOXB-DESKTOP! %.0s' 1 2 3 4; printf 1234 ;;
        noise) header=0; cat "$work/noise" ;;
        mixed) header=4; head -c 3000 "$work/noise"; for ((i=0;i<50000;i++)); do printf abc; done ;;
        repeated) header=4; head -c 600000 /dev/zero | tr '\000' Z ;;
    esac >"$work/raw"
    bounded 15 "$desk" --zlib-dyn <"$work/raw" >"$work/packed"
    b=$(od -An -tu1 -j2 -N1 "$work/packed")
    (( (b&7)==header ))
    fixture inflate "$(size "$work/raw")" <"$work/packed" >"$work/inflated"
    same "$work/raw" "$work/inflated"
done
echo 'DEFLATE single and multiblock dynamic and stored output round-tripped with independent Blood decoder'
bounded 15 "$desk" >"$work/desk"
while IFS= read -r required; do grep -Fxq "$required" "$work/desk"; done <<'LINES'
deskbar apps=6 focused=Terminal
tracker query=.MD hits=3
deskcalc expr=1/3+1/6 result=1/2
terminal cell0=O fg=2
preferences theme=classic-dark wcag=ok
agent-screens take_block=ok give_allow=ok
LINES
grep -q '^activity screens=2 ewma_budget_us=' "$work/desk"
expect_png desk-suite 640 400 "$desk" --look
echo 'rbd-desk suite OK (6 apps, Tracker .MD=3, DeskCalc 1/3+1/6=1/2, VT500 green, WCAG ok, Take Control ok)'
