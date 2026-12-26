"""Build the native Linux desktop using the same Blood sources and pinned A53 profile."""
from pathlib import Path
import re, sys, tarfile, tempfile
from concurrent.futures import ThreadPoolExecutor
from arm64 import TARGET, compile_shard, link_app
import build
from rboxb import include

def signature(args):
    if args=="void":
        return ""
    def llvm(p):
        if "*" in p:
            return "ptr"
        return {"int":"i32","unsigned":"i32","size_t":"i64","uint64_t":"i64"}[p.split()[0]]
    return ", ".join(llvm(p) for p in args.split(","))

header=Path(__file__).with_suffix(".h").read_text()
ABI={name:signature(args) for name,args in re.findall(r"^int rbd_(\w+)\(([^)]*)\);$",header,re.M)}

def package(folder):
    build.TARGETS["rbd-session"] = (build.NATIVE + ["observations","settings","desktop","tray","accessories","utilities","activity","native","extra","documents","panels","pointer","session"], [".Env", ".Fs"])
    apps=re.findall(r'^\s*X\(([A-Z]+),"([^"]+)"\)',(build.ROOT/"platform/apps.h").read_text(),re.M)
    if len(apps)!=27 or len({k for k,_ in apps})!=len(apps) or len({n for _,n in apps})!=len(apps):
        raise ValueError("Check application IDs")
    code=["namespace rbd",f"const APPS: u8={len(apps)}"]
    code.extend(f"const PANEL_{k}: u8={i}" for i,(k,_) in enumerate(apps,1))
    code.append(f"const PANEL_GAME: u8={len(apps)+1}")
    code.append('fn panel_name(id:u8) -> [u8] {\n    if id==PANEL_GAME { return b"Vulkan   F12 capture / release" }')
    code.extend(f'    if id==PANEL_{k} {{ return b"{n}" }}' for k,n in apps)
    (folder/"apps.blood").write_text("\n".join(code)+'\n    b""\n}\n')
    include(folder,"OBSERVATIONS")
    build.package(folder, "rbd-session", '", "'.join("rbd_"+name for name in ABI))

def check_abi(shards):
    actual=set()
    for path in shards:
        for line in path.read_text().splitlines():
            if not re.match(r'^\s*declare\b.*@"?rbd_',line):
                continue
            decl=re.fullmatch(r"declare i32 @rbd_(\w+)\(([^)]*)\)(?: nounwind)?",line)
            if not decl:
                raise ValueError(f"Unexpected session declaration {line}")
            actual.add(decl.groups())
    wanted=set(ABI.items())
    if actual != wanted:
        raise ValueError(f"Check the Blood and C calling conventions. Difference {wanted ^ actual}")

if __name__ == "__main__":
    with tempfile.TemporaryDirectory() as tmp:
        pkg = Path(tmp)
        package(pkg)
        build.blood(pkg, "check")
        print(build.blood(pkg, "test").strip())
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
aarch64-linux-gnu-gcc -Os -mcpu=cortex-a53 -Wall -Werror -Wextra -Wmissing-prototypes -D_FORTIFY_SOURCE=2 \
    -fstack-protector-strong -fPIE -pie -s -ffunction-sections -fdata-sections \
    -Wl,--wrap=fstat,--gc-sections,-z,max-page-size=4096,-z,separate-code,--build-id=none,-z,now,-z,relro,-z,noexecstack \
    -I/usr/include/libdrm platform/hdmi.c platform/input.c platform/panel.c platform/playback.c platform/client-abi/rbd_client.c platform/client-abi/rbd_scene.c \
    *.o -L/usr/lib/aarch64-linux-gnu -ldrm -lasound -lutil -lm -ldl -lpthread -o app
cat app"""
        with tempfile.TemporaryFile() as buf:
            with tarfile.open(fileobj=buf,mode="w") as tar:
                for obj in objs:
                    tar.add(obj,obj.name)
                for src in ["hdmi.c","apps.h","session.h","actions.h","policy.h","display_time.h","metrics.h","counters.h","documents.h","input.c","panel.c","playback.c","client-abi/rbd_scene.c","client-abi/rbd_client.c",
                            "client-abi/rbd_scene.h","client-abi/rbd_client.h"]:
                    tar.add(build.ROOT/"platform"/src,"platform/"+src)
            data=link_app(buf,link,session=True)
        out=Path(sys.argv[1])
        with tempfile.NamedTemporaryFile(dir=out.parent,delete=False) as f:
            f.write(data)
        Path(f.name).chmod(0o755)
        Path(f.name).replace(out)
        print(out.name,len(data))
