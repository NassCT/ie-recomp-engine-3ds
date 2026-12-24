# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
"""Static checks for GitHub Actions CI hardening, 6-language README parity, and 3DS documentation hygiene."""
from __future__ import annotations

import base64
import json
import re
import unittest
from pathlib import Path

ROOT = Path(__file__).resolve().parents[2]
WORKFLOWS_DIR = ROOT / ".github" / "workflows"
DOCS_DIR = ROOT / "docs"

try:
    import yaml  # type: ignore[import-not-found]
except ImportError:
    yaml = None


# ---------------------------------------------------------------------------
# Pure-stdlib workflow parser (works on CI runners without PyYAML)

def _strip_comment(line: str) -> str:
    in_single = False
    in_double = False
    for idx, ch in enumerate(line):
        if ch == "'" and not in_double:
            in_single = not in_single
        elif ch == '"' and not in_single:
            if not (in_double and idx > 0 and line[idx - 1] == "\\"):
                in_double = not in_double
        elif ch == "#" and not in_single and not in_double:
            if idx == 0 or line[idx - 1].isspace():
                return line[:idx].rstrip()
    return line.rstrip()


def _unquote(val: str) -> str:
    v = val.strip()
    if len(v) >= 2 and v[0] == v[-1] and v[0] in ("'", '"'):
        return v[1:-1]
    return v


def _parse_block_scalar(lines: list[str], start: int, parent_indent: int, folded: bool) -> tuple[str, int]:
    collected: list[str] = []
    block_indent: int | None = None
    i = start
    while i < len(lines):
        raw = lines[i]
        if not raw.strip():
            collected.append("")
            i += 1
            continue
        indent = len(raw) - len(raw.lstrip(" "))
        if indent <= parent_indent:
            break
        if block_indent is None:
            block_indent = indent
        collected.append(raw[min(indent, block_indent) :])
        i += 1
    while collected and collected[-1] == "":
        collected.pop()
    text = " ".join(part.strip() for part in collected if part.strip()) if folded else "\n".join(collected)
    return text, i


def _validate_yaml_basic_syntax(text: str, filename: str) -> None:
    """Basic syntax checks that catch malformed workflow YAML even without PyYAML."""
    for lineno, raw in enumerate(text.splitlines(), 1):
        if "\t" in raw and not raw.lstrip().startswith("#"):
            # Allow tabs only inside indented shell blocks; reject leading tab indentation.
            lead = raw[: len(raw) - len(raw.lstrip(" \t"))]
            assert "\t" not in lead, f"{filename}:{lineno}: tab character in YAML indentation"
    if yaml is not None:
        doc = yaml.safe_load(text)
        assert isinstance(doc, dict), f"{filename}: root YAML document must be a mapping"


