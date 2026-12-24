#!/bin/sh
# Run full rboxb-desktop verification inside the Linux x86_64 Docker VM (colima rboxv).
set -eu
ROOT=$(cd "$(dirname "$0")" && pwd -P)
docker run --rm --network=none \
  -v rbd-linux-blood:/cache:ro \
  -v "$ROOT:/work:ro" \
  rbd-linux:24.04 bash -euo pipefail -c '
    if [ -x /cache/blood-3118b9b4f3b4dc653c4e80c7a56d32129265ff2d/blood ]; then
      compiler="/cache/blood-3118b9b4f3b4dc653c4e80c7a56d32129265ff2d"
    else
      compiler="/cache/blood-0.0.20"
    fi
    test -x "$compiler/blood" || { echo "No Linux Blood compiler in /cache" >&2; exit 1; }
    tmp=$(mktemp -d /tmp/rbd-linux.XXXXXX)
    trap "rm -rf $tmp" EXIT
    export HOME="$tmp" XDG_CACHE_HOME="$tmp/.cache"
    export BLOOD_TOOLCHAIN=local BLOOD_TOOLCHAIN_AUTO=0 BLOOD_CALLS=off
    if [ -d "$compiler/std-store" ]; then
      export BLOOD_STD_STORE="$compiler/std-store"
    fi
    export PATH="$compiler:$PATH"
    echo "=== Linux Kernel ==="
    uname -a
    blood --version
    clang --version | head -1
    echo "=== Real Linux Header ABI Checks ==="
    python3 -B /work/tests/linux_abi_check.py
    echo "=== Real Linux Kernel seccomp BPF Enforcement ==="
    python3 -B /work/tests/linux_seccomp_live.py
    echo "=== Build & Verify All 9 Pure Blood Linux x86_64 ELFs ==="
    mkdir -p "$tmp/bin"
    build_one() {
      name=$1; caps=$2; shift 2
      d="$tmp/pkg-$name"
      mkdir -p "$d"
      for m in "$@"; do cp "/work/src/$m.blood" "$d/$m.blood"; done
      printf "Package { name: \"rbd\", entry: \"rbd.main\", caps: [%s] }\n" "$caps" > "$d/package.blood"
      (cd "$d" && blood check >/dev/null && blood build --release --opt z -o "$tmp/bin/$name" >/dev/null)
      echo "BUILT $name ($(stat -c%s "$tmp/bin/$name")B)"
    }
    CORE="check theme region layout scene font raster vector wire display deskcalc vt500 query desk auth share pqc linux_abi pma kit tile atlas hvif extras live audio compositor apps2 bfs_wal codec_ext live24 deep kit_ext query_ext gfx_ext font_gpos deflate_dyn daemon_core aa_font ui_theme_icons ui_desktop beos_rt sandbox_rt olo_live enterprise_rt perf_rt"
    build_one rbd-core   ".Stdio"       $CORE main
    build_one rbd-render ".Stdio, .Env" $CORE render_main
    build_one olo-screen ".Stdio, .Env" $CORE olo_main
    build_one rbd-desk   ".Stdio, .Env" $CORE desk_main
    build_one rbd-auth   ".Stdio"       check auth auth_main
    build_one rbd-share  ".Stdio"       check auth share share_main
    build_one rbd-pqc      ".Stdio"       check auth pqc pqc_main
    build_one rbd-pqc-wire ".Stdio"       check auth share pqc pqc_wire pqc_wire_main
    build_one rbd-mldsa    ".Stdio"       check auth pqc mldsa mldsa_main
    echo "=== Blood Test Suite on Linux x86_64 ==="
    (cd "$tmp/pkg-rbd-core" && blood test)
    (cd "$tmp/pkg-rbd-pqc-wire" && blood test)
    (cd "$tmp/pkg-rbd-mldsa" && blood test)
    echo "=== Runtime Suites ==="
    python3 -B /work/tests/desk_test.py "$tmp/bin/rbd-desk"
    python3 -B /work/tests/olo_test.py "$tmp/bin/olo-screen"
    "$tmp/bin/rbd-core"
    "$tmp/bin/rbd-auth"
    "$tmp/bin/rbd-share"
    "$tmp/bin/rbd-pqc"
    "$tmp/bin/rbd-pqc-wire"
    "$tmp/bin/rbd-mldsa"
    echo "=== Two-Process AF_UNIX PQC Wire Exchange (ML-KEM-768 + ML-DSA-65 + RBPQ) ==="
    dp="$tmp/pkg-wire-peer"
    mkdir -p "$dp"
    for m in check auth share pqc mldsa pqc_wire; do cp "/work/src/$m.blood" "$dp/$m.blood"; done
    cp /work/tests/pqc_ipc_live.blood "$dp/main.blood"
    printf "Package { name: \"rbd\", entry: \"rbd.main\", caps: [.Stdio, .Env], ffi: Ffi { symbols: [\"read\", \"write\"] } }\n" > "$dp/package.blood"
    (cd "$dp" && blood check >/dev/null && blood build --release --opt z -o "$tmp/bin/rbd-wire-peer" >/dev/null)
    python3 -B /work/tests/pqc_ipc_test.py "$tmp/bin/rbd-wire-peer"
    echo "=== Live Blood Linux Kernel Syscall Harness (memfd seal + epoll/eventfd + AF_UNIX share) ==="
    dl="$tmp/pkg-linux-live"
    mkdir -p "$dl"
    for m in check region auth share linux_abi; do cp "/work/src/$m.blood" "$dl/$m.blood"; done
    cp /work/tests/linux_live.blood "$dl/main.blood"
    cat > "$dl/package.blood" <<EOF
