/* bazz_voice.c -- one LXRXXL BAZZLINE bass voice as an amyx DSP slot plugin (amyx_dsp.h, API v7):
 * the adapter (descriptor, parameters, notes, presets).
 *
 * SPDX-License-Identifier: MIT (this file)
 * Copyright (c) 2026 the amyx-bazzline authors
 *
 * The voice itself (bazz_dsp.c), the parameter curves and factory sounds (bazz_map.h) and the oscillator
 * tables (bazz_tables.c) are LXRXXL BAZZLINE / LXR02 Open-Source code: the plugin as a whole is governed
 * by the LXR02 Open-Source licence (non-commercial; redistributions of modified code must include the
 * complete source). See LICENSE.
 *
 * Category osc: notes in, stereo out to DAC L/R (route 0, added) or USB IN 1/2 (route 1, overwritten).
 * Notes (ui.c ui_midiNote, one track): a note over a held key slides (legato: no new envelopes, the pitch
 * glides at slide_time; held keys are counted, a release only closes the gate when no key is left),
 * velocity > 100 (of 127) is an accent, the velocity also scales the VCA (0.75 + 0.25 vel). pitch_bend
 * adds to the oscillator pitch, tempo() clocks the tempo-synced modulator (mod_sync = Tempo, lfo_div).
 * No CV, no latency, no allocation (mem: this header + the BBD line; fast_mem: the voice's hot state).
 * Silent (is_silent) once the voice sleeps: ~93 ms after its VCA reached zero.
 *
 * Parameters, in display order (LV2 symbols; stable forever, append only): see params[] below. They are
 * BAZZLINE's 37 sound knobs in natural units (bazz_map.h has the curves; a LOG parameter's knob position is
 * BAZZLINE's knob), with LFO RATE split into lfo_rate (Hz, mod_sync = Free) and lfo_div (mod_sync =
 * Tempo), plus route. Units: env_cv in semitones (BAZZLINE: 48 knob^2), level in dB (BAZZLINE's gain
 * 1.25 knob^2; -60 dB = off). Then output params (monitors, group "Monitor"): accent_on (the sounding note
 * is accented), slide_on (the sounding note was reached by a slide: from the legato note-on until its key is released
 * or a non-legato note starts, like the DB-01's slide LED; the glide itself is often only ~20 ms), gate_on (a key is held), amp_env (0..1), then cutoff_now (the
 * filter's cutoff in Hz this control step, with envelope/accent/keytrack/modulator; the knob while asleep).
 *
 * Default MIDI CCs (midi(): any channel the host passes on; values over the parameter's range, LOG params
 * on their log curve, stepped params in equal zones of the 0..127 travel, pan centred at 64, env_cv and
 * level on BAZZLINE's knob taper (CC 7 = 0: level off); through set_param, so get_param
 * and board UIs follow; an LV2 host's control port does not). A board-side map (D M) on the same CC takes precedence: the host doesn't forward mapped
 * CCs. CC 0/32 are normally Bank Select MSB/LSB (some keyboards send them with program changes).
 * CC 120/123 (all sound/notes off) are handled by the host (all_notes_off). Unlisted CCs are ignored.
 *   page 1   0 cutoff      32 resonance  16 vcf_env    17 vcf_dec    18 acc_amt    19 drive       20 slide_time  21 sub_lvl
 *   page 2  22 osc_mode    23 wave       24 wave_pos   25 fm_ratio   26 fm_lvl     27 noise_lvl   28 detune      29 sw_mix
 *   page 3  30 vcf_atk     31 keytrack  (32 resonance) 33 vca_atk    34 vca_env    35 env_cv      36 pitch_dec   37 acc_sweep
 *   page 4  38 mod_wave    39 mod_dest   40 lfo_lvl    41 lfo rate*  42 mod_sync   43 sw_rate     44 tone        45 fmodel
 *   GM      1 lfo_lvl (mod wheel)   7 level   10 pan   71 resonance   74 cutoff
 *   switches 102 sw_mode   103 fmode   104 curve   105 drive_pos
 *   * CC 41 sets lfo_rate with mod_sync = Free and lfo_div with mod_sync = Tempo (BAZZLINE's one LFO RATE knob).
 * (CC 32 is on page 1, so page 3's third control is a second resonance.) */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "amyx_dsp.h"
