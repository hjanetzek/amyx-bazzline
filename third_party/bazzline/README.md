# Vendored from LXRXXL BAZZLINE

Upstream: https://github.com/sunskiefer/LXRXXL-BAZZLINE at the commit in `VENDORED_COMMIT`
(Copyright 2026 L'Cronx; a derivative of the LXR02 Open-Source software). Licence: `LICENSE`
(the LXR02 Open-Source licence: non-commercial; redistributions of modified code must include the
complete source). The paths mirror upstream, so `tools/vendor_bazzline.sh` can re-copy and diff them.

Unmodified upstream files:

| file | used for |
|---|---|
| `LICENSE` | the licence of everything here and of the plugin built from it |
| `src/voice.c`, `src/bl.h`, `src/ids.h` | the reference renderer (`tools/bazz_ref.c`); `plugins/bazz_voice/bazz_dsp.c` is the port of `voice.c` |
| `src/factory.c`, `src/param_map.h`, `src/param_ids.h` | the reference renderer's factory sounds and defaults, and the selftest that checks `bazz_map.h` against them |
| `third_party/lxr02open/Core/DSPAudio/wavetable.c`, `.h` | the LXR's band-limited oscillator tables (Copyright 2013 Julian Schmidt, LXR licence), compiled into the plugin by `plugins/bazz_voice/bazz_tables.c` |
| `third_party/lxr02open/LICENSE`, `VENDORED_COMMIT` | BAZZLINE's own record of where the LXR02 Open files come from |

Added by amyx-bazzline (not upstream), marked as such in the file:

- `third_party/lxr02open/Core/DSPAudio/config.h`, `stm32f4xx.h`: two-line shims, so `wavetable.c`
  compiles without the STM32 firmware headers. They sit next to `wavetable.c`, so they are found
  first whatever include path a build uses (host, LV2, ESP-IDF).

Why vendored rather than fetched: the plugin's own sources are a modified copy of `voice.c` anyway
(so this repository must carry the complete source under the licence), the tables are needed by
every build including the firmware and CI, and the reference renders must use exactly the
upstream code the port was made from. It is ~300 KB, nearly all of it `wavetable.c`.
