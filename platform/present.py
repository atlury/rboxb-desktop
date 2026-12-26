"""Build the native presentation process for Apple silicon or a Linux ARM64 RBD session."""
from services import service_sources
import runpy, platform, subprocess as sp, sys, tempfile
from pathlib import Path
from arm64 import program
import build

def prepare_arm(pkg,name):
    for module in ("media","player","pi_present"):
        src=Path(__file__).with_name(module+".blood")
        (pkg/src.name).write_bytes(src.read_bytes())
    if name=="rbd-present-ipc":
        src=Path(__file__).with_name("pcm_client.blood")
        (pkg/src.name).write_bytes(src.read_bytes())
        audio='"getsockopt","send","recv","shutdown","poll"'
    else:
        with service_sources("src/pcm.blood","build.py") as root:
            audio=runpy.run_path(str(root/"build.py"))["PCM"]
            # Reuse the worker's bounded ALSA writes with the presenter's own
            # monotonic clock. No packet-service dependency in a direct sink.
            pcm=(root/"src/pcm.blood").read_text()
            if pcm.count("Pcm,Packet")!=1 or pcm.count("now()?")!=2:
                raise ValueError("Review the pinned PCM clock interface")
            (pkg/"pcm.blood").write_text(pcm.replace("Pcm,Packet","Pcm,Device").replace("now()?","pcm_time()?"))
        (pkg/"route.blood").write_text(r'''namespace rb
fn sink_name(_out:Sink)->[u8] { b"hdmi:CARD=vc4hdmi,DEV=0\0" }
fn latency(_out:Sink)->u32 { 350000 }
fn pcm_time()->u64 needs { Device } fails { std.os.Errno } {
    let t=now()
    if t==0 { fail bad() }
    t
}
''')
    (pkg/"package.blood").write_text("""Package { name:"rb",entry:"rb.main",caps:[.Env,.Stdio],
        ffi:Ffi { symbols:["rbd_accept","rbd_win_back_pixels","rbd_win_publish_tree","rbd_win_commit","rbd_win_wait_release",
            "rbd_win_destroy","rbd_win_close_requested","memcpy","clock_gettime",""" + audio + "] } }\n")

if __name__=="__main__":
    if sys.argv[2:] in (["--pi"],["--pi","--audio-service"]):
        out=Path(sys.argv[1]).resolve()
        out.mkdir(parents=True,exist_ok=True)
        program("rbd-present-ipc" if len(sys.argv)==4 else "rbd-present",out,prepare_arm,Path(__file__).parent/"client-abi/rbd_client.c")
        sys.exit(0)
    if len(sys.argv)!=2 or (platform.system(),platform.machine())!=("Darwin","arm64"):
        raise SystemExit("usage on Apple silicon: present.py OUT")
    out=Path(sys.argv[1]).resolve()
    out.mkdir(parents=True,exist_ok=True)
    with tempfile.TemporaryDirectory(dir=out) as tmp:
        pkg=Path(tmp)
        for name in ("present","media","player"):
            src=Path(__file__).with_name(name+".blood")
            (pkg/src.name).write_bytes(src.read_bytes())
        (pkg/"package.blood").write_text('''Package { name:"rb",entry:"rb.main",caps:[.Env,.Stdio],
            ffi:Ffi { symbols:["objc_getClass","sel_registerName","objc_msgSend","clock_gettime_nsec_np",
                "CFDataCreate","CGDataProviderCreateWithCFData","CGColorSpaceCreateDeviceRGB","CGImageCreate",
                "CFRelease","memcpy"] } }
''')
        build.blood(pkg,"check")
        build.blood(pkg,"build","--release","--emit","ir","-o","ir")
        exe=pkg/"rbd-present"
        sp.run(["clang","-arch","arm64","-Oz","-Wno-override-module","-Wl,-dead_strip",*sorted((pkg/"ir").glob("*.ll")),
                "-framework","AppKit","-framework","AVFAudio","-o",exe],check=True,timeout=120)
        sp.run(["codesign","--verify",exe],check=True,timeout=10)
        exe.replace(out/exe.name)
