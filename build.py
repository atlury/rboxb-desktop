"""Build and verify rboxb-desktop B0+B1+B2 as isolated, capability-minimal Blood packages."""
from pathlib import Path
import toolchain
import fcntl, hashlib, os, platform, re, shutil, subprocess as sp, sys, tempfile

ROOT = Path(__file__).resolve().parent
COMPILE_TIMEOUT = 480 if platform.system()=="Linux" else 180
CORE_MODULES = ["check", "theme", "region", "layout", "scene", "font", "raster", "drawing", "vector", "wire", "display", "deskcalc", "vt500", "query", "desk", "auth", "share", "linux_abi", "pma", "kit", "tile", "atlas", "hvif", "extras", "live", "audio", "compositor", "apps2", "bfs_wal", "codec_ext", "live24", "deep", "kit_ext", "query_ext", "gfx_ext", "font_gpos", "deflate_dyn", "daemon_core", "aa_font", "ui_theme_icons", "ui_desktop", "beos_rt", "sandbox_rt", "olo_live", "enterprise_rt", "perf_rt"]
# UI programs import only the layers they use. Keep the complete model and
# its independent PQC test implementation in the verification targets.
PAINT = "check theme region font raster drawing audio aa_font ui_theme_icons".split()
LAYOUT = PAINT + ["layout","scene"]
SCREEN = LAYOUT + ["wire","display","pma","extras"]
NATIVE = SCREEN + ["deskcalc","kit","compositor","apps2","kit_ext","ui_desktop"]
TARGETS = {
    "rbd-core": (CORE_MODULES + ["pqc", "main"], [".Stdio"]),
    "rbd-view": (PAINT + ["bfs_wal","replay","view_main"], [".Stdio"]),
    "rbd-render": (LAYOUT + ["render_main"], [".Stdio", ".Env"]),
    "olo-screen": (SCREEN + ["olo_main"], [".Stdio", ".Env"]),
    "rbd-desk": (CORE_MODULES + ["desk_main"], [".Stdio", ".Env"]),
    "rbd-auth": (["check", "auth", "auth_main"], [".Stdio"]),
    "rbd-share": (["check", "auth", "share", "share_main"], [".Stdio"]),
    "rbd-pqc": (["check", "auth", "pqc", "pqc_main"], [".Stdio"]),
    "rbd-pqc-wire": (["check", "auth", "share", "pqc", "pqc_wire", "pqc_wire_main"], [".Stdio"]),
    "rbd-mldsa": (["check", "auth", "pqc", "mldsa", "mldsa_main"], [".Stdio"]),
}
SCOPES = ("THEME", "REGION", "LAYOUT", "SCENE", "FONT", "RASTER", "VECTOR", "WIRE", "DISPLAY", "DESKCALC", "VT500", "QUERY", "DESK", "AUTH", "SHARE", "PQC", "LINUX", "PMA", "KIT", "TILE", "ATLAS", "HVIF", "EXTRAS", "LIVE", "AUDIO", "COMP", "APPS2", "BFS", "CODEC", "LIVE24", "DEEP", "KITX", "QRYX", "GFXX", "GPOS", "DDYN", "DMN", "AAFN", "UIIC", "UIDS", "BRTK", "SBOX", "OLOL", "ENTP", "PERF", "SESSION", "TASKS", "REPLAY", "VIEW", "DRAWING", "OLOCMD", "HINTS", "KEMENC")
FORBIDDEN_IMPORTS = {
    "_fork", "_execvp", "_execve", "_posix_spawn", "_posix_spawnp",
    "_pthread_create", "_socket", "_system", "_dlopen", "_unlinkat",
    "_renameatx_np", "_fchmod", "_fchown", "_kill", "_pwrite",
}

def package(folder: Path, target: str = "rbd-core", extra_ffi: str = ""):
    mods, caps = TARGETS[target]
    for mod in mods:
        shutil.copyfile(ROOT / "src" / f"{mod}.blood", folder / f"{mod}.blood")
    if "aa_font" in mods:
        # The live session and its independent viewer ship the fixed-size text atlas. Portable targets use strokes.
        atlas = bytes(1)
        if target in ("rbd-session","rbd-view"):
            atlas = (ROOT / "platform/fonts/ui.rba").read_bytes()
            if hashlib.sha256(atlas).hexdigest() != "4a3877ad218949af62234110096834d85a9e5b368b5ec35996b97ae2f31d132f":
                raise ValueError("unexpected UI atlas")
            icons = (ROOT / "platform/icons/icons.rba").read_bytes()
            if hashlib.sha256(icons).hexdigest() != "2c795b55ec847c02cf868a529287f8a2153e6c6d60a541d6f27d1b8a3d005a0f":
                raise ValueError("unexpected icon atlas")
            atlas += icons
        data = "".join(f"\\x{n:02x}" for n in atlas)
        (folder / "face_data.blood").write_text(f'namespace rbd\nconst FACE_DATA: [u8;{len(atlas)}] = b"{data}"\n')
    caps_str = ", ".join(caps)
    ffi = f", ffi: Ffi {{ symbols: [\"{extra_ffi}\"] }}" if extra_ffi else ""
    (folder / "package.blood").write_text(
        f'Package {{ name: "rbd", entry: "rbd.main", caps: [{caps_str}]{ffi} }}\n'
    )

