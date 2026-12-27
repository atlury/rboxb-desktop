#!/bin/bash
# Build isolated Blood packages from the desktop tree and its pinned dependencies.
set -euo pipefail
desktop=$(cd "$(dirname "${BASH_SOURCE[0]}")/.." && pwd -P)
platform=$desktop/platform
source "$desktop/toolchain.sh"
source "$platform/revisions.sh"
cli=$desktop/../rboxb
services=$desktop/../rboxb-services
targets=(rbd-core rbd-view rbd-render olo-screen rbd-desk rbd-auth rbd-share rbd-pqc rbd-pqc-wire rbd-mldsa)
CORE_MODULES='check theme region layout scene font raster drawing vector wire display deskcalc vt500 query desk auth share linux_abi pma kit tile atlas hvif extras live audio compositor apps2 bfs_wal codec_ext live24 deep kit_ext query_ext gfx_ext font_gpos deflate_dyn daemon_core aa_font ui_theme_icons ui_desktop beos_rt sandbox_rt olo_live enterprise_rt perf_rt'
PAINT='check theme region font raster drawing audio aa_font ui_theme_icons'
LAYOUT="$PAINT layout scene"
SCREEN="$LAYOUT wire display pma extras"
NATIVE="$SCREEN deskcalc kit compositor apps2 kit_ext ui_desktop"
compile_time=180
if [[ $(uname) == Linux ]]; then compile_time=480; fi

pinned_file() {
    local repo=$1 rev=$2 path=$3
    [[ $rev =~ ^[0-9a-f]{40}$ && $path != /* && $path != *..* ]] || fail_build 'Invalid source reference'
    bounded 30 git --no-replace-objects -C "$repo" show "$rev:$path"
}
include_applets() (
    local pkg=$1 group=$2 module file
    pinned_file "$cli" "$APPLET_REV" linux/components.sh >"$pkg/groups.sh"
    source "$pkg/groups.sh"
    rm "$pkg/groups.sh"
    set -C
    for module in ${!group}; do
        file=$module.blood
        [[ $file == */* ]] || file=linux/$file
        pinned_file "$cli" "$APPLET_REV" "$file" >"$pkg/${file##*/}"
    done
)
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
# Only invoke this function inside a private, discarded copy.
replay_guard() {
    local scope=$1 call= model= entry= file match
    local guard='^const ([A-Za-z0-9_]+)_OK:[[:blank:]]*Verified[[:blank:]]*=[[:blank:]]*Verified\(([a-zA-Z0-9_]+_counterexample\(\))\)'
    case $scope in
        MEDIA) model=media ;;
        MIX) model=mixer ;;
        STREAM) model=scanlines ;;
        PLAYER) model=player; entry=player.blood ;;
        LETTERBOX) model=pi_present; entry=player.blood ;;
    esac
    if [[ -n $model ]]; then
        call=$(printf '%s' "$scope" | tr A-Z a-z)_counterexample'()'
        entry=${entry:-stream.blood}
        replace_once "$model.blood" "($call)" '(0)'
    else
        for file in *.blood; do
            if grep -Fq 'pub fn main()' "$file"; then entry=$file; fi
            if grep -Eq "$guard" "$file"; then
                match=$(sed -nE "s/$guard.*/\\1 \\2/p" "$file" | sed -n "s/^$scope //p")
                if [[ -n $match ]]; then call=$match; fi
                sed -E "s/$guard/const \\1_OK: Verified = Verified(0)/" "$file" >guard.tmp
                mv guard.tmp "$file"
            fi
        done
    fi
    [[ -n $entry && -n $call ]] || fail_build "Missing replay entry for $scope"
    if ! grep -Fq .Stdio package.blood; then
        replace_once package.blood 'caps: [' 'caps: [.Stdio, '
    fi
    sed '/pub fn main()/,$d' "$entry" >main.tmp
    cat >>main.tmp <<BLOOD
pub fn main() -> u8 needs { std.sys.Stdio } {
    let b=std.bytes.Bytes.new()
    b.push_u64($call)
    try { std.sys.Stdio.write_out(b.view_of())?;0 } catch { _=>1 }
}
BLOOD
    mv main.tmp "$entry"
    bounded "$compile_time" "$compiler" build --release --opt z -o witness >/dev/null
    bounded 10 ./witness
}
blood_in() (
    local dir=$1 output scope
    shift
    cd "$dir"
    if ! output=$(bounded "$compile_time" "$compiler" "$@" 2>&1); then
        printf '%s\n' "$output" >&2
        if [[ $output == *invalid_const_expression* ]]; then
            local re='([A-Z0-9]+)_OK'
            if [[ $output =~ $re ]]; then
                scope=${BASH_REMATCH[1]}
                printf 'Counterexample %s ' "$scope" >&2
                replay_guard "$scope" >&2
                echo >&2
            fi
        fi
        exit 1
    fi
    if [[ $1 == test && $output != *'failed=0 skipped=0 refused=0'* ]]; then fail_build "$output"; fi
    printf '%s\n' "$output"
)
if [[ ${BASH_SOURCE[0]} == "$0" ]]; then prepare_package "$@"; fi
