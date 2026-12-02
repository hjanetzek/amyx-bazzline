#!/usr/bin/env python3
"""44.1 vs 48 kHz: does bazz_voice sound alike at both rates?

  tools/rate_check.py BUILD_DIR [OUT_DIR]

Part of amyx-bazzline (MIT). Needs numpy.
1. Every test/scripts/*.txt rendered by amyx-dsp offline at 44.1 and 48 kHz: 1/3-octave band levels
   (Welch, 31.5 Hz .. 16 kHz, bands within 60 dB of the loudest), RMS level and spectral centroid compared.
   Not a null test (different rates); the voice has no rate-dependent behaviour except where a sound
   depends on sample-domain detail (aliasing above ~10 kHz, the noise generator's bandwidth).
2. The filter's tuning near Nyquist: white noise (noise_lvl 100, the oscillator a sine at note 0) through
   each filter model at fixed cutoffs with resonance 85 %, held: the resonance peak's frequency at both
   rates (the 2x oversampled filter: Polivoks bilinear-prewarped, diode impulse-invariant per stage).
"""
import os
import subprocess
import sys

import numpy as np

ROOT = os.path.dirname(os.path.dirname(os.path.abspath(__file__)))


def wav_read(path):
    d = open(path, "rb").read()
    rate = int.from_bytes(d[24:28], "little")
    ch = int.from_bytes(d[22:24], "little")
    bits = int.from_bytes(d[34:36], "little")
    i = d.find(b"data")
    x = np.frombuffer(d[i + 8:], dtype=np.float32 if bits == 32 else np.int16).astype(np.float64)
    if bits != 32:
        x /= 32768.0
    return x.reshape(-1, ch).mean(axis=1), rate