#include "bazz_dsp.h"
#include "bazz_map.h"

#define STEP AMYX_DSP_PARAM_STEPPED
#define LOGP AMYX_DSP_PARAM_LOG

enum { M_ACCENT = BZ_NP, M_SLIDE, M_GATE, M_ENV, M_CUTOFF, NPARAMS };
static const amyx_dsp_param_t params[NPARAMS] = {
    {"osc_mode", "", 0, 2, 0, STEP, "Osc"},
    {"wave", "", 0, 2, 1, STEP, "Osc"},
    {"wave_pos", "%", 0, 100, 0, 0, "Osc"},
    {"fm_ratio", "", 0, 13, 3, STEP, "Osc"},
    {"fm_lvl", "%", 0, 100, 0, 0, "Osc Mix"},
    {"sub_lvl", "%", 0, 100, 0, 0, "Osc Mix"},
    {"noise_lvl", "%", 0, 100, 0, 0, "Osc Mix"},
    {"sw_mode", "", 0, 1, 0, STEP, "Swarm"},
    {"detune", "%", 0, 100, 0, 0, "Swarm"},
    {"sw_rate", "Hz", 0.05f, 6.0f, 0.21024437f, LOGP, "Swarm"},
    {"sw_mix", "%", 0, 100, 60, 0, "Swarm"},
    {"fmodel", "", 0, 1, 0, STEP, "Filter"},
    {"fmode", "", 0, 1, 1, STEP, "Filter"},
    {"cutoff", "Hz", 30.0f, 17644.007f, 279.53606f, LOGP, "Filter"},
    {"resonance", "%", 0, 100, 55, 0, "Filter"},
    {"vcf_env", "oct", 0, 6, 3, 0, "Filter Env"},
    {"vcf_atk", "s", 0.0005f, 1.0f, 0.0005f, LOGP, "Filter Env"},
    {"vcf_dec", "s", 0.01f, 3.0f, 0.097914836f, LOGP, "Filter Env"},
    {"keytrack", "%", 0, 100, 50, 0, "Filter Env"},
    {"drive", "%", 0, 100, 15, 0, "Drive"},
    {"drive_pos", "", 0, 1, 0, STEP, "Drive"},
    {"curve", "", 0, 2, 0, STEP, "Drive"},
    {"tone", "Hz", 500.0f, 20000.0f, 7952.7073f, LOGP, "Drive"},
    {"vca_atk", "s", 0.0005f, 1.0f, 0.0005f, LOGP, "Amp"},
    {"vca_env", "s", 0.015f, 4.95f, 0.20390249f, LOGP, "Amp"},
    {"level", "dB", -60.0f, 1.9382f, -1.9382f, 0, "Amp"},   /* -60 = off */
    {"pan", "%", -100, 100, 0, 0, "Amp"},
    {"acc_amt", "%", 0, 100, 50, 0, "Accent"},
    {"acc_sweep", "%", 0, 100, 35, 0, "Accent"},
    {"slide_time", "s", 0.005f, 0.6f, 0.021024437f, LOGP, "Accent"},
    {"env_cv", "st", 0, 48, 0, 0, "Pitch"},
    {"pitch_dec", "s", 0.005f, 1.0f, 0.024506371f, LOGP, "Pitch"},
    {"mod_wave", "", 0, 4, 0, STEP, "Mod"},
    {"mod_dest", "", 0, 3, 1, STEP, "Mod"},
    {"lfo_lvl", "%", 0, 100, 0, 0, "Mod"},
    {"mod_sync", "", 0, 1, 0, STEP, "Mod"},
    {"lfo_rate", "Hz", 0.05f, 38.802344f, 0.71602006f, LOGP, "Mod Rate"},
    {"lfo_div", "", 0, 9, 4, STEP, "Mod Rate"},
    {"route", "", 0, 1, 0, STEP, "Out"},
    /* monitors (output params, API v5: get_param; LV2 mon_<name>) */
    {"accent_on", "", 0, 1, 0, STEP | AMYX_DSP_PARAM_OUTPUT, "Monitor"},
    {"slide_on", "", 0, 1, 0, STEP | AMYX_DSP_PARAM_OUTPUT, "Monitor"},
    {"gate_on", "", 0, 1, 0, STEP | AMYX_DSP_PARAM_OUTPUT, "Monitor"},
    {"amp_env", "", 0, 1, 0, AMYX_DSP_PARAM_OUTPUT, "Monitor"},
    {"cutoff_now", "Hz", 30.0f, 16000.0f, 279.53606f, LOGP | AMYX_DSP_PARAM_OUTPUT, "Mon Filter"},   /* (<= 4 per group) */
};

