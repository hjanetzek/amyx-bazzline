/* bazz_ref.c -- reference renders with LXRXXL BAZZLINE's ORIGINAL voice (third_party/bazzline/src/voice.c,
 * unmodified, SR 44100) driven like one MIDI track (ui.c ui_midiNote), from the same script files that
 * `amyx-dsp offline --script` plays into bazz_voice. Plus a selftest of bazz_voice's tables against the
 * upstream sources.
 *
 * Part of amyx-bazzline (test tool; links BAZZLINE code: LXR02 Open-Source licence, see LICENSE).
 *
 *   bazz_ref render SCRIPT OUT.wav FRAMES [N]   render FRAMES frames (44.1 kHz, stereo float WAV),
 *                                                events applied at N-frame block starts (default 32),
 *                                                exactly like amyx-dsp's offline mode
 *   bazz_ref selftest                            table offsets, parameter names/defaults/options and the
 *                                                factory presets vs. the upstream sources
 *
 * Script lines (the amyx-dsp subset used here; times in seconds, '#' comments):
 *   T note N VEL LEN      T set SLOT.PARAM VALUE (bazz_voice units)      T preset SLOT K      T tempo BPM */
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include "bl.h"
#include "param_map.h"
#include "wavetable.h"
#include "amyx_dsp.h"
#include "bazz_map.h"
#include "bazz_dsp.h"

/* factory.c, verbatim (its SOUNDS table is static): stubs for what bl_factory() calls */
void bl_initProject(Project *p) { (void)p; }
void seq_stop(Bl *x) { (void)x; }
void fx_init(Fx *f) { (void)f; }
#include "factory.c"

extern const amyx_dsp_plugin_t amyx_dsp_plugin_bazz_voice;
#define PL amyx_dsp_plugin_bazz_voice

typedef struct { double t; int type; int a, b; float v; int order; } Ev;
enum { E_ON, E_OFF, E_SET, E_PRESET, E_TEMPO };

static Ev ev[100000];
static int nev;

static void add(double t, int type, int a, int b, float v)
{
    if (nev >= (int)(sizeof ev / sizeof ev[0])) { fprintf(stderr, "too many events\n"); exit(1); }
    ev[nev] = (Ev){t, type, a, b, v, nev};
    nev++;
}

static int cmp(const void *x, const void *y)
{
    const Ev *a = x, *b = y;   /* std::stable_sort by t */
    return a->t < b->t ? -1 : a->t > b->t ? 1 : a->order - b->order;
}

static int param_index(const char *name)
{
    uint32_t i;
    for (i = 0; i < PL.num_params; i++)
        if (!strcmp(PL.params[i].name, name)) return (int)i;
    return -1;
}

static void parse(const char *path)
{
    FILE *f = fopen(path, "r");
    char line[512];
    if (!f) { perror(path); exit(1); }
    while (fgets(line, sizeof line, f)) {
        char *h = strchr(line, '#'), cmd[32], a1[128];
        double t, len;
        int n, vel, k;
        float v;
        if (h) *h = 0;
        if (sscanf(line, "%lf %31s", &t, cmd) != 2) continue;
        if (!strcmp(cmd, "note") && sscanf(line, "%*f %*s %d %d %lf", &n, &vel, &len) == 3) {
            add(t, E_ON, n & 127, vel & 127, 0);
            add(t + len, E_OFF, n & 127, 0, 0);
        } else if (!strcmp(cmd, "set") && sscanf(line, "%*f %*s %127s %f", a1, &v) == 2) {
            char *d = strrchr(a1, '.'), buf[64];
            int p = d ? param_index(d + 1) : -1;
            if (p < 0) { fprintf(stderr, "%s: unknown param %s\n", path, a1); exit(1); }
            snprintf(buf, sizeof buf, "%f", (double)v);   /* amyx-dsp: std::to_string(float) */
            add(t, E_SET, p, 0, strtof(buf, NULL));
        } else if (!strcmp(cmd, "preset") && sscanf(line, "%*f %*s %127s %d", a1, &k) == 2) {
            add(t, E_PRESET, k, 0, 0);
        } else if (!strcmp(cmd, "tempo") && sscanf(line, "%*f %*s %f", &v) == 1) {
            add(t, E_TEMPO, 0, 0, v);
        } else {
            fprintf(stderr, "%s: unsupported line: %s", path, line);
            exit(1);
        }
    }
    fclose(f);
    qsort(ev, (size_t)nev, sizeof ev[0], cmp);
}

