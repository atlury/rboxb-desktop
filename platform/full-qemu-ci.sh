#!/bin/bash
# Full bare-kernel QEMU x86_64 hardware CI (Boot #1 -> Cold Reboot Boot #2):
#   - virtio-blk-pci ext4 /data volume + pure-Blood rbd-desk --wav + setxattr + .olo-bfs.jnl WAL
#   - virtio-net-pci eth0 10.0.2.15/24 + loopback HTTP + live SLiRP UDP DNS (10.0.2.3:53)
#   - virtio-sound-pci ALSA /dev/snd/pcmC0D0p
#   - Cold reboot verifying /data/rbd.wav, user.beos.type xattr, and .olo-bfs.jnl survived!
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/../toolchain.sh"
stop_boot_child() {
  local qpid=$1 tick limit=$2
  if [[ -n $qpid ]]; then
    kill -TERM "$qpid" 2>/dev/null || :
    for ((tick=0; tick<limit; tick++)); do
      kill -0 "$qpid" 2>/dev/null || break
      sleep 0.1 || break
    done
    if kill -0 "$qpid" 2>/dev/null; then kill -KILL "$qpid" 2>/dev/null || :; fi
    wait "$qpid" 2>/dev/null || :
  fi
}
stop_qemu() {
  stop_boot_child "$qpid" 10
  qpid=''
}
wait_qemu() {
  local tick status=0 limit=${1:-100}
  for ((tick=0;tick<limit;tick++)); do
    if ! kill -0 "$qpid" 2>/dev/null; then
      wait "$qpid" 2>/dev/null || status=$?
      qpid=''
      return "$status"
    fi
    sleep .1
  done
  stop_qemu
  echo 'QEMU did not exit after quit' >&2
  return 1
}
run_qmp() {
  local grace
  grace=$(child_budget "$qmp_ticks")
  launching=1
  set -m
  RB_CLEANUP_TICKS=$grace "$@" </dev/null &
  qmp_pid=$!
  set +m
  launching=0
  if ((pending)); then exit "$pending"; fi
  local status=0
  wait "$qmp_pid" || status=$?
  if ((status)); then stop_group "$qmp_pid" "$qmp_ticks"; fi
  qmp_pid=''
  return "$status"
}
cleanup() {
  trap '' HUP INT TERM
  if [[ $qmp_pid ]]; then
    stop_group "$qmp_pid" "$qmp_ticks"
    wait "$qmp_pid" 2>/dev/null || :
  fi
  stop_qemu
  rm -rf -- "$WORK"
}
boot_interrupt() {
  pending=$1
  # If interrupted during launch, record $! before entering EXIT cleanup.
  if ((launching==0)); then exit "$pending"; fi
}
boot_init() {
  qmp_ticks=$(cleanup_budget 90)
  qmp_pid=''
  qpid=''
  launching=0
  pending=0
  trap 'trap "" HUP INT TERM; cleanup' EXIT
  trap 'boot_interrupt 129' HUP
  trap 'boot_interrupt 130' INT
  trap 'boot_interrupt 143' TERM
}
start_qemu() {
  launching=1
  "$@" </dev/null &
  qpid=$!
  launching=0
  if ((pending)); then exit "$pending"; fi
}
# The process lifetime fixture sources these functions without booting a VM.
if [[ ${BASH_SOURCE[0]} != "$0" ]]; then return 0; fi

ROOT=$(cd "$(dirname "$0")/.." && pwd -P)
KCACHE="$HOME/Library/Caches/rboxb-desktop/kernel-x86_64-ci-signed-c64c687c"
mkdir -p "$KCACHE"

if [ ! -f "$KCACHE/vmlinuz-virt" ] || [ ! -f "$KCACHE/.stamp" ] || [ ! -s "$KCACHE/mods/allowlist.txt" ]; then
  echo "[1/4] Extracting Alpine 3.20 x86_64 kernel + virtio_blk/ext4/virtio_net/virtio_snd modules..."
  rm -rf "$KCACHE/mods"; mkdir -p "$KCACHE/mods"
  docker run --rm --platform linux/amd64 alpine:3.20@sha256:c64c687cbea9300178b30c95835354e34c4e4febc4badfe27102879de0483b5e sh -eu -c '
    apk add --no-cache kmod e2fsprogs >/dev/null
    mkdir -p /tmp/kroot/etc/apk
    cp /etc/apk/repositories /tmp/kroot/etc/apk/repositories
    cp -R /etc/apk/keys /tmp/kroot/etc/apk/
    apk --arch x86_64 -p /tmp/kroot --initdb add --no-cache --no-scripts linux-virt >/dev/null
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
      printf "%s\n" "${PFX}-${BASE}" >> /out/mods/allowlist.txt
      IDX=$((IDX + 1))
    done < /tmp/deps.txt
    dd if=/dev/zero of=/out/template-ext4.img bs=1M count=16 2>/dev/null
    mkfs.ext4 -F -q -L RBD_DATA /out/template-ext4.img
    tar -C /out -cf - .
  ' | tar -xf - -C "$KCACHE"
  [[ -s "$KCACHE/vmlinuz-virt" && -s "$KCACHE/mods/allowlist.txt" ]]
  touch "$KCACHE/.stamp"
