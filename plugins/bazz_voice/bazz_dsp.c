/* bazz_dsp.c -- one LXRXXL BAZZLINE bass voice (src/voice.c), ported to the amyx DSP slot rules.
 *
 * Part of amyx-bazzline; a derivative of LXRXXL BAZZLINE src/voice.c (Copyright 2026 L'Cronx, itself a
 * derivative of the LXR02 Open-Source software), governed by the LXR02 Open-Source licence: it may not be
 * sold or used commercially, and redistributions of modified code must include the complete source (see
 * LICENSE and third_party/bazzline/LICENSE). The upstream file is vendored unmodified next to it
 * (third_party/bazzline/src/voice.c) for the reference renders.
 *
 * Signal path (voice.c, after the Erica Synths Bassline DB-01; none of Erica's code):
 *   OSC (VCO saw/square/triangle | FM | WAVE morph) + SUB (-1 oct square) + NOISE
 *     -> SWARM (BBD detune | unison) -> DRIVE (pre) -> FILTER (Polivoks 12 dB SVF | diode ladder, LP/BP,
 *        2x oversampled) -> DRIVE (post) -> TONE -> VCA -> level, pan
 *
 * What changed against voice.c (the DSP is otherwise line by line the same, in the same float order):
 *   - the sample rate comes from init (voice.c: SR 44100 hard-coded); every time constant was already
 *     written in seconds or Hz, the BBD tap's darkening one-pole (0.55 at 44.1 kHz) is now rate-relative,
 *     the BBD line is sized for the rate and the sleep timeout is ~93 ms at any rate;
 *   - no double: the LFO and the swarm phases are 32-bit phases (were doubles in [0, 1)), the FM phase
 *     offset and the FM operator increment wrap modulo 2^32 in float/int32 (the same bits as voice.c's
 *     int64 / double paths on x86), the table phase offsets are constants (voice.c computed them in
 *     double at the first voice_init, into a mutable global);
 *   - coefficients that voice.c computed per render call from the knobs (expf, powf, cosf, sinf) are
 *     computed once per parameter change (bz_set); the control-step transcendentals (exp2f for the pitch
 *     and the cutoff, tanf/expf for the filter, sinf for the BBD taps) and the per-sample sinf of the
 *     FOLD curve use bazz_fastmath.h (no libm in process(): ~1 ulp from libm, the same on glibc/newlib);
 *   - the 8-frame control grid runs on across process() calls (voice.c restarted it at every call), so
 *     the output doesn't depend on the host block size; it restarts with a note on a sleeping voice;
 *   - the envelopes' exponential tails (filter env, pitch env, accent sweep) flush to 0 below 1e-20
 *     instead of going subnormal (no FTZ on the ESP32-S3);
 *   - the cutoff is smoothed at the control rate (~5 ms; voice.c's Voice had the unused cutSm for it), so
 *     a coarse MIDI CC sweep doesn't zipper; it snaps while the voice sleeps (preset loads, the first note);
 *   - pitch bend adds to the oscillator pitch (voice.c has none).
 */
#include <string.h>
#include <math.h>
#include "bazz_dsp.h"
#include "bazz_map.h"
#include "bazz_fastmath.h"
#include "bazz_tables.h"

#define TWO_PI 6.283185307f
#define PH_SCALE 4294967296.f            /* 2^32: one cycle of a 32-bit phase */
#define PH_INV 2.3283064365e-10f         /* 2^-32 */
#define PM_SCALE 0x1.45f306p+29f         /* voice.c pmScale = (float)(2^32 / (double)TWO_PI) */

static const float FM_RATIOS[14] = {0.25f, 0.5f, 0.75f, 1.f, 1.5f, 2.f, 2.5f, 3.f, 3.5f, 4.f, 5.f, 6.f, 7.f, 8.f};
static const float LFO_BEATS[10] = {16, 8, 4, 2, 1, 0.5f, 1.f / 3, 0.25f, 1.f / 6, 0.125f};
/* where each wave's fundamental starts, so SQR, SAW, TRI and the sine line up: the values voice.c's
 * find_offsets() computes from the tables (checked by tools/bazz_ref.c selftest; global for that) */
const uint32_t bazz_wave_offset[4] = {0xC0080049u, 0xC0080049u, 0x000800A2u, 0u};

