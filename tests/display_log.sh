#!/bin/bash
# Trace fields are printed as unsigned decimal and seconds.microseconds.
trace_fields() {
    local field key value frac
    unset sequence time flip primary overlay direct hw requested latch sample
    for field do
        key=${field%%=*}; value=${field#*=}
        case $key in
            time|sample)
                [[ $value =~ ^[0-9]{1,11}\.[0-9]{1,6}$ ]]
                frac=${value#*.}000000
                value=$((10#${value%.*}*1000000+10#${frac:0:6})) ;;
            sequence|flip|primary|overlay|direct|hw|requested|latch)
                [[ $value =~ ^[0-9]{1,18}$ ]]
                value=$((10#$value)) ;;
            *) [[ $field == *=* ]]; continue ;;
        esac
        printf -v "$key" '%s' "$value"
    done
}
fixed() { local n=$1; printf '%d.%0*d' "$((n/$2))" "$3" "$((n%$2))"; }
