#!/bin/bash
if [ -z "${BASH_VERSION:-}" ]; then exec env bash "$0" "$@"; fi
set -eu
umask 077
cd "$(dirname "$0")"
[ "$(uname -sm)" = "Darwin arm64" ] || { echo "Requires macOS arm64" >&2; exit 1; }
source platform/packages.sh
require_release_bash "$desktop/verify.sh" "$@"
location=$(checked_compiler)
RBD_LEAN=$(checked_lean "${RBD_LEAN:-}")
export RBD_LEAN
work=$(mktemp -d "${TMPDIR:-/tmp}/rbd-verify.XXXXXXXX")
trap 'trap "" HUP INT TERM; rm -rf -- "$work"' EXIT
trap 'exit 1' HUP INT TERM
export HOME="$work" XDG_CACHE_HOME="$work/.cache" BLOOD_TOOLCHAIN=local BLOOD_TOOLCHAIN_AUTO=0 BLOOD_CALLS=off
unset BLOOD_STD_SNAPSHOT BLOOD_DB BLOOD_CC BLOOD_PKG_CACHE
export BLOOD_CACHE_DIR="$work/cache" BLOOD_STD_STORE="$location/std-store"
export PATH="$location:$PATH"
select_compiler
bash platform/diagnostics.sh --check
bash tests/integration_packages.sh "$work"
for pkg in "$work"/gate-*; do
    blood_in "$pkg" check
    blood_in "$pkg" test
    blood_in "$pkg" build --release --emit ir -o ir
done
release_child bash build.sh
