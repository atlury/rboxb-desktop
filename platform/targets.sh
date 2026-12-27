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
for ((i=0; i<${#targets[@]}; i+=3)); do
    jobs=()
    for name in "${targets[@]:i:3}"; do
        compile_target "$1" "$name" >"$1/$name.log" &
        jobs+=("$!")
    done
    failed=0
    for pid in "${jobs[@]}"; do wait "$pid" || failed=1; done
    for name in "${targets[@]:i:3}"; do cat "$1/$name.log"; done
    ((failed == 0))
done
