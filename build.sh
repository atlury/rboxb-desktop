#!/bin/bash
set -euo pipefail
umask 077
cd "$(dirname "$0")"
source platform/packages.sh
source platform/release.sh
require_release_bash "$desktop/build.sh" "$@"
: "${RBD_LEAN:?Run ./verify.sh to select the pinned compiler and proof checker}"
RBD_LEAN=$(checked_lean "$RBD_LEAN")
select_compiler
if [[ $# == 0 ]]; then
    build_locked "$desktop" "$platform/lock" "$desktop/bin" "$desktop/build.sh"
    exit
fi
[[ $# == 1 && $1 == --locked ]]
shopt -s nullglob
snapshot() {
    fingerprint src/*.blood platform/fonts/* platform/icons/* proofs/*.{lean,tla,cfg} tests/*.{sh,blood,c} \
        tests/*/*.blood tests/golden/*.png platform/*.{sh,Dockerfile,m,c,h,blood,js,html} \
        platform/host/*.blood platform/host/*/*.blood platform/lock/*.blood platform/client-abi/*.[ch] \
        platform/toolkits/* build.sh toolchain.sh verify*.sh
}
src_hash=$(snapshot)
stage=$(mktemp -d "$desktop/.stage-XXXXXXXX")
temp=$(mktemp -d)
trap 'trap "" HUP INT TERM; rm -rf -- "$stage" "$temp"' EXIT
trap 'exit 1' HUP INT TERM
report=$temp/results
{
    "$compiler" --version
    printf 'Blood dev %s\nCompiler SHA-256 %s\n' "$BLOOD_REV" "$compiler_sha"
    uname -srm
    printf 'Source SHA-256 %s\nB5 targets: %s\n' "$src_hash" "${targets[*]}"
} >"$report"
proofs=(proofs/*.lean)
for proof in "${proofs[@]}"; do
    echo "Checking Lean proof $proof"
    bounded 60 "$RBD_LEAN" -DwarningAsError=true "$proof"
done
n=${#proofs[@]}
echo "Lean proofs: $n/$n passed (-DwarningAsError=true) [$("$RBD_LEAN" --version)]" >>"$report"
printf '%s\n' "${targets[@]}" | sort >"$temp/targets"
while read -r name; do
    pkg=$temp/$name
    app=$stage/$name
    mkdir "$pkg"
    desktop_package "$pkg" "$name"
    echo "Checking $name"
    blood_in "$pkg" check
    case $name in rbd-core|rbd-pqc-wire|rbd-mldsa) blood_in "$pkg" test ;; esac
    blood_in "$pkg" build --release --opt z -o "$app"
    [[ $(/usr/bin/lipo -archs "$app") == arm64 ]]
    libs=$(/usr/bin/otool -L "$app" | sed -En '2,$s/^[[:space:]]*([^[:space:]]+).*/\1/p')
    [[ $libs == /usr/lib/libSystem.B.dylib ]]
    bounded 10 /usr/bin/codesign --verify "$app"
    /usr/bin/nm -u "$app" >"$temp/imports"
    if grep -Ew '_(fork|execvp|execve|posix_spawn|posix_spawnp|pthread_create|socket|system|dlopen|unlinkat|renameatx_np|fchmod|fchown|kill|pwrite)' "$temp/imports"; then fail_build "Forbidden imports in $name"; fi
done <"$temp/targets"
for name in rbd-core rbd-auth rbd-share rbd-pqc rbd-pqc-wire rbd-mldsa; do
    output=$(bounded_child 10 "$stage/$name")
    printf 'Binary run: %s\n' "$output" | tee -a "$report"
    if [[ $name == rbd-core ]]; then echo 'Mach-O arm64, libSystem-only, codesign verified, zero forbidden imports' >>"$report"; fi
done
export RBD_HOST=$temp/rbd-host RBD_ORACLE=$temp/fixture
bash "$platform/host.sh" "$RBD_HOST"
mkdir "$temp/oracle"; cp tests/oracle/*.blood "$temp/oracle/"
blood_in "$temp/oracle" build --release -o "$RBD_ORACLE"
suite() {
    local name=$1
    shift
    echo "Running $name"
    local limit=900
    # 194 check/build refusals plus a fresh executable witness for each.
    if [[ $name == negative ]]; then limit=1800; fi
    bounded_child "$limit" bash "tests/$name.sh" "$@" | tee -a "$report"
}
suite view_test --gate "$stage/rbd-view"
suite remote_test "$stage/rbd-view"
suite golden "$stage/rbd-render"
suite olo_test "$stage/olo-screen"
suite desk_test "$stage/rbd-desk"
suite wm_and_repl_fuzz "$stage/rbd-desk"
suite schedule_test "$stage"
suite platform_test
suite negative
[[ $(snapshot) == "$src_hash" ]] || fail_build 'Source changed during verification'
while read -r name; do
    b=$stage/$name
    printf '%-12s %8d  %s\n' "$name" "$(wc -c <"$b")" "$(sha_file "$b")" >>"$report"
    [[ ! -d bin/$name ]]
done <"$temp/targets"
cp "$report" "$stage/RESULTS.txt"
while read -r name; do mv -f "$stage/$name" "bin/$name"; done <"$temp/targets"
mv -f "$stage/RESULTS.txt" RESULTS.txt
