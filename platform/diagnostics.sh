#!/bin/bash
# Build the Terminal applets or explicit diagnostics at the applet revision.
set -euo pipefail
source "$(dirname "$0")/arm64.sh"
terminal='uname id whoami date uptime'
tools="$terminal chroot tar zip unzip rb-seal ps lsblk findmnt free vmstat iostat lsusb ip ss rfkill ntpdig ssh ssh-keygen gpgv zpk"
[[ $# -ge 1 ]] || fail_build "usage: $0 --check | OUT [$tools]"
out=$1; shift
if [[ $out == --check ]]; then
    [[ $# == 0 ]]
    set -- uptime chroot
else
    select_compiler
    mkdir -p "$out"
fi
if [[ $# == 0 ]]; then set -- $terminal; fi
for name do [[ " $tools " == *" $name "* ]] || fail_build "Unknown diagnostic $name"; done
umask 077
work=$(mktemp -d "${TMPDIR:-/tmp}/rbd-diagnostics.XXXXXXXX")
trap 'trap "" HUP INT TERM; rm -rf -- "$work"' EXIT
trap 'exit 1' HUP INT TERM
pinned_sources "$cli" "$APPLET_REV" "$work" toolchain.sh src linux packages vendor zpk
if [[ $out == --check ]]; then
    # Stage only. No binary can be built from the unexpanded ABI template.
    export RBOX_ABI=$work/src/darwin.blood
else
export RBOX_ABI=$work/target-abi
{
    bash "$work/linux/target.sh" --probe
    cat <<'ARM'
#include <pwd.h>
#include <grp.h>
#include <utmp.h>
#include <sys/syscall.h>
#include <sys/vfs.h>
#include <sys/timex.h>
_Static_assert(sizeof(struct statfs)==120 && offsetof(struct statfs,f_type)==0,"filesystem type");
_Static_assert(sizeof(struct timex)==208 && offsetof(struct timex,time)==72 &&
    (ADJ_SETOFFSET|ADJ_NANO)==0x2100,"clock adjustment");
#include <linux/openat2.h>
_Static_assert(O_NOFOLLOW==32768 && O_NONBLOCK==2048 && F_GETFD==1 && O_CLOEXEC==524288,"startup");
_Static_assert(SYS_openat2==437 && RESOLVE_NO_SYMLINKS==4 && sizeof(struct open_how)==24 &&
    offsetof(struct open_how,flags)==0 && offsetof(struct open_how,mode)==8 &&
    offsetof(struct open_how,resolve)==16,"archive path resolution");
_Static_assert(CLOCK_BOOTTIME==7 && sizeof(struct timespec)==16 && offsetof(struct timespec,tv_nsec)==8,"clock");
_Static_assert(sizeof(struct passwd)==48 && offsetof(struct passwd,pw_name)==0 &&
    offsetof(struct passwd,pw_uid)==16 && offsetof(struct passwd,pw_gecos)==24 &&
    sizeof(struct group)==32 && offsetof(struct group,gr_name)==0 && ERANGE==34,"accounts");
_Static_assert(sizeof(struct utmp)==400 && offsetof(struct utmp,ut_type)==0 &&
    offsetof(struct utmp,ut_pid)==4 && offsetof(struct utmp,ut_line)==8 &&
    offsetof(struct utmp,ut_id)==40 && offsetof(struct utmp,ut_user)==44 &&
    offsetof(struct utmp,ut_host)==76 && offsetof(struct utmp,ut_tv)==344 &&
    sizeof(((struct utmp *)0)->ut_tv.tv_sec)==8,"ARM64 session log layout");
ARM
} | builder_child 30 sh -ec 'set -eu
d=$(mktemp -d)
trap '\''trap "" HUP INT TERM; rm -rf "$d"'\'' EXIT; trap "exit 1" HUP INT TERM
aarch64-linux-gnu-gcc -Wall -Werror -x c -o "$d/probe" -
qemu-aarch64 -cpu cortex-a53 -L /usr/aarch64-linux-gnu "$d/probe"' | bash "$work/linux/target.sh" --constants >"$RBOX_ABI"
bash "$work/packages/startup.sh" "$work" "$target_abi"
fi
for name do
    pkg=$(mktemp -d "$work/applet.XXXXXXXX")
    bash "$work/packages/stage.sh" linux "$name" "$pkg" aarch64
    if [[ " $terminal chroot tar zip unzip " != *" $name "* ]]; then
        { echo 'namespace rb'
          sed -nE '/^const O_(DIRECTORY|NOFOLLOW):/{s/^const O_/const /;s/DIRECTORY:/DIR_ONLY:/;p;}' "$RBOX_ABI"
        } >"$pkg/open_flags.blood"
        [[ $(grep -c '^const ' "$pkg/open_flags.blood") == 2 ]]
    fi
    if [[ $name == uptime ]]; then
        grep -Fxq 'const UTMP_WIDE: bool=true' "$pkg/target.blood"
        grep -Fq 'utmp_layout(UTMP_WIDE)' "$pkg/sessions.blood"
        [[ -s $pkg/utmp_layout.blood ]]
        replace_once "$pkg/uptime.blood" 'if p.ids.len()==0 { posix_boot() } else { 0i64 }' '0i64'
        replace_once "$pkg/uptime.blood" 'if elapsed(now,boot) is .Some(n)' '
    let up=elapsed(now,boot)
    if p.ids.len()==0 {
        let .Some(duration)=posix_elapsed() else { return usage_error("system uptime unavailable") }
        up=.Some(duration.sec.to_u64())
    }
    if up is .Some(n)'
    fi
    if [[ $out == --check ]]; then continue; fi
    flag=--help
    if [[ " $terminal " == *" $name "* ]]; then flag=; fi
    arm_link "$pkg" "$out/$name" "$name" "$work/stdio.obj" "$flag"
done
