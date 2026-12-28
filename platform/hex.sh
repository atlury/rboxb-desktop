#!/bin/bash
# Keep raw bytes on stdout. Validate before emitting even the first byte.
hex_bytes() {
    local value=$1 octal
    [[ $value != *[!0123456789abcdefABCDEF]* && ${#value}%2 -eq 0 ]] || return 1
    while [[ -n $value ]]; do
        printf -v octal '\\0%03o' "$((16#${value:0:2}))" || return 1
        printf '%b' "$octal" || return 1
        value=${value:2}
    done
}
digest_bytes() {
    local line hex
    line=$(sha256sum <"$1") || return 1
    hex=${line%% *}
    [[ ${#hex} -eq 64 ]] && hex_bytes "$hex"
}
