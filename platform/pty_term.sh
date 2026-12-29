#!/bin/bash
source "$(dirname "$0")/use-host.sh"
if [[ ${1:-} == --check ]]; then use_host; exec "$RBD_HOST" pty-check; fi
oracle=${1:-}
name=${2:-cal}
case $name in date|uname|echo|cal|base64|printf|seq|wc) ;; *) echo "refusing unlisted command: $name" >&2; exit 1 ;; esac
target=$adapter_dir/../../rboxb/bin/$name
[[ -f $target ]] || { echo "rboxb binary not found: $target" >&2; exit 1; }
use_host
if (($#>=2)); then shift 2; else set --; fi
if [[ -z $oracle ]]; then exec "$RBD_HOST" pty "$target" "$@"; fi
raw=$("$RBD_HOST" pty "$target" "$@" | od -An -v -tx1 | tr -d ' \n')
if type -P timeout >/dev/null; then timer=timeout; else timer=gtimeout; fi
vt=$(printf '%s' "$raw" | "$timer" 10 "$oracle" vt500 -)
[[ $vt =~ ^[0-9]+,[0-9]+,[0-9]+,-?[0-9]+,-?[0-9]+$ ]]
IFS=, read -r st cx cy fg bg <<<"$vt"
((10#$st<=13 && 10#$cx<16 && 10#$cy<4))
printf 'PTY+VT500 OK: cmd=rboxb/%s rc=0 bytes=%d vt=(%s,%s,%s,fg=%s,bg=%s)\n' "$name" "$((${#raw}/2))" "$st" "$cx" "$cy" "$fg" "$bg"
