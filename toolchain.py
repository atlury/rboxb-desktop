"""One Blood development snapshot for host, cross and Linux builds."""
from functools import cache
from hashlib import sha256
from pathlib import Path
import os, platform, shutil

REVISION = "8abc57c9e886230a9b51d842e0117a946288b55a"
PIN = {
    ("Darwin", "arm64"): (
        "740c1fcccf076254f9855937ff9e5d4fd08d522d4f4e0f42c31ad60a23c52afa",
        "a98eca2d267c410a4ed5c37b3f4dc4f6174de70f6d6932fc3c363aab31720555",
    ),
    ("Linux", "x86_64"): (
        "dc3d87d4c299889f9618ca7358df2afedc4e2dfb3fe5d35881ff922387148b8b",
        "4cbe98cbcf8774e513855b7f5bb0bc193c5888ca51485f5e54039c16ff8231e9",
    ),
}

def store_hash(root):
    store = root / "std-store"
    if store.is_symlink() or not store.is_dir():
        raise SystemExit("Expected the Blood standard store directory")
    rows = []
    for path in store.rglob("*"):
        if path.is_symlink() or not (path.is_file() or path.is_dir()):
            raise SystemExit("Unexpected Blood standard store entry")
        if path.is_file():
            rows.append(f"{sha256(path.read_bytes()).hexdigest()}  {path.relative_to(root)}\n")
    return sha256("".join(sorted(rows)).encode()).hexdigest()

@cache
def checked(root):
    expected = PIN.get((platform.system(), platform.machine()))
    if not expected:
        raise SystemExit("Unsupported Blood build host")
    binary = root / "blood"
    if (binary.is_symlink() or not binary.is_file() or not os.access(binary, os.X_OK)
            or sha256(binary.read_bytes()).hexdigest() != expected[0]):
        raise SystemExit(f"Expected Blood dev {REVISION} at {binary}")
    if store_hash(root) != expected[1]:
        raise SystemExit("Wrong Blood standard store")
    return binary

def compiler():
    if (os.environ.get("BLOOD_TOOLCHAIN") != "local" or os.environ.get("BLOOD_TOOLCHAIN_AUTO") != "0"
            or os.environ.get("BLOOD_STD_SNAPSHOT")):
        raise SystemExit("Use the local compiler with automatic toolchain selection disabled")
    exe = shutil.which("blood")
    if not exe or Path(exe).parent.resolve() / "std-store" != Path(os.environ.get("BLOOD_STD_STORE", "")).resolve():
        raise SystemExit("Select the pinned Blood dev compiler and matching standard store")
    return checked(Path(exe).parent.resolve())

if __name__ == "__main__":
    cache_root = Path.home() / "Library/Caches/rboxb" if platform.system() == "Darwin" else Path("/cache")
    directory = Path(os.environ.get("BLOOD_DIR") or cache_root / ("blood-" + REVISION))
    print(checked(directory.resolve()).parent)