static inline float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }
static inline uint32_t bl_rand(uint32_t *s) { *s = *s * 1664525u + 1013904223u; return *s >> 8; }

/* ---------------------------------------------------------------- the LXR tables */
static inline float rd1024(const int16_t *t, uint32_t ph)
{
    const uint32_t i = ph >> 22;
    const float fr = (float)(ph & 0x3FFFFFu) * (1.f / 4194304.f);
    const int a = t[i], b = t[(i + 1) & 1023];
    return ((float)a + fr * (float)(b - a)) * (1.f / 32767.f);
}

static inline float rd_sine(uint32_t ph)
{
    const uint32_t i = ph >> 20;   /* TABLESIZE 4096 (+1 guard) */
    const float fr = (float)(ph & 0xFFFFFu) * (1.f / 1048576.f);
    const int a = bazz_sine_table[i], b = bazz_sine_table[i + 1];
    return ((float)a + fr * (float)(b - a)) * (1.f / 32767.f);
}

/* wave 0 SQR, 1 SAW, 2 TRI, 3 SINE at phase ph for table index ti */
static inline float wave_at(int w, int ti, uint32_t ph)
{
    switch (w) {
    case 0: return rd1024(bazz_recTable[ti], ph + bazz_wave_offset[0]);
    case 1: return rd1024(bazz_sawTable[ti], ph + bazz_wave_offset[1]);
    case 2: return rd1024(bazz_triTable[ti], ph + bazz_wave_offset[2]);
    default: return rd_sine(ph);
    }
}

/* WAVE mode: SINE -> TRI -> SAW -> SQR along pos 0..1 */
static inline float morph_at(float pos, int ti, uint32_t ph)
{
    static const int order[4] = {3, 2, 1, 0};
    const float p = clampf(pos, 0, 1) * 2.999f;
    const int i = (int)p;
    const float fr = p - (float)i;
    const float a = wave_at(order[i], ti, ph);
    return fr < 0.002f ? a : a + fr * (wave_at(order[i + 1], ti, ph) - a);
}

/* a float phase offset (in 2^32 units) as a uint32, modulo 2^32, truncated toward zero: the bits of
 * voice.c's (uint32_t)(int64_t)x without the 64-bit conversion (a libgcc call on the ESP). Beyond 2^31 a
 * float is an integer, so moving it into the int32 range by whole 2^32s is exact. */
static inline uint32_t ph_from_float(float x)
{
    while (x >= 2147483648.f) x -= 4294967296.f;
    while (x < -2147483648.f) x += 4294967296.f;
    return (uint32_t)(int32_t)x;
}

/* ---------------------------------------------------------------- shapes */
static inline float ftanh(float x)
{
    if (x > 3.f) return 1.f;
    if (x < -3.f) return -1.f;
    return x * (27.f + x * x) / (27.f + 9.f * x * x);
}

static inline float shape(int curve, float x, float g)
{
    x *= g;
    switch (curve) {
    case 1: return x > 1.f ? 1.f : x < -1.f ? -1.f : x;                              /* HARD */
    case 2: return bzm_sin2pi(x * 0.25f) * (x > 4.f || x < -4.f ? 0.9f : 1.f);        /* FOLD: sin(x pi/2) */
    default: return ftanh(x);                                                        /* SOFT */
    }
}

/* one-pole per control step for a time in seconds (voice.c coef(); control path: libm) */
static float coef(const bz_voice *v, float seconds) { return 1.f - expf(-1.f / (seconds * v->sr / BZ_CR)); }
static float decay(const bz_voice *v, float seconds) { return expf(-1.f / (seconds * v->sr / BZ_CR)); }

/* ---------------------------------------------------------------- set-up */
uint32_t bz_bbd_len(float sr)
{
    /* the longest tap: (0.006 + 0.0025 + 0.006) s, +2 frames for the interpolation */
    const float need = 0.0145f * sr + 2.f;
    uint32_t n = 256;
    while ((float)n < need && n < (1u << 20)) n <<= 1;
    return n;
}

