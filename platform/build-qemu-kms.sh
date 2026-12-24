#!/bin/sh
# Build & boot a real QEMU x86_64 dual-head virtio-gpu (/dev/dri/card0) KMS live image
# with evdev (virtio-keyboard/tablet), hardware cursor BO, and DRM_CLIENT_CAP_ATOMIC check,
# running rboxb-desktop's Blood `rbd-desk --raw` ELF as PID 1 scanout!
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd -P)
OUT0="$ROOT/platform/qemu-kms-live-before.png"
OUT1="$ROOT/platform/qemu-kms-live-after.png"
KCACHE="$HOME/Library/Caches/rboxb-desktop/kernel-x86_64-v2"
mkdir -p "$KCACHE"

if [ ! -f "$KCACHE/vmlinuz-virt" ] || [ ! -f "$KCACHE/.stamp" ]; then
  echo "[1/4] Extracting Alpine 3.20 x86_64 linux-virt kernel + virtio-gpu/evdev/virtio_input .ko modules..."
  rm -rf "$KCACHE/mods"
  mkdir -p "$KCACHE/mods"
  docker run --rm --platform linux/amd64 alpine:3.20 sh -eu -c '
    apk add --no-cache kmod >/dev/null
    mkdir -p /tmp/kroot/etc/apk
    cp /etc/apk/repositories /tmp/kroot/etc/apk/repositories
    apk --arch x86_64 -p /tmp/kroot --initdb --allow-untrusted add --no-cache --no-scripts linux-virt >/dev/null
    KVER=$(ls /tmp/kroot/lib/modules | head -n1)
    depmod -b /tmp/kroot "$KVER"
    mkdir -p /out/mods
    cp /tmp/kroot/boot/vmlinuz-virt /out/vmlinuz-virt
    IDX=0
    for MOD in virtio_pci virtio_mmio virtio-gpu evdev virtio_input; do
      modprobe -d /tmp/kroot -S "$KVER" --show-depends "$MOD" 2>/dev/null || true
    done | awk "/^insmod / { if (!seen[\$2]++) print \$2 }" > /tmp/deps.txt
    while IFS= read -r KO_GZ; do
      BASE=$(basename "$KO_GZ" .gz)
      PFX=$(printf "%02d" "$IDX")
      if echo "$KO_GZ" | grep -q "\.gz$"; then
        gzip -dc "$KO_GZ" > "/out/mods/${PFX}-${BASE}"
      else
        cp "$KO_GZ" "/out/mods/${PFX}-${BASE}"
      fi
      IDX=$((IDX + 1))
    done < /tmp/deps.txt
    tar -C /out -cf - .
  ' | tar -xf - -C "$KCACHE"
  touch "$KCACHE/.stamp"
fi

echo "[2/4] Building static kms_init (/init), Blood rbd-desk ELF, and CPIO initramfs..."
WORK=$(mktemp -d "$ROOT/.kms-work.XXXXXX")
QMP_SOCK="/tmp/rbd-qmp-$$.sock"
SERIAL_LOG="$WORK/serial.log"
PPM0="$WORK/h0.ppm"
PPM1="$WORK/h1.ppm"
QPID=""
cleanup() {
  [ -n "$QPID" ] && kill "$QPID" 2>/dev/null || true
  rm -f "$QMP_SOCK"
  rm -rf "$WORK"
}
trap cleanup EXIT INT TERM

mkdir -p "$WORK/initrd"
cp -R "$KCACHE/mods" "$WORK/initrd/mods"

docker run --rm \
  -v rbd-linux-blood:/cache:ro \
  -v "$ROOT:/work:ro" \
  -v "$WORK:/out" \
  rbd-linux:24.04 bash -euo pipefail -c '
    if [ -x /cache/blood-3118b9b4f3b4dc653c4e80c7a56d32129265ff2d/blood ]; then
      compiler="/cache/blood-3118b9b4f3b4dc653c4e80c7a56d32129265ff2d"
    else
      compiler="/cache/blood-0.0.20"
    fi
    tmp=$(mktemp -d /tmp/rbd-bld.XXXXXX)
    export HOME="$tmp" XDG_CACHE_HOME="$tmp/.cache"
    export BLOOD_TOOLCHAIN=local BLOOD_TOOLCHAIN_AUTO=0 BLOOD_CALLS=off
    [ -d "$compiler/std-store" ] && export BLOOD_STD_STORE="$compiler/std-store"
    export PATH="$compiler:$PATH"
    mkdir -p "$tmp/pkg" /out/initrd/bin /out/initrd/lib/x86_64-linux-gnu /out/initrd/lib64
    PYTHONPATH=/work python3 -B -c "import build,sys;build.package(build.Path(sys.argv[1]), \"rbd-desk\")" "$tmp/pkg"
    (cd "$tmp/pkg" && blood build --release --opt z -o /out/initrd/bin/rbd-desk >/dev/null)
    gcc -O2 -static -pthread -Wall -Wextra /work/platform/kms_init.c -o /out/initrd/init
    chmod +x /out/initrd/init /out/initrd/bin/rbd-desk
    cp /lib/x86_64-linux-gnu/libc.so.6 /out/initrd/lib/x86_64-linux-gnu/libc.so.6
    cp /lib64/ld-linux-x86-64.so.2 /out/initrd/lib64/ld-linux-x86-64.so.2
    for lib in $(ldd /out/initrd/bin/rbd-desk | awk "/=> \// {print \$3}"); do
      base=$(basename "$lib")
      [ -f "/out/initrd/lib/x86_64-linux-gnu/$base" ] || cp "$lib" "/out/initrd/lib/x86_64-linux-gnu/$base"
    done
    python3 -B - <<PYCPIO
