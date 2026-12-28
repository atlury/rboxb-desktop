#!/bin/bash
source "$(dirname "${BASH_SOURCE[0]}")/hex.sh"
# The lock helper enters /bin/bash on Darwin. Prefer the verifier's PATH
# Bash when the system shell ignores failed [[ ]] assertions under set -e.
# exec preserves the directory locks and the supervisor's process group.
if [[ ${1:-} == --locked ]] && (( BASH_VERSINFO[0] < 4 )); then
    if bash -c '(( BASH_VERSINFO[0] >= 4 ))'; then exec bash "$0" "$@"; fi
fi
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
    (unset BLOOD_CC; cd "$lock_work" && bounded 120 "$compiler" build --release --opt z -o lock)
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
