#!/usr/bin/env python3
"""Cross-build Blood programs for the 4 KiB-page Pi Zero 2 W using Clang and an ARM64 Linux linker."""
from concurrent.futures import ThreadPoolExecutor
from pathlib import Path
import os, re, subprocess as sp, sys, tarfile, tempfile

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
TARGET = "aarch64-unknown-linux-gnu"
def builder(*args):
    image=os.environ.get("RBD_BUILD_IMAGE","")
    if not re.fullmatch(r"sha256:[0-9a-f]{64}",image):
        raise ValueError("Set RBD_BUILD_IMAGE to the approved immutable builder image ID")
    return ["docker","run","--rm","-i","--network=none","--read-only","--cap-drop=ALL",
            "--user=65534:65534","--security-opt=no-new-privileges","--pids-limit=128",
            "--tmpfs=/tmp:rw,exec,nosuid,nodev,size=384m",image,*args]

def check_elf(report, session, audio=False):
    needed=set(re.findall(r"\(NEEDED\).*?\[([^]]+)\]",report))
    allowed={"libc.so.6","libm.so.6","ld-linux-aarch64.so.1","libgcc_s.so.1"}
    if audio: allowed.add("libasound.so.2")
    if session: allowed.add("libdrm.so.2")
    if (not re.search(r"Machine:\s+AArch64",report) or not re.search(r"Type:\s+DYN",report)
        or not re.search(r"GNU_STACK\s+.*\sRW\s+0x",report) or "GNU_RELRO" not in report
        or not re.search(r"\(FLAGS_1\)(?=.*\bNOW\b).*\bPIE\b",report)
        or re.search(r"\((?:RPATH|RUNPATH|TEXTREL)\)|\bRWE\b",report)
        or "libc.so.6" not in needed or not needed<=allowed):
        raise ValueError("Unexpected ARM64 ELF layout, dependencies or hardening")

def link_app(buf, script, session=False, audio=False):
    buf.seek(0)
    # The session also compiles six C translation units in the emulated builder.
    data=sp.check_output(builder("sh","-ec",script),stdin=buf,timeout=300 if session else 120)
    if data[:6]!=b"\x7fELF\x02\x01" or data[18:20]!=b"\xb7\x00":
        raise ValueError("expected little-endian ARM64 ELF")
    report=sp.check_output(builder("sh","-ec","cat >/tmp/app; aarch64-linux-gnu-readelf -Whld /tmp/app"),input=data,timeout=30)
    check_elf(report.decode(),session,audio)
    return data

LINK = """set -eu
d=$(mktemp -d)
trap 'rm -rf "$d"' EXIT
cd "$d"
tar xf -
startup=
for source in stdio.c bridge.c; do
    test -f "$source" || continue
    object=bridge.o
    # Keep the CLI constructor out of the glob and ahead of the Blood runtime.
    if test "$source" = stdio.c; then startup=stdio.obj; object=$startup; fi
    aarch64-linux-gnu-gcc -Os -Wall -Wextra -Werror -fPIE -ffunction-sections -fdata-sections -fstack-protector-strong -D_FORTIFY_SOURCE=2 -c "$source" -o "$object"
done
aarch64-linux-gnu-gcc -pie -s -Wl,--gc-sections,-z,max-page-size=4096,-z,separate-code,--build-id=none,-z,relro,-z,now,-z,noexecstack $startup *.o $libs -lm -ldl -lpthread -o app
# Check each program's startup contract on the target ISA.
rc=0
qemu-aarch64 -L /usr/aarch64-linux-gnu -cpu cortex-a53 ./app $args </dev/null >/dev/null || rc=$?
test "$rc" = "$expected"
if test -n "$startup"; then
    rc=0
    qemu-aarch64 -L /usr/aarch64-linux-gnu -cpu cortex-a53 ./app $args </dev/null >&- 2>/dev/null || rc=$?
    test "$rc" = 1
fi
cat app"""