/* a bazz_voice parameter value -> the original voice's knob (what set_param would do: clamp, round) */
static void set_knob(Sound *s, int p, float v)
{
    const amyx_dsp_param_t *q = &PL.params[p];
    int sp;
    v = v < q->min ? q->min : v > q->max ? q->max : v;
    if (q->flags & AMYX_DSP_PARAM_STEPPED) v = floorf(v + 0.5f);
    if (p == BZ_ROUTE) return;
    if (p == BZ_LFO_DIV) { s->v[SP_LFO_RATE] = v / 9.f; return; }
    for (sp = 0; sp < SPX_COUNT; sp++)
        if (BZ_KNOBS[sp].param == p) { s->v[sp] = bz_value_knob(&BZ_KNOBS[sp], v); return; }
}

static void preset(Sound *s, int k)
{
    int i;
    for (i = 0; i < SP_COUNT; i++) s->v[i] = SOUND_DEFS[i].def;   /* init_sound() */
    if (k >= 1 && k <= NUM_TRACKS)
        for (i = 0; i < 24 && SOUNDS[k - 1][i].sp != 255; i++) s->v[SOUNDS[k - 1][i].sp] = SOUNDS[k - 1][i].v;
}

static void wav_write(const char *path, const float *l, const float *r, long frames, int rate)
{
    FILE *f = fopen(path, "wb");
    const uint32_t data = (uint32_t)frames * 8u;
    const uint32_t hdr[] = {0x46464952, 36 + data, 0x45564157, 0x20746d66, 16, 0x00020003, (uint32_t)rate,
                            (uint32_t)rate * 8u, 0x00200008, 0x61746164, data};
    long i;
    if (!f) { perror(path); exit(1); }
    fwrite(hdr, 4, 11, f);
    for (i = 0; i < frames; i++) { fwrite(&l[i], 4, 1, f); fwrite(&r[i], 4, 1, f); }
    fclose(f);
}

static int render(const char *script, const char *out, long frames, int n)
{
    static Voice v;
    Sound s;
    float bpm = 120.f;
    int held = 0, next = 0;
    long pos;
    float *L = calloc((size_t)frames + 64, sizeof(float)), *R = calloc((size_t)frames + 64, sizeof(float));
    parse(script);
    voice_init(&v);
    preset(&s, 0);
    for (pos = 0; pos < frames; pos += n) {
        const int m = frames - pos < n ? (int)(frames - pos) : n;
        const double now = (double)pos / SR;
        while (next < nev && ev[next].t <= now + 1e-9) {
            const Ev *e = &ev[next++];
            switch (e->type) {
            case E_ON: {   /* ui.c ui_midiNote */
                const int slide = held > 0;
                if (held < 255) held++;
                voice_noteOn(&v, &s, (float)e->a, e->b / 127.f, e->b > 100, slide, 1, 1);
                break;
            }
            case E_OFF:
                if (held) held--;
                if (!held) voice_noteOff(&v);
                break;
            case E_SET: set_knob(&s, e->a, e->v); break;
            case E_PRESET: preset(&s, e->a); break;
            case E_TEMPO: bpm = e->v; break;
            }
        }
        voice_render(&v, &s, bpm, L + pos, R + pos, m);
    }
    wav_write(out, L, R, frames, (int)SR);
    free(L);
    free(R);
    return 0;
}

/* ---- selftest */
static int fails;
#define CHECK(c, ...) do { if (!(c)) { fails++; printf("FAIL: "); printf(__VA_ARGS__); printf("\n"); } } while (0)

