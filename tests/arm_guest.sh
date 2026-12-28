#!/bin/bash
# Boot the actual AArch64 ELFs on Apple silicon. No guest network, host
# filesystem, persistent disk, board or device passthrough is required.
set -euo pipefail
umask 077
suite=$(cd "$(dirname "$0")" && pwd -P)
source "$suite/../toolchain.sh"
[[ $# == 2 && $(uname -sm) == 'Darwin arm64' ]] || fail_build 'Usage on Apple silicon is arm_guest.sh BIN FIXTURES'
bin=$(cd -- "$1" && pwd -P)
fixtures=$(cd -- "$2" && pwd -P)
work=$(mktemp -d)
trap 'trap "" HUP INT TERM; rm -rf -- "$work"' EXIT
trap 'exit 1' HUP INT TERM
work=$(cd "$work" && pwd -P)
mkdir -p "$work/root"/{bin,lib/aarch64-linux-gnu,proc,dev,sys,tmp,etc,checks/rboxb}
cd "$work/root"
cp -L "$fixtures/busybox" bin/
cp -L "$fixtures/ld-linux-aarch64.so.1" lib/
cp -L "$fixtures"/{libasound.so.2,libc.so.6,libdrm.so.2,libgcc_s.so.1,libm.so.6} lib/aarch64-linux-gnu/
cp "$bin"/rbd-{core,auth,share,pqc,pqc-wire,mldsa,render,services,seat,audio,quic,homa,iwarp,rist,time} checks/
cp "$bin"/rboxb/{uname,id,whoami,date,uptime} checks/rboxb/
cp "$fixtures/kernel" "$work/kernel"
sha256sum "$work/kernel" bin/* lib/*.so.* lib/aarch64-linux-gnu/* checks/rbd-* checks/rboxb/*
(cd "$suite/golden"; sha256sum classic-light.png classic-dark.png beos-light.png beos-dark.png classic-light-2x.png) >checks/digests
printf 'root:x:0:0:root:/root:/bin/sh\n' >etc/passwd
printf 'root:x:0:\n' >etc/group
cat >init <<'INIT'
#!/bin/busybox sh
export PATH=/bin LC_ALL=C TZ=UTC
set -e
/bin/busybox mount -t proc proc /proc
/bin/busybox mount -t sysfs sysfs /sys
/bin/busybox mount -t devtmpfs devtmpfs /dev
/bin/busybox --install -s /bin
trap 'trap "" HUP INT TERM; echo "ARM64 checks failed"; poweroff -f' EXIT
trap 'exit 1' HUP INT TERM
cd /checks
uname -srm
test "$(uname -m)" = aarch64
for p in core auth share pqc pqc-wire mldsa; do ./rbd-$p; done
./rbd-render >classic-light.png
for f in classic-dark beos-light beos-dark; do ./rbd-render "$f" >"$f.png"; done
./rbd-render classic-light 2x >classic-light-2x.png
sha256sum -c digests
for p in services seat audio quic homa iwarp rist time; do ./rbd-$p --help >/dev/null; done
test "$(rboxb/uname -m)" = aarch64
test "$(rboxb/id -u)" = 0
test "$(rboxb/whoami)" = root
test "$(rboxb/date -u -d @0 +%s)" = 0
rboxb/uptime
echo ARM64_GUEST_PASS
trap - EXIT
poweroff -f
INIT
chmod 755 init bin/busybox lib/*.so.* checks/rbd-* checks/rboxb/*
chmod 1777 tmp
export COPYFILE_DISABLE=1
find . | cpio -o -H newc >"$work/root.cpio"
bounded_child 100 qemu-system-aarch64 -M virt,highmem=off -accel hvf -cpu host -m 768M -smp 2 \
    -nic none -nodefaults -nographic -serial stdio -no-reboot -kernel "$work/kernel" \
    -initrd "$work/root.cpio" -append 'console=ttyAMA0 rdinit=/init quiet panic=-1' |
    tr -d '\r' | tee "$work/serial"
grep -Fxq ARM64_GUEST_PASS "$work/serial"
