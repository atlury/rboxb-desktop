"""Build the optional, per-window OS adapter separately from the renderer."""
from pathlib import Path
import shutil, sys, tempfile
from arm64 import program
import build

def package(p,name):
    shutil.copyfile(Path(__file__).with_suffix(".blood"),p/"main.blood")
    (p/"package.blood").write_text('Package { name:"actions",entry:"actions.main",caps:[.Env,.Fs,.Stdio,.Process],ffi:Ffi { symbols:["recv","send","geteuid","fcntl"] } }\n')
    print(build.blood(p,"test").strip())

if __name__=="__main__":
    out=Path(sys.argv[1]).resolve()
    out.mkdir(parents=True,exist_ok=True)
    if sys.argv[2:]==["--pi"]:
        program("rbd-services",out,package,help_only=True)
    elif sys.argv[2:]==["--linux"]:
        with tempfile.TemporaryDirectory() as tmp:
            p=Path(tmp)
            package(p,"rbd-services")
            build.blood(p,"build","--target","x86_64-unknown-linux-gnu","--release","--opt","z","-o","rbd-services")
            with tempfile.NamedTemporaryFile(dir=out,delete=False) as f:
                f.write((p/"rbd-services").read_bytes())
            Path(f.name).chmod(0o755)
            Path(f.name).replace(out/"rbd-services")
    else:
        raise SystemExit("usage: services.py OUT --pi|--linux")