def _parse_workflow_stdlib(text: str) -> dict:
    """Minimal GitHub Actions workflow extractor using only the Python stdlib."""
    lines = text.splitlines()
    data: dict = {
        "name": "",
        "on": {},
        "permissions": None,
        "env": {},
        "jobs": {},
    }
    i = 0
    n = len(lines)
    while i < n:
        raw = lines[i]
        clean = _strip_comment(raw)
        if not clean.strip():
            i += 1
            continue
        indent = len(raw) - len(raw.lstrip(" "))
        if indent != 0:
            i += 1
            continue
        key, _, rest = clean.partition(":")
        key = key.strip()
        val = rest.strip()

        if key == "name":
            data["name"] = _unquote(val)
            i += 1
        elif key == "permissions":
            if val == "{}":
                data["permissions"] = {}
                i += 1
            elif val:
                data["permissions"] = _unquote(val)
                i += 1
            else:
                perms: dict[str, str] = {}
                i += 1
                while i < n:
                    sub_raw = lines[i]
                    sub = _strip_comment(sub_raw)
                    if not sub.strip():
                        i += 1
                        continue
                    if len(sub_raw) - len(sub_raw.lstrip(" ")) == 0:
                        break
                    pk, _, pv = sub.strip().partition(":")
                    perms[pk.strip()] = _unquote(pv)
                    i += 1
                data["permissions"] = perms
        elif key == "env":
            i += 1
            while i < n:
                sub_raw = lines[i]
                sub = _strip_comment(sub_raw)
                if not sub.strip():
                    i += 1
                    continue
                if len(sub_raw) - len(sub_raw.lstrip(" ")) == 0:
                    break
                ek, _, ev = sub.strip().partition(":")
                data["env"][ek.strip()] = _unquote(ev)
                i += 1
        elif key == "on":
            if val.startswith("[") and val.endswith("]"):
                for item in val[1:-1].split(","):
                    t = _unquote(item)
                    if t:
                        data["on"][t] = {}
                i += 1
            elif val:
                data["on"][_unquote(val)] = {}
                i += 1
            else:
                i += 1
                while i < n:
                    sub_raw = lines[i]
                    sub = _strip_comment(sub_raw)
                    if not sub.strip():
                        i += 1
                        continue
                    sub_indent = len(sub_raw) - len(sub_raw.lstrip(" "))
                    if sub_indent == 0:
                        break
                    if sub_indent == 2:
                        tk, _, _ = sub.strip().partition(":")
                        data["on"][tk.strip()] = {}
                    i += 1
        elif key == "jobs":
            i += 1
            while i < n:
                j_raw = lines[i]
                j_clean = _strip_comment(j_raw)
                if not j_clean.strip():
                    i += 1
                    continue
                j_indent = len(j_raw) - len(j_raw.lstrip(" "))
                if j_indent == 0:
                    break
                if j_indent == 2 and j_clean.strip().endswith(":"):
                    job_id = j_clean.strip()[:-1].strip()
                    job: dict = {
                        "if": None,
                        "runs-on": None,
                        "timeout-minutes": None,
                        "permissions": None,
                        "matrix": {},
                        "steps": [],
                    }
                    data["jobs"][job_id] = job
                    i += 1
                    while i < n:
                        p_raw = lines[i]
                        p_clean = _strip_comment(p_raw)
                        if not p_clean.strip():
                            i += 1
                            continue
                        p_indent = len(p_raw) - len(p_raw.lstrip(" "))
                        if p_indent <= 2:
                            break
                        if p_indent == 4:
                            pk, _, pv = p_clean.strip().partition(":")
                            pk = pk.strip()
                            pv = pv.strip()
                            if pk == "if":
                                if pv in (">-", ">", "|-", "|"):
                                    job["if"], i = _parse_block_scalar(lines, i + 1, 4, folded=pv.startswith(">"))
                                else:
                                    job["if"] = _unquote(pv)
                                    i += 1
                            elif pk == "runs-on":
                                job["runs-on"] = _unquote(pv)
                                i += 1
                            elif pk == "uses":
                                job["uses"] = _unquote(pv)
                                i += 1
                            elif pk == "timeout-minutes":
                                job["timeout-minutes"] = int(pv)
                                i += 1
                            elif pk == "permissions":
                                if pv == "{}":
                                    job["permissions"] = {}
                                    i += 1
                                else:
                                    perms = {}
                                    i += 1
                                    while i < n:
                                        pr = lines[i]
                                        pc = _strip_comment(pr)
                                        if not pc.strip():
                                            i += 1
                                            continue
                                        if len(pr) - len(pr.lstrip(" ")) <= 4:
                                            break
                                        ppk, _, ppv = pc.strip().partition(":")
                                        perms[ppk.strip()] = _unquote(ppv)
                                        i += 1
                                    job["permissions"] = perms
                            elif pk == "strategy":
                                i += 1
                                while i < n:
                                    sr = lines[i]
                                    sc = _strip_comment(sr)
                                    if not sc.strip():
                                        i += 1
                                        continue
                                    s_indent = len(sr) - len(sr.lstrip(" "))
                                    if s_indent <= 4:
                                        break
                                    if s_indent == 8:
                                        mk, _, mv = sc.strip().partition(":")
                                        mv = mv.strip()
                                        if mv.startswith("[") and mv.endswith("]"):
                                            job["matrix"][mk.strip()] = [
                                                _unquote(x) for x in mv[1:-1].split(",") if x.strip()
                                            ]
                                    i += 1
                            elif pk == "steps":
                                i += 1
                                cur_step: dict | None = None
                                while i < n:
                                    sr = lines[i]
                                    sc = _strip_comment(sr)
                                    if not sc.strip():
                                        i += 1
                                        continue
                                    s_indent = len(sr) - len(sr.lstrip(" "))
                                    if s_indent <= 4:
                                        break
                                    stripped = sc.strip()
                                    if s_indent == 6 and stripped.startswith("- "):
                                        cur_step = {"with": {}, "env": {}}
                                        job["steps"].append(cur_step)
                                        sk, _, sv = stripped[2:].partition(":")
                                        sk = sk.strip()
                                        sv = sv.strip()
                                        if sk == "run" and sv in ("|", "|-", ">", ">-"):
                                            cur_step["run"], i = _parse_block_scalar(
                                                lines, i + 1, 6, folded=sv.startswith(">")
                                            )
                                            continue
                                        cur_step[sk] = _unquote(sv)
                                        i += 1
                                    elif cur_step is not None and s_indent == 8:
                                        sk, _, sv = stripped.partition(":")
                                        sk = sk.strip()
                                        sv = sv.strip()
                                        if sk in ("with", "env") and not sv:
                                            bucket = cur_step[sk]
                                            i += 1
                                            while i < n:
                                                wr = lines[i]
                                                wc = _strip_comment(wr)
                                                if not wc.strip():
                                                    i += 1
                                                    continue
                                                if len(wr) - len(wr.lstrip(" ")) <= 8:
                                                    break
                                                wk, _, wv = wc.strip().partition(":")
                                                wk = wk.strip()
                                                wv = wv.strip()
                                                if wv in ("|", "|-", ">", ">-"):
                                                    bucket[wk], i = _parse_block_scalar(
                                                        lines, i + 1, 10, folded=wv.startswith(">")
                                                    )
                                                else:
                                                    bucket[wk] = _unquote(wv)
                                                    i += 1
                                        elif sk == "run" and sv in ("|", "|-", ">", ">-"):
                                            cur_step["run"], i = _parse_block_scalar(
                                                lines, i + 1, 8, folded=sv.startswith(">")
                                            )
                                        else:
                                            cur_step[sk] = _unquote(sv)
                                            i += 1
                                    else:
                                        i += 1
                            else:
                                i += 1
                        else:
                            i += 1
                else:
                    i += 1
        else:
            i += 1
    return data


