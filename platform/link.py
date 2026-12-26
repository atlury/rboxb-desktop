"""Build the optional desktop SSH subsystem from pinned rboxb Blood modules."""
import subprocess as sp, sys, tempfile
from pathlib import Path
from arm64 import build, program

REVISION="f1a7361feab41e619c140c25a78857d32b36c346"
CLI=build.ROOT.parent/"rboxb"

def prepare(pkg,name):
    streaming=name=="rbd-stream"
    if streaming:
        build.package(pkg,"rbd-view")
        (pkg/"view_main.blood").unlink()
        (pkg/"stream_test.blood").write_bytes((build.ROOT/"tests/stream_test.blood").read_bytes())
    for mod in ("mlcommon","kem","signature","packet","exchange"):
        data=sp.check_output(["git","-C",CLI,"show",f"{REVISION}:linux/{mod}.blood"])
        (pkg/(mod+".blood")).write_bytes(data)
    files=["channel","stream","seat","scanlines","edge","media","mixer"] if streaming else ["channel","link"]
    for mod in files:
        (pkg/(mod+".blood")).write_bytes((build.ROOT/"platform"/(mod+".blood")).read_bytes())
    extra=',"setrlimit"' if streaming else ""
    (pkg/"package.blood").write_text('Package { name: "rb", entry: "rb.main", caps: [.Env,.Stdio], ffi: Ffi { symbols: ["getentropy","poll","clock_gettime"'+extra+'] } }\n')

if __name__=="__main__":
    if len(sys.argv)<2 or set(sys.argv[2:])-{"--stream","--pi"}:
        raise SystemExit("usage: link.py OUT [--stream] [--pi]")
    out=Path(sys.argv[1]).resolve()
    out.mkdir(parents=True,exist_ok=True)
    name="rbd-stream" if "--stream" in sys.argv else "rbd-link"
    if "--pi" in sys.argv:
        program(name,out,prepare)
    else:
        with tempfile.TemporaryDirectory(dir=out) as tmp:
            pkg=Path(tmp)
            prepare(pkg,name)
            build.blood(pkg,"check")
            if name=="rbd-stream": print(build.blood(pkg,"test").strip())
            build.blood(pkg,"build","--release","--opt","z","-o",str(pkg/name))
            (pkg/name).replace(out/name)
