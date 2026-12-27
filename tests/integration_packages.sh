#!/bin/bash
set -euo pipefail
source "$(dirname "$0")/../platform/packages.sh"
[[ $# == 1 && -d $1 ]] || fail_build 'Usage: integration_packages.sh DIRECTORY'
for name in mac session stream direct player; do
    mkdir "$1/gate-$name"
    prepare_package "$1/gate-$name" "$name"
done
