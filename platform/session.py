"""Build the native Linux desktop using the same Blood sources and pinned A53 profile."""
from pathlib import Path
import os, re, sys, tarfile, tempfile, subprocess as sp
from concurrent.futures import ThreadPoolExecutor
from arm64 import build, TARGET, compile_shard

# Expected parameter lists for the Linux C ABI. Blood slices lower to pointer AND length.
ABI = {
    "capture":"s", "frame":"s", "extract":"s", "alerts":"", "describe":"s", "minute":"i", "setting":"i", "fetch":"ss", "resize":"iii", "hit":"iii", "cursor":"ii", "start":"i", "launch":"iii", "stop":"i", "next":"s", "input":"is", "copy":"isii",
    "show":"siiii", "connect":"", "look":"", "size":"", "wait":"s", "post":"si", "files":"ssis",
    "note":"isl", "tool":"ss", "button_action":"ssiiii", "tree":"i",
}

def package(folder):
    build.TARGETS["rbd-session"] = (build.CORE_MODULES + ["desktop","tray","accessories","utilities","activity","native","extra","session"], [".Env", ".Fs"])
    build.package(folder, "rbd-session", '", "'.join("rbd_"+name for name in ABI))

def check_abi(shards):
    params = {"s":"ptr, i64", "i":"i32", "l":"i64"}
    wanted = {(name,", ".join(params[t] for t in types)) for name,types in ABI.items()}
    actual = {item for path in shards for item in
              re.findall(r"^declare i32 @rbd_(\w+)\(([^)]*)\)",path.read_text(),re.M)}
    if actual != wanted:
        raise ValueError(f"Check the Blood and C calling conventions. Difference {wanted ^ actual}")

if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        pkg = Path(tmp)
        package(pkg)
        build.blood(pkg, "check")
        build.blood(pkg, "build", "--target", TARGET, "--release", "--emit", "ir", "-o", "ir")
        shards = sorted((pkg/"ir").glob("*.ll"))
        check_abi(shards)
        with ThreadPoolExecutor(max_workers=6) as pool:
            objs = list(pool.map(compile_shard, shards))
        link = """set -eu
d=$(mktemp -d)
trap 'rm -rf "$d"' EXIT
cd "$d"
tar xf -
aarch64-linux-gnu-gcc -Os -mcpu=cortex-a53 -Wall -Werror -Wextra -D_FORTIFY_SOURCE=2 \
    -fstack-protector-strong -fPIE -pie -s -ffunction-sections -fdata-sections \
    -Wl,--gc-sections,-z,max-page-size=4096,-z,separate-code,-z,now,-z,relro,-z,noexecstack \
    -I/tmp/pi -I/usr/include/libdrm platform/hdmi.c platform/input.c platform/panel.c platform/playback.c platform/client-abi/*.c \
    *.o -Wl,-rpath-link,/tmp -L/tmp -ldrm -lasound -lutil -lm -ldl -lpthread -o app
cat app"""
        with tempfile.TemporaryFile() as buf:
            with tarfile.open(fileobj=buf,mode="w") as tar:
                for obj in objs:
                    tar.add(obj,obj.name)
                for src in ["hdmi.c","display_time.h","metrics.h","counters.h","documents.h","input.c","panel.c","playback.c","client-abi/rbd_scene.c","client-abi/rbd_client.c",
                            "client-abi/rbd_scene.h","client-abi/rbd_client.h"]:
                    tar.add(build.ROOT/"platform"/src,"platform/"+src)
            buf.seek(0)
            data=sp.check_output(["docker","exec","-i",os.environ["RBD_BUILD_CONTAINER"],
                                  "sh","-c",link],stdin=buf,timeout=120)
        if data[:6]!=b"\x7fELF\x02\x01" or data[18:20]!=b"\xb7\x00":
            raise ValueError("expected little-endian ARM64 ELF")
        out=Path(sys.argv[1])
        with tempfile.NamedTemporaryFile(dir=out.parent,delete=False) as f:
            f.write(data)
        Path(f.name).chmod(0o755)
        Path(f.name).replace(out)
        print(out.name,len(data))
