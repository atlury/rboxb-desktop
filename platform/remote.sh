#!/bin/bash
source "$(dirname "$0")/use-host.sh"
usage() {
    echo 'Usage: remote.sh keys|server|client --bin DIR --identity DIR [--peer FILE] [--home DIR] [--address IP] [--port N] [--control] [--media clip|live]' >&2
    exit 2
}
mode= bin= identity= peer= home= address=127.0.0.1 port=9027 control=0 media=0
while (($#)); do
    case $1 in
        keys|server|client) [[ -z $mode ]] || usage; mode=$1; shift; continue ;;
        --control) control=1; shift; continue ;;
        --*=*) value=${1#*=}; option=${1%%=*}; shift ;;
        --*) (($#>1)) || usage; option=$1; value=$2; shift 2 ;;
        *) usage ;;
    esac
    case $option in
        --bin) bin=$value ;;
        --identity) identity=$value ;;
        --peer) peer=$value ;;
        --home) home=$value ;;
        --address) address=$value ;;
        --port) port=$value ;;
        --media) case $value in clip) media=1 ;; live) media=2 ;; *) usage ;; esac ;;
        *) usage ;;
    esac
done
[[ -n $bin && -n $identity && -n $mode ]] || usage
[[ $EUID != 0 ]] || { echo 'Use an unprivileged account' >&2; exit 2; }
bin=$(cd "$bin" && pwd -P)
if [[ $mode != keys ]]; then
    [[ -n $peer && $port =~ ^[0-9]+$ && ${#port} -le 5 ]] && ((10#$port<=65535)) || usage
    if [[ $mode == server ]]; then
        [[ -n $home ]] || usage
        [[ $home == /* ]] || home=$PWD/$home
    else
        ((control==0 && media==0)) || usage
    fi
else
    port=0
fi
use_host
ulimit -c 0
umask 077
exec "$RBD_HOST" remote "$mode" "$adapter_dir" "$bin" "$identity" "$peer" "$home" "$address" "$port" "$control" "$media"
