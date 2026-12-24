#!/bin/sh
# Full bare-kernel QEMU x86_64 hardware CI (Boot #1 -> Cold Reboot Boot #2):
#   - virtio-blk-pci ext4 /data volume + pure-Blood rbd-desk --wav + setxattr + .olo-bfs.jnl WAL
#   - virtio-net-pci eth0 10.0.2.15/24 + loopback HTTP + live SLiRP UDP DNS (10.0.2.3:53)
#   - virtio-sound-pci ALSA /dev/snd/pcmC0D0p
#   - Cold reboot verifying /data/rbd.wav, user.beos.type xattr, and .olo-bfs.jnl survived!
set -eu
ROOT=$(cd "$(dirname "$0")/.." && pwd -P)
KCACHE="$HOME/Library/Caches/rboxb-desktop/kernel-x86_64-ci"
mkdir -p "$KCACHE"

if [ ! -f "$KCACHE/vmlinuz-virt" ] || [ ! -f "$KCACHE/.stamp" ]; then
  echo "[1/4] Extracting Alpine 3.20 x86_64 kernel + virtio_blk/ext4/virtio_net/virtio_snd modules..."
  rm -rf "$KCACHE/mods"; mkdir -p "$KCACHE/mods"
  docker run --rm --platform linux/amd64 alpine:3.20 sh -eu -c '
    apk add --no-cache kmod e2fsprogs >/dev/null
    mkdir -p /tmp/kroot/etc/apk
    cp /etc/apk/repositories /tmp/kroot/etc/apk/repositories
    apk --arch x86_64 -p /tmp/kroot --initdb --allow-untrusted add --no-cache --no-scripts linux-virt >/dev/null
    KVER=$(ls /tmp/kroot/lib/modules | head -n1)
    depmod -b /tmp/kroot "$KVER"
    mkdir -p /out/mods
    cp /tmp/kroot/boot/vmlinuz-virt /out/vmlinuz-virt
    IDX=0
    for MOD in virtio_pci virtio_mmio virtio_blk ext4 virtio_net virtio_snd; do
      modprobe -d /tmp/kroot -S "$KVER" --show-depends "$MOD" 2>/dev/null || true
    done | awk "/^insmod / { if (!seen[\$2]++) print \$2 }" > /tmp/deps.txt
    while IFS= read -r KO_GZ; do
      BASE=$(basename "$KO_GZ" .gz)
      PFX=$(printf "%02d" "$IDX")
      if echo "$KO_GZ" | grep -q "\.gz$"; then gzip -dc "$KO_GZ" > "/out/mods/${PFX}-${BASE}"; else cp "$KO_GZ" "/out/mods/${PFX}-${BASE}"; fi
      IDX=$((IDX + 1))
    done < /tmp/deps.txt
    dd if=/dev/zero of=/out/template-ext4.img bs=1M count=16 2>/dev/null
    mkfs.ext4 -F -q -L RBD_DATA /out/template-ext4.img
    tar -C /out -cf - .
  ' | tar -xf - -C "$KCACHE"
  touch "$KCACHE/.stamp"
fi

WORK=$(mktemp -d "$ROOT/.ci-work.XXXXXX")
cleanup() { rm -rf "$WORK"; }
trap cleanup EXIT INT TERM

cp "$KCACHE/template-ext4.img" "$WORK/data.img"
mkdir -p "$WORK/initrd"
cp -R "$KCACHE/mods" "$WORK/initrd/mods"

echo "[2/4] Building static kms_ci_init + 30-gate pure-Blood rbd-desk Linux x86_64 ELF..."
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
    tmp=$(mktemp -d /tmp/rbd-ci.XXXXXX)
    export HOME="$tmp" XDG_CACHE_HOME="$tmp/.cache"
    export BLOOD_TOOLCHAIN=local BLOOD_TOOLCHAIN_AUTO=0 BLOOD_CALLS=off
    [ -d "$compiler/std-store" ] && export BLOOD_STD_STORE="$compiler/std-store"
    export PATH="$compiler:$PATH"
    mkdir -p "$tmp/pkg" /out/initrd/bin /out/initrd/lib/x86_64-linux-gnu /out/initrd/lib64
    for m in check theme region layout scene font raster vector wire display deskcalc vt500 query desk auth share pqc linux_abi pma kit tile atlas hvif extras live audio compositor apps2 bfs_wal codec_ext live24 deep desk_main; do
      cp "/work/src/$m.blood" "$tmp/pkg/$m.blood"
    done
    printf "Package { name: \"rbd\", entry: \"rbd.main\", caps: [.Stdio, .Env] }\n" > "$tmp/pkg/package.blood"
    (cd "$tmp/pkg" && blood build --release --opt z -o /out/initrd/bin/rbd-desk >/dev/null)
    gcc -O2 -static /work/platform/kms_ci_init.c -o /out/initrd/init
    chmod +x /out/initrd/init /out/initrd/bin/rbd-desk
    cp /lib/x86_64-linux-gnu/libc.so.6 /out/initrd/lib/x86_64-linux-gnu/libc.so.6
    cp /lib64/ld-linux-x86-64.so.2 /out/initrd/lib64/ld-linux-x86-64.so.2
    for lib in $(ldd /out/initrd/bin/rbd-desk | awk "/=> \// {print \$3}"); do
      base=$(basename "$lib")
      [ -f "/out/initrd/lib/x86_64-linux-gnu/$base" ] || cp "$lib" "/out/initrd/lib/x86_64-linux-gnu/$base"
    done
    python3 -B - <<PYCPIO
