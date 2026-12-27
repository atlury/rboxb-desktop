#!/bin/bash
# Set RBD_HOST to use an installed or cross-compiled host adapter.
set -euo pipefail
export LC_ALL=C
adapter_dir=$(cd "$(dirname "${BASH_SOURCE[0]}")" && pwd -P)
use_host() {
    if [[ -z ${RBD_HOST:-} ]]; then
        RBD_HOST=$adapter_dir/../bin/rbd-host
        if [[ ! -x $RBD_HOST ]]; then bash "$adapter_dir/host.sh" "$RBD_HOST" >&2; fi
    fi
    [[ -x $RBD_HOST ]] || { echo "Missing adapter $RBD_HOST" >&2; exit 1; }
    RBD_HOST=$(cd "$(dirname "$RBD_HOST")" && pwd -P)/${RBD_HOST##*/}
    export RBD_HOST
}
