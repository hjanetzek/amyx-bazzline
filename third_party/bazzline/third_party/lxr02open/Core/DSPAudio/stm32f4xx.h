/* amyx-bazzline shim (NOT upstream): wavetable.h includes "stm32f4xx.h" only for the stdint types.
 * Found first because it sits next to wavetable.h. */
#pragma once
#include <stdint.h>
