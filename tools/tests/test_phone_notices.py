# Copyright (c) 2026 NassCT
# SPDX-License-Identifier: MIT
import hashlib
import json
from pathlib import Path
import sys
import tempfile
import unittest

sys.path.insert(0, str(Path(__file__).resolve().parents[1]))
from phone_kit import notice_files


class PhoneNoticesTest(unittest.TestCase):
    def setUp(self):
        self.temp = tempfile.TemporaryDirectory()
        self.addCleanup(self.temp.cleanup)
        self.root = Path(self.temp.name)
        self.license = self.root / "upstream.txt"
        self.data = b"Example license\n"
        self.license.write_bytes(self.data)
        self.index = {"format_version": 1, "files": [
            {"path": "licenses/upstream.txt", "size": len(self.data),
             "sha256": hashlib.sha256(self.data).hexdigest(),
             "component": "example", "version": "1", "license": "MIT", "source": "fixture"}],
            "missing": [], "notes": []}
        self.write_index()

    def write_index(self):
        (self.root / "INDEX.json").write_text(json.dumps(self.index), encoding="utf-8")

    def test_valid(self):
        self.assertEqual(set(notice_files(self.root)), {"licenses/INDEX.json", "licenses/upstream.txt"})

    def test_tampered(self):
        self.license.write_bytes(b"Altered")
        with self.assertRaises(ValueError):
            notice_files(self.root)

    def test_unlisted(self):
        (self.root / "unlisted.md").write_text("extra")
        with self.assertRaises(ValueError):
            notice_files(self.root)

    def test_path(self):
        self.index["files"][0]["path"] = "licenses/../upstream.txt"
        self.write_index()
        with self.assertRaises(ValueError):
            notice_files(self.root)

    def test_symlink(self):
        (self.root / "link.txt").symlink_to(self.license)
        with self.assertRaises(ValueError):
            notice_files(self.root)

    def test_binary(self):
        self.license.write_bytes(b"x\x00y")
        with self.assertRaises(ValueError):
            notice_files(self.root)

    def test_oversize(self):
        self.license.write_bytes(b"x" * ((4 << 20) + 1))
        with self.assertRaises(ValueError):
            notice_files(self.root)

    def test_unexpected_metadata(self):
        self.index["files"][0]["url"] = "not-allowed"
        self.write_index()
        with self.assertRaises(ValueError):
            notice_files(self.root)

    def test_duplicate(self):
        self.index["files"].append(self.index["files"][0])
        self.write_index()
        with self.assertRaises(ValueError):
            notice_files(self.root)


if __name__ == "__main__":
    unittest.main()
