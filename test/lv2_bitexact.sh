#!/bin/sh
# lv2_bitexact.sh -- the bazz_voice LV2 bundle vs `amyx-dsp offline -n 32`: bit-identical output for
# several host periods, at 48 and 44.1 kHz (after amyx/host/lv2/test_bitexact.sh, which needs the MI
# plugins). Notes (slides, accents), bends, default MIDI CCs (the wrapper forwards them to midi()) and
# parameter changes on 1024-frame boundaries.
#   test/lv2_bitexact.sh AMYX_DSP LV2_OFFLINE LV2_DIR WORKDIR   (an AMYX_LV2_BITEXACT_CASES script: ctest
#                                                               lv2_bitexact runs it)
#   test/lv2_bitexact.sh BUILD_DIR                              (by hand, on the top-level build)
# SPDX-License-Identifier: MIT
set -eu
if [ $# -ge 4 ]; then
    D=$1 H=$2 L=$3 W=$4/bazz_voice
else
    B=$(cd "$1" && pwd)
    D=$B/amyx/dsp-host/amyx-dsp H=$B/amyx/dsp-host/lv2_offline L=$B/lv2 W=$B/lv2_bitexact_bazz
fi
U=https://github.com/hjanetzek/amyx-bazzline/dsp/bazz_voice
export LV2_PATH="$L${LV2_PATH:+:$LV2_PATH}"
mkdir -p "$W"
cd "$W"
fail=0
check() {
    label=$1
    shift
    if out=$("$H" "$@" 2>&1); then printf '  ok    %s\n' "$label"
    else printf '  FAIL  %s: %s\n' "$label" "$(echo "$out" | tail -1)"; fail=1; fi
}
for sr in 48000 44100; do
    awk -v sr=$sr 'function t(k) { return k * 1024 / sr - 1e-8 }
        BEGIN { printf "%.10f set 0.fmodel 1\n%.10f set 0.resonance 80\n", t(0), t(0);
                printf "0.0503 note 36 127 0.3\n0.2011 note 48 90 0.3\n0.3011 midi e0 00 50\n";
                printf "%.10f set 0.cutoff 900\n%.10f set 0.sw_mix 80\n%.10f set 0.detune 40\n", t(24), t(30), t(31);
                printf "0.5517 note 39 120 0.3\n%.10f set 0.osc_mode 1\n%.10f set 0.fm_lvl 50\n", t(38), t(39);
                printf "0.9509 note 43 100 0.5\n1.2002 midi e0 00 40\n%.10f set 0.curve 2\n", t(61);
                printf "%.10f set 0.mod_sync 1\n%.10f set 0.lfo_lvl 40\n1.3507 note 36 80 0.6\n", t(70), t(71);
                printf "1.7513 note 31 127 0.3\n";
                # default MIDI CCs (midi()): cutoff, resonance, drive, osc_mode, the rate CC, pan
                printf "0.1003 midi b0 00 30\n0.1503 midi b0 20 7f\n0.4007 midi b0 13 60\n0.7001 midi b0 16 2b\n";
                printf "1.1009 midi b0 29 50\n1.6003 midi b0 0a 10\n" }' > osc_$sr.txt
    "$H" --gen sil_$sr.wav $sr silence
    "$D" offline -i sil_$sr.wav -o ref_$sr.wav -p bazz_voice --rate $sr -n 32 --script osc_$sr.txt >/dev/null
    for m in "-n 32" "-n 256" "-n 1024 --max-block 1024" "-n 64 --max-block 64"; do
        check "bazz_voice $sr $m" "$U" --rate $sr --seconds 2.5 -o o.wav --quant 1 $m --script osc_$sr.txt --ref ref_$sr.wav
    done
    grep -v ' set ' osc_$sr.txt > oscn_$sr.txt   # events only: any period
    "$D" offline -i sil_$sr.wav -o refn_$sr.wav -p bazz_voice --rate $sr -n 32 --script oscn_$sr.txt >/dev/null
    # the CCs must reach the plugin: the render differs from one without them
    grep -v ' midi b0' oscn_$sr.txt > oscnc_$sr.txt
    "$D" offline -i sil_$sr.wav -o refnc_$sr.wav -p bazz_voice --rate $sr -n 32 --script oscnc_$sr.txt >/dev/null
    if cmp -s refn_$sr.wav refnc_$sr.wav; then echo "  FAIL  $sr: the CCs changed nothing"; fail=1; fi
    for m in "-n 7" "-n 300 --var"; do
        check "bazz_voice $sr $m (events only)" "$U" --rate $sr --seconds 2.5 -o o.wav --quant 1 $m --script oscn_$sr.txt --ref refn_$sr.wav
    done
done
exit $fail
