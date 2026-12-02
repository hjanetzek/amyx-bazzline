/* bazz_tables.h -- the LXR's band-limited oscillator tables (bazz_tables.c), renamed for bazz_voice.
 * Part of amyx-bazzline; the tables are LXR / LXR02 Open-Source code (see third_party/bazzline/LICENSE). */
#ifndef BAZZ_TABLES_H
#define BAZZ_TABLES_H
#include <stdint.h>
extern const int16_t bazz_sine_table[4096 + 1];   /* -cos over one cycle (TABLESIZE 4096, +1 guard) */
extern const int16_t bazz_recTable[11][1024];     /* square, saw, triangle: one table per octave */
extern const int16_t bazz_sawTable[11][1024];
extern const int16_t bazz_triTable[11][1024];
#endif
