"""Build the optional desktop SSH subsystem from pinned rboxb Blood modules."""
import sys, tempfile
from pathlib import Path
from arm64 import program
import build

from rboxb import include
from services import service_sources

def prepare(pkg,name):
    streaming=name in ("rbd-stream","rbd-stream-fd")
    if streaming:
        with service_sources("src/net/endpoint.blood") as tree:
            (pkg/"endpoint.blood").write_bytes((tree/"src/net/endpoint.blood").read_bytes())
        direct="true" if name=="rbd-stream" else "false"
        (pkg/"transport.blood").write_text(f"namespace rb\nconst DIRECT_TCP:bool={direct}\n")
        build.package(pkg,"rbd-view")
        (pkg/"view_main.blood").unlink()
        (pkg/"stream_test.blood").write_bytes((build.ROOT/"tests/stream_test.blood").read_bytes())
    include(pkg,"DESKTOP_CHANNEL")
    files=["channel","stream","seat","scanlines","edge","media","mixer"] if streaming else ["channel","link"]
    for mod in files:
        (pkg/(mod+".blood")).write_bytes((build.ROOT/"platform"/(mod+".blood")).read_bytes())
    extra=',"setrlimit","close"' if streaming else ""
    (pkg/"package.blood").write_text('Package { name: "rb", entry: "rb.main", caps: [.Env,.Stdio], ffi: Ffi { symbols: ["getentropy","poll","clock_gettime"'+extra+'] } }\n')

if __name__=="__main__":
    if len(sys.argv)<2 or set(sys.argv[2:])-{"--stream","--pi","--fd-only"} or ("--fd-only" in sys.argv and "--stream" not in sys.argv):
        raise SystemExit("usage: link.py OUT [--stream [--fd-only]] [--pi]")
    out=Path(sys.argv[1]).resolve()
    out.mkdir(parents=True,exist_ok=True)
    name="rbd-stream-fd" if "--fd-only" in sys.argv else "rbd-stream" if "--stream" in sys.argv else "rbd-link"
    if "--pi" in sys.argv:
        program(name,out,prepare)
    else:
        with tempfile.TemporaryDirectory(dir=out) as tmp:
            pkg=Path(tmp)
            prepare(pkg,name)
            build.blood(pkg,"check")
            if name.startswith("rbd-stream"): print(build.blood(pkg,"test").strip())
            build.blood(pkg,"build","--release","--opt","z","-o",str(pkg/name))
            (pkg/name).replace(out/name)
