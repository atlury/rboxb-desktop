"""Cross-build the optional worker from the separate pinned OS project."""
from pathlib import Path
import runpy, sys
from arm64 import program
import toolchain
from rboxb import CLI, sources

SERVICES=CLI.with_name("rboxb-services")
REVISION="015373a85d5b66fb28908400452a1a138b890a55"

def service_sources(*paths):
    return sources(*paths,repository=SERVICES,revision=REVISION)

if __name__=="__main__":
    if len(sys.argv)!=3 or sys.argv[2] not in ("--linux","--pi"):
        raise SystemExit("usage: services.py OUT --pi|--linux")
    toolchain.compiler()
    out=Path(sys.argv[1]).resolve()
    out.mkdir(parents=True,exist_ok=True)
    with service_sources("build.py","src") as root:
        builder=runpy.run_path(str(root/"build.py"))
        if sys.argv[2]=="--pi":
            for name in ("rbd-services","rbd-seat","rbd-audio","rbd-time"):
                program(name,out,lambda p,n:builder["package"](p,n,True,cli=CLI),help_only=True)
        else:
            for name in ("rbd-services","rbd-seat","rbd-time"):builder["linux"](out,name,cli=CLI)
