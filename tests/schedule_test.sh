#!/bin/bash
source "$(dirname "$0")/desktop_io.sh"
use_host
bins=$(cd "$1" && pwd -P)
grant=(1 2 1 42 3 200 2)
if [[ $# == 2 ]]; then
    exec "$RBD_HOST" schedule-crash "$bins" 13 100 - 0 "${grant[@]}" 8<"$2"
fi
scratch
exec 8<"$work"
dispatch() {
    "$RBD_HOST" schedule "$bins" "$1" "${2:-100}" "${3:--}" "${4:-0}" "${grant[@]}"
}
arm() { local state; state=$(dispatch "$1" 80 100); [[ $state == waiting ]]; }
state_is() {
    local want=$1 got
    shift
    got=$(dispatch "$@")
    [[ $got == "$want" ]]
}
# A real stalled decision exercises the same three-second deadline.
mkdir "$work/stall"
printf '#!/bin/bash\nexec sleep 10\n' >"$work/stall/rbd-desk"
chmod 700 "$work/stall/rbd-desk"
rc=0
"$RBD_HOST" schedule "$work/stall" 30 80 100 0 "${grant[@]}" || rc=$?
[[ $rc == 124 && ! -e $work/30.rbs ]]
arm 30
cp "$work/30.rbs" "$work/saved"
rc=0
"$RBD_HOST" schedule-sync "$bins" 30 100 - 0 "${grant[@]}" || rc=$?
[[ $rc == 74 ]]
cmp "$work/30.rbs" "$work/saved"
ln "$work/30.rbs" "$work/.30.pending"
state_is waiting 30 90
[[ $(find "$work/30.rbs" -links 1 -print) == "$work/30.rbs" ]]
arm 1
state_is waiting 1 99
dispatch 1 >"$work/reply"
[[ $(head -n 1 "$work/reply") == started ]]
grep -q 'focus=DeskCalc ' "$work/reply"
state_is done 1
rc=0
dispatch 1 80 100 || rc=$?
[[ $rc == 73 ]]
for ((i=0;i<7;i++)); do
    id=$((i+2))
    arm "$id"
    save=${grant[i]}
    if ((i==5)); then grant[i]=100; else grant[i]=$((save+1)); fi
    state_is denied "$id"
    grant[i]=$save
    state_is denied "$id"
done
for vals in '10 79 0' '11 200 0' '12 100 1'; do
    read -r job now revoked <<<"$vals"
    arm "$job"
    state_is denied "$job" "$now" - "$revoked"
    state_is denied "$job"
done
arm 13
rc=0
timed 10 bash "$0" "$bins" "$work" || rc=$?
[[ $rc == 77 ]]
exec 8<&-
exec 8<"$work"
state_is uncertain 13
head -c 82 "$work/13.rbs" >"$work/torn"
cat "$work/torn" >"$work/13.rbs"
expect_failure dispatch 13
exec 8<&-
{
    for v in "${grant[@]}" "${grant[@]}" 1 90 100 80 0; do le32 "$v"; le32 0; done
} >"$work/request"
head -c 151 "$work/request" >"$work/short"
{ cat "$work/request"; printf x; } >"$work/long"
: >"$work/empty"
for name in short long empty; do
    expect_failure timed 3 "$bins/rbd-desk" --schedule-check <"$work/$name" >"$work/answer"
    [[ ! -s $work/answer ]]
done
echo 'Schedule private start, replay, scope, expiry, revocation, rollback, lock, uncertain outcome and torn record OK'
