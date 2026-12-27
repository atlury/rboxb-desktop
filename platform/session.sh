#!/bin/bash
set -euo pipefail
source "$(dirname "$0")/arm64.sh"
umask 077
select_compiler
[[ $# == 1 ]] || fail_build 'usage: session.sh OUT'
arm_program rbd-session "$1"
