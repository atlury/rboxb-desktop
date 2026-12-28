#!/bin/bash
set -euo pipefail
source "$(dirname "$0")/arm64.sh"
umask 077
select_compiler
[[ $# == 2 ]] || fail_build 'usage: services.sh OUT --linux|--pi|--network'
mkdir -p "$1"
out=$(cd "$1" && pwd -P)
work=$(mktemp -d "${TMPDIR:-/tmp}/rbd-services.XXXXXXXX")
trap 'trap "" HUP INT TERM; rm -rf -- "$work"' EXIT
trap "exit 1" HUP INT TERM
pinned_sources "$services" "$SERVICE_REV" "$work" build.sh toolchain.sh src
grep -Fxq "APPLET_REV=$APPLET_REV" "$work/build.sh" || fail_build 'Mismatched applet revision'
case $2 in
    --linux)
        for name in rbd-services rbd-seat rbd-time; do
            RBOXB_ROOT=$cli bash "$work/build.sh" "$out" --worker "$name"
        done
        exit ;;
    --pi) workers=(rbd-services rbd-seat rbd-audio rbd-time) ;;
    --network) workers=(rbd-iwarp rbd-rist rbd-quic rbd-homa rbd-time) ;;
    *) fail_build 'Expected --linux, --pi or --network' ;;
esac
for name in "${workers[@]}"; do
    mkdir "$work/$name"
    bash "$work/build.sh" --package "$work/$name" "$name" arm64 "$cli"
    arm_link "$work/$name" "$out/$name" "$name" '' --help
done
