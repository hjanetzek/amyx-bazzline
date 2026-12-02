/* bazz_tables.c -- compiles the LXR's wavetable.c, vendored unmodified (third_party/bazzline/third_party/
 * lxr02open/Core/DSPAudio/wavetable.c, Copyright 2013 Julian Schmidt, LXR licence: see
 * third_party/bazzline/LICENSE), with its symbols renamed so they can't clash with anything else in a
 * firmware image. const data only (~83 KB of .rodata). The shims it includes (config.h, stm32f4xx.h) sit
 * next to it in the vendored directory, so no include path is needed. */
#include <stdint.h>
#define sine_table bazz_sine_table
#define recTable bazz_recTable
#define sawTable bazz_sawTable
#define triTable bazz_triTable
#include "../../third_party/bazzline/third_party/lxr02open/Core/DSPAudio/wavetable.c"
#include "bazz_tables.h"