#if AMYX_DSP_API_VERSION >= 8
/* API v8 display labels (label <= 16, short <= 10; none of " \\ ; = , | :) and scale points */
static const amyx_dsp_scale_point_t PT_GATE[] = {{0.015f, "Gate"}};   /* <= 16.84 ms: the VCA follows the key */
static const amyx_dsp_scale_point_t PT_OFF[] = {{-60.0f, "Off"}};
static const amyx_dsp_param_info_t info[NPARAMS] = {
    [BZ_OSC_MODE] = {"Osc Mode", "Osc", 0, 0},
    [BZ_WAVE] = {"Waveform", "Wave", 0, 0},
    [BZ_WAVE_POS] = {"Wave Morph", "Morph", 0, 0},
    [BZ_FM_RATIO] = {"FM Ratio", "FM Ratio", 0, 0},
    [BZ_FM_LVL] = {"FM Level", "FM", 0, 0},
    [BZ_SUB_LVL] = {"Sub Level", "Sub", 0, 0},
    [BZ_NOISE_LVL] = {"Noise Level", "Noise", 0, 0},
    [BZ_SW_MODE] = {"Swarm Mode", "Swarm", 0, 0},
    [BZ_DETUNE] = {"Detune", "Detune", 0, 0},
    [BZ_SW_RATE] = {"Swarm Rate", "Sw Rate", 0, 0},
    [BZ_SW_MIX] = {"Swarm Mix", "Sw Mix", 0, 0},
    [BZ_FMODEL] = {"Filter Model", "Model", 0, 0},
    [BZ_FMODE] = {"Filter Mode", "Mode", 0, 0},
    [BZ_CUTOFF] = {"Cutoff", "Cutoff", 0, 0},
    [BZ_RESO] = {"Resonance", "Reso", 0, 0},
    [BZ_VCF_ENV] = {"VCF Env Amount", "VCF Env", 0, 0},
    [BZ_VCF_ATK] = {"VCF Attack", "VCF Atk", 0, 0},
    [BZ_VCF_DEC] = {"VCF Decay", "VCF Dec", 0, 0},
    [BZ_KEYTRACK] = {"Key Tracking", "Keytrack", 0, 0},
    [BZ_DRIVE] = {"Drive", "Drive", 0, 0},
    [BZ_DRIVE_POS] = {"Drive Position", "Drive Pos", 0, 0},
    [BZ_CURVE] = {"Drive Curve", "Curve", 0, 0},
    [BZ_TONE] = {"Tone", "Tone", 0, 0},
    [BZ_VCA_ATK] = {"VCA Attack", "VCA Atk", 0, 0},
    [BZ_VCA_ENV] = {"VCA Decay", "VCA Dec", PT_GATE, 1},
    [BZ_LEVEL] = {"Level", "Level", PT_OFF, 1},
    [BZ_PAN] = {"Pan", "Pan", 0, 0},
    [BZ_ACC_AMT] = {"Accent", "Accent", 0, 0},
    [BZ_ACC_SWEEP] = {"Accent Sweep", "Sweep", 0, 0},
    [BZ_SLIDE] = {"Slide Time", "Slide", 0, 0},
    [BZ_ENV_CV] = {"Pitch Env Amt", "Pitch Env", 0, 0},
    [BZ_PITCH_DEC] = {"Pitch Decay", "Pitch Dec", 0, 0},
    [BZ_MOD_WAVE] = {"Mod Waveform", "Mod Wave", 0, 0},
    [BZ_MOD_DEST] = {"Mod Destination", "Mod Dest", 0, 0},
    [BZ_LFO_LVL] = {"Mod Depth", "Depth", 0, 0},
    [BZ_MOD_SYNC] = {"Mod Sync", "Sync", 0, 0},
    [BZ_LFO_RATE] = {"Mod Rate", "Rate", 0, 0},
    [BZ_LFO_DIV] = {"Mod Division", "Division", 0, 0},
    [BZ_ROUTE] = {"Output", "Output", 0, 0},
    [M_ACCENT] = {"Accent", "Accent", 0, 0},
    [M_SLIDE] = {"Slide", "Slide", 0, 0},
    [M_GATE] = {"Gate", "Gate", 0, 0},
    [M_ENV] = {"Amp Env", "Amp Env", 0, 0},
    [M_CUTOFF] = {"Cutoff Now", "Cutoff", 0, 0},
};
#endif

