#!/bin/bash
if [ -z "${BASH_VERSION:-}" ]; then exec /bin/bash "$0" "$@"; fi
set -eu
umask 077
cd "$(dirname "$0")"
[ "$(uname -sm)" = "Darwin arm64" ] || { echo "Requires macOS arm64" >&2; exit 1; }
source ./toolchain.sh
compiler=$(checked_compiler)
RBD_LEAN=$(ELAN_TOOLCHAIN=leanprover/lean4:v4.37.1 elan which lean)
export RBD_LEAN
work=$(mktemp -d "${TMPDIR:-/tmp}/rbd-verify.XXXXXXXX")
trap 'rm -rf -- "$work"' EXIT
trap 'exit 1' HUP INT TERM
export HOME="$work" XDG_CACHE_HOME="$work/.cache" BLOOD_TOOLCHAIN=local BLOOD_TOOLCHAIN_AUTO=0 BLOOD_CALLS=off
unset BLOOD_STD_SNAPSHOT BLOOD_DB
export BLOOD_CACHE_DIR="$work/cache" BLOOD_STD_STORE="$compiler/std-store"
export PATH="$compiler:$PATH"
bash tests/integration_packages.sh "$work"
for pkg in "$work"/gate-*; do (cd "$pkg" && blood check && blood test && blood build --release --emit ir -o ir); done
release_child /bin/bash build.sh
