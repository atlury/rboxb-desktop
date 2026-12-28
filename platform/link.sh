#!/bin/bash
set -euo pipefail
source "$(dirname "$0")/arm64.sh"
umask 077
select_compiler
out=${1:?Expected output directory}
shift
name=rbd-link; pi=0; fd=0
for flag; do
    case $flag in
        --pi) pi=1 ;;
        --stream) name=rbd-stream ;;
        --fd-only) fd=1 ;;
        *) fail_build 'usage: link.sh OUT [--stream [--fd-only]] [--pi]' ;;
    esac
done
if ((fd)); then [[ $name == rbd-stream ]] || fail_build 'Use --fd-only with --stream'; name=rbd-stream-fd; fi
mkdir -p "$out"
out=$(cd "$out" && pwd -P)
if ((pi)); then arm_program "$name" "$out/$name"; exit; fi
pkg=$(mktemp -d "$out/.stage.XXXXXXXX")
trap 'trap "" HUP INT TERM; rm -rf -- "$pkg"' EXIT
trap "exit 1" HUP INT TERM
link_package "$pkg" "$name"
blood_in "$pkg" check
if [[ $name == rbd-stream* ]]; then blood_in "$pkg" test; fi
blood_in "$pkg" build --release --opt z -o "$pkg/$name"
[[ ! -d $out/$name ]]
mv -f "$pkg/$name" "$out/$name"
