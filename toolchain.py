"""One Blood development snapshot for host, cross and Linux builds."""
from functools import cache
from hashlib import sha256
from pathlib import Path
import os, platform, shutil

REVISION = "11902ea066cac203fd4bf16db17514f1760ec324"
PIN = {
    ("Darwin", "arm64"): (
        "390530da6033ccaad966ceba7b4e91098318f642119475248f27b21fdd25656f",
        "495a771b8d9c89a2d2a8b8f6693925f47288b922bacf8467a34f55b26a10349c",
    ),
    ("Linux", "x86_64"): (
        "82bddabc4ae14bd372d4e0c111a84a18c7e43e1549831fa53937b189abdd6b93",
        "67e765b40a4aa26ce6af320f4503b788142ac7904446ce9e9d85066378fba88c",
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
