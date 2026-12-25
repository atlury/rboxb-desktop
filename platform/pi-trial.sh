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
if ! test -d notes; then
    mkdir notes
    chown nobody:video notes
fi
exec 9>private/lock
flock -n 9 || exit 1
running() { grep -q "^$old[[:space:]]*running[[:space:]]" /run/rust-init/status; }
running
sha256sum -c SHA256SUMS
test "$(cat /sys/class/net/usb0/carrier)" = 1
if test -p private/control; then unlink private/control; fi
mkfifo private/control
restore() {
    trap - EXIT HUP INT TERM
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
"$init" stop "$old"
for i in $(seq 1 15); do
    if grep -q "^$old[[:space:]]*stopped[*][[:space:]]*-" /run/rust-init/status; then
        run() {
            if test "$duration" -gt 0; then timeout -k 2 "$duration" "$@"; else "$@"; fi
        }
        run chpst -u nobody:video setpriv --nnp ./rbd-session --trial \
            9>&- <>private/control
        exit 0
    fi
    sleep 1
done
exit 1
