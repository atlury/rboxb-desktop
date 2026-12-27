"""Build the five Terminal tools by default. Other applets are separate test targets."""
import os, subprocess as sp, sys, tempfile
from pathlib import Path
from arm64 import TARGET, program, builder
import toolchain
from rboxb import sources

TERMINAL=("uname","id","whoami","date","uptime")
ARCHIVES=("tar","zip","unzip")
TOOLS=TERMINAL+ARCHIVES+("rb-seal",)+("ps","lsblk","findmnt","free","vmstat","iostat","lsusb","ip","ss","rfkill","ntpdig","ssh","ssh-keygen","gpgv","zpk")

def probe(*args,data):
    cmd="""set -eu
d=$(mktemp -d)
trap 'rm -rf "$d"' EXIT
aarch64-linux-gnu-gcc -Wall -Werror -x c -o "$d/probe" -
qemu-aarch64 -cpu cortex-a53 -L /usr/aarch64-linux-gnu "$d/probe" """
    data+=b"""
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
"""
    return sp.check_output(builder("sh","-ec",cmd),
                           input=data,timeout=30)

def prepare(folder,name):
    if name=="zpk":
        sys.path.insert(0,str(ROOT/"zpk"))
        try:
            from zpk.check import package
            package(folder,"aarch64")
        finally:
            sys.path.pop(0)
    else:
        v.prepare(folder,name)
    if name not in TERMINAL+ARCHIVES:
        target_flags=Path(os.environ["RBOX_ABI"]).read_text().splitlines()
        flags=[line.replace("const O_","const ") for line in target_flags if line.startswith(("const O_DIRECTORY:","const O_NOFOLLOW:"))]
        if len(flags)!=2: raise ValueError("Missing ARM64 open flags")
        (folder/"open_flags.blood").write_text("namespace rb\n"+"\n".join(flags).replace("DIRECTORY:", "DIR_ONLY:")+"\n")
    if name=="uptime":
        f=folder/"sessions.blood"
        src=f.read_text().replace("384","400")
        src=target.replace(src,"word(b,340,4)","word(b,344,8)")
        src=target.replace(src,"        if sec >= 2147483648 { sec -= 4294967296 }","")
        # A Pi without a set wall clock can have boot time zero. Use elapsed
        # kernel time directly for the live machine, keeping file semantics.
        f.write_text(src)
        f=folder/"uptime.blood"
        src=target.replace(f.read_text(),"if p.ids.len()==0 { posix_boot() } else { 0i64 }","0i64")
        f.write_text(target.replace(src,"if elapsed(now,boot) is .Some(n)", """
    let up=elapsed(now,boot)
    if p.ids.len()==0 {
        let .Some(duration)=posix_elapsed() else { return usage_error("system uptime unavailable") }
        up=.Some(duration.sec.to_u64())
    }
    if up is .Some(n)"""))

def build_tools(out,tools):
    out.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory() as temp:
        abi=Path(temp)/"target-abi"
        abi.write_text(target.constants(probe))
        previous=os.environ.get("RBOX_ABI")
        startup=v.build.startup(Path(temp),TARGET)
        if "rb-seal" in tools:
            from linux.seal_check import register
            register()
        try:
            os.environ["RBOX_ABI"]=str(abi)
            for name in tools:
                program(name,out,prepare,help_only=name not in TERMINAL,
                        compiler=v.build.blood,startup=startup)
        finally:
            if previous is None:
                os.environ.pop("RBOX_ABI",None)
            else:
                os.environ["RBOX_ABI"]=previous

if __name__=="__main__":
    if len(sys.argv)<2 or set(sys.argv[2:])-set(TOOLS):
        raise SystemExit("usage: python3 -B platform/diagnostics.py OUT ["+" ".join(TOOLS)+"]")
    toolchain.compiler()
    with sources("build.py","src","linux","vendor","zpk","tests","inventory.txt") as ROOT:
        sys.path.insert(0,str(ROOT))
        from linux import verify as v, target
        if v.build.ROOT!=ROOT: raise ValueError("Expected pinned applet build")
        v.toolchain()
        build_tools(Path(sys.argv[1]),sys.argv[2:] or TERMINAL)
