# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""Checks non-fatal LOG(...) / LOG_* calls for words that trigger RecompLauncher's Troubleshoot scanner."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
RUNTIME_SRC = ROOT / "runtime" / "src"

TRIGGER_RE = re.compile(r"\b(missing|not found|error|failed)\b", re.IGNORECASE)
LOG_MACRO_RE = re.compile(r"\b(LOG|LOG_SVC|LOG_IPC|LOG_GPU|LOG_DSP)\s*\(")
STRING_LIT_RE = re.compile(r'"((?:[^"\\]|\\.)*)"')

# Genuine non-fatal error logs outside the normal IE Recomp runtime path (built-in autobuild failure).
ALLOWED_ERROR_LOGS = {
    ("runtime/src/frontend/autobuild.cpp", "build: %s failed: %s"),
}


def strip_c_comments(source: str) -> str:
    """Strips // and /* */ comments while preserving string literals and line numbers."""
    out: list[str] = []
    i = 0
    n = len(source)
    while i < n:
        ch = source[i]
        if ch == '"':
            out.append(ch)
            i += 1
            while i < n:
                out.append(source[i])
                if source[i] == "\\" and i + 1 < n:
                    i += 1
                    out.append(source[i])
                elif source[i] == '"':
                    i += 1
                    break
                i += 1
        elif ch == "'" and i + 1 < n:
            out.append(ch)
            i += 1
            while i < n:
                out.append(source[i])
                if source[i] == "\\" and i + 1 < n:
                    i += 1
                    out.append(source[i])
                elif source[i] == "'":
                    i += 1
                    break
                i += 1
        elif source[i : i + 2] == "//":
            while i < n and source[i] != "\n":
                i += 1
        elif source[i : i + 2] == "/*":
            i += 2
            while i < n and source[i : i + 2] != "*/":
                if source[i] == "\n":
                    out.append("\n")
                i += 1
            i += 2
        else:
            out.append(ch)
            i += 1
    return "".join(out)


def find_log_trigger_offenders(source: str, rel_path: str) -> list[str]:
    """Scans all LOG/LOG_* macro calls using balanced parentheses and returns offending lines."""
    clean = strip_c_comments(source)
    offenders: list[str] = []
    for m in LOG_MACRO_RE.finditer(clean):
        start = m.end()
        depth = 1
        i = start
        in_str = False
        while i < len(clean) and depth > 0:
            c = clean[i]
            if in_str:
                if c == "\\":
                    i += 1
                elif c == '"':
                    in_str = False
            else:
                if c == '"':
                    in_str = True
                elif c == "(":
                    depth += 1
                elif c == ")":
                    depth -= 1
            i += 1
        args = clean[start : max(start, i - 1)]
        lits = " ".join(STRING_LIT_RE.findall(args))
        if not TRIGGER_RE.search(lits):
            continue
        if (rel_path, lits) in ALLOWED_ERROR_LOGS:
            continue
        line = clean[: m.start()].count("\n") + 1
        offenders.append(f"{rel_path}:{line}: {m.group(1)}({lits})")
    return offenders


class LogHygieneTest(unittest.TestCase):
    def test_no_troubleshoot_trigger_words_in_normal_logs(self):
        offenders: list[str] = []
        for path in sorted(RUNTIME_SRC.rglob("*")):
            if path.suffix not in {".cpp", ".c", ".h"}:
                continue
            rel = path.relative_to(ROOT).as_posix()
            text = path.read_text(encoding="utf-8", errors="replace")
            offenders.extend(find_log_trigger_offenders(text, rel))
        self.assertEqual(offenders, [], "Unexpected trigger words in LOG/LOG_*():\n" + "\n".join(offenders))

    def test_scanner_detects_multiline_and_trace_macros(self):
        sample = """
        // Comment mentioning missing / error / not found / failed must be ignored.
        LOG("audio: %u underruns (%.0f ms of silence)", a, b);
        LOG("multi "
            "line failed check %d", foo(1, 2));
        LOG_IPC("service not found: %s", name);
        LOG_GPU("shader error code %d", code);
        LOG_DSP("samples missing: %d", n);
        """
        hits = find_log_trigger_offenders(sample, "synthetic.cpp")
        self.assertEqual(len(hits), 4, f"Expected 4 hits, got: {hits}")
        self.assertTrue(any("LOG(" in h and "failed" in h for h in hits))
        self.assertTrue(any("LOG_IPC(" in h and "not found" in h for h in hits))
        self.assertTrue(any("LOG_GPU(" in h and "error" in h for h in hits))
        self.assertTrue(any("LOG_DSP(" in h and "missing" in h for h in hits))

    def test_sdl_fallback_and_assertions_do_not_leak_raw_errors(self):
        sdl_src = (RUNTIME_SRC / "frontend" / "sdl.cpp").read_text(encoding="utf-8")
        self.assertNotIn("SDL assertion:", sdl_src)
        self.assertIn("log_cfg::diagnostic || log_cfg::gpu", sdl_src)
        self.assertIn("audio: output unavailable; continuing silently", sdl_src)
        self.assertIn("created_gpu", sdl_src)
        gpu_src = (RUNTIME_SRC / "video" / "gpu" / "gpu.cpp").read_text(encoding="utf-8")
        self.assertIn("try_make_texture", gpu_src)
        self.assertIn("cleanup_init_resources", gpu_src)
        self.assertIn("texture allocation unavailable; falling back to software renderer", gpu_src)

    def test_frd_log_call_is_gated_behind_log_ipc(self):
        frd_src = strip_c_comments((RUNTIME_SRC / "hle" / "frd.cpp").read_text(encoding="utf-8"))
        m = re.search(r"void\s+log_call\s*\([^)]*\)\s*\{", frd_src)
        self.assertIsNotNone(m, "frd.cpp must define log_call()")
        start = m.end()
        depth = 1
        i = start
        while i < len(frd_src) and depth > 0:
            if frd_src[i] == "{":
                depth += 1
            elif frd_src[i] == "}":
                depth -= 1
            i += 1
        self.assertEqual(depth, 0, "frd.cpp log_call() must have balanced braces")
        body = frd_src[start : i - 1]
        self.assertIn("LOG_IPC(", body)
        self.assertIsNone(re.search(r"\bLOG\s*\(", body), "frd.cpp log_call() must not emit unconditional LOG()")


if __name__ == "__main__":
    unittest.main()
