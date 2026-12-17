# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""Static regression tests for Clockwork legacy pruning, license notices, and CI action SHA pinning."""
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]

PRUNED_FILES = (
    "runtime/src/frontend/updater.cpp",
    "runtime/src/frontend/updater.h",
    "runtime/src/frontend/gamebanana.cpp",
    "runtime/src/frontend/gamebanana.h",
    "runtime/src/frontend/json.cpp",
    "runtime/src/frontend/json.h",
    "runtime/src/net/online.cpp",
    "runtime/src/net/online.h",
    "runtime/src/net/relay.cpp",
    "runtime/src/net/relay.h",
    "runtime/src/net/relay_main.cpp",
    "runtime/src/net/air.cpp",
    "runtime/src/net/air.h",
    "runtime/src/net/socket.h",
)

FORBIDDEN_RUNTIME_PATTERNS = (
    re.compile(r'#\s*include\s*["<](?:frontend/)?(?:updater|gamebanana|json)\.h[">]'),
    re.compile(r'#\s*include\s*["<]net/(?:online|relay|air|socket)\.h[">]'),
    re.compile(r'#\s*include\s*<(?:curl/curl|archive|archive_entry)\.h>'),
    re.compile(r"\b(?:updater|gamebanana|online)::", re.IGNORECASE),
    re.compile(r"\b(?:relay_serve|relay_list|clockwork-relay|youmakai)\b", re.IGNORECASE),
)

PINNED_THIRD_PARTY_ACTIONS = (
    "dtolnay/rust-toolchain@e3de266d830a87de7ef0d2a8fd0427848d6e58f1",
    "Swatinem/rust-cache@d1527c8f67ef9af357290475d4af4b0fab8f12e0",
)


def _strip_yaml_comment(line: str) -> str:
    """Strips an unquoted trailing YAML comment (# ...) from a single line."""
    in_single = False
    in_double = False
    i = 0
    while i < len(line):
        ch = line[i]
        if ch == "'" and not in_double:
            in_single = not in_single
        elif ch == '"' and not in_single:
            if not (in_double and i > 0 and line[i - 1] == "\\"):
                in_double = not in_double
        elif ch == "#" and not in_single and not in_double and (i == 0 or line[i - 1].isspace()):
            return line[:i]
        i += 1
    return line


def find_job_level_matrix_ifs(yaml_text: str) -> list[tuple[int, str, str]]:
    """Returns (line_no, job_id, expr) for every job-level `if:` referencing `matrix.`."""
    offenders: list[tuple[int, str, str]] = []
    lines = yaml_text.splitlines()
    in_jobs = False
    job_indent: int | None = None
    prop_indent: int | None = None
    current_job: str | None = None

    i = 0
    while i < len(lines):
        raw = lines[i]
        stripped = _strip_yaml_comment(raw).rstrip()
        if not stripped.strip():
            i += 1
            continue
        indent = len(stripped) - len(stripped.lstrip(" "))
        content = stripped[indent:]

        if indent == 0:
            in_jobs = bool(re.match(r"^jobs\s*:\s*$", content))
            job_indent = None
            prop_indent = None
            current_job = None
            i += 1
            continue

        if not in_jobs:
            i += 1
            continue

        if job_indent is None or indent <= job_indent:
            if job_indent is None:
                job_indent = indent
            if indent == job_indent:
                m_job = re.match(r"^([A-Za-z0-9_-]+)\s*:\s*$", content)
                current_job = m_job.group(1) if m_job else None
                prop_indent = None
            i += 1
            continue

        if current_job is None:
            i += 1
            continue

        if prop_indent is None:
            prop_indent = indent

        if indent == prop_indent:
            m_if = re.match(r"^if\s*:(.*)$", content)
            if m_if:
                start_line = i + 1
                parts = [m_if.group(1).strip()]
                j = i + 1
                while j < len(lines):
                    nxt_raw = lines[j]
                    nxt = _strip_yaml_comment(nxt_raw).rstrip()
                    if not nxt.strip():
                        j += 1
                        continue
                    nxt_indent = len(nxt) - len(nxt.lstrip(" "))
                    if nxt_indent <= prop_indent:
                        break
                    parts.append(nxt.strip())
                    j += 1
                expr = " ".join(p for p in parts if p)
                if re.search(r"\bmatrix\.", expr):
                    offenders.append((start_line, current_job, expr))
                i = j
                continue

        i += 1

    return offenders


