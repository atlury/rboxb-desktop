#!/bin/bash
source "$(dirname "$0")/desktop_io.sh"
use_host
if [[ ${1:-} != --timed ]]; then
    timed 45 bash "$0" --timed "$@"
    exit
fi
shift
viewer=$(absolute "$1")
if (($#==2)); then link=$(absolute "$2"); fi
scratch
cd "$work"
"$RBD_HOST" replay-check
"$RBD_HOST" workspace 11 >a
"$RBD_HOST" workspace 44 >b
for frame in a b; do
    timed 5 "$viewer" <"$frame" >"$frame.rgba"
    [[ $(length "$frame.rgba") == 4096000 ]]
done
if cmp -s a.rgba b.rgba; then exit 1; fi
{ printf RBF1; block a; block b; } | timed 5 "$viewer" >both
cat a.rgba b.rgba | cmp - both
printf RBF1 >invalid
bad_view 4 invalid
block a >full
{ printf RBF1; head -c "$(($(length full)-1))" full; } >invalid
bad_view 4 invalid
printf 'RBF1\001\000' >invalid
bad_view 4 invalid
tail -c +9 a >slot
{ printf RBF1; block slot; } >invalid
bad_view 4 invalid
{ printf RBF1; le32 1048577; } >invalid
bad_view 4 invalid
"$RBD_HOST" wave 19200 >Clip.wav
zeroes 172800 >Clip.rgb
chmod 600 Clip.wav Clip.rgb
"$RBD_HOST" clip "$work" >media
zeroes 192000 | cmp - media
zeroes 172799 >Clip.rgb
expect_failure "$RBD_HOST" clip "$work"
rm Clip.rgb
ln -s Clip.wav Clip.rgb
expect_failure "$RBD_HOST" clip "$work"
"$RBD_HOST" protocol-check
echo 'Remote replay, delta, read-only, media and protocol checks passed'
if [[ -n ${link:-} ]]; then
    "$RBD_HOST" link-check "$link"
    echo 'SSH subsystem verified bidirectionally, rejected both pin mismatches and self-pin'
fi
