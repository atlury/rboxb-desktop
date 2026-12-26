"""One Blood development snapshot for host, cross and Linux builds."""
from functools import cache
from hashlib import sha256
from pathlib import Path
import os, platform, shutil

REVISION = "e68d4a12fc598949a414bc51624950a70c409520"
PIN = {
    ("Darwin", "arm64"): (
        "ca8e8457beeb3189516e5a8c33eed8cc46b2beaecb7120795fc3794d3bcb182b",
        "3ca290956350c4e3a3328f45033f96d136a75f3510b8c6af28e9c9ec71ae593c",
    ),
    ("Linux", "x86_64"): (
        "080d838acdbb85d363180e7bc3a126c56c540d308bcb4cef0b19f0864fb95478",
        "09a78e3a68ef18ddef78ef0b0d71ab15dc3c1dae920b45c03fd0413ad347466e",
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
