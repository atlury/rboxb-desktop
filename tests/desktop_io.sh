#!/bin/bash
# Bash 3.2 helpers for binary fixtures. Keep binary bodies on descriptors.
set -euo pipefail
export LC_ALL=C
umask 077
test_dir=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)
if [[ -f $test_dir/../platform/use-host.sh ]]; then
    source "$test_dir/../platform/use-host.sh"
else
    use_host() { RBD_HOST=${RBD_HOST:-$test_dir/rbd-host}; [[ -x $RBD_HOST ]]; export RBD_HOST; }
fi
timed() {
    if type -P timeout >/dev/null; then command timeout "$@"; else command gtimeout "$@"; fi
}
absolute() { printf '%s/%s\n' "$(cd "$(dirname "$1")" && pwd -P)" "${1##*/}"; }
cleanup_test() {
    local p
    for p in ${background:-}; do kill -KILL "$p" 2>/dev/null || :; wait "$p" 2>/dev/null || :; done
    rm -rf -- "$work"
}
scratch() {
    work=$(mktemp -d "${TMPDIR:-/tmp}/rbd-check.XXXXXXXX")
    work=$(cd "$work" && pwd -P)
    background=
    trap 'trap "" HUP INT TERM; cleanup_test' EXIT
    trap "exit 1" HUP INT TERM
}
length() { local n; n=$(wc -c <"$1"); printf '%d\n' "$n"; }
byte() { printf "\\$(printf '%03o' "$(($1 & 255))")"; }
le16() { byte "$1"; byte "$(($1>>8))"; }
le32() { le16 "$1"; le16 "$(($1>>16))"; }
block() { le32 "$(length "$1")"; cat "$1"; }
zeroes() { head -c "$1" /dev/zero; }
digest() { sha256sum <"$1" | cut -d' ' -f1; }
expect_failure() {
    local rc=0
    "$@" || rc=$?
    [[ $rc == 1 ]]
}
bad_view() {
    local rc=0
    timed "$1" "$viewer" <"$2" >"$work/rejected" 2>"$work/error" || rc=$?
    [[ $rc == 1 && ! -s $work/rejected ]]
}

read_apps() {
    local pat='^[[:space:]]*X\([A-Z]+,"([^"]+)"\)' line count=0
    apps=()
    while IFS= read -r line; do
        if [[ $line =~ $pat ]]; then count=$((count+1)); apps[count]=${BASH_REMATCH[1]}; fi
    done <"$1"
    [[ $count == 27 ]]
}
start_desktop() {
    local pipe=$work/desk pipeout=$work/events
    mkfifo "$pipe" "$pipeout"
    (
        cd "$home"
        if [[ ${session_audit:-no} != yes ]]; then export HOME=$home; fi
        exec 8>&- 9>&-
        exec "$binary" "$mode"
    ) <"$pipe" >"$pipeout" 2>"$work/stderr" &
    desk=$!
    background="$desk ${background:-}"
    exec 7>"$pipe" 6<"$pipeout"
    rm "$pipe" "$pipeout"
}
send() { printf '%s\n' "$@" >&7; }
read_row() {
    if ! IFS= read -r -t 6 line <&6; then
        cat "$work/stderr" >&2; echo 'Timed out or lost the desktop' >&2; exit 1
    fi
    [[ -n $line ]]
}
until_row() {
    local i
    for ((i=0;i<128;i++)); do
        read_row
        if [[ $line == "$1"* ]]; then return; fi
        [[ $line != refused ]] || { echo "Refused while expecting $1" >&2; exit 1; }
    done
    echo "Missing $1" >&2
    exit 1
}
initial_frames() {
    local i kind id rest mask=0
    for ((i=0;i<4;i++)); do
        until_row 'frame '
        read -r kind id rest <<<"$line"
        [[ $id =~ ^[1-4]$ ]]
        mask=$((mask | (1 << id)))
    done
    [[ $mask == 30 ]]
}
finish_desktop() {
    local t
    send return
    for ((t=0;t<${1:-5}*100;t++)); do
        kill -0 "$desk" 2>/dev/null || break
        sleep .01
    done
    ((t<${1:-5}*100))
    wait "$desk"
    background=${background#"$desk "}
    exec 6<&- 7>&-
}
