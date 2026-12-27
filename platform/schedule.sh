#!/bin/bash
# Trusted callers supply the open private directory on descriptor 8.
source "$(dirname "$0")/use-host.sh"
umask 077
if [[ $# != 12 ]]; then
    echo 'Usage: schedule.sh BIN JOB NOW CREATE_DUE_OR_- REVOKED SUBJECT DEVICE SCREEN GRANT_ID REVISION EXPIRES APPS 8<JOB_DIRECTORY' >&2
    exit 2
fi
use_host
exec "$RBD_HOST" schedule "$@"
