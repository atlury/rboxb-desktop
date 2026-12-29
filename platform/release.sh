#!/bin/bash
source "$(dirname "${BASH_SOURCE[0]}")/hex.sh"
# The locked driver owns both paths until publication. The second allocation
# may fail even when the repository has space for its staging directory.
build_workspace() {
    stage= temp=
    trap 'trap "" HUP INT TERM; if [[ $stage ]]; then rm -rf -- "$stage"; fi; if [[ $temp ]]; then rm -rf -- "$temp"; fi' EXIT
    trap 'exit 1' HUP INT TERM
    stage=$(mktemp -d "$1/.stage-XXXXXXXX")
    temp=$(mktemp -d)
}
# Invoke the release driver under a nonblocking directory flock.
build_locked() {
    local repo=$1 pkg=$2 out=$3 script=$4
    [[ $(uname -sm) == 'Darwin arm64' ]]
    [[ ! -L $out ]]
    mkdir -p "$out"
    lock_work=$(mktemp -d)
    trap 'trap "" HUP INT TERM; rm -rf -- "$lock_work"' EXIT
    trap 'exit 1' HUP INT TERM
    cp "$pkg"/*.blood "$lock_work/"
    (unset BLOOD_CC; cd "$lock_work" && bounded_child 120 "$compiler" build --release --opt z -o lock)
    cd "$repo"
    release_child "$lock_work/lock" "$out" "$script"
}
# Fingerprint raw bytes and relative file names, including new drivers and data.
fingerprint() (
    local file
    for file do
        [[ -f $file && ! -L $file ]] || fail_build "Expected plain file $file"
        printf '%s\0' "$file"
    done | {
        while IFS= read -r -d '' file; do
            printf '%s' "$file"
            digest_bytes "$file"
        done
    } | sha256sum | cut -d' ' -f1
)
