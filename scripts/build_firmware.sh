#!/bin/sh
# build_firmware.sh -- the amyx board firmware with this repo's plugins (AMYX_EXTRA_PLUGIN_DIRS), in the
# espressif/idf:v5.4.1 container. Output: build/fw/amyx.bin (+ bootloader, partition table).
#   scripts/build_firmware.sh            (needs docker; fetches TinyUSB into amyx/firmware/tinyusb, gitignored)
# Without docker, in an ESP-IDF 5.4 shell:
#   cd amyx/firmware && idf.py -B ../../build/fw -DSDKCONFIG=../../build/fw/sdkconfig \
#       -DAMYX_EXTRA_PLUGIN_DIRS=$PWD/../../plugins build
set -eu
root=$(cd "$(dirname "$0")/.." && pwd)
"$root/amyx/firmware/fetch.sh"
mkdir -p "$root/build/fw"
docker run --rm -u "$(id -u):$(id -g)" -e HOME=/tmp -v "$root:/work" -w /work/amyx/firmware \
	"${AMYX_ESP_IMAGE:-espressif/idf:v5.4.1}" bash -c '
	git config --global --add safe.directory "*"
	. $IDF_PATH/export.sh >/dev/null
	idf.py -B /work/build/fw -DSDKCONFIG=/work/build/fw/sdkconfig -DAMYX_EXTRA_PLUGIN_DIRS=/work/plugins build
	grep -q amyx_dsp_plugin_bazz_voice /work/build/fw/amyx_dsp_gen/amyx_dsp_registry.c'
