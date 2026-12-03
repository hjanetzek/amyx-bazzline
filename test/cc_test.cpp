// cc_test.cpp -- bazz_voice's default MIDI CCs and its monitor params through amyx's slot host (the harness's MIDI dispatch:
// the same path as amyx-dsp offline/realtime): CC -> param value via get_param, LOG/stepped/bipolar
// curves, the rate CC following mod_sync, host maps taking precedence, CC 123, unlisted CCs ignored,
// and a CC reaching the sound (output differs, the same as set_param).
// SPDX-License-Identifier: MIT
#include <cmath>
#include <cstdio>
#include <cstring>
#include <vector>
#include "amyx_dsp.h"
#include "slot_host.hpp"

extern "C" const amyx_dsp_plugin_t amyx_dsp_plugin_bazz_voice;
static const amyx_dsp_plugin_t *P = &amyx_dsp_plugin_bazz_voice;
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL %d: ", __LINE__); printf(__VA_ARGS__); printf("\n"); } } while (0)

static int idx(const char *n)
{
    for (uint32_t i = 0; i < P->num_params; i++)
        if (!strcmp(P->params[i].name, n)) return (int)i;
    printf("no param %s\n", n);
    return 0;
}

struct Rig {
    amyx_dsp::SlotHost h;
    int s;
    std::vector<float> in, o[AMYX_DSP_NUM_OUT];
    const float *ip[AMYX_DSP_NUM_IN];
    float *op[AMYX_DSP_NUM_OUT];
    explicit Rig(float sr) : h(sr, 32), in(32, 0.0f)
    {
        s = h.add(P);
        for (auto &x : ip) x = in.data();
        for (int k = 0; k < AMYX_DSP_NUM_OUT; k++) { o[k].assign(32, 0.0f); op[k] = o[k].data(); }
    }
    double block()   // one block; returns its energy on DAC L
    {
        for (int k = 0; k < AMYX_DSP_NUM_OUT; k++) std::fill(o[k].begin(), o[k].end(), 0.0f);
        h.process_block(ip, op, 32);
        double e = 0;
        for (float v : o[0]) e += (double)v * v;
        return e;
    }
    void cc(int num, int val, int ch = 0)
    {
        const uint8_t m[3] = {(uint8_t)(0xB0 | ch), (uint8_t)num, (uint8_t)val};
        h.post_midi(m, 3);
        block();   // events apply at the block boundary
    }
    float get(const char *n) { return P->get_param(h.slot((size_t)s).mem, (uint32_t)idx(n)); }
};

static bool near(float a, float b) { return fabsf(a - b) <= 1e-4f * fmaxf(1.0f, fabsf(b)); }