fi

WORK=$(mktemp -d "$ROOT/.ci-work.XXXXXX")
boot_init

cp "$KCACHE/template-ext4.img" "$WORK/data.img"
mkdir -p "$WORK/initrd"
cp -R "$KCACHE/mods" "$WORK/initrd/mods"

echo "[2/4] Building static kms_ci_init + 30-gate pure-Blood rbd-desk Linux x86_64 ELF..."
docker run --rm --network=none \
  -v "${RBD_BLOOD_CACHE:-rbd-linux-blood}:/cache:ro" \
  -v "$ROOT:/work:ro" \
  -v "$WORK:/out" \
  sha256:cc082a4f361a2860c78b194f7fa186546e3d09e1988b8711f970425793a1c4ed bash -euo pipefail -c '
    compiler=$(bash /work/toolchain.sh)
    tmp=$(mktemp -d /tmp/rbd-ci.XXXXXX)
    export HOME="$tmp" XDG_CACHE_HOME="$tmp/.cache"
    unset BLOOD_STD_SNAPSHOT BLOOD_DB
    export BLOOD_TOOLCHAIN=local BLOOD_TOOLCHAIN_AUTO=0 BLOOD_CALLS=off
    export BLOOD_CACHE_DIR="$tmp/cache" BLOOD_STD_STORE="$compiler/std-store"
    export PATH="$compiler:$PATH"
    mkdir -p "$tmp/pkg" /out/initrd/bin /out/initrd/lib/x86_64-linux-gnu /out/initrd/lib64
    bash /work/platform/packages.sh "$tmp/pkg" rbd-desk
    (cd "$tmp/pkg" && blood build --release --opt z -o /out/initrd/bin/rbd-desk >/dev/null)
    gcc -O2 -static /work/platform/kms_ci_init.c -o /out/initrd/init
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

QEMU_BIN="/opt/homebrew/bin/qemu-system-x86_64"
[ -x "$QEMU_BIN" ] || QEMU_BIN="qemu-system-x86_64"
run_boot() {
  label=$1; log=$2
  echo "[$label] Launching QEMU x86_64 (virtio-blk ext4 + virtio-net + virtio-snd)..."
  start_qemu "$QEMU_BIN" -accel tcg -cpu max -m 256M -display none -nographic \
    -netdev user,id=net0 -device virtio-net-pci,netdev=net0,mac=52:54:00:12:34:56 \
    -drive "file=$WORK/data.img,if=none,format=raw,id=hd0" -device virtio-blk-pci,drive=hd0 \
    -audiodev none,id=snd0 -device virtio-sound-pci,audiodev=snd0 \
    -kernel "$KCACHE/vmlinuz-virt" -initrd "$WORK/initramfs.cpio.gz" \
    -append "console=ttyS0 loglevel=3" >"$log" 2>&1
  for attempt in $(seq 1 400); do
    if grep -Eq '\[RBD-CI-(DONE|FAIL)\]' "$log" 2>/dev/null; then
      break
    fi
    kill -0 "$qpid" 2>/dev/null || break
    sleep 0.15
  done
  stop_qemu
  # Decide only after the last console write, including a fast VM exit.
  if ! grep -Fq '[RBD-CI-DONE]' "$log" || grep -Fq '[RBD-CI-FAIL]' "$log"; then
    tail -c 2000 "$log" >&2
    return 1
  fi
  grep -F '[RBD-CI-' "$log"
}

run_boot "3/4 Boot #1" "$WORK/b1.log"
grep -q "wav_bytes=1004 setxattr_rc=0 flock=ok inotify=ok" "$WORK/b1.log"
grep -q "http_lo=true" "$WORK/b1.log"
grep -q "sntp_ok=true sntp_utc=1798091400" "$WORK/b1.log"
grep -q "pcmC0D0p=true open=ok" "$WORK/b1.log"
run_boot "4/4 Boot #2 (Cold Reboot)" "$WORK/b2.log"
grep -q "ext4=ok wav_bytes=1004 xattr=audio/wav jnl_bytes=26" "$WORK/b2.log"
echo "FULL QEMU HARDWARE CI PASSED (ext4 cold-reboot persistence + xattr + BFS WAL + virtio-net HTTP/DNS + virtio-snd)!"