static void voice_rest(bz_voice *v)
{
    /* voice.c voice_init(): the Voice zeroed, the noise and LFO seeds, the note at 48 */
    v->ph = v->phSub = v->phMod = 0;
    v->phUni[0] = v->phUni[1] = v->phUni[2] = 0;
    v->noise = 0x9E3779B9u;
    v->note = v->target = 48;
    v->glide = v->penv = v->aenv = v->fenv = 0;
    v->aStage = v->fStage = v->gate = v->modOn = v->active = v->slid = 0;
    v->accent = v->sweep = v->vel = 0;
    v->lfoPh = 0;
    v->lfoRnd = 0x2545F491u;
    v->lfoHold = v->lfoPrev = v->lfoNext = 0;
    v->s1 = v->s2 = v->d1 = v->d2 = v->d3 = v->d4 = 0;
    v->toneZ = v->dcX = v->bbdLp = 0;
    v->bbdW = v->swPh[0] = v->swPh[1] = 0;
    v->idle = 0;
    v->crPos = 0;
    v->baseOct = v->baseOctT;
    memset(v->bbd, 0, (v->bbdMask + 1u) * sizeof(float));
}

void bz_init(bz_voice *v, float sr, float *bbd, uint32_t bbd_len)
{
    memset(v, 0, sizeof *v);
    v->sr = sr;
    v->sr2 = 2.f * sr;
    v->bbd = bbd;
    v->bbdMask = bbd_len - 1u;
    v->bpm = 120.f;
    v->aRel = decay(v, 0.008f);
    v->sweepDec = decay(v, 0.6f);
    /* the BBD tap's darkening one-pole: 0.55 per sample at 44.1 kHz (voice.c), the same cutoff at any rate */
    v->bbdA = 1.f - powf(0.45f, 44100.f / sr);
    v->cutSmK = 1.f - expf(-(float)BZ_CR / (0.005f * sr));
    /* voice.c: asleep after BBD_LEN * 2 = 4096 frames of silence at 44.1 kHz */
    v->idleMax = (uint32_t)(4096.f * sr / 44100.f);
    voice_rest(v);
}

void bz_reset(bz_voice *v) { voice_rest(v); }

static void update_lfo(bz_voice *v)
{
    /* voice.c: lfoInc = (TEMPO ? bpm / 60 / beats : Hz) / SR, stepped by lfoInc * CR */
    const float hz = v->sync ? v->bpm / 60.f / LFO_BEATS[v->lfoDiv] : v->lfoHz;
    float c = hz * (float)BZ_CR / v->sr;
    if (c > 0.999f) c = 0.999f;
    v->lfoIncCR = (uint32_t)(c * PH_SCALE + 0.5f);
}

static void update_swarm(bz_voice *v)
{
    v->swMix = v->swMixK * clampf(v->spread * 4.f, 0, 1);   /* DETUNE at zero: the swarm is out */
    v->uniDet[0] = exp2f(-v->spread * 0.35f / 12.f);
    v->uniDet[1] = exp2f(-v->spread * 0.12f / 12.f);
    v->uniDet[2] = exp2f(v->spread * 0.2f / 12.f);
    /* voice.c: swInc = 0.05 120^rate / SR per sample; per control step x CR x (0.87 | 1.13) */
    v->swIncCR[0] = (uint32_t)(v->swHz / v->sr * (float)BZ_CR * 0.87f * PH_SCALE + 0.5f);
    v->swIncCR[1] = (uint32_t)(v->swHz / v->sr * (float)BZ_CR * 1.13f * PH_SCALE + 0.5f);
}

void bz_tempo(bz_voice *v, float bpm)
{
    v->bpm = bpm > 0.f ? bpm : 120.f;
    update_lfo(v);
}

