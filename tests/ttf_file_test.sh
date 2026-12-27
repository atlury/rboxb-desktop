#!/bin/bash
set -euo pipefail
for font in '/System/Library/Fonts/Supplemental/Arial.ttf' '/System/Library/Fonts/Supplemental/Courier New.ttf' \
    /usr/share/fonts/truetype/{dejavu/DejaVuSans.ttf,liberation/LiberationSans-Regular.ttf}; do
    if [[ -f $font ]]; then break; fi
done
[[ -f $font ]] || { echo 'No system TTF found' >&2; exit 1; }
number() {
    local hex
    hex=$(od -An -tx1 -j "$1" -N "$2" "$font" | tr -d ' \n')
    ((${#hex} == $2 * 2))
    printf '%d\n' "0x$hex"
}
version=$(number 0 4)
n=$(number 4 2)
bytes=$(wc -c <"$font")
(( (version==65536 || version==0x4f54544f) && n>=4 && n*16+12<=bytes ))
found=0
for ((i=0; i<n; i++)); do
    pos=$((12+i*16))
    case $(number "$pos" 4) in
        $((0x68656164))) head=$(number "$((pos+8))" 4); found=$((found|1)) ;;
        $((0x6c6f6361))) found=$((found|2)) ;;
        $((0x636d6170))) found=$((found|4)) ;;
        $((0x676c7966))) found=$((found|8)) ;;
    esac
done
((found==15))
upm=$(number "$((head+18))" 2)
loc=$(number "$((head+50))" 2)
((64<=upm && upm<=16384 && loc<=1))
printf 'REAL TTF VERIFIED: %s (%dB, %d tables, upm=%d, loca_fmt=%d)\n' "${font##*/}" "$bytes" "$n" "$upm" "$loc"
