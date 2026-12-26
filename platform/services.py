"""Cross-build the optional worker from the separate pinned OS project."""
from pathlib import Path
import runpy, sys
from arm64 import program
from rboxb import CLI, sources

SERVICES=CLI.with_name("rboxb-services")
REVISION="a9004fd9dd77b85e8e7ca7c5f9a369d781e18ef9"

def service_sources(*paths):
    return sources(*paths,repository=SERVICES,revision=REVISION)

if __name__=="__main__":
    if len(sys.argv)!=3 or sys.argv[2] not in ("--linux","--pi"):
        raise SystemExit("usage: services.py OUT --pi|--linux")
    out=Path(sys.argv[1]).resolve()
    out.mkdir(parents=True,exist_ok=True)
    with service_sources("build.py","src") as root:
        builder=runpy.run_path(str(root/"build.py"))
        if sys.argv[2]=="--pi":
            for name in ("rbd-services","rbd-seat","rbd-audio"):
                program(name,out,lambda p,n:builder["package"](p,n,True),help_only=True)
        else:
            for name in ("rbd-services","rbd-seat"):builder["linux"](out,name)
