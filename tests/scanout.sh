#!/bin/bash
set -euo pipefail
set -f
source "$(dirname "$0")/display_log.sh"
[[ $# == 1 ]]
case $1 in
    --observe) exec "${RBD_OBSERVER:-$(dirname "$0")/../bin/rbd-observe}" ;;
    --gray)
        set +f
        source "$(dirname "$0")/fixtures.sh"
        fixture sweep
        echo '360 frames match the expected stripe on every scanline'
        exit ;;
    --check) ;;
    *) echo 'use --observe, --check or --gray' >&2; exit 2 ;;
esac
count=0 starts=0 ends=0 writeback=0
while IFS= read -r line; do
    case $line in
        'sweep start') starts=$((starts+1)) ;;
        'sweep end') ends=$((ends+1)) ;;
        failed) exit 1 ;;
        'TXP complete: 66355200 RGB pixels, 48 HDMI flips') writeback=1 ;;
        flip=*' hw='*)
            trace_fields $line
            ((sample-time > -5000 && sample-time < 10000))
            ((flip==49+count && overlay==0 && primary!=0))
            if ((count)); then
                ((time-last>15000 && time-last<18000))
                ((((hw-prev_hw)&4294967295)==1 && ((sequence-prev_seq)&4294967295)==1))
                ((latch==prev_req && latch!=prev_latch && primary!=prev_fb))
            else first=$time
            fi
            prev_hw=$hw; prev_seq=$sequence; prev_req=$requested
            prev_latch=$latch; prev_fb=$primary; last=$time
            count=$((count+1)) ;;
    esac
done
((count==360 && starts==1 && ends==1 && writeback==1))
span=$((last-first))
((599*span<3590000000 && 601*span>3590000000))
echo "360 hardware samples, 359 consecutive transitions at $(fixed "$(((359000000000+span/2)/span))" 1000 3) Hz"
