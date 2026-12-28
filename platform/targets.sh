#!/bin/bash
set -euo pipefail
source "$(dirname "$0")/packages.sh"
select_compiler
compile_target() (
    local pkg=$1/pkg-$2 binary=$1/bin/$2
    mkdir "$pkg"
    desktop_package "$pkg" "$2"
    blood_in "$pkg" check
    blood_in "$pkg" build --release --opt z -o "$binary"
    printf 'BUILT %s (%dB) %s\n' "$2" "$(wc -c <"$binary")" "$(sha_file "$binary")"
)
workers_init
trap 'trap "" HUP INT TERM; workers_cancel' EXIT
for ((i=0; i<${#targets[@]}; i+=3)); do
    for name in "${targets[@]:i:3}"; do
        worker_start "$1" compile_target "$1" "$name" >"$1/$name.log"
    done
    failed=0
    workers_wait || { failed=1; workers_cancel; }
    for name in "${targets[@]:i:3}"; do cat "$1/$name.log"; done
    ((failed == 0))
done
