#!/bin/bash
# Offline CLI fixtures and independent checks of the published equations.
source "$(dirname "$0")/fixtures.sh"
source "$suite/random.sh"
desk=${1:-$desktop/bin/rbd-desk}
fixture hashes short </dev/null >"$work/digests"
[[ $(head -1 "$work/digests") == a7ffc6f8bf1ed76651c14756a061d662f580ff4de43b49fa82d80a4b80f8434a ]]
printf abc | fixture hashes short >"$work/digests"
[[ $(sed -n 3p "$work/digests") == 5881092dd818bf5cf8a3ddb793fbcba74097d5c526a6d35f97b83351940f2cc8 ]]
[[ $(sed -n 4p "$work/digests") == 483366601360a8771c6863080cc4114d8db44530f8f1e1ee4f94ea37e78b5739 ]]
fixture equations </dev/null
q=8380417
(((1<<23)%q==8191 && q==(1<<23)-(1<<13)+1))
reduce() {
    local x=$1 r=$1 j
    for j in 1 2 3; do r=$(((r&8388607)+(r>>23)*8191)); done
    if ((r>=q)); then r=$((r-q)); fi
    ((r==x%q))
}
seed_rng 20261224
for x in 0 1 8380416 8380417 $((8380416**2)); do reduce "$x"; done
for ((case_id=0;case_id<500;case_id++)); do
    while :; do
        random_word; low=$rand
        random_word; x=$((low+((rand>>18)<<32)))
        if ((x<q*q)); then break; fi
    done
    reduce "$x"
done
seed_rng 1337
sizes=(1 3 17 64 199 513 1200)
for ((id=0;id<31;id++)); do
    case $id in
        0) : ;;
        1) printf a ;;
        2) printf ab ;;
        3) head -c 128 /dev/zero ;;
        4) for ((n=0;n<256;n++)); do octet "$n"; done ;;
        5) head -c 1024 /dev/zero | tr '\000' Z ;;
        *) choose 7; n=${sizes[rand]}; choose 255; random_letters "$n" "$((rand+2))" ;;
    esac >"$work/input"
    bounded 15 "$desk" --zlib-dyn <"$work/input" >"$work/packed"
    fixture inflate "$(size "$work/input")" <"$work/packed" >"$work/raw"
    same "$work/input" "$work/raw"
done
for ((id=0;id<29;id++)); do
    case $id in
        0) : ;;
        1) head -c 15 /dev/zero ;;
        2) head -c 16 /dev/zero; words 1 0 ;;
        3) head -c 16 /dev/zero; words 2 3 1 3 0 20 10 0 ;;
        *) choose 145; random_letters "$((rand+16))" 256 ;;
    esac >"$work/gpos"
    rc=0
    bounded 10 "$desk" --gpos-stdin <"$work/gpos" >"$work/kern" 2>"$work/err" || rc=$?
    # Short pair headers are rejected by desk_main before any reads of the table.
    if ((id<2)); then [[ $rc == 1 && ! -s $work/kern ]]; else [[ $rc == 0 ]]; fi
done
bounded 10 "$desk" --wav-stereo >"$work/wav"
[[ $(size "$work/wav") == 1964 ]]
span "$work/wav" 0 4 | cmp - <(printf RIFF)
span "$work/wav" 8 4 | cmp - <(printf WAVE)
span "$work/wav" 22 6 | cmp - <(printf '\002\0\200\273\0\0')
echo 'PARSER FUZZ + FIPS EQUATION CHECK OK: zlib_fuzz=31/31 gpos_fuzz=29/29 compress_d=exact dsa_mod_q=505/505 wav=ok'
