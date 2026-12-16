# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""Checks non-fatal LOG(...) calls for words that trigger RecompLauncher's Troubleshoot scanner."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
RUNTIME_SRC = ROOT / "runtime" / "src"

TRIGGER_RE = re.compile(r"\b(missing|not found|error|failed)\b", re.IGNORECASE)
LOG_CALL_RE = re.compile(r"\bLOG\s*\(([^;]*?)\)\s*;")
STRING_LIT_RE = re.compile(r'"((?:[^"\\]|\\.)*)"')

# Genuine non-fatal error logs outside the normal IE Recomp runtime path (e.g. Clockwork's own
# autobuild failure or disabled Youmakai NASC login failure).
ALLOWED_ERROR_LOGS = {
    ("runtime/src/frontend/autobuild.cpp", "build: %s failed: %s"),
    ("runtime/src/net/online.cpp", "online: NASC login for %s failed: %s"),
}


class LogHygieneTest(unittest.TestCase):
    def test_no_troubleshoot_trigger_words_in_normal_logs(self):
        offenders = []
        for path in sorted(RUNTIME_SRC.rglob("*")):
            if path.suffix not in {".cpp", ".c", ".h"}:
                continue
            rel = path.relative_to(ROOT).as_posix()
            text = path.read_text(encoding="utf-8", errors="replace")
            for m in LOG_CALL_RE.finditer(text):
                lits = " ".join(STRING_LIT_RE.findall(m.group(1)))
                if not TRIGGER_RE.search(lits):
                    continue
                if (rel, lits) in ALLOWED_ERROR_LOGS:
                    continue
                line = text[:m.start()].count("\n") + 1
                offenders.append(f"{rel}:{line}: {lits}")
        self.assertEqual(offenders, [], "Unexpected trigger words in LOG():\n" + "\n".join(offenders))

    def test_sdl_fallback_and_assertions_do_not_leak_raw_errors(self):
        sdl_src = (RUNTIME_SRC / "frontend" / "sdl.cpp").read_text(encoding="utf-8")
        self.assertNotIn("SDL assertion:", sdl_src)
        self.assertIn("log_cfg::diagnostic || log_cfg::gpu", sdl_src)


if __name__ == "__main__":
    unittest.main()
