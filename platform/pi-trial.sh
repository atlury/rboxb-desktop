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
restore() {
    trap - EXIT HUP INT TERM
    if test -n "$volume"; then umount "$volume" || echo "documents still mounted" >&2; fi
    "$init" start "$old"
    for i in $(seq 1 20); do
        if running && test ! -e "/run/rust-init/svc-start/$old"; then
            echo "original desktop restored"
            return
        fi
        sleep 1
    done
    echo "restore pending" >&2
    "$init" start "$old"
}
trap restore EXIT
trap 'exit 1' HUP INT TERM
if test -f "$home/documents.img"; then
    test "$(stat -c '%u:%a' "$home")" = 0:755
    test "$(stat -c '%u:%a:%s' "$home/documents.img")" = 0:600:8388608
    test "$(stat -c '%u:%a' "$home/store")" = 0:755
    mount -t ext2 -o loop,nosuid,nodev,noexec "$home/documents.img" "$home/store"
    volume=$home/store
    home=$volume
fi
"$init" stop "$old"
for i in $(seq 1 15); do
    if grep -q "^$old[[:space:]]*stopped[*][[:space:]]*-" /run/rust-init/status; then
        run() {
            if test "$duration" -gt 0; then timeout -k 2 "$duration" "$@"; else "$@"; fi
        }
        run setpriv --nnp /usr/bin/python3 -IS -c '
import os, pwd, grp, stat, sys, time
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
os.setgroups(groups)
os.setgid(groups[0])
os.setuid(uid)
os.chdir(home)
# Optional host UTC for display only on boards without a set clock.
stamp=os.environ.pop("RBD_USB_UTC","")
os.environ.pop("RBD_TIME_BASE",None)
if time.time()<1577836800 and stamp.isdecimal() and len(stamp)==10 and 1577836800<=int(stamp)<4102444800:
    os.environ["RBD_TIME_BASE"]=str(int(stamp)-int(time.clock_gettime(time.CLOCK_BOOTTIME)))
os.execv(app,["rbd-session","--trial"])
' "$home" 9>&- <>private/control
        exit 0
    fi
    sleep 1
done
exit 1
