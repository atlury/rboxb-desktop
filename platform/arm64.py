#!/usr/bin/env python3
"""Cross-build Blood programs for the 4 KiB-page Pi Zero 2 W using Clang and an ARM64 Linux linker."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os, re, subprocess as sp, sys, tarfile, tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
import build

TARGET = "aarch64-unknown-linux-gnu"
LINK = """set -eu
d=$(mktemp -d)
trap 'rm -rf "$d"' EXIT
cd "$d"
tar xf -
aarch64-linux-gnu-gcc -pie -s -Wl,--gc-sections,-z,max-page-size=4096,-z,separate-code,--build-id=none,-z,relro,-z,now,-z,noexecstack *.o -lm -ldl -lpthread -o app
qemu-aarch64 -L /usr/aarch64-linux-gnu -cpu cortex-a53 ./app >/dev/null
cat app"""

def compile_shard(path):
    # Blood 3118b9b4 also embeds the newer ISA in the function attributes.
    ir = path.read_bytes()
    features = b'"target-features"="+v8.2a,+dotprod,+lse"'
    if set(re.findall(rb'"target-features"="[^"]*"', ir)) - {features}:
        raise ValueError(f"review new Blood ARM target features in {path.name}")
    obj = path.with_suffix(".o")
    sp.run(["clang","-x","ir","--target="+TARGET,"-mcpu=cortex-a53","-mno-outline-atomics",
            "-Oz","-Wno-override-module","-ffp-contract=off","-ffunction-sections","-fdata-sections","-fPIC","-c","-","-o",obj],
           input=ir.replace(features,b'').replace(b'"target-cpu"="generic"',b''), check=True, timeout=90)
    return obj

def program(name, output):
    with tempfile.TemporaryDirectory() as tmp, tempfile.TemporaryFile() as buf:
        pkg = Path(tmp)
        build.package(pkg, name)
        build.blood(pkg, "check")
        build.blood(pkg, "build", "--target", TARGET, "--release", "--emit", "ir", "-o", "ir")
        with tarfile.open(fileobj=buf,mode="w") as tar, ThreadPoolExecutor(max_workers=6) as pool:
            for obj in pool.map(compile_shard, sorted((pkg/"ir").glob("*.ll"))):
                tar.add(obj,obj.name)
        buf.seek(0)
        data = sp.check_output(["docker","exec","-i",os.environ["RBD_BUILD_CONTAINER"],"sh","-c",LINK],stdin=buf,timeout=120)
        if not data.startswith(b"\x7fELF\x02\x01") or data[18:20] != b"\xb7\x00":
            raise ValueError("expected little-endian ARM64 ELF")
        with tempfile.NamedTemporaryFile(dir=output, delete=False) as f:
            f.write(data)
        Path(f.name).chmod(0o755)
        Path(f.name).replace(output/name)
        print(name, len(data), flush=True)

if __name__ == "__main__":
    out = Path(sys.argv[1])
    out.mkdir(parents=True, exist_ok=True)
    for name in sys.argv[2:] or build.TARGETS:
        program(name, out)