def a53_ir(ir):
    def rewrite(match):
        line=match[0]
        # Retain the optional instruction flag only on Blood's getauxval-
        # dispatched routines. Never raise the baseline ISA of the binary.
        def feature(attr):
            key,value=attr.groups()
            if (key,value) in {(b"target-features",b"+v8.2a,+dotprod,+lse"),(b"target-cpu",b"generic")}:
                return b""
            optional={
                b"+sha2": {b"sha256_arm",b"sha1_arm"},
                b"+sha3": {b"sha512_arm"},
                b"+aes": {b"aes_ctr_arm",b"aes_ctr_mk_arm",b"crc32_arm_clmul",b"crc32_arm_clmul_fold",
                          b"crc32_ieee_arm",b"ghash_arm",b"ghash_bswap16",b"ghash_gmul1",b"ghash_gred",b"ghash_pows_arm"},
            }
            feature=value.removeprefix(b"+v8.2a,+dotprod,+lse,")
            if key==b"target-features" and feature!=value and feature in optional:
                group=line.split()[1]
                users=re.findall(rb"^define internal fastcc [^@\n]+@__blood_(\w+)\([^\n]* "+group+rb" ",ir,re.M)
                if users and set(users)<=optional[feature] and len(users)==len(re.findall(rb"^define .*? "+group+rb"\b",ir,re.M)):
                    return b'"target-features"="'+feature+b'"'
            raise ValueError(f"Review new Blood target attributes {attr[0]}")
        return re.sub(rb'"(target-(?:cpu|features))"="([^"]*)"',feature,line)
    result=re.sub(rb"^attributes #[0-9]+ = \{[^{}\n]*\}$",rewrite,ir,flags=re.M)
    if re.search(rb'"target-(?:cpu|features)"=',re.sub(rb'^attributes #[0-9]+ = \{[^{}\n]*\}$',b"",result,flags=re.M)):
        raise ValueError("Unexpected target attribute location")
    return result

def compile_shard(path):
    # Blood 8abc57c9 also embeds the newer ISA in the function attributes.
    ir = path.read_bytes()
    obj = path.with_suffix(".o")
    sp.run(["clang","-x","ir","--target="+TARGET,"-mcpu=cortex-a53","-mno-outline-atomics",
            "-Oz","-Wno-override-module","-ffp-contract=off","-ffunction-sections","-fdata-sections","-fPIC","-c","-","-o",obj],
           input=a53_ir(ir),check=True,timeout=90)
    return obj

def program(name, output, prepare=None, shim=None, *, help_only=False, compiler=None, startup=None):
    if compiler is None:
        import build
        compiler=build.blood
        if prepare is None: prepare=build.package
    audio=name in ("rbd-present","rbd-audio")
    presenter=name in ("rbd-present","rbd-present-ipc")
    expect=int(presenter or name=="rbd-view")
    with tempfile.TemporaryDirectory() as tmp, tempfile.TemporaryFile() as buf:
        pkg = Path(tmp)
        prepare(pkg, name)
        compiler(pkg, "check")
        compiler(pkg, "build", "--target", TARGET, "--release", "--emit", "ir", "-o", "ir")
        with tarfile.open(fileobj=buf,mode="w") as tar, ThreadPoolExecutor(max_workers=6) as pool:
            for obj in pool.map(compile_shard, sorted((pkg/"ir").glob("*.ll"))):
                tar.add(obj,obj.name)
            if startup:
                tar.add(startup,"stdio.c")
            if shim:
                tar.add(shim,"bridge.c")
                if presenter:
                    tar.add(shim.with_suffix(".h"),"rbd_client.h")
        flags="libs=-lasound\n" if audio else "libs=\n"
        if name in ("tar","zip","unzip"):
            flags+="libs=-Wl,--wrap=openat,--wrap=open\n"
        flags+=f"expected={expect}\nargs="+("--help" if help_only else "")+"\n"
        data=link_app(buf,flags+LINK,audio=audio)
        with tempfile.NamedTemporaryFile(dir=output, delete=False) as f:
            f.write(data)
        Path(f.name).chmod(0o755)
        Path(f.name).replace(output/name)
        print(name, len(data), flush=True)

if __name__ == "__main__":
    import build
    out = Path(sys.argv[1])
    out.mkdir(parents=True, exist_ok=True)
    for name in sys.argv[2:] or build.TARGETS:
        program(name, out)