void bz_set(bz_voice *v, uint32_t p, float x)
{
    const float k = x * 0.01f;   /* a % parameter as voice.c's 0..1 knob */
    switch (p) {
    case BZ_OSC_MODE: v->oscMode = (int)x; break;
    case BZ_WAVE: v->wave = (int)x; break;
    case BZ_WAVE_POS: v->wavePosK = k; break;
    case BZ_FM_RATIO: v->ratio = FM_RATIOS[(int)clampf(x, 0, 13)]; break;
    case BZ_FM_LVL: v->fmIdx = k * k * 6.f; break;
    case BZ_SUB_LVL: v->subLvl = k; break;
    case BZ_NOISE_LVL: v->noiseLvl = k * 0.8f; break;
    case BZ_SW_MODE: v->unison = x >= 1.f; break;
    case BZ_DETUNE: v->spread = k; update_swarm(v); break;
    case BZ_SW_RATE: v->swHz = x; update_swarm(v); break;
    case BZ_SW_MIX: v->swMixK = k; update_swarm(v); break;
    case BZ_FMODEL: v->diode = x >= 1.f; break;
    case BZ_FMODE: v->bp = x < 1.f; break;
    case BZ_CUTOFF:
        v->baseOctT = log2f(x);   /* voice.c: log2f(30) + knob 9.2 */
        if (!v->active) v->baseOct = v->baseOctT;
        break;
    case BZ_RESO: v->reso = k; v->kResPol = 2.f * (1.f - 0.985f * k); break;
    case BZ_VCF_ENV: v->envOct = x; break;   /* octaves (voice.c: knob 6) */
    case BZ_VCF_ATK: v->fAtk = coef(v, x); break;
    case BZ_VCF_DEC:
        v->fDecN = decay(v, x);
        v->fDecA = decay(v, x < 0.2f ? x : 0.2f);   /* accented: the 303's short decay */
        break;
    case BZ_KEYTRACK: v->keyTrack = k; break;
    case BZ_DRIVE: v->driveK = k; break;
    case BZ_DRIVE_POS: v->post = x >= 1.f; break;
    case BZ_CURVE: v->curve = (int)x; break;
    case BZ_TONE: v->toneA = 1.f - expf(-TWO_PI * x / v->sr); break;
    case BZ_VCA_ATK: v->aAtk = coef(v, x); break;
    case BZ_VCA_ENV:
        /* knob fully down (<= 0.02): the VCA follows the gate (organ-like, as the DB-01's) */
        v->gated = logf(x / 0.015f) / logf(330.f) <= 0.02f;
        v->aDec = decay(v, x);
        break;
    case BZ_LEVEL: v->gain = x <= -60.f ? 0.f : powf(10.f, x / 20.f); break;   /* dB (voice.c: 1.25 knob^2); -60 = off */
    case BZ_PAN: {
        const float pan = clampf((x + 100.f) * 0.005f, 0, 1);
        v->panL = cosf(pan * 1.5707963f) * 1.41421356f;
        v->panR = sinf(pan * 1.5707963f) * 1.41421356f;
        if (v->panL > 1.f) v->panL = 1.f;
        if (v->panR > 1.f) v->panR = 1.f;
        break;
    }
    case BZ_ACC_AMT: v->accAmt = k; break;
    case BZ_ACC_SWEEP: v->sweepHalf = 0.5f * k; break;
    case BZ_SLIDE: v->glideK = coef(v, x); break;
    case BZ_ENV_CV: v->pAmt = x; break;   /* semitones (voice.c: 48 knob^2) */
    case BZ_PITCH_DEC: v->pDec = decay(v, x); break;
    case BZ_MOD_WAVE: v->modWave = (int)x; break;
    case BZ_MOD_DEST: v->modDest = (int)x; break;
    case BZ_LFO_LVL: v->lfoLvl = k; break;
    case BZ_MOD_SYNC: v->sync = x >= 1.f; update_lfo(v); break;
    case BZ_LFO_RATE: v->lfoHz = x; update_lfo(v); break;
    case BZ_LFO_DIV: v->lfoDiv = (int)clampf(x, 0, 9); update_lfo(v); break;
    default: break;
    }
}

/* ---------------------------------------------------------------- notes */
void bz_note_on(bz_voice *v, float note, float vel, int accent, int slide)
{
    /* voice.c voice_noteOn(..., penv = 1, mod = 1): what a MIDI note does (ui.c ui_midiNote) */
    const int legato = slide && v->gate && v->aStage;
    v->target = note;
    v->vel = vel;
    v->modOn = 1;
    if (legato) {
        /* a slide: no new envelopes, the pitch glides (the 303's and the DB-01's slide) */
        v->glide = v->glideK;
        v->accent = accent ? 1.f : v->accent;
        v->slid = 1;
        return;
    }
    v->note = note;
    v->glide = 0;
    v->slid = 0;
    v->gate = 1;
    v->accent = accent ? 1.f : 0.f;
    if (accent) v->sweep = clampf(v->sweep + 0.25f + v->sweepHalf, 0, 1.5f);
    v->aStage = 1;
    v->fStage = 1;
    v->fenv = 0;
    v->penv = 1.f;
    if (!v->active) {
        v->ph = v->phSub = v->phMod = 0;
        v->phUni[0] = 0x4F5C28F6u; v->phUni[1] = 0x91EB851Fu; v->phUni[2] = 0xD47AE147u;
        v->crPos = 0;                 /* a fresh control grid from the note */
        v->baseOct = v->baseOctT;
    }
    v->active = 1;
    v->idle = 0;
    if (v->modWave >= 3 && v->sync) v->lfoPh = 0;   /* a tempo S&H / noise restarts with the note */
}

