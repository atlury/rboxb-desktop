"""Independent PNG + determinism oracle for rboxb-desktop B1 golden frames."""
from pathlib import Path
import hashlib, struct, subprocess as sp, sys, zlib

ROOT = Path(__file__).resolve().parents[1]
GOLDEN_DIR = ROOT / "tests" / "golden"
CASES = [
    ("classic-light", [], 640, 400),
    ("classic-dark", ["classic-dark"], 640, 400),
    ("beos-light", ["beos-light"], 640, 400),
    ("beos-dark", ["beos-dark"], 640, 400),
    ("classic-light-2x", ["classic-light", "2x"], 1280, 800),
]

def decode_and_verify_png(data: bytes, expect_w: int, expect_h: int):
    assert data[:8] == b"\x89PNG\r\n\x1a\n", "bad PNG signature"
    pos = 8
    chunks = {}
    idat = bytearray()
    while pos < len(data):
        (length,) = struct.unpack(">I", data[pos:pos + 4])
        tag = data[pos + 4:pos + 8]
        payload = data[pos + 8:pos + 8 + length]
        (crc_got,) = struct.unpack(">I", data[pos + 8 + length:pos + 12 + length])
        crc_exp = zlib.crc32(tag + payload) & 0xffffffff
        assert crc_got == crc_exp, f"CRC mismatch on {tag!r}: {crc_got:#x} != {crc_exp:#x}"
        chunks[tag] = payload
        if tag == b"IDAT":
            idat.extend(payload)
        pos += 12 + length
    assert pos == len(data), "trailing bytes after IEND"
    assert b"IHDR" in chunks and b"IEND" in chunks and idat
    w, h, depth, ctype, comp, filt, interlace = struct.unpack(">IIBBBBB", chunks[b"IHDR"])
    assert (w, h, depth, ctype, comp, filt, interlace) == (expect_w, expect_h, 8, 6, 0, 0, 0)
    raw = zlib.decompress(bytes(idat))
    stride = w * 4
    assert len(raw) == (stride + 1) * h
    for y in range(h):
        assert raw[y * (stride + 1)] == 4, f"expected Paeth filter on row {y}"

def main():
    renderer = Path(sys.argv[1]).resolve()
    GOLDEN_DIR.mkdir(parents=True, exist_ok=True)
    for label, args, w, h in CASES:
        p1 = sp.run([str(renderer), *args], capture_output=True, check=True, timeout=30)
        p2 = sp.run([str(renderer), *args], capture_output=True, check=True, timeout=30)
        assert p1.stdout == p2.stdout, f"non-deterministic PNG for {label}"
        decode_and_verify_png(p1.stdout, w, h)
        out = GOLDEN_DIR / f"{label}.png"
        assert out.read_bytes() == p1.stdout, f"frame changed from {out.name}"
        digest = hashlib.sha256(p1.stdout).hexdigest()[:16]
        print(f"PNG {label:18} {w}x{h:3} {len(p1.stdout):8}B sha256:{digest} deterministic+valid")
    print(f"Verified {len(CASES)} golden PNG frames (independent CRC-32 + zlib + Paeth)")

if __name__ == "__main__":
    main()
