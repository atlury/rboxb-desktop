"""Build the five Terminal tools by default. Other applets are separate test targets."""
import os, subprocess as sp, sys, tempfile
from pathlib import Path
from arm64 import program, builder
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
        src=target.replace(f.read_text(),"if p.ids.len()==0 { Load.boot() } else { 0i64 }","0i64")
        f.write_text(target.replace(src,"if elapsed(now,boot) is .Some(n)", """
    let up=elapsed(now,boot)
    if p.ids.len()==0 {
        let duration=Load.boot()
        if duration<0 { return usage_error("system uptime unavailable") }
        up=.Some(duration.to_u64())
    }
    if up is .Some(n)"""))

def build_tools(out,tools):
    out.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory() as temp:
        abi=Path(temp)/"target-abi"
        abi.write_text(target.constants(probe))
        previous=os.environ.get("RBOX_ABI")
        # Pull the private path wrappers and account shims from the same CLI revision.
        src=(ROOT/"linux/abi.c").read_text()
        if "rb-seal" in tools:
            from linux.seal_check import register
            register()
        archive=Path(temp)/"archive.c"
        archive.write_text(src[src.index("#define _GNU_SOURCE"):src.index("_Static_assert")]+
            src[src.index("static int error("):src.index("/* Preserve byte lengths")]+
            src[src.index("/* Private flags"):src.index("int __wrap_fchmod")]+
            src[src.index("int __real_open("):src.index("#include <sys/xattr.h>")])
        bridge=Path(temp)/"bridge.c"
        bridge.write_text(src[src.index("#define _GNU_SOURCE"):src.index("_Static_assert")]+
            src[src.index("_Static_assert(sizeof(struct passwd)"):src.index("_Static_assert(sizeof(struct utmp)")]+
            src[src.index("const char *rb_user"):src.index("/* Private flags")]+
            """
#include <time.h>
int64_t rb_boot(void) {
    struct timespec up;
    return clock_gettime(CLOCK_BOOTTIME,&up)?-1:up.tv_sec;
}
_Static_assert(sizeof(struct utmp)==400 && offsetof(struct utmp,ut_type)==0 &&
    offsetof(struct utmp,ut_pid)==4 && offsetof(struct utmp,ut_line)==8 &&
    offsetof(struct utmp,ut_id)==40 && offsetof(struct utmp,ut_user)==44 &&
    offsetof(struct utmp,ut_host)==76 && offsetof(struct utmp,ut_tv)==344 &&
    sizeof(((struct utmp *)0)->ut_tv.tv_sec)==8,"ARM64 session log layout");
""")
        try:
            os.environ["RBOX_ABI"]=str(abi)
            for name in tools:
                shim=bridge if name in TERMINAL else archive if name in ARCHIVES else None
                program(name,out,prepare,shim,help_only=name not in TERMINAL,
                        compiler=v.build.blood,startup=ROOT/"linux/stdio.c")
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
