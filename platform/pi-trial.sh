#!/bin/sh
# Run detached as root from a root-owned runtime directory. All GUI work drops privileges.
set -eu
cd /run/rboxb-hdmi/desktop
umask 077
case "$1" in
    short) duration=18 ;;
    view) duration=0 ;; # Stay up until USB disconnect, explicit return, failure or reboot.
    *) exit 2 ;;
esac
old=mayonnaise-desktop
init=/sbin/rust-init
mkdir -p private
exec 9>private/lock
flock -n 9 || exit 1
running() { grep -q "^$old[[:space:]]*running[[:space:]]" /run/rust-init/status; }
running
# Toybox lacks --strict. Reject malformed, extra and missing records first.
export LC_ALL=C
must='rbd-session trial rboxb/uname rboxb/date rboxb/id rboxb/uptime rboxb/whoami'
if test -e rbd-audio || test -L rbd-audio; then
    test -f rbd-audio && test ! -L rbd-audio || exit 1
    test "$(stat -c '%u:%h:%a' rbd-audio)" = 0:1:755
    must="$must rbd-audio"
fi
# BusyBox chpst accepts one group. Use the pinned operator-only applet
# when staged, keeping it outside the five programs offered by Terminal.
if test -e private/chroot || test -L private/chroot; then
    test -f private/chroot && test ! -L private/chroot || exit 1
    test "$(stat -c '%u:%a' private)" = 0:700
    test "$(stat -c '%u:%h:%a' private/chroot)" = 0:1:700
    must="$must private/chroot"
    set -- "$PWD/private/chroot" --userspec=nobody:video --groups=input,audio /
else
    set -- chpst -u nobody:video:input:audio
fi
test -f SHA256SUMS && test ! -L SHA256SUMS || exit 1
# Reject NULs before the shell reads individual records.
test "$(wc -c <SHA256SUMS)" -eq "$(tr -d '\000' <SHA256SUMS | wc -c)"
seen=' '
while IFS= read -r row || test -n "$row"; do
    hash=${row%% *}
    test "${#hash}" -eq 64
    case $hash in *[!0-9a-f]*) exit 1 ;; esac
    file=${row#"$hash  "}
    case $file in ''|*[!A-Za-z0-9_./-]*) exit 1 ;; esac
    case " $must " in *" $file "*) ;; *) exit 1 ;; esac
    case $seen in *" $file "*) exit 1 ;; esac
    seen="$seen$file "
done <SHA256SUMS
for file in $must; do
    case $seen in *" $file "*) ;; *) exit 1 ;; esac
done
sha256sum -c SHA256SUMS
for tool in uname date id uptime whoami; do
    test "$(stat -c '%u:%a' "rboxb/$tool")" = 0:755
    grep -q "  rboxb/$tool\$" SHA256SUMS
done
# Test the actual credential transition before taking down the old desktop.
uid=$(id -u nobody)
test "$uid" -ne 0
setpriv --nnp "$@" /bin/sh -ec '
    test "$(id -u)" = "$1" && test "$(id -gn)" = video || exit 1
    groups=$(id -Gn)
    for g in input audio; do
        case " $groups " in *" $g "*) ;; *) exit 1 ;; esac
    done
    for g in $groups; do case $g in video|input|audio) ;; *) exit 1 ;; esac; done
    grep -q "^NoNewPrivs:[[:space:]]*1$" /proc/self/status