def load_workflow(path: Path) -> dict:
    text = path.read_text(encoding="utf-8")
    _validate_yaml_basic_syntax(text, path.name)
    parsed = _parse_workflow_stdlib(text)
    if yaml is not None:
        raw = yaml.safe_load(text)
        assert set(parsed["jobs"].keys()) == set(raw.get("jobs", {}).keys()), (
            f"{path.name}: stdlib parser job keys diverged from PyYAML"
        )
    return parsed


# ---------------------------------------------------------------------------
# Encoded policy terms (kept encoded so the test file stays hygiene-clean)

_FORBIDDEN_WORDS_B64 = (
    b"Y2xhdWRl",
    b"YW50aHJvcGlj",
    b"ZGV2aW4=",
    b"Y29waWxvdA==",
    b"YW50aWdyYXZpdHk=",
    b"Z2VtaW5p",
    b"Y2hhdGdwdA==",
    b"b3BlbmFp",
    b"YWkgYXNzaXN0YW50",
)
_FORBIDDEN_TRAILERS_B64 = (
    b"Y28tYXV0aG9yZWQtYnk=",
    b"Y2xhdWRlLXNlc3Npb24=",
    b"Z2VuZXJhdGVkLWJ5",
    b"Z2VuZXJhdGVkIHdpdGg=",
)

FORBIDDEN_WORD_RE = re.compile(
    r"\b(?:" + "|".join(re.escape(base64.b64decode(x).decode("ascii")) for x in _FORBIDDEN_WORDS_B64) + r")\b",
    re.I,
)
FORBIDDEN_TRAILER_RE = re.compile(
    r"^(?:" + "|".join(re.escape(base64.b64decode(x).decode("ascii")) for x in _FORBIDDEN_TRAILERS_B64) + r")\s*:",
    re.I | re.M,
)