/* option labels (<= 10 characters; values stable forever) */
static const char *const L_OSC[] = {"VCO", "FM", "Wave"};
static const char *const L_WAVE[] = {"Square", "Saw", "Triangle"};
static const char *const L_RATIO[] = {"0.25", "0.5", "0.75", "1", "1.5", "2", "2.5", "3", "3.5", "4", "5", "6", "7", "8"};
static const char *const L_SWMODE[] = {"BBD", "Unison"};
static const char *const L_FMODEL[] = {"Polivoks", "Diode"};
static const char *const L_FMODE[] = {"BP", "LP"};
static const char *const L_DPOS[] = {"Pre", "Post"};
static const char *const L_CURVE[] = {"Soft", "Hard", "Fold"};
static const char *const L_MWAVE[] = {"Triangle", "Saw", "Square", "S&H", "Noise"};
static const char *const L_MDEST[] = {"Pitch", "Cutoff", "Drive", "Wave/FM"};
static const char *const L_SYNC[] = {"Free", "Tempo"};
static const char *const L_DIV[] = {"4 bars", "2 bars", "1 bar", "1/2", "1/4", "1/8", "1/8T", "1/16", "1/16T", "1/32"};
static const char *const L_ROUTE[] = {"DAC", "USB IN"};
static const char *const L_ONOFF[] = {"Off", "On"};

typedef struct {
    bz_voice *v;        /* in fast_mem */
    float p[BZ_NP];     /* the parameter values (natural units) */
    uint8_t held;       /* keys held (ui.c held[track]) */
    uint8_t route;
    float *bbd;         /* after this header in mem */
} st_t;

#define HDR ((sizeof(st_t) + 15u) & ~(size_t)15u)

static amyx_dsp_mem_req_t mem_req(float sr, uint32_t max_block)
{
    (void)max_block;
    amyx_dsp_mem_req_t r = {HDR + bz_bbd_len(sr) * sizeof(float), sizeof(bz_voice)};
    return r;
}

static float clampf(float v, float lo, float hi) { return v < lo ? lo : v > hi ? hi : v; }

static void apply(st_t *s, uint32_t i, float v)
{
    s->p[i] = v;
    if (i == BZ_ROUTE) s->route = (uint8_t)v;
    else bz_set(s->v, i, v);
}

static void set_param(void *mem, uint32_t i, float v)
{
    st_t *s = (st_t *)mem;
    if (i >= BZ_NP) return;
    v = clampf(v, params[i].min, params[i].max);
    if (params[i].flags & STEP) v = floorf(v + 0.5f);
    if (v == s->p[i]) return;   /* unchanged (hosts may re-send mapped values every block) */
    apply(s, i, v);
}

static float get_param(void *mem, uint32_t i)
{
    const st_t *s = (const st_t *)mem;
    const bz_voice *v = s->v;
    switch (i) {
    case M_ACCENT: return v->active && v->accent > 0.5f ? 1.f : 0.f;   /* this note is accented */
    case M_SLIDE: return v->active && v->slid ? 1.f : 0.f;   /* the sounding note was reached by a slide */
    case M_GATE: return v->gate ? 1.f : 0.f;                           /* a key is held */
    case M_CUTOFF: {   /* the filter's cutoff now (envelopes, accent, keytrack, modulator); asleep: the knob */
        if (v->active) return v->fcNow;
        const float c = s->p[BZ_CUTOFF];
        return c > 16000.f ? 16000.f : c;
    }
    case M_ENV: return v->active ? (v->aenv > 1.f ? 1.f : v->aenv) : 0.f;   /* the amp envelope */
    default: return i < BZ_NP ? s->p[i] : 0.f;
    }
}

