#!/bin/sh
# esp_lint.sh -- amyx's esp-lint (the firmware's xtensa-esp32s3 flags; soft-double/libm/alloc per
# function and in process()'s call graph) on this repo's plugin dir, in espressif/idf:v5.4.1.
#   scripts/esp_lint.sh [esp_lint.sh options, e.g. --fp-mode fast]
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
exec "$root/amyx/host/dsp-host/tools/esp_lint.sh" --extra-dirs "$root/plugins" "$@"
