#!/bin/bash
source "$(dirname "${BASH_SOURCE[0]}")/use-host.sh"
vc4_configure() {
    local root=$1 game=$2 driver=$3 actual digest name
    [[ $root == /* && $game =~ ^[A-Za-z0-9_-]{1,48}$ ]] || return 1
    actual=$(cd "$root" && pwd -P) || return 1
    [[ $root == "$actual" ]] || return 1
    digest=$(sha256sum <"$driver" | cut -d' ' -f1) || return 1
    [[ $digest =~ ^[0-9a-f]{64}$ ]] || return 1
    name=$game-$digest
    use_host
    "$RBD_HOST" cache "$root" "$name" || return 1
    unset BOOTSTRAPO_VC4_PIPELINE_CACHE_DISABLE
    export BOOTSTRAPO_VC4_PIPELINE_CACHE_DIR=$root/$name
}
if [[ ${BASH_SOURCE[0]} == "$0" ]]; then
    [[ $EUID != 0 && $# -ge 4 && $4 == /* ]] || { echo 'as game user: vc4_cache.sh ROOT GAME_ID DRIVER /path/to/game [args...]' >&2; exit 1; }
    vc4_configure "$1" "$2" "$3"
    shift 3
    exec "$@"
fi
