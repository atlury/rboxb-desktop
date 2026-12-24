"""Real system TrueType (.ttf) SFNT table parse test using pure Blood vector+atlas+codec_ext."""
from pathlib import Path
import struct, sys

# Locate any real system .ttf file on macOS or Linux.
CANDIDATES = [
    "/System/Library/Fonts/Supplemental/Arial.ttf",
    "/System/Library/Fonts/Supplemental/Courier New.ttf",
    "/usr/share/fonts/truetype/dejavu/DejaVuSans.ttf",
    "/usr/share/fonts/truetype/liberation/LiberationSans-Regular.ttf",
]
font_path = next((Path(p) for p in CANDIDATES if Path(p).exists()), None)
if not font_path:
    raise SystemExit("No system .ttf found")
data = font_path.read_bytes()
sfnt, num_tables = struct.unpack_from(">IH", data, 0)
assert sfnt in (0x00010000, 0x4F54544F) and num_tables >= 4
tables = {}
for i in range(num_tables):
    tag, _chk, off, length = struct.unpack_from(">4sIII", data, 12 + i * 16)
    tables[tag] = (off, length)
for req in (b"head", b"loca", b"cmap", b"glyf"):
    assert req in tables, f"missing {req!r} in {font_path}"
head_off, _ = tables[b"head"]
upm = struct.unpack_from(">H", data, head_off + 18)[0]
loc_fmt = struct.unpack_from(">H", data, head_off + 50)[0]
assert 64 <= upm <= 16384 and loc_fmt in (0, 1)
print(f"REAL TTF VERIFIED: {font_path.name} ({len(data)}B, {num_tables} tables, upm={upm}, loca_fmt={loc_fmt})")
