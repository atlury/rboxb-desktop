#!/bin/bash
# Build & boot a real QEMU x86_64 dual-head virtio-gpu (/dev/dri/card0) KMS live image
# with evdev (virtio-keyboard/tablet), hardware cursor BO, and DRM_CLIENT_CAP_ATOMIC check,
# running rboxb-desktop's Blood `rbd-desk --raw` ELF as PID 1 scanout!
set -euo pipefail
ROOT=$(cd "$(dirname "$0")/.." && pwd -P)
OUT0="$ROOT/platform/qemu-kms-live-before.png"
OUT1="$ROOT/platform/qemu-kms-live-after.png"
KCACHE="$HOME/Library/Caches/rboxb-desktop/kernel-x86_64-v2-signed-c64c687c"
mkdir -p "$KCACHE"

if [ ! -f "$KCACHE/vmlinuz-virt" ] || [ ! -f "$KCACHE/.stamp" ] || [ ! -s "$KCACHE/mods/allowlist.txt" ]; then
  echo "[1/4] Extracting Alpine 3.20 x86_64 linux-virt kernel + virtio-gpu/evdev/virtio_input .ko modules..."
  rm -rf "$KCACHE/mods"
  mkdir -p "$KCACHE/mods"
  docker run --rm --platform linux/amd64 alpine:3.20@sha256:c64c687cbea9300178b30c95835354e34c4e4febc4badfe27102879de0483b5e sh -eu -c '
    apk add --no-cache kmod >/dev/null
    mkdir -p /tmp/kroot/etc/apk
    cp /etc/apk/repositories /tmp/kroot/etc/apk/repositories
    cp -R /etc/apk/keys /tmp/kroot/etc/apk/
    apk --arch x86_64 -p /tmp/kroot --initdb add --no-cache --no-scripts linux-virt >/dev/null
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
      printf "%s\n" "${PFX}-${BASE}" >> /out/mods/allowlist.txt
      IDX=$((IDX + 1))
    done < /tmp/deps.txt
    tar -C /out -cf - .
  ' | tar -xf - -C "$KCACHE"
  [[ -s "$KCACHE/vmlinuz-virt" && -s "$KCACHE/mods/allowlist.txt" ]]
  touch "$KCACHE/.stamp"
fi

echo "[2/4] Building static kms_init (/init), Blood rbd-desk ELF, and CPIO initramfs..."
WORK=$(mktemp -d "$ROOT/.kms-work.XXXXXX")
QMP_SOCK="$WORK/qmp.sock"
SERIAL_LOG="$WORK/serial.log"
PPM0="$WORK/h0.ppm"
PPM1="$WORK/h1.ppm"
source "$ROOT/platform/full-qemu-ci.sh"
boot_init

mkdir -p "$WORK/initrd"
cp -R "$KCACHE/mods" "$WORK/initrd/mods"

docker run --rm --network=none \
  -v "${RBD_BLOOD_CACHE:-rbd-linux-blood}:/cache:ro" \
  -v "$ROOT:/work:ro" \
  -v "$WORK:/out" \
  sha256:cc082a4f361a2860c78b194f7fa186546e3d09e1988b8711f970425793a1c4ed bash -euo pipefail -c '
    compiler=$(bash /work/toolchain.sh)
    tmp=$(mktemp -d /tmp/rbd-bld.XXXXXX)
    export HOME="$tmp" XDG_CACHE_HOME="$tmp/.cache"
    unset BLOOD_STD_SNAPSHOT BLOOD_DB
    export BLOOD_TOOLCHAIN=local BLOOD_TOOLCHAIN_AUTO=0 BLOOD_CALLS=off
    export BLOOD_CACHE_DIR="$tmp/cache" BLOOD_STD_STORE="$compiler/std-store"
    export PATH="$compiler:$PATH"
    mkdir -p "$tmp/pkg" /out/initrd/bin /out/initrd/lib/x86_64-linux-gnu /out/initrd/lib64
    bash /work/platform/packages.sh "$tmp/pkg" rbd-desk
    (cd "$tmp/pkg" && blood build --release --opt z -o /out/initrd/bin/rbd-desk >/dev/null)
    gcc -O2 -static -pthread -Wall -Wextra /work/platform/kms_init.c -o /out/initrd/init
    chmod +x /out/initrd/init /out/initrd/bin/rbd-desk
    cp /lib/x86_64-linux-gnu/libc.so.6 /out/initrd/lib/x86_64-linux-gnu/libc.so.6
    cp /lib64/ld-linux-x86-64.so.2 /out/initrd/lib64/ld-linux-x86-64.so.2
    for lib in $(ldd /out/initrd/bin/rbd-desk | awk "/=> \// {print \$3}"); do
      base=$(basename "$lib")
      [ -f "/out/initrd/lib/x86_64-linux-gnu/$base" ] || cp "$lib" "/out/initrd/lib/x86_64-linux-gnu/$base"
    done
    bash /work/platform/initramfs.sh /out/initrd /out/initramfs.cpio.gz
    rm -rf "$tmp"
  '

ls -lh "$WORK/initramfs.cpio.gz"

echo "[3/4] Booting qemu-system-x86_64 (dual-head virtio-gpu-pci + virtio-keyboard + virtio-tablet)..."
QEMU_BIN="/opt/homebrew/bin/qemu-system-x86_64"
[ -x "$QEMU_BIN" ] || QEMU_BIN="qemu-system-x86_64"

start_qemu "$QEMU_BIN" \
  -nic none -accel tcg -cpu max -m 256M -display none -vga none \
  -device virtio-gpu-pci,id=gpu0,max_outputs=2,xres=1280,yres=800 \
  -device virtio-keyboard-pci \
  -device virtio-tablet-pci \
  -serial stdio \
  -qmp "unix:$QMP_SOCK,server=on,wait=off" \
  -kernel "$KCACHE/vmlinuz-virt" \
  -initrd "$WORK/initramfs.cpio.gz" \
  -append "console=ttyS0 loglevel=4 video=Virtual-2:e" \
  >"$SERIAL_LOG" 2>&1

echo "[4/4] Waiting for [RBD-KMS-SCANOUT-READY], injecting live QMP key event, capturing both heads..."
run_qmp bash "$ROOT/platform/qmp.sh" "$QMP_SOCK" "$SERIAL_LOG" "$PPM0" "$PPM1" "$OUT0" "$OUT1" "$qpid"
wait_qemu
