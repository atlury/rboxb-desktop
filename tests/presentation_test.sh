#!/bin/bash
source "$(dirname "$0")/desktop_io.sh"
[[ $UID != 0 ]]
use_host
if [[ ${1:-} != --timed ]]; then timed 30 bash "$0" --timed "$@"; exit; fi
shift
root=$(cd "$1" && pwd -P)
shift
scratch
"$RBD_HOST" pressure "$root"
present() (
    export HOME=$work/$1 RBD_TEST_PIXELS=1
    mkdir -m 700 "$HOME" "$HOME/notes"
    if [[ $1 == worker ]]; then
        export ALSA_CONFIG_PATH=$HOME/pcm.conf
        printf 'pcm.null { type null }\n' >"$ALSA_CONFIG_PATH"
    fi
    "$RBD_HOST" presentation "$root" "$HOME" "$1"
)
present silent
if [[ " $* " == *' --av '* ]]; then present av; fi
if [[ " $* " == *' --audio-service '* ]]; then present worker; fi
