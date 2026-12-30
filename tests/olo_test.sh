#!/bin/bash
source "$(dirname "$0")/fixtures.sh"
source "$desktop/platform/use-host.sh"
use_host
olo=$(cd "$(dirname "$1")" && pwd -P)/${1##*/}
daemon=$desktop/platform/olo_daemon.sh
socket_session() (
    local dir socket server= slow= target=$olo
    dir=$(mktemp -d /tmp/rbd-olo.XXXXXXXX)
    socket=$dir/agent
    cleanup_agent() {
        if [[ -n $slow ]]; then kill "$slow" 2>/dev/null || :; wait "$slow" 2>/dev/null || :; fi
        if [[ -n $server ]]; then kill -TERM "$server" 2>/dev/null || :; wait "$server" 2>/dev/null || :; fi
        rm -rf -- "$dir"
    }
    trap 'trap "" HUP INT TERM; cleanup_agent' EXIT
    trap 'exit 1' HUP INT TERM
    mkfifo "$dir/ready" "$dir/connected" "$dir/hold"
    if [[ ${1:-} == busy ]]; then
        target=$dir/blocked
        cat >"$target" <<'BLOCKED'
#!/bin/bash
set -eu
while IFS= read -r request; do
    if [[ $request == hold ]]; then
        printf 'connected\n' >"${0%/*}/connected"
        IFS= read -r -t 5 release <"${0%/*}/hold"
    fi
    printf 'done\nEND\n'
done
BLOCKED
        chmod 700 "$target"
    fi
    bash "$daemon" serve "$target" "$socket" >"$dir/ready" &
    server=$!
    IFS= read -r -t 10 line <"$dir/ready"
    [[ $line == *listening* ]]
    if [[ ${1:-} == interrupt ]]; then
        printf '%s\n%s\n' "$dir" "$server" >"$work/interrupt"
        # Signal this subshell while the actual server is running.
        bash -c 'kill -TERM "$PPID"'
        exit 2
    fi
    exec 9<>"$dir/hold"
    send() { bounded 10 bash "$daemon" send "$socket" "$@"; }
    send_child() { bounded_child 10 bash "$daemon" send "$socket" "$@"; }
    if [[ ${1:-} == busy ]]; then
        exec 8<>"$dir/connected"
        "$RBD_HOST" agent-send "$socket" hold 8>&- 9>&- >"$dir/reply" &
        slow=$!
        IFS= read -r -t 5 line <&8
        [[ $line == connected && $(send_child tree) == 'err busy' ]]
        printf 'release\n' >&9
        wait "$slow"
        slow=
        [[ $(cat "$dir/reply") == done && $(send_child tree) == done ]]
        return
    fi
    "$RBD_HOST" agent-partial "$socket" tree <&9 9>&- >"$dir/connected" &
    slow=$!
    IFS= read -r -t 10 line <"$dir/connected"
    [[ $line == connected ]]
    [[ $(send_child set 1 '7+5=') == *display=12* ]]
    [[ $(send_child look 0) == *denied:agent-scope* ]]
    [[ $(send_child give 1) == *denied:agent-scope* ]]
    send look 1 >"$dir/agent.png"
    fixture png 640 400 <"$dir/agent.png"
    printf x >&9
    wait "$slow"
    slow=
    [[ $(send_child windows) == *display=12* ]]
    kill -TERM "$server"
    local n
    for ((n=0;n<100;n++)); do kill -0 "$server" 2>/dev/null || break; sleep .1; done
    ((n<100))
    wait "$server"
    server=
    [[ ! -e $socket ]]
    echo 'Private agent socket OK (partial client, isolation, persistent state, shutdown)'
)
socket_session
socket_session busy
rc=0
socket_session interrupt || rc=$?
{ read -r interrupted_dir; read -r interrupted_pid; } <"$work/interrupt"
[[ $rc == 1 && ! -e $interrupted_dir ]]
if kill -0 "$interrupted_pid" 2>/dev/null; then exit 1; fi
bounded 15 "$olo" >"$work/out"
[[ $(head -n 1 "$work/out") == 'start screen=1 controller=agent size=640x400' ]]
grep '^node screen=1 ' "$work/out" >"$work/nodes"
[[ $(grep -c '^' "$work/nodes") == 20 ]]
grep 'role=window name=Tracker ' "$work/nodes" | grep 'occ=partial' >/dev/null
grep -Fq 'role=button name== at=' "$work/nodes"
clicks=()
while IFS= read -r line; do
    if [[ $line == 'click screen=1 '* ]]; then clicks[${#clicks[@]}]=$line; fi
done <"$work/out"
[[ ${#clicks[@]} == 6 ]]
[[ ${clicks[0]} == *'name=7 status=ok display=7 screen0_clicks=0'* ]]
[[ ${clicks[1]} == *'name=+ status=ok display=7 screen0_clicks=0'* ]]
[[ ${clicks[2]} == *'name=5 status=ok display=5 screen0_clicks=0'* ]]
[[ ${clicks[3]} == *'name== status=ok display=12 screen0_clicks=0'* ]]
grep -Fxq 'take screen=1 controller=human' "$work/out"
[[ ${clicks[4]} == *'name=9 status=denied:human-control display=12 screen0_clicks=0'* ]]
grep -Fxq 'give screen=1 controller=agent' "$work/out"
[[ ${clicks[5]} == *'name=C status=ok display=0 screen0_clicks=0'* ]]
[[ $(tail -n 1 "$work/out") == 'review screen=1 result=ok ewma_budget_us='* ]]
printf '%s\n' windows 'tree 0' 'look 0' 'take 1' 'give 1' 'xy 10 10' 'xy 1 230 230' 'key 1 7' 'click 2 9' 'set 1 7+5=' 'set 1 C4?' windows |
    bounded_child 10 "$olo" --agent-repl >"$work/repl"
[[ $(grep -Fo 'err denied:agent-scope' "$work/repl" | wc -l) -eq 8 ]]
if grep -q 'win screen=0' "$work/repl"; then exit 1; fi
for want in 'status=ok display=12' 'status=denied display=12' 'display=12 clicks=4'; do grep -Fq "$want" "$work/repl"; done
echo 'Agent REPL OK (screen 1 only, console commands denied, invalid batch rolled back)'
printf '%s\n' 'key 0 4' 'key 1 9' 'take 1' 'xy 1 230 230' 'key 1 2' 'click 1 9' 'give 1' 'xy 1 230 230' windows |
    bounded_child 10 "$olo" --repl >"$work/local"
[[ $(grep -c '^err denied:console-control$' "$work/local") -eq 2 ]]
grep -q '^win screen=0 controller=human .* display=4 clicks=1$' "$work/local"
grep -q '^win screen=1 controller=agent .* display=72 clicks=2$' "$work/local"
grep -q 'status=denied:human-control display=72' "$work/local"
expect_png agent-screen-1 640 400 "$olo" --look
echo 'olo-screen transcript OK (20 nodes, 7+5=12, human Take Control enforced, screen0 untouched)'