SHA256_RE = re.compile(r"^[0-9a-f]{64}$")
SHA1_40_RE = re.compile(r"^[0-9a-f]{40}$")
SEMVER_RE = re.compile(r"^\d+\.\d+\.\d+(?:-[0-9A-Za-z.-]+)?$")
FENCED_CODE_RE = re.compile(r"```.*?```", re.S)
INLINE_CODE_RE = re.compile(r"`[^`\n]+`")
MD_LINK_RE = re.compile(r"!?\[[^\]]*\]\(([^)]+)\)")
HTML_SRC_RE = re.compile(r'<img[^>]+src="([^"]+)"')
EXE_URL_RE = re.compile(r"https?://[^\s)\"'>]+\.exe\b", re.I)
ROM_URL_RE = re.compile(r"https?://[^\s)\"'>]+\.(?:3ds|cia|cxi|nds|cci)\b", re.I)


def _heading_slugs(text: str) -> set[str]:
    slugs: set[str] = set()
    for m in re.finditer(r'<a\s+id="([^"]+)"', text):
        slugs.add(m.group(1).strip().lower())
    clean = FENCED_CODE_RE.sub("", text)
    for line in clean.splitlines():
        if line.startswith("#"):
            title = line.lstrip("#").strip()
            slug = re.sub(r"[^\w\s-]", "", title.lower()).strip()
            slug = re.sub(r"\s+", "-", slug)
            if slug:
                slugs.add(slug)
    return slugs


# ---------------------------------------------------------------------------
# Workflow security & CI tests

