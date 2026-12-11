# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""tools/check_audio.py: the checks on a run's WAV dump, on made-up sounds (no game data)."""
import math
import random
import struct
import sys
import tempfile
import unittest
import wave
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
sys.path.insert(0, str(ROOT / "tools"))
import check_audio  # noqa: E402

RATE = 32728

try:
    import numpy  # noqa: F401

    HAVE_NUMPY = True
except ImportError:
    HAVE_NUMPY = False


def music(seconds, seed=1):
    """A few notes with harmonics and a little noise: loud, spread over the spectrum, not a tone."""
    rng = random.Random(seed)
    notes = [220.0, 277.2, 329.6, 440.0, 392.0, 293.7]
    out = []
    for i in range(int(seconds * RATE)):
        t = i / RATE
        f = notes[int(t * 4) % len(notes)]
        v = sum(math.sin(2 * math.pi * f * h * t) / h for h in (1, 2, 3, 5))
        out.append(5000 * v + rng.uniform(-800, 800))
    return out


def write_wav(path, mono, channels=2):
    with wave.open(str(path), "wb") as w:
        w.setnchannels(channels)
        w.setsampwidth(2)
        w.setframerate(RATE)
        frames = b"".join(struct.pack("<" + "h" * channels, *([int(max(-32768, min(32767, v)))] * channels))
                          for v in mono)
        w.writeframes(frames)


class AudioTest(unittest.TestCase):
    def setUp(self):
        self.dir = tempfile.TemporaryDirectory()
        self.tmp = Path(self.dir.name)

    def tearDown(self):
        self.dir.cleanup()

    def load(self, mono, name="run.wav"):
        write_wav(self.tmp / name, mono)
        return check_audio.read_wav(str(self.tmp / name))

    def test_music_passes(self):
        rate, samples = self.load(music(3))
        self.assertEqual(rate, RATE)
        a = check_audio.analyse(rate, samples)
        self.assertAlmostEqual(a["seconds"], 3, places=2)
        self.assertLess(a["silent_share"], 0.05)
        self.assertGreater(a["centroid_hz"], 150)
        # 3 s of sound for 180 frames (3 s at 59.83 Hz)
        self.assertEqual(check_audio.problems(a, frames=180), [])

    def test_silence_fails(self):
        a = check_audio.analyse(*self.load([0.0] * RATE))
        self.assertEqual(check_audio.problems(a), ["the sound is silent from start to end"])

    def test_mostly_silent_fails(self):
        a = check_audio.analyse(*self.load([0.0] * (3 * RATE) + music(1)))
        self.assertTrue(any("silence" in p for p in check_audio.problems(a)))

    def test_bare_tone_fails(self):
        tone = [8000 * math.sin(2 * math.pi * 1000 * i / RATE) for i in range(2 * RATE)]
        a = check_audio.analyse(*self.load(tone))
        self.assertTrue(any("tone" in p for p in check_audio.problems(a)))

    def test_clipping_fails(self):
        a = check_audio.analyse(*self.load([40000 * math.sin(i / 7) for i in range(RATE)]))
        self.assertTrue(any("clipped" in p for p in check_audio.problems(a)))

    def test_length_against_frames(self):
        a = check_audio.analyse(*self.load(music(2)))
        self.assertEqual(check_audio.problems(a, frames=120), [])
        # 2 s of sound for a run of 600 frames (10 s): the DSP stopped early
        self.assertTrue(any("ratio" in p for p in check_audio.problems(a, frames=600)))

    def test_last_frame(self):
        (self.tmp / "h.txt").write_text("top 0 aa\nbottom 0 bb\ntop 300 cc\nbottom 300 dd\njunk\n")
        self.assertEqual(check_audio.last_frame(str(self.tmp / "h.txt")), 300)

    def test_fft(self):
        spec = check_audio.fft([math.cos(2 * math.pi * 4 * i / 64) for i in range(64)])
        self.assertEqual(max(range(32), key=lambda k: abs(spec[k])), 4)

    @unittest.skipUnless(HAVE_NUMPY, "numpy is not installed")
    def test_reference_finds_a_lost_lap(self):
        ref = music(12, seed=2)
        # the run starts 0.5 s in and loses one 1920-sample lap of the ring 6 s into the piece
        lost = 6 * RATE
        run = [0.0] * (RATE // 2) + ref[:lost] + ref[lost + 1920:]
        rows = check_audio.align(run, ref, RATE, 0.5)
        found = check_audio.jumps(rows)
        self.assertEqual(len(found), 1)
        self.assertEqual(found[0][1], -1920)
        self.assertEqual(check_audio.jumps(check_audio.align([0.0] * (RATE // 2) + ref, ref, RATE, 0.5)), [])


if __name__ == "__main__":
    unittest.main()
