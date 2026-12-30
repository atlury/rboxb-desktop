#!/bin/bash
# Build isolated Blood packages from the desktop tree and its pinned dependencies.
set -euo pipefail
source "$(dirname "${BASH_SOURCE[0]}")/rboxb.sh"
targets=(rbd-core rbd-view rbd-render olo-screen rbd-desk rbd-auth rbd-share rbd-pqc rbd-pqc-wire rbd-mldsa)
CORE_MODULES='check theme region layout scene font raster drawing vector wire display deskcalc vt500 query desk auth share linux_abi pma kit tile atlas hvif extras live audio compositor apps2 bfs_wal codec_ext live24 deep kit_ext query_ext gfx_ext font_gpos deflate_dyn daemon_core aa_font ui_theme_icons ui_desktop beos_rt sandbox_rt olo_live enterprise_rt perf_rt'
PAINT='check theme region font raster drawing audio aa_font ui_theme_icons'
LAYOUT="$PAINT layout scene"
SCREEN="$LAYOUT wire display pma extras"
NATIVE="$SCREEN deskcalc kit compositor apps2 kit_ext ui_desktop"
compile_time=180
if [[ $(uname) == Linux ]]; then
    compile_time=480
    # A full session check can take more than eight minutes in a TCG
    # guest. Change only the compiler deadline on that CPU model.
    if grep -Eq '^model name[[:space:]]*:[[:space:]]*QEMU TCG' /proc/cpuinfo; then compile_time=1200; fi
fi

atlas() {
    local pkg=$1 name=$2 size
    if [[ $name == rbd-session || $name == rbd-view ]]; then
        [[ $(sha_file "$platform/fonts/ui.rba") == 4a3877ad218949af62234110096834d85a9e5b368b5ec35996b97ae2f31d132f ]] || fail_build 'UI atlas changed'
        [[ $(sha_file "$platform/icons/icons.rba") == 2c795b55ec847c02cf868a529287f8a2153e6c6d60a541d6f27d1b8a3d005a0f ]] || fail_build 'Icon atlas changed'
        cat "$platform/fonts/ui.rba" "$platform/icons/icons.rba" >"$pkg/font.bin"
    else printf '\0' >"$pkg/font.bin"; fi
    size=$(wc -c <"$pkg/font.bin")
    {
        printf 'namespace rbd\nconst FACE_DATA: [u8;%d] = b"' "$size"
        od -An -tx1 -v "$pkg/font.bin" | tr -d ' \n' | sed 's/../\\x&/g'
        printf '"\n'
    } >"$pkg/face_data.blood"
    rm "$pkg/font.bin"
}
desktop_package() {
    local pkg=$1 name=$2 ffi=${3:-} modules caps module
    case $name in
        rbd-core) modules="$CORE_MODULES pqc main"; caps='.Stdio' ;;
        rbd-view) modules="$PAINT bfs_wal replay view_main"; caps='.Stdio' ;;
        rbd-render) modules="$LAYOUT render_main"; caps='.Stdio, .Env' ;;
        olo-screen) modules="$SCREEN olo_main"; caps='.Stdio, .Env' ;;
        rbd-desk) modules="$CORE_MODULES desk_main"; caps='.Stdio, .Env' ;;
        rbd-auth) modules="check auth auth_main"; caps='.Stdio' ;;
        rbd-share) modules="check auth share share_main"; caps='.Stdio' ;;
        rbd-pqc) modules="check auth pqc pqc_main"; caps='.Stdio' ;;
        rbd-pqc-wire) modules="check auth share pqc pqc_wire pqc_wire_main"; caps='.Stdio' ;;
        rbd-mldsa) modules="check auth pqc mldsa mldsa_main"; caps='.Stdio' ;;
        rbd-session)
            modules="$NATIVE observations settings desktop tray accessories utilities activity native extra documents panels pointer session"
            caps='.Env, .Fs' ;;
        *) fail_build "Unknown desktop target $name" ;;
    esac
    for module in $modules; do cp "$desktop/src/$module.blood" "$pkg/"; done
    if [[ " $modules " == *' aa_font '* ]]; then atlas "$pkg" "$name"; fi
    if [[ -n $ffi ]]; then ffi=", ffi: Ffi { symbols: [$ffi] }"; fi
    printf 'Package { name: "rbd", entry: "rbd.main", caps: [%s]%s }\n' "$caps" "$ffi" >"$pkg/package.blood"
}