def replay(folder: Path, scope: str) -> int:
    # Only disposable packages reach here. Keep the same functions and
    # imports, including session FFI and the generated face and app data.
    binding = re.compile(r"^const (\w+)_OK:\s*Verified\s*=\s*Verified\((\w+_counterexample\(\))\)", re.M)
    calls = {}
    entry = None
    for p in folder.glob("*.blood"):
        text = p.read_text()
        if "pub fn main()" in text:
            entry = p
        if binding.search(text):
            calls.update(binding.findall(text))
            p.write_text(binding.sub(r"const \1_OK: Verified = Verified(0)", text))
    if entry is None or scope not in calls:
        raise ValueError(f"Missing witness entry or binding for {scope}")
    package_file = folder / "package.blood"
    spec = package_file.read_text()
    if ".Stdio" not in spec:
        package_file.write_text(spec.replace("caps: [", "caps: [.Stdio, ", 1))
    entry.write_text(entry.read_text().split("pub fn main()")[0] +
        "pub fn main() -> u8 needs { std.sys.Stdio } {\n"
        "    let b = std.bytes.Bytes.new()\n"
        f"    b.push_u64({calls[scope]})\n"
        "    try { std.sys.Stdio.write_out(b.view_of())?; 0 } catch { std.sys.IoError { .. } => 1 }\n"
        "}\n"
    )
    sp.run([toolchain.compiler(), "build", "--release", "--opt", "z", "-o", "witness"],
           cwd=folder, stdout=sp.DEVNULL, check=True, timeout=COMPILE_TIMEOUT)
    return int(sp.check_output([folder / "witness"], cwd=folder, timeout=10).decode().strip())

def blood(folder: Path, *args: str):
    proc = sp.run([toolchain.compiler(), *args], cwd=folder, text=True, capture_output=True,
                  timeout=COMPILE_TIMEOUT)
    msg = proc.stdout + proc.stderr
    if proc.returncode:
        print(msg, file=sys.stderr)
        for scope in SCOPES:
            if f"{scope}_OK" in msg and "invalid_const_expression" in msg:
                print("Counterexample", scope, replay(folder, scope), file=sys.stderr)
                break
        proc.check_returncode()
    if args[0] == "test" and "failed=0 skipped=0 refused=0" not in msg:
        raise SystemExit(msg)
    return msg

def fingerprint() -> str:
    digest = hashlib.sha256()
    for pat in ("src/*.blood", "platform/fonts/*", "platform/icons/*", "proofs/*.lean", "proofs/*.tla", "proofs/*.cfg", "tests/*.py", "tests/*.blood", "tests/*.c",
                "tests/golden/*.png", "platform/*.sh", "platform/*.Dockerfile", "platform/*.py", "platform/*.m", "platform/*.[ch]",
                "platform/*.blood", "platform/*.js", "platform/*.html", "platform/client-abi/*.[ch]", "platform/toolkits/*", "build.py", "toolchain.py", "verify*.sh"):
        for f in sorted(ROOT.glob(pat)):
            digest.update(str(f.relative_to(ROOT)).encode())
            digest.update(hashlib.sha256(f.read_bytes()).digest())
    return digest.hexdigest()

