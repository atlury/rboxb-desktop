#!/bin/bash
set -euo pipefail
source "$(dirname "$0")/arm64.sh"
umask 077
select_compiler
out=${1:?Expected output directory}
shift
mkdir -p "$out"
out=$(cd "$out" && pwd -P)
case $#:$* in
    1:--pi) arm_program rbd-present "$out/rbd-present"; exit ;;
    2:--pi\ --audio-service) arm_program rbd-present-ipc "$out/rbd-present-ipc"; exit ;;
    0:) [[ $(uname -sm) == 'Darwin arm64' ]] || fail_build 'Expected Apple silicon' ;;
    *) fail_build 'usage: present.sh OUT [--pi [--audio-service]]' ;;
esac
pkg=$(mktemp -d "$out/.stage.XXXXXXXX")
trap 'trap "" HUP INT TERM; rm -rf -- "$pkg"' EXIT
trap "exit 1" HUP INT TERM
present_package "$pkg" mac
blood_in "$pkg" check
blood_in "$pkg" build --release --emit ir -o ir
bounded 120 clang -arch arm64 -Oz -Wno-override-module -Wl,-dead_strip "$pkg"/ir/*.ll \
    -framework AppKit -framework AVFAudio -o "$pkg/rbd-present"
bounded 10 codesign --verify "$pkg/rbd-present"
[[ ! -d $out/rbd-present ]]
mv -f "$pkg/rbd-present" "$out/rbd-present"