' probe "$uid" 9>&- || { echo "trial user or device groups unavailable" >&2; exit 1; }
test "$(cat /sys/class/net/usb0/carrier)" = 1
if test -p private/control; then unlink private/control; fi
mkfifo private/control
home=/var/lib/rboxb-desktop
volume=
child=
stopping=0
stop_trial() {
    stopping=1
    if test -n "$child"; then kill -TERM "$child" 2>/dev/null || :; fi
}
trial_alive() {
    kill -0 "$child" 2>/dev/null || return 1
    # A waitable zombie may still have a PID. Ignore parentheses in comm.
    if IFS= read -r proc_stat 2>/dev/null <"/proc/$child/stat"; then
        case ${proc_stat##*) } in Z\ *|X\ *) return 1 ;; esac
    fi
    return 0
}
reap() {
    trap '' HUP INT TERM
    stop_trial
    for delay in 1 2 3; do
        trial_alive || break
        sleep 1
    done
    if trial_alive; then kill -KILL "$child" 2>/dev/null || :; fi
    wait "$child" 2>/dev/null || :
    child=
}
restore() {
    trap - EXIT
    trap '' HUP INT TERM
    set +e
    if test -n "$child"; then
        reap
    fi
    if test -n "$volume"; then
        for i in 1 2 3 4 5; do
            if umount "$volume"; then volume=; break; fi
            sleep 1
        done
        if test -n "$volume"; then echo "documents still mounted at $volume" >&2; fi
    fi
    for i in $(seq 1 20); do
        if running && test ! -e "/run/rust-init/svc-start/$old"; then
            echo "original desktop restored"
            test -z "$volume" || exit 1
            return 0
        fi
        if test ! -e "/run/rust-init/svc-start/$old"; then "$init" start "$old"; fi
        sleep 1
    done
    echo "restore pending" >&2
    exit 1
}
trap 'trap "" HUP INT TERM; restore' EXIT
trap stop_trial HUP INT TERM
if test -f "$home/documents.img"; then
    test "$(stat -c '%u:%a' "$home")" = 0:755
    test "$(stat -c '%u:%a:%s' "$home/documents.img")" = 0:600:8388608
    test "$(stat -c '%u:%a' "$home/store")" = 0:755
    if grep -Fq " $home/store " /proc/self/mountinfo; then
        echo "refusing to stack a document mount" >&2
        exit 1
    else
        test "$?" = 1 || exit 1
    fi
    mount -t ext2 -o loop,nosuid,nodev,noexec "$home/documents.img" "$home/store"
    volume=$home/store
    home=$volume
fi
test "$stopping" = 0 || exit 1
"$init" stop "$old"
for i in $(seq 1 15); do
    test "$stopping" = 0 || exit 1
    if grep -q "^$old[[:space:]]*stopped[*][[:space:]]*-" /run/rust-init/status; then
        uptime_seconds() {
            read -r seconds rest </proc/uptime
            echo "${seconds%%.*}"
        }
        run() {
            if test "$duration" -gt 0; then due=$(($(uptime_seconds)+duration)); fi
            # The desktop stays the direct child in both short and view modes.
            exec 8<&0
            "$@" <&8 8<&- &
            child=$!
            exec 8<&-
            if test "$stopping" = 1; then stop_trial; fi
            rc=0
            wait "$child" || rc=$?
            if test "$stopping" = 1; then
                reap
                rc=1
            elif test "$duration" -gt 0 && test "$rc" = 142 && test "$(uptime_seconds)" -ge "$due"; then
                # Linux SIGALRM is the requested completion of a timed trial.
                rc=0
            fi
            child=
            return "$rc"
        }
        if ! test -e "$home"; then mkdir -m 700 "$home"; chmod 755 "$home"; fi
        test -d "$home" && test ! -L "$home" || exit 1
        test "$(stat -c %u "$home")" = 0
        test $((0$(stat -c %a "$home") & 022)) = 0
        if ! test -e "$home/notes"; then
            mkdir -m 700 "$home/notes"
            chown nobody:video "$home/notes"
        fi
        test -d "$home/notes" && test ! -L "$home/notes" || exit 1
        test "$(stat -c %u "$home/notes")" = "$uid"
        test $((0$(stat -c %a "$home/notes") & 077)) = 0
        stamp=${RBD_USB_UTC:-}
        unset RBD_USB_UTC RBD_TIME_BASE
        case $stamp in
            *[!0-9]*) ;;
            ??????????)
                if test "$(date +%s)" -lt 1577836800 && test "$stamp" -ge 1577836800 &&
                   test "$stamp" -lt 4102444800; then
                    export RBD_TIME_BASE=$((stamp-$(uptime_seconds)))
                fi ;;
        esac
        # Each launcher execs its successor. Arm the parent-death guard
        # in the unprivileged session after the last UID change.
        run setpriv --nnp "$@" /bin/sh -c \
            'cd "$1" && exec "$2" --trial "$3" "$4"' trial \
            "$home" "$PWD/rbd-session" "$$" "$duration" 9>&- <>private/control
        exit 0
    fi
    sleep 1
done
exit 1