int main()
{
    for (float sr : {44100.0f, 48000.0f}) {
        Rig r(sr);
        // page 1, ends and middles
        r.cc(0, 0);   CHECK(near(r.get("cutoff"), 30.0f), "cutoff@0 %g", (double)r.get("cutoff"));
        r.cc(0, 127); CHECK(near(r.get("cutoff"), 17644.007f), "cutoff@127 %g", (double)r.get("cutoff"));
        r.cc(0, 64);  CHECK(near(r.get("cutoff"), 30.0f * powf(17644.007f / 30.0f, 64.0f / 127.0f)), "cutoff log %g",
                            (double)r.get("cutoff"));
        r.cc(32, 127); CHECK(near(r.get("resonance"), 100.0f), "resonance %g", (double)r.get("resonance"));
        r.cc(16, 127); CHECK(near(r.get("vcf_env"), 6.0f), "vcf_env");
        r.cc(17, 0);   CHECK(near(r.get("vcf_dec"), 0.01f), "vcf_dec");
        r.cc(18, 0);   CHECK(near(r.get("acc_amt"), 0.0f), "acc_amt");
        r.cc(19, 127); CHECK(near(r.get("drive"), 100.0f), "drive");
        r.cc(20, 127); CHECK(near(r.get("slide_time"), 0.6f), "slide_time");
        r.cc(21, 32);  CHECK(near(r.get("sub_lvl"), 100.0f * 32.0f / 127.0f), "sub_lvl %g", (double)r.get("sub_lvl"));
        // stepped: equal zones
        r.cc(22, 0);   CHECK(r.get("osc_mode") == 0.0f, "osc_mode@0");
        r.cc(22, 42);  CHECK(r.get("osc_mode") == 0.0f, "osc_mode@42 %g", (double)r.get("osc_mode"));
        r.cc(22, 43);  CHECK(r.get("osc_mode") == 1.0f, "osc_mode@43 %g", (double)r.get("osc_mode"));
        r.cc(22, 127); CHECK(r.get("osc_mode") == 2.0f, "osc_mode@127");
        r.cc(25, 127); CHECK(r.get("fm_ratio") == 13.0f, "fm_ratio@127");
        r.cc(45, 64);  CHECK(r.get("fmodel") == 1.0f, "fmodel@64");
        r.cc(45, 63);  CHECK(r.get("fmodel") == 0.0f, "fmodel@63");
        // bipolar pan, GM CCs
        r.cc(10, 64);  CHECK(r.get("pan") == 0.0f, "pan@64 %g", (double)r.get("pan"));
        r.cc(10, 0);   CHECK(r.get("pan") == -100.0f, "pan@0");
        r.cc(10, 127); CHECK(r.get("pan") == 100.0f, "pan@127");
        r.cc(7, 127);  CHECK(near(r.get("level"), 1.9382f), "level@127 %g", (double)r.get("level"));
        r.cc(7, 0);    CHECK(r.get("level") == -60.0f, "level@0 (off) %g", (double)r.get("level"));
        r.cc(7, 102);  CHECK(near(r.get("level"), 20.0f * log10f(1.25f * (102.0f / 127.0f) * (102.0f / 127.0f))),
                             "level taper %g", (double)r.get("level"));
        r.cc(35, 127); CHECK(near(r.get("env_cv"), 48.0f), "env_cv@127");
        r.cc(35, 64);  CHECK(near(r.get("env_cv"), 48.0f * (64.0f / 127.0f) * (64.0f / 127.0f)), "env_cv taper %g",
                             (double)r.get("env_cv"));
        r.cc(74, 0);   CHECK(near(r.get("cutoff"), 30.0f), "cc74");
        r.cc(1, 127);  CHECK(near(r.get("lfo_lvl"), 100.0f), "mod wheel");
        // the rate CC follows mod_sync
        r.cc(42, 0);   r.cc(41, 127);
        CHECK(near(r.get("lfo_rate"), 38.802344f) && r.get("lfo_div") == 4.0f, "rate free %g %g",
              (double)r.get("lfo_rate"), (double)r.get("lfo_div"));
        r.cc(42, 127); r.cc(41, 0);
        CHECK(r.get("mod_sync") == 1.0f && r.get("lfo_div") == 0.0f && near(r.get("lfo_rate"), 38.802344f), "rate tempo");
        // any channel; unlisted CCs change nothing
        std::vector<float> before;
        for (uint32_t i = 0; i < P->num_params; i++) before.push_back(P->get_param(r.h.slot(0).mem, i));
        for (int c : {2, 3, 4, 5, 6, 8, 9, 11, 46, 64, 100, 119, 121, 127}) r.cc(c, 99, 5);
        bool same = true;
        for (uint32_t i = 0; i < P->num_params; i++) same &= before[i] == P->get_param(r.h.slot(0).mem, i);
        CHECK(same, "an unlisted CC changed a param");
        r.cc(19, 0, 15);  CHECK(r.get("drive") == 0.0f, "channel 16");
        // a host map on the CC takes precedence (not forwarded to midi())
        amyx_dsp::CcMap mp{};
        mp.cc = 19; mp.slot = 0; mp.param = (uint32_t)idx("resonance"); mp.lo = 0; mp.hi = 100;
        r.h.cc_maps.push_back(mp);
        r.cc(19, 127);
        CHECK(r.get("drive") == 0.0f && near(r.get("resonance"), 100.0f), "mapped CC forwarded: drive %g",
              (double)r.get("drive"));
        r.h.cc_maps.clear();
        // CC 123: all notes off (the host's all_notes_off): the voice releases and sleeps
        r.cc(34, 0);   // vca_env 15 ms: Gate (organ VCA)
        const uint8_t on[3] = {0x90, 48, 100};
        r.h.post_midi(on, 3);
        double e = 0;
        for (int b = 0; b < 20; b++) e += r.block();
        CHECK(e > 0, "note silent");
        r.cc(123, 0);
        for (int b = 0; b < 400; b++) r.block();
        CHECK(P->is_silent(r.h.slot(0).mem, 32), "CC 123 didn't release the voice");
        // a CC is the same as set_param: output identical
        Rig a(sr), b(sr);
        a.h.post_midi(on, 3); b.h.post_midi(on, 3);
        a.cc(0, 90);
        // (queued after the note like the CC: the voice is active, so the cutoff glides through its smoother)
        b.h.post_param(b.s, (uint32_t)idx("cutoff"), 30.0f * powf(17644.007f / 30.0f, 90.0f / 127.0f));
        b.block();
        bool eq = true;
        for (int k = 0; k < 200; k++) {
            a.block(); b.block();
            eq &= a.o[0] == b.o[0];
        }
        CHECK(eq, "CC vs set_param output differs");
    }
    // monitors (output params): accent, slide, gate, amp env, the live cutoff
    {
        Rig m(44100.0f);
        auto note = [&](int on, int n, int vel) { const uint8_t e[3] = {(uint8_t)(on ? 0x90 : 0x80), (uint8_t)n, (uint8_t)vel}; m.h.post_midi(e, 3); };
        CHECK(m.get("gate_on") == 0 && m.get("amp_env") == 0 && near(m.get("cutoff_now"), m.get("cutoff")), "idle monitors");
        note(1, 36, 127);
        for (int b = 0; b < 4; b++) m.block();
        CHECK(m.get("gate_on") == 1 && m.get("accent_on") == 1 && m.get("slide_on") == 0, "accented note");
        CHECK(m.get("amp_env") > 0.5f, "amp_env %g", (double)m.get("amp_env"));
        CHECK(m.get("cutoff_now") > 2.0f * m.get("cutoff"), "cutoff_now %g vs knob %g (filter env + accent)",
              (double)m.get("cutoff_now"), (double)m.get("cutoff"));
        note(1, 48, 90);   // over the held key: a slide, not accented (the accent stays: legato)
        m.block();
        CHECK(m.get("slide_on") == 1, "slide_on");
        for (int b = 0; b < 600; b++) m.block();   // the glide is long over (~0.2 s at slide_time 21 ms) ...
        CHECK(m.get("slide_on") == 1, "slide_on must stay high while the slid note sounds");
        float c1 = m.get("cutoff_now");
        for (int b = 0; b < 200; b++) m.block();
        CHECK(m.get("cutoff_now") < c1, "cutoff_now follows the decaying env (%g -> %g)", (double)c1, (double)m.get("cutoff_now"));
        note(0, 36, 0);   // the first key up: the slid note (48) still held
        m.block();
        CHECK(m.get("slide_on") == 1 && m.get("gate_on") == 1, "slide_on with the slid key held");
        note(0, 48, 0);
        m.block();
        CHECK(m.get("gate_on") == 0 && m.get("slide_on") == 0, "gate/slide after release");
        note(1, 40, 90); note(1, 43, 90);   // a slide, then a non-legato note clears it
        m.block();
        CHECK(m.get("slide_on") == 1, "slide_on (second slide)");
        note(0, 40, 0); note(0, 43, 0); note(1, 45, 90);
        m.block();
        CHECK(m.get("slide_on") == 0 && m.get("gate_on") == 1, "a non-legato note clears slide_on");
        note(0, 45, 0);
        m.block();
        const uint32_t mi = (uint32_t)idx("gate_on");
        P->set_param(m.h.slot(0).mem, mi, 1.0f);   // outputs ignore set_param
        CHECK(m.get("gate_on") == 0, "set_param on an output param");
        char buf[32];
        P->param_str(m.h.slot(0).mem, (uint32_t)idx("accent_on"), 1.0f, buf, sizeof buf);
        CHECK(!strcmp(buf, "On"), "param_str accent_on '%s'", buf);
        P->param_str(m.h.slot(0).mem, (uint32_t)idx("level"), -60.0f, buf, sizeof buf);
        CHECK(!strcmp(buf, "Off"), "param_str level -60 '%s'", buf);
    }
    printf("cc_test: %s (%d failures)\n", fails ? "FAIL" : "ok", fails);
    return fails ? 1 : 0;
}
