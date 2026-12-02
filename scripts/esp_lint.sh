#!/bin/sh
# esp_lint.sh -- amyx's esp-lint (host/dsp-host/tools/esp_lint.py: the firmware's xtensa-esp32s3 flags,
# soft-double/libm/alloc per function and in process()'s call graph) on this repo's plugins, in the
# espressif/idf:v5.4.1 container. The whole repo is mounted (bazz_voice includes ../../third_party).
#   scripts/esp_lint.sh [esp_lint.py options, e.g. --fp-mode fast]
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
extra=""
for d in "$root"/plugins/*/; do n=$(basename "$d"); case $n in _*|profiles) ;; *) extra="$extra /work/plugins/$n";; esac; done
# shellcheck disable=SC2086
docker run --rm -u "$(id -u):$(id -g)" -v "$root:/work:ro" -w /work "${AMYX_ESP_IMAGE:-espressif/idf:v5.4.1}" \
	python3 /work/amyx/host/dsp-host/tools/esp_lint.py --dsp /work/amyx/dsp --out /tmp/el \
	--plugins-list /dev/null --extra $extra "$@"