void bz_note_off(bz_voice *v) { v->gate = 0; v->slid = 0; }   /* (slid: the slid note ends with its key) */

/* ---------------------------------------------------------------- the modulator */
static inline float lfo_step(bz_voice *v)
{
    const uint32_t old = v->lfoPh;
    v->lfoPh += v->lfoIncCR;
    const int wrapped = v->lfoPh < old;
    const float ph = (float)v->lfoPh * PH_INV;
    switch (v->modWave) {
    case 0: return ph < 0.5f ? 4.f * ph - 1.f : 3.f - 4.f * ph;   /* TRI */
    case 1: return 2.f * ph - 1.f;                                /* SAW */
    case 2: return ph < 0.5f ? 1.f : -1.f;                        /* SQR */
    case 3:                                                       /* S&H */
        if (wrapped) v->lfoHold = (float)(bl_rand(&v->lfoRnd) & 0xffff) / 32767.5f - 1.f;
        return v->lfoHold;
    default:                                                      /* NOISE: smooth random */
        if (wrapped) { v->lfoPrev = v->lfoNext; v->lfoNext = (float)(bl_rand(&v->lfoRnd) & 0xffff) / 32767.5f - 1.f; }
        return v->lfoPrev + ph * (v->lfoNext - v->lfoPrev);
    }
}