class WorkflowPolicyTest(unittest.TestCase):
    @classmethod
    def setUpClass(cls) -> None:
        cls.workflow_paths = sorted(WORKFLOWS_DIR.glob("*.yml"))
        cls.workflows = {p.name: load_workflow(p) for p in cls.workflow_paths}
        cls.raw_texts = {p.name: p.read_text(encoding="utf-8") for p in cls.workflow_paths}

    def test_expected_workflows_exist_and_parse(self):
        self.assertEqual(set(self.workflows.keys()), {"build.yml", "codeql.yml", "release.yml", "sonar.yml", "tests.yml"})
        for name, wf in self.workflows.items():
            with self.subTest(workflow=name):
                self.assertTrue(wf["name"], f"{name} must have a workflow name")
                self.assertTrue(wf["on"], f"{name} must define triggers")
                self.assertTrue(wf["jobs"], f"{name} must define at least one job")

    def test_minimal_permissions_timeouts_and_checkout(self):
        for name, wf in self.workflows.items():
            with self.subTest(workflow=name):
                self.assertEqual(wf.get("permissions"), {}, f"{name} must set top-level permissions: {{}}")
            for job_id, job in wf["jobs"].items():
                with self.subTest(workflow=name, job=job_id):
                    # CodeQL uploads its results to code scanning: that needs security-events.
                    expected = {"contents": "read", "security-events": "write"} if name == "codeql.yml" else {"contents": "read"}
                    self.assertEqual(
                        job.get("permissions"),
                        expected,
                        f"{name}:{job_id} must declare minimal contents: read permission",
                    )
                    if job.get("uses"):
                        # A job that calls a reusable workflow has no steps nor timeout of its
                        # own: the called workflow's jobs have them (checked as that workflow).
                        self.assertTrue(job["uses"].startswith("./.github/workflows/"), f"{name}:{job_id} {job['uses']}")
                        self.assertEqual(job["steps"], [])
                        continue
                    timeout = job.get("timeout-minutes")
                    self.assertIsInstance(timeout, int, f"{name}:{job_id} missing timeout-minutes")
                    self.assertGreater(timeout, 0)
                    self.assertLessEqual(timeout, 90)
                    for idx, step in enumerate(job["steps"]):
                        uses = step.get("uses", "")
                        if uses.startswith("actions/checkout@"):
                            self.assertEqual(
                                str(step.get("with", {}).get("persist-credentials", "")).lower(),
                                "false",
                                f"{name}:{job_id} step #{idx} checkout must set persist-credentials: false",
                            )

    def test_action_pinning_policy(self):
        """Official actions/* stay on @v4/@v5; every third-party action is pinned by 40-char commit SHA."""
        for name, wf in self.workflows.items():
            for job_id, job in wf["jobs"].items():
                for idx, step in enumerate(job["steps"]):
                    uses = step.get("uses", "")
                    if not uses or uses.startswith("./"):
                        continue
                    with self.subTest(workflow=name, job=job_id, step=idx, uses=uses):
                        self.assertIn("@", uses, f"{name}:{job_id} action missing ref: {uses}")
                        ref = uses.rsplit("@", 1)[1]
                        if uses.startswith("actions/"):
                            self.assertIn(ref, ("v4", "v5"), f"{name}:{job_id} official action should use @v4/@v5: {uses}")
                        else:
                            self.assertRegex(
                                ref,
                                SHA1_40_RE,
                                f"{name}:{job_id} third-party action must be pinned to 40-char SHA: {uses}",
                            )

    def test_build_yml_pins_sdl3_tarball_sha256_and_gates_macos(self):
        wf = self.workflows["build.yml"]
        raw = self.raw_texts["build.yml"]

        sdl_ver = wf["env"].get("SDL3_VERSION", "")
        sdl_sha = wf["env"].get("SDL3_SHA256", "")
        self.assertRegex(sdl_ver, r"^\d+\.\d+\.\d+$", f"Unexpected SDL3_VERSION: {sdl_ver!r}")
        self.assertRegex(sdl_sha, SHA256_RE, f"SDL3_SHA256 must be a 64-char hex digest: {sdl_sha!r}")

        self.assertNotIn("git clone", raw, "build.yml must fetch a verified SDL3 release tarball, not git clone")
        build_runs = "\n".join(s.get("run", "") for s in wf["jobs"]["build"]["steps"])
        self.assertIn(
            "https://github.com/libsdl-org/SDL/releases/download/release-$SDL3_VERSION/SDL3-$SDL3_VERSION.tar.gz",
            build_runs,
        )
        self.assertIn("sha256sum -c -", build_runs)

        # macOS must stay disabled by default behind MACOS_KIT.
        self.assertIn("build-macos", wf["jobs"])
        macos_if = wf["jobs"]["build-macos"].get("if") or ""
        self.assertIn("vars.MACOS_KIT == 'true'", macos_if)
        build_os = wf["jobs"]["build"]["matrix"].get("os", [])
        self.assertNotIn("macos-latest", build_os)

    def test_release_yml_tags_only_own_series_and_checksums(self):
        """The 3DS kit release: tag push or manual run only, its own tag series, the DS secret."""
        wf = self.workflows["release.yml"]
        raw = self.raw_texts["release.yml"]
        self.assertEqual(set(wf["on"].keys()), {"push", "workflow_dispatch"})
        if yaml is not None:
            on = yaml.safe_load(raw)[True]  # PyYAML reads the bare key `on` as True
            self.assertEqual(on["push"], {"tags": ["v*"]}, "release.yml must run on tags only, never on branch pushes")
        self.assertNotIn("branches:", raw)
        self.assertNotIn("pull_request", raw)
        self.assertIn("SERIES: game3ds-v", raw)
        self.assertNotIn('"game-v', raw)
        self.assertIn("RELEASES: NassCT/ie-recomp", raw)
        self.assertIn("secrets.IE_RECOMP_PUBLISH_TOKEN", raw)
        self.assertEqual(raw.count("secrets."), 1, "one secret, in the publish step only")
        self.assertIn("sha256sum ie-recomp-kit-3ds-* > sha256sums.txt", raw)
        self.assertIn("--latest=false", raw)
        self.assertNotIn("--prerelease", raw)
        self.assertIn("tools/release_notes.py", raw)
        self.assertIn("tools/check_package.py", raw)
        # The kits come from build.yml (macOS there stays behind MACOS_KIT).
        self.assertEqual(wf["jobs"]["build"].get("uses"), "./.github/workflows/build.yml")
        self.assertIn("workflow_call", self.workflows["build.yml"]["on"])
        # Only a pushed tag publishes; a manual run never does.
        self.assertIn('[ "$GITHUB_EVENT_NAME" = push ] && [ "$GITHUB_REF_TYPE" = tag ]', raw)
        self.assertIn("needs.check.outputs.publish == 'true'", raw)

    def test_tests_yml_runs_required_suites_without_macos(self):
        wf = self.workflows["tests.yml"]
        job = wf["jobs"]["tests"]
        self.assertEqual(job["matrix"].get("os"), ["ubuntu-24.04", "windows-2025"])
        runs = "\n".join(s.get("run", "") for s in job["steps"])
        self.assertIn("cargo test --workspace", runs)
        self.assertIn("CLOCKWORK_TESTS_ONLY=ON", runs)
        # a limit per test, well under the job's: a test that hangs is named, not the whole job stopped
        limit = re.search(r"ctest --test-dir build-tests .*--timeout (\d+)", runs)
        self.assertIsNotNone(limit)
        self.assertLessEqual(int(limit.group(1)), 180)
        # as many compilers as the runner has cores, not all of them at once
        for name in ("tests.yml", "build.yml"):
            for step in (s for j in self.workflows[name]["jobs"].values() for s in j["steps"]):
                for line in step.get("run", "").splitlines():
                    if "--parallel" in line:
                        self.assertRegex(line, r"--parallel [1-8]$")
        self.assertIn("unittest discover -s tools/tests -t tools", runs)
        self.assertIn("tools/check_package.py --git", runs)


