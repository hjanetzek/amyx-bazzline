/* amyx-bazzline shim (NOT upstream): wavetable.c includes "config.h" only for the INCCM placement
 * macro of the STM32 firmware. Found first because it sits next to wavetable.c. */
#pragma once
#ifndef INCCM
#define INCCM
#endif
