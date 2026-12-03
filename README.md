# amyx-bazzline

One bass voice of [LXRXXL BAZZLINE](https://github.com/sunskiefer/LXRXXL-BAZZLINE) (eight
DB-01-style voices for the Akai MPC/Force) as an out-of-tree [amyx](https://github.com/hjanetzek/amyx)
DSP plugin, `bazz_voice`. The same source runs in the amyx firmware on the AMYboard (ESP32-S3), in
the Linux harness `amyx-dsp`, and as an LV2 plugin.

**Licence:** non-commercial. The voice is BAZZLINE's code (a derivative of the LXR02 Open-Source
software), so the plugin as a whole is governed by the LXR02 Open-Source licence: it may not be sold
or used commercially, and binaries built from modified sources must come with the complete source.
Our adapter code is MIT. Details, and which file is which: [LICENSE](LICENSE). The LV2 bundle's
`doap:license` points at that file (`AMYX_LV2_LICENSE_URI` in `plugins/plugins.cmake`).

## Layout

```
amyx/                  git submodule: https://github.com/hjanetzek/amyx (pinned)
plugins/               AMYX_EXTRA_PLUGIN_DIRS
  plugins.list         bazz_voice
  plugins.cmake        LV2 URI base https://github.com/hjanetzek/amyx-bazzline/dsp/, name prefix "BAZZ"
  bazz_voice/
    bazz_voice.c       the amyx adapter (MIT): descriptor, params, notes, presets
    bazz_dsp.c/.h      the port of BAZZLINE's src/voice.c (LXR02 Open)
    bazz_map.h         params <-> BAZZLINE's 0..1 knobs, factory sounds (LXR02 Open)
    bazz_tables.c/.h   compiles the vendored LXR wavetable.c, symbols renamed (LXR02 Open)
    bazz_fastmath.h    libm-free exp2/exp/sin/tan (MIT)
third_party/bazzline/  vendored BAZZLINE files, unmodified (+2 marked shims): see its README.md
tools/bazz_ref.c       reference renderer: BAZZLINE's original voice.c from the same scripts
tools/make_scripts.py  writes test/scripts/*.txt (the factory sounds playing the demo patterns)
tools/rate_check.py    44.1 vs 48 kHz comparison and the filter's tuning near Nyquist
tools/vendor_bazzline.sh   re-copy / diff the vendored files from a BAZZLINE checkout
test/validate.sh       reference validation (ctest bazz_validate)
test/lv2_bitexact.sh   LV2 bundle vs amyx-dsp, bit-exact (a case of amyx's ctest lv2_bitexact)
test/cc_test.cpp       the default MIDI CCs through amyx's slot host (ctest bazz_cc)
plugins/profiles/      the board cost profile (amyx-dsp profile writes here)
scripts/build_firmware.sh, scripts/esp_lint.sh   the board firmware / esp-lint in espressif/idf:v5.4.1
```

## Build and test

```
git submodule update --init
amyx/dsp/mi/fetch.sh               # optional: adds macro_osc/modal_res (and their lv2_bitexact cases)
cmake -B build -DCMAKE_BUILD_TYPE=Release && cmake --build build -j
ctest --test-dir build             # amyx's tests over bazz_voice, the reference validation, LV2 bit-exactness
build/amyx/dsp-host/amyx-dsp check bazz_voice --calib amyx/host/dsp-host/calib/esp32s3_32x4.txt
build/amyx/dsp-host/amyx-dsp offline -i in.wav -o out.wav -p bazz_voice:acid --script test/scripts/acid.txt
python3 tools/rate_check.py build  # needs numpy
ls build/lv2/bazz_voice.lv2        # LV2_PATH=$PWD/build/lv2 jalv https://github.com/hjanetzek/amyx-bazzline/dsp/bazz_voice
scripts/build_firmware.sh          # build/fw/amyx.bin with bazz_voice in the slot registry (docker)
scripts/esp_lint.sh                # = amyx/host/dsp-host/tools/esp_lint.sh --extra-dirs $PWD/plugins
```

