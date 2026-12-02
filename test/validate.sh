#!/usr/bin/env bash
# Reference validation: every test/scripts/*.txt rendered by BAZZLINE's original voice (bazz_ref) and by
# bazz_voice in the amyx harness (amyx-dsp offline), compared with amyx-dsp diff.
#   test/validate.sh BUILD_DIR [OUT_DIR]     (BUILD_DIR: the top-level CMake build, see README)
set -euo pipefail
B=${1:?build dir}; O=${2:-$B/validate}
A=$B/amyx/dsp-host/amyx-dsp; R=$B/bazz_ref
here=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$O/ref" "$O/test"
python3 -c "import wave; w=wave.open('$O/silence.wav','wb'); w.setnchannels(2); w.setsampwidth(2); w.setframerate(44100); w.writeframes(b'\0'*4*441); w.close()"
"$R" selftest
for s in "$here"/scripts/*.txt; do
    n=$(basename "$s" .txt)
    "$A" offline -i "$O/silence.wav" -o "$O/test/$n.wav" -p bazz_voice --script "$s" --tail 1.5 >/dev/null
    frames=$(python3 -c "import sys,struct; d=open(sys.argv[1],'rb').read(); i=d.find(b'data'); print(struct.unpack('<I',d[i+4:i+8])[0]//8)" "$O/test/$n.wav")
    "$R" render "$s" "$O/ref/$n.wav" "$frames"
done
"$A" diff "$O/ref" "$O/test" | tee "$O/diff.txt"
# every script must be inaudible (null or spectral)
! grep -E "borderline|audible\?" "$O/diff.txt"