/* ---------------------------------------------------------------- one control step (voice.c, per CR) */
static void control(bz_voice *v)
{
    /* ---- envelopes */
    if (v->aStage == 1) { v->aenv += v->aAtk * (1.25f - v->aenv); if (v->aenv >= 1.f) { v->aenv = 1.f; v->aStage = 2; } }
    else if (v->aStage == 2) {
        if (v->gated) { if (!v->gate) v->aenv *= v->aRel; }
        else v->aenv *= v->aDec;
        if (v->aenv < 1e-5f) { v->aenv = 0; v->aStage = 0; }
    }
    if (v->fStage == 1) { v->fenv += v->fAtk * (1.25f - v->fenv); if (v->fenv >= 1.f) { v->fenv = 1.f; v->fStage = 2; } }
    else if (v->fStage == 2) { v->fenv *= v->accent > 0.5f ? v->fDecA : v->fDecN; if (v->fenv < 1e-20f) v->fenv = 0; }
    v->penv *= v->pDec;
    if (v->penv < 1e-20f) v->penv = 0;
    v->sweep *= v->sweepDec;
    if (v->sweep < 1e-20f) v->sweep = 0;
    if (v->glide > 0) {
        v->note += v->glide * (v->target - v->note);
        if (fabsf(v->target - v->note) < 0.001f) { v->note = v->target; v->glide = 0; }
    } else v->note = v->target;
    /* the cutoff knob, smoothed (snaps within 1e-5 octave) */
    if (v->baseOct != v->baseOctT) {
        const float d = v->baseOctT - v->baseOct, nc = v->baseOct + v->cutSmK * d;
        v->baseOct = (nc == v->baseOct || fabsf(d) < 1e-5f) ? v->baseOctT : nc;
    }
    /* ---- the modulator (one value per CR frames) */
    {
        const float lv = lfo_step(v) * v->lfoLvl * (v->modOn ? 1.f : 0.f);
        float pitch = v->note + v->pAmt * v->penv + v->bend;
        float cut = v->baseOct + v->keyTrack * (v->note - 48.f) / 12.f
                    + v->envOct * v->fenv * (1.f + v->accAmt * v->accent)
                    + v->accAmt * (0.8f * v->accent + 1.2f * v->sweep);
        float drv = v->driveK, freq, fc;
        v->wavePos = v->wavePosK;
        v->fmNow = v->fmIdx;
        switch (v->modDest) {
        case 0: pitch += 12.f * lv; break;
        case 1: cut += 4.f * lv; break;
        case 2: drv = clampf(drv + 0.5f * lv, 0, 1); break;
        default:
            if (v->oscMode == 2) v->wavePos = clampf(v->wavePos + 0.5f * lv, 0, 1);
            else v->fmNow = v->fmIdx + 3.f * (lv > 0 ? lv : -lv) * v->lfoLvl;
            break;
        }
        freq = 440.f * bzm_exp2((pitch - 69.f) / 12.f);
        if (freq > 18000.f) freq = 18000.f;
        /* the LXR's table for the octave (Oscillator.c freqToTableIndex), from the note directly */
        v->ti = pitch < 0.f ? 0 : pitch >= 132.f ? 10 : (int)(pitch / 12.f);
        v->tiSub = pitch < 12.f ? 0 : pitch >= 144.f ? 10 : (int)((pitch - 12.f) / 12.f);
        /* the filter: at 2x the rate. Polivoks: g = tan(pi fc / fs2); diode ladder: a one-pole per stage */
        fc = bzm_exp2(clampf(cut, 4.3f, 14.1f));
        if (fc > 16000.f) fc = 16000.f;
        v->fcNow = fc;
        if (!v->diode) {
            v->g2 = bzm_tan(3.14159265f * fc / v->sr2);
            v->kRes = v->kResPol;
        } else {
            v->g2 = 1.f - bzm_exp(-TWO_PI * fc / v->sr2);
            v->kRes = v->reso * 4.3f * (fc > 6000.f ? 6000.f / fc * 0.5f + 0.5f : 1.f);
        }
        v->drvG = 1.f + 30.f * drv * drv;
        v->ampNow = v->aenv * (0.75f + 0.25f * v->vel) * (1.f + v->accAmt * v->accent * 0.9f);
        /* ---- the audio-rate constants of this step */
        v->inc = (uint32_t)(freq / v->sr * PH_SCALE);
        {
            /* the FM operator's increment, modulo 2^32 (voice.c: (uint32_t) of a double that can pass 2^32) */
            float y = freq * v->ratio / v->sr;
            y -= (float)(int)y;
            v->incMod = (uint32_t)(y * PH_SCALE);
        }
        if (v->unison) {
            int u;
            for (u = 0; u < 3; u++) v->uniInc[u] = (uint32_t)((float)v->inc * v->uniDet[u]);
        }
        v->polG = 1.f / (1.f + v->kRes * v->g2 + v->g2 * v->g2);
        v->swD[0] = v->swD[1] = 0;
        if (!v->unison && v->swMix > 0.f) {
            int t;
            for (t = 0; t < 2; t++) {   /* the BBD's modulated delay times, per CR frames */
                v->swPh[t] += v->swIncCR[t];
                v->swD[t] = (0.006f + 0.0025f * (float)t
                             + v->spread * 0.006f * (0.5f + 0.5f * bzm_sin2pi((float)v->swPh[t] * PH_INV))) * v->sr;
            }
        }
    }
}

