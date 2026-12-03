/* bazz_dsp.h -- one LXRXXL BAZZLINE bass voice, ported to the amyx DSP slot rules (see bazz_dsp.c).
 *
 * Part of amyx-bazzline; a derivative of LXRXXL BAZZLINE src/voice.c and src/bl.h, governed by the
 * LXR02 Open-Source licence (see LICENSE and third_party/bazzline/LICENSE). */
#ifndef BAZZ_DSP_H
#define BAZZ_DSP_H

#include <stdint.h>

#define BZ_CR 8   /* control rate: pitch, filter and envelope coefficients every 8 frames (voice.c CR) */

typedef struct bz_voice {
    /* ---- set by bz_set() from the parameters (natural units in, voice.c's coefficients out) */
    float sr, sr2;                      /* the rate and 2x the rate (the filter's oversampled rate) */
    int oscMode, wave, curve, post, diode, bp, unison, modWave, modDest, sync;
    float ratio, fmIdx, subLvl, noiseLvl, spread, swMixK, swMix, driveK, wavePosK;
    float accAmt, sweepHalf, lfoLvl;
    float lfoHz, bpm;
    int lfoDiv;
    uint32_t lfoIncCR;                  /* LFO phase increment per control step (a cycle = 2^32) */
    float aAtk, aDec, aRel, fAtk, fDecN, fDecA, pDec, pAmt, sweepDec, envOct;
    int gated;                          /* VCA ENV fully down: the VCA follows the gate */
    float baseOctT, baseOct, cutSmK;    /* cutoff (log2 Hz): target, smoothed at the control rate */
    float keyTrack, reso, kResPol, toneA;
    float swHz;
    uint32_t swIncCR[2];                /* the BBD taps' modulation, per control step */
    float uniDet[3];
    float gain, panL, panR, glideK, bbdA, bend;
    uint32_t idleMax;                   /* frames of silence before the voice sleeps */

    /* ---- the voice (bl.h Voice) */
    uint32_t ph, phSub, phMod, phUni[3];
    uint32_t noise;
    float note, target, glide, penv, aenv, fenv;
    uint8_t aStage, fStage, gate, modOn, active;
    uint8_t slid;                       /* the sounding note was reached by a slide (monitor; DB-01 slide LED) */
    float accent, sweep, vel;
    uint32_t lfoPh, lfoRnd;             /* lfoPh: was a double in [0, 1), now a 32-bit phase */
    float lfoHold, lfoPrev, lfoNext;
    float s1, s2, d1, d2, d3, d4;       /* the Polivoks SVF's two integrators; the diode ladder's four stages */
    float toneZ, dcX, bbdLp;
    uint32_t bbdW, swPh[2];             /* swPh: were doubles in [0, 1), now 32-bit phases */
    uint32_t idle;

    /* ---- the current control step's values (voice.c recomputed them every CR frames from the start of
     *      each render call; here the 8-frame grid runs on across calls: block-size independent) */
    uint32_t crPos;
    uint32_t inc, incMod, uniInc[3];
    int ti, tiSub;
    float g2, kRes, polG, drvG, ampNow, wavePos, fmNow, swD[2];
    float fcNow;                        /* this step's filter cutoff in Hz (monitor) */

    /* ---- the swarm's delay line (in the bulk memory: PSRAM on the board) */
    float *bbd;
    uint32_t bbdMask;
} bz_voice;

/* frames of BBD line for a rate (a power of two holding the swarm's longest tap) */
uint32_t bz_bbd_len(float sr);
/* the voice at rest; the coefficients come from bz_set (call it for every parameter after this) */
void bz_init(bz_voice *v, float sr, float *bbd, uint32_t bbd_len);
void bz_reset(bz_voice *v);                        /* back to rest, parameters kept */
void bz_set(bz_voice *v, uint32_t param, float value);   /* BZ_* (bazz_map.h), natural units */
void bz_tempo(bz_voice *v, float bpm);
void bz_note_on(bz_voice *v, float note, float vel, int accent, int slide);
void bz_note_off(bz_voice *v);
void bz_render(bz_voice *v, float *L, float *R, uint32_t n);   /* adds into L/R */
extern const uint32_t bazz_wave_offset[4];        /* the tables' phase offsets (voice.c find_offsets) */

#endif