def welch(x, rate, nfft=8192):
    w = np.hanning(nfft)
    segs = [x[i:i + nfft] * w for i in range(0, len(x) - nfft, nfft // 2)]
    p = np.mean([np.abs(np.fft.rfft(s)) ** 2 for s in segs], axis=0) / (rate * (w ** 2).sum())
    return np.fft.rfftfreq(nfft, 1.0 / rate), p


def bands(x, rate):
    f, p = welch(x, rate, rate)   # 1 Hz bins at either rate: the same band edges
    out = []
    for k in range(-17, 13):   # 1/3 octaves around 1 kHz: 20 Hz .. 16 kHz
        fc = 1000.0 * 2 ** (k / 3.0)
        m = (f >= fc * 2 ** (-1 / 6)) & (f < fc * 2 ** (1 / 6))
        out.append((fc, 10 * np.log10(p[m].sum() * (f[1] - f[0]) + 1e-30)))
    return out


def centroid(x, rate):
    f, p = welch(x, rate, rate)
    m = f < 16000
    return (f[m] * p[m]).sum() / p[m].sum()


def peak(x, rate, fc):
    """the resonance peak: the noise spectrum smoothed over 1/12 octave on a 1/48-octave grid; its height
    over the passband (the median below min(fc / 4, 2 kHz))"""
    f, p = welch(x, rate, rate // 4)
    g = 200.0 * 2 ** (np.arange(0, 48 * np.log2(20000 / 200.0)) / 48.0)
    s = np.array([p[(f >= c * 2 ** (-1 / 24)) & (f < c * 2 ** (1 / 24))].mean() for c in g])
    ref = np.median(s[g < min(fc / 4.0, 2000.0)])
    return g[np.argmax(s)], 10 * np.log10(s.max() / ref)


def render(dsp, out, rate, script=None, sets=(), sil=None, tail=1.5):
    args = [dsp, "offline", "-i", sil, "-o", out, "-p", "bazz_voice", "--rate", str(rate), "--tail", str(tail)]
    if script:
        args += ["--script", script]
    for s in sets:
        args += ["--set", s]
    subprocess.run(args, check=True, stdout=subprocess.DEVNULL, stderr=subprocess.DEVNULL)


def silence(path, rate, secs):
    import wave
    w = wave.open(path, "wb")
    w.setnchannels(2)
    w.setsampwidth(2)
    w.setframerate(rate)
    w.writeframes(b"\0" * 4 * int(rate * secs))
    w.close()


def main():
    b = os.path.abspath(sys.argv[1])
    o = sys.argv[2] if len(sys.argv) > 2 else os.path.join(b, "rates")
    dsp = os.path.join(b, "amyx", "dsp-host", "amyx-dsp")
    os.makedirs(o, exist_ok=True)
    sil = {r: os.path.join(o, "sil_%d.wav" % r) for r in (44100, 48000)}
    for r in sil:
        silence(sil[r], r, 0.01)
    sd = os.path.join(ROOT, "test", "scripts")
    print("%-14s %9s %9s %10s %8s %8s" % ("script", "max <5k", "mean <5k", "max >=5k", "RMS dB", "centr %"))
    worst = 0.0
    for s in sorted(os.listdir(sd)):
        n = s[:-4]
        res = {}
        for r in (44100, 48000):
            fn = os.path.join(o, "%s_%d.wav" % (n, r))
            render(dsp, fn, r, os.path.join(sd, s), sil=sil[r])
            res[r] = wav_read(fn)
        b1, b2 = bands(*res[44100]), bands(*res[48000])
        top = max(v for _, v in b1)
        d = [abs(v1 - v2) for (fc, v1), (_, v2) in zip(b1, b2) if v1 > top - 60 and fc < 5000]
        dh = [abs(v1 - v2) for (fc, v1), (_, v2) in zip(b1, b2) if v1 > top - 60 and fc >= 5000] or [0.0]
        rms = 20 * np.log10(np.sqrt((res[48000][0] ** 2).mean()) / np.sqrt((res[44100][0] ** 2).mean()))
        c = (centroid(*res[48000]) / centroid(*res[44100]) - 1) * 100
        worst = max(worst, max(d))
        print("%-14s %9.2f %9.2f %10.2f %+8.2f %+8.2f" % (n, max(d), np.mean(d), max(dh), rms, c))
    # the filter near Nyquist
    print("\nresonance peak (Hz) at 44.1 / 48 kHz, resonance 85 %, noise in:")
    print("%-9s %8s %12s %12s %8s" % ("filter", "cutoff", "44.1k (dB)", "48k (dB)", "cents"))
    base = ["0.osc_mode=2", "0.wave_pos=0", "0.noise_lvl=100", "0.resonance=85", "0.keytrack=0", "0.vcf_env=0",
            "0.acc_amt=0", "0.acc_sweep=0", "0.drive=0", "0.tone=20000", "0.vca_env=0.015", "0.level=50"]
    note = os.path.join(o, "hold.txt")
    open(note, "w").write("0 note 0 90 3.0\n")
    for fm, name in ((0, "polivoks"), (1, "diode")):
        for fc in (1000, 4000, 8000, 12000, 16000):
            pk = {}
            for r in (44100, 48000):
                fn = os.path.join(o, "f_%s_%d_%d.wav" % (name, fc, r))
                render(dsp, fn, r, note, base + ["0.fmodel=%d" % fm, "0.cutoff=%d" % fc], sil[r], tail=0)
                x, rate = wav_read(fn)
                pk[r] = peak(x[rate // 2:], rate, fc)
            if pk[44100][1] < 2 or pk[48000][1] < 2:
                print("%-9s %8d   no resonance peak (%.1f / %.1f dB)" % (name, fc, pk[44100][1], pk[48000][1]))
            else:
                print("%-9s %8d %7.0f %+4.1f %7.0f %+4.1f %+8.1f" % (name, fc, pk[44100][0], pk[44100][1], pk[48000][0],
                      pk[48000][1], 1200 * np.log2(pk[48000][0] / pk[44100][0])))
    print("\nworst band difference below 5 kHz over the scripts: %.2f dB (above: the wavetables' aliasing,"
          " which depends on the rate; those bands are 40-60 dB below the loudest)" % worst)


if __name__ == "__main__":
    main()
