#!/bin/sh
# Run full rboxb-desktop verification inside the Linux x86_64 Docker VM (colima rboxv).
set -eu
ROOT=$(cd "$(dirname "$0")" && pwd -P)
work=$(mktemp -d)
trap 'trap "" HUP INT TERM; rm -rf -- "$work"' EXIT
trap "exit 1" HUP INT TERM
bash "$ROOT/tests/integration_packages.sh" "$work"
# Transfer the fixtures over stdin. Private compiler caches grow beyond
# the overlay space available on small VMs. Reserve a writable scratch
# filesystem for the run and allow the unprivileged media peer to use it.
(cd "$work" && COPYFILE_DISABLE=1 tar -cf - gate-session gate-stream gate-player gate-direct) |
docker run -i --rm --network=none --tmpfs /tmp:rw,exec,nosuid,nodev,mode=1777,size=12g \
  -e BLOOD_THREADS=2 -e BLOOD_JOBS=2 \
  -v "${RBD_BLOOD_CACHE:-rbd-linux-blood}:/cache:ro" \
  -v "$ROOT:/work:ro" \
  sha256:cc082a4f361a2860c78b194f7fa186546e3d09e1988b8711f970425793a1c4ed bash -euo pipefail -c '
    [[ $(uname -m) == x86_64 ]] || { echo "Expected x86_64 Linux guest" >&2; exit 1; }
    compiler=$(bash /work/toolchain.sh)
    tmp=$(mktemp -d /tmp/rbd-linux.XXXXXX)
    trap "trap \"\" HUP INT TERM; rm -rf $tmp" EXIT
    trap "exit 1" HUP INT TERM
    export HOME="$tmp" XDG_CACHE_HOME="$tmp/.cache"
    unset BLOOD_STD_SNAPSHOT BLOOD_DB
    export BLOOD_TOOLCHAIN=local BLOOD_TOOLCHAIN_AUTO=0 BLOOD_CALLS=off
    export BLOOD_CACHE_DIR="$tmp/cache" BLOOD_STD_STORE="$compiler/std-store"
    export PATH="$compiler:$PATH"
    source /work/platform/packages.sh
    select_compiler
    tar -xf - -C "$tmp"
    test -d "$tmp/gate-session" && test -d "$tmp/gate-stream" && test -d "$tmp/gate-player" && test -d "$tmp/gate-direct" || exit 1
    for pkg in "$tmp"/gate-*; do
        blood_in "$pkg" check
        blood_in "$pkg" test
        blood_in "$pkg" build --release --emit ir -o ir
    done
    # Staged sources are read-only from here on. Compile their private
    # mutations alongside the independent ELF targets and join both gates.
    cleanup_linux() {
        workers_cancel
        if [[ -n $media ]]; then rm -rf -- "$media"; fi
        rm -rf -- "$tmp"
    }
    media=
    workers_init
    trap "trap \"\" HUP INT TERM; cleanup_linux" EXIT
    mkdir "$tmp/negative-cache"
    mkdir -p "$tmp/bin"
    blood_in "$tmp/gate-stream" build --release --opt z -o "$tmp/bin/rbd-stream"
    worker_start "$tmp" exec env BLOOD_CACHE_DIR="$tmp/negative-cache" bash /work/tests/negative.sh --staged "$tmp"
    echo "=== Linux Kernel ==="
    uname -srvm
    sha256sum "$compiler"
    blood --version
    clang --version | head -1
    cc -O2 -Wall -Wextra -Werror -pthread /work/tests/playback_channel.c -o "$tmp/playback-channel"
    "$tmp/playback-channel"
    cc -std=c11 -Wall -Wextra -Werror /work/tests/panel_refresh.c -o "$tmp/panel-refresh"
    bounded 5 "$tmp/panel-refresh"
    echo "=== Real Linux Header ABI Checks ==="
    bash /work/tests/linux_abi_check.sh
    echo "=== Real Linux Kernel seccomp BPF Enforcement ==="
    bash /work/tests/linux_seccomp_live.sh
    echo "=== Build & Verify All Pure Blood Linux x86_64 ELFs ==="
    mkdir -p "$tmp/bin"
    bash /work/platform/targets.sh "$tmp"
    echo "=== Blood Test Suite on Linux x86_64 ==="
    blood_in "$tmp/pkg-rbd-core" test
    blood_in "$tmp/pkg-rbd-pqc-wire" test
    blood_in "$tmp/pkg-rbd-mldsa" test
    echo "=== Shared surface alpha and coverage ==="
    surface="$tmp/pkg-shared-surface"
    mkdir "$surface"
    cp "$tmp/pkg-rbd-render"/*.blood "$surface/"
    cp /work/tests/shared_surface.blood "$surface/render_main.blood"
    cat > "$surface/package.blood" <<EOF
Package { name:"rbd",entry:"rbd.main",caps:[.Fs],ffi:Ffi { symbols:["memfd_create","ftruncate"] } }
EOF
    (cd "$surface" && blood check && blood build --release --opt z -o "$tmp/bin/shared-surface")
    "$tmp/bin/shared-surface"
    echo "=== Runtime Suites ==="
    export RBD_HOST="$tmp/bin/rbd-host" RBD_ORACLE="$tmp/fixture"
    bash /work/platform/host.sh "$RBD_HOST"
    "$RBD_HOST" surface-check
    # The stream peer refuses uid 0. Keep the build tree private and expose
    # only the two test programs to an unprivileged account in this container.
    if (( EUID == 0 )); then
        media=$(mktemp -d /tmp/rbd-media.XXXXXX)
        install -m 0555 "$RBD_HOST" "$tmp/bin/rbd-stream" "$media/"
        chmod 0711 "$media"
        HOME=/tmp RBD_HOST="$media/rbd-host" setpriv --reuid=65534 --regid=65534 --clear-groups \
            bash /work/tests/media_test.sh "$media/rbd-stream"
    else
        bash /work/tests/media_test.sh "$tmp/bin/rbd-stream"
    fi
    mkdir "$tmp/oracle"; cp /work/tests/oracle/*.blood "$tmp/oracle/"
    (cd "$tmp/oracle" && blood build --release -o "$RBD_ORACLE")
    bash /work/tests/desk_test.sh "$tmp/bin/rbd-desk"
    bash /work/tests/schedule_test.sh "$tmp/bin"
    bash /work/tests/platform_test.sh
    bash /work/tests/olo_test.sh "$tmp/bin/olo-screen"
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
    bash /work/tests/pqc_ipc_test.sh "$tmp/bin/rbd-wire-peer"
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
    cp "$tmp/pkg-rbd-render"/*.blood "$dmp/"
    rm "$dmp/render_main.blood"
    for m in wire display auth share pqc mldsa pqc_wire linux_abi daemon_core sandbox_rt olo_live; do cp "/work/src/$m.blood" "$dmp/$m.blood"; done
    cp /work/tests/rbd_mp_peer.blood "$dmp/main.blood"
    cat > "$dmp/package.blood" <<EOF
Package { name: "rbd", entry: "rbd.main", caps: [.Stdio, .Env, .Fs], ffi: Ffi { symbols: ["fcntl", "getsockopt", "read", "write", "lseek", "close", "epoll_create1", "epoll_ctl", "epoll_wait"] } }
EOF
    (cd "$dmp" && blood check >/dev/null && blood build --release --opt z -o "$tmp/bin/rbd-mp-peer" >/dev/null)
    bash /work/tests/rbd_mp_desktop_test.sh "$tmp/bin/rbd-mp-peer"
    echo "=== Dynamic SCM_RIGHTS Double-Buffer Bridge into Pure Blood 3-Proc Desktop ==="
    cp /work/tests/rbd_mp_scm.c "$tmp/rbd_mp_scm.c"
    gcc -O2 -Wall -Wextra -Werror "$tmp/rbd_mp_scm.c" -o "$tmp/bin/rbd_mp_scm"
    "$tmp/bin/rbd_mp_scm" "$tmp/bin/rbd-mp-peer"
    echo "=== WM + REPL + RBP2 v2 Adversarial Fuzzing (Linux x86_64) ==="
    bash /work/tests/wm_and_repl_fuzz.sh "$tmp/bin/rbd-desk" "$tmp/bin/rbd-wire-peer"
    echo "=== Live Blood Tracker OS Backend (flock + fsetxattr + BFS WAL compaction) ==="
    dtk="$tmp/pkg-tracker-live"
    mkdir -p "$dtk"
    for m in check font bfs_wal query_ext; do cp "/work/src/$m.blood" "$dtk/$m.blood"; done
    cp /work/tests/rbd_tracker_live.blood "$dtk/main.blood"
    printf "Package { name: \"rbd\", entry: \"rbd.main\", caps: [.Stdio, .Fs], ffi: Ffi { symbols: [\"arc4random_uniform\",\"open\", \"flock\", \"fsetxattr\", \"fgetxattr\", \"fsync\", \"rename\", \"unlink\", \"write\", \"read\", \"lseek\", \"close\"] } }\n" > "$dtk/package.blood"
    (cd "$dtk" && blood check >/dev/null && blood build --release --opt z -o "$tmp/bin/rbd-tracker-live" >/dev/null)
    "$tmp/bin/rbd-tracker-live"
    echo "=== Cross-Arch Bit-Identical Golden PNG Check (macOS arm64 vs Linux x86_64) ==="
    bash /work/tests/cross_frames.sh "$tmp/bin"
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
    abi=/work/platform/client-abi
    gcc -O2 -Wall -Wextra -Werror -I"$abi" "$abi/rbd_client.c" "$abi/rbd_scene.c" /work/tests/scene_live.c -o "$tmp/bin/scene"
    timeout 10 "$tmp/bin/scene" > "$tmp/frame"
    test "$(wc -c < "$tmp/frame")" = 1024000
    echo "=== Pillar 5: Live USB Sysfs Deny-by-Default Policy Probe ==="
    cp /work/platform/usb_policy_probe.c "$tmp/usb_policy_probe.c"
    gcc -O2 -Wall -Wextra -Werror "$tmp/usb_policy_probe.c" -o "$tmp/bin/usb_policy_probe"
    "$tmp/bin/usb_policy_probe"
    echo "=== Pillar 6: Live SIMD Throughput Benchmark (Scalar vs SWAR64 vs AVX2) ==="
    cp /work/platform/perf_simd_bench.c "$tmp/perf_simd_bench.c"
    gcc -O2 -Wall -Wextra -Werror "$tmp/perf_simd_bench.c" -o "$tmp/bin/perf_simd_bench"
    "$tmp/bin/perf_simd_bench"
    workers_wait
    echo "=== ALL LINUX VM CHECKS PASSED ==="
  '
