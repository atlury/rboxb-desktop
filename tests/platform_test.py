"""Host-side build, local adapter and process cleanup regression checks."""
from pathlib import Path
from types import SimpleNamespace
from unittest.mock import AsyncMock, Mock, patch
import asyncio, os, pty, subprocess, sys, tempfile

sys.path.insert(0,str(Path(__file__).resolve().parents[1]/"platform"))
import arm64, session, pty_term, toolchain
with patch.dict(os.environ,XDG_RUNTIME_DIR=""):
    import olo_daemon as agent

def refused(kind, run):
    try:
        run()
    except kind:
        return
    raise AssertionError("expected refusal")

for modules in [session.build.NATIVE, *(session.build.TARGETS[name][0] for name in ("rbd-view","rbd-render","olo-screen"))]:
    assert not set(modules)&{"auth","share","pqc","mldsa","pqc_wire","enterprise_rt"}
assert agent.DEFAULT_SOCK.is_absolute()
async def exchange(data):
    reader=asyncio.StreamReader()
    reader.feed_data(data)
    reader.feed_eof()
    worker=SimpleNamespace(stdin=SimpleNamespace(write=Mock(),drain=AsyncMock()),stdout=reader)
    return await agent.exchange(worker,b"windows")
with patch.object(agent,"MAX_REPLY",4):
    assert asyncio.run(exchange(b"abc\nEND\n"))==b"abc\n"
    for message in (b"abcd\nEND\n",b"PNG +3\nabc",b"PNG  3\nabc"):
        refused(ValueError,lambda:asyncio.run(exchange(message)))

refused(ValueError,lambda:pty_term.run_in_pty([sys.executable,"-c","import os; os.write(1, b'x'*70000)"]))
fds=pty.openpty()
try:
    with patch.object(pty,"openpty",return_value=fds):
        refused(OSError,lambda:pty_term.run_in_pty(["/nonexistent/desktop-test"]))
    for fd in fds:
        refused(OSError,lambda:os.fstat(fd))
finally:
    for fd in fds:
        try: os.close(fd)
        except OSError: pass
refused(subprocess.TimeoutExpired,lambda:pty_term.run_in_pty([sys.executable,"-c","import time; time.sleep(5)"],0.1))

with tempfile.TemporaryDirectory() as tmp:
    fake=Path(tmp)/"blood"
    fake.write_bytes(b"fixture")
    refused(SystemExit,lambda:toolchain.checked(fake.parent))
    store=Path(tmp)/"std-store"
    store.mkdir()
    (store/"core").write_bytes(b"fixture")
    baseline=toolchain.store_hash(fake.parent)
    (store/"extra").write_bytes(b"extra")
    assert toolchain.store_hash(fake.parent)!=baseline
    (store/"alias").symlink_to(store/"core")
    refused(SystemExit,lambda:toolchain.store_hash(fake.parent))
    with patch.dict(os.environ,BLOOD_TOOLCHAIN_AUTO="1"):
        refused(SystemExit,toolchain.compiler)
    path=Path(tmp)/"ffi.ll"
    declarations="".join(f"declare i32 @rbd_{name}({args}) nounwind nonlazybind\n" for name,args in session.ABI.items())
    path.write_text(declarations)
    session.check_abi([path])
    for decl in ("i64 @rbd_other()", "noundef i32 @rbd_other()", "i32 @rbd_alerts(...)"):
        path.write_text(declarations+"declare "+decl+" nounwind nonlazybind\n")
        refused(ValueError,lambda:session.check_abi([path]))
    for attributes in ("nounwind", "nounwind nonlazybind extra"):
        path.write_text(declarations.replace("nounwind nonlazybind",attributes,1))
        refused(ValueError,lambda:session.check_abi([path]))
    link=Path(tmp)/"alias"
    link.symlink_to(tmp)
    refused(SystemExit,lambda:asyncio.run(agent.serve("unused",link/"agent.sock")))

attributes=b'attributes #1 = { "target-cpu"="generic" "target-features"="+v8.2a,+dotprod,+lse" }'
assert arm64.a53_ir(attributes)==b'attributes #1 = {   }'
refused(ValueError,lambda:arm64.a53_ir(attributes.replace(b"+lse",b"+new")))
for feature,fn in [(b"+aes",b"aes_ctr_arm"),(b"+sha2",b"sha256_arm"),(b"+sha2",b"sha1_arm"),
                   (b"+sha3",b"sha512_arm"),(b"+aes",b"crc32_arm_clmul_fold"),(b"+aes",b"crc32_ieee_arm")]:
    group=attributes.replace(b"+lse",b"+lse,"+feature)
    use=b"define internal fastcc void @__blood_"+fn+b"() #1 { ret void }\n"
    assert arm64.a53_ir(use+group).endswith(b'"target-features"="'+feature+b'" }')
    refused(ValueError,lambda:arm64.a53_ir(use.replace(fn,b"other")+group))
    refused(ValueError,lambda:arm64.a53_ir(use+b"define void @other() #1 { ret void }\n"+group))
report="""Machine: AArch64
Type: DYN
GNU_STACK 0x0 RW 0x10
GNU_RELRO
(FLAGS_1) Flags: NOW PIE
(NEEDED) Shared library: [libc.so.6]
"""
arm64.check_elf(report,False)
arm64.check_elf(report.replace("NOW PIE","PIE NOW"),False)
for bad in ("GNU_RELRO","NOW","PIE","RW "):
    refused(ValueError,lambda:arm64.check_elf(report.replace(bad,""),False))