static int selftest(void)
{
    /* 1. the table offsets: voice.c's find_offsets(), verbatim */
    {
#define TWO_PI_ 6.283185307f
        const int16_t *tabs[3] = {recTable[0], sawTable[0], triTable[0]};
        int w, i;
        double ref, re = 0, im = 0;
        for (i = 0; i < TABLESIZE; i++) { re += sine_table[i] * cos(TWO_PI_ * i / TABLESIZE); im += sine_table[i] * sin(TWO_PI_ * i / TABLESIZE); }
        ref = atan2(im, re);
        for (w = 0; w < 3; w++) {
            double f;
            re = im = 0;
            for (i = 0; i < 1024; i++) { re += tabs[w][i] * cos(TWO_PI_ * i / 1024.0); im += tabs[w][i] * sin(TWO_PI_ * i / 1024.0); }
            f = (atan2(im, re) - ref) / TWO_PI_;
            f -= floor(f);
            CHECK((uint32_t)(f * 4294967296.0) == bazz_wave_offset[w], "wave offset %d: %08x vs %08x", w,
                  (uint32_t)(f * 4294967296.0), bazz_wave_offset[w]);
        }
    }
    /* 2. every sound knob: the same key, default and options as gen_params.py */
    {
        int sp;
        CHECK(SP_COUNT == SPX_COUNT, "SP_COUNT %d vs %d", SP_COUNT, SPX_COUNT);
        for (sp = 0; sp < SP_COUNT; sp++) {
            const bz_knob_t *k = &BZ_KNOBS[sp];
            const amyx_dsp_param_t *q = &PL.params[k->param];
            const float want = bz_knob_value(k, SOUND_DEFS[sp].def);
            CHECK(!strcmp(q->name, SOUND_DEFS[sp].key), "sp %d: name %s vs %s", sp, q->name, SOUND_DEFS[sp].key);
            CHECK(k->def == SOUND_DEFS[sp].def, "sp %d (%s): knob default %g vs %g", sp, q->name, (double)k->def,
                  (double)SOUND_DEFS[sp].def);
            CHECK(fabsf(q->def - want) <= 1e-5f * fmaxf(1.f, fabsf(want)), "sp %d (%s): def %.9g vs %.9g", sp, q->name,
                  (double)q->def, (double)want);
            if (SOUND_DEFS[sp].nopts)
                CHECK(q->max + 1.f == (float)SOUND_DEFS[sp].nopts && (q->flags & AMYX_DSP_PARAM_STEPPED),
                      "sp %d (%s): %d options vs max %g", sp, q->name, SOUND_DEFS[sp].nopts, (double)q->max);
            if (k->kind == BZK_EXP || k->kind == BZK_LFO) {
                /* LOG params: min..max = the knob's 0..1 (vca_env's top is 4.95 s, pitch_dec 1 s, ...) */
                CHECK(fabsf(q->min - bz_knob_value(k, 0)) <= 1e-6f * q->min, "sp %d (%s): min", sp, q->name);
                CHECK(fabsf(q->max - bz_knob_value(k, 1)) <= 1e-5f * q->max, "sp %d (%s): max %.9g vs %.9g", sp,
                      q->name, (double)q->max, (double)bz_knob_value(k, 1));
            }
        }
        CHECK(PL.params[BZ_LFO_DIV].def == bz_lfo_div(SOUND_DEFS[SP_LFO_RATE].def), "lfo_div default");
    }
    /* 3. the factory presets: bazz_map.h's copy vs factory.c */
    {
        int t, i;
        for (t = 0; t < NUM_TRACKS; t++)
            for (i = 0; i < 24; i++) {
                CHECK(BZ_FACTORY[t][i].sp == SOUNDS[t][i].sp && BZ_FACTORY[t][i].v == SOUNDS[t][i].v,
                      "factory sound %d entry %d", t + 1, i);
                if (SOUNDS[t][i].sp == 255) break;
            }
    }
    printf("selftest: %s (%d failures)\n", fails ? "FAIL" : "ok", fails);
    return fails ? 1 : 0;
}

int main(int argc, char **argv)
{
    if (argc >= 5 && !strcmp(argv[1], "render"))
        return render(argv[2], argv[3], atol(argv[4]), argc > 5 ? atoi(argv[5]) : 32);
    if (argc >= 2 && !strcmp(argv[1], "selftest")) return selftest();
    fprintf(stderr, "usage: bazz_ref render SCRIPT OUT.wav FRAMES [N] | bazz_ref selftest\n");
    return 2;
}
