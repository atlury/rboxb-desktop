#!/bin/bash
source "$(dirname "$0")/fixtures.sh"
source "$suite/random.sh"
source "$desktop/platform/hex.sh"
oracle=$1
run() { bounded 15 "$oracle" "$@"; }
run_child() { bounded_child 15 "$oracle" "$@"; }
seed_rng 20261224
lengths=(0 1 2 3 31 32 71 72 73 135 136 137 167 168 169 272 336 512)
for ((idx=0;idx<32;idx++)); do choose 601; lengths+=("$rand"); done
for n in "${lengths[@]}"; do
    random_bytes "$n"
    hex_bytes "$hex" >"$work/input"
    fixture hashes <"$work/input" >"$work/ref"
    for mode in sha3-256 sha3-512 shake128 shake256; do run "$mode" "$hex"; done >"$work/got"
    same "$work/ref" "$work/got"
done
for ((idx=0;idx<5;idx++)); do
    random_bytes 32; d=$hex
    random_bytes 32; z=$hex
    random_bytes 32; m=$hex
    hex_bytes "$d$z$m" | fixture reference >"$work/ref"
    run mlkem "$d" "$z" "$m" >"$work/got"
    [[ $(wc -l <"$work/got") -eq 6 ]]
    same "$work/ref" "$work/got"
done
for n in 0 1 15 31 32 33 128; do
    random_bytes "$n"
    [[ $(run_child rbpq "$hex") == ok ]]
done
ops=('+' '-' '*' '/')
expr_text() {
    local depth=$1 op a b
    if ((depth>0 && depth<3)); then sample_fraction; fi
    if ((depth>=3 || (depth>0 && rand<4053239664633447))); then
        choose 25; expr=$((1+rand)); return
    fi
    choose 4; op=${ops[rand]}
    expr_text "$((depth+1))"; a=$expr
    expr_text "$((depth+1))"; b=$expr
    sample_or_top=1
    if ((depth>0)); then sample_fraction; if ((rand>=3602879701896397)); then sample_or_top=0; fi; fi
    if [[ $sample_or_top == 1 ]]; then expr="($a$op$b)"; else expr="$a$op$b"; fi
}
# Evaluate the generated expression with exact signed fractions. The generator
# has at most eight leaves (1..25), so products fit in a signed 64-bit word.
atom() {
    local start=$pos
    if [[ ${expr:pos:1} == '(' ]]; then
        pos=$((pos+1)); sum
        [[ ${expr:pos:1} == ')' ]]; pos=$((pos+1))
    else
        while [[ ${expr:pos:1} == [0-9] ]]; do pos=$((pos+1)); done
        num=${expr:start:pos-start}; den=1
    fi
}
product() {
    local a b op
    atom
    while [[ ${expr:pos:1} == '*' || ${expr:pos:1} == / ]]; do
        a=$num; b=$den; op=${expr:pos:1}
        pos=$((pos+1)); atom
        if [[ $op == / ]]; then
            if ((num==0)); then zero=1; num=1; fi
            t=$num; num=$den; den=$t
        fi
        num=$((a*num)); den=$((b*den))
    done
}
sum() {
    local a b op
    product
    while [[ ${expr:pos:1} == + || ${expr:pos:1} == - ]]; do
        a=$num; b=$den; op=${expr:pos:1}
        pos=$((pos+1)); product
        if [[ $op == - ]]; then num=$((-num)); fi
        num=$((a*den+b*num)); den=$((b*den))
    done
}
calc_ok=0
for ((idx=0;idx<100;idx++)); do
    expr_text 0; pos=0; zero=0; sum
    ((pos==${#expr}))
    if ((zero)); then want=DIV0
    else
        if ((den<0)); then den=$((-den)); num=$((-num)); fi
        a=${num#-}; b=$den
        while ((b)); do t=$((a%b)); a=$b; b=$t; done
        num=$((num/a)); den=$((den/a))
        if ((num>1000000000000 || num< -1000000000000 || den>1000000000000)); then continue; fi
        want=$num
        if ((den>1)); then want+=/$den; fi
    fi
    got=$(run_child calc "$expr")
    [[ $got == "$want" ]] || fail_build "DeskCalc mismatch for $expr (got $got expected $want)"
    calc_ok=$((calc_ok+1))
done
alphabet=(0 7 8 10 13 24 26 27 32 47 48 57 59 63 72 74 80 88 91 93 109 126 127 155 255)
pat='^([0-9]+),([0-9]+),([0-9]+),-?[0-9]+,-?[0-9]+$'
for ((idx=0;idx<50;idx++)); do
    choose 391; n=$((10+rand)); hex=
    for ((j=0;j<n;j++)); do
        sample_fraction
        if ((rand<6305039478318694)); then choose 25; value=${alphabet[rand]}
        else choose 256; value=$rand; fi
        printf -v b '%02x' "$value"; hex+=$b
    done
    reply=$(run_child vt500 "$hex")
    [[ $reply =~ $pat ]]
    ((BASH_REMATCH[1]<=13 && BASH_REMATCH[2]<16 && BASH_REMATCH[3]<4))
done
reply=$(head -c 65536 /dev/zero | od -An -v -tx1 | tr -d ' \n' | run_child vt500 -)
[[ $reply =~ $pat ]]
((BASH_REMATCH[1]<=13 && BASH_REMATCH[2]<16 && BASH_REMATCH[3]<4))
echo "FUZZ+KAT OK: fips202=${#lengths[@]}x4 fips203_mlkem768=5/5_bit_exact rbpq=7_exhaustive deskcalc=$calc_ok/${calc_ok}_exact vt500=50_streams+64KiB"