Flashing the board (not done by any script here): `build/fw/flash_args` lists the images and offsets
(`cd build/fw && python -m esptool --chip esp32s3 write_flash @flash_args`), or merge them into one
image for offset 0 with `esptool merge_bin -o amyx-bazz-full.bin @flash_args`. On a running board,
`amyx-dsp profile bazz_voice --write` measures the plugin and updates
`plugins/profiles/esp32s3_<rate>_<block>x4.txt` (an out-of-tree plugin's profile goes to its own
dir's `profiles/` by default); the next firmware build compiles it into the admission table.

The top-level CMake adds `amyx/host` with `AMYX_EXTRA_PLUGIN_DIRS=plugins`; `-DAMYX_LV2_ONLY=ON`
builds only the LV2 bundles (amyx's default list: its own bundles plus every extra plugin). Without
this CMake: `cmake -S amyx/host -B build -DAMYX_EXTRA_PLUGIN_DIRS=$PWD/plugins
-DAMYX_LV2_BITEXACT_CASES=$PWD/test/lv2_bitexact.sh`, and in an ESP-IDF 5.4 shell
`cd amyx/firmware && idf.py -B build-x -DAMYX_EXTRA_PLUGIN_DIRS=$PWD/../../plugins build`.

## bazz_voice

Category osc: notes in, stereo out added to DAC L/R (`route` = DAC) or written to USB IN 1/2.
Signal path (BAZZLINE `voice.c`): OSC (VCO square/saw/triangle, FM, or a sine-tri-saw-square morph)
+ SUB (-1 oct square) + NOISE -> SWARM (BBD detune or 3-voice unison) -> DRIVE pre -> FILTER
(Polivoks 12 dB SVF or diode ladder, LP/BP, 2x oversampled) -> DRIVE post -> TONE -> VCA -> level,
pan; amp, filter and pitch envelopes, accent with the 303-style sweep, slide, and a modulator (tri,
saw, square, S&H, noise; free or tempo-synced) to pitch, cutoff, drive or wave/FM.

- **Notes** as BAZZLINE's MIDI input (`ui.c` `ui_midiNote`): a note over a held key slides
  (legato: no new envelopes, the pitch glides at `slide_time`; held keys are counted and the gate
  closes when none is left); velocity > 100 is an accent; the velocity also scales the VCA.
  `pitch_bend` shifts the oscillator, `tempo` clocks the synced modulator (default 120 BPM).
- **Presets:** `init` and BAZZLINE's eight factory sounds: acid, db01, reese, sub, fm_growl, 808,
  pluck, wave.
- **No** CV (`AMYX_DSP_FLAG_NO_CV_IN`), no latency, no allocation: `mem` holds the parameter
  values and the BBD line (4 KiB at 44.1/48 kHz; PSRAM on the board), `fast_mem` the voice
  (464 B). `is_silent` once the voice sleeps (~93 ms after its VCA reached zero, as BAZZLINE).

Parameters (display order; BAZZLINE's 37 sound knobs in natural units, LOG ones keep BAZZLINE's knob
taper exactly; LFO RATE is split into `lfo_rate` for Free and `lfo_div` for Tempo):

| group | params |
|---|---|
| Osc | `osc_mode` VCO/FM/Wave, `wave` Square/Saw/Triangle, `wave_pos` %, `fm_ratio` 0.25..8 (14 steps) |
| Osc Mix | `fm_lvl` %, `sub_lvl` %, `noise_lvl` % |
| Swarm | `sw_mode` BBD/Unison, `detune` %, `sw_rate` 0.05..6 Hz, `sw_mix` % |
| Filter | `fmodel` Polivoks/Diode, `fmode` BP/LP, `cutoff` 30..17644 Hz, `resonance` % |
| Filter Env | `vcf_env` 0..6 oct, `vcf_atk` 0.5 ms..1 s, `vcf_dec` 10 ms..3 s, `keytrack` % |
| Drive | `drive` %, `drive_pos` Pre/Post, `curve` Soft/Hard/Fold, `tone` 500..20000 Hz |
| Amp | `vca_atk` 0.5 ms..1 s, `vca_env` 15 ms..4.95 s (<= 16.84 ms, the bottom 2 % of the knob's log travel: Gate, the VCA follows the key), `level` -60..+1.94 dB (-60 = off; default -1.94 dB = BAZZLINE's 0.8), `pan` L100..R100 |
| Accent | `acc_amt` %, `acc_sweep` %, `slide_time` 5 ms..0.6 s |
| Pitch | `env_cv` 0..48 st (pitch envelope depth), `pitch_dec` 5 ms..1 s |
| Mod | `mod_wave` Triangle/Saw/Square/S&H/Noise, `mod_dest` Pitch/Cutoff/Drive/Wave/FM, `lfo_lvl` %, `mod_sync` Free/Tempo |
| Mod Rate | `lfo_rate` 0.05..38.8 Hz, `lfo_div` 4 bars..1/32 |
| Out | `route` DAC/USB IN (no LV2 port: the wrapper runs it on DAC) |
| Monitor (outputs) | `accent_on` (the sounding note is accented), `slide_on` (the sounding note was reached by a slide: from the legato note-on until its key is released or a non-legato note starts, like the DB-01's slide LED), `gate_on` (a key is held), `amp_env` 0..1 |
| Mon Filter (output) | `cutoff_now` Hz: the filter's cutoff this control step (knob + filter env + accent + keytrack + modulator), the knob while the voice sleeps |
| LV2 only | `bend_range` (semitones, default 2; added by the amyx LV2 wrapper, which scales MIDI pitch bend by it before `pitch_bend`) |

0.3 changed two units: `env_cv` is now semitones (was %, BAZZLINE's knob: st = 48 knob^2) and `level`
dB (was %: dB = 20 log10(1.25 knob^2)). CC 35/7 keep BAZZLINE's knob taper, the presets are the same
sounds; saved LV2 presets/state or board maps made with 0.2 values need converting (old % p: st =
48 (p/100)^2, dB = 20 log10(1.25 (p/100)^2)). The monitors are LV2 output ports `mon_<name>`.

What the port changed against `voice.c` (exhaustively listed at the top of `bazz_dsp.c`): the rate
from `init` instead of a hard-coded 44100, no doubles (32-bit LFO/swarm phases, the FM phase maths
in float/int32 with the same bits), coefficients computed on parameter change instead of per render
call, libm-free control-rate and FOLD maths, the 8-frame control grid carried across blocks (block-size
independent), flushed envelope tails, a 5 ms smoother on the cutoff, pitch bend.

### Default MIDI CCs

`bazz_voice` answers these CCs itself (`midi()`, any channel the host passes on). A CC goes through
`set_param`, so smoothing, coefficients and `get_param` are the same as for any parameter change.
Values cover the parameter's range: log parameters on their log curve, stepped ones in equal zones of
the 0..127 travel (e.g. `osc_mode`: 0-42 VCO, 43-84 FM, 85-127 Wave), `pan` centred at 64, `env_cv`
(CC 35) and `level` (CC 7) on BAZZLINE's knob taper (CC 7 at 0: level off). Unlisted
CCs are ignored.

| page | CC: param (8 per page) |
|---|---|
| 1 filter/accent | 0 `cutoff`, 32 `resonance`, 16 `vcf_env`, 17 `vcf_dec`, 18 `acc_amt`, 19 `drive`, 20 `slide_time`, 21 `sub_lvl` |
| 2 oscillator | 22 `osc_mode`, 23 `wave`, 24 `wave_pos`, 25 `fm_ratio`, 26 `fm_lvl`, 27 `noise_lvl`, 28 `detune`, 29 `sw_mix` |
| 3 envelopes | 30 `vcf_atk`, 31 `keytrack`, (32 `resonance`, as on page 1), 33 `vca_atk`, 34 `vca_env`, 35 `env_cv`, 36 `pitch_dec`, 37 `acc_sweep` |
| 4 mod/tone | 38 `mod_wave`, 39 `mod_dest`, 40 `lfo_lvl`, 41 LFO rate (`lfo_rate` when `mod_sync` = Free, `lfo_div` when Tempo), 42 `mod_sync`, 43 `sw_rate`, 44 `tone`, 45 `fmodel` |
| GM | 1 `lfo_lvl` (mod wheel), 7 `level`, 10 `pan`, 71 `resonance`, 74 `cutoff` |
| switches | 102 `sw_mode`, 103 `fmode`, 104 `curve`, 105 `drive_pos` |

- **Board maps win:** a `D M` map on the same CC takes precedence. The slot host doesn't forward a
  mapped CC to the plugin (the same in `amyx-dsp`).
- **CC 0 and 32** are normally Bank Select MSB/LSB. A keyboard that sends bank select with program
  changes will move `cutoff`/`resonance`; turn that off on the keyboard or map CC 0/32 elsewhere.
- **CC 120/123** (all sound/notes off) are handled by the host (`all_notes_off`). They never reach `midi()`.
- **LV2:** the wrapper forwards CCs from the MIDI input to `midi()` (test/lv2_bitexact.sh checks
  this bit-exactly). The host's control port for that parameter doesn't follow the change: the CC
  value holds until the port is moved, and then the port wins.
- `route` has no CC.

## Validation

- **Reference renders** (`test/validate.sh`): BAZZLINE's unmodified `voice.c` (via `tools/bazz_ref`)
  and `bazz_voice` in `amyx-dsp offline` play the same scripts (each factory sound on its demo
  pattern, plus band pass/S&H, unison morph, fold/noise and FM/wave patches): all 12 are
  **inaudible (null)** in `amyx-dsp diff` (residual -90 to -146 dBFS RMS).
- The default CCs: `test/cc_test.cpp` (ctest `bazz_cc`) drives them through amyx's slot host and checks
  `get_param`, the curves, the rate CC, map precedence, CC 123, and CC = set_param on the output.
- `amyx-dsp check bazz_voice` passes (14/14); amyx's ctest suite covers it (block size, is_silent, 48 kHz,
  lint); the LV2 bundle is bit-exact with `amyx-dsp` at 44.1/48 kHz for host periods 7..1024.
- 44.1 vs 48 kHz (`tools/rate_check.py`): bands below 5 kHz within 2 dB (mean <= 0.3 dB), level within
  0.15 dB; above 5 kHz the LXR wavetables' aliasing differs (bands 40-60 dB down). The filter's
  resonance peak lands within 25-50 cents at both rates from 4 to 16 kHz (the measurement's grid is
  25 cents; the Polivoks peak at 1 kHz is too broad, +5.5 dB, to place better than 150 cents).
- esp-lint: no soft-double and no libm in `process()`'s call graph; `__divsf3` (the waveshapers'
  and the Polivoks clip's divisions) remains. 12.5 KB code, 81 KB rodata. On the board the code runs
  from IRAM and the tables stay in flash .rodata (amyx >= dc7cb499 builds extra plugins `noflash_text`:
  a 75 KB table in internal RAM would take the heap the slots' fast_mem arena comes from).

## The amyx submodule

`amyx/` tracks https://github.com/hjanetzek/amyx (branch main) at the pinned commit, which has the
out-of-tree plugin hook (`AMYX_EXTRA_PLUGIN_DIRS`, `dsp/extra_plugins.cmake`). To develop against a
local amyx checkout instead: `git config submodule.amyx.url /path/to/amyx && git submodule sync`
(or replace `amyx/` with a symlink-free worktree of it).
