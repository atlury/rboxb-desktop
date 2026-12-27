#!/bin/bash
set -euo pipefail
set -f
source "$(dirname "$0")/display_log.sh"
count=0 game=0 prev_fb=0 reported=-1
while IFS= read -r line || [[ -n $line ]]; do
    if [[ $line == 'direct frames='* ]]; then
        reported=${line#*=}
        [[ $reported == "$game" ]] || exit 1
    fi
    [[ $line == flip=* ]] || continue
    trace_fields $line
    ((flip==count+1 && primary>0))
    if ((count)); then
        gap=$(((sequence-prev_seq)&4294967295))
        ((gap>0 && gap<2147483648 && time>last))
    fi
    if ((overlay && overlay!=prev_fb)); then
        times[game]=$time; seq[game]=$sequence
        game=$((game+1))
    fi
    ((direct==game))
    count=$((count+1)); last=$time; prev_fb=$overlay; prev_seq=$sequence
done
((prev_fb==0 && game>=123 && game==reported))
echo "$count flips, $game game frames"
for skip in 0 120; do
    single=0; dt=()
    for ((i=skip+1;i<game;i++)); do
        dt+=("$((times[i]-times[i-1]))")
        if ((((seq[i]-seq[i-1])&4294967295)==1)); then single=$((single+1)); fi
    done
    n=${#dt[@]}
    IFS=$'\n' read -r -d '' -a sorted < <(printf '%s\n' "${dt[@]}" | sort -n; printf '\0')
    median=$(((sorted[(n-1)/2]+sorted[n/2]+1)/2))
    span=$((times[game-1]-times[skip]))
    rate=$(((n*100000000+span/2)/span))
    echo "skip $skip, $(fixed "$rate" 100 2) Hz, $single/$n single-refresh intervals, median $(fixed "$median" 1000 3) ms, p95 $(fixed "${sorted[n*95/100]}" 1000 3) ms"
done
