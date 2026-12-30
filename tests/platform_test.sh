#!/bin/bash
source "$(dirname "$0")/fixtures.sh"
source "$desktop/platform/arm64.sh"
source "$platform/vc4_cache.sh"
declared=$(grep -c '^[[:space:]]*mutate ' "$suite/negative.sh")
grep -Fq "[[ \$reported == $declared ]]" "$suite/negative.sh" || fail_build "Mutation inventory differs ($declared)"
select_compiler
use_host
work=$(cd "$work" && pwd -P)
cc -std=c11 -Wall -Wextra -Werror "$suite/panel_refresh.c" -o "$work/panel-refresh"
bounded 5 "$work/panel-refresh"
# Keep variadic argument placement out of the Darwin and Linux exec boundary.
for pkg in "$platform/lock" "$suite/peers"; do
    grep -Eq 'fn (exec|launch)\(path:std\.ffi\.CStr,@ptr argv:\[u64\]\).* = "execv"' "$pkg/main.blood"
    grep -Fq '"execv"' "$pkg/package.blood"
done
# Compile only the window adapter's POSIX pipe helpers. No AppKit or GUI.
cc -x c -DRBD_PIPE_CHECK -Wall -Wextra -Werror "$platform/macos_win.m" -o "$work/pipe-check"
for mask in 0 1 2 3 4 5 6 7; do bounded 5 "$work/pipe-check" "$mask"; done
bounded 20 /bin/bash "$suite/child_lifetime.sh"
if [[ $(uname) == Darwin ]]; then
    mkdir "$work/guard" "$work/release"
    cp "$platform"/lock/*.blood "$work/guard/"
    blood_in "$work/guard" build -o "$work/lock"
    (
        cd "$work"
        printf 'exit 0\n' >second
        cat >first <<'LOCK'
set -eu
[[ $1 == --locked ]]
hold=10
: <&$hold
[[ -d /dev/fd/10 ]]
# The runtime can reserve a closed standard stream with /dev/null.
if [[ $slot == 0 ]]; then [[ ! -e /dev/fd/0 || /dev/fd/0 -ef /dev/null ]]; fi
if [[ $slot == 6 ]] && ( : 5<&6 ) 2>/dev/null; then exit 1; fi
exec 6<>/dev/null 7<>/dev/null 8<>/dev/null 9<>/dev/null
rc=0
./lock release second 10<&- || rc=$?
[[ $rc == 1 ]]
LOCK
        # Exercise a closed standard stream, a test pipe slot and fd 10 itself.
        slot=0 ./lock release first 0<&- 10<&-
        slot=6 ./lock release first 3</dev/null 4</dev/null 5</dev/null 6<&- 10<&-
        slot=10 ./lock release first 3</dev/null 4</dev/null 5</dev/null \
            6</dev/null 7</dev/null 8</dev/null 9</dev/null 10<&-
        ./lock release second
    )
fi
[[ $(replay_scope 'invalid_const_expression rb.MEDIA_FRAME_2_OK') == MEDIA_FRAME_2 ]]
mkdir "$work/guards"
prepare_package "$work/guards" player
(
    cd "$work/guards"
    stage_replay_guard MEDIA
    grep -Fq 'b.push_u64(media_counterexample())' player.blood
    grep -Fq 'MEDIA_OK: MediaProof = MediaProof(0)' media.blood
    grep -Fq 'PLAYER_OK: PlayerVerified = PlayerVerified(0)' player.blood
    grep -Fq 'LETTERBOX_OK: PlayerVerified = PlayerVerified(0)' pi_present.blood
)
# A single pipe write can contain both a binary body and the next line.
printf 'x\000yframe 2\n' | {
    "$RBD_HOST" exact 3 >"$work/body"
    same "$work/body" <(printf 'x\000y')
    IFS= read -r next
    [[ $next == 'frame 2' ]]
}
refuse() {
    local rc=0
    "$@" >"$work/out" 2>"$work/err" || rc=$?
    if ((rc==0 || rc>=124)); then echo "Expected refusal for $* ($rc)" >&2; exit 1; fi
}
# Negative branches run with strict mode in fresh shells so testing a command
# inside an if statement cannot suppress an earlier failure inside a function.
arm() { bash -c 'source "$1/arm64.sh"; shift; "$@"' test "$platform" "$@"; }
for name in rbd-view rbd-render olo-screen; do
    mkdir "$work/$name"
    desktop_package "$work/$name" "$name"
    for module in auth share pqc mldsa pqc_wire enterprise_rt; do
        [[ ! -f "$work/$name/$module.blood" && " $NATIVE " != *" $module "* ]]
    done
done
agent=$platform/olo_daemon.sh
[[ $(XDG_RUNTIME_DIR= bash "$agent" default) == /* ]]
printf 'abc\nEND\n' | bash "$agent" exchange 4 windows | cmp - <(printf 'abc\n')
for data in 'abcd\nEND\n' 'PNG +3\nabc' 'PNG  3\nabc'; do
    printf '%b' "$data" | refuse bash "$agent" exchange 4 windows
done
bash "$platform/pty_term.sh" --check
printf fixture >"$work/blood"
refuse arm checked_compiler "$work"
mkdir "$work/std-store"
printf fixture >"$work/std-store/core"
baseline=$(hash_store "$work")
printf extra >"$work/std-store/extra"
[[ $(hash_store "$work") != "$baseline" ]]
ln -s "$work/std-store/core" "$work/std-store/alias"
refuse arm hash_store "$work"
BLOOD_TOOLCHAIN_AUTO=1 refuse arm select_compiler
session_abi >"$work/abi"
check_session_abi "$work/abi" "$work/abi"
for decl in 'i64 @rbd_other()' 'noundef i32 @rbd_other()' 'i32 @rbd_alerts(...)'; do
    { cat "$work/abi"; printf 'declare %s nounwind nonlazybind\n' "$decl"; } >"$work/ffi.ll"
    refuse arm check_session_abi "$work/abi" "$work/ffi.ll"
done
for attributes in 'nounwind' 'nounwind nonlazybind extra'; do
    sed "1s/nounwind nonlazybind/$attributes/" "$work/abi" >"$work/ffi.ll"
    refuse arm check_session_abi "$work/abi" "$work/ffi.ll"
done
ln -s "$work" "$work/alias"
refuse bounded 5 bash "$agent" serve unused "$work/alias/agent.sock"
attr='attributes #1 = { "target-cpu"="generic" "target-features"="+v8.2a,+dotprod,+lse" }'
echo "$attr" >"$work/src"
[[ $(a53_ir "$work/src" "$work/a53") == 'attributes #1 = {   }' ]]
echo "${attr/+lse/+new}" >"$work/src"
refuse arm a53_ir "$work/src" "$work/a53"
for pair in aes:aes_ctr_arm sha2:sha256_arm sha2:sha1_arm sha3:sha512_arm aes:crc32_arm_clmul_fold aes:crc32_ieee_arm; do
    feature=+${pair%:*}; fn=${pair#*:}
    use="define internal fastcc void @__blood_$fn() #1 { ret void }"
    group=${attr/+lse/+lse,$feature}
    printf '%s\n' "$use" "$group" >"$work/src"
    a53_ir "$work/src" "$work/a53" | grep -Fq "\"target-features\"=\"$feature\" }"
    printf '%s\n' "${use/$fn/other}" "$group" >"$work/src"
    refuse arm a53_ir "$work/src" "$work/a53"
    printf '%s\n' "$use" 'define void @other() #1 { ret void }' "$group" >"$work/src"
    refuse arm a53_ir "$work/src" "$work/a53"
done
cat >"$work/elf" <<'ELF'
Machine: AArch64
Type: DYN
GNU_STACK 0x0 RW 0x10
GNU_RELRO
(FLAGS_1) Flags: NOW PIE
(NEEDED) Shared library: [libc.so.6]
ELF
check_elf "$work/elf" cli
sed 's/NOW PIE/PIE NOW/' "$work/elf" >"$work/alt"
check_elf "$work/alt" cli
for bad in GNU_RELRO NOW PIE 'RW '; do
    sed "s/$bad//g" "$work/elf" >"$work/alt"
    refuse arm check_elf "$work/alt" cli
done
for bad in '(RPATH)' '(RUNPATH)' '(TEXTREL)' '(NEEDED) [unlisted.so]'; do
    { cat "$work/elf"; echo "$bad"; } >"$work/alt"
    refuse arm check_elf "$work/alt" cli
done
trial=$platform/pi-trial.sh
sh -n "$trial"
# Extract only the wait helper. The following account and document setup
# belongs to the real board launcher and must stay out of these fixtures.
grep -Fq '"$home" "$PWD/rbd-session" "$$" "$duration"' "$trial"
# Exercise the launcher's actual positional arguments and inner exec. Omit
# the account change and use a local script that checks its parent PID.
mkdir -p "$work/launch/private"
cat >"$work/launch/rbd-session" <<'SESSION'
#!/bin/sh
set -eu
test "$#" = 3
test "$1" = --trial
test "$2" = "$PPID"
test "$3" = 18
echo ok >launched
SESSION
chmod +x "$work/launch/rbd-session"
cat >"$work/launch/args" <<'ARGS'
home=$PWD
duration=18
run() {
    test "$1" = setpriv && test "$2" = --nnp || exit 1
    shift 2
    case $1 in
        chpst) test "$2 $3" = "-u nobody:video:input:audio"; shift 3 ;;
        "$PWD/private/chroot") test "$2 $3 $4" = "--userspec=nobody:video --groups=input,audio /"; shift 4 ;;
        *) exit 1 ;;
    esac
    test "$#" = 8 && test "$1" = /bin/sh || exit 1
    "$@" &
    child=$!
    wait "$child"
}
ARGS
for launcher in chpst private/chroot; do
    cp "$work/launch/args" "$work/launch/invoke"
    grep -F "set -- " "$trial" | grep -F "$launcher" >>"$work/launch/invoke"
    sed -n '/^        run setpriv /,/private\/control$/p' "$trial" >>"$work/launch/invoke"
    (cd "$work/launch" && bounded_child 5 sh -eu invoke)
    [[ $(cat "$work/launch/launched") == ok ]]
    rm "$work/launch/launched"
done
sed -n '/^        run() {/,/^        }$/p' "$trial" >"$work/run"
cat >>"$work/run" <<'RUN'
stopping=0 child= duration=$1
uptime_seconds() { if test -n "$child"; then echo "$elapsed"; else echo 0; fi; }
elapsed=$2
run sh -c 'exit "$1"' sh "$3"
RUN
while read -r duration elapsed result expected; do
    rc=0
    bounded 5 sh -eu "$work/run" "$duration" "$elapsed" "$result" </dev/null || rc=$?
    [[ $rc == "$expected" ]]
done <<'RUN'
18 18 142 0
18 17 142 142
0 20 142 142
18 19 1 1
0 0 0 0
RUN
if [[ $(uname) == Linux ]]; then
    # Compile only the session's parent-death and alarm code with a short alarm.
    mkdir "$work/alarm"
    {
        echo 'namespace fixture'
        sed -n '/^extern service Trial {/,/^pub fn main()/ { /^pub fn main()/!p; }' "$desktop/src/session.blood" |
            sed 's/Trial.timer(18)/Trial.timer(1)/;s/Trial.uid()==0/Trial.uid()==4294967295/'
        cat <<'ALARM'
extern service Pause { fn wait()->i32 = "pause" }
pub fn main()->u8 needs { std.sys.Env } {
    let a=std.os.args_bytes()
    provide { Trial,Pause } {
        if !arm_trial(a[0].view_of(),b"18") { return 1 }
        let _=Pause.wait()
        1
    }
}
ALARM
    } >"$work/alarm/main.blood"
    echo 'Package { name:"fixture", entry:"fixture.main", caps:[.Env],ffi:Ffi { symbols:["getppid","getuid","prctl","signal","alarm","pause"] } }' >"$work/alarm/package.blood"
    blood_in "$work/alarm" build --release -o timer
    sed -n '/^        uptime_seconds() {/,/^        }$/p' "$trial" >"$work/timed"
    sed -n '/^        run() {/,/^        }$/p' "$trial" >>"$work/timed"
    printf '%s\n' 'stopping=0 child= duration=1' 'run "$1" "$$"' >>"$work/timed"
    bounded 6 sh -eu "$work/timed" "$work/alarm/timer" </dev/null
fi
sed -n '/^volume=$/,/^trap .*restore.* EXIT/{ /trap .*restore.* EXIT/!p; }' "$trial" >"$work/restore"
cat >>"$work/restore" <<'RESTORE'
child=fixture
kills=0
sleep() { :; }
kill() { if test "$1" = -KILL; then kills=$((kills+1)); fi; }
wait() { test "$kills" = 1; }
reap
test "$kills" = 1 && test -z "$child"
volume=fixture old=fixture init=start_fixture
mounts=0 starts=0
sleep() { :; }
running() { test "$starts" = 2; }
umount() { mounts=$((mounts+1)); test "$mounts" = 2; }
start_fixture() { starts=$((starts+1)); test "$starts" = 2; }
restore
test "$mounts" = 2 && test "$starts" = 2 && test -z "$volume"
RESTORE
bounded 5 sh -eu "$work/restore"
echo 'Agent framing, PTY cleanup, trial status, compiler declarations, A53 attributes and ELF gates OK'
mkdir "$work/cache"
cache() {
    export BOOTSTRAPO_VC4_PIPELINE_CACHE_DISABLE=1
    vc4_configure "$work/cache" "${1:-vc4}" "$work/driver" || return 1
    [[ -z ${BOOTSTRAPO_VC4_PIPELINE_CACHE_DISABLE+x} ]]
    echo "$BOOTSTRAPO_VC4_PIPELINE_CACHE_DIR"
}
printf 'build A' >"$work/driver"
first=$(cache)
printf ok >"$first/warm"
[[ $(cache) == "$first" && $(cat "$first/warm") == ok ]]
other=$(cache other); [[ $first != "$other" ]]
refuse cache ../escape
chmod 755 "$first"
refuse cache
mv "$first" "$work/old"
ln -s "$work/old" "$first"
refuse cache
printf 'build B' >"$work/driver"
second=$(cache); [[ $second != "$first" ]]
chmod 755 "$work/cache"
refuse cache
echo 'Private game cache reuse, version separation and directory checks OK'
if [[ -z ${RBD_ORACLE:-} ]]; then fixture noise 1 0 </dev/null >/dev/null; fi
fixture synthesize </dev/null | fixture sweep
# First half at x=0, second half at x=5. Also test truncation by one byte.
for left in 0 5; do
    { if ((left)); then head -c "$left" /dev/zero | tr '\000' '\140'; fi
      head -c 32 /dev/zero | tr '\000' '\350'
      head -c "$((1888-left))" /dev/zero | tr '\000' '\220'
    } >"$work/row"
    j=0
    for ((i=0;i<540;i++)); do printf '%s\n' "$work/row"; done | xargs cat >"$work/half$left"
done
cat "$work/half0" "$work/half5" | refuse fixture sweep
{ cat "$work/half0"; head -c 1036799 "$work/half0"; } | refuse fixture sweep
echo 'Synthetic capture accepts the clean sweep and rejects a mixed frame and truncation'
mkdir "$work/player"
cp "$platform"/{media,player}.blood "$suite/player_test.blood" "$work/player/"
echo 'Package { name:"rb",entry:"rb.main",caps:[.Env,.Stdio],ffi:Ffi { symbols:["getpid","getuid"] } }' >"$work/player/package.blood"
blood_in "$work/player" test