/* ---------------------------------------------------------------- one sample (voice.c's inner loop) */
static inline float sample(bz_voice *v)
{
    float o, x;
    uint32_t pm = v->ph;
    const int oscMode = v->oscMode, ti = v->ti;
    const float swMix = v->swMix;
    if (v->fmNow > 0.f) pm += ph_from_float(rd_sine(v->phMod) * v->fmNow * PM_SCALE);
    if (oscMode == 0) o = wave_at(v->wave, ti, pm);
    else if (oscMode == 1) o = rd_sine(pm);
    else o = morph_at(v->wavePos, ti, pm);
    if (v->unison && swMix > 0.f) {
        int u;
        float uo = 0;
        const uint32_t dm = pm - v->ph;
        for (u = 0; u < 3; u++) {
            const uint32_t up = v->phUni[u] + dm;
            uo += oscMode == 0 ? wave_at(v->wave, ti, up) : oscMode == 1 ? rd_sine(up) : morph_at(v->wavePos, ti, up);
            v->phUni[u] += v->uniInc[u];
        }
        o = o * (1.f - 0.4f * swMix) + uo * 0.45f * swMix;
    }
    x = o;
    if (v->subLvl > 0.f) x += v->subLvl * rd1024(bazz_recTable[v->tiSub], v->phSub);
    if (v->noiseLvl > 0.f) {
        v->noise ^= v->noise << 13; v->noise ^= v->noise >> 17; v->noise ^= v->noise << 5;
        x += v->noiseLvl * ((float)(int32_t)v->noise * (1.f / 2147483648.f));
    }
    v->ph += v->inc;
    v->phSub += v->inc >> 1;
    v->phMod += v->incMod;
    /* the BBD swarm: two modulated taps of a short delay, darkened */
    if (!v->unison && swMix > 0.f) {
        int t;
        float wet = 0;
        const uint32_t mask = v->bbdMask;
        v->bbd[v->bbdW] = x;
        for (t = 0; t < 2; t++) {
            const int di = (int)v->swD[t];
            const float fr = v->swD[t] - (float)di;
            const uint32_t r0 = (v->bbdW - (uint32_t)di) & mask, r1 = (r0 - 1u) & mask;
            wet += v->bbd[r0] + fr * (v->bbd[r1] - v->bbd[r0]);
        }
        v->bbdW = (v->bbdW + 1u) & mask;
        v->bbdLp += v->bbdA * (0.5f * wet - v->bbdLp);
        x = x * (1.f - 0.45f * swMix) + ftanh(v->bbdLp * 1.2f) * 0.9f * swMix;
    }
    /* drive (pre) */
    if (!v->post) x = shape(v->curve, x, v->drvG) * (v->curve == 0 ? 1.f : 0.9f);
    /* the filter, twice per frame */
    {
        int os;
        float y = 0, xin[2];
        const float g2 = v->g2, kRes = v->kRes;
        xin[0] = 0.5f * (v->dcX + x);
        xin[1] = x;
        v->dcX = x;
        for (os = 0; os < 2; os++) {
            float lp, bpo;
            if (!v->diode) {
                const float hp = (xin[os] - (kRes + g2) * v->s1 - v->s2) * v->polG;
                const float b = g2 * hp + v->s1;
                v->s1 = g2 * hp + b;
                lp = g2 * b + v->s2;
                v->s2 = g2 * b + lp;
                v->s1 = v->s1 / (1.f + 0.08f * fabsf(v->s1));   /* the Polivoks's integrators clip: its grit */
                bpo = b;
            } else {
                const float u = ftanh(1.4f * (xin[os] - kRes * v->d4));
                v->d1 += g2 * (u - v->d1);
                v->d2 += g2 * (v->d1 - v->d2);
                v->d3 += g2 * (v->d2 - v->d3);
                v->d4 += g2 * (v->d3 - v->d4);
                lp = v->d4 * (1.f + 0.3f * kRes) * 0.75f;
                bpo = (v->d2 - v->d4) * (1.2f + 0.2f * kRes);
            }
            y += v->bp ? bpo : lp;
        }
        x = y * 0.5f;
    }
    if (v->post) x = shape(v->curve, x, v->drvG) * (v->curve == 0 ? 1.f : 0.9f);
    v->toneZ += v->toneA * (x - v->toneZ);
    return v->toneZ * v->ampNow;
}

/* ---------------------------------------------------------------- render */
void bz_render(bz_voice *v, float *L, float *R, uint32_t n)
{
    uint32_t i = 0;
    const float gain = v->gain, panL = v->panL, panR = v->panR;
    while (i < n && v->active) {
        if (v->crPos == 0) control(v);
        {
            const uint32_t m0 = BZ_CR - v->crPos, m = n - i < m0 ? n - i : m0;
            uint32_t k;
            for (k = 0; k < m; k++, i++) {
                const float og = sample(v) * gain;
                L[i] += og * panL;
                R[i] += og * panR;
            }
            v->crPos += m;
        }
        if (v->crPos == BZ_CR) {
            v->crPos = 0;
            /* asleep once silent (the swarm's short tail included) */
            if (v->aStage == 0) {
                v->idle += BZ_CR;
                if (v->idle > v->idleMax) {
                    v->active = 0;
                    v->s1 = v->s2 = v->d1 = v->d2 = v->d3 = v->d4 = 0;
                }
            } else v->idle = 0;
        }
    }
}
