#!/bin/bash
# Source this file from a build driver or run it to locate the checked toolchain.
set -euo pipefail
export LC_ALL=C
BLOOD_REV=11902ea066cac203fd4bf16db17514f1760ec324
SOURCE_SHA=19dfd93cc3844e1ccee316def349aa5cf3523febc07ec10067c34ac0de829ab8
case $(uname -sm) in
    'Darwin arm64')
        blood_cache=$HOME/Library/Caches/rboxb
        compiler_sha=390530da6033ccaad966ceba7b4e91098318f642119475248f27b21fdd25656f
        store_sha=495a771b8d9c89a2d2a8b8f6693925f47288b922bacf8467a34f55b26a10349c ;;
    'Linux x86_64')
        blood_cache=/cache
        compiler_sha=82bddabc4ae14bd372d4e0c111a84a18c7e43e1549831fa53937b189abdd6b93
        store_sha=67e765b40a4aa26ce6af320f4503b788142ac7904446ce9e9d85066378fba88c ;;
    *) echo 'Unsupported Blood host' >&2; exit 1 ;;
esac

fail_build() { printf '%s\n' "$*" >&2; exit 1; }
sha_file() { sha256sum <"$1" | cut -d' ' -f1; }
hash_store() (
    cd "$1"
    [[ -d std-store && ! -L std-store ]] || fail_build "Expected std-store at $PWD"
    local bad
    bad=$(find std-store ! -type d ! -type f -print -quit)
    [[ -z $bad ]] || fail_build "Unexpected standard store entry $bad"
    find std-store -type f -exec sha256sum {} + | sort | sha256sum | cut -d' ' -f1
)
checked_compiler() {
    local root
    root=$(cd "$1" && pwd -P)
    [[ -f $root/blood && -x $root/blood && ! -L $root/blood ]] || fail_build "Expected Blood in $root"
    [[ $(sha_file "$root/blood") == "$compiler_sha" ]] || fail_build "Expected Blood $BLOOD_REV"
    [[ $(hash_store "$root") == "$store_sha" ]] || fail_build 'Wrong Blood standard store'
    printf '%s\n' "$root"
}
select_compiler() {
    local exe location
    [[ ${BLOOD_TOOLCHAIN:-local} == local && ${BLOOD_TOOLCHAIN_AUTO:-0} == 0 && -z ${BLOOD_STD_SNAPSHOT:-} ]] ||
        fail_build 'Use the pinned local compiler with automatic toolchain selection disabled'
    exe=$(type -P blood) || fail_build "Blood $BLOOD_REV required on PATH"
    location=$(checked_compiler "$(dirname "$exe")")
    if [[ -n ${BLOOD_STD_STORE:-} ]]; then
        [[ $(cd "$BLOOD_STD_STORE" && pwd -P) == "$location/std-store" ]] || fail_build 'Mismatched Blood compiler and store'
    fi
    compiler=$location/blood
    export BLOOD_TOOLCHAIN=local BLOOD_TOOLCHAIN_AUTO=0 BLOOD_CALLS=off BLOOD_STD_STORE="$location/std-store"
    unset BLOOD_DB BLOOD_STD_SNAPSHOT BLOOD_PKG_CACHE
}
bounded() {
    if type -P timeout >/dev/null; then command timeout "$@"
    elif type -P gtimeout >/dev/null; then command gtimeout "$@"
    else fail_build 'Install GNU timeout or gtimeout for bounded builds'
    fi
}
# Literal replacement in disposable source files. Reject duplicate anchors
# and binary input. Reading to EOF preserves the final newline.
replace_once() {
    local file=$1 before=$2 after=$3 source rest
    if IFS= read -r -d '' source <"$file"; then fail_build "NUL in $file"; fi
    [[ $source == *"$before"* ]] || fail_build "Missing anchor in $file"
    rest=${source#*"$before"}
    [[ $rest != *"$before"* ]] || fail_build "Ambiguous anchor in $file"
    printf '%s%s%s' "${source%%"$before"*}" "$after" "$rest" >"$file"
}
if [[ ${BASH_SOURCE[0]} == "$0" ]]; then
    checked_compiler "${BLOOD_DIR:-$blood_cache/blood-$BLOOD_REV}"
fi