static int init(void *mem, void *fast_mem, float sr, uint32_t max_block)
{
    (void)max_block;
    st_t *s = (st_t *)mem;
    memset(s, 0, sizeof *s);
    s->v = (bz_voice *)fast_mem;
    s->bbd = (float *)((char *)mem + HDR);
    bz_init(s->v, sr, s->bbd, bz_bbd_len(sr));
    for (uint32_t i = 0; i < BZ_NP; i++) apply(s, i, params[i].def);
    bz_reset(s->v);   /* (the cutoff's smoother at its default) */
    return 0;
}

static void reset(void *mem)
{
    st_t *s = (st_t *)mem;
    s->held = 0;
    bz_reset(s->v);
}

static void process(void *mem, amyx_dsp_io_t *io)
{
    st_t *s = (st_t *)mem;
    float *l, *r;
    if (s->route == 1) {
        l = io->out[AMYX_DSP_OUT_USB_IN_1];
        r = io->out[AMYX_DSP_OUT_USB_IN_2];
        memset(l, 0, io->n * sizeof(float));
        memset(r, 0, io->n * sizeof(float));
    } else {
        l = io->out[AMYX_DSP_OUT_DAC_L];
        r = io->out[AMYX_DSP_OUT_DAC_R];
    }
    bz_render(s->v, l, r, io->n);
}

static int is_silent(void *mem, uint32_t n)
{
    (void)n;
    const st_t *s = (const st_t *)mem;
    return !s->v->active && s->route == 0;   /* route 1 overwrites USB IN: never silent */
}

/* ---- notes (ui.c ui_midiNote for one track) */
static void note_on(void *mem, uint8_t note, float vel)
{
    st_t *s = (st_t *)mem;
    const int midi_vel = (int)(vel * 127.f + 0.5f);
    const int slide = s->held > 0;
    if (s->held < 255) s->held++;
    bz_note_on(s->v, (float)note, vel, midi_vel > 100, slide);
}

static void note_off(void *mem, uint8_t note)
{
    (void)note;
    st_t *s = (st_t *)mem;
    if (s->held) s->held--;
    if (!s->held) bz_note_off(s->v);
}

static void all_notes_off(void *mem)
{
    st_t *s = (st_t *)mem;
    s->held = 0;
    bz_note_off(s->v);
}

/* ---- default MIDI CCs (the table in the header comment) */
#define CC_RATE 0x80   /* lfo_rate or lfo_div, after mod_sync */
static const struct { uint8_t cc, param; } CC_MAP[] = {
    {0, BZ_CUTOFF}, {32, BZ_RESO}, {16, BZ_VCF_ENV}, {17, BZ_VCF_DEC},
    {18, BZ_ACC_AMT}, {19, BZ_DRIVE}, {20, BZ_SLIDE}, {21, BZ_SUB_LVL},
    {22, BZ_OSC_MODE}, {23, BZ_WAVE}, {24, BZ_WAVE_POS}, {25, BZ_FM_RATIO},
    {26, BZ_FM_LVL}, {27, BZ_NOISE_LVL}, {28, BZ_DETUNE}, {29, BZ_SW_MIX},
    {30, BZ_VCF_ATK}, {31, BZ_KEYTRACK}, {33, BZ_VCA_ATK}, {34, BZ_VCA_ENV},
    {35, BZ_ENV_CV}, {36, BZ_PITCH_DEC}, {37, BZ_ACC_SWEEP},
    {38, BZ_MOD_WAVE}, {39, BZ_MOD_DEST}, {40, BZ_LFO_LVL}, {41, CC_RATE},
    {42, BZ_MOD_SYNC}, {43, BZ_SW_RATE}, {44, BZ_TONE}, {45, BZ_FMODEL},
    {1, BZ_LFO_LVL}, {7, BZ_LEVEL}, {10, BZ_PAN}, {71, BZ_RESO}, {74, BZ_CUTOFF},
    {102, BZ_SW_MODE}, {103, BZ_FMODE}, {104, BZ_CURVE}, {105, BZ_DRIVE_POS},
};