Package { name: "rbd", entry: "rbd.main", caps: [.Stdio, .Fs], ffi: Ffi { symbols: ["memfd_create", "fcntl", "write", "read", "lseek", "close", "epoll_create1", "epoll_ctl", "epoll_wait", "eventfd", "socketpair"] } }
EOF
    (cd "$dl" && blood check >/dev/null && blood build --release --opt z -o "$tmp/bin/rbd-linux-live" >/dev/null)
    "$tmp/bin/rbd-linux-live"
    echo "=== Live Linux Kernel SCM_RIGHTS + timerfd + signalfd Harness ==="
    cp /work/tests/linux_scm_live.c "$tmp/linux_scm_live.c"
    gcc -O2 -Wall -Werror "$tmp/linux_scm_live.c" -o "$tmp/bin/linux_scm_live"
    "$tmp/bin/linux_scm_live"
    echo "=== Live Blood Multi-Client Daemon (epoll + AF_UNIX + sealed memfd + reincarnation) ==="
    ddm="$tmp/pkg-daemon-live"
    mkdir -p "$ddm"
    for m in check region auth linux_abi daemon_core; do cp "/work/src/$m.blood" "$ddm/$m.blood"; done
    cp /work/tests/rbd_daemon_live.blood "$ddm/main.blood"
    cat > "$ddm/package.blood" <<EOF
Package { name: "rbd", entry: "rbd.main", caps: [.Stdio, .Fs], ffi: Ffi { symbols: ["memfd_create", "fcntl", "write", "read", "close", "epoll_create1", "epoll_ctl", "epoll_wait", "socketpair"] } }
EOF
    (cd "$ddm" && blood check >/dev/null && blood build --release --opt z -o "$tmp/bin/rbd-daemon-live" >/dev/null)
    "$tmp/bin/rbd-daemon-live"
    echo "=== Three-Process Pure Blood Desktop IPC (epoll + sealed memfd + RBP2 v2 + ML-DSA-65 + named click) ==="
    dmp="$tmp/pkg-mp-peer"
    mkdir -p "$dmp"
    for m in check theme region layout scene font raster wire display auth share pqc mldsa pqc_wire linux_abi daemon_core sandbox_rt olo_live; do cp "/work/src/$m.blood" "$dmp/$m.blood"; done
    cp /work/tests/rbd_mp_peer.blood "$dmp/main.blood"
    cat > "$dmp/package.blood" <<EOF
Package { name: "rbd", entry: "rbd.main", caps: [.Stdio, .Env, .Fs], ffi: Ffi { symbols: ["fcntl", "getsockopt", "read", "write", "lseek", "close", "epoll_create1", "epoll_ctl", "epoll_wait"] } }
EOF
    (cd "$dmp" && blood check >/dev/null && blood build --release --opt z -o "$tmp/bin/rbd-mp-peer" >/dev/null)
    python3 -B /work/tests/rbd_mp_desktop_test.py "$tmp/bin/rbd-mp-peer"
    echo "=== Dynamic SCM_RIGHTS Double-Buffer Bridge into Pure Blood 3-Proc Desktop ==="
    cp /work/tests/rbd_mp_scm.c "$tmp/rbd_mp_scm.c"
    gcc -O2 -Wall -Wextra -Werror "$tmp/rbd_mp_scm.c" -o "$tmp/bin/rbd_mp_scm"
    "$tmp/bin/rbd_mp_scm" "$tmp/bin/rbd-mp-peer"
    echo "=== WM + REPL + RBP2 v2 Adversarial Fuzzing (Linux x86_64) ==="
    python3 -B /work/tests/wm_and_repl_fuzz.py "$tmp/bin/rbd-desk" "$tmp/bin/rbd-wire-peer"
    echo "=== Live Blood Tracker OS Backend (flock + fsetxattr + BFS WAL compaction) ==="
    dtk="$tmp/pkg-tracker-live"
    mkdir -p "$dtk"
    for m in check font bfs_wal query_ext; do cp "/work/src/$m.blood" "$dtk/$m.blood"; done
    cp /work/tests/rbd_tracker_live.blood "$dtk/main.blood"
    printf "Package { name: \"rbd\", entry: \"rbd.main\", caps: [.Stdio, .Fs], ffi: Ffi { symbols: [\"open\", \"flock\", \"fsetxattr\", \"fgetxattr\", \"fsync\", \"rename\", \"unlink\", \"write\", \"read\", \"lseek\", \"close\"] } }\n" > "$dtk/package.blood"
    (cd "$dtk" && blood check >/dev/null && blood build --release --opt z -o "$tmp/bin/rbd-tracker-live" >/dev/null)
    "$tmp/bin/rbd-tracker-live"
    echo "=== Cross-Arch Bit-Identical Golden PNG Check (macOS arm64 vs Linux x86_64) ==="
    python3 -B - <<PY