def verify():
    if not os.environ.get("RBD_LEAN"):
        raise SystemExit("Run ./verify.sh to select the pinned toolchain and proof checker")
    out = ROOT / "bin"
    out.mkdir(exist_ok=True)
    if out.is_symlink():
        raise SystemExit("Refusing symbolic output directory")
    lock = os.open(out, os.O_RDONLY | os.O_DIRECTORY | os.O_NOFOLLOW)
    try:
        fcntl.flock(lock, fcntl.LOCK_EX | fcntl.LOCK_NB)
    except BlockingIOError:
        raise SystemExit("Another rboxb-desktop build owns bin/")
    compiler = toolchain.compiler()
    version = sp.check_output([compiler, "--version"], text=True).strip()
    compiler_hash = hashlib.sha256(Path(compiler).read_bytes()).hexdigest()
    source = fingerprint()
    report = [
        version,
        "Blood dev " + toolchain.REVISION,
        "Compiler SHA-256 " + compiler_hash,
        platform.system() + " " + platform.release() + " " + platform.machine(),
        "Source SHA-256 " + source,
        "B5 targets: " + " ".join(TARGETS),
    ]
    lean = os.environ.get("RBD_LEAN")
    if lean:
        lean_files = sorted((ROOT / "proofs").glob("*.lean"))
        for lf in lean_files:
            print(f"Checking Lean proof {lf.name}...", flush=True)
            sp.run([lean, "-DwarningAsError=true", str(lf)], cwd=ROOT, check=True, timeout=60)
        lver = sp.check_output([lean, "--version"], text=True).strip()
        report.append(f"Lean proofs: {len(lean_files)}/{len(lean_files)} passed (-DwarningAsError=true) [{lver}]")
    with tempfile.TemporaryDirectory(dir=ROOT, prefix=".stage-") as sd:
        stage = Path(sd)
        for name in sorted(TARGETS):
            with tempfile.TemporaryDirectory(prefix=f"rbd-{name}-") as bd:
                pkg = Path(bd)
                package(pkg, name)
                print(f"Checking {name}...", flush=True)
                blood(pkg, "check")
                if name in ("rbd-core", "rbd-pqc-wire", "rbd-mldsa"):
                    print(f"Testing {name}...", flush=True)
                    tlog = blood(pkg, "test")
                    print(tlog.strip(), flush=True)
                print(f"Building {name}...", flush=True)
                blood(pkg, "build", "--release", "--opt", "z", "-o", str(stage / name))
            binary = stage / name
            arch = sp.check_output(["/usr/bin/lipo", "-archs", binary], text=True).strip()
            deps = [l.split()[0] for l in sp.check_output(["/usr/bin/otool", "-L", binary], text=True).splitlines()[1:]]
            if arch != "arm64" or deps != ["/usr/lib/libSystem.B.dylib"]:
                raise SystemExit(f"Unexpected arch or libs for {name}: {arch} {deps}")
            sp.run(["/usr/bin/codesign", "--verify", binary], check=True, timeout=10)
            imports = set(sp.check_output(["/usr/bin/nm", "-u", binary], text=True).split())
            bad = imports & FORBIDDEN_IMPORTS
            if bad:
                raise SystemExit(f"Forbidden imports in {name}: {sorted(bad)}")
        run = sp.check_output([stage / "rbd-core"], text=True, timeout=10).strip()
        print("Run:", run, flush=True)
        report.append("Binary run: " + run)
        report.append("Mach-O arm64, libSystem-only, codesign verified, zero forbidden imports")
        for other_bin in ("rbd-auth", "rbd-share", "rbd-pqc", "rbd-pqc-wire", "rbd-mldsa"):
            out_line = sp.check_output([stage / other_bin], text=True, timeout=10).strip()
            print("Run:", out_line, flush=True)
            report.append("Binary run: " + out_line)
        for label, script, args in [
            ("endpoint replay", "view_test.py", ["--gate",str(stage / "rbd-view")]),
            ("remote protocol", "remote_test.py", [str(stage / "rbd-view")]),
            ("golden PNG checks", "golden.py", [str(stage / "rbd-render")]),
            ("olo-screen agent checks", "olo_test.py", [str(stage / "olo-screen")]),
            ("rbd-desk suite checks", "desk_test.py", [str(stage / "rbd-desk")]),
            ("window state transitions", "wm_and_repl_fuzz.py", [str(stage / "rbd-desk")]),
            ("schedule recovery", "schedule_test.py", [str(stage)]),
            ("platform checks", "platform_test.py", []),
            ("negative controls", "negative.py", []),
        ]:
            print(f"Running {label}...", flush=True)
            log = sp.check_output([sys.executable, "-B", str(ROOT / "tests" / script), *args],
                                  text=True, timeout=900)
            print(log, end="", flush=True)
            report.append(log.rstrip())
        if fingerprint() != source:
            raise SystemExit("Source changed during verification")
        for name in sorted(TARGETS):
            b = stage / name
            report.append(f"{name:12} {b.stat().st_size:8}  {hashlib.sha256(b.read_bytes()).hexdigest()}")
        (stage / "RESULTS.txt").write_text("\n".join(report) + "\n")
        for name in sorted(TARGETS):
            (stage / name).replace(out / name)
        (stage / "RESULTS.txt").replace(ROOT / "RESULTS.txt")

if __name__ == "__main__":
    if len(sys.argv) != 1 or not __debug__:
        raise SystemExit("Run ./verify.sh with Python assertions enabled")
    os.umask(0o077)
    verify()