class ClockworkPruneAndHardenTest(unittest.TestCase):
    def test_pruned_legacy_files_stay_absent(self):
        present = [rel for rel in PRUNED_FILES if (ROOT / rel).exists()]
        self.assertEqual(present, [], f"Pruned legacy files reappeared: {present}")

    def test_cmake_has_no_dead_targets_or_deps(self):
        cmake = (ROOT / "CMakeLists.txt").read_text(encoding="utf-8")
        for forbidden in (
            "clockwork-relay",
            "updater.cpp",
            "gamebanana.cpp",
            "json.cpp",
            "net/online.cpp",
            "net/relay.cpp",
            "net/air.cpp",
            "find_package(CURL",
            "find_package(LibArchive",
            "yw1|",
            "yw2|",
            "yw2bf|",
            "blasters|",
            "yw3|",
            "busters2|",
        ):
            self.assertNotIn(forbidden, cmake, f"Dead reference {forbidden!r} remains in CMakeLists.txt")
        self.assertIn('"ie3_eur|Inazuma Eleven 3', cmake)

    def test_games_header_targets_only_ie3(self):
        games_h = (ROOT / "runtime" / "src" / "frontend" / "games.h").read_text(encoding="utf-8")
        for forbidden in ('"yw1"', '"yw2"', '"blasters"', '"yw3"', '"busters2"', "Yo-kai Watch"):
            self.assertNotIn(forbidden, games_h, f"Dead entry {forbidden!r} remains in games.h")
        self.assertIn('"ie3"', games_h)
        self.assertIn('"ie3_eur"', games_h)

    def test_runtime_has_no_dead_legacy_references(self):
        offenders: list[str] = []
        for sub in ("runtime/src", "runtime/tests"):
            for path in sorted((ROOT / sub).rglob("*")):
                if path.suffix not in {".c", ".cpp", ".h"}:
                    continue
                rel = path.relative_to(ROOT).as_posix()
                text = path.read_text(encoding="utf-8", errors="replace")
                for pat in FORBIDDEN_RUNTIME_PATTERNS:
                    m = pat.search(text)
                    if m:
                        line = text[: m.start()].count("\n") + 1
                        offenders.append(f"{rel}:{line}: {m.group(0)}")
        self.assertEqual(offenders, [], "Dead legacy references found:\n" + "\n".join(offenders))

    def test_package_script_has_no_clockwork_relay(self):
        pkg_sh = (ROOT / "tools" / "package.sh").read_text(encoding="utf-8")
        self.assertNotIn("clockwork-relay", pkg_sh)

    def test_upstream_attributions_preserved(self):
        lic = (ROOT / "LICENSE").read_text(encoding="utf-8")
        self.assertIn("watchmakerers", lic)
        self.assertIn("NassCT", lic)
        third_party = (ROOT / "THIRD_PARTY.md").read_text(encoding="utf-8")
        for required in ("Clockwork", "Zakuro", "ctrnative", "Dear ImGui", "SDL3"):
            self.assertIn(required, third_party, f"Missing attribution for {required} in THIRD_PARTY.md")
        for removed in ("libcurl", "libarchive"):
            self.assertNotIn(removed, third_party, f"Removed dependency {removed} still listed in THIRD_PARTY.md")

    def test_workflows_pin_third_party_actions_by_sha(self):
        for wf_name in ("build.yml", "tests.yml"):
            text = (ROOT / ".github" / "workflows" / wf_name).read_text(encoding="utf-8")
            for pinned in PINNED_THIRD_PARTY_ACTIONS:
                self.assertIn(pinned, text, f"{wf_name} must pin {pinned}")
            # Ensure no unpinned third-party action tag remains (actions/* may stay on major tags).
            for m in re.finditer(r"uses:\s*([^\s#]+)", text):
                ref = m.group(1)
                if ref.startswith("actions/"):
                    continue
                self.assertRegex(
                    ref,
                    r"^[^@]+@[0-9a-f]{40}$",
                    f"{wf_name} has unpinned third-party action: {ref}",
                )

    def test_workflows_have_no_job_level_matrix_if(self):
        wf_dir = ROOT / ".github" / "workflows"
        wf_files = sorted(p for p in wf_dir.iterdir() if p.suffix in {".yml", ".yaml"})
        self.assertTrue(wf_files, "No GitHub Actions workflows found")
        offenders: list[str] = []
        for path in wf_files:
            text = path.read_text(encoding="utf-8")
            for line_no, job_id, expr in find_job_level_matrix_ifs(text):
                offenders.append(f"{path.name}:{line_no} (job {job_id}): {expr}")
        self.assertEqual(
            offenders,
            [],
            "GitHub Actions rejects `matrix.` inside a job-level `if:`:\n" + "\n".join(offenders),
        )
        # Ensure macOS remains isolated in a separate MACOS_KIT-gated job in build.yml.
        build_yml = (wf_dir / "build.yml").read_text(encoding="utf-8")
        self.assertIn("build-macos:", build_yml)
        self.assertIn("vars.MACOS_KIT == 'true'", build_yml)

    def test_job_level_matrix_if_scanner(self):
        sample = """
name: Sample
jobs:
  bad_single:
    strategy:
      matrix:
        os: [ubuntu-24.04, macos-latest]
    runs-on: ${{ matrix.os }}
    if: ${{ matrix.os != 'macos-latest' || vars.MACOS_KIT == 'true' }}
    steps:
      - run: echo hi
  bad_multi:
    runs-on: ${{ matrix.os }}
    if: >-
      ${{ matrix.os != 'macos-latest' }}
    steps:
      - run: echo hi
  good_step_if:
    runs-on: ${{ matrix.os }}
    if: ${{ vars.MACOS_KIT == 'true' }} # matrix.os in comment is ignored
    steps:
      - name: Conditional step
        if: matrix.os == 'ubuntu-24.04'
        run: echo ok
"""
        hits = find_job_level_matrix_ifs(sample)
        self.assertEqual([h[1] for h in hits], ["bad_single", "bad_multi"], f"Unexpected hits: {hits}")


if __name__ == "__main__":
    unittest.main()
