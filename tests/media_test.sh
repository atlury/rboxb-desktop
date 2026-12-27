#!/bin/bash
source "$(dirname "$0")/desktop_io.sh"
use_host
stream=$(absolute "$1")
presenter=
if (($#>1)); then presenter=${stream%/*}/rbd-present; fi
scratch
cd "$work"
for name in host view; do
    timed 5 "$stream" identity 3>"$name.seed" >"$name.pub"
done
mkfifo a b
"$RBD_HOST" media-test "$stream" "$presenter"
