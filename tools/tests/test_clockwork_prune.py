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


if __name__ == "__main__":
    unittest.main()
