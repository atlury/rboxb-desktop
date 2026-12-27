#!/bin/bash
source "$(dirname "$0")/use-host.sh"
runtime=${XDG_RUNTIME_DIR:-}
[[ $runtime == /* ]] || runtime=$HOME/.cache
socket=$runtime/rbd/agent.sock
if [[ ${1:-} == default ]]; then printf '%s\n' "$socket"; exit 0; fi
use_host
case ${1:-} in
    serve)
        [[ $# == 2 || $# == 3 ]]
        socket=${3:-$socket}
        [[ $socket == /* ]] || { echo 'Choose an absolute socket path' >&2; exit 1; }
        dir=$(dirname "$socket")
        (umask 077; mkdir -p "$dir")
        exec "$RBD_HOST" agent-serve "$2" "$socket" "$dir" ;;
    exchange) [[ $# == 3 && $3 == windows ]]; exec "$RBD_HOST" agent-exchange "$2" ;;
    send)
        (($#>=3))
        socket=$2
        shift 2
        exec "$RBD_HOST" agent-send "$socket" "$*" ;;
    *) echo 'usage: olo_daemon.sh serve <olo-screen> [socket] | send <socket> <command...>' >&2; exit 2 ;;
esac