/* a 7-bit CC value as parameter i's value */
static float cc_value(uint32_t i, uint8_t v)
{
    const amyx_dsp_param_t *q = &params[i];
    const float x = (float)v / 127.f;
    /* env_cv and level: BAZZLINE's knob taper (48 knob^2 st; 20 log10(1.25 knob^2) dB, CC 0 = off) */
    if (i == BZ_ENV_CV) return bz_knob_value(&BZ_KNOBS[SPX_PITCH_AMT], x);
    if (i == BZ_LEVEL) return bz_knob_value(&BZ_KNOBS[SPX_LEVEL], x);
    if (q->flags & STEP) {   /* equal zones: each option gets the same travel */
        const float n = q->max - q->min + 1.f, k = floorf((float)v * n / 128.f);
        return q->min + (k > n - 1.f ? n - 1.f : k);
    }
    if (q->flags & LOGP) return v == 127 ? q->max : q->min * powf(q->max / q->min, x);
    if (q->min < 0.f && q->max > 0.f)   /* bipolar (pan): 64 is the centre */
        return v <= 64 ? q->min * (float)(64 - v) / 64.f : q->max * (float)(v - 64) / 63.f;
    return v == 127 ? q->max : q->min + (q->max - q->min) * x;
}

static void midi(void *mem, const uint8_t *msg, uint32_t len)
{
    st_t *s = (st_t *)mem;
    if (len < 3 || (msg[0] & 0xF0) != 0xB0) return;
    for (uint32_t k = 0; k < sizeof CC_MAP / sizeof CC_MAP[0]; k++)
        if (CC_MAP[k].cc == msg[1]) {
            uint32_t i = CC_MAP[k].param;
            if (i == CC_RATE) i = s->p[BZ_MOD_SYNC] >= 1.f ? BZ_LFO_DIV : BZ_LFO_RATE;
            set_param(mem, i, cc_value(i, msg[2] & 127));
            return;
        }
}

static void pitch_bend(void *mem, float semitones) { ((st_t *)mem)->v->bend = semitones; }
static void tempo(void *mem, float bpm) { bz_tempo(((st_t *)mem)->v, bpm); }

/* ---- presets: the defaults, then BAZZLINE's eight factory sounds (src/factory.c) */
#define NUM_PRESETS (1 + BZ_NUM_FACTORY)
static const char *preset_name(uint32_t i)
{
    return i == 0 ? "init" : i < NUM_PRESETS ? BZ_FACTORY_NAMES[i - 1] : "";
}

static void load_preset(void *mem, uint32_t idx)
{
    if (idx >= NUM_PRESETS) return;
    float v[BZ_NP];
    for (uint32_t i = 0; i < BZ_NP; i++) v[i] = params[i].def;
    if (idx > 0)
        for (const bz_set_t *e = BZ_FACTORY[idx - 1]; e->sp != 255; e++) {
            const bz_knob_t *k = &BZ_KNOBS[e->sp];
            v[k->param] = bz_knob_value(k, e->v);
            if (k->kind == BZK_LFO) v[BZ_LFO_DIV] = bz_lfo_div(e->v);
        }
    for (uint32_t i = 0; i < BZ_NP; i++)
        if (i != BZ_ROUTE) set_param(mem, i, v[i]);   /* the routing is left alone */
}

