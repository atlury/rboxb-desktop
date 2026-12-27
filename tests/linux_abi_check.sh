#!/bin/bash
set -euo pipefail
code=$(mktemp)
trap 'rm -f "$code"' EXIT
count=1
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
} >"$code"
[[ $count -gt 1 ]]
cc -std=c11 -Wall -Werror -fsyntax-only -x c "$code"
echo "Linux x86_64 headers match $count constants from src/linux_abi.blood"
