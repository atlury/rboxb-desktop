"""Build the optional desktop SSH subsystem from pinned rboxb Blood modules."""
import subprocess as sp, sys, tempfile
from pathlib import Path
from arm64 import build, program

REVISION="f1a7361feab41e619c140c25a78857d32b36c346"
CLI=build.ROOT.parent/"rboxb"

def prepare(pkg,name):
    for mod in ("mlcommon","kem","signature","packet","exchange"):
        data=sp.check_output(["git","-C",CLI,"show",f"{REVISION}:linux/{mod}.blood"])
        (pkg/(mod+".blood")).write_bytes(data)
    (pkg/"link.blood").write_bytes((build.ROOT/"platform/link.blood").read_bytes())
    (pkg/"package.blood").write_text('Package { name: "rb", entry: "rb.main", caps: [.Env,.Stdio], ffi: Ffi { symbols: ["getentropy","poll"] } }\n')

if __name__=="__main__":
    out=Path(sys.argv[1]).resolve()
    out.mkdir(parents=True,exist_ok=True)
    if sys.argv[2:]==["--pi"]:
        program("rbd-link",out,prepare)
    else:
        with tempfile.TemporaryDirectory() as tmp:
            pkg=Path(tmp)
            prepare(pkg,"rbd-link")
            build.blood(pkg,"check")
            build.blood(pkg,"build","--release","--opt","z","-o",str(out/"rbd-link"))
