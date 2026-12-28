#!/bin/bash
set -euo pipefail
code=$(mktemp)
trap 'trap "" HUP INT TERM; rm -f -- "$code"' EXIT
trap 'exit 1' HUP INT TERM
count=2
pat='^const (MFD_[A-Z0-9_]+|EPOLL_CTL_[A-Z0-9_]+|EV_(KEY|REL|ABS)|SYS_[A-Z0-9_]+|SECCOMP_RET_[A-Z0-9_]+): [iu][0-9]+ = (0x[0-9a-fA-F]+|[0-9]+)'
{
    echo '#define _GNU_SOURCE'
    printf '#include <%s>\n' sys/{epoll,eventfd,mman,syscall}.h linux/{memfd,seccomp,input-event-codes}.h fcntl.h
    while IFS= read -r line; do
        [[ $line =~ $pat ]] || continue
        name=${BASH_REMATCH[1]}; val=${BASH_REMATCH[3]}; macro=$name
        if [[ $name == SYS_* ]]; then macro=SYS_$(tr A-Z a-z <<<"${name#SYS_}"); fi
        printf '_Static_assert((unsigned long long)(%s) == (unsigned long long)(%s), "%s");\n' "$macro" "$val" "$name"
        count=$((count+1))
    done <"$(dirname "$0")/../src/linux_abi.blood"
    echo "_Static_assert((unsigned int)('X' | ('R'<<8) | ('2'<<16) | ('4'<<24)) == 0x34325258U, \"DRM_FORMAT_XRGB8888\");"
    echo "_Static_assert((unsigned int)('X' | ('B'<<8) | ('2'<<16) | ('4'<<24)) == 0x34324258U, \"DRM_FORMAT_XBGR8888\");"
    echo '#include <stdint.h>'
    echo '#include <stddef.h>'
    sed -n '/^struct drm_mode_modeinfo {/,/^struct drm_mode_cursor {/p' "$(dirname "$0")/../platform/kms_init.c"
    for pair in modeinfo:68 card_res:64 crtc:104 get_connector:80 fb_cmd:28 fb_cmd2:104 atomic:56 \
                fb_dirty_cmd:24 create_dumb:32 map_dumb:16 destroy_dumb:4 cursor:28; do
        printf '_Static_assert(sizeof(struct drm_mode_%s)==%d, "%s");\n' "${pair%:*}" "${pair#*:}" "$pair"
    done
    echo '_Static_assert(offsetof(struct drm_mode_crtc,mode)==36 && offsetof(struct drm_mode_fb_cmd2,modifier)==72, "DRM mode offsets");'
} >"$code"
[[ $count -gt 1 ]]
cc -std=c11 -Wall -Werror -fsyntax-only -x c "$code"
echo "Linux x86_64 headers match $count constants and 12 KMS layouts"
