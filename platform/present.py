"""Build the native presentation process for Apple silicon or a Linux ARM64 RBD session."""
import platform, subprocess as sp, sys, tempfile
from pathlib import Path
from arm64 import program
import build

def prepare_arm(pkg,name):
    for module in ("media","player","pi_present"):
        src=Path(__file__).with_name(module+".blood")
        (pkg/src.name).write_bytes(src.read_bytes())
    (pkg/"package.blood").write_text("""Package { name:"rb",entry:"rb.main",caps:[.Env,.Stdio],
        ffi:Ffi { symbols:["rbd_accept","rbd_win_back_pixels","rbd_win_publish_tree","rbd_win_commit","rbd_win_wait_release",
            "rbd_win_destroy","memcpy","clock_gettime","snd_pcm_open","snd_pcm_set_params","snd_pcm_wait","snd_pcm_writei",
            "snd_pcm_delay","snd_pcm_prepare","snd_pcm_start","snd_pcm_drop","snd_pcm_close"] } }
""")

if __name__=="__main__":
    if len(sys.argv)==3 and sys.argv[2]=="--pi":
        out=Path(sys.argv[1]).resolve()
        out.mkdir(parents=True,exist_ok=True)
        program("rbd-present",out,prepare_arm,Path(__file__).parent/"client-abi/rbd_client.c")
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