import gzip, os, stat
root = "/out/initrd"
out = bytearray()
ino = 1
def pad4(n): return (4 - (n % 4)) % 4
def add(path, name):
    global ino
    st = os.lstat(path)
    nb = name.encode() + b"\x00"
    data = b""
    if stat.S_ISREG(st.st_mode): data = open(path, "rb").read()
    elif stat.S_ISLNK(st.st_mode): data = os.readlink(path).encode()
    hdr = (f"070701{ino:08x}{st.st_mode:08x}{0:08x}{0:08x}{st.st_nlink:08x}{0:08x}"
           f"{len(data):08x}{0:08x}{0:08x}{0:08x}{0:08x}{len(nb):08x}{0:08x}").encode()
    ino += 1
    out.extend(hdr + nb + b"\x00" * pad4(len(hdr) + len(nb)) + data + b"\x00" * pad4(len(data)))
for dirpath, dirnames, filenames in os.walk(root):
    dirnames.sort(); filenames.sort()
    rel = os.path.relpath(dirpath, root)
    if rel != ".": add(dirpath, rel)
    for fn in filenames:
        p = os.path.join(dirpath, fn)
        add(p, os.path.relpath(p, root))
nb = b"TRAILER!!!\x00"
hdr = f"070701{0:08x}{0:08x}{0:08x}{0:08x}{1:08x}{0:08x}{0:08x}{0:08x}{0:08x}{0:08x}{0:08x}{len(nb):08x}{0:08x}".encode()
out.extend(hdr + nb + b"\x00" * pad4(len(hdr) + len(nb)))
open("/out/initramfs.cpio.gz", "wb").write(gzip.compress(bytes(out), 9, mtime=0))
PYCPIO
    rm -rf "$tmp"
  '

ls -lh "$WORK/initramfs.cpio.gz"

echo "[3/4] Booting qemu-system-x86_64 (dual-head virtio-gpu-pci + virtio-keyboard + virtio-tablet)..."
QEMU_BIN="/opt/homebrew/bin/qemu-system-x86_64"
[ -x "$QEMU_BIN" ] || QEMU_BIN="qemu-system-x86_64"

"$QEMU_BIN" \
  -nic none -accel tcg -cpu max -m 256M -display none -vga none \
  -device virtio-gpu-pci,id=gpu0,max_outputs=2,xres=1280,yres=800 \
  -device virtio-keyboard-pci \
  -device virtio-tablet-pci \
  -serial stdio \
  -qmp "unix:$QMP_SOCK,server=on,wait=off" \
  -kernel "$KCACHE/vmlinuz-virt" \
  -initrd "$WORK/initramfs.cpio.gz" \
  -append "console=ttyS0 loglevel=4 video=Virtual-2:e" \
  </dev/null >"$SERIAL_LOG" 2>&1 &
QPID=$!

echo "[4/4] Waiting for [RBD-KMS-SCANOUT-READY], injecting live QMP key event, capturing both heads..."
python3 -B - "$QMP_SOCK" "$SERIAL_LOG" "$PPM0" "$PPM1" "$OUT0" "$OUT1" <<'PY'
import json, os, socket, struct, sys, time, zlib
qmp_sock, serial_log, ppm0, ppm1, png0, png1 = sys.argv[1:7]
deadline = time.time() + 60.0
ready = None
while time.time() < deadline:
    if os.path.exists(serial_log):
        txt = open(serial_log, errors="replace").read()
        for ln in txt.splitlines():
            if "[RBD-KMS-SCANOUT-READY]" in ln: ready = ln; break
            if "[RBD-KMS-FAIL]" in ln:
                print(txt[-2000:], file=sys.stderr); raise SystemExit(ln)
        if ready: break
    time.sleep(0.15)
if not ready:
    print(open(serial_log, errors="replace").read()[-3000:] if os.path.exists(serial_log) else "", file=sys.stderr)
    raise SystemExit("Timed out waiting for [RBD-KMS-SCANOUT-READY]")
for ln in open(serial_log, errors="replace").read().splitlines():
    if "[RBD-" in ln: print(" ", ln)

