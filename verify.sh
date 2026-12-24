#!/bin/sh
# Pin Blood dev 3118b9b4 by reusing ~/Library/Caches/rboxb (read-only).
set -eu
umask 077
cd "$(dirname "$0")"
[ "$(uname -sm)" = "Darwin arm64" ] || { echo "Requires macOS arm64" >&2; exit 1; }
revision=3118b9b4f3b4dc653c4e80c7a56d32129265ff2d
compiler="${BLOOD_DIR:-$HOME/Library/Caches/rboxb/blood-$revision}"
[ -d "$compiler" ] || { echo "Pinned Blood compiler not found at $compiler" >&2; exit 1; }
RBD_LEAN=$(ELAN_TOOLCHAIN=leanprover/lean4:v4.37.1 elan which lean)
export RBD_LEAN
work=$(mktemp -d "${TMPDIR:-/tmp}/rbd-verify.XXXXXXXX")
trap 'rm -rf -- "$work"' EXIT
trap 'exit 1' HUP INT TERM
export HOME="$work" XDG_CACHE_HOME="$work/.cache" BLOOD_TOOLCHAIN=local BLOOD_TOOLCHAIN_AUTO=0 BLOOD_CALLS=off
unset BLOOD_STD_STORE BLOOD_STD_SNAPSHOT BLOOD_DB
(cd "$compiler"
    echo '8838577bb906c322438da3482ff7be10cd060878b2b793c27ecee187d346bda4  blood' | shasum -a 256 -c -
    echo 'aec1a51553bceadfd2d53b1e28f1f309de0ca5352767f526d69533cfe37efaae  std-store/sysroot.k2' | shasum -a 256 -c -
    shasum -a 256 -c SHA256SUMS >/dev/null
)
export BLOOD_STD_STORE="$compiler/std-store" RBOXB_DESKTOP_BLOOD_REVISION="$revision"
PATH="$compiler:$PATH" python3 -B -u build.py