/* ---- display */
static void param_str(void *mem, uint32_t i, float v, char *buf, uint32_t len)
{
    (void)mem;
    if (!buf || !len) return;
    if (i >= NPARAMS) { buf[0] = 0; return; }
    const amyx_dsp_param_t *q = &params[i];
    v = clampf(v, q->min, q->max);
    if (q->flags & STEP) {
        static const char *const *const labels[NPARAMS] = {
            [BZ_OSC_MODE] = L_OSC, [BZ_WAVE] = L_WAVE, [BZ_FM_RATIO] = L_RATIO, [BZ_SW_MODE] = L_SWMODE,
            [BZ_FMODEL] = L_FMODEL, [BZ_FMODE] = L_FMODE, [BZ_DRIVE_POS] = L_DPOS, [BZ_CURVE] = L_CURVE,
            [BZ_MOD_WAVE] = L_MWAVE, [BZ_MOD_DEST] = L_MDEST, [BZ_MOD_SYNC] = L_SYNC, [BZ_LFO_DIV] = L_DIV,
            [BZ_ROUTE] = L_ROUTE, [M_ACCENT] = L_ONOFF, [M_SLIDE] = L_ONOFF, [M_GATE] = L_ONOFF};
        snprintf(buf, len, "%s", labels[i][(int)floorf(v + 0.5f)]);
        return;
    }
    switch (i) {
    case M_ENV: snprintf(buf, len, "%.0f %%", (double)(v * 100.f)); return;
    case BZ_PAN:
        if (fabsf(v) < 0.5f) snprintf(buf, len, "C");
        else snprintf(buf, len, "%c%.0f", v < 0 ? 'L' : 'R', (double)fabsf(v));
        return;
    case BZ_LEVEL:
        if (v <= -60.f) snprintf(buf, len, "Off");
        else snprintf(buf, len, "%.1f dB", (double)v);
        return;
    case BZ_VCA_ENV:
        if (logf(v / 0.015f) / logf(330.f) <= 0.02f) { snprintf(buf, len, "Gate"); return; }
        break;
    default: break;
    }
    if (!strcmp(q->unit, "Hz")) {
        if (v >= 1000.f) snprintf(buf, len, "%.2f kHz", (double)(v * 1e-3f));
        else if (v >= 10.f) snprintf(buf, len, "%.0f Hz", (double)v);
        else snprintf(buf, len, "%.2f Hz", (double)v);
    } else if (!strcmp(q->unit, "s")) {
        if (v >= 1.f) snprintf(buf, len, "%.2f s", (double)v);
        else if (v >= 0.01f) snprintf(buf, len, "%.0f ms", (double)(v * 1e3f));
        else snprintf(buf, len, "%.1f ms", (double)(v * 1e3f));
    } else if (!strcmp(q->unit, "st")) {
        snprintf(buf, len, "%.1f st", (double)v);
    } else if (!strcmp(q->unit, "oct")) {
        snprintf(buf, len, "%.2f oct", (double)v);
    } else {
        snprintf(buf, len, "%.0f %%", (double)v);
    }
}

const amyx_dsp_plugin_t amyx_dsp_plugin_bazz_voice = {
    .api_version = AMYX_DSP_API_VERSION,
    .name = "bazz_voice",
    .description = "LXRXXL BAZZLINE bass voice (DB-01 style: VCO/FM/wave osc, sub, noise, BBD/unison swarm, "
                   "Polivoks/diode filter, accent sweep, slide); LXR02 Open licence (non-commercial)",
    .license = "LicenseRef-LXR02-Open",
    .version = (0u << 16) | (3u << 8) | 0u,   /* 0.3: env_cv in st, level in dB, monitors */
    .category = AMYX_DSP_CAT_OSC,
    .flags = AMYX_DSP_FLAG_NO_CV_IN,
    .num_params = NPARAMS,
    .params = params,
    .mem_req = mem_req,
    .init = init,
    .process = process,
    .reset = reset,
    .set_param = set_param,
    .param_str = param_str,
    .note_on = note_on,
    .note_off = note_off,
    .all_notes_off = all_notes_off,
    .pitch_bend = pitch_bend,
    .tempo = tempo,
    .midi = midi,
    .num_presets = NUM_PRESETS,
    .preset_name = preset_name,
    .load_preset = load_preset,
    .get_param = get_param,
    .bus_in = AMYX_DSP_BUS_NONE,   /* an oscillator */
    .bus_out = AMYX_DSP_BUS(AMYX_DSP_OUT_DAC_L) | AMYX_DSP_BUS(AMYX_DSP_OUT_DAC_R) |
               AMYX_DSP_BUS(AMYX_DSP_OUT_USB_IN_1) | AMYX_DSP_BUS(AMYX_DSP_OUT_USB_IN_2),
    .latency = 0,
    .is_silent = is_silent,
#if AMYX_DSP_API_VERSION >= 8
    .param_info = info,
#endif
};
