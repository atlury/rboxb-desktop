#!/bin/bash
# Reference MT19937. Initial seeds in the fixture suites fit a single word.
# Read successive high bits, discarding out-of-range values without modulo bias.
seed_rng() {
    local i j n a x
    state=(19650218)
    for ((i=1;i<624;i++)); do
        n=${state[i-1]}
        state[i]=$(((1812433253*(n^(n>>30))+i)&4294967295))
    done
    i=1
    for ((j=0;j<1247;j++)); do
        n=${state[i-1]}
        if ((j<624)); then a=1664525; x=$1; else a=1566083941; x=-$i; fi
        state[i]=$((((state[i]^((n^(n>>30))*a))+x)&4294967295))
        i=$((i+1))
        if ((i==624)); then state[0]=${state[623]}; i=1; fi
    done
    state[0]=2147483648
    at=0
}
random_word() {
    local n bits
    bits=$(((state[at]&2147483648)|(state[(at+1)%624]&2147483647)))
    n=$((state[(at+397)%624]^(bits>>1)^((bits&1)*2567483615)))
    state[at]=$n
    at=$(((at+1)%624))
    n=$((n^(n>>11)))
    n=$((n^((n<<7)&2636928640)))
    n=$((n^((n<<15)&4022730752)))
    rand=$((n^(n>>18)))
}
choose() {
    local n=$1 k=32
    ((n>0 && n<=4294967295))
    while ((n)); do n=$((n>>1)); k=$((k-1)); done
    while :; do
        random_word
        rand=$((rand>>k))
        if ((rand<$1)); then return 0; fi
    done
}
# Match the two-word 53-bit unit-interval generator without rounding
# intermediate arithmetic. Compare using integer thresholds.
sample_fraction() {
    local hi
    random_word; hi=$((rand>>5))
    random_word; rand=$(((hi<<26)+(rand>>6)))
}
random_bytes() {
    local n=$1 p=0 h take i
    hex=
    while ((p<n)); do
        take=$((n-p))
        if ((take>4)); then take=4; fi
        random_word
        rand=$((rand>>(32-take*8)))
        for ((i=0;i<take;i++)); do
            printf -v h '%02x' "$((rand&255))"
            hex+=$h
            rand=$((rand>>8))
        done
        p=$((p+take))
    done
}
random_letters() {
    local i b block=
    for ((i=0;i<$1;i++)); do
        choose "$2"; printf -v b '\\%03o' "$rand"; block+=$b
    done
    printf '%b' "$block"
}