for bad in ("(RPATH)","(RUNPATH)","(TEXTREL)","(NEEDED) [unlisted.so]"):
    refused(ValueError,lambda:arm64.check_elf(report+bad,False))
# Execute only the recovery functions with a fake init and mount table.
launcher=Path(arm64.__file__).with_name("pi-trial.sh")
subprocess.run(["sh","-n",launcher],check=True)
trial=launcher.read_text()
runner=trial[trial.index("        run() {"):trial.index("        run setpriv")]
# Exercise the actual wait path. Only an alarm at the short deadline is success.
for duration,elapsed,status,expected in ((18,18,142,0),(18,17,142,142),(0,20,142,142),(18,19,1,1),(0,0,0,0)):
    result=subprocess.run(["sh","-eu","-c",runner+"""
stopping=0 child= duration=$1
uptime_seconds() { if test -n "$child"; then echo "$elapsed"; else echo 0; fi; }
elapsed=$2
run sh -c 'exit "$1"' sh "$3"
""","trial",str(duration),str(elapsed),str(status)],stdin=subprocess.DEVNULL,timeout=5)
    assert result.returncode==expected,(duration,elapsed,status,result)
if sys.platform=="linux":
    # Run the actual parent-death setup and let a real alarm expire. Skip
    # the board setup, document volume and service manager completely.
    timed=trial[trial.index("        uptime_seconds() {"):trial.index("        run setpriv")]
    types=trial[trial.index("prctl=ctypes.CDLL"):trial.index("os.chdir(home)")]
    child="import os, signal, ctypes, sys\n"+types+"signal.alarm(int(sys.argv[2]))\nsignal.pause()"
    timed+='\nstopping=0 child= duration=1\nrun python3 -IS -c "$1" ignored "$duration" "$$"\n'
    subprocess.run(["sh","-eu","-c",timed,"trial",child],stdin=subprocess.DEVNULL,check=True,timeout=6)
restore=trial[trial.index("volume="):trial.index("trap restore EXIT")]
subprocess.run(["sh","-eu","-c",restore+"""
child=fixture
kills=0
sleep() { :; }
kill() { if test "$1" = -KILL; then kills=$((kills+1)); fi; }
wait() { test "$kills" = 1; }
reap
test "$kills" = 1 && test -z "$child"
volume=fixture old=fixture init=start_fixture
mounts=0 starts=0
sleep() { :; }
running() { test "$starts" = 2; }
umount() { mounts=$((mounts+1)); test "$mounts" = 2; }
start_fixture() { starts=$((starts+1)); test "$starts" = 2; }
restore
test "$mounts" = 2 && test "$starts" = 2 && test -z "$volume"
"""],check=True,timeout=5)
print("Agent framing, PTY cleanup, trial status, compiler declarations, A53 attributes and ELF gates OK")

import vc4_cache
with tempfile.TemporaryDirectory() as d:
    root=Path(d).resolve()
    driver=root/"driver"
    env={"BOOTSTRAPO_VC4_PIPELINE_CACHE_DISABLE":"1"}
    def cache(name="vc4"):
        vc4_cache.configure(env,root,name,driver)
        assert "BOOTSTRAPO_VC4_PIPELINE_CACHE_DISABLE" not in env
        return Path(env["BOOTSTRAPO_VC4_PIPELINE_CACHE_DIR"])
    driver.write_bytes(b"build A")
    first=cache()
    (first/"warm").write_text("ok")
    assert cache()==first and (first/"warm").read_text()=="ok"
    assert cache("other")!=first
    refused(ValueError,lambda:cache("../escape"))
    first.chmod(0o755)
    refused(PermissionError,cache)
    first.rename(root/"old")
    first.symlink_to(root/"old")
    refused(OSError,cache)
    driver.write_bytes(b"build B")
    assert cache()!=first
    root.chmod(0o755)
    refused(PermissionError,cache)
print("Private game cache reuse, version separation and directory checks OK")

import io, scanout
def stripe(frame):
    x=frame*1888//359
    return (b"\x60"*x+b"\xe8"*32+b"\x90"*(1888-x))*1080

images=iter(stripe(i) for i in range(360))
scanout.capture(SimpleNamespace(read=lambda size:next(images,b"")))
half=1920*540
refused(ValueError,lambda:scanout.capture(io.BytesIO(stripe(0)[:half]+stripe(1)[half:])))
refused(ValueError,lambda:scanout.capture(io.BytesIO(stripe(0)[:-1])))
print("Synthetic capture accepts the clean sweep and rejects a mixed frame and truncation")

with tempfile.TemporaryDirectory() as tmp:
    pkg=Path(tmp)
    root=Path(__file__).resolve().parents[1]
    for path in ("platform/media.blood","platform/player.blood","tests/player_test.blood"):
        (pkg/Path(path).name).write_bytes((root/path).read_bytes())
    (pkg/"package.blood").write_text('Package { name:"rb",entry:"rb.main",caps:[.Env,.Stdio],ffi:Ffi { symbols:["getpid","getuid"] } }\n')
    print(session.build.blood(pkg,"test").strip())
