#!/bin/bash
# Stage the portable process, private file, socket and test adapters.
set -euo pipefail
source "$(dirname "$0")/arm64.sh"
[[ $# == 1 || ( $# == 2 && $2 == --pi ) ]] || fail_build 'Usage: host.sh OUTPUT [--pi]'
select_compiler
umask 077
mkdir -p "$(dirname "$1")"
out=$(cd "$(dirname "$1")" && pwd -P)/${1##*/}
[[ ! -d $out ]]
pkg=$(mktemp -d "$(dirname "$out")/.host.XXXXXXXX")
trap 'trap "" HUP INT TERM; rm -rf -- "$pkg"' EXIT
trap "exit 1" HUP INT TERM
cp "$platform"/host/*.blood "$pkg/"
if [[ ${2:-} == --pi || $(uname) == Linux ]]; then
    cp "$platform"/host/linux/*.blood "$pkg/"
else
    cp "$platform"/host/darwin/*.blood "$pkg/"
    # Darwin closes inherited descriptors through its spawn flags.
    sed '/^    fn close_from(/d' "$platform/host/posix.blood" >"$pkg/posix.blood"
fi
# Generate the explicit import list from the small local FFI boundary.
symbols=$(sed -nE 's/^[[:space:]]*fn .* = "([A-Za-z0-9_]+)"$/("\1")/p' "$pkg"/*.blood | sort -u | tr -d '()' | paste -sd, -)
printf 'Package { name:"adapter",entry:"adapter.main",caps:[.Env,.Stdio,.Net],ffi:Ffi { symbols:[%s] } }\n' "$symbols" >"$pkg/package.blood"
if [[ ${2:-} == --pi ]]; then
    arm_link "$pkg" "$out" rbd-host '' --help
else
    blood_in "$pkg" check
    blood_in "$pkg" build --release --opt z -o "$pkg/rbd-host"
    chmod 755 "$pkg/rbd-host"
    mv -f "$pkg/rbd-host" "$out"
fi
