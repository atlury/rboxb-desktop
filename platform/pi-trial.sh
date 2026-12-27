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
python3 -IS -c '
import os, re, stat
names=set("rbd-session trial rboxb/uname rboxb/date rboxb/id rboxb/uptime rboxb/whoami".split())
if os.path.lexists("rbd-audio"):
    a=os.lstat("rbd-audio")
    if not stat.S_ISREG(a.st_mode) or a.st_uid or a.st_nlink!=1 or stat.S_IMODE(a.st_mode)!=0o755:
        raise SystemExit("invalid audio worker")
    names.add("rbd-audio")
for line in open("SHA256SUMS",encoding="ascii"):
    m=re.fullmatch(r"[a-f0-9]{64}  (\S+)\n?",line)
    if not m or m[1] not in names: raise SystemExit("invalid trial manifest")
    names.remove(m[1])
if names: raise SystemExit("incomplete trial manifest")
'
sha256sum -c SHA256SUMS
for tool in uname date id uptime whoami; do
    test "$(stat -c '%u:%a' "rboxb/$tool")" = 0:755
    grep -q "  rboxb/$tool\$" SHA256SUMS
done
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
reap() {
    trap '' HUP INT TERM
    stop_trial
    for delay in 1 2 3; do
        kill -0 "$child" 2>/dev/null || break
        sleep 1
    done
    if kill -0 "$child" 2>/dev/null; then kill -KILL "$child" 2>/dev/null || :; fi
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
trap restore EXIT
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
        run setpriv --nnp /usr/bin/python3 -IS -c '
import ctypes, os, pwd, grp, signal, stat, sys, time
uid=pwd.getpwnam("nobody").pw_uid
groups=[grp.getgrnam(g).gr_gid for g in ("video","input","audio")]
home=sys.argv[1]
app=os.getcwd()+"/rbd-session"
try:
    os.mkdir(home,0o700)
    os.chmod(home,0o755)
except FileExistsError:
    pass
s=os.lstat(home)
if not stat.S_ISDIR(s.st_mode) or s.st_uid or s.st_mode&0o022:
    raise SystemExit("invalid document root")
try:
    os.mkdir(home+"/notes",0o700)
    os.chown(home+"/notes",uid,groups[0])
except FileExistsError:
    pass
s=os.lstat(home+"/notes")
if not stat.S_ISDIR(s.st_mode) or s.st_uid!=uid or s.st_mode&0o077:
    raise SystemExit("invalid notes directory")
os.setgroups(groups)
os.setgid(groups[0])
os.setuid(uid)
prctl=ctypes.CDLL(None).prctl
prctl.argtypes=[ctypes.c_int]+[ctypes.c_ulong]*4
prctl.restype=ctypes.c_int
if prctl(1,signal.SIGKILL,0,0,0) or os.getppid()!=int(sys.argv[3]):
    raise SystemExit("trial parent unavailable")
os.chdir(home)
# Optional host UTC for display only on boards without a set clock.
stamp=os.environ.pop("RBD_USB_UTC","")
os.environ.pop("RBD_TIME_BASE",None)
if time.time()<1577836800 and stamp.isdecimal() and len(stamp)==10 and 1577836800<=int(stamp)<4102444800:
    os.environ["RBD_TIME_BASE"]=str(int(stamp)-int(time.clock_gettime(time.CLOCK_BOOTTIME)))
if int(sys.argv[2]):
    signal.signal(signal.SIGALRM,signal.SIG_DFL)
    signal.alarm(int(sys.argv[2]))
os.execv(app,["rbd-session","--trial"])
' "$home" "$duration" "$$" 9>&- <>private/control
        exit 0
    fi
    sleep 1
done
exit 1