# ---------------------------------------------------------------------------
# Documentation, 6-language README parity & hygiene tests

class DocumentationAndHygieneTest(unittest.TestCase):
    README_EXPECTATIONS = (
        (ROOT / "README.md", "Preview"),
        (ROOT / "README.fr.md", "Aperçu"),
        (DOCS_DIR / "lang" / "README.it.md", "Anteprima"),
        (DOCS_DIR / "lang" / "README.ja.md", "プレビュー"),
        (DOCS_DIR / "lang" / "README.es.md", "Vista previa"),
        (DOCS_DIR / "lang" / "README.de.md", "Vorschau"),
    )

    @classmethod
    def setUpClass(cls) -> None:
        cls.readme_files = [path for path, _ in cls.README_EXPECTATIONS]
        cls.doc_files = sorted(
            list(ROOT.glob("README*.md"))
            + [ROOT / "THIRD_PARTY.md"]
            + list(DOCS_DIR.rglob("*.md"))
        )
        cls.all_md = sorted(set(cls.doc_files + [ROOT / "CHANGELOG.md"]))

    def test_six_readmes_exist_and_cross_link_at_top(self):
        for readme in self.readme_files:
            with self.subTest(readme=readme.relative_to(ROOT).as_posix()):
                self.assertTrue(readme.is_file(), f"Missing README: {readme}")
                top = "\n".join(readme.read_text(encoding="utf-8").splitlines()[:10])
                links = {
                    (readme.parent / m.group(1).split("#", 1)[0]).resolve()
                    for m in MD_LINK_RE.finditer(top)
                    if not m.group(1).startswith(("http://", "https://", "#"))
                }
                for other in self.readme_files:
                    if other != readme:
                        self.assertIn(
                            other.resolve(),
                            links,
                            f"{readme.relative_to(ROOT)} top bar must link to {other.relative_to(ROOT)}",
                        )

    def test_six_readmes_match_dumps_json_preview_and_mit_credits(self):
        dumps_data = json.loads((ROOT / "config" / "ie3_eur" / "dumps.json").read_text(encoding="utf-8"))
        entries = dumps_data["dumps"]
        self.assertEqual(len(entries), 6)

        for readme, preview_word in self.README_EXPECTATIONS:
            rel = readme.relative_to(ROOT).as_posix()
            text = readme.read_text(encoding="utf-8")
            with self.subTest(readme=rel):
                self.assertIn(preview_word, text, f"{rel} must state Preview status ({preview_word!r})")
                self.assertIn("0.1.0", text, f"{rel} must note 0.1.0 Preview status")
                for entry in entries:
                    self.assertIn(entry["product"], text, f"{rel} missing product code {entry['product']}")
                    self.assertIn(entry["program_id"], text, f"{rel} missing Title ID {entry['program_id']}")
                for credit in ("Clockwork", "Zakuro", "ctrnative"):
                    self.assertIn(credit, text, f"{rel} missing MIT credit for {credit}")
                self.assertIn("https://github.com/NassCT/ie-recomp/releases/latest", text)

    def test_all_local_relative_links_and_anchors_exist(self):
        slug_cache: dict[Path, set[str]] = {}

        def slugs_of(path: Path) -> set[str]:
            if path not in slug_cache:
                slug_cache[path] = _heading_slugs(path.read_text(encoding="utf-8"))
            return slug_cache[path]

        broken: list[str] = []
        for md in self.doc_files:
            rel_md = md.relative_to(ROOT).as_posix()
            text = FENCED_CODE_RE.sub("", md.read_text(encoding="utf-8"))
            text = INLINE_CODE_RE.sub("", text)
            targets = [m.group(1).strip() for m in MD_LINK_RE.finditer(text)]
            targets.extend(m.group(1).strip() for m in HTML_SRC_RE.finditer(text))
            for raw_target in targets:
                if raw_target.startswith(("http://", "https://", "mailto:")):
                    continue
                path_part, _, frag = raw_target.partition("#")
                path_part = path_part.split("?", 1)[0]
                if not path_part:
                    if frag and frag.lower() not in slugs_of(md):
                        broken.append(f"{rel_md}: missing anchor #{frag}")
                    continue
                resolved = (md.parent / path_part).resolve()
                if not resolved.exists():
                    broken.append(f"{rel_md}: broken link -> {raw_target}")
                elif frag and resolved.suffix.lower() == ".md":
                    if frag.lower() not in slugs_of(resolved):
                        broken.append(f"{rel_md}: missing anchor #{frag} in {path_part}")
        self.assertEqual(broken, [], "Broken documentation links:\n" + "\n".join(broken))

    def test_no_direct_exe_or_rom_download_links(self):
        for md in self.all_md:
            rel = md.relative_to(ROOT).as_posix()
            text = md.read_text(encoding="utf-8")
            with self.subTest(file=rel):
                self.assertIsNone(EXE_URL_RE.search(text), f"{rel} contains a direct .exe URL")
                self.assertIsNone(ROM_URL_RE.search(text), f"{rel} contains a direct ROM download URL")

    def test_no_forbidden_attributions_in_docs_workflows_or_tests(self):
        targets = (
            list(self.all_md)
            + sorted(WORKFLOWS_DIR.glob("*.yml"))
            + sorted((ROOT / "tools" / "tests").glob("*.py"))
        )
        for path in targets:
            rel = path.relative_to(ROOT).as_posix()
            text = path.read_text(encoding="utf-8")
            with self.subTest(file=rel):
                self.assertIsNone(FORBIDDEN_WORD_RE.search(text), f"{rel} contains a forbidden attribution mention")
                self.assertIsNone(FORBIDDEN_TRAILER_RE.search(text), f"{rel} contains a forbidden commit trailer")

    def test_third_party_notices_complete_and_permissive(self):
        third_party = (ROOT / "THIRD_PARTY.md").read_text(encoding="utf-8")
        for required in (
            "Clockwork",
            "Zakuro",
            "ctrnative",
            "Dear ImGui",
            "imstb_truetype.h",
            "Barlow Semi Condensed",
            "Kanit",
            "Noto Sans JP",
            "SDL3",
            "OFL-BarlowSemiCondensed.txt",
            "OFL-Inter.txt",
            "OFL-Kanit.txt",
            "OFL-NotoSansJP.txt",
        ):
            self.assertIn(required, third_party, f"THIRD_PARTY.md missing {required!r}")

        # Every external crate in Cargo.lock must be accounted for in THIRD_PARTY.md.
        cargo_lock = (ROOT / "Cargo.lock").read_text(encoding="utf-8")
        workspace_pkgs = {"ctrx", "recomp"}
        lock_crates = {
            m.group(1)
            for m in re.finditer(r'^\[\[package\]\]\s*\nname\s*=\s*"([^"]+)"', cargo_lock, re.M)
            if m.group(1) not in workspace_pkgs
        }
        self.assertTrue(lock_crates, "Expected external crates in Cargo.lock")
        for crate in sorted(lock_crates):
            self.assertIn(crate, third_party, f"External Rust crate {crate!r} from Cargo.lock missing in THIRD_PARTY.md")

    def test_editions_ie3_technical_doc_present_and_clean(self):
        editions_md = DOCS_DIR / "EDITIONS-IE3.md"
        self.assertTrue(editions_md.is_file(), "docs/EDITIONS-IE3.md must exist")
        text = editions_md.read_text(encoding="utf-8")
        for expected in (
            "CTR-P-AXGP",
            "CTR-P-AXGZ",
            "CTR-P-AXBP",
            "CTR-P-AXBZ",
            "CTR-P-AXSP",
            "CTR-P-AXSZ",
            "ina_menu.cro",
            "ina_main3ogre.cro",
            "iz::PACKAGE",
            "ina3O_save.dat",
            "ina3B_save.dat",
            "ina3S_save.dat",
        ):
            self.assertIn(expected, text, f"docs/EDITIONS-IE3.md missing {expected!r}")
        self.assertNotIn("/home/", text, "docs/EDITIONS-IE3.md must not leak local workstation paths")

    EXPECTED_MEDIA = (
        "compare-ie3-future-3ds.webp",
        "compare-ie3-future-recomp.webp",
        "compare-ie3-ch1-3ds.webp",
        "compare-ie3-ch1-recomp.webp",
    )
    MAX_MEDIA_BYTES = 250 * 1024

    def test_readme_before_after_media_assets_exist_sized_and_referenced_in_all_six_readmes(self):
        media_dir = DOCS_DIR / "media"
        self.assertTrue(media_dir.is_dir(), "docs/media directory must exist")

        webp_files = sorted(media_dir.glob("*.webp"))
        self.assertTrue(webp_files, "docs/media must contain before/after .webp assets")
        webp_names = {p.name for p in webp_files}
        for expected in self.EXPECTED_MEDIA:
            self.assertIn(expected, webp_names, f"Missing docs/media/{expected}")

        for asset in webp_files:
            with self.subTest(asset=asset.name):
                size = asset.stat().st_size
                self.assertGreater(size, 0, f"docs/media/{asset.name} must not be empty")
                self.assertLess(
                    size,
                    self.MAX_MEDIA_BYTES,
                    f"docs/media/{asset.name} is {size} bytes (must be < {self.MAX_MEDIA_BYTES} bytes)",
                )
                header = asset.read_bytes()[:12]
                self.assertTrue(
                    header[:4] == b"RIFF" and header[8:12] == b"WEBP",
                    f"docs/media/{asset.name} is not a valid WebP file",
                )

        expected_resolved = {p.resolve() for p in webp_files}
        for readme in self.readme_files:
            rel = readme.relative_to(ROOT).as_posix()
            text = FENCED_CODE_RE.sub("", readme.read_text(encoding="utf-8"))
            img_targets = [m.group(1).strip() for m in HTML_SRC_RE.finditer(text)]
            img_targets.extend(
                m.group(1).strip()
                for m in re.finditer(r"!\[[^\]]*\]\(([^)]+)\)", text)
            )
            referenced: set[Path] = set()
            for raw_target in img_targets:
                if raw_target.startswith(("http://", "https://")):
                    continue
                path_part = raw_target.split("#", 1)[0].split("?", 1)[0]
                if not path_part:
                    continue
                resolved = (readme.parent / path_part).resolve()
                self.assertTrue(
                    resolved.is_file(),
                    f"{rel}: image target does not exist -> {raw_target}",
                )
                referenced.add(resolved)
            with self.subTest(readme=rel):
                for asset_path in sorted(expected_resolved):
                    self.assertIn(
                        asset_path,
                        referenced,
                        f"{rel} must reference {asset_path.relative_to(ROOT).as_posix()}",
                    )

    def test_version_file_intact_and_changelog_unreleased(self):
        raw = (ROOT / "VERSION").read_text(encoding="utf-8")
        lines = [ln for ln in raw.splitlines() if ln.strip()]
        self.assertEqual(len(lines), 1, f"VERSION must contain a single SemVer line, got: {raw!r}")
        self.assertRegex(lines[0].strip(), SEMVER_RE, f"Invalid VERSION: {lines[0]!r}")
        changelog = (ROOT / "CHANGELOG.md").read_text(encoding="utf-8")
        self.assertIn("## [Non publié]", changelog)


if __name__ == "__main__":
    unittest.main()
