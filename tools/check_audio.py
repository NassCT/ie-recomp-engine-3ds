#!/usr/bin/env python3
# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""Checks the sound of a run from its WAV dump (roadmap 7.1). The machines that test the engine
have no sound card, so the runtime writes what it plays to a file:

  YW2_HEADLESS=1 YW2_DUMP_AUDIO=run.wav YW2_FRAME_HASHES=hashes.txt timeout 120 build/ie3_eur --play dump/ie3.3ds
  python3 tools/check_audio.py run.wav --hashes hashes.txt
  python3 tools/check_audio.py run.wav --reference title.wav --at 22.5    # needs numpy

It prints the level over time, the share of silence, the spectrum (energy per band, centroid),
and the length of the sound against the frames the run played, then fails if the sound is
silent, clipped, a bare tone, or much shorter or longer than the run.

With --reference (a WAV of the same piece, decoded from your own dump: never commit it), it
lines the run up with the reference in short windows, from --at seconds, and reports each jump:
a skip of 1920 samples is the game losing a lap of its sound ring.
"""
import argparse
import array
import cmath
import math
import sys
import wave

FPS = 59.83  # the 3DS screens' refresh rate
SILENCE_DBFS = -60.0
BANDS = [(0, 60), (60, 250), (250, 1000), (1000, 4000), (4000, 8000), (8000, 20000)]


def read_wav(path):
    """(rate, [mono samples as floats]): 16-bit PCM, channels averaged."""
    with wave.open(path, "rb") as w:
        if w.getsampwidth() != 2:
            raise ValueError(f"{path}: 16-bit PCM expected")
        rate, ch = w.getframerate(), w.getnchannels()
        raw = array.array("h", w.readframes(w.getnframes()))
    if sys.byteorder == "big":
        raw.byteswap()
    if ch == 1:
        return rate, [float(v) for v in raw]
    return rate, [sum(raw[i:i + ch]) / ch for i in range(0, len(raw) - ch + 1, ch)]


def dbfs(samples):
    if not samples:
        return -math.inf
    rms = math.sqrt(sum(v * v for v in samples) / len(samples))
    return 20 * math.log10(rms / 32768) if rms > 0 else -math.inf


def fft(x):
    """Radix-2 FFT of a list whose length is a power of two."""
    n = len(x)
    if n == 1:
        return [complex(x[0])]
    even, odd = fft(x[0::2]), fft(x[1::2])
    out = [0j] * n
    for k in range(n // 2):
        t = cmath.exp(-2j * math.pi * k / n) * odd[k]
        out[k], out[k + n // 2] = even[k] + t, even[k] - t
    return out


def spectrum(samples, rate, size=2048, windows=48):
    """Average power spectrum of up to `windows` Hann windows spread over the sound's loud parts."""
    starts = [i for i in range(0, len(samples) - size, size) if dbfs(samples[i:i + size]) > SILENCE_DBFS]
    if not starts:
        return [], []
    step = max(1, len(starts) // windows)
    hann = [0.5 - 0.5 * math.cos(2 * math.pi * i / (size - 1)) for i in range(size)]
    power = [0.0] * (size // 2)
    for s in starts[::step][:windows]:
        spec = fft([samples[s + i] * hann[i] for i in range(size)])
        for k in range(size // 2):
            power[k] += abs(spec[k]) ** 2
    freqs = [k * rate / size for k in range(size // 2)]
    return freqs, power


def analyse(rate, samples, block_s=0.1):
    """Levels and spectrum of a run's sound."""
    block = max(1, int(rate * block_s))
    levels = [dbfs(samples[i:i + block]) for i in range(0, len(samples), block)]
    loud = [lv for lv in levels if lv > SILENCE_DBFS]
    first = next((i * block_s for i, lv in enumerate(levels) if lv > SILENCE_DBFS), None)
    peak = max((abs(v) for v in samples), default=0.0)
    clipped = sum(1 for v in samples if abs(v) >= 32767)
    freqs, power = spectrum(samples, rate)
    total = sum(power) or 1.0
    bands = [sum(p for f, p in zip(freqs, power) if lo <= f < hi) / total for lo, hi in BANDS]
    centroid = sum(f * p for f, p in zip(freqs, power)) / total if power else 0.0
    # a bare tone puts nearly all its energy in a few bins
    top = sorted(power, reverse=True)[:8]
    tonal = sum(top) / total if power else 1.0
    return {
        "seconds": len(samples) / rate,
        "levels": levels,
        "block_s": block_s,
        "silent_share": 1 - len(loud) / len(levels) if levels else 1.0,
        "first_sound_s": first,
        "rms_dbfs": dbfs(samples),
        "loud_rms_dbfs": 10 * math.log10(sum(10 ** (lv / 10) for lv in loud) / len(loud)) if loud else -math.inf,
        "peak": peak,
        "clipped_share": clipped / len(samples) if samples else 0.0,
        "bands": bands,
        "centroid_hz": centroid,
        "tonal_share": tonal,
    }


def last_frame(hashes_path):
    frames = 0
    with open(hashes_path, encoding="utf-8") as f:
        for line in f:
            parts = line.split()
            if len(parts) == 3 and parts[0] in ("top", "bottom") and parts[1].isdigit():
                frames = max(frames, int(parts[1]))
    return frames


def problems(a, frames=None, max_silent=0.6, min_db=-45.0, length_ratio=(0.7, 1.6)):
    """What is wrong with a run's sound (empty when it sounds like a game)."""
    out = []
    if a["first_sound_s"] is None:
        return ["the sound is silent from start to end"]
    if a["silent_share"] > max_silent:
        out.append(f"{a['silent_share']:.0%} of the sound is silence (at most {max_silent:.0%})")
    if a["loud_rms_dbfs"] < min_db:
        out.append(f"the sound is too quiet ({a['loud_rms_dbfs']:.1f} dBFS, at least {min_db} dBFS)")
    if a["clipped_share"] > 0.001:
        out.append(f"{a['clipped_share']:.2%} of the samples are clipped")
    if a["tonal_share"] > 0.9:
        out.append("the sound is a bare tone, not music")
    if frames:
        # the run's frames span at least the game's time; the sound covers the run from the
        # DSP's start, and the game may draw frames a little slower than the screens refresh
        game_s = frames / FPS
        ratio = a["seconds"] / game_s
        if not length_ratio[0] <= ratio <= length_ratio[1]:
            out.append(f"{a['seconds']:.1f} s of sound for {frames} frames ({game_s:.1f} s): ratio {ratio:.2f}, "
                       f"expected {length_ratio[0]} to {length_ratio[1]}")
    return out


def align(run, ref, rate, at_s, window_s=2.0, search_s=0.5):
    """Lines `run` up with `ref` window by window from `at_s` (numpy): [(window, run time, correlation,
    drift in samples)]. A change in drift is a skip (negative) or a repeat (positive)."""
    import numpy as np

    g, f = np.asarray(run, dtype=float), np.asarray(ref, dtype=float)
    start, win, search = int(at_s * rate), int(window_s * rate), int(search_s * rate)
    rows, pos = [], start
    for k in range(len(f) // win):
        r = f[k * win:(k + 1) * win]
        lo = max(0, pos - search)
        seg = g[lo:pos + win + search]
        if len(seg) < win:
            break
        n = 1 << int(np.ceil(np.log2(len(seg) + win)))
        c = np.fft.irfft(np.fft.rfft(seg, n) * np.conj(np.fft.rfft(r, n)), n)[:len(seg) - win + 1]
        cs = np.concatenate([[0.0], np.cumsum(seg ** 2)])
        energy = np.sqrt(np.maximum(cs[win:] - cs[:-win], 0))[:len(c)]
        cn = c / (energy * np.linalg.norm(r) + 1e-9)
        i = int(np.argmax(cn))
        at = lo + i
        rows.append((k, at / rate, float(cn[i]), (at - start) - k * win))
        pos = at + win
    return rows


def jumps(rows, min_corr=0.9, tolerance=64):
    """The skips and repeats among well-matched windows: [(run time, samples)]."""
    out, last = [], None
    for _, t, corr, drift in rows:
        if corr < min_corr:
            continue
        if last is not None and abs(drift - last) > tolerance:
            out.append((t, drift - last))
        last = drift
    return out


def main(argv):
    ap = argparse.ArgumentParser(description=__doc__.split("\n\n")[0])
    ap.add_argument("wav")
    ap.add_argument("--hashes", help="the run's YW2_FRAME_HASHES file, for its number of frames")
    ap.add_argument("--frames", type=int, help="the run's number of frames")
    ap.add_argument("--reference", help="a WAV of the same piece, to find skips (numpy)")
    ap.add_argument("--at", type=float, default=0.0, help="where the piece starts in the run, in seconds")
    ap.add_argument("--max-silent", type=float, default=0.6)
    args = ap.parse_args(argv)

    rate, samples = read_wav(args.wav)
    a = analyse(rate, samples)
    frames = args.frames or (last_frame(args.hashes) if args.hashes else None)
    print(f"{a['seconds']:.1f} s at {rate} Hz; level {a['rms_dbfs']:.1f} dBFS ({a['loud_rms_dbfs']:.1f} when not silent), "
          f"peak {a['peak']:.0f}, silence {a['silent_share']:.0%}, first sound at {a['first_sound_s']} s")
    per = max(1, int(5 / a["block_s"]))
    lv = a["levels"]
    print("level every 5 s:", " ".join(
        f"{i * a['block_s']:.0f}:{10 * math.log10(sum(10 ** (x / 10) for x in lv[i:i + per]) / len(lv[i:i + per]) + 1e-30):.0f}"
        for i in range(0, len(lv), per)))
    print("spectrum:", ", ".join(f"{lo}-{hi} Hz {share:.0%}" for (lo, hi), share in zip(BANDS, a["bands"])),
          f"; centroid {a['centroid_hz']:.0f} Hz")
    if frames:
        print(f"frames: {frames} ({frames / FPS:.1f} s at {FPS} Hz)")
    found = problems(a, frames, args.max_silent)
    if args.reference:
        rrate, ref = read_wav(args.reference)
        if rrate != rate:
            found.append(f"the reference is at {rrate} Hz, the run at {rate} Hz")
        else:
            rows = align(samples, ref, rate, args.at)
            good = [r for r in rows if r[2] >= 0.9]
            print(f"reference: {len(good)} of {len(rows)} windows match (correlation 0.9 or more)")
            for t, d in jumps(rows):
                print(f"  {'skip' if d < 0 else 'repeat'} of {abs(d)} samples near {t:.1f} s")
            if len(good) < len(rows) * 0.75:
                found.append("the run does not follow the reference")
            if jumps(rows):
                found.append(f"{len(jumps(rows))} skips or repeats against the reference")
    for p in found:
        print("FAIL", p)
    if not found:
        print("ok")
    return 1 if found else 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
