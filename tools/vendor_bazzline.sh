#!/bin/sh
# vendor_bazzline.sh -- re-copy the vendored LXRXXL BAZZLINE files from a checkout (or diff them).
#   tools/vendor_bazzline.sh BAZZLINE_CHECKOUT [--diff]
set -eu
src=$1; here=$(cd "$(dirname "$0")/.." && pwd); dst=$here/third_party/bazzline
files="LICENSE src/voice.c src/bl.h src/ids.h src/factory.c src/param_map.h src/param_ids.h
third_party/lxr02open/LICENSE third_party/lxr02open/VENDORED_COMMIT
third_party/lxr02open/Core/DSPAudio/wavetable.c third_party/lxr02open/Core/DSPAudio/wavetable.h"
for f in $files; do
	if [ "${2:-}" = "--diff" ]; then diff -u "$dst/$f" "$src/$f" || true
	else mkdir -p "$(dirname "$dst/$f")"; cp "$src/$f" "$dst/$f"; fi
done
[ "${2:-}" = "--diff" ] || printf '%s\nhttps://github.com/sunskiefer/LXRXXL-BAZZLINE\n' \
	"$(git -C "$src" log -1 --format='%H %ci')" > "$dst/VENDORED_COMMIT"
