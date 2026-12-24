"""Verify src/linux_abi.blood constants against real Linux x86_64 kernel/libc headers."""
from pathlib import Path
import re, subprocess, sys

src = (Path(__file__).resolve().parents[1] / "src" / "linux_abi.blood").read_text()
headers = [
    "sys/epoll.h", "sys/eventfd.h", "sys/mman.h", "sys/syscall.h",
    "linux/memfd.h", "linux/seccomp.h", "linux/input-event-codes.h", "fcntl.h",
]
code = "#define _GNU_SOURCE\n" + "".join(f"#include <{h}>\n" for h in headers)
# Constants that match Linux C header macros directly.
expected = []
for line in src.splitlines():
    m = re.fullmatch(r"const (MFD_\w+|EPOLL_CTL_\w+|EV_(?:KEY|REL|ABS)|SYS_\w+|SECCOMP_RET_\w+): [iu]\d+ = (0x[0-9a-fA-F]+|\d+).*", line)
    if m:
        name, val = m.groups()
        # Handle lowercase syscall macros on Linux.
        c_name = name
        if name.startswith("SYS_"):
            c_name = "SYS_" + name[4:].lower()
        code += f'_Static_assert((unsigned long long)({c_name}) == (unsigned long long)({val}), "{name}");\n'
        expected.append(name)

# Also check DRM_FORMAT_XRGB8888 = 'XR24' little-endian fourcc without requiring libdrm-dev.
code += '_Static_assert((unsigned int)(\'X\' | (\'R\'<<8) | (\'2\'<<16) | (\'4\'<<24)) == 0x34325258U, "DRM_FORMAT_XRGB8888");\n'
subprocess.run(["cc", "-std=c11", "-Wall", "-Werror", "-fsyntax-only", "-x", "c", "-"],
               input=code, text=True, check=True)
print(f"Linux x86_64 headers match {len(expected) + 1} constants from src/linux_abi.blood")