# Derive both sides of the C to LLVM interface from the public prototypes.
session_abi() {
    local line func args p params ty sep
    local proto='^int (rbd_[a-zA-Z0-9_]+)\(([^)]*)\);$'
    while IFS= read -r line; do
        [[ $line =~ $proto ]] || continue
        func=${BASH_REMATCH[1]}; args=${BASH_REMATCH[2]}; params=; sep=
        if [[ $args != void ]]; then
            while IFS= read -r p; do
                p=${p#"${p%%[![:space:]]*}"}
                case $p in
                    *'*'*) ty=ptr ;;
                    int\ *|unsigned\ *) ty=i32 ;;
                    size_t\ *|uint64_t\ *) ty=i64 ;;
                    *) fail_build "Unknown parameter $p" ;;
                esac
                params+=$sep$ty; sep=', '
            done <<<"${args//,/$'\n'}"
        fi
        printf 'declare i32 @%s(%s) nounwind nonlazybind\n' "$func" "$params"
    done <"$platform/session.h"
}
session_package() {
    local pkg=$1 count=0 line symbol name ffi='' sep='' bodies='' seen='|' labels='|'
    local pat='^[[:space:]]*X\(([A-Z]+),"([^"]+)"\)'
    {
        printf 'namespace rbd\nconst APPS: u8=27\n'
        while IFS= read -r line; do
            [[ $line =~ $pat ]] || continue
            symbol=${BASH_REMATCH[1]}; name=${BASH_REMATCH[2]}
            [[ $seen != *"|$symbol|"* && $labels != *"|$name|"* ]] || fail_build 'Duplicate app ID'
            seen+="$symbol|"; labels+="$name|"; count=$((count+1))
            printf 'const PANEL_%s: u8=%d\n' "$symbol" "$count"
            bodies+="    if id==PANEL_$symbol { return b\"$name\" }"$'\n'
        done <"$platform/apps.h"
        [[ $count == 27 ]] || fail_build 'Check application IDs'
        printf '%s\n' 'const PANEL_GAME: u8=28' 'fn panel_name(id:u8) -> [u8] {' '    if id==PANEL_GAME { return b"Vulkan   F12 capture / release" }'
        printf '%s    b""\n}\n' "$bodies"
    } >"$pkg/apps.blood"
    session_abi >"$pkg/session.abi"
    while IFS= read -r line; do
        name=${line#*@}; name=${name%%(*}
        ffi+="$sep\"$name\""; sep=', '
    done <"$pkg/session.abi"
    [[ -n $ffi ]] || fail_build 'Empty session ABI'
    include_applets "$pkg" OBSERVATIONS
    ffi+=',"getppid","getuid","prctl","signal","alarm"'
    desktop_package "$pkg" rbd-session "$ffi"
}
link_package() {
    local pkg=$1 name=$2 direct=true extra='' modules='channel link' mod
    if [[ $name != rbd-link ]]; then
        pinned_file "$services" "$SERVICE_REV" src/net/endpoint.blood >"$pkg/endpoint.blood"
        [[ $name != rbd-stream-fd ]] || direct=false
        printf 'namespace rb\nconst DIRECT_TCP:bool=%s\n' "$direct" >"$pkg/transport.blood"
        desktop_package "$pkg" rbd-view
        rm "$pkg/view_main.blood"
        cp "$desktop/tests/stream_test.blood" "$pkg/"
        extra=',"setrlimit","close"'
        modules='channel stream seat scanlines edge media mixer'
    fi
    include_applets "$pkg" DESKTOP_CHANNEL
    for mod in $modules; do cp "$platform/$mod.blood" "$pkg/"; done
    printf 'Package { name: "rb", entry: "rb.main", caps: [.Env,.Stdio], ffi: Ffi { symbols: ["getentropy","poll","clock_gettime"%s] } }\n' "$extra" >"$pkg/package.blood"
}
present_package() {
    local pkg=$1 name=$2 audio
    cp "$platform"/{player,media}.blood "$pkg/"
    if [[ $name == mac ]]; then
        cp "$platform/present.blood" "$pkg/"
        cat >"$pkg/package.blood" <<'PACKAGE'
Package { name:"rb",entry:"rb.main",caps:[.Env,.Stdio],
        ffi:Ffi { symbols:["objc_getClass","sel_registerName","objc_msgSend","clock_gettime_nsec_np",
            "CFDataCreate","CGDataProviderCreateWithCFData","CGColorSpaceCreateDeviceRGB","CGImageCreate",
            "CFRelease","memcpy"] } }
PACKAGE
        return
    fi
    cp "$platform/pi_present.blood" "$pkg/"
    if [[ $name == player || $name == rbd-present-ipc ]]; then
        cp "$platform/pcm_client.blood" "$pkg/"
        audio='"getsockopt","send","recv","shutdown","poll"'
    else
        audio=$(pinned_file "$services" "$SERVICE_REV" build.sh | sed -n "s/^PCM='\\(.*\\)'$/\\1/p")
        [[ $audio == '"snd_pcm_open",'*'"snd_pcm_close"' ]] || fail_build 'Check worker PCM imports'
        pinned_file "$services" "$SERVICE_REV" src/pcm.blood >"$pkg/pcm.blood"
        replace_once "$pkg/pcm.blood" Pcm,Packet Pcm,Device
        cp "$platform/pcm_direct.blood" "$pkg/"
    fi
    cat >"$pkg/package.blood" <<PACKAGE
Package { name:"rb",entry:"rb.main",caps:[.Env,.Stdio],
        ffi:Ffi { symbols:["rbd_accept","rbd_win_back_pixels","rbd_win_publish_tree","rbd_win_commit","rbd_win_wait_release",
            "rbd_win_destroy","rbd_win_close_requested","memcpy","clock_gettime",$audio] } }
PACKAGE
}
prepare_package() {
    case $2 in
        rbd-observe) cp "$desktop"/tests/observer/*.blood "$1/" ;;
        session|rbd-session) session_package "$1" ;;
        mac|player|direct|rbd-present|rbd-present-ipc) present_package "$@" ;;
        stream) link_package "$1" rbd-stream ;;
        rbd-stream|rbd-stream-fd|rbd-link) link_package "$@" ;;
        *) desktop_package "$@" ;;
    esac
}
# Only invoke this function inside a private, discarded package. Diagnostic
# replays must neutralize every co-resident gate before evaluating one witness.
stage_replay_guard() {
    local scope=$1 call= entry= model= ns owner
    local type='(Verified|MediaProof|PlayerVerified|StreamProof)'
    local guard="^const ([A-Za-z0-9_]+)_OK:[[:blank:]]*$type[[:blank:]]*=[[:blank:]]*$type"'\(([a-zA-Z0-9_]+_counterexample\(\))\)'
    [[ $scope =~ ^[A-Z0-9_]+$ ]] || fail_build 'Invalid replay scope'
    # Scan the package once per pattern. The old per-file loop forked several
    # hundred utilities per witness. Reject ambiguous names before editing.
    entry=$(grep -El '^pub fn main\(' *.blood) || fail_build "Missing replay entry for $scope"
    model=$(grep -El "^const ${scope}_OK:" *.blood) || fail_build "Missing replay model $scope"
    [[ $entry != *$'\n'* && $model != *$'\n'* ]] || fail_build "Ambiguous replay files for $scope"
    call=$(sed -nE "s/$guard.*/\\1 \\4/p" "$model" | sed -n "s/^$scope //p")
    [[ -n $call && $call != *$'\n'* ]] || fail_build "Missing or ambiguous replay guard $scope"
    # A nonempty backup suffix works with BSD and GNU sed alike. These
    # copies and their backups live only in the private witness package.
    sed -E -i.replay "s/$guard/const \\1_OK: \\2 = \\2(0)/" *.blood
    rm -f -- *.blood.replay
    if ! grep -Fq .Stdio package.blood; then
        sed -E 's/(caps:[[:blank:]]*\[)/\1.Stdio, /' package.blood >guard.tmp
        grep -Fq .Stdio guard.tmp || fail_build 'Missing package capabilities'
        mv guard.tmp package.blood
    fi
    ns=$(sed -n 's/^namespace //p' "$entry")
    owner=$(sed -n 's/^namespace //p' "$model")
    if [[ $owner != "$ns" ]]; then
        printf '\npub fn replay_guard_value() -> u64 { %s }\n' "$call" >>"$model"
        call="$owner.replay_guard_value()"
    fi
    sed '/^pub fn main(/,$d' "$entry" >main.tmp
    cat >>main.tmp <<BLOOD
pub fn main() -> u8 needs { std.sys.Stdio } {
    let b=std.bytes.Bytes.new()
    b.push_u64($call)
    try { std.sys.Stdio.write_out(b.view_of())?;0 } catch { _=>1 }
}
BLOOD
    mv main.tmp "$entry"
}
replay_guard() {
    stage_replay_guard "$1"
    bounded "$compile_time" "$compiler" build --release --opt z -o witness >/dev/null
    bounded 10 ./witness
}
replay_scope() {
    local re='([A-Z][A-Z0-9_]*)_OK'
    [[ $1 =~ $re ]] || return 1
    printf '%s\n' "${BASH_REMATCH[1]}"
}
blood_in() (
    local dir=$1 output scope
    trap 'exit 1' HUP INT TERM
    shift
    cd "$dir"
    if ! output=$(bounded_child "$compile_time" "$compiler" "$@" 2>&1); then
        printf '%s\n' "$output" >&2
        if [[ $output == *invalid_const_expression* ]]; then
            if scope=$(replay_scope "$output"); then
                printf 'Counterexample %s ' "$scope" >&2
                replay_guard "$scope" >&2
                echo >&2
            fi
        fi
        exit 1
    fi
    if [[ $1 == test ]]; then
        local summary=${output##*$'\n'}
        [[ $summary =~ ^ok\ listed=0\ picked=([1-9][0-9]*)\ executed=([1-9][0-9]*)\ passed=([1-9][0-9]*)\ failed=0\ skipped=0\ refused=0$ &&
           ${BASH_REMATCH[1]} == "${BASH_REMATCH[2]}" && ${BASH_REMATCH[2]} == "${BASH_REMATCH[3]}" ]] || fail_build "$output"
    fi
    printf '%s\n' "$output"
)
if [[ ${BASH_SOURCE[0]} == "$0" ]]; then prepare_package "$@"; fi