import hashlib, subprocess as sp
from pathlib import Path
cases = [
    ("classic-light", [str("$tmp/bin/rbd-render")]),
    ("classic-dark", [str("$tmp/bin/rbd-render"), "classic-dark"]),
    ("beos-light", [str("$tmp/bin/rbd-render"), "beos-light"]),
    ("beos-dark", [str("$tmp/bin/rbd-render"), "beos-dark"]),
    ("classic-light-2x", [str("$tmp/bin/rbd-render"), "classic-light", "2x"]),
    ("agent-screen-1", [str("$tmp/bin/olo-screen"), "--look"]),
    ("desk-suite", [str("$tmp/bin/rbd-desk"), "--look"]),
]
for label, cmd in cases:
    linux_png = sp.check_output(cmd, timeout=30)
    mac_png = Path(f"/work/tests/golden/{label}.png").read_bytes()
    hl = hashlib.sha256(linux_png).hexdigest()[:16]
    hm = hashlib.sha256(mac_png).hexdigest()[:16]
    assert linux_png == mac_png, f"MISMATCH {label}: linux={hl} mac={hm}"
    print(f"BIT-IDENTICAL {label:18} {len(linux_png):6}B sha256:{hl} (macOS arm64 == Linux x86_64)")
PY
    echo "=== Four-thread clock and input fixture (timerfd and simulated window stall) ==="
    gcc -O2 -Wall -Wextra -Werror -pthread /work/tests/kms_io.c -o "$tmp/bin/kms_io"
    timeout 10 "$tmp/bin/kms_io"
    cp /work/platform/beos_rt_live.c "$tmp/beos_rt_live.c"
    gcc -O2 -Wall -Wextra -Werror -pthread "$tmp/beos_rt_live.c" -o "$tmp/bin/beos_rt_live"
    timeout 10 "$tmp/bin/beos_rt_live"
    echo "=== Pillar 2: Live Sandbox Enforcement (RO seccomp + RLIMIT + timerfd deadline + SO_PEERCRED) ==="
    cp /work/platform/rbd_sandbox_live.c "$tmp/rbd_sandbox_live.c"
    gcc -O2 -Wall -Wextra -Werror "$tmp/rbd_sandbox_live.c" -o "$tmp/bin/rbd_sandbox_live"
    "$tmp/bin/rbd_sandbox_live"
    echo "=== Native C ABI fixture (sealed memfd + SCM_RIGHTS + named click, zero Wayland/X11) ==="
    cp /work/platform/client-abi/rbd_client.h /work/platform/client-abi/rbd_client.c /work/platform/client-abi/rbd_client_live.c "$tmp/"
    gcc -O2 -Wall -Wextra -Werror "$tmp/rbd_client.c" "$tmp/rbd_client_live.c" -o "$tmp/bin/rbd_client_live"
    timeout 10 "$tmp/bin/rbd_client_live"
    echo "=== Pillar 5: Live USB Sysfs Deny-by-Default Policy Probe ==="
    cp /work/platform/usb_policy_probe.c "$tmp/usb_policy_probe.c"
    gcc -O2 -Wall -Wextra -Werror "$tmp/usb_policy_probe.c" -o "$tmp/bin/usb_policy_probe"
    "$tmp/bin/usb_policy_probe"
    echo "=== Pillar 6: Live SIMD Throughput Benchmark (Scalar vs SWAR64 vs AVX2) ==="
    cp /work/platform/perf_simd_bench.c "$tmp/perf_simd_bench.c"
    gcc -O2 -Wall -Wextra -Werror "$tmp/perf_simd_bench.c" -o "$tmp/bin/perf_simd_bench"
    "$tmp/bin/perf_simd_bench"
    echo "=== ALL LINUX VM CHECKS PASSED ==="
  '