time.sleep(0.4)
s = socket.socket(socket.AF_UNIX, socket.SOCK_STREAM); s.settimeout(10.0); s.connect(qmp_sock)
f = s.makefile("r", encoding="utf-8"); f.readline()
def qmp(cmd, args=None):
    obj = {"execute": cmd}
    if args is not None: obj["arguments"] = args
    s.sendall((json.dumps(obj) + "\n").encode())
    while True:
        ln = f.readline()
        if not ln or '"return"' in ln or '"error"' in ln: return ln
qmp("qmp_capabilities")
def save_head(head, ppm, dst):
    r = qmp("screendump", {"filename": ppm, "device": "gpu0", "head": head})
    assert '"error"' not in r, r
    data = open(ppm, "rb").read()
    i = 0; toks = []
    while len(toks) < 4:
        while data[i] in b" \t\r\n": i += 1
        st = i
        while data[i] not in b" \t\r\n": i += 1
        toks.append(data[st:i].decode())
    w, h = int(toks[1]), int(toks[2])
    rgb = data[i+1:i+1 + w*h*3]
    non_dark = sum(1 for b in rgb[::97] if b > 40)
    assert non_dark > 500, f"head {head} blank ({non_dark})"
    assert w >= 1280 and h >= 800, (w, h)
    if head == 1:
        # Compare only the centered desktop when connectors select different modes.
        x, y = (w-1280)//2, (h-800)//2
        return b"".join(rgb[3*(w*j+x):3*(w*j+x+1280)] for j in range(y, y+800))
    assert (w, h) == (1280, 800)
    rows = bytearray()
    for y in range(h):
        rows.append(0); rows.extend(rgb[y*w*3:(y+1)*w*3])
    def chunk(t, b):
        return struct.pack(">I", len(b)) + t + b + struct.pack(">I", zlib.crc32(t + b) & 0xffffffff)
    png = (b"\x89PNG\r\n\x1a\n"
           + chunk(b"IHDR", struct.pack(">IIBBBBB", w, h, 8, 2, 0, 0, 0))
           + chunk(b"IDAT", zlib.compress(bytes(rows), 9))
           + chunk(b"IEND", b""))
    open(dst, "wb").write(png)
    print(f"  head {head} captured: {dst} ({w}x{h}, {len(png)}B, non_dark={non_dark})")
    return rgb

# Capture BEFORE keypress (live wired desktop with StyledEdit + CSR + TTF + HVIF + Tracker + Calendar + DSP).
rgb_before = save_head(0, ppm0, png0)
assert "heads=2" in ready, ready
assert save_head(1, ppm1, None) == rgb_before
def press(*codes):
    qmp("send-key", {"keys": [{"type": "qcode", "data": k} for k in codes], "hold-time": 40})
    time.sleep(0.15)

def expect_frames(count):
    end = time.monotonic() + 8
    while True:
        log = open(serial_log, errors="replace").read()
        assert "[RBD-KMS-FAIL]" not in log
        if log.count("[RBD-KMS-REDRAW]") == count:
            return
        assert time.monotonic() < end, log[-700:]
        time.sleep(0.05)

press("esc")
expect_frames(0)
press("ctrl", "p")
expect_frames(1)
rgb_after = save_head(0, ppm1, png1)
assert save_head(1, ppm0, None) == rgb_after
delta = sum(1 for a, b in zip(rgb_before, rgb_after) if a != b)
print(f"  LIVE EVDEV->BLOOD->KMS CRTC PIXEL DELTA: {delta} subpixels updated!")
assert delta > 50000, f"expected live Command Palette redraw delta > 50000, got {delta}"
# Remove head 1 and confirm keyboard updates still reach the surviving display.
press("f12")
press("a")
expect_frames(2)
assert save_head(0, ppm0, ppm0 + ".png") != rgb_after
press("esc")
press("alt", "tab")
expect_frames(4)
inactive = save_head(0, ppm0, ppm0 + ".png")
press("x")
press("alt", "tab")
press("x")
expect_frames(6)
active = save_head(0, ppm0, ppm0 + ".png")
# Compare the typed line against the initial editor, outside the focus-dependent caret.
def text_area(rgb):
    return b"".join(rgb[(1280*y+204)*3:(1280*y+212)*3] for y in range(100,114))
assert text_area(inactive) == text_area(rgb_before)
assert text_area(active) != text_area(rgb_before)
qmp("quit"); s.close()
txt_end = open(serial_log, errors="replace").read()
assert "[RBD-KMS-HOTUNPLUG]" in txt_end and "[RBD-KMS-FAIL]" not in txt_end
assert txt_end.count("[RBD-KMS-REDRAW]") == 6
for ln in txt_end.splitlines():
    if "[RBD-KMS-EVDEV-ACT]" in ln or "[RBD-KMS-REDRAW]" in ln or "[RBD-KMS-HOTUNPLUG]" in ln:
        print(" ", ln)
PY
wait "$QPID" 2>/dev/null || true
QPID=""
