# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""The session logs keep the DS engine's formats (runtime/src/diag.cpp there), which the IE Recomp launcher's log
window, its bug reports and RecompLauncher's troubleshooting page read the same way for every game."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
SESSION = (ROOT / "runtime/src/frontend/session.cpp").read_text(encoding="utf-8")
SDL = (ROOT / "runtime/src/frontend/sdl.cpp").read_text(encoding="utf-8")
LOG = (ROOT / "runtime/src/log.cpp").read_text(encoding="utf-8")
DEV = (ROOT / "docs/development/DEVELOPMENT.md").read_text(encoding="utf-8")


class SessionLogFormats(unittest.TestCase):
    def test_paths_and_retention(self):
        for text in ('"sessions"', '"replays"', '"history.txt"', '".log"', '".txt"', '".sav"'):
            self.assertIn(text, SESSION)
        self.assertIn("constexpr size_t kKeptSessions = 20;", SESSION)
        self.assertIn('local_time("%Y-%m-%d_%H-%M-%S")', SESSION)
        self.assertIn('"%s  %s  %s\\n"', SESSION)  # history: <date time>  <session>  <text>

    def test_session_lines(self):
        for text in (
            '"start  "',
            '"end  %lluh%02llum%02llus  %llu frames  reason: %s  game saves: %d"',
            '"  savestates: %d saved, %d loaded"',
            '"  seconds with FPS drops: %d"',
            '"  hangs: %d"',
            '"  last screen: %s"',
            '"the game saved (%d this session)"',
            '"savestate saved to slot %d"',
            '"savestate loaded from slot %d (the input recording ends here)"',
            '"[watchdog] frames are coming again"',
        ):
            self.assertIn(text, SESSION)
        self.assertIn('"%7llu %s| "', LOG)  # the frame and the time before each line of the file

    def test_perf_and_audio_lines(self):
        self.assertIn('"[perf] %d frames took longer than %.1f ms in the last second (worst %.1f ms, frame %d)"', SDL)
        self.assertIn('"[audio] the sound ran out %d times in the last second (queue target %.0f ms)"', SDL)
        self.assertIn('"[audio] %u underruns (%.0f ms of silence), %u frames dropped, %u device events; queue target', SDL)

    def test_every_exit_names_its_reason(self):
        calls = re.findall(r"clean_shutdown\(([^;]*)\);", SDL)
        self.assertTrue(calls)
        for args in calls:
            self.assertIn(",", args, f"clean_shutdown({args}) without a reason")
        for reason in ("closed the window", "quit from the menu", "restarted from the menu", "terminated by signal",
                       "the game ended"):
            self.assertIn(f'"{reason}"', SDL)

    def test_documented(self):
        for var in ("NTR_REPLAY", "NTR_RECORD", "NTR_LOG_FILE", "NTR_LOG_MAX_BYTES", "logs/history.txt",
                    "logs/sessions/<session>.log", "logs/replays/<session>.txt"):
            self.assertIn(var, DEV)


if __name__ == "__main__":
    unittest.main()
