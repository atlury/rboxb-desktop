#!/bin/bash
# Host-side A53 compilation and immutable Linux link environment.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/packages.sh"
target_abi=aarch64-unknown-linux-gnu
builder() {
    [[ ${RBD_BUILD_IMAGE:-} =~ ^sha256:[0-9a-f]{64}$ ]] || fail_build 'Set RBD_BUILD_IMAGE to the immutable builder image ID'
    local limit=$1
    shift
    bounded "$limit" docker run --rm -i --network=none --read-only --cap-drop=ALL --user=65534:65534 \
        --security-opt=no-new-privileges --pids-limit=128 --tmpfs=/tmp:rw,exec,nosuid,nodev,size=384m \
        "$RBD_BUILD_IMAGE" "$@"
}
builder_child() {
    [[ ${RBD_BUILD_IMAGE:-} =~ ^sha256:[0-9a-f]{64}$ ]] || fail_build 'Set RBD_BUILD_IMAGE to the immutable builder image ID'
    local limit=$1
    shift
    bounded_child "$limit" docker run --rm -i --network=none --read-only --cap-drop=ALL --user=65534:65534 \
        --security-opt=no-new-privileges --pids-limit=128 --tmpfs=/tmp:rw,exec,nosuid,nodev,size=384m \
        "$RBD_BUILD_IMAGE" "$@"
}
check_elf() {
    local report=$1 name=$2 dep libs
    grep -Eq 'Machine:[[:space:]]+AArch64' "$report"
    grep -Eq 'Type:[[:space:]]+DYN' "$report"
    grep -Eq 'GNU_STACK[[:space:]].* RW[[:space:]]+0x' "$report"
    grep -Fq GNU_RELRO "$report"
    grep -F '(FLAGS_1)' "$report" | grep -w NOW | grep -w PIE >/dev/null
    if grep -Eq '\((RPATH|RUNPATH|TEXTREL)\)|(^|[[:space:]])RWE([[:space:]]|$)' "$report"; then fail_build "Unsafe $name ELF"; fi
    libs=$(sed -nE 's/.*\(NEEDED\)[^[]*\[([^]]*)\].*/\1/p' "$report")
    grep -Fxq libc.so.6 <<<"$libs"
    while read -r dep; do
        case $dep in
            libc.so.6|libm.so.6|ld-linux-aarch64.so.1|libgcc_s.so.1) ;;
            libasound.so.2) [[ $name == rbd-present || $name == rbd-audio ]] ;;
            libdrm.so.2) [[ $name == rbd-session ]] ;;
            *) fail_build "Unexpected $name dependency $dep" ;;
        esac
    done <<<"$libs"
}
# Strip the compiler's newer baseline. Keep optional features only when
# every caller of the attribute group is an approved dispatched function.
a53_ir() (
    local src=$1 temp=$2 line group feature defs fn attr rep users
    local base='+v8.2a,+dotprod,+lse'
    local pattern='^attributes (#[0-9]+) = \{[^{}]*\}$'
    local item='"target-(cpu|features)"="([^"]*)"'
    local caller='^define internal fastcc [^@]+@__blood_([A-Za-z0-9_]+)\('
    : >"$temp.sed"
    grep -E '"target-' "$src" >"$temp.attrs" || [[ $? == 1 ]]
    while IFS= read -r line; do
        [[ $line =~ $pattern ]] || fail_build 'Unexpected LLVM attribute location'
        group=${BASH_REMATCH[1]}
        local old=$line
        while [[ $line =~ $item ]]; do
            attr=${BASH_REMATCH[0]}; feature=${BASH_REMATCH[2]}; rep=
            [[ ${line%%"$attr"*} != *'"target-'* ]] || fail_build "Unexpected compiler attribute before $attr"
            case ${BASH_REMATCH[1]}:$feature in
                cpu:generic|features:"$base") ;;
                features:"$base",+sha2|features:"$base",+sha3|features:"$base",+aes)
                    feature=${feature#"$base,"}
                    defs=$(grep -E "^define .* $group([^0-9]|$)" "$src")
                    [[ -n $defs ]]
                    while IFS= read -r fn; do
                        [[ $fn =~ $caller ]] || fail_build "Review $group users"
                        case $feature:${BASH_REMATCH[1]} in
                            +sha2:sha256_arm|+sha2:sha1_arm|+sha3:sha512_arm) ;;
                            +aes:aes_ctr_arm|+aes:aes_ctr_mk_arm|+aes:crc32_arm_clmul|+aes:crc32_arm_clmul_fold|+aes:crc32_ieee_arm|+aes:ghash_arm|+aes:ghash_bswap16|+aes:ghash_gmul1|+aes:ghash_gred|+aes:ghash_pows_arm) ;;
                            *) fail_build "Check feature $feature in $fn" ;;
                        esac
                    done <<<"$defs"
                    rep="\"target-features\"=\"$feature\"" ;;
                *) fail_build "Unexpected compiler attribute $attr" ;;
            esac
            line=${line#*"$attr"}
            printf '/^attributes %s /s/%s/%s/g\n' "$group" "${attr//./\\.}" "$rep" >>"$temp.sed"
        done
        [[ $line != *'"target-'* ]] || fail_build "Malformed target attribute in $old"
    done <"$temp.attrs"
    sed -f "$temp.sed" "$src"
)
arm_compile() {
    local shard=$1 obj=$2
    a53_ir "$shard" "$obj" | bounded_child 90 clang -x ir --target="$target_abi" -mcpu=cortex-a53 -mno-outline-atomics \
        -Oz -Wno-override-module -ffp-contract=off -ffunction-sections -fdata-sections -fPIC -c - -o "$obj"
    rm "$obj.sed" "$obj.attrs"
}
check_session_abi() (
    local expected=$1
    shift
    grep -hE '^[[:space:]]*declare[[:space:]].*@"?rbd_' "$@" | sort -u | diff -u <(sort -u "$expected") -
)
arm_link() (
    local pkg=$1 out=$2 name=$3 startup=${4:-} help=${5:-} ir shard libs= expected=0 write_error=1 script
    dir=$(mktemp -d "${TMPDIR:-/tmp}/rbd-link.XXXXXXXX")
    app=
    trap 'trap "" HUP INT TERM; rm -rf -- "$dir"; if [[ $app ]]; then rm -f -- "$app"; fi' EXIT
    trap "exit 1" HUP INT TERM
    app=$(mktemp "$out.XXXXXXXX")
    mkdir "$dir/objs"
    blood_in "$pkg" check
    if [[ $name == rbd-session ]]; then blood_in "$pkg" test; fi
    blood_in "$pkg" build --target "$target_abi" --release --emit ir -o ir
    if [[ $name == rbd-session ]]; then
        check_session_abi "$pkg/session.abi" "$pkg"/ir/*.ll
    fi
    for ir in "$pkg"/ir/*.ll; do
        shard=${ir##*/}
        arm_compile "$ir" "$dir/objs/${shard%.ll}.o"
    done
    if [[ -n $startup ]]; then cp "$startup" "$dir/objs/stdio.obj"; fi
    case $name in
        chroot) write_error=125 ;;
        rbd-view) expected=1 ;;
        rbd-present|rbd-present-ipc)
            cp "$platform/client-abi/rbd_client.c" "$dir/objs/bridge.c"
            cp "$platform/client-abi/rbd_client.h" "$dir/objs/"
            expected=1 ;;
    esac
    if [[ $name == rbd-present || $name == rbd-audio ]]; then libs=-lasound; fi
    if [[ $name == rbd-session ]]; then
        mkdir -p "$dir/objs/platform/client-abi"
        cp "$platform"/{hdmi.c,apps.h,session.h,actions.h,netlink.h,policy.h,display_time.h,panel_refresh.h,metrics.h,counters.h,documents.h,input.c,panel.c,playback.c} "$dir/objs/platform/"
        cp "$platform"/client-abi/rbd_{client,scene}.[ch] "$dir/objs/platform/client-abi/"
        script=$(cat <<'LINK'
set -eu
d=$(mktemp -d)
trap 'trap "" HUP INT TERM; rm -rf "$d"' EXIT
trap "exit 1" HUP INT TERM
cd "$d"
tar xf -
aarch64-linux-gnu-gcc -Os -mcpu=cortex-a53 -Wall -Werror -Wextra -Wmissing-prototypes -D_FORTIFY_SOURCE=2 \
    -fstack-protector-strong -fPIE -pie -s -ffunction-sections -fdata-sections \
    -Wl,--wrap=fstat,--gc-sections,-z,max-page-size=4096,-z,separate-code,--build-id=none,-z,now,-z,relro,-z,noexecstack \
    -I/usr/include/libdrm platform/hdmi.c platform/input.c platform/panel.c platform/playback.c platform/client-abi/rbd_client.c platform/client-abi/rbd_scene.c \
    *.o -L/usr/lib/aarch64-linux-gnu -ldrm -lutil -lm -ldl -lpthread -o app
cat app
LINK
)
    else
        script=$(printf 'libs=%s\nexpected=%s\nwrite_error=%s\nargs=%s\n' "$libs" "$expected" "$write_error" "$help"
            cat <<'LINK'
set -eu
d=$(mktemp -d)
trap 'trap "" HUP INT TERM; rm -rf "$d"' EXIT
trap "exit 1" HUP INT TERM
cd "$d"
tar xf -
startup=
# Keep the CLI constructor ahead of the Blood runtime and outside the glob.
if test -f stdio.obj; then startup=stdio.obj; fi
if test -f bridge.c; then
    aarch64-linux-gnu-gcc -Os -Wall -Wextra -Werror -fPIE -ffunction-sections -fdata-sections -fstack-protector-strong -D_FORTIFY_SOURCE=2 -c bridge.c -o bridge.o
fi
aarch64-linux-gnu-gcc -pie -s -Wl,--gc-sections,-z,max-page-size=4096,-z,separate-code,--build-id=none,-z,relro,-z,now,-z,noexecstack $startup *.o $libs -lm -ldl -lpthread -o app
# Check each program's startup contract on the target ISA.
rc=0
qemu-aarch64 -L /usr/aarch64-linux-gnu -cpu cortex-a53 ./app $args </dev/null >/dev/null || rc=$?
test "$rc" = "$expected"
if test -n "$startup"; then
    rc=0
    qemu-aarch64 -L /usr/aarch64-linux-gnu -cpu cortex-a53 ./app $args </dev/null >&- 2>/dev/null || rc=$?
    test "$rc" = "$write_error"
fi
cat app
LINK
)
    fi
    COPYFILE_DISABLE=1 tar -C "$dir/objs" -cf - . | builder_child 300 sh -ec "$script" >"$app"
    [[ $(od -An -tx1 -N6 "$app" | tr -d ' \n') == 7f454c460201 && $(od -An -tx1 -j18 -N2 "$app" | tr -d ' \n') == b700 ]]
    builder 30 sh -ec 'cat >/tmp/app; aarch64-linux-gnu-readelf -Whld /tmp/app' <"$app" >"$dir/elf"
    check_elf "$dir/elf" "$name"
    [[ ! -d $out ]]
    chmod 755 "$app"
    mv -f "$app" "$out"
    printf '%s %d\n' "$name" "$(wc -c <"$out")"
)
arm_program() (
    local name=$1 out=$2
    pkg=$(mktemp -d "${TMPDIR:-/tmp}/rbd-a53.XXXXXXXX")
    trap 'trap "" HUP INT TERM; rm -rf -- "$pkg"' EXIT
    trap "exit 1" HUP INT TERM
    prepare_package "$pkg" "$name"
    arm_link "$pkg" "$out" "$name"
)
if [[ ${BASH_SOURCE[0]} == "$0" ]]; then
    select_compiler
    out=${1:?Expected output directory}
    shift
    mkdir -p "$out"
    if [[ $# == 0 ]]; then set -- "${targets[@]}"; fi
    for name; do arm_program "$name" "$out/$name"; done
fi
