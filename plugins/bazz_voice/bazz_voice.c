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
 * Tempo), plus route. */
#include <math.h>
#include <stdio.h>
#include <string.h>
#include "amyx_dsp.h"
#include "bazz_dsp.h"
#include "bazz_map.h"

#define STEP AMYX_DSP_PARAM_STEPPED
#define LOGP AMYX_DSP_PARAM_LOG

static const amyx_dsp_param_t params[BZ_NP] = {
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
    {"level", "%", 0, 100, 80, 0, "Amp"},
    {"pan", "%", -100, 100, 0, 0, "Amp"},
    {"acc_amt", "%", 0, 100, 50, 0, "Accent"},
    {"acc_sweep", "%", 0, 100, 35, 0, "Accent"},
    {"slide_time", "s", 0.005f, 0.6f, 0.021024437f, LOGP, "Accent"},
    {"env_cv", "%", 0, 100, 0, 0, "Pitch"},
    {"pitch_dec", "s", 0.005f, 1.0f, 0.024506371f, LOGP, "Pitch"},
    {"mod_wave", "", 0, 4, 0, STEP, "Mod"},
    {"mod_dest", "", 0, 3, 1, STEP, "Mod"},
    {"lfo_lvl", "%", 0, 100, 0, 0, "Mod"},
    {"mod_sync", "", 0, 1, 0, STEP, "Mod"},
    {"lfo_rate", "Hz", 0.05f, 38.802344f, 0.71602006f, LOGP, "Mod Rate"},
    {"lfo_div", "", 0, 9, 4, STEP, "Mod Rate"},
    {"route", "", 0, 1, 0, STEP, "Out"},
};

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

static float get_param(void *mem, uint32_t i) { return i < BZ_NP ? ((st_t *)mem)->p[i] : 0.f; }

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
    if (i >= BZ_NP) { buf[0] = 0; return; }
    const amyx_dsp_param_t *q = &params[i];
    v = clampf(v, q->min, q->max);
    if (q->flags & STEP) {
        static const char *const *const labels[BZ_NP] = {
            [BZ_OSC_MODE] = L_OSC, [BZ_WAVE] = L_WAVE, [BZ_FM_RATIO] = L_RATIO, [BZ_SW_MODE] = L_SWMODE,
            [BZ_FMODEL] = L_FMODEL, [BZ_FMODE] = L_FMODE, [BZ_DRIVE_POS] = L_DPOS, [BZ_CURVE] = L_CURVE,
            [BZ_MOD_WAVE] = L_MWAVE, [BZ_MOD_DEST] = L_MDEST, [BZ_MOD_SYNC] = L_SYNC, [BZ_LFO_DIV] = L_DIV,
            [BZ_ROUTE] = L_ROUTE};
        snprintf(buf, len, "%s", labels[i][(int)floorf(v + 0.5f)]);
        return;
    }
    switch (i) {
    case BZ_ENV_CV: snprintf(buf, len, "%.1f st", (double)(48.f * v * v * 1e-4f)); return;
    case BZ_PAN:
        if (fabsf(v) < 0.5f) snprintf(buf, len, "C");
        else snprintf(buf, len, "%c%.0f", v < 0 ? 'L' : 'R', (double)fabsf(v));
        return;
    case BZ_LEVEL:
        if (v <= 0.f) snprintf(buf, len, "-inf dB");
        else snprintf(buf, len, "%.1f dB", (double)(20.f * log10f(1.25f * v * v * 1e-4f)));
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
    .version = (0u << 16) | (1u << 8) | 0u,
    .category = AMYX_DSP_CAT_OSC,
    .flags = AMYX_DSP_FLAG_NO_CV_IN,
    .num_params = BZ_NP,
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
    .num_presets = NUM_PRESETS,
    .preset_name = preset_name,
    .load_preset = load_preset,
    .get_param = get_param,
    .bus_in = AMYX_DSP_BUS_NONE,   /* an oscillator */
    .bus_out = AMYX_DSP_BUS(AMYX_DSP_OUT_DAC_L) | AMYX_DSP_BUS(AMYX_DSP_OUT_DAC_R) |
               AMYX_DSP_BUS(AMYX_DSP_OUT_USB_IN_1) | AMYX_DSP_BUS(AMYX_DSP_OUT_USB_IN_2),
    .latency = 0,
    .is_silent = is_silent,
};