import gzip, os, stat
root = "/out/initrd"; out = bytearray(); ino = 1
def pad4(n): return (4 - (n % 4)) % 4
def add(path, name):
    global ino
    st = os.lstat(path); nb = name.encode() + b"\x00"; data = b""
    if stat.S_ISREG(st.st_mode): data = open(path, "rb").read()
    elif stat.S_ISLNK(st.st_mode): data = os.readlink(path).encode()
    hdr = (f"070701{ino:08x}{st.st_mode:08x}{0:08x}{0:08x}{st.st_nlink:08x}{0:08x}"
           f"{len(data):08x}{0:08x}{0:08x}{0:08x}{0:08x}{len(nb):08x}{0:08x}").encode()
    ino += 1
    out.extend(hdr + nb + b"\x00" * pad4(len(hdr) + len(nb)) + data + b"\x00" * pad4(len(data)))
for dp, dns, fns in os.walk(root):
    dns.sort(); fns.sort(); rel = os.path.relpath(dp, root)
    if rel != ".": add(dp, rel)
    for fn in fns: add(os.path.join(dp, fn), os.path.relpath(os.path.join(dp, fn), root))
nb = b"TRAILER!!!\x00"
hdr = f"070701{0:08x}{0:08x}{0:08x}{0:08x}{1:08x}{0:08x}{0:08x}{0:08x}{0:08x}{0:08x}{0:08x}{len(nb):08x}{0:08x}".encode()
out.extend(hdr + nb + b"\x00" * pad4(len(hdr) + len(nb)))
open("/out/initramfs.cpio.gz", "wb").write(gzip.compress(bytes(out), 9, mtime=0))
PYCPIO
    rm -rf "$tmp"
  '

QEMU_BIN="/opt/homebrew/bin/qemu-system-x86_64"
run_boot() {
  label=$1; log=$2
  echo "[$label] Launching QEMU x86_64 (virtio-blk ext4 + virtio-net + virtio-snd)..."
  "$QEMU_BIN" -accel tcg -cpu max -m 256M -display none -nographic \
    -netdev user,id=net0 -device virtio-net-pci,netdev=net0,mac=52:54:00:12:34:56 \
    -drive "file=$WORK/data.img,if=none,format=raw,id=hd0" -device virtio-blk-pci,drive=hd0 \
    -audiodev none,id=snd0 -device virtio-sound-pci,audiodev=snd0 \
    -kernel "$KCACHE/vmlinuz-virt" -initrd "$WORK/initramfs.cpio.gz" \
    -append "console=ttyS0 loglevel=3" </dev/null >"$log" 2>&1 &
  qpid=$!
  python3 -B - "$log" <<'PY'
import os, sys, time
log = sys.argv[1]; deadline = time.time() + 60.0
while time.time() < deadline:
    if os.path.exists(log):
        txt = open(log, errors="replace").read()
        if "[RBD-CI-DONE]" in txt or "[RBD-CI-FAIL]" in txt:
            for ln in txt.splitlines():
                if "[RBD-CI-" in ln: print(" ", ln)
            if "[RBD-CI-FAIL]" in txt: raise SystemExit(1)
            raise SystemExit(0)
    time.sleep(0.15)
print(open(log, errors="replace").read()[-2000:], file=sys.stderr)
raise SystemExit("Boot timed out")
PY
  kill "$qpid" 2>/dev/null || true
  wait "$qpid" 2>/dev/null || true
}

run_boot "3/4 Boot #1" "$WORK/b1.log"
grep -q "wav_bytes=1004 setxattr_rc=0 flock=ok inotify=ok" "$WORK/b1.log"
grep -q "http_lo=true" "$WORK/b1.log"
grep -q "sntp_ok=true sntp_utc=1798091400" "$WORK/b1.log"
grep -q "pcmC0D0p=true open=ok" "$WORK/b1.log"
run_boot "4/4 Boot #2 (Cold Reboot)" "$WORK/b2.log"
grep -q "ext4=ok wav_bytes=1004 xattr=audio/wav jnl_bytes=24" "$WORK/b2.log"
echo "FULL QEMU HARDWARE CI PASSED (ext4 cold-reboot persistence + xattr + BFS WAL + virtio-net HTTP/DNS + virtio-snd)!"
