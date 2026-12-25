"""Build the five standalone Terminal tools from the adjacent rboxb checkout."""
import importlib.util, os, subprocess as sp, sys, tempfile
from pathlib import Path
from arm64 import program, builder

ROOT=Path(__file__).resolve().parents[2]/"rboxb"
REVISION="f1a7361feab41e619c140c25a78857d32b36c346"
if (sp.check_output(["git","-C",ROOT,"rev-parse","HEAD"],text=True).strip()!=REVISION or
    sp.check_output(["git","-C",ROOT,"status","--porcelain","--","build.py","linux","src"])):
    raise SystemExit("Expected clean rboxb diagnostic sources at "+REVISION)
sys.path.insert(0,str(ROOT))
from linux import target
spec=importlib.util.spec_from_file_location("cli",ROOT/"build.py")
cli=importlib.util.module_from_spec(spec)
spec.loader.exec_module(cli)
TOOLS=("uname","id","whoami","date","uptime")

def probe(*args,data):
    cmd="""set -eu
d=$(mktemp -d)
trap 'rm -rf "$d"' EXIT
aarch64-linux-gnu-gcc -Wall -Werror -x c -o "$d/probe" -
qemu-aarch64 -cpu cortex-a53 -L /usr/aarch64-linux-gnu "$d/probe" """
    return sp.check_output(builder("sh","-ec",cmd),
                           input=data,timeout=30)

def prepare(folder,name):
    cli.package(folder,name)
    target.adapt(folder,name)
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

def build_tools(out):
    out.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory() as temp:
        abi=Path(temp)/"target-abi"
        abi.write_text(target.constants(probe))
        previous=os.environ.get("RBOX_ABI")
        # Reuse the account shims only. No x86-64 file wrappers.
        src=(ROOT/"linux/abi.c").read_text()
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
            for name in TOOLS:
                program(name,out,prepare,bridge)
        finally:
            if previous is None:
                os.environ.pop("RBOX_ABI",None)
            else:
                os.environ["RBOX_ABI"]=previous

if __name__=="__main__":
    build_tools(Path(sys.argv[1]))
